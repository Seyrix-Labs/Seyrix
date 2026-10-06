#ifndef SEYRIX_PROCESS_H
#define SEYRIX_PROCESS_H
#include <seyrix/cpu.h>
#include <stdbool.h>
#include <seyrix/abi.h>
struct file;
#define PROCESS_THREADS 8u
#define PROCESS_MAPS 128u
#define USER_CODE UINT64_C(0x400000)
#define USER_DATA UINT64_C(0x600000)
#define USER_STACK UINT64_C(0x70000000)
struct owned_mapping { uint64_t address, physical; };
struct process {
    struct file *fds[SEYRIX_FD_LIMIT];
    uint64_t pid, cr3;
    int64_t exit_status;
    bool terminated;
    bool stdio;
    uint64_t parent_pid, waiter;
    unsigned int mappings, members, stacks;
    struct owned_mapping owned[PROCESS_MAPS];
    uint64_t entries, fault_vector, fault_address, fault_error;
};
struct process *process_create(void);
bool process_map(struct process *p, uint64_t address, bool writable, bool executable, const void *image, unsigned int size);
bool process_stack(struct process *p, uint64_t *top);
void process_terminate(struct process *p);
void process_reap(void);
int64_t process_wait(uint64_t pid);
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
