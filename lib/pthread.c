#include "libc.h"
#include "../include/pthread.h"

#define CLONE_VM            0x00000100
#define CLONE_FS            0x00000200
#define CLONE_FILES         0x00000400
#define CLONE_SIGHAND       0x00000800
#define CLONE_THREAD        0x00010000
#define CLONE_SYSVSEM       0x00040000
#define CLONE_SETTLS        0x00080000
#define CLONE_PARENT_SETTID 0x00100000
#define CLONE_CHILD_CLEARTID 0x00200000

typedef struct {
    void *(*start_routine)(void *);
    void *arg;
    void *stack_base;
} thread_trampoline_t;

static void thread_entry(void *arg) {
    thread_trampoline_t *tramp = (thread_trampoline_t *)arg;
    void *(*start_routine)(void *) = tramp->start_routine;
    void *routine_arg = tramp->arg;
    free(tramp->stack_base);
    free(tramp);
    pthread_exit(start_routine(routine_arg));
}

int pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start_routine) (void *), void *arg) {
    (void)attr;

    size_t stack_size = 64 * 1024;
    void *stack = malloc(stack_size);
    if (!stack) return -1;

    thread_trampoline_t *tramp = (thread_trampoline_t *)malloc(sizeof(thread_trampoline_t));
    if (!tramp) { free(stack); return -1; }

    tramp->start_routine = start_routine;
    tramp->arg = arg;
    tramp->stack_base = stack;

    unsigned long child_stack = (unsigned long)stack + stack_size;
    child_stack &= ~0xFUL;

    unsigned long flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD | CLONE_SYSVSEM;
    flags |= CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;

    int tid = syscall(SYS_clone, flags, child_stack, (long)thread, (long)thread, 0, 0);
    if (tid < 0) { free(stack); free(tramp); return -1; }

    if (tid == 0) {
        thread_entry(tramp);
        _exit(0);
    }

    return 0;
}

int pthread_join(pthread_t thread, void **retval) {
    (void)retval;
    syscall(SYS_futex, (long)&thread, 0, thread, 0, 0, 0);
    return 0;
}

void pthread_exit(void *retval) {
    (void)retval;
    _exit(0);
}
