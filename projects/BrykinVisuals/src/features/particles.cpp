#include "particles.hpp"
#include "time_changer.hpp"

#include <pl/memory/Hook.hpp>
#include <pl/memory/Signature.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

namespace brykin::particles {
namespace {
using Clock = std::chrono::steady_clock;
using RenderFn = void (*)(void*, void*, void*);
using GetLocalPlayerFn = void* (*)(void*);
using AttackFn = bool (*)(void*, void*, bool, const void*);
using TessBeginFn = void (*)(void*, void*, int, int, int);
using TessColorFn = void (*)(void*, float, float, float, float);
using TessVertexFn = void (*)(void*, float, float, float);
using RenderMeshFn = void (*)(void*, void*, void*, char*);

struct Vec3 { float x, y, z; };
struct Particle { Vec3 pos, velocity; float age, lifetime, size; std::uint32_t color; };

constexpr std::size_t kActorStateVector = 0x230;
constexpr std::size_t kLevelRendererPlayer = 0x440;
constexpr std::size_t kCameraPosition = 0x61C;
constexpr std::size_t kSelectionBoxMaterial = 0x1090;
constexpr std::size_t kScreenTessellator = 0xB0;
constexpr std::size_t kScreenColorHolder = 0x30;
constexpr std::size_t kShaderColorDirty = 0x10;

constexpr char kClientGetPlayerPattern[] =
    "? ? ? D1 ? ? ? A9 ? ? ? F9 ? ? ? 91 53 D0 3B D5 E8 03 00 AA "
    "? ? ? 91 ? ? ? F9 ? ? ? 91 ? ? ? F8 ? ? ? ? ? ? ? 91 "
    "? ? ? ? ? ? ? 36 ? ? ? 91 ? ? ? 52 ? ? ? ? ? ? ? ? "
    "E0 03 1F AA ? ? ? F9 ? ? ? F8 1F 01 09 EB ? ? ? 54 "
    "? ? ? A9 ? ? ? F9 ? ? ? 91 C0 03 5F D6 ? ? ? ? C0 03 5F D6 C0 03 5F D6 ? ? ? A9 ? ? ? F9";
constexpr char kGameModeAttackPattern[] =
    "E3 03 02 AA ? ? ? 52 ? ? ? ? ? ? ? D1 ? ? ? A9 ? ? ? F9 ? ? ? A9 ? ? ? A9";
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

std::atomic_bool g_hitEnabled{false};
std::atomic_bool g_worldEnabled{false};
std::atomic_int g_hitColor{0x00FF4D8D};
std::atomic_int g_hitStyle{0};
std::atomic<float> g_hitIntensity{1.f};
std::atomic_int g_worldColor{0x0066CCFF};
std::atomic_int g_worldStyle{0};
std::atomic_int g_worldAmount{20};
std::atomic<float> g_worldDistance{16.f};
std::atomic<void*> g_localPlayer{nullptr};
std::atomic<std::uint32_t> g_rng{0xC0FFEEu};
std::mutex g_particleMutex;
std::vector<Particle> g_particles;
std::int64_t g_lastFrameNs = 0;
std::int64_t g_lastWorldSpawnNs = 0;
std::atomic_bool g_installed{false};

void* g_clientTarget = nullptr;
void* g_attackTarget = nullptr;
void* g_renderTarget = nullptr;
GetLocalPlayerFn g_clientOriginal = nullptr;
AttackFn g_attackOriginal = nullptr;
RenderFn g_renderOriginal = nullptr;
TessBeginFn g_tessBegin = nullptr;
TessColorFn g_tessColor = nullptr;
TessVertexFn g_tessVertex = nullptr;
RenderMeshFn g_renderMesh = nullptr;

std::int64_t nowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        Clock::now().time_since_epoch()).count();
}
bool validPtr(const void* ptr) {
    return ptr && reinterpret_cast<std::uintptr_t>(ptr) > 0x10000;
}
float random01() {
    auto x = g_rng.load(std::memory_order_relaxed);
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    g_rng.store(x, std::memory_order_relaxed);
    return static_cast<float>(x & 0x00FFFFFFu) / 16777215.f;
}
float randomRange(float low, float high) { return low + (high - low) * random01(); }

void addParticle(Vec3 pos, Vec3 velocity, float lifetime, float size, std::uint32_t color) {
    if (g_particles.size() >= 320) g_particles.erase(g_particles.begin(), g_particles.begin() + 32);
    g_particles.push_back({pos, velocity, 0.f, lifetime, size, color});
}

