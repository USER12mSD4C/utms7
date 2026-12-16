#ifndef LIBC_H
#define LIBC_H

#include <stddef.h>
#include <stdarg.h>
#include <stdint.h>
#include "../include/types.h"
#include "../include/syscall.h"

#ifndef NULL
#define NULL ((void*)0)
#endif

#ifndef O_RDONLY
#define O_RDONLY   0x000
#define O_WRONLY   0x001
#define O_RDWR     0x002
#define O_CREAT    0x040
#define O_TRUNC    0x200
#define O_APPEND   0x400
#endif

#define LONG_MAX  9223372036854775807L
#define LONG_MIN  (-LONG_MAX - 1L)
#define LLONG_MAX 9223372036854775807LL
#define LLONG_MIN (-LLONG_MAX - 1LL)
#define ULONG_MAX 18446744073709551615UL
#define ULLONG_MAX 18446744073709551615ULL

typedef long ssize_t;
typedef long off_t;
typedef long time_t;

#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#define RAND_MAX 32767

extern int errno;

struct timespec {
    long tv_sec;
    long tv_nsec;
};

struct stat {
    u64 st_dev;
    u64 st_ino;
    u64 st_nlink;
    u32 st_mode;
    u32 st_uid;
    u32 st_gid;
    u32 __pad0;
    u64 st_rdev;
    u64 st_size;
    long st_blksize;
    long st_blocks;
    struct timespec st_atim;
    struct timespec st_mtim;
    struct timespec st_ctim;
    long __unused[3];
} __attribute__((packed));

struct linux_dirent64 {
    u64 d_ino;
    u64 d_off;
    u16 d_reclen;
    u8  d_type;
    char d_name[];
} __attribute__((packed));

typedef struct _FILE {
    int fd;
    int eof;
    int error;
} FILE;

extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

long syscall(long num, long a1, long a2, long a3, long a4, long a5, long a6);

int open(const char *path, int flags, ...);
int close(int fd);
ssize_t read(int fd, void *buf, size_t count);
ssize_t write(int fd, const void *buf, size_t count);
off_t lseek(int fd, off_t offset, int whence);
int stat(const char *path, struct stat *buf);
int fstat(int fd, struct stat *buf);
int dup(int oldfd);
int dup2(int oldfd, int newfd);
int ioctl(int fd, unsigned long request, void *arg);
void *mmap(void *addr, size_t length, int prot, int flags, int fd, off_t offset);
int munmap(void *addr, size_t length);
int mkdir(const char *path, int mode);
int rmdir(const char *path);
int unlink(const char *path);
int symlink(const char *target, const char *linkpath);
int readlink(const char *path, char *buf, size_t size);
int rename(const char *old, const char *new_path);
int chdir(const char *path);
char *getcwd(char *buf, size_t size);
int fs_register(const char* name);

void *malloc(size_t size);
void *calloc(size_t nmemb, size_t size);
void *realloc(void *ptr, size_t size);
void free(void *ptr);

char *strcpy(char *dest, const char *src);
char *strncpy(char *dest, const char *src, size_t n);
char *strcat(char *dest, const char *src);
char *strncat(char *dest, const char *src, size_t n);
int strcmp(const char *s1, const char *s2);
int strncmp(const char *s1, const char *s2, size_t n);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
char *strstr(const char *haystack, const char *needle);
size_t strlen(const char *s);
char *strdup(const char *s);
char *strtok(char *str, const char *delim);

void *memcpy(void *dest, const void *src, size_t n);
void *memmove(void *dest, const void *src, size_t n);
void *memset(void *s, int c, size_t n);
int memcmp(const void *s1, const void *s2, size_t n);
void *memchr(const void *s, int c, size_t n);

int isalnum(int c);
int isalpha(int c);
int isdigit(int c);
int isxdigit(int c);
int isspace(int c);
int isupper(int c);
int islower(int c);
int isprint(int c);
int ispunct(int c);
int iscntrl(int c);
int isgraph(int c);
int isascii(int c);
int toupper(int c);
int tolower(int c);
int toascii(int c);

