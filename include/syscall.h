#ifndef INCLUDE_SYSCALL_H
#define INCLUDE_SYSCALL_H

#include "../include/types.h"

#define SYS_read            0
#define SYS_write           1
#define SYS_open            2
#define SYS_close           3
#define SYS_stat            4
#define SYS_fstat           5
#define SYS_poll            7
#define SYS_lseek           8
#define SYS_mmap            9
#define SYS_mprotect        10
#define SYS_pread64         17
#define SYS_pwrite64        18
#define SYS_getcwd          79
#define SYS_tgkill         234
#define SYS_gettid          186
#define SYS_uname           63

#define SYS_munmap          11
#define SYS_brk             12
#define SYS_rt_sigaction    13
#define SYS_rt_sigprocmask  14
#define SYS_rt_sigtimedwait 128
#define SYS_ioctl           16
#define SYS_access          21
#define SYS_pipe            22
#define SYS_sched_yield     24
#define SYS_dup             32
#define SYS_dup2            33
#define SYS_getpid          39
#define SYS_socket          41
#define SYS_connect         42
#define SYS_accept          43
#define SYS_sendto          44
#define SYS_recvfrom        45
#define SYS_sendmsg         46
#define SYS_recvmsg         47
#define SYS_bind            49
#define SYS_listen          50
#define SYS_clone           56
#define SYS_fork            57
#define SYS_execve          59
#define SYS_exit            60
#define SYS_wait4           61
#define SYS_kill            62
#define SYS_fcntl           72
#define SYS_getcwd          79
#define SYS_chdir           80
#define SYS_rename          82
#define SYS_mkdir           83
#define SYS_rmdir           84
#define SYS_unlink          87
#define SYS_symlink         88
#define SYS_readlink        89
#define SYS_getuid          102
#define SYS_getgid          104
#define SYS_geteuid         107
#define SYS_getegid         108
#define SYS_setuid          105
#define SYS_setgid          106
#define SYS_setreuid        113
#define SYS_setregid        114
#define SYS_setresuid       117
#define SYS_setresgid       119
#define SYS_getppid         110
#define SYS_setpgid         109
#define SYS_arch_prctl      158
#define SYS_tgkill         234
#define SYS_gettid          186
#define SYS_futex           202
#define SYS_getdents64      217
#define SYS_set_tid_address 218
#define SYS_clock_gettime   228
#define SYS_exit_group      231
#define SYS_openat          257
#define SYS_set_robust_list 273
#define SYS_get_robust_list 274
#define SYS_prlimit64       302
#define SYS_getrandom       318
#define SYS_memfd_create    319
#define SYS_execveat        322
#define SYS_statx           332
#define SYS_readlinkat      267
#define SYS_ppoll           271
#define SYS_pselect6        270
#define SYS_faccessat       269
#define SYS_faccessat2      439
#define SYS_openat2         437
#define SYS_close_range     436
#define SYS_pidfd_open      434
#define SYS_pidfd_send_signal 424
#define SYS_waitid          247
#define SYS_socketpair      53
#define SYS_accept4         288
#define SYS_setsockopt      54
#define SYS_getsockopt      55
#define SYS_rseq            334
#define SYS_madvise         28

#define SYS_sendfile        40
#define SYS_fadvise64       221
#define SYS_copy_file_range 326
#define SYS_preadv2         327
#define SYS_pwritev2        328


#define SYS_shutdown        48
#define SYS_getsockname     51
#define SYS_getpeername     52
#define SYS_vfork           58
#define SYS_chroot          66
#define SYS_fchdir          81
#define SYS_fchmod          91
#define SYS_chown           92
#define SYS_fchown          93
#define SYS_lchown          94
#define SYS_getrlimit       97
#define SYS_sysinfo         99
#define SYS_setsid          112
#define SYS_getpgid         121
#define SYS_statfs          137
#define SYS_fstatfs         138
#define SYS_setrlimit       160
#define SYS_fchownat        260
#define SYS_pause           34

/* UTMS-specific syscalls.  These used to occupy 300-322, which collides with
 * Linux syscalls (prlimit64=302, getrandom=318, memfd_create=319, bpf=321,
 * execveat=322).  Moved to 1000+ so Linux binaries can use the real numbers. */
#define uSYS_disk_list      1000
#define uSYS_part_mount     1001
#define uSYS_part_umount    1002
#define uSYS_part_format    1003
#define uSYS_disk_table     1004
#define uSYS_part_create    1005
#define uSYS_part_delete    1006
#define uSYS_ps             1008
#define uSYS_gettime        1009
#define uSYS_clear          1010
#define uSYS_setcolor       1011
#define uSYS_meminfo        1012
#define uSYS_fs_register    1013
#define uSYS_pci_map        1014
#define uSYS_pci_unmap      1015
#define uSYS_irq_register   1016
#define uSYS_irq_wait       1017
#define uSYS_ioport_in      1018
#define uSYS_ioport_out     1019
#define uSYS_sleep          1020
#define uSYS_setpgid        1021
#define uSYS_set_term_pgid  1022

