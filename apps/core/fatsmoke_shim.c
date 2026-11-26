#include "../../lib/libc.h"
extern int fatsmoke_run(void);
int uz_puts(const char* s){ write(1,s,strlen(s)); return 0; }
int main(void){ return fatsmoke_run(); }
