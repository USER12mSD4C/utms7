/* Host tool: convert legacy .uleat f32 to ULEAT2 f16 and inspect ULEAT2.
 * Build: gcc -O2 -I. -o uleat2c tools/uzaleat/uleat2c.c apps/uzaleat/uzaleat_shim_host.c
 */
#include <stdio.h>
#include <string.h>
int uz_uleat_to_uleat2(const char* in_path, const char* out_path);
int uz_uleat2_info(const char* path);
int main(int argc, char** argv) {
    if (argc == 4 && strcmp(argv[1], "convert") == 0) {
        int rc = uz_uleat_to_uleat2(argv[2], argv[3]);
        if (rc) { fprintf(stderr, "convert failed: %d\n", rc); return 1; }
        printf("ok %s -> %s\n", argv[2], argv[3]); return 0;
    }
    if (argc == 3 && strcmp(argv[1], "info") == 0) {
        int rc = uz_uleat2_info(argv[2]);
        if (rc) { fprintf(stderr, "info failed: %d\n", rc); return 1; }
        return 0;
    }
    fprintf(stderr, "usage: uleat2c convert <in.uleat> <out.uleat2> | info <file.uleat2>\n");
    return 2;
}
