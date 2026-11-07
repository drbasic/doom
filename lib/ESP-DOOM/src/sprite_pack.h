// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef SPRITE_PACK_H
#define SPRITE_PACK_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SP_CACHE_BUDGET (8u * 1024u * 1024u)
#define SP_MAX_BLOCK (1024u * 1024u)
#define SP_MAX_ENTRIES 8192u

typedef struct {
    void *context;
    size_t size;
    int (*read)(void *, uint32_t, void *, size_t);
    size_t (*inflate)(void *, size_t, const void *, size_t);
    uint32_t (*crc)(const void *, size_t);
    void *(*alloc)(size_t);
    void (*release)(void *);
} sp_io_t;

typedef struct {
    uint32_t key, bytes, touched, pinned, seen;
    unsigned char *data;
} sp_slot_t;

typedef struct {
    sp_io_t io;
    unsigned char *index;
    uint32_t count, frame, used, clock, hits, misses, failures;
    uint32_t resident, evictions, reloads;
    sp_slot_t *slots; // One PSRAM descriptor per sorted package entry.
} sp_pack_t;

int SP_Open(sp_pack_t *, const sp_io_t *, uint32_t expected_index_crc);
void SP_Close(sp_pack_t *);
void SP_BeginFrame(sp_pack_t *);
const unsigned char *SP_Get(sp_pack_t *, uint32_t key, unsigned step);
int SP_ValidatePatch(const unsigned char *, size_t);

#ifdef __cplusplus
}
#endif
#endif
