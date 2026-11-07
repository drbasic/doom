// Host regression: real compressed assets, malformed input, pinned pointers,
// cache eviction and merged walking phases. Compile with ASan/UBSan and zlib.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "r_smooth_sprites.h"

#ifndef SPRITE_ALL_STATES_FIXTURE
state_t states[NUMSTATES];
#endif
static int allocations_before_failure = -1;
static void *allocate_data(size_t size) {
    if (!allocations_before_failure) return NULL;
    if (allocations_before_failure > 0) --allocations_before_failure;
    return malloc(size);
}
static unsigned char *source;
static size_t source_size;
static uint32_t u32(const unsigned char *p) {
    return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}
static int read_data(void *ignored, uint32_t offset, void *out, size_t size) {
    (void)ignored;
    if (offset > source_size || size > source_size - offset) return 0;
    memcpy(out, source + offset, size); return 1;
}
static size_t inflate_data(void *out, size_t cap, const void *in, size_t size) {
    uLongf n = cap;
    return uncompress(out, &n, in, size) == Z_OK ? n : 0;
}
static uint32_t crc(const void *data, size_t size) {return crc32(0, data, size);}

int main(int argc, char **argv) {
    assert(argc == 2 || argc == 3);
    FILE *f = fopen(argv[1], "rb"); assert(f);
    fseek(f, 0, SEEK_END); source_size = ftell(f); rewind(f);
    source = malloc(source_size); assert(source);
    assert(fread(source, 1, source_size, f) == source_size); fclose(f);
    const uint32_t expected = R_SmoothSpriteIndexCRC();
    sp_io_t io = {NULL, source_size, read_data, inflate_data, crc, allocate_data, free};
    sp_pack_t pack = {0};
    // Both PSRAM descriptor and index allocation failures must clean up.
    for (int fail_after = 0; fail_after < 2; ++fail_after) {
        allocations_before_failure = fail_after;
        assert(!SP_Open(&pack, &io, expected));
        assert(!pack.count && !pack.slots && !pack.index);
    }
    allocations_before_failure = -1;
    assert(!SP_Open(&pack, &io, expected ^ 1));
    unsigned char saved = source[56]; source[56] ^= 1;
    assert(!SP_Open(&pack, &io, expected)); source[56] = saved;
    assert(SP_Open(&pack, &io, expected));
    const unsigned count = pack.count;
    // A working set larger than the old 64-entry limit must remain resident.
    assert(count >= 128);
    for (unsigned i = 0; i < 128; ++i) {
        SP_BeginFrame(&pack);
        assert(SP_Get(&pack, u32(source + 56 + i * 20), 0));
    }
    assert(pack.resident == 128 && pack.evictions == 0);
    const uint32_t warm_misses = pack.misses;
    for (unsigned i = 0; i < 128; ++i)
        assert(SP_Get(&pack, u32(source + 56 + i * 20), 15));
    assert(pack.misses == warm_misses && pack.reloads == 0);
    unsigned tested = 0;
    for (unsigned i = 0; i < count; ++i) {
        SP_BeginFrame(&pack);
        const unsigned char *entry = source + 56 + i * 20;
        for (unsigned phase = 0; phase < 16; ++phase) {
            const unsigned char *patch = SP_Get(&pack, u32(entry), phase);
            assert(patch);
            assert(pack.used <= SP_CACHE_BUDGET);
            assert(patch == SP_Get(&pack, u32(entry), phase));
            ++tested;
        }
    }
    assert(pack.evictions > 0 && pack.used <= SP_CACHE_BUDGET);
    SP_BeginFrame(&pack);
    const uint32_t reloads = pack.reloads;
    assert(SP_Get(&pack, u32(source + 56), 0));
    assert(pack.reloads == reloads + 1);
    assert(!SP_Get(&pack, UINT32_MAX, 0));
    assert(!SP_Get(&pack, u32(source + 56), 16));
    unsigned char invalid_patch[17] = {1,0,1,0,0,0,0,0,12,0,0,0,0,1,0,42,0};
    assert(!SP_ValidatePatch(invalid_patch, sizeof(invalid_patch))); // Missing terminator.
    invalid_patch[12] = 255;
    assert(SP_ValidatePatch(invalid_patch, sizeof(invalid_patch)));
    invalid_patch[8] = 250;
    assert(!SP_ValidatePatch(invalid_patch, sizeof(invalid_patch))); // Column beyond payload.
    SP_Close(&pack);
    assert(SP_Open(&pack, &io, expected));
    const unsigned char *pinned = SP_Get(&pack, u32(source + 56), 0);
    assert(pinned);
    unsigned char before[8]; memcpy(before, pinned, 8);
    for (unsigned i = 1; i < count; ++i) SP_Get(&pack, u32(source + 56 + i * 20), 0);
    assert(!memcmp(before, pinned, 8)); // No eviction while sorted sprites reference it.
    assert(pack.failures); // All pinned blocks exceed the byte budget.
    assert(pack.evictions == 0);
    SP_BeginFrame(&pack);
    assert(SP_Get(&pack, u32(source + 56 + (count - 1) * 20), 0));
    SP_Close(&pack);
    uint32_t offset = u32(source + 60);
    saved = source[offset]; source[offset] ^= 0xff;
    assert(SP_Open(&pack, &io, expected));
    assert(!SP_Get(&pack, u32(source+56), 0));
    source[offset] = saved; SP_Close(&pack);
    assert(SP_Open(&smooth_sprite_pack, &io, expected));
    states[S_POSS_RUN1].tics = states[S_POSS_RUN2].tics = 4;
    states[S_POSS_ATK1].tics = 10;
    doom_boolean flip = false;
    // Run states sharing one original pose must continue one morph interval.
    const patch_t *first = R_SmoothSpritePatch(S_POSS_RUN1, 4, 0, 0, &flip);
    assert(first && !flip);
    const patch_t *second = R_SmoothSpritePatch(S_POSS_RUN2, 4, 0, 0, &flip);
    assert(second && first != second);
    assert(R_SmoothSpritePatch(S_POSS_RUN1, 4, 15, 0, &flip) && flip);
    assert(!R_SmoothSpritePatch(S_NULL, 1, 0, 0, &flip));
    assert(!R_SmoothSpritePatch(NUMSTATES, 1, 0, 0, &flip));
    assert(!R_SmoothSpritePatch(S_POSS_RUN1, 5, 0, 0, &flip));
    assert(!R_SmoothSpritePatch(S_POSS_RUN1, 4, 16, 0, &flip));
    // No early muzzle flash: aiming holds its original pose until A_PosAttack.
    assert(R_SmoothSpritePatch(S_POSS_ATK1, 10, 0, 0, &flip)
           == R_SmoothSpritePatch(S_POSS_ATK1, 1, 0, 65535, &flip));
#ifdef SPRITE_ALL_STATES_FIXTURE
    unsigned covered = 0;
    assert(argc == 3);
    for (unsigned state = 0; state < NUMSTATES; ++state) {
        SP_BeginFrame(&smooth_sprite_pack);
        if (!R_SmoothSpritePatch((statenum_t)state,states[state].tics,0,0,&flip)) continue;
        ++covered;
        for (unsigned view = 0; view < 16; ++view)
            for (unsigned phase = 0; phase < 65536; phase += 8192)
                assert(R_SmoothSpritePatch((statenum_t)state,states[state].tics,view,phase,&flip));
    }
    assert(covered == (unsigned)strtoul(argv[2],NULL,10));
    assert(R_SmoothSpriteScale(S_CYBER_RUN1) == EXPECT_CYBER_SCALE);
    assert(R_SmoothSpriteScale(S_SPID_RUN1) == EXPECT_SPID_SCALE);
    assert(R_SmoothSpriteScale(S_POSS_RUN1) == 1);
    printf("All %u registered states, 16 directions and sub-tic selection verified\n",covered);
#endif
    SP_Close(&smooth_sprite_pack);
    free(source);
    printf("PASS: %u blocks, %u phases; CRC, malformed input, pinning, eviction, state timing\n", count, tested);
}
