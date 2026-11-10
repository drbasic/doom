#pragma once
#include "game_storage.h"
#include <esp_heap_caps.h>
#include <esp32s3/rom/miniz.h>
extern "C" {
#include <r_smooth_sprites.h>
}

namespace SmoothSpriteStorage {
struct Timings { uint32_t readUs = 0, inflateUs = 0, crcUs = 0; };
inline Timings &timings() { static Timings value; return value; }
inline File &file() { static File pack; return pack; }
inline int read(void *, uint32_t offset, void *out, size_t length) {
    const uint32_t started = micros();
    const int ok = file().seek(offset) && file().read(static_cast<uint8_t *>(out), length) == length;
    timings().readUs += micros() - started;
    return ok;
}
inline size_t inflate(void *out, size_t capacity, const void *in, size_t length) {
    const uint32_t started = micros();
    const size_t result = tinfl_decompress_mem_to_mem(out, capacity, in, length, TINFL_FLAG_PARSE_ZLIB_HEADER);
    timings().inflateUs += micros() - started;
    return result;
}
inline uint32_t crc(const void *data, size_t size) {
    const uint32_t started = micros();
    const uint32_t result = mz_crc32(0, static_cast<const unsigned char *>(data), size);
    timings().crcUs += micros() - started;
    return result;
}
inline void *allocate(size_t size) { return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
inline bool begin() {
    file() = GameStorage::fs().open("/sprites.pak");
    if (!file()) { Serial.println("Smooth sprite pack absent; using original sprites"); return false; }
    sp_io_t io = {nullptr, file().size(), read, inflate, crc, allocate, free};
    const bool ok = SP_Open(&smooth_sprite_pack, &io, R_SmoothSpriteIndexCRC());
    if (!ok) file().close();
    Serial.printf("Smooth sprite pack: %s, %u blocks, %u bytes, cache limit=%u\n",
                  ok ? "ready" : "invalid; using originals", smooth_sprite_pack.count,
                  static_cast<unsigned>(io.size), SP_CACHE_BUDGET);
    return ok;
}
}
