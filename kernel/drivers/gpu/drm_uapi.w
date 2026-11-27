sc.false

// Numeric DRM UAPI field assembly. Layouts below mirror the C structs field
// for field (u64/u32 only); byte arrays stay in C because Wand aligns them
// differently. No module state: everything here is pure.

const DRM_FORMAT_XRGB8888 = 0x34325258;
const DRM_MODE_CONNECTOR_VIRTUAL = 15;
const DRM_MODE_CONNECTED = 1;
const DRM_MODE_DISCONNECTED = 2;

struct WModeCardRes version 1 {
    u64 fb_id_ptr version 1;
    u64 crtc_id_ptr version 1;
    u64 connector_id_ptr version 1;
    u64 encoder_id_ptr version 1;
    u32 count_fbs version 1;
    u32 count_crtcs version 1;
    u32 count_connectors version 1;
    u32 count_encoders version 1;
    u32 min_width version 1;
    u32 max_width version 1;
    u32 min_height version 1;
    u32 max_height version 1;
}

struct WGetConnector version 1 {
    u64 encoders_ptr version 1;
    u64 modes_ptr version 1;
    u64 props_ptr version 1;
    u64 prop_values_ptr version 1;
    u32 count_modes version 1;
    u32 count_props version 1;
    u32 count_encoders version 1;
    u32 encoder_id version 1;
    u32 connector_id version 1;
    u32 connector_type version 1;
    u32 connector_type_id version 1;
    u32 connection version 1;
    u32 mm_width version 1;
    u32 mm_height version 1;
    u32 subpixel version 1;
    u32 pad version 1;
}

struct WGetPlane version 1 {
    u32 plane_id version 1;
    u32 crtc_id version 1;
    u32 fb_id version 1;
    u32 possible_crtcs version 1;
    u32 gamma_size version 1;
    u32 count_format_types version 1;
    u64 format_type_ptr version 1;
}

struct WGetPlaneRes version 1 {
    u64 plane_id_ptr version 1;
    u32 count_planes version 1;
}

fn drm_fill_resources(WModeCardRes* r*o, u64 maxw, u64 maxh) -> u64 {
    r->count_fbs = 1;
    r->count_crtcs = 1;
    r->count_connectors = 1;
    r->count_encoders = 1;
    r->min_width = 0;
    r->max_width = (u32)maxw;
    r->min_height = 0;
    r->max_height = (u32)maxh;
    return(0);
}

fn drm_fill_resources_n(WModeCardRes* r*o, u64 crtcs, u64 connectors, u64 encoders, u64 maxw, u64 maxh) -> u64 {
    r->count_fbs = 1;
    r->count_crtcs = (u32)crtcs;
    r->count_connectors = (u32)connectors;
    r->count_encoders = (u32)encoders;
    r->min_width = 0;
    r->max_width = (u32)maxw;
    r->min_height = 0;
    r->max_height = (u32)maxh;
    return(0);
}

fn drm_fill_connector(WGetConnector* c*o, u64 mode_count, u64 connected) -> u64 {
    c->count_modes = (u32)mode_count;
    c->count_props = 0;
    c->count_encoders = 1;
    c->encoder_id = 1;
    c->connector_id = 1;
    c->connector_type = DRM_MODE_CONNECTOR_VIRTUAL;
    c->connector_type_id = 0;
    if (connected != 0) {
        c->connection = DRM_MODE_CONNECTED;
    } else {
        c->connection = DRM_MODE_DISCONNECTED;
    }
    c->mm_width = 0;
    c->mm_height = 0;
    c->subpixel = 0;
    c->pad = 0;
    return(0);
}

fn drm_fill_plane(WGetPlane* p*o, u64 crtc_id, u64 fb_id) -> u64 {
    p->plane_id = 1;
    p->crtc_id = (u32)crtc_id;
    p->fb_id = (u32)fb_id;
    p->possible_crtcs = 1;
    p->gamma_size = 0;
    p->count_format_types = 1;
    return(0);
}

fn drm_fill_plane_res(WGetPlaneRes* p*o) -> u64 {
    p->count_planes = 1;
    return(0);
}

fn drm_plane_format(u64 index) -> u64 {
    if (index == 0) {
        return(DRM_FORMAT_XRGB8888);
    }
    return(0);
}

fn drm_page_flip_valid(u64 crtc_id, u64 fb_id) -> u64 {
    if (crtc_id != 1) {
        return(0);
    }
    if (fb_id == 0) {
        return(0);
    }
    return(1);
}

fn drm_vblank_sequence(u64 type, u64 requested) -> u64 {
    return(requested + 1);
}
