// SPDX-License-Identifier: GPL-2.0-or-later
// Bounded compressed blocks. Entries referenced by visible sprites stay pinned
// until the next frame, including while Doom sorts and draws the sprite list.
#include "sprite_pack.h"
#include <string.h>

static uint32_t u32(const unsigned char *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static unsigned u16(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8; }

int SP_ValidatePatch(const unsigned char *p, size_t size) {
    if (!p || size < 8) return 0;
    const unsigned width = u16(p), height = u16(p + 2);
    if (!width || width > 1024 || !height || height > 254 || 8u + 4u * width > size) return 0;
    for (unsigned x = 0; x < width; ++x) {
        uint32_t pos = u32(p + 8 + x * 4);
        if (pos < 8 + width * 4) return 0;
        unsigned previous = 0;
        for (;;) {
            if (pos >= size) return 0;
            if (p[pos] == 255) break;
            if (size - pos < 4 || p[pos] < previous || !p[pos+1]
                || (unsigned)p[pos] + p[pos+1] > height || (unsigned)p[pos+1] + 4 > size - pos) return 0;
            previous = p[pos] + p[pos+1];
            pos += p[pos+1] + 4;
        }
    }
    return 1;
}

void SP_Close(sp_pack_t *pack) {
    if (pack->io.release) {
        if (pack->slots)
            for (unsigned i = 0; i < pack->count; ++i) pack->io.release(pack->slots[i].data);
        pack->io.release(pack->slots);
        pack->io.release(pack->index);
    }
    memset(pack, 0, sizeof(*pack));
}

int SP_Open(sp_pack_t *pack, const sp_io_t *io, uint32_t expected) {
    unsigned char header[56];
    SP_Close(pack);
    if (!io || !io->read || !io->inflate || !io->crc || !io->alloc || !io->release
        || io->size < sizeof(header) || !io->read(io->context, 0, header, sizeof(header))) return 0;
    if (memcmp(header, "DSPAK01\0", 8) || u32(header+12) != 20 || u32(header+52) != expected) return 0;
    uint32_t count = u32(header+8);
    if (!count || count > SP_MAX_ENTRIES || count * 20u > io->size - sizeof(header)) return 0;
    pack->io = *io;
    pack->count = count;
    pack->slots = io->alloc(count * sizeof(*pack->slots));
    if (!pack->slots) goto fail;
    memset(pack->slots, 0, count * sizeof(*pack->slots));
    pack->index = io->alloc(count * 20u);
    if (!pack->index || !io->read(io->context, 56, pack->index, count * 20u)
        || io->crc(pack->index, count * 20u) != expected) goto fail;
    uint32_t previous = 0;
    for (unsigned i = 0; i < count; ++i) {
        const unsigned char *entry = pack->index + i * 20;
        const uint32_t key = u32(entry), offset = u32(entry+4), packed = u32(entry+8), raw = u32(entry+12);
        if ((i && key <= previous) || offset < 56 + count * 20u || offset > io->size
            || !packed || packed > SP_MAX_BLOCK || packed > io->size - offset || raw < 68 || raw > SP_MAX_BLOCK) goto fail;
        previous = key;
    }
    pack->count = count;
    pack->frame = 1;
    return 1;
fail:
    SP_Close(pack);
    return 0;
}

void SP_BeginFrame(sp_pack_t *pack) {
    if (++pack->frame == 0) {
        pack->frame = 1;
        for (unsigned i = 0; i < pack->count; ++i) pack->slots[i].pinned = 0;
    }
}

static void discard(sp_pack_t *pack, sp_slot_t *slot) {
    pack->used -= slot->bytes;
    --pack->resident;
    ++pack->evictions;
    pack->io.release(slot->data);
    memset(slot, 0, sizeof(*slot));
    slot->seen = 1;
}

static sp_slot_t *oldest(sp_pack_t *pack) {
    sp_slot_t *result = NULL;
    for (unsigned i = 0; i < pack->count; ++i) {
        sp_slot_t *slot = pack->slots + i;
        if (slot->data && slot->pinned != pack->frame
            && (!result || slot->touched < result->touched)) result = slot;
    }
    return result;
}

const unsigned char *SP_Get(sp_pack_t *pack, uint32_t key, unsigned step) {
    if (!pack->count || step >= 16) return NULL;
    uint32_t lo = 0, hi = pack->count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (u32(pack->index + mid * 20) < key) lo = mid + 1; else hi = mid;
    }
    if (lo == pack->count || u32(pack->index + lo * 20) != key) return NULL;
    // Binary-search the immutable key index, then access its descriptor
    // directly. A larger cache must not require scanning every cached block.
    sp_slot_t *slot = pack->slots + lo;
    if (slot->data) {
        ++pack->hits; slot->pinned = pack->frame; slot->touched = ++pack->clock;
        return slot->data + u32(slot->data + step * 4);
    }
    const unsigned char *entry = pack->index + lo * 20;
    const uint32_t offset = u32(entry+4), packed = u32(entry+8), raw = u32(entry+12);
    ++pack->misses;
    if (slot->seen) ++pack->reloads;
    while (raw > SP_CACHE_BUDGET - pack->used) {
        sp_slot_t *victim = oldest(pack);
        if (!victim) goto fail;
        discard(pack, victim);
    }
    unsigned char *compressed = pack->io.alloc(packed), *data = pack->io.alloc(raw);
    if (!compressed || !data) {pack->io.release(compressed); pack->io.release(data); goto fail;}
    int ok = pack->io.read(pack->io.context, offset, compressed, packed)
        && pack->io.inflate(data, raw, compressed, packed) == raw;
    pack->io.release(compressed);
    if (!ok || pack->io.crc(data, raw) != u32(entry+16) || u32(data+64) != raw) {pack->io.release(data); goto fail;}
    for (unsigned i = 0; i < 16; ++i) {
        uint32_t start = u32(data + i * 4);
        if (start < 68 || start >= raw || start % 4 || !SP_ValidatePatch(data+start, raw-start)) {
            pack->io.release(data); goto fail;
        }
    }
    slot->data = data; slot->bytes = raw; slot->key = key;
    slot->pinned = pack->frame; slot->touched = ++pack->clock;
    slot->seen = 1;
    ++pack->resident;
    pack->used += raw;
    return data + u32(data + step * 4);
fail:
    ++pack->failures;
    return NULL;
}
