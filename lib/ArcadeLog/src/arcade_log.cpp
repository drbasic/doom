#include "arcade_log.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

namespace ArcadeLog {
namespace {
constexpr size_t Capacity = 16384;
char* buffer;
uint64_t written;
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
vprintf_like_t console;

void append(const char* message, size_t size) {
    if (!buffer) return;
    portENTER_CRITICAL(&lock);
    const size_t start = written % Capacity;
    const size_t first = std::min(size, Capacity - start);
    std::memcpy(buffer + start, message, first);
    std::memcpy(buffer, message + first, size - first);
    written += size;
    portEXIT_CRITICAL(&lock);
}

void recordV(const char* format, va_list args) {
    char message[512];
    const int count = std::vsnprintf(message, sizeof(message), format, args);
    if (count > 0) append(message, std::min(size_t(count), sizeof(message) - 1));
}

int capture(const char* format, va_list args) {
    va_list copy;
    va_copy(copy, args);
    recordV(format, copy);
    va_end(copy);
    return (console ? console : std::vprintf)(format, args);
}
}

void init() {
    buffer = static_cast<char*>(heap_caps_malloc(Capacity, MALLOC_CAP_SPIRAM));
    if (buffer) console = esp_log_set_vprintf(capture);
}

int print(const char* format, ...) {
    va_list args;
    va_start(args, format);
    const int result = capture(format, args);
    va_end(args);
    return result;
}

void line(const char* message) { print("%s\n", message); }

void record(const char* format, ...) {
    va_list args;
    va_start(args, format);
    recordV(format, args);
    va_end(args);
}

void bytes(const char* data, size_t size) {
    if (size > Capacity) {
        data += size - Capacity;
        size = Capacity;
    }
    append(data, size);
}

size_t read(uint64_t& offset, char* output, size_t capacity) {
    if (!buffer) return 0;
    portENTER_CRITICAL(&lock);
    const uint64_t oldest = written > Capacity ? written - Capacity : 0;
    if (offset < oldest || offset > written) offset = oldest;
    const size_t size = std::min(size_t(written - offset), capacity);
    const size_t start = offset % Capacity;
    const size_t first = std::min(size, Capacity - start);
    std::memcpy(output, buffer + start, first);
    std::memcpy(output + first, buffer, size - first);
    portEXIT_CRITICAL(&lock);
    return size;
}
}

extern "C" void arcadeLogBytes(const char* data, size_t size) { ArcadeLog::bytes(data, size); }
