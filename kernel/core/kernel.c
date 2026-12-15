#include "../drivers/gpu/drm.h"
#include "../../adders/ski.h"
#include "memory.h"
#include "../../include/string.h"
#include "../../include/multiboot2.h"
#include "vfs.h"
#include "bootinfo.h"
#include "../drivers/input/keyboard.h"

//rest in peace Terry

void (*kernel_idle_hook)(void);

static u8 multiboot_info_copy[8192] __attribute__((aligned(16)));
u64 multiboot_info_ptr = 0;

void kernel_main(void *mb_info) {
print("UTMS7: kernel entered\n");
    multiboot2_info_header_t* hdr = (multiboot2_info_header_t*)mb_info;
    u32 sz = hdr->total_size;
    if (sz > sizeof(multiboot_info_copy)) sz = sizeof(multiboot_info_copy);
    memcpy(multiboot_info_copy, mb_info, sz);
    multiboot_info_ptr = (u64)multiboot_info_copy;

bootinfo_parse_multiboot2((u64)multiboot_info_copy);
drm_set_boot_framebuffer();
drm_init();
extern int zram_init(u64 max_bytes);
    zram_init(256ULL * 1024 * 1024);

print_clear();
    print("hello world, UTMS7 is booting...\n");

ski((u64)multiboot_info_copy);

    while (1) {
        if (kernel_idle_hook) kernel_idle_hook();
        __asm__ volatile ("sti; hlt");
    }
}

static int module_name_match(const char* cmdline, const char* name) {
    if (!cmdline || !name) return 0;

    if (strcmp(cmdline, name) == 0) return 1;

    u64 name_len = strlen(name);
    const char* p = cmdline;

    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;

        const char* start = p;
        while (*p && *p != ' ' && *p != '\t') p++;

        u64 token_len = (u64)(p - start);

        if (token_len == name_len && strncmp(start, name, name_len) == 0) {
            return 1;
        }

        const char* base = start;
        for (const char* q = start; q < start + token_len; q++) {
            if (*q == '/') base = q + 1;
        }

        u64 base_len = (u64)(start + token_len - base);

        if (base_len == name_len && strncmp(base, name, name_len) == 0) {
            return 1;
        }

        if (base_len > name_len && strncmp(base, name, name_len) == 0 && base[name_len] == '.') {
            return 1;
        }
    }

    return 0;
}

int multiboot_get_module(const char* name, u8** start, u32* size) {
    if (multiboot_info_ptr == 0) {
        print("[mb] info_ptr is NULL\n");
        return -1;
    }

    u8* ptr = (u8*)(multiboot_info_ptr + 8);

    while (1) {
        u32 type = *(u32*)ptr;
        u32 tag_size = *(u32*)(ptr + 4);

        if (type == 0 || tag_size == 0) break;

        if (type == 3 && tag_size > 16) {
            u64 mod_start = *(u32*)(ptr + 8);
            u64 mod_end = *(u32*)(ptr + 12);
            const char* cmdline = (const char*)(ptr + 16);

            if (module_name_match(cmdline, name)) {
                *start = (u8*)mod_start;
                *size = (u32)(mod_end - mod_start);
                return 0;
            }
        }

        ptr += (tag_size + 7) & ~7;
    }

    return -1;
}

int get_module_data(const char* name, u8** buf, u32* size) {
    u8* start = NULL;
    u32 sz = 0;
    if (multiboot_get_module(name, &start, &sz) == 0) {
        u8* kbuf = kmalloc(sz);
        if (kbuf) {
            memcpy(kbuf, start, sz);
            *buf = kbuf;
            *size = sz;
            return 0;
        }
    }
    return -1;
}

