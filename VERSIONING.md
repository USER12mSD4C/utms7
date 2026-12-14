# UTMS7 versioning

Current series: **1.7.x** (rapid bring-up). Patch bumps per verified
change batch (`VERSION`, `include/version.h`).

## The 1.8 switch (milestone-gated, user decision 2026-12-14)

The versioning scheme itself switches only when UTMS7 reaches the
daily-drivable / Linux-replacement milestone ("1.8 task"). Until then:
plain `1.7.<patch>` increments.

From 1.8 onward the format is:

```
MAJOR.MINOR.PATCH[stage]
```

- `MINOR` and `PATCH` are **zero-padded two-digit** fields:
  `…08.09` → `…08.10` (never `8.9` → `8.10` ambiguity).
- Optional **stage letter** for pre-releases of a milestone:
  `a` = alpha, `b` = beta, `r` = release candidate, followed by a
  digit: `1.08.00a1` → `1.08.00b1` → `1.08.00r1` → `1.08.00`
  (stable milestone carries no letter).
- `MAJOR` bumps at 2.0 = SMP + hardware GL + suspend/resume complete.

Ladder example: `1.7.14` (now) → `1.08.00a1` (first 1.8 alpha, when
the checklist in VALIDATION.md is met) → `1.08.00` → `1.08.01` …

## 1.8 gate (see VALIDATION.md for live status)

1. T420: full boot, i915 modeset display, internal AHCI disk
   enumerated, USB stick `/xorg` partition mounted.
2. Xorg + dwm usable session ≥ 1 h on real hardware.
3. comrun7 rootfs boots to shell on UFS or ext4 RW.
4. QEMU suite green (TFTEST, combined THR/INO/DRMEV/PRIME, UFS
   journal/quota/crash probes) + soak run without corruption.
5. Mesa path rendering a GL app (llvmpipe/softpipe or GEM execbuffer).
