#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "v_native.h"
#include "i_swap.h"

enum { WIDTH = 128, HEIGHT = 64, GUARD = 32 };

static void check_patch(const patch_t *patch, int x, int y, int flipped)
{
    byte guarded[GUARD + WIDTH * HEIGHT + GUARD];
    byte original[320 * 200];
    memset(guarded, 0xa5, sizeof(guarded));
    memset(guarded + GUARD, 17, WIDTH * HEIGHT);
    memset(original, 17, sizeof(original));
    V_DrawNativePatch(guarded + GUARD, WIDTH, HEIGHT, x, y, patch, flipped);

    // Independent reference: rasterize artwork at its original 320x200 size,
    // then sample it. The firmware never allocates this full-size buffer.
    const int left = x - SHORT(patch->leftoffset);
    const int top = y - SHORT(patch->topoffset);
    const int columns = SHORT(patch->width);
    for (int col = 0; col < columns; ++col) {
        int32_t offset;
        const int source_col = flipped ? columns - 1 - col : col;
        memcpy(&offset, (const byte*)patch + 8 + source_col * 4, 4);
        const byte *post = (const byte*)patch + LONG(offset);
        while (post[0] != 255) {
            for (int row = 0; row < post[1]; ++row) {
                const int dx = left + col, dy = top + post[0] + row;
                if (dx >= 0 && dx < 320 && dy >= 0 && dy < 200)
                    original[dy * 320 + dx] = post[3 + row];
            }
            post += post[1] + 4;
        }
    }
    for (int dy = 0; dy < HEIGHT; ++dy)
        for (int dx = 0; dx < WIDTH; ++dx)
            assert(guarded[GUARD + dy * WIDTH + dx]
                   == original[(dy * 200 / HEIGHT) * 320 + dx * 320 / WIDTH]);
    for (int i = 0; i < GUARD; ++i) {
        assert(guarded[i] == 0xa5);
        assert(guarded[GUARD + WIDTH * HEIGHT + i] == 0xa5);
    }
}

int main(int argc, char **argv)
{
    byte raw[8 + 8 * 4 + 8 * 13] = {0};
    patch_t *patch = (patch_t*)raw;
    patch->width = 8; patch->height = 8;
    for (int col = 0; col < 8; ++col) {
        const int32_t offset = 8 + 8 * 4 + col * 13;
        memcpy(raw + 8 + col * 4, &offset, 4);
        byte *post = raw + offset;
        post[0] = 0; post[1] = 8;
        for (int row = 0; row < 8; ++row) post[3 + row] = 1 + col * 8 + row;
        post[12] = 255;
    }
    check_patch(patch, 0, 0, 0);
    check_patch(patch, 0, 0, 1);
    check_patch(patch, -5, -4, 0);
    check_patch(patch, 317, 196, 0);
    check_patch(patch, -500, -500, 0);
    check_patch(patch, 500, 500, 1);
    for (int col = 0; col < 8; ++col) {
        byte *post = raw + 8 + 8 * 4 + col * 13;
        post[0] = 3; post[1] = 2; post[6] = 255;
    }
    check_patch(patch, 0, 0, 0);  // Transparent margins.

    if (argc > 1) {
        FILE *file = fopen(argv[1], "rb");
        assert(file);
        assert(fseek(file, 0, SEEK_END) == 0);
        const long length = ftell(file);
        rewind(file);
        byte *wad = malloc(length);
        assert(wad && fread(wad, 1, length, file) == (size_t)length);
        fclose(file);
        uint32_t count, directory;
        memcpy(&count, wad + 4, 4); memcpy(&directory, wad + 8, 4);
        const char *names[] = {"TITLEPIC", "CREDIT", "HELP1", "HELP2", "PISGA0"};
        unsigned tested = 0;
        for (uint32_t i = 0; i < count; ++i) {
            const byte *entry = wad + directory + i * 16;
            for (unsigned j = 0; j < sizeof(names) / sizeof(names[0]); ++j) {
                if (strncmp((const char*)entry + 8, names[j], 8) == 0) {
                    uint32_t offset;
                    memcpy(&offset, entry, 4);
                    check_patch((patch_t*)(wad + offset), 0, 0, 0);
                    check_patch((patch_t*)(wad + offset), -19, -31, 1);
                    ++tested;
                }
            }
        }
        assert(tested >= 3);
        free(wad);
        printf("Verified %u real WAD patches\n", tested);
    }
    puts("Native patch scaling and clipping passed");
    return 0;
}
