# UTMS7 validation matrix

Status per feature: QEMU (emulated) and HW (user's T420 / other real
machines). 1.8 gate = every row ✓ on HW for at least the T420.

| Area | QEMU | HW (T420) | Notes |
|---|---|---|---|
| BIOS boot + display (BIOS swap) | ✓ | ✓ user-reported | resolution reported perfect |
| i915 gen6 modeset | ✓ (std VGA fallback path) | reportedly good (user) | retest in progress on 1.7.14 dual image |
| AHCI internal SATA disk | ✓ | ✓ TOSHIBA MQ01ABD050 identified (photo) | unconditional COMRESET + retries + diagnostics (1.7.14+) |
| USB mass-storage stick | ✗ never tested | ✗ no xHCI on T420 (EHCI only, no driver) | Xorg tree now also ships as ESP tar module (1.7.20) bypassing USB storage |
| Xorg + dwm session | ✓ | pending (tar unpack triggers; completion unconfirmed) | /xorg via stick mount OR ESP tar module (1.7.20) |
| Wayland (wlcomp/wyoWM path) | ✓ client/compositor | ✗ | GLES2/Mesa absent — see below |
| Mesa / GLES2 | ✗ no GEM execbuffer | ✗ | llvmpipe/softpipe via dumb buffers untested |
| AMD (RX570/Vega/APU) modeset | probe-only | ✗ | DCE11 swap config-gated, unvalidated |
| NVIDIA (5070/1080 Ti) | identify-only | ✗ | never touches MMIO on unsupported |
| UFS journal + quotas | ✓ probes PASS | n/a (no hw rootfs yet) | crash-remount tested in QEMU |
| ext4 RW | partial (init probe logs land on ext4, fsck-clean) | ✗ (init no longer auto-mounts sda*) | dedicated probe still lacks verdict (flake-blocked) |
| Threads/futex/epoll/eventfd | ✓ TFTEST/combined | n/a | — |
| inotify | ✓ minimal | n/a | — |
| Credentials/DAC/kill perms | ✓ | shell-level ✓ user | — |
| SMP | ✗ BSP only | ✗ | cpuinfo reports hw topology; 1 CPU runs |
| Suspend/resume | ✗ | ✗ | 2.0 gate |
| Network daily use | basic | ✗ | unvalidated |
| RAM usage | kernel span ~3.3 MiB | ✓ <4 MiB class | modules/rootfs extra by design |
| Long soak stability | spawn fault root-caused | shell launch pending retest | identity-map off-by-one fixed v1.7.17; residual repeating-byte spew (fork-child corruption family) still occurs under load |
