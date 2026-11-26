#include "../../lib/libc.h"
int main(void){
    mkdir("/bin",0755); mkdir("/tmp",0755);
    setenv("PATH","/bin:/sbin",1);
    const char* apps[]={"ls","cat","echo","rm","mkdir","touch","vi","sh",0};
    for(int i=0;apps[i];i++){
        char d[64]; int p=0;
        const char* pre="/bin/"; while(*pre) d[p++]=*pre++; 
        const char* a=apps[i]; while(*a) d[p++]=*a++; d[p]=0;
        symlink("/bin/busybox", d);
    }
    puts("SYMLINKS_DONE\n");
    char* t1[]={(char*)"/bin/busybox",(char*)"ls",(char*)"/",0};
    char* t2[]={(char*)"/bin/busybox",(char*)"echo",(char*)"hi",0};
    char* t3[]={(char*)"/bin/busybox",(char*)"cat",(char*)"/init",0};
    char* t4[]={(char*)"/bin/busybox",(char*)"rm",(char*)"-f",(char*)"/tmp/nope",0};
    char* t5[]={(char*)"/bin/busybox",(char*)"vi",(char*)"--version",0};
    char** tests[]={t1,t2,t3,t4,t5,0};
    char* env[]={(char*)"PATH=/bin:/sbin",(char*)"TERM=dumb",0};
    for(int i=0;tests[i];i++){
        int pid=fork();
        if(pid==0){ execve(tests[i][0], tests[i], env); printf("EXECFAIL %s\n",tests[i][0]); _exit(127);} 
        int st=0; waitpid(pid,&st,0);
        printf("RC %s",tests[i][0]);
        for(int j=1;tests[i][j];j++){ printf(" %s",tests[i][j]); }
        printf(" = %d\n",st);
    }
    printf("__BUSYBOX_DONE__\n");
    for(;;) sleep(1000);
}
