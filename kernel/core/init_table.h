X("paging",     paging_init,     1)
X("sched",      sched_init,      1)
X("syscalls",   syscall_init,    1)
X("PCI",        pci_init,        1)
#ifdef CONFIG_DRM
X("drm late",   drm_late_init,   0)
#endif
#if !CONFIG_AHCI_MODULE && !CONFIG_AHCI_WEXP
X("disk",       disk_init,       1)
#else
X("disk",       disk_init,       1)
#endif
#if defined(CONFIG_PS2_MOUSE) && !CONFIG_PS2_MOUSE_MODULE && !CONFIG_PS2_MOUSE_WEXP
X("mouse",      mouse_init_boot, 0)
#endif
#if defined(CONFIG_PS2_KEYBOARD) && !CONFIG_PS2_KEYBOARD_MODULE && !CONFIG_PS2_KEYBOARD_WEXP
X("keyboard",   keyboard_init,   0)
#endif
#if defined(CONFIG_EVDEV) && !CONFIG_EVDEV_MODULE && !CONFIG_EVDEV_WEXP
X("evdev",      evdev_init, 0)
#endif
#ifdef CONFIG_UDISK
X("udisk",      udisk_init,      1)
#endif
#if defined(CONFIG_USB) && !CONFIG_USB_XHCI_MODULE && !CONFIG_USB_XHCI_WEXP
X("usb",        usb_init,        1)
#elif defined(CONFIG_USB)
X("usb",        usb_init,        1)
#endif
#if defined(CONFIG_SOUND) && !CONFIG_SOUND_MODULE && !CONFIG_SOUND_WEXP
X("sound",      sound_init,      0)
#endif
X("vfs",        vfs_init,        1)
X("ufs root",   automount_first_ufs, 0)
X("kmod",       kmod_load_all,   0)
X("userspace init", spawn_userspace_init, 0)
X("sched_start",  sched_start,   1)
