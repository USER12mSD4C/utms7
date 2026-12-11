// drivers/drm.h
#ifndef DRM_H
#define DRM_H

#include "../include/types.h"

typedef struct drm_display_mode {
    u32 hdisplay;
    u32 hsync_start;
    u32 hsync_end;
    u32 htotal;
    u32 vdisplay;
    u32 vsync_start;
    u32 vsync_end;
    u32 vtotal;
    u32 clock;
    u32 flags;
#define DRM_MODE_FLAG_PHSYNC  (1 << 0)
} drm_display_mode_t;

typedef struct drm_framebuffer {
    u32 width;
    u32 height;
    u32 pitch;
    u32 bpp;
    u64 paddr;
    u64 size;
    void* vaddr;
    u32 refcount;
} drm_framebuffer_t;

typedef struct drm_crtc {
    u32 id;
    int enabled;
    drm_framebuffer_t* fb;
    drm_display_mode_t mode;
    u32 x, y;
} drm_crtc_t;

typedef struct drm_connector {
    u32 id;
    int connected;
#define DRM_CONN_TYPE_VIRTUAL  1
    u32 type;
    u32 mode_count;
    drm_display_mode_t modes[8];
    drm_crtc_t* crtc;
    u32 x, y; /* suggested position for multi-monitor layout */
    u32 mm_width, mm_height;
} drm_connector_t;

#define DRM_MAX_CONNECTORS 5
#define DRM_MAX_CRTCS 5
#define DRM_MAX_ENCODERS 5

typedef struct drm_encoder {
    u32 id;
    u32 crtc_id;
    u32 possible_crtcs;
    u32 possible_clones;
} drm_encoder_t;

typedef struct drm_device {
    int initialized;
    drm_framebuffer_t primary_fb;
    u32 crtc_count;
    u32 connector_count;
    u32 encoder_count;
    drm_crtc_t crtcs[DRM_MAX_CRTCS];
    drm_connector_t connectors[DRM_MAX_CONNECTORS];
    drm_encoder_t encoders[DRM_MAX_ENCODERS];
    drm_crtc_t crtc; /* legacy alias for primary */
    drm_connector_t connector; /* legacy alias for primary */
    u32 text_cols;
    u32 text_rows;
    u32 cursor_x;
    u32 cursor_y;
    u32 text_fg;
    u32 text_bg;
} drm_device_t;

typedef struct {
    int visible;
    u32 x;
    u32 y;
    u32 width;
    u32 height;
    u32* image_data;
    u32 saved_bg[32 * 32];
    int saved_x;
    int saved_y;
    int saved_width;
    int saved_height;
} drm_cursor_t;

extern drm_cursor_t drm_cursor;

void drm_cursor_init(void);
void drm_cursor_set_image(u32* image, u32 width, u32 height);
void drm_cursor_show(u32 x, u32 y);
void drm_cursor_hide(void);
void drm_cursor_move(u32 x, u32 y);

extern drm_device_t drm_dev;

void drm_set_framebuffer(u64 addr, u32 width, u32 height, u32 pitch, u32 bpp);
int  drm_init(void);
int  drm_late_init(void);

int  drm_mode_set_crtc(u32 crtc_id,
                       drm_framebuffer_t* fb,
                       u32 x, u32 y,
                       const drm_display_mode_t* mode);

drm_framebuffer_t* drm_framebuffer_create(u64 paddr, void* vaddr, u32 width,
                                          u32 height, u32 pitch, u32 bpp);

void drm_framebuffer_destroy(drm_framebuffer_t* fb);

u64 drm_mmap_fb(u64 offset, u64 size);

u32  drm_get_width (void);
u32  drm_get_height(void);

void print(const char* s);
void println(const char* s);
void printnum(u64 num);
void printhex(u64 num);
void print_setcolor(u8 fg, u8 bg);
void print_clear(void);
void print_char(char c);
void print_setpos(u8 x, u8 y);
void print_getpos(u8* x, u8* y);

#define DRM_IOCTL_BASE                  'd'
#define DRM_IOC_NONE                    0U
#define DRM_IOC_WRITE                   1U
#define DRM_IOC_READ                    2U
#define DRM_IOC_RW                      (DRM_IOC_WRITE | DRM_IOC_READ)
#define DRM_IOC_SIZESHIFT               16
#define DRM_IOC_SIZEMASK                ((1U << 14) - 1)
#define DRM_IOC_NRSHIFT                 0
#define DRM_IOC_NRMASK                  ((1U << 8) - 1)
#define DRM_IOC_DIRSHIFT                30
#define DRM_IOC(dir, type, nr, size)    (((dir)   << DRM_IOC_DIRSHIFT) | \
                                         ((type)  << 8)                  | \
                                         ((nr)    << DRM_IOC_NRSHIFT)    | \
                                         ((size)  << DRM_IOC_SIZESHIFT))

