#ifndef SEYRIX_PROCESS_H
#define SEYRIX_PROCESS_H
#include <seyrix/cpu.h>
#include <stdbool.h>
#include <seyrix/abi.h>
#include <seyrix/ipc.h>
struct file;
struct process;
struct process_args { unsigned int count, bytes; unsigned int offset[SEYRIX_ARG_MAX]; char text[SEYRIX_ARG_BYTES]; };
bool process_startup(struct process *, uint64_t *top, const struct process_args *);
#define PROCESS_THREADS 8u
#define PROCESS_MAPS 1536u
#define PROCESS_REGIONS 32u
#define USER_CODE UINT64_C(0x400000)
#define USER_DATA UINT64_C(0x600000)
#define USER_STACK UINT64_C(0x70000000)
struct owned_mapping { uint64_t address, physical; };
struct user_region { uint64_t address, length; bool writable, reclaimable; };
/* Kernel-issued grants. Terminal access conveys no administrative authority. */
enum process_capability {
    PROCESS_CAP_POWER = 1u, PROCESS_CAP_MOUNT = 2u,
    PROCESS_CAP_FS_ADMIN = 4u, PROCESS_CAP_DIAGNOSTICS = 8u,
    PROCESS_CAP_GRAPHICS = 16u, PROCESS_CAP_DISPLAY = 32u
};
#define PROCESS_CAP_ALL 31u
struct process {
    struct ipc_handle ipc[IPC_HANDLES];
    uint64_t inherited_ipc;
    struct file *fds[SEYRIX_FD_LIMIT];
    uint64_t pid, cr3;
    int64_t exit_status;
    bool terminated, termination_pending;
    unsigned int io_references;
    bool stdio;
    uint32_t capabilities;
    uint64_t parent_pid, waiter;
    unsigned int mappings, members, stacks;
    struct owned_mapping owned[PROCESS_MAPS];
    unsigned int regions;
    struct user_region region[PROCESS_REGIONS];
    uint64_t entries, fault_vector, fault_address, fault_error;
};
static inline bool process_has_capability(const struct process *p, uint32_t cap)
{ return p && p->pid && !p->terminated && !p->termination_pending && (p->capabilities & cap) == cap; }
struct process *process_create(void);
bool process_map(struct process *p, uint64_t address, bool writable, bool executable, const void *image, unsigned int size);
bool process_stack(struct process *p, uint64_t *top);
void process_stack_rollback(struct process *p);
/* Whole-region eager anonymous NX mappings. No stack slots, splitting or aliases.
 * Mutations serialize with IF clear and refuse outstanding worker I/O. */
bool process_region_map(struct process *p, uint64_t address, uint64_t length, bool writable);
bool process_region_unmap(struct process *p, uint64_t address, uint64_t length);
bool process_region_protect(struct process *p, uint64_t address, uint64_t length, bool writable);
bool process_region_allocate(struct process *p, uint64_t length, uint64_t *address);
bool process_region_free(struct process *p, uint64_t address);
void process_memory_test(void);
void process_memory_usercopy_test(struct process *p);
void process_terminate(struct process *p);
void process_reap(void);
int64_t process_wait(uint64_t pid);
int64_t process_wait_nonblock(uint64_t pid);
unsigned int process_live_count(void);
void process_interactive_stats(void);
void process_irq_check(const struct exception_frame *f);
void process_gateway(struct exception_frame *f);
_Noreturn void process_fault(const struct exception_frame *f);
void process_basic_test(void);
void process_self_test(void);
uint64_t process_user_fault_count(void);
void arch_set_rsp0(uint64_t top);
uint64_t arch_get_rsp0(void);
_Noreturn void arch_user_enter(uint64_t rip, uint64_t rsp);
void arch_user_probe(uint64_t rip, uint64_t rsp);
_Noreturn void arch_user_probe_finish(void);
#endif
