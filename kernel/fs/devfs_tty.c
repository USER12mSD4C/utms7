#include "../core/vfs.h"
#include "../../include/string.h"
extern void print(const char* s);
extern int keyboard_data_ready(void);
extern u8 keyboard_getc(void);
extern void sched_yield(void);
static int tty_read(vfs_node_t*n,void*buf,u64 size,u64 off){
    (void)n;(void)off;
    if(size==0) return 0;
    while(!keyboard_data_ready()) sched_yield();
    u8 c=keyboard_getc(); if(!c) return 0;
    ((u8*)buf)[0]=c; return 1;
}
static int tty_write(vfs_node_t*n,const void*buf,u64 size,u64 off){
    (void)n;(void)off;
    char tmp[256]; u64 left=size; const char* p=(const char*)buf;
    while(left){ u64 c=left<255?left:255; memcpy(tmp,p,c); tmp[c]=0; print(tmp); p+=c; left-=c; }
    return (int)size;
}
static vfs_fs_ops_t tty_ops={.name="tty",.read=tty_read,.write=tty_write};
void devfs_register_tty(void){ extern struct vfs_node* devfs_register_node(const char *path, u32 type, struct vfs_fs_ops *ops, void *private); devfs_register_node("tty",VFS_FILE,&tty_ops,NULL); devfs_register_node("console",VFS_FILE,&tty_ops,NULL); }
