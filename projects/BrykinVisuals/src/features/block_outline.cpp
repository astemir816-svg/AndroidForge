#include "block_outline.hpp"
#include "time_changer.hpp"

#include <pl/memory/Hook.hpp>
#include <pl/memory/Signature.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace brykin::block_outline {
namespace {
using RenderFn = void (*)(void*, void*, void*);
using GetLocalPlayerFn = void* (*)(void*);
using GetHitResultFn = void* (*)(void*);
using TessBeginFn = void (*)(void*, void*, int, int, int);
using TessColorFn = void (*)(void*, float, float, float, float);
using TessVertexFn = void (*)(void*, float, float, float);
using RenderMeshFn = void (*)(void*, void*, void*, char*);

constexpr std::size_t kActorLevel = 0x1F0;
constexpr std::size_t kLevelRendererPlayer = 0x440;
constexpr std::size_t kCameraPosition = 0x61C;
constexpr std::size_t kSelectionBoxMaterial = 0x1090;
constexpr std::size_t kScreenTessellator = 0xB0;
constexpr std::size_t kScreenColorHolder = 0x30;
constexpr std::size_t kShaderColorDirty = 0x10;
constexpr std::size_t kHitStartPosition = 0;
constexpr std::size_t kHitType = 24;
constexpr std::size_t kHitPosition = 44;

constexpr char kClientGetPlayerPattern[] =
    "? ? ? D1 ? ? ? A9 ? ? ? F9 ? ? ? 91 53 D0 3B D5 E8 03 00 AA "
    "? ? ? 91 ? ? ? F9 ? ? ? 91 ? ? ? F8 ? ? ? ? ? ? ? 91 "
    "? ? ? ? ? ? ? 36 ? ? ? 91 ? ? ? 52 ? ? ? ? ? ? ? ? "
    "E0 03 1F AA ? ? ? F9 ? ? ? F8 1F 01 09 EB ? ? ? 54 "
    "? ? ? A9 ? ? ? F9 ? ? ? 91 C0 03 5F D6 ? ? ? ? C0 03 5F D6 C0 03 5F D6 ? ? ? A9 ? ? ? F9";
constexpr char kLevelGetHitResultPattern[] =
    "? ? ? F9 C0 03 5F D6 ? ? ? F9 ? ? ? ? ? ? ? A9 ? ? ? A9 ? ? ? A9 "
    "FD 03 00 91 ? ? ? F9 ? ? ? F9 ? ? ? B4 ? ? ? A9 F3 03 00 AA F4 03 08 AA "
    "? ? ? B4 ? ? ? 91 ? ? ? 52 ? ? ? ? ? ? ? F9 ? ? ? F9 ? ? ? B4 "
    "? ? ? F9 ? ? ? 39 ? ? ? F9 ? ? ? 36 ? ? ? A9 ? ? ? A9 ? ? ? A8 C0 03 5F D6 "
    "? ? ? ? ? ? ? 91 C0 03 5F D6";
constexpr char kRenderLevelPattern[] =
    "? ? ? D1 ? ? ? FD ? ? ? 6D ? ? ? 6D ? ? ? 6D ? ? ? A9 ? ? ? F9 "
    "? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? 91 57 D0 3B D5 F3 03 00 AA";
constexpr char kTessBeginPattern[] =
    "? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 FD 03 00 91 ? ? ? 39 ? ? ? 39 08 01 09 2A";
constexpr char kTessColorPattern[] =
    "? ? ? 52 ? ? ? 39 04 01 27 1E 00 08 24 1E 21 08 24 1E 42 08 24 1E 63 08 24 1E 08 00 38 1E";
constexpr char kTessVertexPattern[] =
    "? ? ? A9 FD 43 01 91 5B D0 3B D5 68 17 40 F9 E8 17 00 F9 08 90 42 B9 09 94 42 B9 1F 01 09 6B";
constexpr char kRenderMeshPattern[] =
    "? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 FD 03 00 91 ? ? ? D1 57 D0 3B D5 F6 03 00 AA E0 03 01 AA ? ? ? F9 F4 03 03 AA F5 03 02 AA";

std::atomic_bool g_enabled{false};
std::atomic_bool g_glow{true};
std::atomic_int g_color{0x0042E8C5};
std::atomic_int g_opacity{90};
std::atomic<float> g_thickness{1.5f};
std::atomic<void*> g_localPlayer{nullptr};
std::atomic_bool g_installed{false};

void* g_clientGetPlayerTarget = nullptr;
void* g_levelHitTarget = nullptr;
void* g_renderTarget = nullptr;
void* g_tessBeginTarget = nullptr;
void* g_tessColorTarget = nullptr;
void* g_tessVertexTarget = nullptr;
void* g_renderMeshTarget = nullptr;

GetLocalPlayerFn g_clientGetPlayerOriginal = nullptr;
GetHitResultFn g_levelHitOriginal = nullptr;
RenderFn g_renderOriginal = nullptr;
TessBeginFn g_tessBegin = nullptr;
TessColorFn g_tessColor = nullptr;
TessVertexFn g_tessVertex = nullptr;
RenderMeshFn g_renderMesh = nullptr;

bool validPtr(const void* ptr) {
    return ptr && reinterpret_cast<std::uintptr_t>(ptr) > 0x10000;
}

void* getLocalPlayerHook(void* client) {
    void* player = g_clientGetPlayerOriginal ? g_clientGetPlayerOriginal(client) : nullptr;
    g_localPlayer.store(player, std::memory_order_release);
    return player;
}

class ScopedWhiteShaderColor {
public:
    explicit ScopedWhiteShaderColor(void* screen) {
        if (!validPtr(screen)) return;
        auto* holder = *reinterpret_cast<std::byte**>(
            static_cast<std::byte*>(screen) + kScreenColorHolder);
        if (!holder) return;
        std::memcpy(saved_.data(), holder, sizeof(saved_));
        const std::array<float, 4> white{1.f, 1.f, 1.f, 1.f};
        std::memcpy(holder, white.data(), sizeof(white));
        holder[kShaderColorDirty] = std::byte{1};
        holder_ = holder;
    }
    ~ScopedWhiteShaderColor() {
        if (!holder_) return;
        std::memcpy(holder_, saved_.data(), sizeof(saved_));
        holder_[kShaderColorDirty] = std::byte{1};
    }
    explicit operator bool() const { return holder_ != nullptr; }
private:
    std::byte* holder_ = nullptr;
    std::array<float, 4> saved_{};
};

void drawBox(void* screen, void* tess, void* material,
             float x, float y, float z, float camX, float camY, float camZ,
             std::uint32_t color, float pad) {
    const float r = ((color >> 16) & 0xFF) / 255.f;
    const float g = ((color >> 8) & 0xFF) / 255.f;
    const float b = (color & 0xFF) / 255.f;
    const float a = ((color >> 24) & 0xFF) / 255.f;
    g_tessBegin(tess, nullptr, 4, 24, 0);
    g_tessColor(tess, r, g, b, a);

    const float x0 = x - pad - camX, x1 = x + 1.f + pad - camX;
    const float y0 = y - pad - camY, y1 = y + 1.f + pad - camY;
    const float z0 = z - pad - camZ, z1 = z + 1.f + pad - camZ;
    const auto line = [&](float ax, float ay, float az, float bx, float by, float bz) {
        g_tessVertex(tess, ax, ay, az);
        g_tessVertex(tess, bx, by, bz);
    };
    line(x0,y0,z0,x1,y0,z0); line(x1,y0,z0,x1,y0,z1);
    line(x1,y0,z1,x0,y0,z1); line(x0,y0,z1,x0,y0,z0);
    line(x0,y1,z0,x1,y1,z0); line(x1,y1,z0,x1,y1,z1);
    line(x1,y1,z1,x0,y1,z1); line(x0,y1,z1,x0,y1,z0);
    line(x0,y0,z0,x0,y1,z0); line(x1,y0,z0,x1,y1,z0);
    line(x1,y0,z1,x1,y1,z1); line(x0,y0,z1,x0,y1,z1);

    alignas(8) char renderData[0x58]{};
    g_renderMesh(screen, tess, material, renderData);
}

void drawBlockOutline(void* levelRenderer, void* screen) {
    if (!g_enabled.load(std::memory_order_relaxed) || !g_localPlayer.load(std::memory_order_acquire)) return;
    if (!g_levelHitOriginal || !g_tessBegin || !g_tessColor || !g_tessVertex || !g_renderMesh) return;
    if (!validPtr(levelRenderer) || !validPtr(screen)) return;

    void* player = g_localPlayer.load(std::memory_order_acquire);
    void* level = *reinterpret_cast<void**>(static_cast<std::byte*>(player) + kActorLevel);
    if (!validPtr(level)) return;
    void* hit = g_levelHitOriginal(level);
    if (!validPtr(hit)) return;
    const int hitType = *reinterpret_cast<int*>(static_cast<std::byte*>(hit) + kHitType);
    if (hitType != 0) return;

    struct Vec3 { float x, y, z; };
    const auto start = *reinterpret_cast<Vec3*>(static_cast<std::byte*>(hit) + kHitStartPosition);
    const auto point = *reinterpret_cast<Vec3*>(static_cast<std::byte*>(hit) + kHitPosition);
    const float dx = point.x - start.x, dy = point.y - start.y, dz = point.z - start.z;
    const float length = std::sqrt(dx*dx + dy*dy + dz*dz);
    if (!std::isfinite(length) || length < 0.0001f) return;
    const float bx = point.x - dx / length * 0.002f;
    const float by = point.y - dy / length * 0.002f;
    const float bz = point.z - dz / length * 0.002f;
    const float x = std::floor(bx), y = std::floor(by), z = std::floor(bz);

    void* lrp = *reinterpret_cast<void**>(static_cast<std::byte*>(levelRenderer) + kLevelRendererPlayer);
    if (!validPtr(lrp)) return;
    const auto* camera = reinterpret_cast<const float*>(
        static_cast<const std::byte*>(lrp) + kCameraPosition);
    const float camX = camera[0], camY = camera[1], camZ = camera[2];

    void* tess = *reinterpret_cast<void**>(static_cast<std::byte*>(screen) + kScreenTessellator);
    void* material = static_cast<std::byte*>(lrp) + kSelectionBoxMaterial;
    if (!validPtr(tess) || !validPtr(*reinterpret_cast<void**>(material))) return;

    ScopedWhiteShaderColor shader(screen);
    if (!shader) return;

    const auto base = static_cast<std::uint32_t>(g_color.load(std::memory_order_relaxed));
    const int alpha = std::clamp(g_opacity.load(std::memory_order_relaxed), 0, 100) * 255 / 100;
    const auto color = (base & 0x00FFFFFFu) | (static_cast<std::uint32_t>(alpha) << 24);
    const float thickness = std::clamp(g_thickness.load(std::memory_order_relaxed), 0.5f, 4.0f);
    const int layers = std::clamp(static_cast<int>(std::ceil(thickness)), 1, 4);

    for (int i = 0; i < layers; ++i) {
        const float pad = 0.0125f * static_cast<float>(i);
        std::uint32_t layerColor = color;
        if (g_glow.load(std::memory_order_relaxed) && i > 0) {
            const auto layerAlpha = static_cast<std::uint32_t>(alpha / (i + 1));
            layerColor = (color & 0x00FFFFFFu) | (layerAlpha << 24);
        }
        drawBox(screen, tess, material, x, y, z, camX, camY, camZ, layerColor, pad);
    }
}

void renderHook(void* levelRenderer, void* screen, void* view) {
    if (g_renderOriginal) g_renderOriginal(levelRenderer, screen, view);
    drawBlockOutline(levelRenderer, screen);
}

} // namespace

