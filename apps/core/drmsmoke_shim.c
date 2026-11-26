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
    close(fd);
    printf("DRMSMOKE PASS\n");
    return 0;
}
int main(void){ return drmsmoke_run(); }