long strtol(const char *nptr, char **endptr, int base);
unsigned long strtoul(const char *nptr, char **endptr, int base);
long long strtoll(const char *nptr, char **endptr, int base);
unsigned long long strtoull(const char *nptr, char **endptr, int base);
double strtod(const char *nptr, char **endptr);
int atoi(const char *nptr);
long atol(const char *nptr);
double atof(const char *nptr);

void srand(unsigned int seed);
int rand(void);

void *bsearch(const void *key, const void *base, size_t nmemb, size_t size, int (*compar)(const void *, const void *));
void qsort(void *base, size_t nmemb, size_t size, int (*compar)(const void *, const void *));

void abort(void);
void exit(int status);

FILE *fopen(const char *path, const char *mode);
int fclose(FILE *stream);
size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream);
size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream);
int fgetc(FILE *stream);
int fputc(int c, FILE *stream);
char *fgets(char *s, int size, FILE *stream);
int fputs(const char *s, FILE *stream);
int getchar(void);
int putchar(int c);
int puts(const char *s);
int fflush(FILE *stream);
int fseek(FILE *stream, long offset, int whence);
long ftell(FILE *stream);
void rewind(FILE *stream);
int feof(FILE *stream);
int ferror(FILE *stream);
void clearerr(FILE *stream);
int ungetc(int c, FILE *stream);

int printf(const char *fmt, ...);
int sprintf(char *str, const char *fmt, ...);
int snprintf(char *str, size_t size, const char *fmt, ...);
int fprintf(FILE *stream, const char *fmt, ...);
int vprintf(const char *fmt, va_list args);
int vsprintf(char *str, const char *fmt, va_list args);
int vsnprintf(char *str, size_t size, const char *fmt, va_list args);
int vfprintf(FILE *stream, const char *fmt, va_list args);
int scanf(const char *fmt, ...);
int sscanf(const char *str, const char *fmt, ...);
int fscanf(FILE *stream, const char *fmt, ...);
int vscanf(const char *fmt, va_list args);
int vsscanf(const char *str, const char *fmt, va_list args);
int vfscanf(FILE *stream, const char *fmt, va_list args);

int fork(void);
int execve(const char *path, char *const argv[], char *const envp[]);
int execvp(const char *file, char *const argv[]);
int waitpid(int pid, int *status, int options);
void _exit(int status);
int getpid(void);
int getppid(void);
unsigned int sleep(unsigned int seconds);
int kill(int pid, int sig);

extern char **environ;
char *getenv(const char *name);
int putenv(char *string);
int setenv(const char *name, const char *value, int overwrite);
void unsetenv(const char *name);

time_t time(time_t *tloc);
unsigned int getticks(void);

int disk_list(void* disks, int max);
int partition_mount(const char* dev, const char* point);
int partition_umount(const char* point);
int partition_format(const char* dev, const char* fstype);
int disk_create_table(const char *dev, int gpt);
int partition_create(const char *dev, unsigned long size_mb, int type);
int partition_delete(const char *dev);

int socket(int domain, int type, int protocol);
int connect(int sockfd, unsigned int ip, unsigned short port);
ssize_t send(int sockfd, const void *buf, size_t len, int flags);
ssize_t recv(int sockfd, void *buf, size_t len, int flags);
int close_socket(int sockfd);

void clear_screen(void);
void set_color(int fg, int bg);

// UTMS Wand-backed sort/math fast paths.  Return the element count on
// success or a negative errno on failure.
long utms_sort_u32(unsigned int* a, unsigned int n);
long utms_sort_i32(int* a, unsigned int n);
long utms_sort_pairs(unsigned long long* keys, unsigned int* vals,
                     unsigned int n);
long utms_vec_add_i32(const int* a, const int* b, int* out, unsigned int n);
long utms_vec_sub_i32(const int* a, const int* b, int* out, unsigned int n);
long utms_vec_scale_i32(const int* a, int scale, int* out, unsigned int n);
long utms_vec_relu_i32(const int* a, int* out, unsigned int n);
long utms_vec_dot_i64(const int* a, const int* b, unsigned int n, long long* out);
long utms_vec_sum_i64(const int* a, unsigned int n, long long* out);
long utms_vec_max_i32(const int* a, unsigned int n, int* out);
long utms_matvec_i32(const int* mat, const int* vec, int* out,
                     unsigned int rows, unsigned int cols);