/* Microkernel groundwork: small fixed-size message channels. */
#define uSYS_chan_create    1090
#define uSYS_chan_send      1091
#define uSYS_chan_recv      1092
#define uSYS_chan_close     1093

/* UTMS math/sort fast paths.  The algorithms live in Wand
 * (kernel/core/math_fast.w); these syscalls are only bounded, checked entry
 * points.  1007 stays reserved and 1035+ are free. */
#define uSYS_sort_u32       1023
#define uSYS_sort_i32       1024
#define uSYS_sort_pairs     1025
#define uSYS_vec_add_i32    1026
#define uSYS_vec_sub_i32    1027
#define uSYS_vec_scale_i32  1028
#define uSYS_vec_dot_i64    1029
#define uSYS_vec_max_i32    1030
#define uSYS_vec_relu_i32   1031
#define uSYS_matvec_i32     1032
#define uSYS_vec_sum_i64    1033
#define uSYS_ai_dot_i32     1035
#define uSYS_ai_sum_u32     1036
#define uSYS_ai_axpy_i32    1037
#define uSYS_ai_vec_mul_i32 1038
#define uSYS_ai_vec_fill_i32 1039
#define uSYS_ai_argmax_i32  1040
#define uSYS_ai_matmul_i32  1041
#define uSYS_ai_transpose_i32 1042
#define uSYS_ai_rmsnorm_i32 1043

/* Handle-based AI tensor/buffer ABI (f16/int8/int4 ready, f32 accum local). */
#define uSYS_ai_buf_create    1050
#define uSYS_ai_buf_destroy   1051
#define uSYS_ai_buf_write     1052
#define uSYS_ai_buf_read      1053
#define uSYS_ai_buf_fill_f16  1054
#define uSYS_ai_gemm_f16_f32  1055
#define uSYS_ai_rmsnorm_f16   1056
#define uSYS_ai_softmax_f16   1057
#define uSYS_ai_silu_mul_f16  1058
#define uSYS_ai_add_f16       1059
#define uSYS_ai_emb_f16       1060
#define uSYS_ai_argmax_f16    1061
#define uSYS_ai_buf_load_file 1062
#define uSYS_ai_buf_info      1063
#define uSYS_ai_gemv_q8_f16   1064
#define uSYS_ai_gemv_q4_f16   1065
#define uSYS_ai_rope_f16      1066
#define uSYS_ai_rmsnorm_f16_inplace 1067
#define uSYS_ai_cross_entropy_f16 1068
#define uSYS_ai_adam_step_f16     1069
#define uSYS_ai_kv_copy_f16       1070
#define uSYS_ai_rope_f16_inplace  1071
#define uSYS_ai_gemv_q8_f16_gs    1072
#define uSYS_ai_gemv_q4_f16_gs    1073
#define uSYS_ai_gemv_q8_f16_gs_file 1074
#define uSYS_ai_gemv_q4_f16_gs_file 1075
/* Generic any-size / SNN / training */
#define uSYS_ai_buf_attach_file   1076  /* attach file region to buffer handle (paged/windowed) */
#define uSYS_ai_buf_set_window    1077  /* set active window offset for paged buffer */
#define uSYS_ai_snn_lif_step_f16  1078  /* LIF neuron step: v,s_out = lif(v_in,spike_in,w,params) */
#define uSYS_ai_snn_encode_rate_f16 1079 /* rate/poisson-like encode */
#define uSYS_ai_grad_accum_f16    1080  /* grad += grad_chunk */
#define uSYS_ai_sgd_step_f16      1081  /* w -= lr*grad */
#define uSYS_ai_buf_copy          1082
#define uSYS_ai_tanh_f16          1084
#define uSYS_ai_sigmoid_f16       1085
#define uSYS_ai_lstm_step_f16     1086  /* basic LSTM cell step */
#define uSYS_ai_gru_step_f16      1087  /* basic GRU cell step */
#define uSYS_ai_conv1d_f16        1088  /* simple conv1d */
#define uSYS_ai_snn_synapse_f16   1089  /* current += w*spike */  /* buffer-to-buffer copy */
#define uSYS_ai_fill_f32_as_f16   1083  /* fill f16 buffer from f32 bits scalar */

#define AI_DTYPE_F16  1
#define AI_DTYPE_I8   2
#define AI_DTYPE_I4   3
#define AI_DTYPE_F32  4

typedef struct {
    u64 rax;
    u64 rdi;
    u64 rsi;
    u64 rdx;
    u64 r10;
    u64 r8;
    u64 r9;
    u64 r15;
    u64 r14;
    u64 r13;
    u64 r12;
    u64 rbx;
    u64 rbp;
    u64 rcx;
    u64 r11;
    u64 user_rsp;
} __attribute__((packed)) syscall_frame_t;

typedef syscall_frame_t trap_frame_t;

#define SYS_sync 162
#define SYS_fsync 74
#define SYS_truncate 76
#define SYS_ftruncate 77
#define SYS_fdatasync 75
#endif

#ifndef O_NONBLOCK
#define O_NONBLOCK 0x800
#endif
#ifndef EAGAIN
#define EAGAIN 11
#endif
