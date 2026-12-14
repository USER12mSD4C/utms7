# UTMS7 validation matrix

Status per feature: QEMU (emulated) and HW (user's T420 / other real
machines). 1.8 gate = every row ✓ on HW for at least the T420.

| Area | QEMU | HW (T420) | Notes |
|---|---|---|---|
| BIOS boot + display (BIOS swap) | ✓ | ✓ user-reported | resolution reported perfect |
| i915 gen6 modeset | ✓ (std VGA fallback path) | reportedly good (user) | retest in progress on 1.7.14 dual image |
| AHCI internal SATA disk | ✓ | fix landed 1.7.14, retest pending | unconditional COMRESET + retries + diagnostics |
| USB mass-storage stick | ✗ never tested | pending | xHCI+bulk-only in-tree, unproven on hw |
| Xorg + dwm session | ✓ | pending | needs /xorg mount on hw first |
| Wayland (wlcomp/wyoWM path) | ✓ client/compositor | ✗ | GLES2/Mesa absent — see below |
| Mesa / GLES2 | ✗ no GEM execbuffer | ✗ | llvmpipe/softpipe via dumb buffers untested |
| AMD (RX570/Vega/APU) modeset | probe-only | ✗ | DCE11 swap config-gated, unvalidated |
| NVIDIA (5070/1080 Ti) | identify-only | ✗ | never touches MMIO on unsupported |
| UFS journal + quotas | ✓ probes PASS | n/a (no hw rootfs yet) | crash-remount tested in QEMU |
| ext4 RW | partial (harness log writes) | mounts /xorg pending | dedicated RW/crash probe pending |
| Threads/futex/epoll/eventfd | ✓ TFTEST/combined | n/a | — |
| inotify | ✓ minimal | n/a | — |
| Credentials/DAC/kill perms | ✓ | shell-level ✓ user | — |
| SMP | ✗ BSP only | ✗ | cpuinfo reports hw topology; 1 CPU runs |
| Suspend/resume | ✗ | ✗ | 2.0 gate |
| Network daily use | basic | ✗ | unvalidated |
| RAM usage | kernel span ~3.3 MiB | ✓ <4 MiB class | modules/rootfs extra by design |
| Long soak stability | spawn fault root-caused | pending retest | identity-map off-by-one (missing top GiB >1GiB RAM) fixed v1.7.17; residual repeating-byte serial spew under load still occurs |
