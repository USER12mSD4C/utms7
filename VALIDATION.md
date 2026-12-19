# UTMS7 validation matrix

Status per feature: QEMU (emulated) and HW (user's T420 / other real
machines). 1.8 gate = every row ✓ on HW for at least the T420.

Scale target (user, 2026-12-15): RAM and UFS must work with space
above 100 TB without problems. Current ceilings: RAM phys_cap clamp
64 GiB in ski.c (identity window via PML4[0] PDPT tops at 512 GiB;
beyond needs a high-VA phys window instead of phys-as-VA); UFS block
numbers u32 x 4 KiB blocks = 16 TiB max (needs a 64-bit block-pointer
format change for >100 TB).

| Area | QEMU | HW (T420) | Notes |
|---|---|---|---|
| BIOS boot + display (BIOS swap) | ✓ | ✓ user-reported | resolution reported perfect |
| i915 gen6 modeset | ✓ (std VGA fallback path) | reportedly good (user) | retest in progress on 1.7.14 dual image |
| AHCI internal SATA disk | ✓ | ✓ TOSHIBA MQ01ABD050 identified (photo) | unconditional COMRESET + retries + diagnostics (1.7.14+) |
| USB mass-storage stick | ✓ EHCI bulk-only driver in Wand (kernel/drivers/usb/ehci.w): enumeration, BOT/SCSI READ/WRITE(10), registers as sdX dtype 3 — QEMU usb-ehci+usb-storage PASS t329 (EHCIUSBSMOKE PASS, sector0 byte-verified), write path t330/t333 (EHCIWRITE PASS: last-sector write/readback/restore host-verified); xHCI bulk path also exists in C | pending (T420 sticks; EHCI is the T420's only USB2 host) | EHCI QH endpoint-number field is bits11:8 (bit7=INACTIVATE); qTD retirement writes Halted alone with no error bits = success; PORTSC speed bits unreliable (QEMU reads 0) — trust endpoint maxpacket |
| Audio (HDA playback) | ✓ Intel HDA driver in Wand (kernel/drivers/sound/hda.w): immediate-command verb engine, widget walk (DAC->pin path unmute), SDO0 cyclic DMA stream — QEMU intel-hda+hda-duplex PASS t331/t332 (HDAAUDIOPASS, LPIB advancing, 440 Hz tone captured in WAV audiodev at ±5999) | pending (T420 HDA codec) | SD_CTL bit1=RUN (bit0=SRST); immediate cmd regs IC 0x60/IR 0x64/IRS 0x68 (write BUSY to trigger); widget type at caps bits23:20 (0=AUD_OUT,4=PIN); QEMU root NODE_COUNT unreliable — scan nodes; SET_STREAM_FORMAT verb 0x200 takes raw AC_FMT |
| Xorg + dwm session | ✓ | pending (tar unpack triggers; completion unconfirmed) | /xorg via stick mount OR ESP tar module (1.7.20) |
| Wayland (wlcomp/wyoWM path) | ✓ client/compositor + KMS dumb-bo presentation PASS (t296); EGL-Wayland client (Mesa llvmpipe) renders through wlcomp over zwp_linux_dmabuf PASS (t317: EWLWAYLAND PASS, 3 dmabuf frames blitted to 640x480 scanout) | ✗ | wlcomp.w: dmabuf v4 + get_default/surface_feedback (format_table/main_device/tranche), params create/create_immed over PRIME fds, KMS dumb-bo scanout with fb0 fallback |
| Mesa / GLES2 | ✓ EGL surfaceless + EGL/GBM llvmpipe render+swap+readpixels PASS (t286); legacy KMS console presentation PASS (t295); EGL-Wayland window surface via dmabuf feedback PASS (t317) | ✗ | host Mesa 26.1.8 closure staged by SONAME (`~/experiment/utms7-harness/mkmesa.sh`); libdrm enumeration needs host-shaped sysfs (char symlinks, PCI uevent PCI_SLOT_NAME, /sys/bus/pci/devices) + chrdev stat rdev 226:x via newfstatat/statx — all in-kernel now (v1.7.34); GBM bo_map EINVAL is host-identical Mesa behavior |
| AMD (RX570/Vega/APU) modeset | probe-only | ✗ | DCE11 swap config-gated, unvalidated |
| NVIDIA (5070/1080 Ti) | identify-only | ✗ | never touches MMIO on unsupported |
| UFS journal + quotas + umount-commit | ✓ probes + interactive umount/remount cycle PASS v1.7.30 | n/a (no hw rootfs yet) | P0 root cause was umount applets ignoring argv (unmounted "/"), fixed v1.7.30 |
| ext4 RW | partial+ (2.3 MiB file create/write/readback-clean, fsck clean; abrupt-death leaves 1-block bitmap tear, no journal replay in ext4.w) | ✗ | deprioritized per comrun7 user 2026-12-15; UFS is the contract. v1.7.32: depth-1 extent-tree growth in ext4.w (writes previously died at 4 non-contiguous extents, ~1.09 MB into a new file) + guest cp fixed (libc opendir ENOTDIR check) |
| Threads/futex/epoll/eventfd/DRM-events/PRIME | ✓ combined PASS v1.7.30 (THR 80000, INO, DRMEV prime roundtrip) | n/a | — |
| inotify | ✓ minimal | n/a | — |
| Credentials/DAC/kill perms | ✓ | shell-level ✓ user | — |
| SMP | ✗ BSP only | ✗ | cpuinfo reports hw topology; 1 CPU runs |
| Suspend/resume | ✗ | ✗ | 2.0 gate |
| Network daily use | basic | ✗ | unvalidated |
| python3 (real binary) | ✓ script + sqlite3 in-memory create/insert/select ([(42,)]), clean exit 0 (QEMU guest, host python3.14 staged) | ✗ hw | late-init crash root-caused: sys_mremap mapped copies at heap_end -> glibc allocated inside them; rewritten + probe-verified |
| PAM (real libpam + pam_unix.so) | ✓ pam_authenticate rc=0 correct pw / rc=7 wrong pw, acct_mgmt rc=0 (QEMU guest, host pam_unix + /sbin/unix_chkpwd helper staged) | ✗ hw | found+fixed en route: cred_target_ok root inversion (root setuid always EPERM), close_range rejected CLOSE_RANGE_UNSHARE, TCGETS succeeded on pipes (isatty(0)=1 broke unix_chkpwd guard), /dev/dri/card0 typed FILE (DRM ioctls ENOTTY), static-binary VA overlay aliasing kernel BSS under user CR3 (i915_present/gem wrapped in kcr3) |
| Realtek RTW89 WiFi (PCIe) | ✗ todo | ✗ | not implemented; driver target added 2026-12-15 (RTW89 = Realtek WiFi 6/6E/7 PCIe family) |
| RAM usage | kernel span ~3.3 MiB | ✓ <4 MiB class | modules/rootfs extra by design |
| Long soak stability | ✓ interactive shell (prompt/uname/ls/echo cycles) | pending retest on 1.7.30 dual | '{KKK' spew root-caused+fixed v1.7.30 (recursive fault via VGA write + zram/copy_from_user demand-load + PMM kcr3 memsets); comrun7 m4-35 clean on 1.7.30 |

Open anomaly (v1.7.32, t286 only): one `[kfree bad magic ptr=0x34306220 owner_ra≈gem_backing_alloc_domain]` printed at the shell prompt after the GBM probe exited; kfree safely rejected it and the guest was unaffected. Not reproduced in t282–t285 boots; root cause TBD (suspect a stale token/ptr freed on GEM teardown).
