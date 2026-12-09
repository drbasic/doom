#pragma once
#include <cstddef>
#include <cstdint>

namespace ArcadeLog {
void init();
int print(const char* format, ...) __attribute__((format(printf, 1, 2)));
void line(const char* message);
void record(const char* format, ...) __attribute__((format(printf, 1, 2)));
void bytes(const char* data, size_t size);
size_t read(uint64_t& offset, char* output, size_t capacity);
}
