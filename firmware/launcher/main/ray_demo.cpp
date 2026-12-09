#include "arcade_log.h"
#include "ray_demo.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <new>
#include "esp_heap_caps.h"
#include "launcher_screen.h"
#include "model_demo.h"
#include "portrait_panel_layout.h"

namespace {

constexpr int Width = LauncherScreen::Width / 2, Height = LauncherScreen::Height / 2;
constexpr int Capacity = 4200;
constexpr float Epsilon = 0.001f;

struct V {
    float x, y, z;
    V operator+(V b) const { return {x + b.x, y + b.y, z + b.z}; }
    V operator-(V b) const { return {x - b.x, y - b.y, z - b.z}; }
    V operator*(float k) const { return {x * k, y * k, z * k}; }
    V operator*(V b) const { return {x * b.x, y * b.y, z * b.z}; }
    float operator[](int axis) const { return axis == 0 ? x : axis == 1 ? y : z; }
};
float dot(V a, V b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
V cross(V a, V b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
V unit(V v) { return v * (1 / std::sqrt(std::max(1e-12f, dot(v, v)))); }
V low(V a, V b) { return {std::min(a.x,b.x),std::min(a.y,b.y),std::min(a.z,b.z)}; }
V high(V a, V b) { return {std::max(a.x,b.x),std::max(a.y,b.y),std::max(a.z,b.z)}; }

struct Ray {
    V origin, direction;
    V at(float t) const { return origin + direction*t; }
};
enum Material : uint8_t { Matte, Glass, Mirror, Tiles, Bolt };
struct Triangle { V a, b, c, color; Material material; };
struct Node { V lower, upper; uint16_t first, count, left, right; };
struct Hit { float t; V normal, color; Material material; };

constexpr V ShotOrigin{-0.82f, 1.45f, 0.08f};
constexpr V ShotEnd{1.12f, 1.38f, 0.08f};

} // namespace

struct RayDemo::Scene {
    Triangle triangles[Capacity];
    Node nodes[Capacity * 2];
    V accumulated[Width * Height]{};
    uint16_t samples[Width * Height]{};
    uint32_t rng = 0x51ec5937;
    unsigned count = 0, used = 0, cursor = 0, passes = 0;
    bool overflow = false;

    float random() {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return (rng >> 8) * (1.0f / 16777216);
    }

    void add(V a, V b, V c, V color, Material material) {
        if (count == Capacity) {
            overflow = true;
            return;
        }
        triangles[count++] = {a,b,c,color,material};
    }

    bool actor(const char* filename, unsigned frame, V offset, float facing, float size) {
        struct Placement {
            Scene* scene;
            V offset;
            float facing;
        } placement{this, offset, facing};
        const unsigned first = count;
        const bool loaded = ModelDemo::readPose(filename, frame, [](void* context, const float (&v)[3][3],
                                                                   const uint8_t (&rgb)[3]) {
            auto& p = *static_cast<Placement*>(context);
            const auto point = [&](int i) { return V{v[i][0] * p.facing, v[i][2], v[i][1] * p.facing}; };
            const auto linear = [](uint8_t value) { const float c = value / 255.0f; return c*c; };
            p.scene->add(point(0), point(1), point(2),
                         {linear(rgb[0]), linear(rgb[1]), linear(rgb[2])}, Matte);
        }, &placement);
        if (!loaded || overflow || first == count) return false;
        V a = triangles[first].a, b = a;
        for (unsigned i = first; i < count; ++i) {
            const auto& t = triangles[i];
            a = low(a, low(t.a, low(t.b, t.c)));
            b = high(b, high(t.a, high(t.b, t.c)));
        }
        if (b.y - a.y < 1e-3f) return false;
        const V anchor{(a.x+b.x)*0.5f, a.y, (a.z+b.z)*0.5f};
        const float scale = size / (b.y - a.y);
        for (unsigned i = first; i < count; ++i) {
            auto& t = triangles[i];
            t.a = (t.a-anchor)*scale+offset;
            t.b = (t.b-anchor)*scale+offset;
            t.c = (t.c-anchor)*scale+offset;
        }
        return true;
    }

    void quad(V a, V b, V c, V d, V color, Material material) {
        add(a,b,c,color,material);
        add(a,c,d,color,material);
    }

    void prism(V paw, float radius, float length) {
        const V a = paw, b = paw + V{radius,0,0}, c = paw + V{radius*0.35f,radius,0};
        const V d{0,0,length};
        constexpr V color{0.82f,0.96f,0.99f};
        add(c,b,a,color,Glass);
        add(a+d,b+d,c+d,color,Glass);
        quad(a,b,b+d,a+d,color,Glass);
        quad(b,c,c+d,b+d,color,Glass);
        quad(c,a,a+d,c+d,color,Glass);
    }

    uint16_t build(unsigned first, unsigned last) {
        const auto index = used++;
        auto& node = nodes[index];
        node.lower = {1e9f,1e9f,1e9f};
        node.upper = {-1e9f,-1e9f,-1e9f};
        for (unsigned i = first; i < last; ++i) {
            const auto& t = triangles[i];
            node.lower = low(node.lower, low(t.a, low(t.b,t.c)));
            node.upper = high(node.upper, high(t.a, high(t.b,t.c)));
        }
        node.first = first;
        node.count = last - first;
        if (node.count <= 5) return index;
        const V span = node.upper-node.lower;
        const int axis = span.x > span.y ? (span.x > span.z ? 0 : 2) : (span.y > span.z ? 1 : 2);
        const unsigned middle = (first + last) / 2;
        std::nth_element(triangles + first, triangles + middle, triangles + last, [&](const Triangle& a, const Triangle& b) {
            return (a.a+a.b+a.c)[axis] < (b.a+b.b+b.c)[axis];
        });
        node.count = 0;
        node.left = build(first, middle);
        node.right = build(middle, last);
        return index;
    }

    bool box(const Node& node, Ray r, V inv, float limit) const {
        float first = Epsilon;
        for (int axis = 0; axis < 3; ++axis) {
            const float a = (node.lower[axis]-r.origin[axis])*inv[axis];
            const float b = (node.upper[axis]-r.origin[axis])*inv[axis];
            first = std::max(first, std::min(a,b));
            limit = std::min(limit, std::max(a,b));
            if (limit < first) return false;
        }
        return true;
    }

    bool hit(Ray r, Hit& result, bool shadow = false) const {
        const float original = result.t;
        if (r.direction.y < -0.00001f) {
            const float t = -r.origin.y/r.direction.y;
            const V p = r.at(t);
            if (t > Epsilon && t < result.t) {
                const int tile = int(std::floor(p.x + 4)) + int(std::floor(p.z + 4));
                const bool board = std::abs(p.x) < 4 && std::abs(p.z) < 4;
                const float tone = tile % 2 ? 0.06f : 0.56f;
                result = {t,{0,1,0},board ? V{tone,tone*0.86f,tone*0.69f} : V{0.027f,0.031f,0.048f},
                          board ? Tiles : Matte};
            }
        }
        if (!shadow) {
            // The shot is a finite luminous cylinder along the line between both figures.
            const V axis = unit(ShotEnd-ShotOrigin);
            const V delta = r.origin-ShotOrigin;
            const V d = r.direction-axis*dot(r.direction,axis);
            const V p = delta-axis*dot(delta,axis);
            const float a = dot(d,d), b = dot(d,p), c = dot(p,p)-0.0014f;
            const float discriminant = b*b-a*c;
            if (a > 1e-8f && discriminant >= 0) {
                const float t = (-b-std::sqrt(discriminant))/a;
                const float along = dot(r.at(t)-ShotOrigin,axis);
                if (t > Epsilon && t < result.t && along >= 0 && along <= std::sqrt(dot(ShotEnd-ShotOrigin,ShotEnd-ShotOrigin)))
                    result = {t,{}, {7.0f,2.2f,0.2f}, Bolt};
            }
        }
        const auto reciprocal = [](float value) { return 1 / (std::abs(value) > 1e-8f ? value : std::copysign(1e-8f,value)); };
        const V inv{reciprocal(r.direction.x),reciprocal(r.direction.y),reciprocal(r.direction.z)};
        uint16_t stack[24];
        int pending = 0;
        stack[pending++] = 0;
        while (pending) {
            const auto& node = nodes[stack[--pending]];
            if (!box(node, r, inv, result.t)) continue;
            if (!node.count) {
                stack[pending++] = node.left;
                stack[pending++] = node.right;
                continue;
            }
            for (unsigned i = node.first; i < node.first + node.count; ++i) {
                const auto& tri = triangles[i];
                if (shadow && tri.material == Glass) continue;
                const V e = tri.b-tri.a, f = tri.c-tri.a, p = cross(r.direction,f);
                const float det = dot(e,p);
                if (std::abs(det) < 1e-7f) continue;
                const V s = r.origin-tri.a;
                const float u = dot(s,p)/det;
                if (u < 0 || u > 1) continue;
                const V q = cross(s,e);
                const float v = dot(r.direction,q)/det;
                if (v < 0 || u+v > 1) continue;
                const float distance = dot(f,q)/det;
                if (distance <= Epsilon || distance >= result.t) continue;
                if (shadow) return true;
                result = {distance,unit(cross(e,f)),tri.color,tri.material};
            }
        }
        return result.t < original;
    }

    V lighting(V point, V normal, V position, V color, float strength) const {
        const V delta = position-point;
        const float distance = std::sqrt(dot(delta,delta));
        if (distance < 0.015f) return color*strength;
        const V dir = delta*(1/distance);
        const float diffuse = dot(normal,dir);
        if (diffuse <= 0) return {};
        Hit shadow{distance-Epsilon,{}, {}, Matte};
        if (hit({point+normal*0.004f,dir},shadow,true)) return {};
        return color*(strength*diffuse/(distance*distance+0.13f));
    }

    V trace(Ray ray) {
        V light{}, throughput{1,1,1};
        for (int bounce = 0; bounce < 5; ++bounce) {
            Hit h{100,{}, {},Matte};
            if (!hit(ray,h)) {
                light = light + throughput * V{0.075f,0.1f,0.17f} * (1 + std::max(0.0f, ray.direction.y));
                break;
            }
            if (h.material == Bolt) return light + throughput*h.color;
            const V point = ray.at(h.t);
            const bool front = dot(h.normal,ray.direction) < 0;
            const V normal = front ? h.normal : h.normal*(-1);
            const float cosine = -dot(normal,ray.direction);
            const V reflected = ray.direction+normal*(2*cosine);
            if (h.material == Glass) {
                const float ior = 1.48f;
                const float ratio = front ? 1 / ior : ior;
                const float k = 1-ratio*ratio*(1-cosine*cosine);
                const float grazing = 1-cosine;
                const float fresnel = 0.04f+0.96f*grazing*grazing*grazing*grazing*grazing;
                const V direction = k < 0 || random() < fresnel ? reflected :
                    unit(ray.direction*ratio + normal*(ratio*cosine-std::sqrt(k)));
                throughput = throughput * h.color;
                ray = {point+direction*0.004f,direction};
                continue;
            }
            if (h.material != Mirror) {
                V illumination{0.11f,0.13f,0.20f};
                illumination = illumination + lighting(point,normal,{-3+2*random(),5.6f,3+2*random()},
                                                       {1.0f,0.78f,0.58f}, 26);
                illumination = illumination + lighting(point,normal,{3.6f,3.4f,-2.3f},
                                                       {0.20f,0.52f,1.0f}, 15);
                illumination = illumination + lighting(point,normal,(ShotOrigin+(ShotEnd-ShotOrigin)*random()),
                                                       {1.0f,0.21f,0.025f}, 1.8f);
                light = light + throughput*h.color*illumination*(h.material == Tiles ? 0.74f : 1.0f);
            }
            if (h.material == Matte) break;
            throughput = throughput * (h.material == Mirror ? V{0.82f,0.86f,0.93f} : V{0.24f,0.24f,0.26f});
            ray = {point+normal*0.003f,reflected};
        }
        return light;
    }

    bool buildScene() {
        constexpr unsigned ShotgunFrame = 113; // shotatt1 in Quake's player frame list
        if (!actor("progs/player.mdl", ShotgunFrame, {-1.47f,0,0}, 1, 1.94f) ||
            !actor("progs/ogre.mdl", 0, {1.57f,0,0}, -1, 2.25f)) return false;
        for (int side : {-1,1}) {
            const float x = side*2.65f;
            quad({x-0.9f,0.12f,-2.4f}, {x+0.9f,0.12f,-2.4f}, {x+0.9f,2.65f,-2.4f},
                 {x-0.9f,2.65f,-2.4f}, {}, Mirror);
            quad({x-1,0.02f,-2.42f},{x+1,0.02f,-2.42f},{x+1,2.75f,-2.42f},
                 {x-1,2.75f,-2.42f},{0.31f,0.19f,0.06f},Matte);
        }
        prism({-2.56f,0,1.32f},0.8f,0.42f);
        prism({1.1f,0,1.75f},1.0f,0.65f);
        if (!count || overflow) return false;
        build(0,count);
        ArcadeLog::print("RAY DEMO: %u triangles, %u BVH nodes\n", count, used);
        return true;
    }
};

RayDemo::~RayDemo() { stop(); }

bool RayDemo::start() {
    stop();
    void* memory = heap_caps_malloc(sizeof(Scene), MALLOC_CAP_SPIRAM);
    if (!memory) return false;
    scene_ = new (memory) Scene;
    if (scene_->buildScene()) return true;
    stop();
    return false;
}

void RayDemo::stop() {
    if (!scene_) return;
    scene_->~Scene();
    heap_caps_free(scene_);
    scene_ = nullptr;
}

void RayDemo::draw(uint16_t* wire, uint32_t* palette) {
    auto& scene = *scene_;
    constexpr int pixels = Width * Height;
    constexpr V eye{4.35f,3.35f,8.15f};
    const V forward = unit(V{0,0.98f,0}-eye);
    const V right = unit(cross(forward,{0,1,0}));
    const V up = cross(right,forward);
    for (int i = 0; i < 150; ++i) {
        const unsigned index = (scene.cursor*1297) % pixels;
        const int x = index % Width, y = index / Width;
        const float u = (2*(x+scene.random())-Width)/Height*0.37f;
        const float v = (Height-2*(y+scene.random()))/Height*0.37f;
        if (scene.samples[index] < 2048) {
            scene.accumulated[index] = scene.accumulated[index] +
                scene.trace({eye,unit(forward+right*u+up*v)});
            ++scene.samples[index];
        }
        if (++scene.cursor == pixels) {
            scene.cursor = 0;
            if (++scene.passes == 1 || scene.passes == 4 || scene.passes == 16)
                ArcadeLog::print("RAY DEMO: %u samples per pixel\n", scene.passes);
        }
    }
    for (int i = 0; i < 1024; ++i)
        palette[i] = (((i >> 6)*1023/15) << 20) |
                     ((((i >> 3) & 7)*1023/7) << 10) | ((i & 7)*1023/7);
    constexpr int dither[2][2] = {{0,2},{3,1}};
    for (int y = 0; y < Height; ++y) {
        for (int x = 0; x < Width; ++x) {
            const int index = y*Width+x;
            const V color = scene.accumulated[index] * (1.0f / std::max(1, int(scene.samples[index])));
            for (int dy = 0; dy < 2; ++dy) {
                for (int dx = 0; dx < 2; ++dx) {
                    const auto quantize = [&](float linear, int levels) {
                        return std::clamp(int(std::sqrt(linear/(1+linear))*levels + (dither[dy][dx]+0.5f)*0.25f),0,levels);
                    };
                    wire[arcadePanelWireIndex(2*x+dx,2*y+dy)] =
                        (quantize(color.x,15)<<6) | (quantize(color.y,7)<<3) | quantize(color.z,7);
                }
            }
        }
    }
}