bool initialize() {
    if (g_installed) return true;
    if (!time_changer::targetBuildVerified()) return false;

    const auto getPlayer = pl::memory::resolveSignature(kClientGetPlayerPattern, "libminecraftpe.so");
    const auto getHit = pl::memory::resolveSignature(kLevelGetHitResultPattern, "libminecraftpe.so");
    const auto render = pl::memory::resolveSignature(kRenderLevelPattern, "libminecraftpe.so");
    const auto begin = pl::memory::resolveSignature(kTessBeginPattern, "libminecraftpe.so");
    const auto color = pl::memory::resolveSignature(kTessColorPattern, "libminecraftpe.so");
    const auto vertexMatch = pl::memory::resolveSignature(kTessVertexPattern, "libminecraftpe.so");
    const auto mesh = pl::memory::resolveSignature(kRenderMeshPattern, "libminecraftpe.so");
    if (!getPlayer || !getHit || !render || !begin || !color || !vertexMatch || !mesh || vertexMatch < 32) return false;

    g_clientGetPlayerTarget = reinterpret_cast<void*>(getPlayer);
    g_levelHitTarget = reinterpret_cast<void*>(getHit);
    g_renderTarget = reinterpret_cast<void*>(render);
    g_tessBeginTarget = reinterpret_cast<void*>(begin);
    g_tessColorTarget = reinterpret_cast<void*>(color);
    g_tessVertexTarget = reinterpret_cast<void*>(vertexMatch - 32);
    g_renderMeshTarget = reinterpret_cast<void*>(mesh);

    g_tessBegin = reinterpret_cast<TessBeginFn>(g_tessBeginTarget);
    g_tessColor = reinterpret_cast<TessColorFn>(g_tessColorTarget);
    g_tessVertex = reinterpret_cast<TessVertexFn>(g_tessVertexTarget);
    g_renderMesh = reinterpret_cast<RenderMeshFn>(g_renderMeshTarget);

    if (pl::memory::hook(g_clientGetPlayerTarget, reinterpret_cast<void*>(&getLocalPlayerHook),
                         reinterpret_cast<void**>(&g_clientGetPlayerOriginal)) != 0) goto fail;
    if (pl::memory::hook(g_renderTarget, reinterpret_cast<void*>(&renderHook),
                         reinterpret_cast<void**>(&g_renderOriginal)) != 0) goto fail;
    g_levelHitOriginal = reinterpret_cast<GetHitResultFn>(g_levelHitTarget);
    g_installed = true;
    return true;

fail:
    shutdown();
    return false;
}

