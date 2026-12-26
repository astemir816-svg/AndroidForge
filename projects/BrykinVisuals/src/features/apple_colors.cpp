#include "apple_colors.hpp"
#include "time_changer.hpp"

#include <pl/memory/Hook.hpp>
#include <pl/memory/Signature.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace brykin::apple_colors {
namespace {
using ContextCtorFn = void (*)(void*, void*, void*, void*);
using ItemNameFn = std::string (*)(void*);
using RenderItemFn = std::uint64_t (*)(void*, void*, void*, unsigned int,
                                      unsigned char, std::uint64_t,
                                      float, float, float, float, float);

constexpr std::size_t kScreenColorHolder = 0x30;
constexpr std::size_t kShaderColorDirty = 0x10;

constexpr char kContextCtorPattern[] =
    "? ? ? D1 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? 91 56 D0 3B D5 "
    "F3 03 00 AA F4 03 02 AA ? ? ? F9 F5 03 01 AA ? ? ? F8 "
    "? ? ? ? ? ? ? 91 ? ? ? A9 ? ? ? A9 ? ? ? F9";
constexpr char kItemNamePattern[] =
    "? ? ? D1 ? ? ? A9 ? ? ? F9 ? ? ? A9 ? ? ? 91 55 D0 3B D5 "
    "F3 03 08 AA ? ? ? F9 ? ? ? F8 ? ? ? F9 ? ? ? A9 ? ? ? F9 ? ? ? B4 ? ? ? F9";
constexpr char kRenderItemPattern[] =
    "? ? ? D1 ? ? ? FD ? ? ? 6D ? ? ? 6D ? ? ? A9 ? ? ? A9 "
    "? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? A9 ? ? ? 91 5B D0 3B D5 F4 03 00 AA E0 03 02 AA";

std::atomic_bool g_goldenEnabled{false};
std::atomic_bool g_enchantedEnabled{false};
std::atomic<std::uint32_t> g_goldenColor{0xFFFFC94Du};
std::atomic<std::uint32_t> g_enchantedColor{0xFFA66BFFu};
std::atomic_bool g_installed{false};

void* g_ctorTarget = nullptr;
void* g_itemNameTarget = nullptr;
void* g_renderItemTarget = nullptr;
ContextCtorFn g_ctorOriginal = nullptr;
ItemNameFn g_itemName = nullptr;
RenderItemFn g_renderItemOriginal = nullptr;
thread_local void* g_currentScreenContext = nullptr;
thread_local void* g_currentRenderContext = nullptr;

bool validPtr(const void* ptr) {
    return ptr && reinterpret_cast<std::uintptr_t>(ptr) > 0x10000;
}

class ScopedItemTint {
public:
    ScopedItemTint(void* screenContext, std::uint32_t color) {
        if (!validPtr(screenContext)) return;
        auto* holder = *reinterpret_cast<std::byte**>(
            static_cast<std::byte*>(screenContext) + kScreenColorHolder);
        if (!holder) return;
        std::memcpy(saved_.data(), holder, sizeof(saved_));
        const std::array<float, 4> tint{
            ((color >> 16) & 0xFFu) / 255.f,
            ((color >> 8) & 0xFFu) / 255.f,
            (color & 0xFFu) / 255.f,
            1.f
        };
        std::memcpy(holder, tint.data(), sizeof(tint));
        holder[kShaderColorDirty] = std::byte{1};
        holder_ = holder;
    }
    ~ScopedItemTint() {
        if (!holder_) return;
        std::memcpy(holder_, saved_.data(), sizeof(saved_));
        holder_[kShaderColorDirty] = std::byte{1};
    }
    explicit operator bool() const { return holder_ != nullptr; }
private:
    std::byte* holder_ = nullptr;
    std::array<float, 4> saved_{};
};

void contextCtorHook(void* self, void* screenContext, void* client, void* game) {
    if (g_ctorOriginal) g_ctorOriginal(self, screenContext, client, game);
    g_currentRenderContext = self;
    g_currentScreenContext = screenContext;
}

std::uint64_t renderItemHook(void* itemRenderer, void* renderContext, void* stack,
                             unsigned int aux, unsigned char flags, std::uint64_t unknown,
                             float x, float y, float a, float b, float c) {
    if (g_itemName && validPtr(stack) && renderContext == g_currentRenderContext && validPtr(g_currentScreenContext)) {
        const std::string name = g_itemName(stack);
        if (name.find("enchanted_golden_apple") != std::string::npos) {
            if (g_enchantedEnabled.load(std::memory_order_relaxed)) {
                ScopedItemTint tint(g_currentScreenContext,
                    g_enchantedColor.load(std::memory_order_relaxed));
                if (tint && g_renderItemOriginal)
                    return g_renderItemOriginal(itemRenderer, renderContext, stack, aux, flags, unknown, x, y, a, b, c);
            }
        } else if (name.find("golden_apple") != std::string::npos &&
                   g_goldenEnabled.load(std::memory_order_relaxed)) {
            ScopedItemTint tint(g_currentScreenContext,
                g_goldenColor.load(std::memory_order_relaxed));
            if (tint && g_renderItemOriginal)
                return g_renderItemOriginal(itemRenderer, renderContext, stack, aux, flags, unknown, x, y, a, b, c);
        }
    }
    return g_renderItemOriginal
        ? g_renderItemOriginal(itemRenderer, renderContext, stack, aux, flags, unknown, x, y, a, b, c)
        : 0;
}

void setColor(std::atomic<std::uint32_t>& target, std::string_view hex) {
    if (!hex.empty() && hex.front() == '#') hex.remove_prefix(1);
    if (hex.size() != 6 && hex.size() != 8) return;
    std::uint32_t value = 0;
    const auto result = std::from_chars(hex.data(), hex.data() + hex.size(), value, 16);
    if (result.ec != std::errc{}) return;
    if (hex.size() == 6) value |= 0xFF000000u;
    target.store(value, std::memory_order_relaxed);
}
} // namespace