void multiboot_modules_to_ramfs(void) {
    if (multiboot_info_ptr == 0) return;
    /* /bin must exist before the alias pass below creates /bin/<tool>
     * links; parent-dir creation only ran for the /modules path, so
     * aliases silently failed until init.bin made /bin much later. */
    vfs_mkdir("/bin", 0755);
    u8* ptr = (u8*)(multiboot_info_ptr + 8);
    while (1) {
        u32 type = *(u32*)ptr;
        u32 tag_size = *(u32*)(ptr + 4);
        if (type == 0 || tag_size == 0) break;

        if (type == 3 && tag_size > 16) {
            u64 mod_start = *(u32*)(ptr + 8);
            u64 mod_end = *(u32*)(ptr + 12);
            const char* cmdline = (const char*)(ptr + 16);

            const char* name = cmdline;
            /* If cmdline contains '/', treat it as an install path (relative or absolute).
             * Otherwise, place legacy module2 cmdlines like "init" into /modules/<name>.bin. */
            char path[256];
            if (strchr(name, '/')) {
                if (name[0] == '/') snprintf(path, sizeof(path), "%s", name);
                else snprintf(path, sizeof(path), "/%s", name);
            } else {
                const char* slash = strrchr(cmdline, '/');
                if (slash) name = slash + 1;
                if (name[0] == '\0') {
                    ptr += (tag_size + 7) & ~7;
                    continue;
                }
                const char* dot = strrchr(name, '.');
                if (dot) snprintf(path, sizeof(path), "/modules/%s", name);
                else snprintf(path, sizeof(path), "/modules/%s.bin", name);
                /* also expose as /<name> for legacy init lookup */
            }

            /* create parent dirs */
            for (int i = 1; path[i]; i++) {
                if (path[i] == '/') {
                    char tmp = path[i];
                    path[i] = 0;
                    vfs_mkdir(path, 0755);
                    path[i] = tmp;
                }
            }

            u64 msz = mod_end - mod_start;
            /* Executables need the exec bit or shell PATH resolution
             * (sfsh stat X_OK check) marks every command unresolved. */
            u32 fmode = (strstr(path, ".so") != NULL) ? 0644 : 0755;
            vfs_node_t* node = vfs_open(path, 0x40 | 0x200, fmode);
            if (node) {
                if (node->data && !node->data_external) kfree(node->data);
                node->data = (u8*)(u64)mod_start;
                node->size = msz;
                node->capacity = msz;
                node->data_external = 1;
                vfs_close(node);
            }
            if (path[0] && strncmp(path, "/modules/", 9) == 0) {
                const char* bname = strrchr(path, '/'); bname = bname ? bname + 1 : path;
                /* Executables also get a /bin alias; shared libraries stay in
                 * /modules and are reached through the /lib64 symlinks. */
                if (strstr(bname, ".so") == NULL) {
                    char ap[256]; snprintf(ap, sizeof(ap), "/bin/%s", bname);
                    node = vfs_open(ap, 0x40 | 0x200, 0755);
                    if (node) {
                        if (node->data && !node->data_external) kfree(node->data);
                        node->data = (u8*)(u64)mod_start; node->size = msz; node->capacity = msz; node->data_external = 1;
                        vfs_close(node);
                    }
                    char* dot = strrchr(ap, '.');
                    if (dot && strcmp(dot, ".bin") == 0) {
                        *dot = 0;
                        node = vfs_open(ap, 0x40 | 0x200, 0755);
                        if (node) {
                            if (node->data && !node->data_external) kfree(node->data);
                            node->data = (u8*)(u64)mod_start; node->size = msz; node->capacity = msz; node->data_external = 1;
                            vfs_close(node);
                        }
                    }
                }
            }
        }
        ptr += (tag_size + 7) & ~7;
    }
    /* POSIX layout for any PID 1 replacement or script assuming /bin/sh:
     * point it at the sfsh module when present (kernel-side, so distro
     * images do not each have to ship the alias). */
    if (vfs_resolve_path("/bin/sfsh")) vfs_symlink("/bin/sfsh", "/bin/sh");
}

void shell_print(const char* s) {
    print(s);
}

void shell_print_num(u64 n) {
    printnum(n);
}

void shell_print_hex(u64 n) {
    printhex(n);
}

int shell_register_command(const char* name, int (*func)(int, char**), const char* desc) {
    (void)name; (void)func; (void)desc;
    return 0;
}

int upac_main(int argc, char** argv) {
    (void)argc; (void)argv;
    return 0;
}
