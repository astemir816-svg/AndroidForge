#include "time_changer.hpp"

#include <pl/memory/Hook.hpp>
#include <pl/memory/Signature.hpp>

#include <link.h>
#include <elf.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>

namespace brykin::time_changer {
namespace {
using Clock = std::chrono::steady_clock;
using GetTimeFn = int (*)(void*);
using SetTimeFn = void (*)(void*, int);

constexpr char kExpectedBuildId[] = "eb291b883dfdfaff70c4999c2eabd61885ae3e15";
constexpr char kGetTimePattern[] =
    "? ? ? F9 08 51 46 F9 00 01 3F D6 08 00 40 F9 09 0D 40 F9 "
    "E8 03 00 91 20 01 3F D6 E8 03 40 F9";
constexpr char kSetTimePattern[] =
    "? ? ? D1 ? ? ? A9 ? ? ? A9 ? ? ? 91 54 D0 3B D5 F3 03 01 2A "
    "? ? ? F9 ? ? ? F8 ? ? ? F9 ? ? ? F9 00 01 3F D6 ? ? ? F9";
constexpr std::uintptr_t kGetTimeAdjustment = 32;

std::atomic_bool g_enabled{false};
std::atomic_bool g_smooth{true};
std::atomic_int g_mode{0};
std::atomic_int g_manualTime{6000};
std::atomic_int g_lastRealTime{0};
std::atomic_int g_transitionFrom{6000};
std::atomic<std::int64_t> g_transitionStartNs{0};
std::atomic_bool g_hooksInstalled{false};
void* g_getTimeTarget = nullptr;
void* g_setTimeTarget = nullptr;
GetTimeFn g_getTimeOriginal = nullptr;
SetTimeFn g_setTimeOriginal = nullptr;

std::int64_t nowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        Clock::now().time_since_epoch()).count();
}

int readBuildId(dl_phdr_info* info, std::size_t, void* opaque) {
    auto* found = static_cast<bool*>(opaque);
    const char* path = info->dlpi_name ? info->dlpi_name : "";
    const char* base = std::strrchr(path, '/');
    base = base ? base + 1 : path;
    if (std::strcmp(base, "libminecraftpe.so") != 0) return 0;

    for (ElfW(Half) i = 0; i < info->dlpi_phnum; ++i) {
        const auto& ph = info->dlpi_phdr[i];
        if (ph.p_type != PT_NOTE || ph.p_memsz < sizeof(ElfW(Nhdr))) continue;
        const auto* cursor = reinterpret_cast<const unsigned char*>(info->dlpi_addr + ph.p_vaddr);
        const auto* end = cursor + ph.p_memsz;
        while (cursor + sizeof(ElfW(Nhdr)) <= end) {
            const auto* note = reinterpret_cast<const ElfW(Nhdr)*>(cursor);
            cursor += sizeof(ElfW(Nhdr));
            const auto nameSize = (note->n_namesz + 3u) & ~3u;
            const auto descSize = (note->n_descsz + 3u) & ~3u;
            if (cursor + nameSize + descSize > end) break;
            const auto* name = cursor;
            const auto* desc = cursor + nameSize;
            if (note->n_type == NT_GNU_BUILD_ID && note->n_namesz >= 3 &&
                std::memcmp(name, "GNU", 3) == 0 && note->n_descsz == 20) {
                constexpr char hex[] = "0123456789abcdef";
                char id[41]{};
                for (std::size_t j = 0; j < 20; ++j) {
                    id[j * 2] = hex[desc[j] >> 4];
                    id[j * 2 + 1] = hex[desc[j] & 0x0f];
                }
                *found = std::strcmp(id, kExpectedBuildId) == 0;
                return 1;
            }
            cursor += nameSize + descSize;
        }
    }
    return 1;
}

bool targetBinaryMatches() {
    bool found = false;
    dl_iterate_phdr(readBuildId, &found);
    return found;
}

int selectedTime() {
    switch (g_mode.load(std::memory_order_relaxed)) {
        case 0: return 6000;   // noon
        case 1: return 18000;  // midnight
        case 2: return 12000;  // sunset
        case 3: return 23000;  // sunrise
        default: return g_manualTime.load(std::memory_order_relaxed);
    }
}