bool initialize() {
    if (g_installed) return true;
    if (!time_changer::targetBuildVerified()) return false;
    const auto ctor = pl::memory::resolveSignature(kContextCtorPattern, "libminecraftpe.so");
    const auto itemName = pl::memory::resolveSignature(kItemNamePattern, "libminecraftpe.so");
    const auto renderItem = pl::memory::resolveSignature(kRenderItemPattern, "libminecraftpe.so");
    if (!ctor || !itemName || !renderItem) return false;

    g_ctorTarget = reinterpret_cast<void*>(ctor);
    g_itemNameTarget = reinterpret_cast<void*>(itemName);
    g_renderItemTarget = reinterpret_cast<void*>(renderItem);
    g_itemName = reinterpret_cast<ItemNameFn>(g_itemNameTarget);

    if (pl::memory::hook(g_ctorTarget, reinterpret_cast<void*>(&contextCtorHook),
                         reinterpret_cast<void**>(&g_ctorOriginal)) != 0) goto fail;
    if (pl::memory::hook(g_renderItemTarget, reinterpret_cast<void*>(&renderItemHook),
                         reinterpret_cast<void**>(&g_renderItemOriginal)) != 0) goto fail;
    g_installed = true;
    return true;
fail:
    shutdown();
    return false;
}

void shutdown() {
    g_goldenEnabled.store(false, std::memory_order_relaxed);
    g_enchantedEnabled.store(false, std::memory_order_relaxed);
    if (g_ctorTarget) pl::memory::unhook(g_ctorTarget, reinterpret_cast<void*>(&contextCtorHook));
    if (g_renderItemTarget) pl::memory::unhook(g_renderItemTarget, reinterpret_cast<void*>(&renderItemHook));
    g_ctorTarget = g_itemNameTarget = g_renderItemTarget = nullptr;
    g_ctorOriginal = nullptr;
    g_itemName = nullptr;
    g_renderItemOriginal = nullptr;
    g_currentScreenContext = nullptr;
    g_currentRenderContext = nullptr;
    g_installed = false;
}

void setGoldenEnabled(bool enabled) {
    if (enabled && !g_installed) initialize();
    g_goldenEnabled.store(enabled && g_installed, std::memory_order_relaxed);
}
void setGoldenColor(std::string_view hex) { setColor(g_goldenColor, hex); }
void setEnchantedEnabled(bool enabled) {
    if (enabled && !g_installed) initialize();
    g_enchantedEnabled.store(enabled && g_installed, std::memory_order_relaxed);
}
void setEnchantedColor(std::string_view hex) { setColor(g_enchantedColor, hex); }
} // namespace brykin::apple_colors
