sc.false

fn nouveau_is_gp107(u64 did) -> u64 {
    if (did == 0x1c82) { return(1); }
    if (did == 0x1c83) { return(1); }
    if (did == 0x1c8c) { return(1); }
    return(0);
}

fn nouveau_is_gp102(u64 did) -> u64 {
    if (did == 0x1B06) { return(1); }
    if (did == 0x1B01) { return(1); }
    if (did == 0x1B80) { return(1); }
    if (did == 0x1B02) { return(1); }
    if (did == 0x1B82) { return(1); } // GTX 1080 Ti
    return(0);
}

fn nouveau_is_blackwell(u64 did) -> u64 {
    if (did == 0x2F04) { return(1); }
    if (did == 0x2C05) { return(1); }
    if (did == 0x2D18) { return(1); }
    if (did == 0x2D58) { return(1); }
    return(0);
}

// Family codes for log identification: 0=other NVIDIA, 1=GP107 (probed),
// 2=GP102 Pascal, 3=GB203 Blackwell, 4=GB205 Blackwell.
fn nouveau_family(u64 did) -> u64 {
    if (nouveau_is_gp107(did) == 1) { return(1); }
    if (nouveau_is_gp102(did) == 1) { return(2); }
    if (did == 0x2C05) { return(3); }
    if (did == 0x2F04) { return(4); }
    if (nouveau_is_blackwell(did) == 1) { return(4); }
    return(0);
}

fn nouveau_is_supported(u64 vendor, u64 did) -> u64 {
    if (vendor != 0x10de) { return(0); }
    if (nouveau_is_gp107(did) == 1) { return(1); }
    return(0);
}

fn nouveau_is_gtx1050ti(u64 did) -> u64 {
    if (did == 0x1c82) { return(1); }
    return(0);
}

fn nouveau_mmio_bar(u64 did) -> u64 {
    if (nouveau_is_gp107(did) == 1) { return(0); }
    return(0);
}

fn nouveau_fb_bar(u64 did) -> u64 {
    if (nouveau_is_gp107(did) == 1) { return(1); }
    return(1);
}

fn nouveau_mmio_map_size() -> u64 {
    return(0x1000000);
}

// BAR map hook: NVMMIO BAR base/size per the Linux nvkm device layout
// (nvkm/device/base.c + the gp102/blackwell chip tables). Returns 0 until a
// real BAR map is wired; the reference offsets are from the Linux source.
fn nouveau_bar_map(u64 did) -> u64 {
    if (nouveau_is_gp107(did) == 1) { return(0); } /* GP107 BAR0 */
    if (nouveau_is_gp102(did) == 1) { return(0); } /* GP102 BAR0 */
    if (nouveau_is_blackwell(did) == 1) { return(0); } /* GB20x BAR0 */
    return(0);
}

// Falcon/PMU register offsets (reference: nvkm/falcon/gp102.c, nvkm/subdev/
// pmuc). Read via nouveau_mmio_read once the BAR is mapped.
fn nouveau_falcon_reg(u64 off) -> u64 { return(off); } // stub: offset echo

// Graphics/Engine register offsets (reference: nvkm/engine/gr/ctxgp102.c,
// ctxtu102.c, gv100.c).
fn nouveau_gr_reg(u64 off) -> u64 { return(off); } // stub: offset echo

// Display/modeset hook (reference: nvkm/engine/disp/gp102.c, dispnv50).
// Returns 0: no display/modeset path wired in UTMS yet; a real implementation
// would reuse the UTMS KMS/fb infra that i915/amdgpu use.
fn nouveau_display_plan(u64 did, u64 fb_phys, u64 width, u64 height) -> u64 {
    return(0); // stub: no display plan yet
}

// Driver-path status: 0=identify-only stub, 1=GP107 (probed, full path),
// 2=GP102 Pascal (identify-only; full path needs nvkm/falcon+gsp+engines),
// 3/4=Blackwell (identify-only; same). Mirrors the Linux nvkm device/falcon
// layout (nvkm/falcon/gp102.c, nvkm/engine/gr/ctxgp102.c, tu102.c) but the
// UTMS kernel has no nvkm/GSP/display/PMU infra, so these are stubs.
fn nouveau_driver_path(u64 did) -> u64 {
    if (nouveau_is_gp107(did) == 1) { return(1); }
    if (nouveau_is_gp102(did) == 1) { return(0); }
    if (nouveau_is_blackwell(did) == 1) { return(0); }
    return(0);
}

// MMIO register read stub (Wand). The Linux reference reads falcon/PMU and
// gr registers via the mapped BAR (nvkm/falcon/gp102.c, nvkm/engine/gr/ctx*
// .c); the UTMS kernel exposes no generic nvkm BAR map for NVIDIA yet, so
// this returns 0 and is the hook a real implementation would fill in.
fn nouveau_mmio_read(u64 bar_offset, u64 reg_offset) -> u64 {
    if (bar_offset == 0 && reg_offset < nouveau_mmio_map_size()) {
        return(0); // stub: no BAR mapping wired for NVIDIA in UTMS
    }
    return(0);
}
