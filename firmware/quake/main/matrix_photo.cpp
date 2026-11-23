#include <algorithm>
#include <cmath>
#include <cstdio>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "matrix_hooks.h"

namespace {
constexpr int Width = 192;
constexpr int Height = 128;
constexpr unsigned Pixels = Width * Height;
constexpr unsigned MaxSamples = 24;
constexpr int64_t QuietUs = 2000000;

struct Vec {
    float x, y, z;
    Vec operator+(Vec b) const { return {x + b.x, y + b.y, z + b.z}; }
    Vec operator-(Vec b) const { return {x - b.x, y - b.y, z - b.z}; }
    Vec operator*(float s) const { return {x * s, y * s, z * s}; }
    float dot(Vec b) const { return x * b.x + y * b.y + z * b.z; }
    Vec cross(Vec b) const { return {y * b.z - z * b.y, z * b.x - x * b.z, x * b.y - y * b.x}; }
    Vec normalized() const {
        const float length2 = dot(*this);
        return length2 > 0.00001f ? *this * (1.f / std::sqrt(length2)) : Vec{};
    }
};

struct Image {
    uint16_t shaded[Pixels];
    uint8_t source[Pixels];
    int16_t depth[Pixels];
    uint8_t light[Pixels];
    uint32_t palette[1024];
    uint8_t scratch[8192];
};

Image *image;
bool active, preview;
int64_t lastFrame, lastMove, lastPresent;
int leftX, leftY, rightX, rightY, vertical;
float origin[3], angles[3], projection[4];
Vec forward, right, up;
unsigned cursor, samples;
int lastCurveNotice;
uint32_t randomState = 0x4de2b391u;

Vec readVec(const float v[3]) { return {v[0], v[1], v[2]}; }

void cameraBasis() {
    float f[3], r[3], u[3];
    matrixPhotoBasis(angles, f, r, u);
    forward = readVec(f);
    right = readVec(r);
    up = readVec(u);
}

float trace(Vec from, Vec to) {
    float a[] = {from.x, from.y, from.z};
    float b[] = {to.x, to.y, to.z};
    return matrixPhotoTrace(a, b);
}

float randomUnit() {
    randomState ^= randomState << 13;
    randomState ^= randomState >> 17;
    randomState ^= randomState << 5;
    return (randomState >> 8) * (1.f / 16777216.f);
}

bool moveCamera(float seconds) {
    const float pitch = rightY ? std::clamp(angles[0] + rightY * seconds, -89.f, 89.f) : angles[0];
    const bool turned = pitch != angles[0] || rightX != 0;
    angles[0] = pitch;
    angles[1] = std::fmod(angles[1] - rightX * seconds, 360.f);
    cameraBasis();
    if (!(leftX || leftY || vertical)) return turned;

    const Vec start = readVec(origin);
    const Vec delta = (forward * float(-leftY) + right * float(leftX) +
                       Vec{0, 0, 105.f * vertical}) * (seconds * 1.65f);
    const float fraction = trace(start, start + delta);
    const Vec end = start + delta * fraction;
    origin[0] = end.x;
    origin[1] = end.y;
    origin[2] = end.z;
    return turned || (end - start).dot(end - start) > 0;
}

void capture() {
    matrixPhotoProjection(projection);
    for (int y = 0; y < Height; ++y) {
        const auto *colors = matrixFrameLine(y);
        const auto *depth = matrixPhotoDepthLine(y);
        for (int x = 0; x < Width; ++x) {
            const unsigned i = y * Width + x;
            image->source[i] = colors[x];
            image->depth[i] = depth[x];
            image->shaded[i] = 768 + colors[x];
            image->light[i] = 0;
        }
    }
    uint32_t palette[256];
    matrixCopyPaletteRgb888(palette);
    constexpr unsigned brightness[] = {580, 728, 875, 1023};
    for (unsigned color = 0; color < 256; ++color) {
        const uint32_t rgb = palette[color];
        for (unsigned shade = 0; shade < 4; ++shade) {
            const unsigned gain = brightness[shade];
            image->palette[shade * 256 + color] =
                ((((rgb >> 16) & 255) * gain / 255) << 20) |
                ((((rgb >> 8) & 255) * gain / 255) << 10) |
                ((rgb & 255) * gain / 255);
        }
    }
    cursor = samples = 0;
}

Vec worldPoint(int x, int y, int16_t depth) {
    const Vec ray = forward + right * ((x - projection[0]) * projection[2]) +
                    up * ((projection[1] - y) * projection[3]);
    return readVec(origin) + ray * (32768.f / depth);
}

Vec surfaceAxis(int x, int y, int dx, int dy, int depth, Vec point) {
    for (int sign : {1, -1}) {
        const int nx = x + sign * dx;
        const int ny = y + sign * dy;
        if (nx < 0 || nx >= Width || ny < 0 || ny >= Height) continue;
        const int neighbor = image->depth[ny * Width + nx];
        // Across a silhouette the next pixel belongs to a different surface.
        if (neighbor > 0 && std::abs(neighbor - depth) < depth / 6 + 2)
            return (worldPoint(nx, ny, neighbor) - point) * float(sign);
    }
    return {};
}

void shadePixel(unsigned i) {
    const int depth = image->depth[i];
    if (depth <= 0) return;
    const int x = i % Width;
    const int y = i / Width;
    const Vec point = worldPoint(x, y, depth);
    const Vec towardCamera = (readVec(origin) - point).normalized();
    const Vec horizontal = surfaceAxis(x, y, 1, 0, depth, point);
    const Vec verticalAxis = surfaceAxis(x, y, 0, 1, depth, point);
    Vec normal = horizontal.cross(verticalAxis).normalized();
    if (normal.dot(normal) < 0.5f) normal = towardCamera;
    if (normal.dot(towardCamera) < 0) normal = normal * -1.f;

    // A uniform sphere direction added to the normal samples a cosine-weighted hemisphere.
    const float z = 2 * randomUnit() - 1;
    const float phi = randomUnit() * 6.2831853f;
    const float r = std::sqrt(std::max(0.f, 1 - z * z));
    const Vec ray = (normal + Vec{r * std::cos(phi), r * std::sin(phi), z}).normalized();
    const Vec start = point + towardCamera * 0.9f + normal * 0.45f;
    const float visibility = trace(start, start + ray * 80.f);
    image->light[i] += std::lround(visibility * 10);
    const unsigned light = 3 * image->light[i];
    const unsigned denom = 10 * (samples + 1);
    static constexpr unsigned bayer[16] = {0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
    const unsigned fraction = denom * bayer[(y & 3) * 4 + (x & 3)] / 16;
    const unsigned level = std::min(3u, (light + fraction) / denom);
    image->shaded[i] = level * 256 + image->source[i];
}
}

extern "C" int matrixPhotoActive() { return active; }

extern "C" int matrixPhotoToggle() {
    if (active) {
        active = false;
        heap_caps_free(image);
        image = nullptr;
        puts("QUAKE PHOTO: resumed");
        return 1;
    }
    if (!matrixPhotoCamera(origin, angles)) return 0;
    image = static_cast<Image *>(heap_caps_malloc(sizeof(Image), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!image) {
        puts("QUAKE PHOTO: no PSRAM for capture");
        return 0;
    }
    active = true;
    preview = true;
    lastFrame = lastMove = esp_timer_get_time();
    lastPresent = 0;
    lastCurveNotice = 0;
    puts("QUAKE PHOTO: paused, positioning camera");
    return 1;
}

extern "C" void matrixPhotoInput(int lx, int ly, int rx, int ry, int elevation) {
    leftX = lx;
    leftY = ly;
    rightX = rx;
    rightY = ry;
    vertical = elevation;
}

extern "C" int matrixPhotoFrame() {
    if (!active) return 0;
    matrixReadInput();
    if (!active) return 1;

    const int64_t now = esp_timer_get_time();
    // The normal Quake renderer takes longer than the pad polling interval.
    if (now - lastFrame < 16000) return 1;
    const float seconds = std::min(0.06f, (now - lastFrame) * 1.e-6f);
    lastFrame = now;
    const int notice = matrixColorCurveNotice();
    const bool noticeChanged = notice != lastCurveNotice;
    lastCurveNotice = notice;
    const bool moved = moveCamera(seconds);
    if (moved) {
        lastMove = now;
        preview = true;
    }
    if (preview && (moved || noticeChanged || lastPresent == 0)) {
        matrixPhotoPreview(origin, angles);
        lastPresent = esp_timer_get_time();
    }
    if (preview && now - lastMove >= QuietUs) {
        capture();
        preview = false;
        puts("QUAKE PHOTO: tracing map lighting");
    }
    if (preview) return 1;
    if (samples >= MaxSamples) {
        if (noticeChanged) matrixPhotoPresent(image->shaded, image->palette, image->scratch);
        return 1;
    }

    // 1619 is coprime with 192*128 and spreads partial passes across the whole frame.
    const int64_t deadline = esp_timer_get_time() + 7000;
    do {
        shadePixel((cursor * 1619u) % Pixels);
        if (++cursor == Pixels) {
            cursor = 0;
            ++samples;
            if (samples == 1 || samples == 4 || samples == MaxSamples)
                printf("QUAKE PHOTO: %u samples per pixel\n", samples);
        }
    } while (samples < MaxSamples && esp_timer_get_time() < deadline);

    if (noticeChanged || now - lastPresent >= 100000 || samples == MaxSamples) {
        matrixPhotoPresent(image->shaded, image->palette, image->scratch);
        lastPresent = esp_timer_get_time();
    }
    return 1;
}
