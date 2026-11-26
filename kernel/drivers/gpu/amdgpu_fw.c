#include "../../../include/config.h"
#ifdef CONFIG_AMDGPU

#include "amdgpu.h"
#include "amdgpu_regs.h"
#include "../../../include/string.h"
#include "../../../include/print.h"
#include "../../core/memory.h"

#ifdef CONFIG_AMDGPU_FIRMWARE
#include "../../core/vfs.h"
#endif

/*
 * Firmware loader/validation skeleton.
 *
 * Real firmware loading should come from VFS/initramfs host-provided blobs;
 * we do not embed firmware. Validation is conservative and fail-closed.
 * This file intentionally has no hardware MMIO writes.
 */

int amdgpu_fw_validate_header(const u8 *data, u64 size, amdgpu_ucode_t *out) {
    if (!data || !out) return -1;
    if (size < sizeof(u32) * 8) return -2;

    /* Linux common_firmware_header: size_bytes, header_size_bytes, versions, ucode_* */
    const u32 *w = (const u32 *)data;
    u32 size_bytes = w[0];
    u32 header_size_bytes = w[1];
    u32 ucode_version = w[4];
    u32 ucode_size_bytes = w[5];
    u32 ucode_array_offset = w[6];

    if (header_size_bytes < 32) return -3;
    if (header_size_bytes > size) return -4;
    if (size_bytes != 0 && size_bytes > size) return -5;
    if (ucode_array_offset > size) return -6;
    if ((u64)ucode_array_offset + (u64)ucode_size_bytes > size) return -7;

    out->size = size;
    out->header_size = header_size_bytes;
    out->ucode_version = ucode_version;
    out->ucode_size = ucode_size_bytes;
    out->valid = 1;
    return 0;
}

void amdgpu_fw_release(amdgpu_device_t *adev) {
    if (!adev) return;
    for (u32 i = 0; i < adev->ucode_count; i++) {
        amdgpu_ucode_t *u = &adev->ucode[i];
        if (u->data) {
            kfree((void *)u->data);
            u->data = NULL;
        }
        u->loaded = 0;
        u->valid = 0;
        u->size = 0;
        u->header_size = 0;
        u->ucode_version = 0;
        u->ucode_size = 0;
    }
}

#ifdef CONFIG_AMDGPU_FIRMWARE
static int amdgpu_fw_try_read(const char *path, u8 **data, u32 *size) {
    if (!path || !data || !size) return -1;
    if (!vfs_exists(path)) return -2;
    return vfs_read_entire(path, data, size);
}

int amdgpu_fw_load_one(amdgpu_device_t *adev, u32 index) {
    if (!adev || index >= adev->ucode_count) return -1;
    amdgpu_ucode_t *u = &adev->ucode[index];
    if (u->loaded && u->valid && u->data) return 0;

    char path[128];
    snprintf(path, sizeof(path), "/lib/firmware/%s", u->name);
    u8 *data = NULL;
    u32 size = 0;
    int rc = amdgpu_fw_try_read(path, &data, &size);
    if (rc != 0) {
        /* Fallback: allow manifest name as absolute/relative VFS path. */
        rc = amdgpu_fw_try_read(u->name, &data, &size);
    }
    if (rc != 0 || !data || size == 0) {
        if (data) kfree(data);
        u->loaded = 0;
        u->valid = 0;
        return -2;
    }

    rc = amdgpu_fw_validate_header(data, size, u);
    if (rc != 0) {
        kfree(data);
        u->loaded = 0;
        u->valid = 0;
        return -3;
    }

    u->data = data;
    u->loaded = 1;
    return 0;
}

int amdgpu_fw_load_all(amdgpu_device_t *adev) {
    if (!adev) return -1;
    int ok = 0;
    int fail = 0;
    for (u32 i = 0; i < adev->ucode_count; i++) {
        int rc = amdgpu_fw_load_one(adev, i);
        if (rc == 0) ok++;
        else if (adev->ucode[i].required) fail++;
    }
    if (fail > 0) {
        print("amdgpu: firmware manifest loaded partially (missing/invalid required blobs)\n");
        return -2;
    }
    if (ok > 0) print("amdgpu: firmware manifest validated from VFS\n");
    else print("amdgpu: firmware manifest ready (no blobs found in VFS)\n");
    return 0;
}
#else
int amdgpu_fw_load_one(amdgpu_device_t *adev, u32 index) {
    (void)adev; (void)index;
    return -1;
}

int amdgpu_fw_load_all(amdgpu_device_t *adev) {
    (void)adev;
    return -1;
}
#endif

#else
#include "../../../include/types.h"
#include "amdgpu.h"
int amdgpu_fw_validate_header(const u8 *data, u64 size, amdgpu_ucode_t *out) { (void)data; (void)size; (void)out; return -1; }
int amdgpu_fw_load_one(amdgpu_device_t *adev, u32 index) { (void)adev; (void)index; return -1; }
int amdgpu_fw_load_all(amdgpu_device_t *adev) { (void)adev; return -1; }
void amdgpu_fw_release(amdgpu_device_t *adev) { (void)adev; }
#endif
