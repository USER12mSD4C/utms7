#include "../../../include/types.h"
#include "mouse.h"
#include "mouse_packet.h"
#include "../../../include/io.h"
#include "../../arch/x86_64/idt.h"
#include "../gpu/drm.h"

static u8 mouse_state_buf[40];
u64 mouse_state_ptr(void){ return (u64)mouse_state_buf; }
extern void mouse_wand_reset(u32 w, u32 h, u32 graphic);
extern void mouse_wand_packet(u8 data);
extern void evdev_push_event(u16 type, u16 code, i32 value);
extern void drm_cursor_move(u32 x, u32 y);

static mouse_state_t legacy;
static int mouse_present=0;
extern void mouse_wand_inject(i16 dx, i16 dy, u8 buttons, u32 graphic_w, u32 graphic_h);

static int mouse_wait(u8 type){
    int timeout=100000;
    if(type==0){ while(timeout--){ if(!(inb(0x64)&0x02)) return 0; } }
    else { while(timeout--){ if(inb(0x64)&0x01) return 0; } }
    return -1;
}
static void mouse_write(u8 data){ mouse_wait(0); outb(0x64,0xD4); mouse_wait(0); outb(0x60,data); }
static u8 mouse_read(void){ mouse_wait(1); return inb(0x60); }
/* Read with an explicit poll budget; -1 on timeout (no byte consumed). */
static int mouse_read_tmo(int loops){
    while(loops--){ if(inb(0x64)&0x01) return inb(0x60); }
    return -1;
}

void mouse_handler_c(void){
    if(!mouse_present) return;
    u8 status=inb(0x64); if(!(status&0x20)||!(status&1)) return;
    u8 data=inb(0x60);
    mouse_wand_packet(data);
    /* sync legacy state */
    u32* s=(u32*)mouse_state_buf;
    legacy.x=s[0]; legacy.y=s[1]; legacy.buttons=s[2];
    legacy.width=s[5]; legacy.height=s[6];
    legacy.x_delta=*(i16*)(mouse_state_buf+28); legacy.y_delta=*(i16*)(mouse_state_buf+30);
}

int mouse_init(u32 width, u32 height, int is_graphic){
    mouse_present=0;
    mouse_wait(0); outb(0x64,0xA8);
    for(int i=0;i<100000 && (inb(0x64)&1);i++) (void)inb(0x60);
    mouse_wait(0); outb(0x64,0x20); u8 status=mouse_read(); status|=0x02;
    mouse_wait(0); outb(0x64,0x60); mouse_wait(0); outb(0x60,status);
    mouse_write(0xFF); if(mouse_read_tmo(2000000)!=0xFA) return -1;
    /* Reset replies FA, then BAT-done 0xAA, then the device ID (0x00).
     * All three must be consumed: a stale ID byte otherwise poisons the
     * enable-stream ACK check below (this was the "mouse SKIP" bug:
     * only FA+AA were read, leaving 0x00 to fail the 0xF4 check). */
    for(int i=0;i<4;i++){ int b=mouse_read_tmo(200000); if(b<0) break; if(b==0xAA){ (void)mouse_read_tmo(200000); break; } }
    /* drain anything else stale before the enable command */
    for(int i=0;i<4;i++){ if(mouse_read_tmo(20000)<0) break; }
    mouse_write(0xF4); if(mouse_read_tmo(2000000)!=0xFA) return -1;
    mouse_wand_reset(width,height,is_graphic?1:0);
    legacy.x=width/2; legacy.y=height/2; legacy.width=width; legacy.height=height; legacy.buttons=0; legacy.x_delta=0; legacy.y_delta=0;
    idt_register_irq(12, mouse_handler_c); irq_unmask(12);
    mouse_present=1; return 0;
}

mouse_state_t* mouse_get_state(void){ return &legacy; }
void mouse_set_position(u32 x, u32 y){ legacy.x=x; legacy.y=y; ((u32*)mouse_state_buf)[0]=x; ((u32*)mouse_state_buf)[1]=y; }
void mouse_set_limits(u32 width, u32 height){ legacy.width=width; legacy.height=height; ((u32*)mouse_state_buf)[5]=width; ((u32*)mouse_state_buf)[6]=height; }
int mouse_present_check(void){ return mouse_present; }
int mouse_get_buttons(void){ return legacy.buttons; }
int mouse_get_x(void){ return legacy.x; }
int mouse_get_y(void){ return legacy.y; }
int mouse_get_dx(void){ return legacy.x_delta; }
int mouse_get_dy(void){ return legacy.y_delta; }

int mouse_init_boot(void){
    u32 w=drm_dev.primary_fb.width, h=drm_dev.primary_fb.height;
    /* The input devices are probed before the display comes up; fall
     * back to sane console dimensions so the PS/2 mouse still works. */
    if(w==0) w=1024;
    if(h==0) h=768;
    return mouse_init(w,h,1);
}

void mouse_inject_usb(i16 dx, i16 dy, u8 buttons){
    u32 w = drm_dev.primary_fb.width;
    u32 h = drm_dev.primary_fb.height;
    int graphic = 1;
    if(w==0||h==0){ w=legacy.width; h=legacy.height; graphic=legacy.width?1:0; }
    if(!mouse_present){
        mouse_wand_reset(w,h,graphic?1:0);
        legacy.width=w; legacy.height=h;
        legacy.x=w/2; legacy.y=h/2;
        mouse_present=1;
    }
    mouse_wand_inject(dx,dy,buttons,w,h);
    u32* s=(u32*)mouse_state_buf;
    legacy.x=s[0]; legacy.y=s[1]; legacy.buttons=s[2];
    legacy.width=s[5]; legacy.height=s[6];
    legacy.x_delta=*(i16*)(mouse_state_buf+28); legacy.y_delta=*(i16*)(mouse_state_buf+30);
}
static const char __mouse_name[] __attribute__((section(".module_name"))) = "mouse";
static int (*__mouse_entry)(void) __attribute__((section(".module_entry"))) = mouse_init_boot;
