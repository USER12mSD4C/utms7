#include "../../../include/config.h"
#ifdef CONFIG_AMDGPU

#include "amdgpu.h"
#include "amdgpu_regs.h"
#include "../../../include/string.h"
#include "../../../include/print.h"

/*
 * SDMA/GFX compute ring skeleton and UTMS compute ABI stubs.
 *
 * Staged, no real hardware programming by default:
 * - validates compute submission descriptors for quantized AI workloads
 * - provides a clean ring/backend interface seam for amdgpu SDMA/GFX
 * - returns not-ready until GMC/firmware/ring backends are initialized
 *
 * Future real path: GMC+firmware+SDMA/GFX init -> ring buffers in VRAM/GTT ->
 * PM4/SDMA packets -> fences. All hardware writes remain behind config guards.
 */

/* UTMS compute ABI is defined in amdgpu.h as amdgpu_compute_submit_t.
 * It intentionally supports quantized AI-first ops: f16, i8, q4 matmul/GEMM.
 */

#ifdef CONFIG_AMDGPU_COMPUTE
static int amdgpu_compute_dtype_valid(u32 dtype) {
    return dtype == 0u || dtype == 1u || dtype == 2u;
}

static int amdgpu_compute_op_valid(u32 op) {
    return op == UTMS_AMDGPU_AI_OP_MATMUL_F16 ||
           op == UTMS_AMDGPU_AI_OP_MATMUL_I8 ||
           op == UTMS_AMDGPU_AI_OP_GEMM_Q4;
}
#endif

#ifdef CONFIG_AMDGPU_COMPUTE
static void amdgpu_ring_init_stub(amdgpu_ring_t *r, amdgpu_ring_type_t type, u32 idx) {
    memset(r, 0, sizeof(*r));
    r->type = type;
    r->idx = idx;
    r->ready = 0;
}

static amdgpu_ring_t *amdgpu_compute_pick_ring(amdgpu_device_t *adev, const amdgpu_compute_submit_t *desc) {
    if (!adev || !desc) return NULL;
    amdgpu_ring_type_t want = AMDGPU_RING_COMPUTE;
    if (desc->ring_hint == 1) want = AMDGPU_RING_GFX;
    else if (desc->ring_hint == 3) want = AMDGPU_RING_SDMA;
    else if (desc->ring_hint == 2) want = AMDGPU_RING_COMPUTE;
    for (u32 i = 0; i < adev->ring_count; i++) {
        if (adev->rings[i].type == want) return &adev->rings[i];
    }
    /* Auto fallback: prefer compute, then gfx. */
    for (u32 i = 0; i < adev->ring_count; i++) {
        if (adev->rings[i].type == AMDGPU_RING_COMPUTE) return &adev->rings[i];
    }
    for (u32 i = 0; i < adev->ring_count; i++) {
        if (adev->rings[i].type == AMDGPU_RING_GFX) return &adev->rings[i];
    }
    return NULL;
}
#endif

int amdgpu_compute_init(amdgpu_device_t *adev) {
    if (!adev) return -1;
#ifdef CONFIG_AMDGPU_COMPUTE
    /* Reserve ring slots; do not touch hardware. */
    if (adev->ring_count + 2 <= AMDGPU_MAX_RINGS) {
        amdgpu_ring_init_stub(&adev->rings[adev->ring_count++], AMDGPU_RING_GFX, 0);
        amdgpu_ring_init_stub(&adev->rings[adev->ring_count++], AMDGPU_RING_COMPUTE, 0);
    }
#ifdef CONFIG_AMDGPU_SDMA
    if (adev->ring_count + 1 <= AMDGPU_MAX_RINGS) {
        amdgpu_ring_init_stub(&adev->rings[adev->ring_count++], AMDGPU_RING_SDMA, 0);
    }
#endif
    print("amdgpu: compute/ring skeleton initialized (no HW submission)\n");
    return 0;
#else
    (void)adev;
    return -1;
#endif
}

int amdgpu_compute_submit(const amdgpu_compute_submit_t *desc) {
#ifdef CONFIG_AMDGPU_COMPUTE
    if (!desc) return -1;
    if (!amdgpu_compute_op_valid(desc->op)) return -2;
    if (!amdgpu_compute_dtype_valid(desc->dtype)) return -3;
    if (desc->m == 0 || desc->n == 0 || desc->k == 0) return -4;
    if (desc->a_addr == 0 || desc->b_addr == 0 || desc->c_addr == 0) return -5;

    const amdgpu_device_t *adev = amdgpu_get_device();
    if (!adev || !adev->attached) return -6;

    amdgpu_ring_t *ring = amdgpu_compute_pick_ring((amdgpu_device_t *)adev, desc);
    if (!ring) return -7;
    if (!ring->ready) return -8; /* validated, but no HW ring backend */

    /*
     * Interface seam: real implementation will translate desc into PM4/SDMA
     * packets, emit them on ring->cpu_ptr, update wptr/doorbell, and return a
     * fence. For now we only accept validated submissions on ready rings.
     */
    (void)ring;
    return 0;
#else
    (void)desc;
    return -1;
#endif
}

int amdgpu_compute_submit_f16_matmul(const void *desc, u64 size) {
#ifdef CONFIG_AMDGPU_COMPUTE
    if (!desc || size < sizeof(amdgpu_compute_submit_t)) return -1;
    return amdgpu_compute_submit((const amdgpu_compute_submit_t *)desc);
#else
    (void)desc; (void)size;
    return -1;
#endif
}

#else
#include "../../../include/types.h"
#include "amdgpu.h"
int amdgpu_compute_init(amdgpu_device_t *adev) { (void)adev; return -1; }
int amdgpu_compute_submit(const amdgpu_compute_submit_t *desc) { (void)desc; return -1; }
int amdgpu_compute_submit_f16_matmul(const void *desc, u64 size) { (void)desc; (void)size; return -1; }
#endif
