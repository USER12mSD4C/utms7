#include "../../include/config_mods.h"
X("paging",     paging_init,     1)
X("sched",      sched_init,      1)
X("syscalls",   syscall_init,    1)
X("PCI",        pci_init,        1)
#ifdef CONFIG_DRM
X("drm late",   drm_late_init,   0)
#endif
X("disk",       disk_init,       1)
#if defined(CONFIG_PS2_MOUSE) && !defined(INIT_SKIP_PS2_MOUSE)
X("mouse",      mouse_init_boot, 0)
#endif
#if defined(CONFIG_PS2_KEYBOARD) && !defined(INIT_SKIP_PS2_KEYBOARD)
X("keyboard",   keyboard_init,   0)
#endif
#if defined(CONFIG_EVDEV) && !defined(INIT_SKIP_EVDEV)
X("evdev",      evdev_init, 0)
#endif
#ifdef CONFIG_UDISK
X("udisk",      udisk_init,      1)
#endif
#if defined(CONFIG_USB)
X("usb",        usb_init,        1)
#endif
#if defined(CONFIG_SOUND) && !defined(INIT_SKIP_SOUND)
X("sound",      sound_init,      0)
#endif
X("vfs",        vfs_init,        1)
X("ufs root",   automount_first_ufs, 0)
X("kmod",       kmod_load_all,   0)
X("userspace init", spawn_userspace_init, 0)
X("sched_start",  sched_start,   1)
