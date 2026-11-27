#include "../include/types.h"

int kmod_call_entry(u64 entry) {
    int (*fn)(void) = (int (*)(void))entry;
    return fn();
}

/* C symbol resolver - avoids wand2c extern-fn-address codegen fragility. */
extern void *kmalloc(u64);
extern void kfree(void*);
extern void *memset(void*, int, u64);
extern void *memcpy(void*, const void*, u64);
extern int memcmp(const void*, const void*, u64);
extern int strcmp(const char*, const char*);
extern int strncmp(const char*, const char*, u64);
extern u64 strlen(const char*);
extern char *strcpy(char*, const char*);
extern char *strncpy(char*, const char*, u64);
extern char *strchr(const char*, int);
extern char *strrchr(const char*, int);
extern char *strstr(const char*, const char*);
extern char *strcat(char*, const char*);
extern int sprintf(char*, const char*, ...);
extern int snprintf(char*, u64, const char*, ...);
extern void print(const char*);
extern void printnum(u64);
extern void printhex(u64);
extern void print_clear(void);
extern void print_setcolor(u8, u8);
extern void print_char(char);
extern int disk_read(u32, void*);
extern int disk_write(u32, const void*);
extern int disk_set_disk(int);
extern u64 disk_get_sectors(u8);
extern u64 memory_used(void);
extern u64 memory_free(void);
extern int vfs_read_entire(const char*, u8**, u32*);
extern int vfs_write_entire(const char*, const void*, u32);
extern int vfs_read(int, void*, u32);
extern int vfs_write(int, const void*, u32);
extern int vfs_open(const char*, u32);
extern int vfs_close(int);
extern int vfs_stat(const char*, void*);
extern int vfs_mkdir(const char*, u32);
extern int vfs_exists(const char*);
extern int vfs_isdir(const char*);
extern int vfs_readdir(const char*, void*, u32*);
extern int vfs_unlink(const char*);
extern int vfs_rmdir(const char*);
extern int paging_map(u64, u64, u64);
extern int mmio_register(u64, u64);
extern u32 pci_read_config(u8, u8, u8, u16);
extern int pci_write_config(u8, u8, u8, u16, u32);
extern int netdev_receive(void*, const void*, u16);
extern int netdev_register(void*);
extern int idt_register_irq(u8, u64);
extern int irq_unmask(u8);
extern int udisk_add_partition(u8, u32, u32, u8, u8*);

typedef struct { const char *name; u64 addr; } ksym_t;
#define K(n) { #n, (u64)(void*)n }
static const ksym_t ksyms[] = {
    K(kmalloc),K(kfree),K(memset),K(memcpy),K(memcmp),
    K(strcmp),K(strncmp),K(strlen),K(strcpy),K(strncpy),
    K(strchr),K(strrchr),K(strstr),K(strcat),K(sprintf),K(snprintf),
    K(print),K(printnum),K(printhex),K(print_clear),K(print_setcolor),K(print_char),
    K(disk_read),K(disk_write),K(disk_set_disk),K(disk_get_sectors),
    K(memory_used),K(memory_free),
    K(vfs_read_entire),K(vfs_write_entire),K(vfs_read),K(vfs_write),
    K(vfs_open),K(vfs_close),K(vfs_stat),
    K(vfs_mkdir),K(vfs_exists),K(vfs_isdir),K(vfs_readdir),K(vfs_unlink),K(vfs_rmdir),
    K(paging_map),K(mmio_register),K(pci_read_config),K(pci_write_config),
    K(netdev_receive),K(netdev_register),K(idt_register_irq),K(irq_unmask),
    K(udisk_add_partition),
    {0,0}
};
#undef K

u64 kmod_ksym_addr(const char *name) {
    if (!name) return 0;
    for (const ksym_t *s = ksyms; s->name; s++) {
        const char *a = name, *b = s->name;
        while (*a && *b && *a == *b) { a++; b++; }
        if (*a == 0 && *b == 0) return s->addr;
    }
    return 0;
}
