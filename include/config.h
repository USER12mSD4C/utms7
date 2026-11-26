/* Generated from .config - do not edit manually */
#ifndef UTMS_CONFIG_H
#define UTMS_CONFIG_H


/* Kernel features */
#define CONFIG_AI_SYSCALLS 1
#define CONFIG_PROCFS 1
#define CONFIG_DEVFS 1

/* Drivers - Graphics */
#define CONFIG_DRM 1
#define CONFIG_I915 1
#define CONFIG_AMDGPU 1
#define CONFIG_AMDGPU_PROBE 1
#define CONFIG_AMDGPU_DIAG 1
/* #undef CONFIG_AMDGPU_FIRMWARE */
/* #undef CONFIG_AMDGPU_GMC */
/* #undef CONFIG_AMDGPU_GEM_VRAM */
/* #undef CONFIG_AMDGPU_SDMA */
/* #undef CONFIG_AMDGPU_COMPUTE */
#define CONFIG_NOUVEAU 1

/* Drivers - Input */
#define CONFIG_PS2_KEYBOARD 1
#define CONFIG_PS2_MOUSE 1
#define CONFIG_EVDEV 1

/* Drivers - Storage */
#define CONFIG_AHCI 1
#define CONFIG_UDISK 1
#define CONFIG_USB 1
#define CONFIG_USB_XHCI 1
#define CONFIG_USB_HID 1
#define CONFIG_USB_STORAGE 1
/* #undef CONFIG_USB_EHCI */
/* #undef CONFIG_USB_OHCI */
/* #undef CONFIG_USB_UHCI */

/* Drivers - Sound (detection only by default) */
#define CONFIG_SOUND 1
#define CONFIG_HDA 1
#define CONFIG_AC97 1

/* Drivers - Net */
#define CONFIG_NET 1
#define CONFIG_E1000 1
#define CONFIG_RTL8139 1

/* Filesystems */
#define CONFIG_UFS 1
#define CONFIG_FAT 1
#define CONFIG_EXT4 1

/* Debug/Diag */
#define CONFIG_I915_DIAG 1
/* Read-only MMIO mapping/snapshot for i915 Gen6 bringup. Default off: no MMIO mapping, no register reads/writes. */
/* #undef CONFIG_I915_MMIO_READONLY */
#define CONFIG_SERIAL_LOG 1

#endif
