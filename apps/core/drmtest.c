#include "../../lib/libc.h"
#include "../../kernel/drivers/gpu/drm.h"

static void out(const char *s) {
    write(1, s, strlen(s));
}

static void put_num(long v) {
    char buf[24];
    int i = 0;

    if (v == 0) {
        out("0");
        return;
    }
    if (v < 0) {
        out("-");
        v = -v;
    }
    while (v > 0) {
        buf[i++] = '0' + (v % 10);
        v /= 10;
    }
    while (i-- > 0) write(1, &buf[i], 1);
}

static void put_hex(unsigned long long v) {
    static const char digits[] = "0123456789abcdef";
    char buf[17];
    buf[16] = '\0';
    for (int i = 15; i >= 0; i--) {
        buf[i] = digits[v & 0xF];
        v >>= 4;
    }
    out("0x");
    out(buf);
}

static int check(const char *name, long ret) {
    out(name);
    out(": ");
    if (ret == 0) {
        out("ok\n");
        return 0;
    }
    out("FAIL (");
    put_num(ret);
    out(")\n");
    return 1;
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    out("=== drmtest ===\n");

    int fd = open("/dev/dri/card0", 0);
    if (fd < 0) {
        out("open /dev/dri/card0: FAIL\n");
        return 1;
    }
    out("open /dev/dri/card0: ok\n");

    struct drm_get_cap cap;
    memset(&cap, 0, sizeof(cap));
    cap.capability = DRM_CAP_DUMB_BUFFER;
    if (check("GET_CAP dumb", ioctl(fd, DRM_IOCTL_GET_CAP, &cap))) return 1;
    out("  dumb buffers supported: ");
    put_num((long)cap.value);
    out("\n");

    struct drm_mode_card_res res;
    memset(&res, 0, sizeof(res));
    if (check("GETRESOURCES", ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res))) return 1;
    out("  crtcs="); put_num(res.count_crtcs);
    out(" connectors="); put_num(res.count_connectors);
    out(" encoders="); put_num(res.count_encoders);
    out(" fbs="); put_num(res.count_fbs);
    out("\n");
    if(res.count_crtcs < 1 || res.count_connectors < 1) { out("FAIL: bad counts\n"); return 1; }

    struct drm_mode_get_connector conn;
    memset(&conn, 0, sizeof(conn));
    conn.connector_id = 1;
    if (check("GETCONNECTOR", ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn))) return 1;
    out("  type="); put_num(conn.connector_type);
    out(" connected="); put_num(conn.connection == DRM_MODE_CONNECTED ? 1 : 0);
    out(" modes="); put_num(conn.count_modes);
    out("\n");

    struct drm_mode_get_plane_res pres;
    memset(&pres, 0, sizeof(pres));
    if (check("GETPLANERESOURCES", ioctl(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pres))) return 1;
    out("  planes="); put_num(pres.count_planes);
    out("\n");

    if (pres.count_planes > 0) {
        u32 plane_ids[1];
        pres.plane_id_ptr = (u64)(unsigned long)plane_ids;
        if (check("GETPLANE id list", ioctl(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pres))) return 1;
        struct drm_mode_get_plane plane;
        memset(&plane, 0, sizeof(plane));
        plane.plane_id = plane_ids[0];
        if (check("GETPLANE", ioctl(fd, DRM_IOCTL_MODE_GETPLANE, &plane))) return 1;
        out("  plane_id="); put_num(plane.plane_id);
        out(" crtc_id="); put_num(plane.crtc_id);
        out("\n");
    }

    union drm_wait_vblank vblank;
    memset(&vblank, 0, sizeof(vblank));
    vblank.request.type = 1; /* _DRM_VBLANK_RELATIVE */
    vblank.request.sequence = 0;
    if (check("WAIT_VBLANK", ioctl(fd, DRM_IOCTL_WAIT_VBLANK, &vblank))) return 1;
    out("  sequence="); put_num(vblank.reply.sequence);
    out("\n");

    struct drm_mode_create_dumb dumb;
    memset(&dumb, 0, sizeof(dumb));
    dumb.width = 64;
    dumb.height = 64;
    dumb.bpp = 32;
    if (check("CREATE_DUMB", ioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &dumb))) return 1;
    out("  handle="); put_num(dumb.handle);
    out(" pitch="); put_num(dumb.pitch);
    out(" size="); put_num((long)dumb.size);
    out("\n");

    struct drm_mode_map_dumb map;
    memset(&map, 0, sizeof(map));
    map.handle = dumb.handle;
    if (check("MAP_DUMB", ioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &map))) return 1;

    void *pixels = mmap(0, dumb.size, 3, 0, fd, (off_t)map.offset);
    if (pixels == (void*)-1) {
        out("mmap dumb buffer: FAIL\n");
        return 1;
    }
    out("mmap dumb buffer: ok\n");

    memset(pixels, 0xFF, dumb.size);
    ((u32*)pixels)[0] = 0xFF123456;
    out("  first pixel=");
    put_hex(((u32*)pixels)[0]);
    out("\n");

    struct drm_mode_fb_cmd2 fb;
    memset(&fb, 0, sizeof(fb));
    fb.width = 64;
    fb.height = 64;
    fb.pixel_format = DRM_FORMAT_XRGB8888;
    fb.handles[0] = dumb.handle;
    fb.pitches[0] = dumb.pitch;
    fb.offsets[0] = 0;
    if (check("ADDFB2", ioctl(fd, DRM_IOCTL_MODE_ADDFB2, &fb))) return 1;
    out("  fb_id="); put_num(fb.fb_id);
    out("\n");

    struct drm_mode_crtc_page_flip flip;
    memset(&flip, 0, sizeof(flip));
    flip.crtc_id = 1;
    flip.fb_id = fb.fb_id;
    long flip_r = ioctl(fd, DRM_IOCTL_MODE_PAGE_FLIP, &flip);
    /* Restore the primary FB before any console output: the 64x64 test FB
       is too small for the text console renderer. */
    flip.fb_id = 1;
    long restore_r = ioctl(fd, DRM_IOCTL_MODE_PAGE_FLIP, &flip);
    if (check("PAGE_FLIP", flip_r)) return 1;
    if (check("PAGE_FLIP restore", restore_r)) return 1;

    unsigned int fb_id = fb.fb_id;
    if (check("RMFB", ioctl(fd, DRM_IOCTL_MODE_RMFB, &fb_id))) return 1;

    struct drm_mode_destroy_dumb destroy;
    memset(&destroy, 0, sizeof(destroy));
    destroy.handle = dumb.handle;
    if (check("DESTROY_DUMB", ioctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy))) return 1;

    close(fd);
    out("=== drmtest done ===\n");
    return 0;
}
