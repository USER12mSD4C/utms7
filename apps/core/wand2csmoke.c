#include "../../lib/libc.h"
int main(void){
    mkdir("/tmp",0755);
    setenv("WAND_LIB_PATH","/libw",1);
    int fd=open("/tmp/t.w",1|64|512,0644);
    if(fd>=0){const char*s="sc.true\nexport fn main()->u64{return(0);}\n"; write(fd,(void*)s,strlen(s)); close(fd);}
    int pid=fork();
    if(pid==0){
        char*e[]={"WAND_LIB_PATH=/libw",0};
        char*a[]={"/bin/wand2c","/tmp/t.w","-fo","-o","/tmp/t.o",0};
        execve(a[0],a,e);
        printf("W2C_EXEC_FAIL\n"); _exit(127);
    }
    int st=0; waitpid(pid,&st,0);
    printf("W2C_RC=%d\n",st);
    int f=open("/tmp/t.o",0,0); printf("W2C_OBJ=%d\n",f); if(f>=0) close(f);
    printf("__W2C_DONE__\n");
    for(;;) sleep(1000);
    return 0;
}