#define DRM_IO(nr, size)                DRM_IOC(DRM_IOC_NONE,  DRM_IOCTL_BASE, (nr), (size))
#define DRM_IOR(nr, sz)                 DRM_IOC(DRM_IOC_READ,  DRM_IOCTL_BASE, (nr), sizeof(sz))
#define DRM_IOW(nr, sz)                 DRM_IOC(DRM_IOC_WRITE, DRM_IOCTL_BASE, (nr), sizeof(sz))
#define DRM_IOWR(nr, sz)                DRM_IOC(DRM_IOC_RW,    DRM_IOCTL_BASE, (nr), sizeof(sz))

#define DRM_CAP_DUMB_BUFFER             0x1
#define DRM_CAP_VBLANK_HIGH_CRTC        0x2
#define DRM_CAP_DUMB_PREFERRED_DEPTH    0x3
#define DRM_CAP_DUMB_PREFER_SHADOW      0x4
#define DRM_CAP_PRIME                   0x5
#define DRM_CAP_TIMESTAMP_MONOTONIC     0x6
#define DRM_CAP_ASYNC_PAGE_FLIP         0x7
#define DRM_CAP_CURSOR_WIDTH            0x8
#define DRM_CAP_CURSOR_HEIGHT           0x9

struct drm_gem_close {
    u32 handle;
    u32 pad;
};
struct drm_gem_flink {
    u32 handle;
    u32 name;
};
struct drm_gem_open {
    u32 name;
    u32 handle;
    u64 size;
};

struct drm_version {
    int version_major;
    int version_minor;
    int version_patchlevel;
    u64 name_len;
    char* name;
    u64 date_len;
    char* date;
    u64 desc_len;
    char* desc;
};

struct drm_get_cap {
    u64 capability;
    u64 value;
};

#define DRM_DISPLAY_MODE_LEN            32
#define DRM_CONNECTOR_NAME_LEN          32
#define DRM_PROP_NAME_LEN               32

#define DRM_MODE_TYPE_BUILTIN           (1 << 0)
#define DRM_MODE_TYPE_PREFERRED         (1 << 3)
#define DRM_MODE_TYPE_USERDEF           (1 << 5)
#define DRM_MODE_TYPE_DRIVER            (1 << 6)

#define DRM_MODE_FLAG_NHSYNC            (1 << 1)
#define DRM_MODE_FLAG_PVSYNC            (1 << 2)
#define DRM_MODE_FLAG_NVSYNC            (1 << 3)

#define DRM_MODE_CONNECTOR_Unknown      0
#define DRM_MODE_CONNECTOR_VGA          1
#define DRM_MODE_CONNECTOR_DVII         2
#define DRM_MODE_CONNECTOR_DVID         3
#define DRM_MODE_CONNECTOR_DVIA         4
#define DRM_MODE_CONNECTOR_Composite     5
#define DRM_MODE_CONNECTOR_SVIDEO       6
#define DRM_MODE_CONNECTOR_LVDS         7
#define DRM_MODE_CONNECTOR_Component    8
#define DRM_MODE_CONNECTOR_9PinDIN      9
#define DRM_MODE_CONNECTOR_DisplayPort  10
#define DRM_MODE_CONNECTOR_HDMIA        11
#define DRM_MODE_CONNECTOR_HDMIB        12
#define DRM_MODE_CONNECTOR_TV           13
#define DRM_MODE_CONNECTOR_eDP          14
#define DRM_MODE_CONNECTOR_VIRTUAL       15
#define DRM_MODE_CONNECTOR_DSI          16
#define DRM_MODE_CONNECTOR_DPI          17

#define DRM_MODE_CONNECTED              1
#define DRM_MODE_DISCONNECTED           2
#define DRM_MODE_UNKNOWNCONNECTION      3

struct drm_mode_modeinfo {
    u32 clock;
    u16 hdisplay;
    u16 hsync_start;
    u16 hsync_end;
    u16 htotal;
    u16 hskew;
    u16 vdisplay;
    u16 vsync_start;
    u16 vsync_end;
    u16 vtotal;
    u16 vscan;
    u32 vrefresh;
    u32 flags;
    u32 type;
    char name[DRM_DISPLAY_MODE_LEN];
};

