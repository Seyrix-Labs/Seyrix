#include <stddef.h>
#include <stdint.h>
#include <seyrix/memory.h>
#include <seyrix/syscall.h>
#include <seyrix/trace.h>

namespace {
constexpr size_t heap_bytes=16u*1024u;
constexpr size_t allocation_alignment=16u;
constexpr size_t destructor_limit=32u;
constexpr size_t dynamic_allocation_limit=64u;

struct alignas(16) heap_block {
    size_t size;
    heap_block *next;
    uint8_t free;
};

static_assert(sizeof(heap_block)%allocation_alignment==0,"heap block alignment");
alignas(allocation_alignment) uint8_t heap[heap_bytes];
bool heap_ready;

struct dynamic_allocation { void *address; size_t bytes; };
dynamic_allocation dynamic_allocations[dynamic_allocation_limit];
size_t dynamic_bytes_current,dynamic_bytes_peak;

struct destructor_entry {
    void (*function)(void *);
    void *object;
    void *dso;
};

destructor_entry destructors[destructor_limit];
size_t destructor_count;

void fail_closed()
{
    __builtin_trap();
}

void initialize_heap()
{
    if(heap_ready) { return; }
    heap_block *first=reinterpret_cast<heap_block *>(heap);
    first->size=heap_bytes-sizeof(heap_block);
    first->next=nullptr;
    first->free=1;
    heap_ready=true;
}

void *allocate(size_t requested)
{
    initialize_heap();
    if(!requested) { requested=1; }
    if(requested>heap_bytes-sizeof(heap_block)-allocation_alignment) {
        if(requested>SIZE_MAX-4095u) { return nullptr; }
        size_t bytes=(requested+4095u)&~(size_t)4095u;
        for(size_t index=0;index<dynamic_allocation_limit;++index) {
            if(dynamic_allocations[index].address) { continue; }
            int64_t result=seyrix_syscall2(SEYRIX_SYS_MEMORY,SEYRIX_MEMORY_ALLOC,requested);
            if(result<0) { return nullptr; }
            dynamic_allocations[index]={reinterpret_cast<void *>(static_cast<uint64_t>(result)),bytes};
            if(dynamic_bytes_current>SIZE_MAX-bytes) { fail_closed(); }
            dynamic_bytes_current+=bytes;
            if(dynamic_bytes_current>dynamic_bytes_peak) { dynamic_bytes_peak=dynamic_bytes_current; }
            return dynamic_allocations[index].address;
        }
        return nullptr;
    }
    size_t size=(requested+allocation_alignment-1u)&~(allocation_alignment-1u);
    for(heap_block *block=reinterpret_cast<heap_block *>(heap);block;block=block->next) {
        if(!block->free || block->size<size) { continue; }
        size_t remainder=block->size-size;
        if(remainder>=sizeof(heap_block)+allocation_alignment) {
            heap_block *next=reinterpret_cast<heap_block *>(reinterpret_cast<uint8_t *>(block+1)+size);
            next->size=remainder-sizeof(heap_block);
            next->next=block->next;
            next->free=1;
            block->next=next;
            block->size=size;
        }
        block->free=0;
        return block+1;
    }
    for(size_t index=0;index<dynamic_allocation_limit;++index) {
        if(dynamic_allocations[index].address) { continue; }
        if(requested>SIZE_MAX-4095u) { return nullptr; }
        size_t bytes=(requested+4095u)&~(size_t)4095u;
        int64_t result=seyrix_syscall2(SEYRIX_SYS_MEMORY,SEYRIX_MEMORY_ALLOC,requested);
        if(result<0) { return nullptr; }
        dynamic_allocations[index]={reinterpret_cast<void *>(static_cast<uint64_t>(result)),bytes};
        if(dynamic_bytes_current>SIZE_MAX-bytes) { fail_closed(); }
        dynamic_bytes_current+=bytes;
        if(dynamic_bytes_current>dynamic_bytes_peak) { dynamic_bytes_peak=dynamic_bytes_current; }
        return dynamic_allocations[index].address;
    }
    return nullptr;
}

void release(void *pointer)
{
    if(!pointer) { return; }
    uintptr_t address=reinterpret_cast<uintptr_t>(pointer);
    uintptr_t begin=reinterpret_cast<uintptr_t>(heap)+sizeof(heap_block);
    uintptr_t end=reinterpret_cast<uintptr_t>(heap)+heap_bytes;
    if(address<begin || address>=end) {
        for(size_t index=0;index<dynamic_allocation_limit;++index) {
            if(dynamic_allocations[index].address!=pointer) { continue; }
            int64_t result=seyrix_syscall2(SEYRIX_SYS_MEMORY,SEYRIX_MEMORY_FREE,address);
            if(result<0) { fail_closed(); }
            if(dynamic_bytes_current<dynamic_allocations[index].bytes) { fail_closed(); }
            dynamic_bytes_current-=dynamic_allocations[index].bytes;
            dynamic_allocations[index]={nullptr,0};
            return;
        }
        fail_closed();
    }
    heap_block *found=nullptr;
    for(heap_block *block=reinterpret_cast<heap_block *>(heap);block;block=block->next) {
        if(block+1==pointer) { found=block; break; }
    }
    if(!found || found->free) { fail_closed(); }
    found->free=1;
    while(found->next && found->next->free) {
        heap_block *next=found->next;
        found->size+=sizeof(heap_block)+next->size;
        found->next=next->next;
    }
    for(heap_block *block=reinterpret_cast<heap_block *>(heap);block && block->next;) {
        if(block->free && block->next->free) {
            heap_block *next=block->next;
            block->size+=sizeof(heap_block)+next->size;
            block->next=next->next;
        } else { block=block->next; }
    }
}
}

