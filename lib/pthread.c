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

static void join_slot_add(pthread_t tid, pthread_t *tidptr);

static void thread_entry(void *arg) {
    thread_trampoline_t *tramp = (thread_trampoline_t *)arg;
    void *(*start_routine)(void *) = tramp->start_routine;
    void *routine_arg = tramp->arg;
    /* Do not free stack_base here: this code is still running on it. */
    free(tramp);
    pthread_exit(start_routine(routine_arg));
}

/*
 * The child of clone() resumes at the `ret` of syscall() with rsp set to the
 * requested child stack, so the return address must already be on that stack.
 * The trampoline pointer is passed as clone's fifth argument (r8) because
 * CLONE_SETTLS is not set: the kernel leaves it in r8 and this function reads
 * it as its fifth argument.
 */
static void thread_start(void *a1, void *a2, void *a3, void *a4, void *tramp) {
    (void)a1; (void)a2; (void)a3; (void)a4;
    thread_entry(tramp);
    _exit(0);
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

    /* rsp for the child's `ret`: [child_stack - 16] is the entry address and
     * after the ret rsp = child_stack - 8, which satisfies the C ABI
     * (rsp % 16 == 8) for thread_start. */
    ((unsigned long *)(child_stack - 16))[0] = (unsigned long)thread_start;

    int tid = syscall(SYS_clone, flags, child_stack - 16, (long)thread, (long)thread, (long)tramp, 0);
    if (tid < 0) { free(stack); free(tramp); return -1; }

    if (tid == 0) {
        thread_entry(tramp);
        _exit(0);
    }

    join_slot_add((pthread_t)tid, thread);
    return 0;
}

/* pthread_join gets the tid by value, but the kernel clears and wakes the
 * caller's pthread_t storage on thread exit (CLONE_CHILD_CLEARTID). Keep a
 * registry from tid to that storage so join can wait on the right address. */
#define MAX_JOIN_SLOTS 64
typedef struct { pthread_t tid; pthread_t *tidptr; int used; } join_slot_t;
static join_slot_t join_slots[MAX_JOIN_SLOTS];

static void join_slot_add(pthread_t tid, pthread_t *tidptr) {
    for (int i = 0; i < MAX_JOIN_SLOTS; i++) {
        if (!join_slots[i].used) {
            join_slots[i].used = 1;
            join_slots[i].tid = tid;
            join_slots[i].tidptr = tidptr;
            return;
        }
    }
}

int pthread_join(pthread_t thread, void **retval) {
    (void)retval;
    join_slot_t *slot = 0;
    for (int i = 0; i < MAX_JOIN_SLOTS; i++) {
        if (join_slots[i].used && join_slots[i].tid == thread) { slot = &join_slots[i]; break; }
    }
    if (!slot) return 0;
    while (*(volatile pthread_t *)slot->tidptr == thread) {
        syscall(SYS_futex, (long)slot->tidptr, 0, thread, 0, 0, 0);
    }
    slot->used = 0;
    return 0;
}

void pthread_exit(void *retval) {
    (void)retval;
    _exit(0);
}
