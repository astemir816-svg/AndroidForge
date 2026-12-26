#include "player_outline.hpp"
#include "time_changer.hpp"

#include <pl/memory/Hook.hpp>
#include <pl/memory/Signature.hpp>

#include <dlfcn.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
#include <mutex>
#include <chrono>

namespace brykin::player_outline {
namespace {
using RenderFn = void (*)(void*, void*, void*);
using GetLocalPlayerFn = void* (*)(void*);
using IsPlayerFn = bool (*)(void*);
using IsInvisibleFn = bool (*)(void*);

using FreeFn = void (*)(void*);
using TessBeginFn = void (*)(void*, void*, int, int, int);
using TessColorFn = void (*)(void*, float, float, float, float);
using TessVertexFn = void (*)(void*, float, float, float);
using RenderMeshFn = void (*)(void*, void*, void*, char*);

struct Vec3 { float x, y, z; };
struct AABB { Vec3 min, max; };
struct ActorEntry { void* actor; float distanceSquared; };
struct NativeVector { ActorEntry* begin; ActorEntry* end; ActorEntry* capacityEnd; };
using FetchNearbyFn = NativeVector (*)(void*, const Vec3&, int);
static_assert(sizeof(Vec3) == 0x0C);
static_assert(sizeof(AABB) == 0x18);
static_assert(sizeof(ActorEntry) == 0x10);
static_assert(sizeof(NativeVector) == 0x18);

constexpr std::size_t kActorStateVector = 0x230;
constexpr std::size_t kAabbComponentOffset = 8;
constexpr std::size_t kAabbData = 0;
constexpr std::size_t kLevelRendererPlayer = 0x440;
constexpr std::size_t kCameraPosition = 0x61C;
constexpr std::size_t kSelectionBoxMaterial = 0x1090;
constexpr std::size_t kScreenTessellator = 0xB0;
constexpr std::size_t kScreenColorHolder = 0x30;
constexpr std::size_t kShaderColorDirty = 0x10;
constexpr int kPlayerActorQueryType = 0x100;

constexpr char kClientGetPlayerPattern[] =
    "? ? ? D1 ? ? ? A9 ? ? ? F9 ? ? ? 91 53 D0 3B D5 E8 03 00 AA "
    "? ? ? 91 ? ? ? F9 ? ? ? 91 ? ? ? F8 ? ? ? ? ? ? ? 91 "
    "? ? ? ? ? ? ? 36 ? ? ? 91 ? ? ? 52 ? ? ? ? ? ? ? ? "
    "E0 03 1F AA ? ? ? F9 ? ? ? F8 1F 01 09 EB ? ? ? 54 "
    "? ? ? A9 ? ? ? F9 ? ? ? 91 C0 03 5F D6 ? ? ? ? C0 03 5F D6 C0 03 5F D6 ? ? ? A9 ? ? ? F9";
constexpr char kRenderLevelPattern[] =
    "? ? ? D1 ? ? ? FD ? ? ? 6D ? ? ? 6D ? ? ? 6D ? ? ? A9 ? ? ? F9 "
    "? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? 91 57 D0 3B D5 F3 03 00 AA";
constexpr char kFetchNearbyPattern[] =
    "? ? ? D1 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 "
    "? ? ? 91 5B D0 3B D5 F3 03 08 AA F5 03 02 2A ? ? ? F9";
constexpr char kIsPlayerPattern[] =
    "? ? ? F9 ? ? ? 52 ? ? ? 72 ? ? ? A9 08 01 0B CB ? ? ? D3 ? ? ? 51 "
    "0C 01 0A 8A ? ? ? B9 6B 0D 0C 8B ? ? ? F9 ? ? ? F9 ? ? ? B1 "
    "? ? ? 54 8B 15 0B 8B ? ? ? B9 BF 01 0A 6B ? ? ? 54 ? ? ? F9 "
    "7F 01 09 EB ? ? ? 54 ? ? ? F9 ? ? ? B4 ? ? ? A9 ? ? ? D3 "
    "6B 01 09 CB 5F 0D 8B EB ? ? ? 54 ? ? ? F8 ? ? ? B4 ? ? ? 92 "
    "? ? ? 12 ? ? ? 92 ? ? ? B8 28 01 08 4A ? ? ? 12 1F 01 09 6B "
    "E0 27 9F 1A C0 03 5F D6 E0 03 1F 2A C0 03 5F D6 ? ? ? D1 ? ? ? FD ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? 91 56 D0 3B D5";
constexpr char kIsInvisiblePattern[] =
    "? ? ? 91 ? ? ? 52 ? ? ? ? ? ? ? D1 ? ? ? A9 ? ? ? A9 ? ? ? 91 "
    "54 D0 3B D5 ? ? ? F9 ? ? ? F8 ? ? ? 39 ? ? ? F9";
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
std::atomic_int g_color{0x00FFB347};
std::atomic<float> g_thickness{1.5f};
std::atomic<void*> g_localPlayer{nullptr};
std::atomic_bool g_installed{false};
std::mutex g_cacheMutex;
std::vector<AABB> g_cachedBoxes;
std::int64_t g_lastQueryNs = 0;

void* g_clientTarget = nullptr;
void* g_renderTarget = nullptr;
GetLocalPlayerFn g_clientOriginal = nullptr;
RenderFn g_renderOriginal = nullptr;
IsPlayerFn g_isPlayer = nullptr;
IsInvisibleFn g_isInvisible = nullptr;
FetchNearbyFn g_fetchNearby = nullptr;
FreeFn g_freeBuffer = nullptr;
TessBeginFn g_tessBegin = nullptr;
TessColorFn g_tessColor = nullptr;
TessVertexFn g_tessVertex = nullptr;
RenderMeshFn g_renderMesh = nullptr;

std::int64_t nowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool validPtr(const void* ptr) {
    return ptr && reinterpret_cast<std::uintptr_t>(ptr) > 0x10000;
}

void* localPlayerHook(void* client) {
    void* player = g_clientOriginal ? g_clientOriginal(client) : nullptr;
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

bool readAabb(void* actor, AABB& out) {
    if (!validPtr(actor)) return false;
    auto* bytes = static_cast<std::byte*>(actor);
    void* component = *reinterpret_cast<void**>(bytes + kActorStateVector + kAabbComponentOffset);
    if (!validPtr(component)) return false;
    const auto value = *reinterpret_cast<AABB*>(
        static_cast<std::byte*>(component) + kAabbData);
    if (!std::isfinite(value.min.x) || !std::isfinite(value.min.y) ||
        !std::isfinite(value.min.z) || !std::isfinite(value.max.x) ||
        !std::isfinite(value.max.y) || !std::isfinite(value.max.z) ||
        value.max.x <= value.min.x || value.max.y <= value.min.y ||
        value.max.z <= value.min.z) return false;
    out = value;
    return true;
}

void appendAabbVertices(void* tess, const AABB& box,
                         float camX, float camY, float camZ, std::uint32_t color) {
    const float r = ((color >> 16) & 0xFF) / 255.f;
    const float g = ((color >> 8) & 0xFF) / 255.f;
    const float b = (color & 0xFF) / 255.f;
    const float a = ((color >> 24) & 0xFF) / 255.f;
    g_tessColor(tess, r, g, b, a);

    const float x0 = box.min.x - camX, x1 = box.max.x - camX;
    const float y0 = box.min.y - camY, y1 = box.max.y - camY;
    const float z0 = box.min.z - camZ, z1 = box.max.z - camZ;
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
}

void drawPlayers(void* levelRenderer, void* screen) {
    if (!g_enabled.load(std::memory_order_relaxed)) return;
    void* local = g_localPlayer.load(std::memory_order_acquire);
    if (!validPtr(local) || !validPtr(levelRenderer) || !validPtr(screen) ||
        !g_fetchNearby || !g_freeBuffer || !g_isPlayer || !g_isInvisible ||
        !g_tessBegin || !g_tessColor || !g_tessVertex || !g_renderMesh) return;

    void* lrp = *reinterpret_cast<void**>(
        static_cast<std::byte*>(levelRenderer) + kLevelRendererPlayer);
    if (!validPtr(lrp)) return;
    const auto* camera = reinterpret_cast<const float*>(
        static_cast<const std::byte*>(lrp) + kCameraPosition);
    const float camX = camera[0], camY = camera[1], camZ = camera[2];

    void* tess = *reinterpret_cast<void**>(
        static_cast<std::byte*>(screen) + kScreenTessellator);
    void* material = static_cast<std::byte*>(lrp) + kSelectionBoxMaterial;
    if (!validPtr(tess) || !validPtr(*reinterpret_cast<void**>(material))) return;

    ScopedWhiteShaderColor shader(screen);
    if (!shader) return;

    const auto now = nowNs();
    bool refresh = false;
    {
        std::lock_guard lock(g_cacheMutex);
        refresh = now - g_lastQueryNs >= 100'000'000LL;
    }
    if (refresh) {
        std::vector<AABB> freshBoxes;
        const Vec3 extent{32.f, 32.f, 32.f};
        NativeVector actors = g_fetchNearby(local, extent, kPlayerActorQueryType);
        if (actors.begin) {
            if (actors.end && actors.end >= actors.begin) {
                std::size_t count = 0;
                for (auto* entry = actors.begin; entry < actors.end && count < 96; ++entry, ++count) {
                    void* actor = entry->actor;
                    if (!validPtr(actor) || actor == local || !g_isPlayer(actor) || g_isInvisible(actor)) continue;
                    AABB box{};
                    if (readAabb(actor, box)) freshBoxes.push_back(box);
                }
            }
            g_freeBuffer(actors.begin);
        }
        std::lock_guard lock(g_cacheMutex);
        g_cachedBoxes.swap(freshBoxes);
        g_lastQueryNs = now;
    }
    std::vector<AABB> boxes;
    {
        std::lock_guard lock(g_cacheMutex);
        boxes = g_cachedBoxes;
    }
    if (boxes.empty()) return;

    const auto base = static_cast<std::uint32_t>(g_color.load(std::memory_order_relaxed));
    const float thickness = std::clamp(g_thickness.load(std::memory_order_relaxed), 0.5f, 4.f);
    const int layers = std::clamp(static_cast<int>(std::ceil(thickness)), 1, 4);
    g_tessBegin(tess, nullptr, 4, static_cast<int>(boxes.size() * layers * 24), 0);
    for (const auto& box : boxes) {
        for (int layer = 0; layer < layers; ++layer) {
            const float pad = 0.0125f * static_cast<float>(layer);
            std::uint32_t color = (base & 0x00FFFFFFu) | 0xFF000000u;
            if (g_glow.load(std::memory_order_relaxed) && layer > 0) {
                const auto alpha = static_cast<std::uint32_t>(0xFF / (layer + 1));
                color = (base & 0x00FFFFFFu) | (alpha << 24);
            }
            AABB expanded{{box.min.x - pad, box.min.y - pad, box.min.z - pad},
                          {box.max.x + pad, box.max.y + pad, box.max.z + pad}};
            appendAabbVertices(tess, expanded, camX, camY, camZ, color);
        }
    }
    alignas(8) char renderData[0x58]{};
    g_renderMesh(screen, tess, material, renderData);
}

void renderHook(void* levelRenderer, void* screen, void* view) {
    if (g_renderOriginal) g_renderOriginal(levelRenderer, screen, view);
    drawPlayers(levelRenderer, screen);
}

} // namespace

bool initialize() {
    if (g_installed) return true;
    if (!time_changer::targetBuildVerified()) return false;

    const auto client = pl::memory::resolveSignature(kClientGetPlayerPattern, "libminecraftpe.so");
    const auto render = pl::memory::resolveSignature(kRenderLevelPattern, "libminecraftpe.so");
    const auto fetch = pl::memory::resolveSignature(kFetchNearbyPattern, "libminecraftpe.so");
    const auto isPlayer = pl::memory::resolveSignature(kIsPlayerPattern, "libminecraftpe.so");
    const auto isInvisible = pl::memory::resolveSignature(kIsInvisiblePattern, "libminecraftpe.so");
    const auto begin = pl::memory::resolveSignature(kTessBeginPattern, "libminecraftpe.so");
    const auto color = pl::memory::resolveSignature(kTessColorPattern, "libminecraftpe.so");
    const auto vertex = pl::memory::resolveSignature(kTessVertexPattern, "libminecraftpe.so");
    const auto mesh = pl::memory::resolveSignature(kRenderMeshPattern, "libminecraftpe.so");
    if (!client || !render || !fetch || !isPlayer || !isInvisible || !begin ||
        !color || !vertex || vertex < 32 || !mesh) return false;

    g_clientTarget = reinterpret_cast<void*>(client);
    g_renderTarget = reinterpret_cast<void*>(render);
    g_fetchNearby = reinterpret_cast<FetchNearbyFn>(fetch);
    g_isPlayer = reinterpret_cast<IsPlayerFn>(isPlayer);
    g_isInvisible = reinterpret_cast<IsInvisibleFn>(isInvisible);
    g_tessBegin = reinterpret_cast<TessBeginFn>(begin);
    g_tessColor = reinterpret_cast<TessColorFn>(color);
    g_tessVertex = reinterpret_cast<TessVertexFn>(vertex - 32);
    g_renderMesh = reinterpret_cast<RenderMeshFn>(mesh);

    void* library = dlopen("libminecraftpe.so", RTLD_NOW | RTLD_NOLOAD);
    if (library) {
        g_freeBuffer = reinterpret_cast<FreeFn>(dlsym(library, "_ZdlPv"));
        dlclose(library);
    }
    if (!g_freeBuffer) goto fail;

    if (pl::memory::hook(g_clientTarget, reinterpret_cast<void*>(&localPlayerHook),
                         reinterpret_cast<void**>(&g_clientOriginal)) != 0) goto fail;
    if (pl::memory::hook(g_renderTarget, reinterpret_cast<void*>(&renderHook),
                         reinterpret_cast<void**>(&g_renderOriginal)) != 0) goto fail;
    g_installed = true;
    return true;

fail:
    shutdown();
    return false;
}

void shutdown() {
    g_enabled.store(false, std::memory_order_relaxed);
    if (g_clientTarget) pl::memory::unhook(g_clientTarget, reinterpret_cast<void*>(&localPlayerHook));
    if (g_renderTarget) pl::memory::unhook(g_renderTarget, reinterpret_cast<void*>(&renderHook));
    g_clientTarget = nullptr;
    g_renderTarget = nullptr;
    g_clientOriginal = nullptr;
    g_renderOriginal = nullptr;
    g_isPlayer = nullptr;
    g_isInvisible = nullptr;
    g_fetchNearby = nullptr;
    g_freeBuffer = nullptr;
    g_tessBegin = nullptr;
    g_tessColor = nullptr;
    g_tessVertex = nullptr;
    g_renderMesh = nullptr;
    g_localPlayer.store(nullptr, std::memory_order_release);
    { std::lock_guard lock(g_cacheMutex); g_cachedBoxes.clear(); g_lastQueryNs = 0; }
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

void setThickness(float value) {
    if (std::isfinite(value)) g_thickness.store(std::clamp(value, 0.5f, 4.f), std::memory_order_relaxed);
}

void setGlow(bool enabled) {
    g_glow.store(enabled, std::memory_order_relaxed);
}
} // namespace brykin::player_outline
