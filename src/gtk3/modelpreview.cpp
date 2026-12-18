#include "modelpreview.h"
#include "core/util.h"
#include "core/jsonutil.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <vector>

namespace {

constexpr int Supersample = 2;
constexpr int MaxCubes = 200000;
constexpr int MaxTriangles = 300000;
constexpr int MaterialCount = 69;
constexpr int Fallback = 24;
constexpr float Ambient = 0.45f;
constexpr float Occlusion = 0.5f;
constexpr float FieldOfView = 35.0f;
constexpr float Turn = 225.0f;
constexpr float Margin = 0.08f;
constexpr float Pi = 3.14159265358979323846f;

constexpr std::array<uint8_t, 8> Identity = {20, 120, 124, 24, 4, 104, 100, 0};

constexpr std::array<uint32_t, MaterialCount> Colors = {
    0xb43429, 0x85241d, 0x5a0f08, 0xd9a76e, 0xa389af, 0x4194e3, 0x295696, 0x002c64,
    0xa04e06, 0x735e89, 0x6d8315, 0x4d5a08, 0x283800, 0x632a05, 0x42335a, 0xda7b09,
    0xbf5d00, 0x9e3d00, 0xfece65, 0xb69042, 0xa8a7a5, 0x838283, 0x575657, 0x212121,
    0x746342, 0x7cc5ee, 0x321f18, 0x5e1f1a, 0x54b413, 0x828285, 0x784426, 0x6f5128,
    0x495458, 0x717170, 0x877948, 0x315449, 0x6d5519, 0x611717, 0xa37914, 0x6c6c6c,
    0x4b4642, 0x534d49, 0xe79898, 0x2b3853, 0xff34a1, 0x490a09, 0x25341d, 0x123851,
    0x5d5454, 0x7ba76a, 0x747374, 0x43741c, 0x840425, 0x301b00, 0x924102, 0xcde7ed,
    0x505817, 0xaf8b40, 0x7f7d7f, 0xaedcf3, 0x535151, 0x27749e, 0x3f5067, 0x7b797a,
    0x9746f7, 0x796f6f, 0x7c6f82, 0x774c4a, 0x706e6d,
};

float degToRad(float d) { return d * Pi / 180.0f; }

float emission(int material) {
    switch (material) {
    case 26: return 0.75f;
    case 28: return 0.7f;
    case 45:
    case 46: return 1.0f;
    case 47: return 0.5f;
    case 55: return 0.9f;
    case 64: return 0.4f;
    default: return 0.0f;
    }
}

struct Vec {
    float x = 0, y = 0, z = 0;
};

Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec operator*(Vec a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

Vec normalized(Vec v) {
    float len = std::sqrt(dot(v, v));
    return len > 0 ? v * (1.0f / len) : v;
}

Vec yaw(Vec v, float degrees) {
    float c = std::cos(degToRad(degrees)), s = std::sin(degToRad(degrees));
    return {c * v.x + s * v.z, v.y, -s * v.x + c * v.z};
}

Vec pitch(Vec v, float degrees) {
    float c = std::cos(degToRad(degrees)), s = std::sin(degToRad(degrees));
    return {v.x, c * v.y - s * v.z, s * v.y + c * v.z};
}

struct Face {
    std::array<int, 4> corners;
    std::array<int, 3> normal;
    int own;
    int opposite;
};

constexpr std::array<Face, 6> Faces = {{
    {{0, 1, 2, 3}, {0, 1, 0}, 1, 2},
    {{4, 5, 6, 7}, {0, -1, 0}, 2, 1},
    {{7, 6, 1, 0}, {0, 0, -1}, 4, 8},
    {{5, 4, 3, 2}, {0, 0, 1}, 8, 4},
    {{4, 7, 0, 3}, {-1, 0, 0}, 16, 32},
    {{6, 5, 2, 1}, {1, 0, 0}, 32, 16},
}};

struct Cube {
    int16_t x = 0, y = 0, z = 0;
    std::array<uint8_t, 8> corners = Identity;
    std::array<uint8_t, 6> materials{};
    uint8_t sides = 0;
};

struct Triangle {
    std::array<Vec, 3> v;
    std::array<float, 3> ao;
    Vec normal;
    uint8_t material = Fallback;
};

uint64_t cubeKey(int x, int y, int z) {
    return (static_cast<uint64_t>(static_cast<uint16_t>(x)) << 32) |
           (static_cast<uint64_t>(static_cast<uint16_t>(y)) << 16) |
           static_cast<uint64_t>(static_cast<uint16_t>(z));
}

int32_t readBeI32(const uint8_t *p) {
    uint32_t u = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
    return static_cast<int32_t>(u);
}

int16_t readBeI16(const uint8_t *p) {
    uint16_t u = (uint16_t(p[0]) << 8) | uint16_t(p[1]);
    return static_cast<int16_t>(u);
}

float readBeFloat(const uint8_t *p) {
    uint32_t u = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
    float f = 0;
    std::memcpy(&f, &u, sizeof(f));
    return f;
}

uint8_t unindentedSides(const std::array<uint8_t, 8> &corners) {
    uint8_t mask = 0;
    for (const auto &f : Faces) {
        bool intact = true;
        for (int c : f.corners) {
            if (corners[c] != Identity[c]) { intact = false; break; }
        }
        if (intact) mask |= static_cast<uint8_t>(f.own);
    }
    return mask;
}

Vec cornerPos(int x, int y, int z, uint8_t encoded) {
    int cx = encoded / 25;
    int cy = (encoded / 5) % 5;
    int cz = encoded % 5;
    return {
        static_cast<float>(x) - 0.5f + cx * 0.25f,
        static_cast<float>(y) - 0.5f + cy * 0.25f,
        static_cast<float>(z) - 0.5f + cz * 0.25f,
    };
}

size_t cubesStart(std::string_view file) {
    if (file.size() >= 24 && file.substr(0, 4) == "OKI1") {
        int32_t modelId = readBeI32(reinterpret_cast<const uint8_t *>(file.data() + 4));
        return modelId > 0 ? 24 : file.size();
    }
    if (file.size() >= 8 && file.substr(0, 4) == "OKM1") {
        return 8;
    }
    return 0;
}

size_t scaleAt(std::string_view file) {
    return (file.size() >= 4 && file.substr(0, 4) == "OKI1") ? 12 : 4;
}

std::unordered_map<uint64_t, Cube> decodeCubes(std::string_view file) {
    std::unordered_map<uint64_t, Cube> cubes;
    size_t pos = cubesStart(file);
    if (pos + 4 > file.size()) return cubes;
    const auto *data = reinterpret_cast<const uint8_t *>(file.data());
    int32_t count = readBeI32(data + pos);
    pos += 4;
    if (count <= 0) return cubes;

    for (int32_t i = 0; i < count && pos + 7 <= file.size(); ++i) {
        int16_t x = readBeI16(data + pos);
        int16_t y = readBeI16(data + pos + 2);
        int16_t z = readBeI16(data + pos + 4);
        uint8_t flags = data[pos + 6];
        pos += 7;

        std::array<uint8_t, 8> corners = Identity;
        if ((flags & 1) == 0) {
            if (pos + 8 > file.size()) break;
            std::memcpy(corners.data(), data + pos, 8);
            pos += 8;
        }

        std::array<uint8_t, 6> mats{};
        if (flags & 2) {
            if (pos + 1 > file.size()) break;
            mats.fill(data[pos++]);
        } else {
            if (pos + 6 > file.size()) break;
            std::memcpy(mats.data(), data + pos, 6);
            pos += 6;
        }

        int run = std::max(static_cast<int>(flags >> 2), 1);
        uint8_t sides = unindentedSides(corners);
        for (int step = 0; step < run; ++step) {
            if (static_cast<int>(cubes.size()) >= MaxCubes) return cubes;
            Cube c;
            c.x = static_cast<int16_t>(x + step);
            c.y = y;
            c.z = z;
            c.corners = corners;
            c.materials = mats;
            c.sides = sides;
            cubes[cubeKey(c.x, c.y, c.z)] = c;
        }
    }
    return cubes;
}

float cornerOcclusion(const std::unordered_map<uint64_t, Cube> &cubes, const Cube &c,
                      const Face &face, uint8_t cornerVal) {
    Vec p = cornerPos(0, 0, 0, cornerVal);
    int nx = face.normal[0], ny = face.normal[1], nz = face.normal[2];
    int bx = c.x + nx, by = c.y + ny, bz = c.z + nz;

    std::array<int, 3> step0{0, 0, 0}, step1{0, 0, 0};
    int sx = p.x >= 0 ? 1 : -1;
    int sy = p.y >= 0 ? 1 : -1;
    int sz = p.z >= 0 ? 1 : -1;
    if (nx != 0) {
        step0 = {0, sy, 0};
        step1 = {0, 0, sz};
    } else if (ny != 0) {
        step0 = {sx, 0, 0};
        step1 = {0, 0, sz};
    } else {
        step0 = {sx, 0, 0};
        step1 = {0, sy, 0};
    }

    int freeCount = 0;
    for (int a = 0; a <= 1; ++a) {
        for (int b = 0; b <= 1; ++b) {
            int tx = bx + a * step0[0] + b * step1[0];
            int ty = by + a * step0[1] + b * step1[1];
            int tz = bz + a * step0[2] + b * step1[2];
            if (cubes.find(cubeKey(tx, ty, tz)) == cubes.end()) ++freeCount;
        }
    }
    return freeCount * 0.25f;
}

void buildMesh(const std::unordered_map<uint64_t, Cube> &cubes, std::vector<Triangle> &tris) {
    for (const auto &[_, c] : cubes) {
        for (size_t fi = 0; fi < Faces.size(); ++fi) {
            const Face &f = Faces[fi];
            auto nit = cubes.find(cubeKey(c.x + f.normal[0], c.y + f.normal[1], c.z + f.normal[2]));
            if (nit != cubes.end() && (c.sides & f.own) && (nit->second.sides & f.opposite)) {
                continue;
            }
            if (static_cast<int>(tris.size()) + 2 > MaxTriangles) return;
            std::array<Vec, 4> pts;
            std::array<float, 4> aos;
            for (int k = 0; k < 4; ++k) {
                uint8_t cv = c.corners[f.corners[k]];
                pts[k] = cornerPos(c.x, c.y, c.z, cv);
                aos[k] = cornerOcclusion(cubes, c, f, cv);
            }
            Vec n{static_cast<float>(f.normal[0]), static_cast<float>(f.normal[1]), static_cast<float>(f.normal[2])};
            uint8_t mat = c.materials[fi];
            tris.push_back({{pts[0], pts[3], pts[2]}, {aos[0], aos[3], aos[2]}, n, mat});
            tris.push_back({{pts[2], pts[1], pts[0]}, {aos[2], aos[1], aos[0]}, n, mat});
        }
    }
}

struct BoneDef {
    const char *name;
    Vec offset;
    float qx, qy, qz, qw;
};

constexpr std::array<BoneDef, 8> AvatarBones = {{
    {"Head",    {-0.1875f, 0.1259f,  0.0000f}, 0.0000f,  0.7071f,  0.0000f, 0.7071f},
    {"Torso",   { 0.1875f, 0.1218f, -0.0338f}, 0.0000f, -0.7071f,  0.0000f, 0.7071f},
    {"LArm",    {-0.3355f, 0.0618f, -0.1766f}, 0.1233f,  0.6963f, -0.0451f, 0.7057f},
    {"RArm",    { 0.3076f, 0.0592f,  0.1327f}, 0.0434f, -0.7057f,  0.1039f, 0.6994f},
    {"LUpLeg",  {-0.2972f, 0.2843f, -0.0774f}, 0.0000f, -0.1771f,  0.0000f, 0.9842f},
    {"LLowLeg", {-0.2236f, 0.0386f,  0.0834f}, 0.0000f,  0.5707f,  0.0000f, 0.8212f},
    {"RUpLeg",  { 0.0550f, 0.2843f, -0.0338f}, 0.0000f,  0.0000f,  0.0000f, 1.0000f},
    {"RLowLeg", { 0.1800f, 0.0386f,  0.0912f}, 0.0000f,  0.7071f,  0.0000f, 0.7071f},
}};

Vec rotateQuat(Vec v, float qx, float qy, float qz, float qw) {
    Vec q{qx, qy, qz};
    Vec t = cross(q, v) * 2.0f;
    return v + t * qw + cross(q, t);
}

ModelPreview::ImageBuffer rasterize(std::vector<Triangle> &tris, int width, int height, Vec eye, Vec lightDir) {
    ModelPreview::ImageBuffer out;
    if (tris.empty() || width <= 0 || height <= 0) return out;

    Vec low{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    Vec high{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
    for (const auto &t : tris) {
        for (const auto &v : t.v) {
            low.x = std::min(low.x, v.x); low.y = std::min(low.y, v.y); low.z = std::min(low.z, v.z);
            high.x = std::max(high.x, v.x); high.y = std::max(high.y, v.y); high.z = std::max(high.z, v.z);
        }
    }
    Vec center = (low + high) * 0.5f;
    float extent = std::max({high.x - low.x, high.y - low.y, high.z - low.z});
    if (extent <= 1e-6f) return out;
    float fit = 2.0f / extent;

    Vec forward = normalized(eye * -1.0f);
    Vec right = normalized(cross({0.0f, 1.0f, 0.0f}, forward));
    Vec up = cross(forward, right);
    float focal = 1.0f / std::tan(degToRad(FieldOfView * 0.5f));
    Vec light = normalized(lightDir);

    struct ProjTri {
        float x[3], y[3], w[3], ao[3];
        uint8_t r, g, b;
        float diffuse, glow;
    };
    std::vector<ProjTri> proj;
    proj.reserve(tris.size());

    float minX = std::numeric_limits<float>::max(), maxX = std::numeric_limits<float>::lowest();
    float minY = std::numeric_limits<float>::max(), maxY = std::numeric_limits<float>::lowest();

    for (const auto &t : tris) {
        Vec p0 = (t.v[0] - center) * fit;
        Vec p1 = (t.v[1] - center) * fit;
        Vec p2 = (t.v[2] - center) * fit;

        Vec gn = cross(p1 - p0, p2 - p0);
        float gnLen = std::sqrt(dot(gn, gn));
        if (gnLen < 1e-7f) continue;
        gn = gn * (1.0f / gnLen);
        if (dot(gn, t.normal) < 0.0f) gn = gn * -1.0f;

        Vec centroid = (p0 + p1 + p2) * (1.0f / 3.0f);
        if (dot(gn, eye - centroid) <= 0.0f) continue;

        Vec pts[3] = {p0, p1, p2};
        ProjTri pt{};
        bool behind = false;
        for (int k = 0; k < 3; ++k) {
            Vec rel = pts[k] - eye;
            float z = dot(rel, forward);
            if (z <= 0.05f) { behind = true; break; }
            float invZ = 1.0f / z;
            pt.x[k] = dot(rel, right) * focal * invZ;
            pt.y[k] = -dot(rel, up) * focal * invZ;
            pt.w[k] = invZ;
            pt.ao[k] = t.ao[k];
            minX = std::min(minX, pt.x[k]); maxX = std::max(maxX, pt.x[k]);
            minY = std::min(minY, pt.y[k]); maxY = std::max(maxY, pt.y[k]);
        }
        if (behind) continue;

        int mat = t.material < MaterialCount ? t.material : Fallback;
        uint32_t col = Colors[mat];
        pt.r = static_cast<uint8_t>((col >> 16) & 0xFF);
        pt.g = static_cast<uint8_t>((col >> 8) & 0xFF);
        pt.b = static_cast<uint8_t>(col & 0xFF);
        pt.diffuse = std::max(0.0f, dot(gn, light)) * 0.65f;
        pt.glow = emission(mat);
        proj.push_back(pt);
    }

    if (proj.empty() || maxX <= minX || maxY <= minY) return out;

    int ssW = width * Supersample;
    int ssH = height * Supersample;
    float usableW = ssW * (1.0f - 2.0f * Margin);
    float usableH = ssH * (1.0f - 2.0f * Margin);
    float scale = std::min(usableW / (maxX - minX), usableH / (maxY - minY));
    float midX = (minX + maxX) * 0.5f;
    float midY = (minY + maxY) * 0.5f;

    std::vector<uint8_t> ssRgba(static_cast<size_t>(ssW) * ssH * 4, 0);
    std::vector<float> zbuf(static_cast<size_t>(ssW) * ssH, 0.0f);

    for (const auto &pt : proj) {
        float sx[3], sy[3];
        for (int k = 0; k < 3; ++k) {
            sx[k] = ssW * 0.5f + (pt.x[k] - midX) * scale;
            sy[k] = ssH * 0.5f + (pt.y[k] - midY) * scale;
        }
        float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sx[2] - sx[0]);
        if (std::abs(area) < 1e-4f) continue;
        float invArea = 1.0f / area;

        int x0 = std::max(0, static_cast<int>(std::floor(std::min({sx[0], sx[1], sx[2]}))));
        int x1 = std::min(ssW - 1, static_cast<int>(std::ceil(std::max({sx[0], sx[1], sx[2]}))));
        int y0 = std::max(0, static_cast<int>(std::floor(std::min({sy[0], sy[1], sy[2]}))));
        int y1 = std::min(ssH - 1, static_cast<int>(std::ceil(std::max({sy[0], sy[1], sy[2]}))));

        for (int y = y0; y <= y1; ++y) {
            float py = y + 0.5f;
            for (int x = x0; x <= x1; ++x) {
                float px = x + 0.5f;
                float b0 = ((sx[1] - px) * (sy[2] - py) - (sy[1] - py) * (sx[2] - px)) * invArea;
                float b1 = ((sx[2] - px) * (sy[0] - py) - (sy[2] - py) * (sx[0] - px)) * invArea;
                float b2 = 1.0f - b0 - b1;
                if (b0 < -1e-4f || b1 < -1e-4f || b2 < -1e-4f) continue;

                float w = b0 * pt.w[0] + b1 * pt.w[1] + b2 * pt.w[2];
                size_t idx = static_cast<size_t>(y) * ssW + x;
                if (w <= zbuf[idx]) continue;
                zbuf[idx] = w;

                float ao = b0 * pt.ao[0] + b1 * pt.ao[1] + b2 * pt.ao[2];
                float lit = (1.0f - Occlusion) + Occlusion * ao;
                int cr = std::min(255, static_cast<int>(pt.r * ((Ambient + pt.diffuse * 1.000f) * lit + pt.glow)));
                int cg = std::min(255, static_cast<int>(pt.g * ((Ambient + pt.diffuse * 0.988f) * lit + pt.glow)));
                int cb = std::min(255, static_cast<int>(pt.b * ((Ambient + pt.diffuse * 0.753f) * lit + pt.glow)));

                ssRgba[idx * 4 + 0] = static_cast<uint8_t>(std::max(0, cr));
                ssRgba[idx * 4 + 1] = static_cast<uint8_t>(std::max(0, cg));
                ssRgba[idx * 4 + 2] = static_cast<uint8_t>(std::max(0, cb));
                ssRgba[idx * 4 + 3] = 255;
            }
        }
    }

    // 2x2 box-filter downsample
    out.width = width;
    out.height = height;
    out.rgba.resize(static_cast<size_t>(width) * height * 4, 0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            int r = 0, g = 0, b = 0, a = 0;
            for (int dy = 0; dy < Supersample; ++dy) {
                for (int dx = 0; dx < Supersample; ++dx) {
                    size_t sidx = (static_cast<size_t>(y * Supersample + dy) * ssW + (x * Supersample + dx)) * 4;
                    int sa = ssRgba[sidx + 3];
                    r += ssRgba[sidx + 0] * sa;
                    g += ssRgba[sidx + 1] * sa;
                    b += ssRgba[sidx + 2] * sa;
                    a += sa;
                }
            }
            size_t didx = (static_cast<size_t>(y) * width + x) * 4;
            int avgA = a / (Supersample * Supersample);
            if (a > 0) {
                out.rgba[didx + 0] = static_cast<uint8_t>(r / a);
                out.rgba[didx + 1] = static_cast<uint8_t>(g / a);
                out.rgba[didx + 2] = static_cast<uint8_t>(b / a);
                out.rgba[didx + 3] = static_cast<uint8_t>(avgA);
            }
        }
    }
    return out;
}

} // namespace

namespace ModelPreview {

int cubeCount(std::string_view file) {
    size_t pos = cubesStart(file);
    if (pos + 4 > file.size()) return 0;
    int32_t c = readBeI32(reinterpret_cast<const uint8_t *>(file.data() + pos));
    return std::max(c, 0);
}

bool hasScale(std::string_view file) {
    return cubesStart(file) != 0 && file.size() >= scaleAt(file) + 4;
}

float scale(std::string_view file) {
    if (!hasScale(file)) return 1.0f;
    float s = readBeFloat(reinterpret_cast<const uint8_t *>(file.data() + scaleAt(file)));
    return (std::isfinite(s) && s > 0.0f) ? s : 1.0f;
}

ImageBuffer renderRgba(std::string_view file, int width, int height) {
    auto cubes = decodeCubes(file);
    if (cubes.empty()) return {};
    std::vector<Triangle> tris;
    buildMesh(cubes, tris);
    for (auto &t : tris) {
        for (auto &v : t.v) v = yaw(v, Turn);
        t.normal = yaw(t.normal, Turn);
    }
    Vec light = yaw(pitch({0.0f, 0.0f, 1.0f}, 50.0f), -30.0f) * -1.0f;
    return rasterize(tris, width, height, {2.4f, 2.6f, -3.8f}, light);
}

ImageBuffer renderAvatarRgba(std::string_view avatarJson, int width, int height) {
    auto parsed = nlohmann::json::parse(avatarJson, nullptr, false);
    nlohmann::json parts;
    if (parsed.is_array()) parts = parsed;
    else if (parsed.is_object() && parsed.contains("parts") && parsed["parts"].is_array()) parts = parsed["parts"];
    else return {};

    std::vector<Triangle> allTris;
    for (const auto &part : parts) {
        if (!part.is_object()) continue;
        std::string boneName = JsonUtil::get(part, "bone", "");
        const BoneDef *bone = nullptr;
        for (const auto &b : AvatarBones) {
            if (b.name == boneName) { bone = &b; break; }
        }
        if (!bone) continue;
        std::string cubesB64 = JsonUtil::get(part, "cubes", "");
        if (cubesB64.empty()) continue;
        std::string rawCubes = Util::base64Decode(cubesB64);
        auto cubes = decodeCubes(rawCubes);
        if (cubes.empty()) continue;

        float sc = JsonUtil::get(part, "scale", 0.125f);
        if (!std::isfinite(sc) || sc <= 0.0f || sc > 100.0f) sc = 0.125f;

        std::vector<Triangle> partTris;
        buildMesh(cubes, partTris);
        for (auto &t : partTris) {
            for (auto &v : t.v) {
                v = rotateQuat(v * sc, bone->qx, bone->qy, bone->qz, bone->qw) + bone->offset;
                v = yaw(v, -25.0f);
            }
            t.normal = yaw(rotateQuat(t.normal, bone->qx, bone->qy, bone->qz, bone->qw), -25.0f);
            allTris.push_back(t);
            if (static_cast<int>(allTris.size()) >= MaxTriangles) break;
        }
    }
    return rasterize(allTris, width, height, {0.0f, 1.1f, 4.4f}, {0.35f, 0.75f, 0.85f});
}

PixbufPtr render(std::string_view file, int width, int height) {
    auto buf = renderRgba(file, width, height);
    return buf.empty() ? nullptr : ImageUtil::fromRgba(buf.rgba, buf.width, buf.height);
}

PixbufPtr renderAvatar(std::string_view avatarJson, int width, int height) {
    auto buf = renderAvatarRgba(avatarJson, width, height);
    return buf.empty() ? nullptr : ImageUtil::fromRgba(buf.rgba, buf.width, buf.height);
}

} // namespace ModelPreview
