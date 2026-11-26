#include "../../lib/libc.h"
extern int install_smoke_run(void);
int uz_puts(const char* s){ write(1,s,strlen(s)); return 0; }
int main(void){ return install_smoke_run(); }