#define AF_UNIX 1
#define AF_INET 2
#define SOCK_STREAM 1
#define SOCK_DGRAM 2

struct sockaddr_un {
    u16 sun_family;
    char sun_path[108];
};

struct sockaddr_in {
    u16 sin_family;
    u16 sin_port;
    u32 sin_addr;
};

int bind(int fd, const void *addr, int addrlen);
int listen(int fd, int backlog);
int accept(int fd, void *addr, int *addrlen);

typedef enum {
    PARTITION_NONE = 0,
    PARTITION_UFS,
    PARTITION_FAT32,
    PARTITION_EXT4,
    PARTITION_UNKNOWN
} partition_type_t;

typedef struct {
    u8 present;
    u8 disk_num;
    u8 partition_num;
    u64 start_lba;
    u64 end_lba;
    u64 size;
    u32 type;
    char name[32];
} __attribute__((packed)) partition_info_t;

typedef struct {
    u8 present;
    u8 disk_num;
    char model[41];
    u64 total_sectors;
    u32 sector_size;
    u8 partition_count;
    partition_info_t partitions[16];
    u8 is_gpt;
} __attribute__((packed)) disk_info_user_t;

typedef struct _DIR {
    int fd;
    int buf_pos;
    int buf_end;
    char buf[1024];
} DIR;

DIR *opendir(const char *name);
struct linux_dirent64 *readdir(DIR *dirp);
int closedir(DIR *dirp);

void perror(const char *s);
char *strerror(int errnum);
int isatty(int fd);
int access(const char *pathname, int mode);

unsigned int getuid(void);
unsigned int geteuid(void);
unsigned int getgid(void);
unsigned int getegid(void);

#define F_GETFL 3
#define F_SETFL 4
int fcntl(int fd, int cmd, ...);

extern char *optarg;
extern int optind, opterr, optopt;
int getopt(int argc, char *const argv[], const char *optstring);

struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
};

struct tm *gmtime_r(const time_t *timep, struct tm *result);
struct tm *gmtime(const time_t *timep);
struct tm *localtime_r(const time_t *timep, struct tm *result);
struct tm *localtime(const time_t *timep);
time_t mktime(struct tm *tm);
size_t strftime(char *s, size_t max, const char *fmt, const struct tm *tm);

#define SIGINT 2
#define SIGTERM 15
#define SIG_DFL ((sighandler_t)0)
#define SIG_IGN ((sighandler_t)1)
#define SIG_ERR ((sighandler_t)-1)
typedef void (*sighandler_t)(int);
sighandler_t signal(int signum, sighandler_t handler);
int raise(int sig);

#include "../include/termios.h"

#define POLLIN  0x0001
#define POLLOUT 0x0004
struct pollfd {
    int fd;
    short events;
    short revents;
};
int poll(struct pollfd *fds, unsigned long nfds, int timeout);
int tcgetattr(int fd, struct termios *termios_p);
int tcsetattr(int fd, int optional_actions, const struct termios *termios_p);

void *pci_map(int bus, int slot, int func, int bar);
void pci_unmap(void *addr, size_t size);
int irq_register(int irq);
int irq_wait(int irq);
u8 ioport_in8(u16 port);
u16 ioport_in16(u16 port);
u32 ioport_in32(u16 port);
void ioport_out8(u16 port, u8 val);
void ioport_out16(u16 port, u16 val);
void ioport_out32(u16 port, u32 val);
int chroot(const char *path);