extern "C" {
void *seyrix_memory_allocate(size_t size,size_t alignment)
{
    if(!alignment || alignment>allocation_alignment || (alignment&(alignment-1u))) { return nullptr; }
    return allocate(size);
}

void seyrix_memory_free(void *pointer) { release(pointer); }
uint64_t seyrix_memory_peak_dynamic_bytes(void) { return dynamic_bytes_peak; }

void seyrix_trace(const char *stage)
{
    if(!stage) { return; }
    char message[160]="AERO_TRACE stage="; size_t length=sizeof("AERO_TRACE stage=")-1u;
    while(length<sizeof(message)-2u && *stage) { message[length++]=*stage++; }
    message[length++]='\n';
    (void)seyrix_syscall2(SEYRIX_SYS_WRITE_DEBUG,(uint64_t)message,length);
}

void seyrix_trace_value(const char *metric,uint64_t value)
{
    if(!metric) { return; }
    char message[160]="AERO_TRACE metric="; size_t length=sizeof("AERO_TRACE metric=")-1u;
    while(length<sizeof(message)-32u && *metric) { message[length++]=*metric++; }
    message[length++]='=';
    char digits[21]; size_t count=0;
    do { digits[count++]=(char)('0'+value%10u); value/=10u; } while(value && count<sizeof(digits));
    while(count) { message[length++]=digits[--count]; }
    message[length++]='\n';
    (void)seyrix_syscall2(SEYRIX_SYS_WRITE_DEBUG,(uint64_t)message,length);
}

using aero_init_function=void (*)();
extern aero_init_function __init_array_start[];
extern aero_init_function __init_array_end[];
extern aero_init_function __fini_array_start[];
extern aero_init_function __fini_array_end[];

void *__dso_handle=nullptr;

int __cxa_atexit(void (*function)(void *),void *object,void *dso)
{
    if(!function || destructor_count>=destructor_limit) { fail_closed(); }
    destructors[destructor_count++]={function,object,dso};
    return 0;
}

void __cxa_finalize(void *dso)
{
    for(size_t i=destructor_count;i>0;--i) {
        destructor_entry *entry=&destructors[i-1u];
        if(entry->function && (!dso || entry->dso==dso)) {
            void (*function)(void *)=entry->function;
            void *object=entry->object;
            entry->function=nullptr;
            function(object);
        }
    }
}

void __cxa_pure_virtual() { fail_closed(); }

void __seyrix_cpp_start()
{
    seyrix_trace("cpp_runtime_init_begin");
    for(aero_init_function *function=__init_array_start;function<__init_array_end;++function) {
        if(*function) { (*function)(); }
    }
    seyrix_trace("cpp_runtime_init");
}

void __seyrix_cpp_finish()
{
    for(aero_init_function *function=__fini_array_end;function>__fini_array_start;) {
        --function;
        if(*function) { (*function)(); }
    }
    __cxa_finalize(nullptr);
}

void *operator_new(size_t size) asm("_Znwm");
void *operator_new(size_t size) { void *memory=allocate(size); if(!memory) { fail_closed(); } return memory; }
void *operator_new_array(size_t size) asm("_Znam");
void *operator_new_array(size_t size) { void *memory=allocate(size); if(!memory) { fail_closed(); } return memory; }
void operator_delete(void *memory) asm("_ZdlPv");
void operator_delete(void *memory) { release(memory); }
void operator_delete_array(void *memory) asm("_ZdaPv");
void operator_delete_array(void *memory) { release(memory); }
void operator_delete_sized(void *memory,size_t size) asm("_ZdlPvm");
void operator_delete_sized(void *memory,size_t) { release(memory); }
void operator_delete_array_sized(void *memory,size_t size) asm("_ZdaPvm");
void operator_delete_array_sized(void *memory,size_t) { release(memory); }
}