struct drm_mode_card_res {
    u64 fb_id_ptr;
    u64 crtc_id_ptr;
    u64 connector_id_ptr;
    u64 encoder_id_ptr;
    u32 count_fbs;
    u32 count_crtcs;
    u32 count_connectors;
    u32 count_encoders;
    u32 min_width;
    u32 max_width;
    u32 min_height;
    u32 max_height;
};

struct drm_mode_crtc {
    u64 set_connectors_ptr;
    u32 count_connectors;
    u32 crtc_id;
    u32 fb_id;
    u32 x;
    u32 y;
    u32 gamma_size;
    u32 mode_valid;
    struct drm_mode_modeinfo mode;
};

struct drm_mode_get_connector {
    u64 encoders_ptr;
    u64 modes_ptr;
    u64 props_ptr;
    u64 prop_values_ptr;
    u32 count_modes;
    u32 count_props;
    u32 count_encoders;
    u32 encoder_id;
    u32 connector_id;
    u32 connector_type;
    u32 connector_type_id;
    u32 connection;
    u32 mm_width;
    u32 mm_height;
    u32 subpixel;
    u32 pad;
};

struct drm_mode_get_encoder {
    u32 encoder_id;
    u32 encoder_type;
    u32 crtc_id;
    u32 possible_crtcs;
    u32 possible_clones;
};

struct drm_mode_fb_cmd {
    u32 fb_id;
    u32 width;
    u32 height;
    u32 pitch;
    u32 bpp;
    u32 depth;
    u32 handle;
};

struct drm_mode_fb_cmd2 {
    u32 fb_id;
    u32 width;
    u32 height;
    u32 pixel_format;
    u32 flags;
    u32 handles[4];
    u32 pitches[4];
    u32 offsets[4];
    u64 modifier[4];
};

struct drm_mode_get_plane {
    u32 plane_id;
    u32 crtc_id;
    u32 fb_id;
    u32 possible_crtcs;
    u32 gamma_size;
    u32 count_format_types;
    u64 format_type_ptr;
};

struct drm_mode_get_plane_res {
    u64 plane_id_ptr;
    u32 count_planes;
};

struct drm_mode_crtc_page_flip {
    u32 crtc_id;
    u32 fb_id;
    u32 flags;
    u32 reserved;
    u64 user_data;
};

struct drm_wait_vblank_request {
    u32 type;
    u32 sequence;
    u64 signal;
};

struct drm_wait_vblank_reply {
    u32 type;
    u32 sequence;
    i64 tval_sec;
    i64 tval_usec;
};

union drm_wait_vblank {
    struct drm_wait_vblank_request request;
    struct drm_wait_vblank_reply reply;
};

struct drm_mode_create_dumb {
    u32 height;
    u32 width;
    u32 bpp;
    u32 flags;
    u32 handle;
    u32 pitch;
    u64 size;
};

struct drm_mode_map_dumb {
    u32 handle;
    u32 pad;
    u64 offset;
};

struct drm_mode_destroy_dumb {
    u32 handle;
};

struct drm_gem_create {
    u64 size;
    u32 handle;
    u32 pad;
};

struct drm_gem_mmap {
    u32 handle;
    u32 pad;
    u64 offset;
};

struct drm_auth { u32 magic; };
struct drm_set_client_cap { u64 capability; u64 value; };
struct drm_prime_handle { u32 handle; u32 flags; i32 fd; };
struct drm_mode_fb_dirty_cmd { u32 fb_id; u32 flags; u32 color; u32 num_clips; u64 clips_ptr; };
struct drm_mode_obj_get_properties { u64 props_ptr; u64 prop_values_ptr; u32 count_props; u32 obj_id; u32 obj_type; };
struct drm_mode_obj_set_property { u64 value; u32 prop_id; u32 obj_id; u32 obj_type; };
struct drm_mode_get_property { u64 values_ptr; u64 enum_blob_ptr; u32 prop_id; u32 flags; char name[32]; u32 count_values; u32 count_enum_blobs; };
struct drm_mode_get_blob { u32 blob_id; u32 length; u64 data; };
struct drm_mode_create_blob { u64 data; u32 length; u32 pad; u32 blob_id; };
struct drm_mode_destroy_blob { u32 blob_id; };
struct drm_mode_cursor { u32 flags; u32 crtc_id; u32 x; u32 y; u32 width; u32 height; u32 handle; };
struct drm_mode_cursor2 { u32 flags; u32 crtc_id; u32 x; u32 y; u32 width; u32 height; u32 handle; i32 hot_x; i32 hot_y; };