long utms_ai_dot_i32(const int* a, const int* b, unsigned int n, int* out);
long utms_ai_sum_u32(const unsigned int* a, unsigned int n, unsigned int* out);
long utms_ai_axpy_i32(int* dst, const int* src, unsigned int n, int a);
long utms_ai_vec_mul_i32(const int* a, const int* b, int* out, unsigned int n);
long utms_ai_vec_fill_i32(int* out, unsigned int n, int v);
long utms_ai_argmax_i32(const int* a, unsigned int n, unsigned int* idx, int* val);
long utms_ai_matmul_i32(const int* a, const int* b, int* out, unsigned int m, unsigned int n, unsigned int k);
long utms_ai_transpose_i32(const int* in, int* out, unsigned int rows, unsigned int cols);
long utms_ai_rmsnorm_i32(const int* in, const int* w, int* out, unsigned int n, int scale);
/* Handle-based f16 tensor ABI (1050-1061) */
long utms_ai_buf_create(unsigned long bytes, int dtype);
long utms_ai_buf_destroy(int h);
long utms_ai_buf_write(int h, unsigned long off, const void* src, unsigned long n);
long utms_ai_buf_read(int h, unsigned long off, void* dst, unsigned long n);
long utms_ai_buf_fill_f16(int h, unsigned long n, unsigned short bits);
long utms_ai_gemm_f16_f32(int ha,int hb,int ho,int m,int n,int k);
long utms_ai_rmsnorm_f16(int hx,int hw,int ho,int n,unsigned short eps_bits);
long utms_ai_softmax_f16(int hx,int ho,int n);
long utms_ai_silu_mul_f16(int hg,int hu,int ho,int n);
long utms_ai_add_f16(int ha,int hb,int ho,int n);
long utms_ai_emb_f16(int htbl,int idx,int ho,int dim);
long utms_ai_argmax_f16(int hx,int n,unsigned int* idx,unsigned short* val_bits);
long utms_ai_buf_load_file(int h, unsigned long off, const char* path, unsigned long file_off, unsigned long n);
long utms_ai_buf_info(int h, unsigned long* bytes, unsigned int* dtype);
long utms_ai_gemv_q8_f16(int hw,int hx,int hs,int ho,int n,int m);
long utms_ai_gemv_q4_f16(int hw,int hx,int hs,int ho,int n,int m);
long utms_ai_rope_f16(int hx,int ho,int n,int pos,unsigned short theta_bits);
long utms_ai_rope_f16_inplace(int hx,int n,int pos,unsigned short theta_bits);
long utms_ai_cross_entropy_f16(int hlogits,int target,int n,int hloss,int hgrad);
long utms_ai_adam_step_f16(int hw,int hg,int hm,int hv,int n,unsigned short lr_bits);
long utms_ai_kv_copy_f16(int hdst,int hsrc,unsigned long dst_off,unsigned long src_off,int n);
long utms_ai_gemv_q8_f16_gs(int hw,int hx,int hs,int ho,int n,int m,int gs);
long utms_ai_gemv_q4_f16_gs(int hw,int hx,int hs,int ho,int n,int m,int gs);
long utms_ai_gemv_q8_f16_gs_file(const char* path,unsigned long file_off,int hx,int hs,int ho,int n,int m,int gs);
long utms_ai_gemv_q4_f16_gs_file(const char* path,unsigned long file_off,int hx,int hs,int ho,int n,int m,int gs);
long utms_ai_buf_attach_file(int h,const char* path,unsigned long file_off,unsigned long win_bytes);
long utms_ai_buf_set_window(int h,unsigned long win_off,unsigned long win_bytes);
long utms_ai_snn_lif_step_f16(int hv,int hI,int hspike_out,int n,unsigned int p1,unsigned int p2);
long utms_ai_snn_encode_rate_f16(int hin,int hout,int n,unsigned short scale_bits,unsigned int seed);
long utms_ai_grad_accum_f16(int hdst,int hsrc,int n);
long utms_ai_sgd_step_f16(int hw,int hg,int n,unsigned short lr_bits);
long utms_ai_buf_copy(int hdst,unsigned long dst_off,int hsrc,unsigned long src_off,unsigned long n);
long utms_ai_tanh_f16(int hx,int ho,int n);
long utms_ai_sigmoid_f16(int hx,int ho,int n);
long utms_ai_lstm_step_f16(int hx,int hh,int hc,int hw,int hu,int hb,int ho,int hco,int n,int ni,int nh);
long utms_ai_snn_synapse_f16(int hI,int hw,int hspike,int n_pre,int n_post);
#endif