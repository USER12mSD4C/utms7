#include "../../lib/libc.h"
extern int install_run(int argc, char** argv);
int uz_puts(const char* s){ write(1,s,strlen(s)); return 0; }
int uz_fmt2(char* buf, unsigned long n, const char* fmt, const char* a, const char* b){ return snprintf(buf, n, fmt, a, b); }
int uz_write_grub_cfg(int fd){
    const char* cfg =
        "set timeout=5\n"
        "set default=0\n"
        "insmod part_gpt\n"
        "insmod fat\n"
        "insmod multiboot2\n"
        "search --no-floppy --file --set=root /boot/kernel.bin\n"
        "menuentry \"UTMS7 (installed)\" {\n"
        "    multiboot2 /boot/kernel.bin\n"
        "    module2 /modules/init.bin init\n"
        "    module2 /modules/sfsh.bin sfsh\n"
        "    module2 /modules/udisk.bin udisk\n"
        "    module2 /modules/lsblk.bin lsblk\n"
        "    module2 /modules/mount.bin mount\n"
        "    module2 /modules/umount.bin umount\n"
        "    module2 /modules/mkfs.bin mkfs\n"
        "    module2 /modules/netd.bin netd\n"
        "    module2 /modules/ifconfig.bin ifconfig\n"
        "    module2 /modules/ip.bin ip\n"
        "    module2 /modules/ping.bin ping\n"
        "    module2 /modules/drmsmoke.bin drmsmoke\n"
        "    module2 /modules/install.bin install\n"
        "    boot\n"
        "}\n";
    return (int)write(fd, cfg, strlen(cfg));
}
int main(int argc, char** argv){ return install_run(argc, argv); }