#define DRM_FORMAT_XRGB8888             0x34325258
#define DRM_FORMAT_ARGB8888             0x34325241
#define DRM_FORMAT_RGB888               0x34324752

#define DRM_IOCTL_GEM_CREATE            DRM_IOWR(0x10, struct drm_gem_create)
#define DRM_IOCTL_GEM_MMAP              DRM_IOWR(0x11, struct drm_gem_mmap)
#define DRM_IOCTL_VERSION               DRM_IOWR(0x00, struct drm_version)
struct drm_unique { u64 unique_len; char* unique; };
#define DRM_IOCTL_GET_UNIQUE            DRM_IOWR(0x01, struct drm_unique)
#define DRM_IOCTL_GET_MAGIC             DRM_IOR (0x02, struct drm_auth)
struct drm_irq_busid { u32 busid_flags; u32 pad; u64 busid_len; char* busid; };
#define DRM_IOCTL_IRQ_BUSID             DRM_IOWR(0x03, struct drm_irq_busid)
#define DRM_IOCTL_AUTH_MAGIC            DRM_IOW (0x11, struct drm_auth)
#define DRM_IOCTL_SET_CLIENT_CAP        DRM_IOW (0x0d, struct drm_set_client_cap)
#define DRM_IOCTL_GET_CAP               DRM_IOWR(0x0c, struct drm_get_cap)
#define DRM_IOCTL_GEM_CLOSE             DRM_IOW (0x09, struct drm_gem_close)
#define DRM_IOCTL_GEM_FLINK             DRM_IOWR(0x0a, struct drm_gem_flink)
#define DRM_IOCTL_GEM_OPEN              DRM_IOWR(0x0b, struct drm_gem_open)
#define DRM_IOCTL_PRIME_HANDLE_TO_FD    DRM_IOWR(0x2d, struct drm_prime_handle)
#define DRM_IOCTL_PRIME_FD_TO_HANDLE    DRM_IOWR(0x2e, struct drm_prime_handle)
#define DRM_IOCTL_MODE_GETRESOURCES     DRM_IOWR(0xa0, struct drm_mode_card_res)
#define DRM_IOCTL_MODE_GETCRTC          DRM_IOWR(0xa1, struct drm_mode_crtc)
#define DRM_IOCTL_MODE_SETCRTC          DRM_IOWR(0xa2, struct drm_mode_crtc)
#define DRM_IOCTL_MODE_GETENCODER       DRM_IOWR(0xa6, struct drm_mode_get_encoder)
#define DRM_IOCTL_MODE_GETCONNECTOR     DRM_IOWR(0xa7, struct drm_mode_get_connector)
#define DRM_IOCTL_MODE_GETPLANE         DRM_IOWR(0xb6, struct drm_mode_get_plane)
#define DRM_IOCTL_MODE_GETPLANERESOURCES DRM_IOWR(0xb5, struct drm_mode_get_plane_res)
#define DRM_IOCTL_MODE_GETFB            DRM_IOWR(0xad, struct drm_mode_fb_cmd)
#define DRM_IOCTL_MODE_ADDFB            DRM_IOWR(0xae, struct drm_mode_fb_cmd)
#define DRM_IOCTL_MODE_RMFB             DRM_IOWR(0xaf, unsigned int)
#define DRM_IOCTL_MODE_ADDFB2           DRM_IOWR(0xb8, struct drm_mode_fb_cmd2)
#define DRM_IOCTL_MODE_GETFB2           DRM_IOWR(0xce, struct drm_mode_fb_cmd2)
#define DRM_IOCTL_MODE_DIRTYFB          DRM_IOWR(0xb1, struct drm_mode_fb_dirty_cmd)
#define DRM_IOCTL_MODE_CREATE_DUMB      DRM_IOWR(0xb2, struct drm_mode_create_dumb)
#define DRM_IOCTL_MODE_MAP_DUMB         DRM_IOWR(0xb3, struct drm_mode_map_dumb)
#define DRM_IOCTL_MODE_DESTROY_DUMB     DRM_IOWR(0xb4, struct drm_mode_destroy_dumb)
#define DRM_IOCTL_MODE_PAGE_FLIP        DRM_IOWR(0xb0, struct drm_mode_crtc_page_flip)
#define DRM_IOCTL_WAIT_VBLANK           DRM_IOWR(0x3a, union drm_wait_vblank)
#define DRM_IOCTL_MODE_OBJ_GETPROPERTIES DRM_IOWR(0xb9, struct drm_mode_obj_get_properties)
#define DRM_IOCTL_MODE_OBJ_SETPROPERTY   DRM_IOWR(0xba, struct drm_mode_obj_set_property)
#define DRM_IOCTL_MODE_GETPROPERTY      DRM_IOWR(0xaa, struct drm_mode_get_property)
#define DRM_IOCTL_MODE_GETPROPBLOB      DRM_IOWR(0xac, struct drm_mode_get_blob)
#define DRM_IOCTL_MODE_CREATEPROPBLOB   DRM_IOWR(0xbd, struct drm_mode_create_blob)
#define DRM_IOCTL_MODE_DESTROYPROPBLOB  DRM_IOWR(0xbe, struct drm_mode_destroy_blob)
#define DRM_IOCTL_MODE_CURSOR           DRM_IOWR(0xa3, struct drm_mode_cursor)
#define DRM_IOCTL_MODE_CURSOR2          DRM_IOWR(0xa4, struct drm_mode_cursor2)
#define DRM_IOCTL_SET_MASTER            0x641e
#define DRM_IOCTL_DROP_MASTER           0x641f

