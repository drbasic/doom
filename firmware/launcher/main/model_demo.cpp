#include "arcade_log.h"
#include "model_demo.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include "esp_heap_caps.h"
#include "launcher_screen.h"
#include "portrait_panel_layout.h"

namespace {

constexpr int Width = LauncherScreen::Width, Height = LauncherScreen::Height;
constexpr uint32_t HoldMs = 6500, MorphMs = 1700;
constexpr const char* Models[] = {
    "progs/soldier.mdl", "progs/ogre.mdl", "progs/demon.mdl",
    "progs/knight.mdl", "progs/shambler.mdl", "progs/wizard.mdl",
};
constexpr int ModelCount = sizeof(Models) / sizeof(*Models);

uint32_t word(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

float real(const uint8_t* p) {
    const uint32_t raw = word(p);
    float value;
    std::memcpy(&value, &raw, sizeof(value));
    return value;
}

bool readAt(FILE* file, uint32_t offset, void* out, size_t size) {
    return std::fseek(file, offset, SEEK_SET) == 0 && std::fread(out, 1, size, file) == size;
}

uint8_t* readEntry(const char* name, uint32_t& length) {
    FILE* file = std::fopen("/sd/PAK0.PAK", "rb");
    if (!file) return nullptr;
    uint8_t* data = nullptr;
    uint8_t header[12], record[64];
    if (readAt(file, 0, header, sizeof(header)) && !std::memcmp(header, "PACK", 4)) {
        const uint32_t directory = word(header + 4), bytes = word(header + 8);
        if (directory < 0x40000000 && bytes <= 64 * 65536 && bytes % 64 == 0 &&
            std::fseek(file, directory, SEEK_SET) == 0) {
            for (uint32_t i = 0; i < bytes && std::fread(record, 1, sizeof(record), file) == sizeof(record); i += 64) {
                if (std::strncmp(reinterpret_cast<char*>(record), name, 56)) continue;
                length = word(record + 60);
                const uint32_t offset = word(record + 56);
                if (!length || length > 1048576 || offset >= 0x40000000) break;
                data = static_cast<uint8_t*>(heap_caps_malloc(length, MALLOC_CAP_SPIRAM));
                if (data && !readAt(file, offset, data, length)) {
                    heap_caps_free(data);
                    data = nullptr;
                }
                break;
            }
        }
    }
    std::fclose(file);
    return data;
}

struct Vec {
    float x, y, z;
};
Vec mix(Vec a, Vec b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

} // namespace

struct ModelDemo::Asset {
    uint8_t* data = nullptr;
    const uint8_t* triangles = nullptr;
    const uint8_t* texcoords = nullptr;
    const uint8_t* skin = nullptr;
    const uint8_t* frames[256]{};
    Vec scale{}, origin{}, center{};
    float normalization = 1;
    unsigned vertices = 0, faces = 0, frameCount = 0, skinWidth = 0, skinHeight = 0;

    ~Asset() { heap_caps_free(data); }

    bool load(const char* name) {
        uint32_t size = 0;
        data = readEntry(name, size);
        const auto invalid = [&](const char* field) {
            ArcadeLog::print("MODEL DEMO: %s: invalid %s, %lu bytes\n", name, field, (unsigned long)size);
            return false;
        };
        if (!data || size < 20 || std::memcmp(data, "IDPM", 4)) return invalid("header");
        const auto at = [&](uint32_t offset, size_t length) -> const uint8_t* {
            return offset <= size && length <= size - offset ? data + offset : nullptr;
        };
        const auto* mdl = at(word(data + 4), 84);
        if (!mdl) return invalid("model offset");
        scale = {real(mdl + 8), real(mdl + 12), real(mdl + 16)};
        origin = {real(mdl + 20), real(mdl + 24), real(mdl + 28)};
        for (float component : {scale.x, scale.y, scale.z, origin.x, origin.y, origin.z})
            if (!std::isfinite(component) || std::abs(component) > 10000) return invalid("coordinates");
        skinWidth = word(mdl + 52);
        skinHeight = word(mdl + 56);
        vertices = word(mdl + 60);
        faces = word(mdl + 64);
        frameCount = word(mdl + 68);
        if (!vertices || vertices > 512 || !faces || faces > 4096 || !frameCount || frameCount > 256 ||
            skinWidth > 1024 || skinHeight > 1024 || !at(20, frameCount * 12))
            return invalid("counts");
        triangles = at(word(data + 16), faces * 8);
        texcoords = at(word(data + 8), vertices * 4);
        const auto* skinDesc = at(word(data + 12), 8);
        if (skinDesc && !(word(skinDesc) & 1) && skinWidth && skinHeight)
            skin = at(word(skinDesc + 4), skinWidth * skinHeight);
        if (!triangles || !texcoords) return invalid("mesh offsets");
        for (unsigned t = 0; t < faces; ++t) {
            const auto* tri = triangles + t * 8;
            if (((word(tri) >> 14) & 511) >= vertices || (word(tri) >> 23) >= vertices ||
                (word(tri + 4) & 511) >= vertices)
                return invalid("triangle index");
        }
        for (unsigned i = 0; i < frameCount; ++i) {
            const uint32_t frame = word(data + 20 + i * 12 + 8);
            if (frame & 1) {
                const auto* group = at(frame >> 1, 16);
                if (!group) return invalid("group offset");
                frames[i] = at(word(group + 12), vertices * 4);
            } else {
                frames[i] = at(frame >> 1, vertices * 4);
            }
            if (!frames[i]) return invalid("frame offset");
        }
        Vec low = raw(0, 0), high = low;
        for (unsigned i = 1; i < vertices; ++i) {
            const auto p = raw(0, i);
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
        center = mix(low, high, 0.5f);
        const float extent = std::max({high.x - low.x, high.y - low.y, high.z - low.z});
        if (!std::isfinite(extent) || extent < 0.001f) return false;
        normalization = 92 / extent;
        return true;
    }

    Vec raw(unsigned frame, unsigned i) const {
        const auto* p = frames[frame] + i * 4;
        return {origin.x + p[0] * scale.x, origin.y + p[1] * scale.y, origin.z + p[2] * scale.z};
    }

    Vec point(unsigned i, uint32_t age) const {
        const unsigned frame = age / 100 % frameCount;
        const auto p = mix(raw(frame, i), raw((frame + 1) % frameCount, i), (age % 100) * 0.01f);
        return {(p.x - center.x) * normalization, (p.y - center.y) * normalization,
                (p.z - center.z) * normalization};
    }
};

ModelDemo::~ModelDemo() { stop(); }

bool ModelDemo::readPose(const char* name, unsigned frame, TriangleSink sink, void* context) {
    auto* mesh = new (std::nothrow) Asset;
    uint32_t length = 0;
    uint8_t* colors = readEntry("gfx/palette.lmp", length);
    const bool loaded = mesh && colors && length >= 768 && mesh->load(name);
    if (loaded) {
        for (unsigned i = 0; i < mesh->faces; ++i) {
            const auto* triangle = mesh->triangles + i * 8;
            const uint32_t packed = word(triangle);
            const unsigned ids[] = {(packed >> 14) & 511, packed >> 23, word(triangle + 4) & 511};
            float vertices[3][3];
            int u = 0, v = 0;
            for (int j = 0; j < 3; ++j) {
                const auto p = mesh->raw(frame % mesh->frameCount, ids[j]);
                vertices[j][0] = p.x;
                vertices[j][1] = p.y;
                vertices[j][2] = p.z;
                const uint32_t uv = word(mesh->texcoords + ids[j] * 4);
                u += int((uv >> 1) & 32767) + ((uv & 1) && !(packed & 1) ? mesh->skinWidth / 2 : 0);
                v += int16_t(uv >> 16);
            }
            uint8_t rgb[3] = {150, 130, 105};
            if (mesh->skin) {
                const int x = std::clamp(u / 3, 0, int(mesh->skinWidth) - 1);
                const int y = std::clamp(v / 3, 0, int(mesh->skinHeight) - 1);
                std::memcpy(rgb, colors + 3 * mesh->skin[y * mesh->skinWidth + x], 3);
            }
            sink(context, vertices, rgb);
        }
    }
    if (colors) heap_caps_free(colors);
    delete mesh;
    return loaded;
}

void ModelDemo::stop() {
    delete current_;
    delete next_;
    current_ = next_ = nullptr;
    heap_caps_free(depth_);
    depth_ = nullptr;
    heap_caps_free(projection_);
    projection_ = nullptr;
}

bool ModelDemo::start() {
    stop();
    depth_ = static_cast<uint16_t*>(heap_caps_malloc(Width * Height * sizeof(uint16_t), MALLOC_CAP_SPIRAM));
    projection_ = heap_caps_malloc(512 * sizeof(Vec), MALLOC_CAP_SPIRAM);
    current_ = new (std::nothrow) Asset;
    uint32_t size = 0;
    uint8_t* rgb = readEntry("gfx/palette.lmp", size);
    if (!rgb || size < 768) ArcadeLog::print("MODEL DEMO: invalid palette, %lu bytes\n", (unsigned long)size);
    const bool ready = depth_ && projection_ && current_ && rgb && size >= 768 && current_->load(Models[0]);
    if (ready) {
        for (int i = 0; i < 256; ++i) {
            const auto ten = [&](int c) { return (rgb[i * 3 + c] * 1023u + 127) / 255; };
            colors_[i] = (ten(0) << 20) | (ten(1) << 10) | ten(2);
        }
    }
    heap_caps_free(rgb);
    if (!ready) stop();
    else ArcadeLog::print("MODEL DEMO: %s, %u frames, texture=%d\n", Models[0], current_->frameCount, current_->skin != nullptr);
    index_ = 0;
    since_ = 0;
    points_ = true;
    return ready;
}

void ModelDemo::next(int direction, uint32_t age) {
    if (!current_ || next_) return;
    nextIndex_ = (index_ + direction + ModelCount) % ModelCount;
    auto* target = new (std::nothrow) Asset;
    if (!target || !target->load(Models[nextIndex_])) {
        delete target;
        since_ = age;
        return;
    }
    const auto match = [&](const Asset& a, const Asset& b, uint16_t* mapping) {
        for (unsigned i = 0; i < a.vertices; ++i) {
            const auto p = a.point(i, age);
            float best = 1e30f;
            for (unsigned j = 0; j < b.vertices; ++j) {
                const auto q = b.point(j, age);
                const float dx = p.x - q.x, dy = p.y - q.y, dz = p.z - q.z;
                const float distance = dx * dx + dy * dy + dz * dz;
                if (distance < best) {
                    best = distance;
                    mapping[i] = j;
                }
            }
        }
    };
    match(*current_, *target, map_[0]);
    match(*target, *current_, map_[1]);
    next_ = target;
    changedAt_ = age;
    ArcadeLog::print("MODEL DEMO: %s, %u frames, texture=%d\n", Models[nextIndex_], target->frameCount, target->skin != nullptr);
}

void ModelDemo::draw(uint8_t* wire, uint32_t* palette, uint32_t age) {
    std::memset(wire, 255, Width * Height);
    if (!current_) return;
    std::memset(depth_, 0, Width * Height * sizeof(*depth_));
    if (next_ && age - changedAt_ >= MorphMs) {
        delete current_;
        current_ = next_;
        next_ = nullptr;
        index_ = nextIndex_;
        since_ = age;
    }
    if (!next_ && age - since_ >= HoldMs) next(1, age);
    std::memcpy(palette, colors_, sizeof(colors_));
    palette[255] = 0;
    if (points_) {
        for (unsigned i = 0; i < 255; ++i)
            palette[i] = (i * 2 << 20) | (i * 3 << 10) | i * 4;
        palette[254] = (1u << 30) - 1;
    }
    const float t = next_ ? float(age - changedAt_) / MorphMs : 0;
    const float blend = t * t * (3 - 2 * t);
    const float angle = (age % 9000) * (6.2831853f / 9000);
    const float cs = std::cos(angle), sn = std::sin(angle);

    // Both models move toward matched vertices while keeping their own triangle topology.
    // The depth buffer resolves the overlap during the transition.
    const auto render = [&](const Asset& mesh, const Asset* other, const uint16_t* mapping, float amount,
                            bool samples) {
        auto* projected = static_cast<Vec*>(projection_);
        for (unsigned i = 0; i < mesh.vertices; ++i) {
            const auto p = other ? mix(mesh.point(i, age), other->point(mapping[i], age), amount) : mesh.point(i, age);
            const float x = p.x * cs - p.y * sn, depth = p.x * sn + p.y * cs;
            const float perspective = 160 / std::max(65.0f, 160 - depth);
            projected[i] = {Width * 0.5f + x * perspective,
                            Height * 0.5f - (p.z * 0.98f - depth * 0.16f) * perspective,
                            1 / std::max(65.0f, 160 - depth)};
        }
        for (unsigned face = 0; face < mesh.faces; ++face) {
            const auto* tri = mesh.triangles + face * 8;
            const uint32_t packed = word(tri);
            const unsigned ids[] = {(packed >> 14) & 511, packed >> 23, word(tri + 4) & 511};
            const auto a = projected[ids[0]], b = projected[ids[1]], c = projected[ids[2]];
            const float abx = b.x - a.x, aby = b.y - a.y, acx = c.x - a.x, acy = c.y - a.y;
            const float area = abx * acy - aby * acx;
            if (samples) {
                const Vec base[] = {mesh.point(ids[0], 0), mesh.point(ids[1], 0), mesh.point(ids[2], 0)};
                const auto distance = [](Vec p, Vec q) {
                    return std::sqrt((p.x-q.x)*(p.x-q.x) + (p.y-q.y)*(p.y-q.y) + (p.z-q.z)*(p.z-q.z));
                };
                const auto point = [&](float wa, float wb, float wc, bool edge) {
                    // Sample the surface in model space, then apply perspective.
                    const float u = wa / a.z, v = wb / b.z, w = wc / c.z;
                    const float z = 1 / (u + v + w);
                    const int x = int(std::floor((a.x * u + b.x * v + c.x * w) * z + 0.5f));
                    const int y = int(std::floor((a.y * u + b.y * v + c.y * w) * z + 0.5f));
                    if (x < 0 || x >= Width || y < 0 || y >= Height) return;
                    if (z * 1000000 + 75 < depth_[y * Width + x]) return;
                    const uint8_t color = edge ? 254 : std::clamp(int(135 + (160 - 1 / z) * 2), 35, 220);
                    auto& pixel = wire[arcadePanelWireIndex(x, y)];
                    pixel = pixel == 255 ? color : std::max(pixel, color);
                };
                constexpr float spacing = 3.7f;
                const float lengths[] = {distance(base[0], base[1]), distance(base[1], base[2]),
                                         distance(base[2], base[0])};
                for (int side = 0; side < 3; ++side) {
                    const int steps = std::clamp(int(std::ceil(lengths[side] / spacing)), 1, 24);
                    for (int i = 0; i < steps; ++i) {
                        float weights[3]{};
                        weights[side] = 1 - float(i) / steps;
                        weights[(side + 1) % 3] = float(i) / steps;
                        point(weights[0], weights[1], weights[2], true);
                    }
                }
                const float halfPerimeter = (lengths[0] + lengths[1] + lengths[2]) * 0.5f;
                const float baseArea = std::sqrt(std::max(0.0f, halfPerimeter * (halfPerimeter - lengths[0]) *
                                                               (halfPerimeter - lengths[1]) * (halfPerimeter - lengths[2])));
                const float altitude = lengths[0] > 0 ? 2 * baseArea / lengths[0] : 0;
                const int rows = std::clamp(int(std::lround(altitude / spacing)), 1, 24);
                for (int row = 1; row < rows; ++row) {
                    const float wc = float(row) / rows;
                    const int columns = std::clamp(int(std::lround(lengths[0] * (1 - wc) / spacing)), 1, 24);
                    for (int col = 1; col < columns; ++col) {
                        const float wb = float(col) / columns * (1 - wc);
                        point(1 - wb - wc, wb, wc, false);
                    }
                }
                continue;
            }
            if (std::abs(area) < 0.01f) continue;
            const float inverseArea = 1 / area;
            const int left = std::max(0, int(std::floor(std::min({a.x,b.x,c.x}))));
            const int right = std::min(Width - 1, int(std::ceil(std::max({a.x,b.x,c.x}))));
            const int top = std::max(0, int(std::floor(std::min({a.y,b.y,c.y}))));
            const int bottom = std::min(Height - 1, int(std::ceil(std::max({a.y,b.y,c.y}))));
            float u[3], v[3];
            for (int corner = 0; !points_ && corner < 3; ++corner) {
                const uint32_t uv = word(mesh.texcoords + ids[corner] * 4);
                u[corner] = ((uv >> 1) & 32767) + ((uv & 1) && !(packed & 1) ? mesh.skinWidth / 2 : 0);
                v[corner] = int16_t(uv >> 16);
            }
            for (int y = top; y <= bottom; ++y) {
                for (int x = left; x <= right; ++x) {
                    const float dx = x + 0.5f - a.x, dy = y + 0.5f - a.y;
                    const float wb = (dx * acy - dy * acx) * inverseArea;
                    const float wc = (abx * dy - aby * dx) * inverseArea;
                    const float wa = 1 - wb - wc;
                    if (std::min({wa, wb, wc}) < 0) continue;
                    const float z = wa * a.z + wb * b.z + wc * c.z;
                    const uint16_t depth = z * 1000000;
                    auto& stored = depth_[y * Width + x];
                    if (depth <= stored) continue;
                    stored = depth;
                    if (points_) continue;
                    uint8_t color = std::clamp(int(82 + (160 - 1 / z) * 1.7f), 30, 175);
                    if (mesh.skin) {
                        const int sx = std::clamp(int((wa * a.z * u[0] + wb * b.z * u[1] + wc * c.z * u[2]) / z),
                                                  0, int(mesh.skinWidth) - 1);
                        const int sy = std::clamp(int((wa * a.z * v[0] + wb * b.z * v[1] + wc * c.z * v[2]) / z),
                                                  0, int(mesh.skinHeight) - 1);
                        color = std::min<int>(254, mesh.skin[sy * mesh.skinWidth + sx]);
                    }
                    wire[arcadePanelWireIndex(x, y)] = color;
                }
            }
        }
    };
    render(*current_, next_, map_[0], blend, false);
    if (next_) render(*next_, current_, map_[1], 1 - blend, false);
    if (points_) {
        render(*current_, next_, map_[0], blend, true);
        if (next_) render(*next_, current_, map_[1], 1 - blend, true);
    }
}