int interpolatedTime() {
    const int target = selectedTime();
    if (!g_smooth.load(std::memory_order_relaxed)) return target;
    const auto start = g_transitionStartNs.load(std::memory_order_relaxed);
    const auto elapsed = nowNs() - start;
    constexpr std::int64_t duration = 1'500'000'000LL;
    if (start == 0 || elapsed >= duration) return target;

    const int from = g_transitionFrom.load(std::memory_order_relaxed);
    const int delta = target - from;
    const float t = static_cast<float>(elapsed) / static_cast<float>(duration);
    return (from + static_cast<int>(delta * t) + 24000) % 24000;
}

int currentDisplayedTime() {
    return g_enabled.load(std::memory_order_relaxed)
        ? interpolatedTime() : g_lastRealTime.load(std::memory_order_relaxed);
}

void restartTransitionFrom(int current) {
    g_transitionFrom.store(current, std::memory_order_relaxed);
    g_transitionStartNs.store(nowNs(), std::memory_order_relaxed);
}

void beginTransition() {
    restartTransitionFrom(currentDisplayedTime());
}

int getTimeHook(void* self) {
    if (g_enabled.load(std::memory_order_relaxed)) return interpolatedTime();
    return g_getTimeOriginal ? g_getTimeOriginal(self) : 0;
}

void setTimeHook(void* self, int ticks) {
    g_lastRealTime.store(ticks, std::memory_order_relaxed);
    if (g_setTimeOriginal) {
        g_setTimeOriginal(self, g_enabled.load(std::memory_order_relaxed)
            ? interpolatedTime() : ticks);
    }
}
} // namespace

bool targetBuildVerified() { return targetBinaryMatches(); }

bool initialize() {
    if (g_hooksInstalled.load(std::memory_order_acquire)) return true;
    if (!targetBinaryMatches()) return false;

    const auto getMatch = pl::memory::resolveSignature(kGetTimePattern, "libminecraftpe.so");
    const auto setMatch = pl::memory::resolveSignature(kSetTimePattern, "libminecraftpe.so");
    if (!getMatch || getMatch < kGetTimeAdjustment || !setMatch) return false;

    g_getTimeTarget = reinterpret_cast<void*>(getMatch - kGetTimeAdjustment);
    g_setTimeTarget = reinterpret_cast<void*>(setMatch);

    if (pl::memory::hook(g_getTimeTarget, reinterpret_cast<void*>(&getTimeHook),
                         reinterpret_cast<void**>(&g_getTimeOriginal)) != 0) {
        g_getTimeTarget = nullptr;
        return false;
    }
    if (pl::memory::hook(g_setTimeTarget, reinterpret_cast<void*>(&setTimeHook),
                         reinterpret_cast<void**>(&g_setTimeOriginal)) != 0) {
        pl::memory::unhook(g_getTimeTarget, reinterpret_cast<void*>(&getTimeHook));
        g_getTimeTarget = nullptr;
        g_getTimeOriginal = nullptr;
        return false;
    }

    g_hooksInstalled.store(true, std::memory_order_release);
    beginTransition();
    return true;
}

void shutdown() {
    g_enabled.store(false, std::memory_order_relaxed);
    if (g_hooksInstalled.exchange(false, std::memory_order_acq_rel)) {
        if (g_getTimeTarget) pl::memory::unhook(g_getTimeTarget, reinterpret_cast<void*>(&getTimeHook));
        if (g_setTimeTarget) pl::memory::unhook(g_setTimeTarget, reinterpret_cast<void*>(&setTimeHook));
    }
    g_getTimeTarget = nullptr;
    g_setTimeTarget = nullptr;
    g_getTimeOriginal = nullptr;
    g_setTimeOriginal = nullptr;
}

void setEnabled(bool enabled) {
    if (enabled && !g_hooksInstalled.load(std::memory_order_acquire)) initialize();
    const int current = currentDisplayedTime();
    g_enabled.store(enabled && g_hooksInstalled.load(std::memory_order_acquire),
                    std::memory_order_relaxed);
    restartTransitionFrom(current);
}

void setMode(int mode) {
    const int current = currentDisplayedTime();
    g_mode.store(mode < 0 || mode > 4 ? 0 : mode, std::memory_order_relaxed);
    restartTransitionFrom(current);
}

void setManualTime(int ticks) {
    const int current = currentDisplayedTime();
    g_manualTime.store(ticks < 0 ? 0 : (ticks > 23999 ? 23999 : ticks),
                       std::memory_order_relaxed);
    if (g_mode.load(std::memory_order_relaxed) == 4) restartTransitionFrom(current);
}

void setSmooth(bool enabled) {
    const int current = currentDisplayedTime();
    g_smooth.store(enabled, std::memory_order_relaxed);
    restartTransitionFrom(current);
}
} // namespace brykin::time_changer