void shutdown() {
    g_enabled.store(false, std::memory_order_relaxed);
    if (g_clientGetPlayerTarget) pl::memory::unhook(g_clientGetPlayerTarget, reinterpret_cast<void*>(&getLocalPlayerHook));
    if (g_renderTarget) pl::memory::unhook(g_renderTarget, reinterpret_cast<void*>(&renderHook));
    g_clientGetPlayerTarget = nullptr;
    g_renderTarget = nullptr;
    g_levelHitTarget = nullptr;
    g_tessBeginTarget = nullptr;
    g_tessColorTarget = nullptr;
    g_tessVertexTarget = nullptr;
    g_renderMeshTarget = nullptr;
    g_clientGetPlayerOriginal = nullptr;
    g_levelHitOriginal = nullptr;
    g_renderOriginal = nullptr;
    g_tessBegin = nullptr;
    g_tessColor = nullptr;
    g_tessVertex = nullptr;
    g_renderMesh = nullptr;
    g_localPlayer.store(nullptr, std::memory_order_release);
    g_installed = false;
}

void setEnabled(bool enabled) {
    if (enabled && !g_installed) initialize();
    g_enabled.store(enabled && g_installed, std::memory_order_relaxed);
}

void setColor(std::string_view hex) {
    if (!hex.empty() && hex.front() == '#') hex.remove_prefix(1);
    if (hex.size() != 6 && hex.size() != 8) return;
    std::uint32_t value = 0;
    const auto result = std::from_chars(hex.data(), hex.data() + hex.size(), value, 16);
    if (result.ec == std::errc{}) g_color.store(static_cast<int>(value), std::memory_order_relaxed);
}

void setOpacity(int percent) {
    g_opacity.store(std::clamp(percent, 0, 100), std::memory_order_relaxed);
}

void setThickness(float value) {
    if (std::isfinite(value)) g_thickness.store(std::clamp(value, 0.5f, 4.0f), std::memory_order_relaxed);
}

void setGlow(bool enabled) {
    g_glow.store(enabled, std::memory_order_relaxed);
}
} // namespace brykin::block_outline