void drm_set_boot_framebuffer(void);
int drm_ioctl(unsigned int cmd, unsigned long arg);

void drm_switch_fb(u64 paddr, void* vaddr, u32 w, u32 h, u32 pitch);
extern volatile int drm_fb_dirty;

extern void (*drm_flush_hook)(void);
extern u32 drm_dirty_x0;
extern u32 drm_dirty_y0;
extern u32 drm_dirty_x1;
extern u32 drm_dirty_y1;

void drm_flush_sync(void);
void drm_flush_if_dirty(void);
int drm_get_diag(char *out, int max);

/* Atomic / syncobj / lease stubs (compat) */
#define DRM_IOCTL_MODE_ATOMIC           DRM_IOWR(0xBC, struct drm_mode_atomic)
struct drm_mode_atomic { u32 flags; u32 count_objs; u64 objs_ptr; u64 count_props_ptr; u64 props_ptr; u64 prop_values_ptr; u64 reserved; u64 user_data; };
#define DRM_IOCTL_SYNCOBJ_CREATE        DRM_IOWR(0xBF, struct drm_syncobj_create)
#define DRM_IOCTL_SYNCOBJ_DESTROY       DRM_IOWR(0xC0, struct drm_syncobj_destroy)
#define DRM_IOCTL_SYNCOBJ_HANDLE_TO_FD  DRM_IOWR(0xC1, struct drm_syncobj_handle)
#define DRM_IOCTL_SYNCOBJ_FD_TO_HANDLE  DRM_IOWR(0xC2, struct drm_syncobj_handle)
#define DRM_IOCTL_SYNCOBJ_WAIT          DRM_IOWR(0xC3, struct drm_syncobj_wait)
#define DRM_IOCTL_SYNCOBJ_RESET         DRM_IOWR(0xC4, struct drm_syncobj_array)
#define DRM_IOCTL_SYNCOBJ_SIGNAL        DRM_IOWR(0xC5, struct drm_syncobj_array)
struct drm_syncobj_create { u32 handle; u32 flags; };
struct drm_syncobj_destroy { u32 handle; u32 pad; };
struct drm_syncobj_handle { u32 handle; u32 flags; i32 fd; u32 pad; };
struct drm_syncobj_wait { u64 handles; i64 timeout_nsec; u32 count_handles; u32 flags; u32 first_signaled; u32 pad; };
struct drm_syncobj_array { u64 handles; u32 count_handles; u32 pad; };
#define DRM_IOCTL_MODE_CREATE_LEASE     DRM_IOWR(0xC6, struct drm_mode_create_lease)
#define DRM_IOCTL_MODE_LIST_LEASES      DRM_IOWR(0xC7, struct drm_mode_list_lessees)
#define DRM_IOCTL_MODE_GET_LEASE        DRM_IOWR(0xC8, struct drm_mode_get_lease)
#define DRM_IOCTL_MODE_REVOKE_LEASE     DRM_IOWR(0xC9, struct drm_mode_revoke_lease)
struct drm_mode_create_lease { u64 object_ids; u32 object_count; u32 flags; u32 lessee_id; u32 fd; };
struct drm_mode_list_lessees { u32 count_lessees; u32 pad; u64 lessees_ptr; };
struct drm_mode_get_lease { u32 count_objects; u32 pad; u64 objects_ptr; };
struct drm_mode_revoke_lease { u32 lessee_id; };

#endif
