#include "../../lib/libc.h"
#include "../../kernel/drivers/gpu/drm.h"
extern int drmsmoke_run(void);
int uz_puts(const char* s){ write(1,s,strlen(s)); return 0; }
int uz_drmsmoke(void){
    printf("DRMSMOKE start\n");
    int fd=open("/dev/dri/card0",0);
    if(fd<0){printf("[BAD] open\n"); return 1;}
    struct drm_mode_card_res r; memset(&r,0,sizeof(r));
    if(ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &r)!=0){printf("[BAD] getres\n"); close(fd); return 1;}
    printf("crtcs=%u\nconns=%u\nencs=%u\n", r.count_crtcs, r.count_connectors, r.count_encoders);
    if(r.count_crtcs<1||r.count_connectors<1||r.count_encoders<1){printf("[BAD] counts\n"); close(fd); return 1;}
    struct drm_mode_get_connector c; memset(&c,0,sizeof(c)); c.connector_id=2;
    if(ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &c)==0) printf("conn2=%u\n", c.connector_id);
    struct drm_mode_get_encoder e; memset(&e,0,sizeof(e)); e.encoder_id=2;
    if(ioctl(fd, DRM_IOCTL_MODE_GETENCODER, &e)==0) printf("enc2=%u\n", e.encoder_id);
    struct drm_mode_crtc cr; memset(&cr,0,sizeof(cr)); cr.crtc_id=2;
    if(ioctl(fd, DRM_IOCTL_MODE_GETCRTC, &cr)==0) printf("crtc2=%u\n", cr.crtc_id);
    /* KMS plane resources */
    u32 plane_ids[8]; struct drm_mode_get_plane_res pr; memset(&pr,0,sizeof(pr));
    pr.plane_id_ptr=(u64)plane_ids; pr.count_planes=8;
    if(ioctl(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pr)!=0){printf("[BAD] getplane_res\n"); close(fd); return 1;}
    printf("planes=%u id0=%u\n", pr.count_planes, pr.count_planes?plane_ids[0]:0);
    if(pr.count_planes<1){printf("[BAD] plane count\n"); close(fd); return 1;}
    u32 fmts[4];
    struct drm_mode_get_plane pl; memset(&pl,0,sizeof(pl)); pl.plane_id=plane_ids[0];
    pl.format_type_ptr=(u64)fmts; pl.count_format_types=4;
    if(ioctl(fd, DRM_IOCTL_MODE_GETPLANE, &pl)!=0){printf("[BAD] getplane\n"); close(fd); return 1;}
    printf("plane%u crtc=%u fb=%u fmts=%u fmt0=%x\n", pl.plane_id, pl.crtc_id, pl.fb_id,
           pl.count_format_types, pl.count_format_types?fmts[0]:0);
    /* dumb buffer + framebuffer UAPI roundtrip */
    struct drm_mode_create_dumb cd; memset(&cd,0,sizeof(cd)); cd.width=64; cd.height=64; cd.bpp=32;
    if(ioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &cd)!=0){printf("[BAD] create_dumb\n"); close(fd); return 1;}
    printf("dumb h=%u pitch=%u size=%llu\n", cd.handle, cd.pitch, (unsigned long long)cd.size);
    struct drm_mode_map_dumb md; memset(&md,0,sizeof(md)); md.handle=cd.handle;
    if(ioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &md)!=0){printf("[BAD] map_dumb\n"); close(fd); return 1;}
    printf("map off=%llx\n", (unsigned long long)md.offset);
    struct drm_mode_fb_cmd2 f2; memset(&f2,0,sizeof(f2));
    f2.width=64; f2.height=64; f2.pixel_format=DRM_FORMAT_XRGB8888;
    f2.handles[0]=cd.handle; f2.pitches[0]=cd.pitch;
    if(ioctl(fd, DRM_IOCTL_MODE_ADDFB2, &f2)!=0){printf("[BAD] addfb2\n"); close(fd); return 1;}
    printf("fb=%u\n", f2.fb_id);
    struct drm_mode_fb_cmd2 g2; memset(&g2,0,sizeof(g2)); g2.fb_id=f2.fb_id;
    if(ioctl(fd, DRM_IOCTL_MODE_GETFB2, &g2)!=0){printf("[BAD] getfb2\n"); close(fd); return 1;}
    printf("getfb2 %ux%u pf=%x pitch=%u\n", g2.width,g2.height,g2.pixel_format,g2.pitches[0]);
    if(g2.width!=64||g2.height!=64||g2.pitches[0]!=cd.pitch){printf("[BAD] fb roundtrip\n"); close(fd); return 1;}
    struct drm_mode_crtc_page_flip pf; memset(&pf,0,sizeof(pf)); pf.crtc_id=2; pf.fb_id=f2.fb_id;
    printf("pageflip=%d\n", ioctl(fd, DRM_IOCTL_MODE_PAGE_FLIP, &pf));
    pf.fb_id=1; ioctl(fd, DRM_IOCTL_MODE_PAGE_FLIP, &pf);
    unsigned int rm=f2.fb_id;
    if(ioctl(fd, DRM_IOCTL_MODE_RMFB, &rm)!=0){printf("[BAD] rmfb\n"); close(fd); return 1;}
    struct drm_mode_destroy_dumb dd; memset(&dd,0,sizeof(dd)); dd.handle=cd.handle;
    if(ioctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dd)!=0){printf("[BAD] destroy_dumb\n"); close(fd); return 1;}
    close(fd);
    printf("DRMSMOKE PASS\n");
    return 0;
}
int main(void){ return drmsmoke_run(); }