void* localPlayerHook(void* client) {
    void* player = g_clientOriginal ? g_clientOriginal(client) : nullptr;
    g_localPlayer.store(player, std::memory_order_release);
    return player;
}

bool attackHook(void* mode, void* target, bool predictiveSound, const void* hitPosition) {
    Vec3 origin{};
    bool gotPosition = false;
    const bool collect = g_hitEnabled.load(std::memory_order_relaxed) && validPtr(target);
    if (collect && validPtr(hitPosition)) {
        origin = *static_cast<const Vec3*>(hitPosition);
        gotPosition = std::isfinite(origin.x) && std::isfinite(origin.y) && std::isfinite(origin.z);
    }
    if (collect && !gotPosition) {
        void* component = *reinterpret_cast<void**>(
            static_cast<std::byte*>(target) + kActorStateVector);
        if (validPtr(component)) {
            origin = *static_cast<Vec3*>(component);
            gotPosition = std::isfinite(origin.x) && std::isfinite(origin.y) && std::isfinite(origin.z);
        }
    }

    const bool result = g_attackOriginal
        ? g_attackOriginal(mode, target, predictiveSound, hitPosition) : false;
    if (!result || !collect || !gotPosition) return result;

    const float intensity = std::clamp(g_hitIntensity.load(std::memory_order_relaxed), 0.1f, 3.f);
    const int style = std::clamp(g_hitStyle.load(std::memory_order_relaxed), 0, 3);
    const int count = std::clamp(static_cast<int>(10.f * intensity) + style * 3, 4, 36);
    const auto color = static_cast<std::uint32_t>(g_hitColor.load(std::memory_order_relaxed));
    std::lock_guard lock(g_particleMutex);
    for (int i = 0; i < count; ++i) {
        const float angle = randomRange(0.f, 6.2831853f);
        const float speed = randomRange(1.0f, 3.2f) * intensity;
        Vec3 velocity{};
        if (style == 0) {
            velocity = {std::cos(angle) * speed, randomRange(0.7f, 2.4f) * intensity,
                        std::sin(angle) * speed};
        } else if (style == 1) {
            velocity = {randomRange(-0.45f, 0.45f), randomRange(2.0f, 4.0f) * intensity,
                        randomRange(-0.45f, 0.45f)};
        } else if (style == 2) {
            velocity = {std::cos(angle) * speed, randomRange(-0.15f, 0.15f),
                        std::sin(angle) * speed};
        } else {
            velocity = {std::cos(angle) * speed * 1.6f, randomRange(-0.5f, 2.8f) * intensity,
                        std::sin(angle) * speed * 1.6f};
        }
        addParticle(origin, velocity, randomRange(0.35f, 0.8f), randomRange(0.035f, 0.075f), color);
    }
    return result;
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

void drawParticleVertices(void* tess, const Particle& particle,
                           float camX, float camY, float camZ) {
    const float alpha = std::clamp(1.f - particle.age / particle.lifetime, 0.f, 1.f);
    const auto sourceAlpha = ((particle.color >> 24) & 0xFFu) ? ((particle.color >> 24) & 0xFFu) : 255u;
    const auto color = (particle.color & 0x00FFFFFFu) |
        (static_cast<std::uint32_t>(sourceAlpha * alpha) << 24);
    const float r = ((color >> 16) & 0xFF) / 255.f;
    const float g = ((color >> 8) & 0xFF) / 255.f;
    const float b = (color & 0xFF) / 255.f;
    const float a = ((color >> 24) & 0xFF) / 255.f;
    const float x = particle.pos.x - camX;
    const float y = particle.pos.y - camY;
    const float z = particle.pos.z - camZ;
    const float s = particle.size;
    g_tessColor(tess, r, g, b, a);
    g_tessVertex(tess, x - s, y, z); g_tessVertex(tess, x + s, y, z);
    g_tessVertex(tess, x, y - s, z); g_tessVertex(tess, x, y + s, z);
    g_tessVertex(tess, x, y, z - s); g_tessVertex(tess, x, y, z + s);
}

void renderParticles(void* levelRenderer, void* screen) {
    if ((!g_hitEnabled.load(std::memory_order_relaxed) &&
         !g_worldEnabled.load(std::memory_order_relaxed)) ||
        !validPtr(levelRenderer) || !validPtr(screen) ||
        !g_tessBegin || !g_tessColor || !g_tessVertex || !g_renderMesh) return;

    void* local = g_localPlayer.load(std::memory_order_acquire);
    if (!validPtr(local)) return;
    void* component = *reinterpret_cast<void**>(
        static_cast<std::byte*>(local) + kActorStateVector);
    if (!validPtr(component)) return;
    const Vec3 playerPos = *static_cast<Vec3*>(component);

    const auto now = nowNs();
    float dt = g_lastFrameNs == 0 ? 0.f :
        std::clamp(static_cast<float>(now - g_lastFrameNs) / 1'000'000'000.f, 0.f, 0.05f);
    g_lastFrameNs = now;

    std::vector<Particle> snapshot;
    {
        std::lock_guard lock(g_particleMutex);
        for (auto& p : g_particles) {
            p.age += dt;
            p.pos.x += p.velocity.x * dt;
            p.pos.y += p.velocity.y * dt;
            p.pos.z += p.velocity.z * dt;
            p.velocity.y -= 2.2f * dt;
        }
        g_particles.erase(std::remove_if(g_particles.begin(), g_particles.end(),
            [](const Particle& p) { return p.age >= p.lifetime; }), g_particles.end());

        if (g_worldEnabled.load(std::memory_order_relaxed) &&
            now - g_lastWorldSpawnNs >= 140'000'000LL) {
            g_lastWorldSpawnNs = now;
            const int amount = std::clamp(g_worldAmount.load(std::memory_order_relaxed), 1, 100);
            const int count = std::clamp(amount / 8 + 1, 2, 14);
            const float distance = std::clamp(g_worldDistance.load(std::memory_order_relaxed), 4.f, 48.f);
            const int style = std::clamp(g_worldStyle.load(std::memory_order_relaxed), 0, 3);
            const auto color = static_cast<std::uint32_t>(g_worldColor.load(std::memory_order_relaxed));
            for (int i = 0; i < count; ++i) {
                const float angle = randomRange(0.f, 6.2831853f);
                const float radius = randomRange(1.f, distance);
                const Vec3 pos{
                    playerPos.x + std::cos(angle) * radius,
                    playerPos.y + randomRange(-1.f, 2.5f),
                    playerPos.z + std::sin(angle) * radius
                };
                const float lift = style == 0 ? 0.15f : (style == 1 ? 0.7f : (style == 2 ? -0.1f : 0.35f));
                addParticle(pos, {randomRange(-0.15f,0.15f), lift, randomRange(-0.15f,0.15f)},
                            randomRange(1.2f, 2.5f), 0.045f, color);
            }
        }
        snapshot = g_particles;
    }

    if (snapshot.empty()) return;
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
    g_tessBegin(tess, nullptr, 4, static_cast<int>(snapshot.size() * 6), 0);
    for (const auto& particle : snapshot) {
        drawParticleVertices(tess, particle, camX, camY, camZ);
    }
    alignas(8) char renderData[0x58]{};
    g_renderMesh(screen, tess, material, renderData);
}

void renderHook(void* levelRenderer, void* screen, void* view) {
    if (g_renderOriginal) g_renderOriginal(levelRenderer, screen, view);
    renderParticles(levelRenderer, screen);
}
} // namespace

bool initialize() {
    if (g_installed) return true;
    if (!time_changer::targetBuildVerified()) return false;
    const auto client = pl::memory::resolveSignature(kClientGetPlayerPattern, "libminecraftpe.so");
    const auto attack = pl::memory::resolveSignature(kGameModeAttackPattern, "libminecraftpe.so");
    const auto render = pl::memory::resolveSignature(kRenderLevelPattern, "libminecraftpe.so");
    const auto begin = pl::memory::resolveSignature(kTessBeginPattern, "libminecraftpe.so");
    const auto color = pl::memory::resolveSignature(kTessColorPattern, "libminecraftpe.so");
    const auto vertex = pl::memory::resolveSignature(kTessVertexPattern, "libminecraftpe.so");
    const auto mesh = pl::memory::resolveSignature(kRenderMeshPattern, "libminecraftpe.so");
    if (!client || !attack || !render || !begin || !color || !vertex || vertex < 32 || !mesh) return false;

    g_clientTarget = reinterpret_cast<void*>(client);
    g_attackTarget = reinterpret_cast<void*>(attack);
    g_renderTarget = reinterpret_cast<void*>(render);
    g_tessBegin = reinterpret_cast<TessBeginFn>(begin);
    g_tessColor = reinterpret_cast<TessColorFn>(color);
    g_tessVertex = reinterpret_cast<TessVertexFn>(vertex - 32);
    g_renderMesh = reinterpret_cast<RenderMeshFn>(mesh);

    if (pl::memory::hook(g_clientTarget, reinterpret_cast<void*>(&localPlayerHook),
                         reinterpret_cast<void**>(&g_clientOriginal)) != 0) goto fail;
    if (pl::memory::hook(g_attackTarget, reinterpret_cast<void*>(&attackHook),
                         reinterpret_cast<void**>(&g_attackOriginal)) != 0) goto fail;
    if (pl::memory::hook(g_renderTarget, reinterpret_cast<void*>(&renderHook),
                         reinterpret_cast<void**>(&g_renderOriginal)) != 0) goto fail;
    g_installed = true;
    return true;
fail:
    shutdown();
    return false;
}

void shutdown() {
    g_hitEnabled.store(false, std::memory_order_relaxed);
    g_worldEnabled.store(false, std::memory_order_relaxed);
    if (g_clientTarget) pl::memory::unhook(g_clientTarget, reinterpret_cast<void*>(&localPlayerHook));
    if (g_attackTarget) pl::memory::unhook(g_attackTarget, reinterpret_cast<void*>(&attackHook));
    if (g_renderTarget) pl::memory::unhook(g_renderTarget, reinterpret_cast<void*>(&renderHook));
    g_clientTarget = g_attackTarget = g_renderTarget = nullptr;
    g_clientOriginal = nullptr;
    g_attackOriginal = nullptr;
    g_renderOriginal = nullptr;
    g_tessBegin = nullptr; g_tessColor = nullptr; g_tessVertex = nullptr; g_renderMesh = nullptr;
    g_localPlayer.store(nullptr, std::memory_order_release);
    { std::lock_guard lock(g_particleMutex); g_particles.clear(); }
    g_lastFrameNs = 0;
    g_lastWorldSpawnNs = 0;
    g_installed = false;
}

void setHitEnabled(bool enabled) {
    if (enabled && !g_installed) initialize();
    g_hitEnabled.store(enabled && g_installed, std::memory_order_relaxed);
    if (!g_hitEnabled.load(std::memory_order_relaxed) &&
        !g_worldEnabled.load(std::memory_order_relaxed)) {
        std::lock_guard lock(g_particleMutex);
        g_particles.clear();
    }
}
void setHitColor(std::string_view hex) {
    if (!hex.empty() && hex.front() == '#') hex.remove_prefix(1);
    std::uint32_t value = 0;
    const auto result = std::from_chars(hex.data(), hex.data() + hex.size(), value, 16);
    if (result.ec == std::errc{} && (hex.size() == 6 || hex.size() == 8)) {
        if (hex.size() == 6) value |= 0xFF000000u;
        g_hitColor.store(static_cast<int>(value), std::memory_order_relaxed);
    }
}
void setHitStyle(int style) { g_hitStyle.store(std::clamp(style, 0, 3), std::memory_order_relaxed); }
void setHitIntensity(float value) {
    if (std::isfinite(value)) g_hitIntensity.store(std::clamp(value, 0.1f, 3.f), std::memory_order_relaxed);
}
void setWorldEnabled(bool enabled) {
    if (enabled && !g_installed) initialize();
    g_worldEnabled.store(enabled && g_installed, std::memory_order_relaxed);
    if (!g_hitEnabled.load(std::memory_order_relaxed) &&
        !g_worldEnabled.load(std::memory_order_relaxed)) {
        std::lock_guard lock(g_particleMutex);
        g_particles.clear();
    }
}
void setWorldColor(std::string_view hex) {
    if (!hex.empty() && hex.front() == '#') hex.remove_prefix(1);
    std::uint32_t value = 0;
    const auto result = std::from_chars(hex.data(), hex.data() + hex.size(), value, 16);
    if (result.ec == std::errc{} && (hex.size() == 6 || hex.size() == 8)) {
        if (hex.size() == 6) value |= 0xFF000000u;
        g_worldColor.store(static_cast<int>(value), std::memory_order_relaxed);
    }
}
void setWorldStyle(int style) { g_worldStyle.store(std::clamp(style, 0, 3), std::memory_order_relaxed); }
void setWorldAmount(int amount) { g_worldAmount.store(std::clamp(amount, 1, 100), std::memory_order_relaxed); }
void setWorldDistance(float distance) {
    if (std::isfinite(distance)) g_worldDistance.store(std::clamp(distance, 4.f, 48.f), std::memory_order_relaxed);
}
} // namespace brykin::particles
