#include "workload.h"
#include "exe.h"
#include "files.h"
#include <stdlib.h>

unsigned char *file_load(const char *rel, long *len) {
    char path[96];
    const int count = snprintf(path, sizeof(path), "/sd/NFSSE/%s", rel);
    if (count < 0 || (size_t)count >= sizeof(path)) return NULL;
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    unsigned char *data = NULL;
    if (fseek(file, 0, SEEK_END) == 0) {
        const long size = ftell(file);
        if (size >= 64 && size <= 4 * 1024 * 1024 && fseek(file, 0, SEEK_SET) == 0) {
            data = malloc(size);
            if (data && fread(data, 1, size, file) == (size_t)size) *len = size;
            else {
                free(data);
                data = NULL;
            }
        }
    }
    fclose(file);
    return data;
}

void files_error(const char *text) {
    printf("ReNFS disc: %s\n", text);
}

int renfsProbeLoadDisc(void) { return exe_load(); }
