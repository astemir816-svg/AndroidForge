#include <pl/Mod.hpp>
#include <pl/ModMenu.hpp>
#include "features/time_changer.hpp"
#include "features/block_outline.hpp"
#include "features/player_outline.hpp"
#include "features/particles.hpp"
#include "features/apple_colors.hpp"
#include <charconv>

#include <array>
#include <cstddef>
#include <atomic>
#include <string>
#include <string_view>

namespace {
constexpr const char* kModId = "brykin_visuals";

enum ModuleIndex : std::size_t {
    HitEffects, TimeChanger, WorldParticles, EnchantedAppleColor,
    GoldenAppleColor, BlockOutline, PlayerOutline, ModuleCount
};

constexpr std::array<std::string_view, ModuleCount> kModuleIds = {
    "brykin_visuals.hit_effects", "brykin_visuals.time_changer",
    "brykin_visuals.world_particles", "brykin_visuals.enchanted_apple_color",
    "brykin_visuals.golden_apple_color", "brykin_visuals.block_outline",
    "brykin_visuals.player_outline"
};
std::array<std::atomic_bool, ModuleCount> g_enabled{};

void registerModules() {
    using pl::modmenu::ConfigType;
    {
        pl::modmenu::ModuleBuilder b(std::string(kModuleIds[HitEffects]), "Hit Effects");
        b.modId(kModId).description("Настройка визуальных частиц при попадании.")
            .defaultEnabled(false)
            .config("color", "Цвет", ConfigType::Color, "#FF4D8D")
            .config("style", "Тип эффекта", ConfigType::Radio, "0", "0", "3")
            .config("intensity", "Интенсивность", ConfigType::SliderFloat, "1.0", "0.1", "3.0")
            .onToggle([](std::string_view, bool v) {
                g_enabled[HitEffects].store(v);
                brykin::particles::setHitEnabled(v);
            })
            .onConfigChanged([](std::string_view, std::string_view key, std::string_view value) {
                if (key == "color") {
                    brykin::particles::setHitColor(value);
                } else if (key == "style") {
                    int number = 0;
                    const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
                    if (result.ec == std::errc{}) brykin::particles::setHitStyle(number);
                } else if (key == "intensity") {
                    float number = 1.f;
                    const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
                    if (result.ec == std::errc{}) brykin::particles::setHitIntensity(number);
                }
            })
            .registerModule();
    }
    {
        pl::modmenu::ModuleBuilder b(std::string(kModuleIds[TimeChanger]), "Time Changer");
        b.modId(kModId).description("Настройка времени суток.")
            .defaultEnabled(false)
            .config("mode", "Режим", ConfigType::Radio, "0", "0", "4")
            .config("manual_time", "Ручное время", ConfigType::SliderInt, "6000", "0", "23999")
            .config("smooth", "Плавная смена", ConfigType::Toggle, "true")
            .onToggle([](std::string_view, bool v) {
                g_enabled[TimeChanger].store(v);
                brykin::time_changer::setEnabled(v);
            })
            .onConfigChanged([](std::string_view, std::string_view key, std::string_view value) {
                int number = 0;
                if (key == "mode") {
                    const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
                    if (result.ec == std::errc{}) brykin::time_changer::setMode(number);
                } else if (key == "manual_time") {
                    const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
                    if (result.ec == std::errc{}) brykin::time_changer::setManualTime(number);
                } else if (key == "smooth") {
                    brykin::time_changer::setSmooth(value == "true" || value == "1");
                }
            })
            .registerModule();
    }
    {
        pl::modmenu::ModuleBuilder b(std::string(kModuleIds[WorldParticles]), "World Particles");
        b.modId(kModId).description("Декоративные частицы окружающего мира.")
            .defaultEnabled(false)
            .config("color", "Цвет", ConfigType::Color, "#66CCFF")
            .config("style", "Тип частиц", ConfigType::Radio, "0", "0", "3")
            .config("amount", "Количество", ConfigType::SliderInt, "20", "1", "100")
            .config("distance", "Дальность", ConfigType::SliderFloat, "16", "4", "48")
            .onToggle([](std::string_view, bool v) {
                g_enabled[WorldParticles].store(v);
                brykin::particles::setWorldEnabled(v);
            })
            .onConfigChanged([](std::string_view, std::string_view key, std::string_view value) {
                if (key == "color") {
                    brykin::particles::setWorldColor(value);
                } else if (key == "style") {
                    int number = 0;
                    const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
                    if (result.ec == std::errc{}) brykin::particles::setWorldStyle(number);
                } else if (key == "amount") {
                    int number = 20;
                    const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
                    if (result.ec == std::errc{}) brykin::particles::setWorldAmount(number);
                } else if (key == "distance") {
                    float number = 16.f;
                    const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
                    if (result.ec == std::errc{}) brykin::particles::setWorldDistance(number);
                }
            })
            .registerModule();
    }
    {
        pl::modmenu::ModuleBuilder b(std::string(kModuleIds[EnchantedAppleColor]), "Enchanted Apple Color");
        b.modId(kModId).description("Цвет самого зачарованного золотого яблока при отрисовке предмета.")
            .defaultEnabled(false)
            .config("color", "Цвет яблока", ConfigType::Color, "#A66BFF")
            .onToggle([](std::string_view, bool v) {
                g_enabled[EnchantedAppleColor].store(v);
                brykin::apple_colors::setEnchantedEnabled(v);
            })
            .onConfigChanged([](std::string_view, std::string_view key, std::string_view value) {
                if (key == "color") brykin::apple_colors::setEnchantedColor(value);
            })
            .registerModule();
    }
    {
        pl::modmenu::ModuleBuilder b(std::string(kModuleIds[GoldenAppleColor]), "Golden Apple Color");
        b.modId(kModId).description("Цвет самого обычного золотого яблока при отрисовке предмета.")
            .defaultEnabled(false)
            .config("color", "Цвет яблока", ConfigType::Color, "#FFC94D")
            .onToggle([](std::string_view, bool v) {
                g_enabled[GoldenAppleColor].store(v);
                brykin::apple_colors::setGoldenEnabled(v);
            })
            .onConfigChanged([](std::string_view, std::string_view key, std::string_view value) {
                if (key == "color") brykin::apple_colors::setGoldenColor(value);
            })
            .registerModule();
    }
    {
        pl::modmenu::ModuleBuilder b(std::string(kModuleIds[BlockOutline]), "Block Outline");
        b.modId(kModId).description("Цветная обводка блока, на который направлен взгляд.")
            .defaultEnabled(false)
            .config("color", "Цвет", ConfigType::Color, "#42E8C5")
            .config("glow", "Свечение", ConfigType::Toggle, "true")
            .config("thickness", "Толщина", ConfigType::SliderFloat, "1.5", "0.5", "4.0")
            .config("opacity", "Прозрачность", ConfigType::SliderInt, "90", "10", "100")
            .onToggle([](std::string_view, bool v) {
                g_enabled[BlockOutline].store(v);
                brykin::block_outline::setEnabled(v);
            })
            .onConfigChanged([](std::string_view, std::string_view key, std::string_view value) {
                if (key == "color") {
                    brykin::block_outline::setColor(value);
                } else if (key == "glow") {
                    brykin::block_outline::setGlow(value == "true" || value == "1");
                } else if (key == "opacity") {
                    int number = 90;
                    const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
                    if (result.ec == std::errc{}) brykin::block_outline::setOpacity(number);
                } else if (key == "thickness") {
                    float number = 1.5f;
                    const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
                    if (result.ec == std::errc{}) brykin::block_outline::setThickness(number);
                }
            })
            .registerModule();
    }
    {
        pl::modmenu::ModuleBuilder b(std::string(kModuleIds[PlayerOutline]), "Player Outline");
        b.modId(kModId).description("Обводка игроков; отображение сквозь блоки не предусмотрено.")
            .defaultEnabled(false)
            .config("color", "Цвет", ConfigType::Color, "#FFB347")
            .config("glow", "Свечение", ConfigType::Toggle, "true")
            .config("thickness", "Толщина", ConfigType::SliderFloat, "1.5", "0.5", "4.0")
            .onToggle([](std::string_view, bool v) {
                g_enabled[PlayerOutline].store(v);
                brykin::player_outline::setEnabled(v);
            })
            .onConfigChanged([](std::string_view, std::string_view key, std::string_view value) {
                if (key == "color") {
                    brykin::player_outline::setColor(value);
                } else if (key == "glow") {
                    brykin::player_outline::setGlow(value == "true" || value == "1");
                } else if (key == "thickness") {
                    float number = 1.5f;
                    const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
                    if (result.ec == std::errc{}) brykin::player_outline::setThickness(number);
                }
            })
            .registerModule();
    }
}

class BrykinVisualsMod {
public:
    bool load(pl::mod::ModContext& context) {
        registerModules();
        const bool timeReady = brykin::time_changer::initialize();
        const bool blockOutlineReady = brykin::block_outline::initialize();
        const bool playerOutlineReady = brykin::player_outline::initialize();
        const bool particlesReady = brykin::particles::initialize();
        const bool appleColorsReady = brykin::apple_colors::initialize();
        context.logger().info(timeReady
            ? "Brykin Visuals: Time Changer hooks resolved for the verified target build."
            : "Brykin Visuals: Time Changer unavailable; target build/signatures did not verify.");
        context.logger().info(blockOutlineReady
            ? "Brykin Visuals: Block Outline hooks resolved for the verified target build."
            : "Brykin Visuals: Block Outline unavailable; required signatures did not resolve.");
        context.logger().info(playerOutlineReady
            ? "Brykin Visuals: Player Outline hooks resolved for the verified target build."
            : "Brykin Visuals: Player Outline unavailable; required signatures did not resolve.");
        context.logger().info(particlesReady
            ? "Brykin Visuals: particle hooks resolved for the verified target build."
            : "Brykin Visuals: particle effects unavailable; required signatures did not resolve.");
        context.logger().info(appleColorsReady
            ? "Brykin Visuals: apple item tint hooks resolved for the verified target build."
            : "Brykin Visuals: apple item tint unavailable; required signatures did not resolve.");
        context.logger().info("Brykin Visuals configuration modules registered.");
        return true;
    }
    bool enable(pl::mod::ModContext& context) {
        brykin::particles::setHitEnabled(g_enabled[HitEffects].load());
        brykin::time_changer::setEnabled(g_enabled[TimeChanger].load());
        brykin::particles::setWorldEnabled(g_enabled[WorldParticles].load());
        brykin::apple_colors::setEnchantedEnabled(g_enabled[EnchantedAppleColor].load());
        brykin::apple_colors::setGoldenEnabled(g_enabled[GoldenAppleColor].load());
        brykin::block_outline::setEnabled(g_enabled[BlockOutline].load());
        brykin::player_outline::setEnabled(g_enabled[PlayerOutline].load());
        context.logger().info("Brykin Visuals enabled.");
        return true;
    }
    bool disable(pl::mod::ModContext& context) {
        brykin::time_changer::setEnabled(false);
        brykin::block_outline::setEnabled(false);
        brykin::player_outline::setEnabled(false);
        brykin::particles::setHitEnabled(false);
        brykin::particles::setWorldEnabled(false);
        brykin::apple_colors::setGoldenEnabled(false);
        brykin::apple_colors::setEnchantedEnabled(false);
        context.logger().info("Brykin Visuals disabled.");
        return true;
    }
    bool unload(pl::mod::ModContext& context) {
        brykin::apple_colors::shutdown();
        brykin::particles::shutdown();
        brykin::player_outline::shutdown();
        brykin::block_outline::shutdown();
        brykin::time_changer::shutdown();
        for (auto id : kModuleIds) pl::modmenu::unregisterModule(id);
        context.logger().info("Brykin Visuals unloaded.");
        return true;
    }
};
BrykinVisualsMod g_mod;
} // namespace

PL_REGISTER_MOD(BrykinVisualsMod, g_mod)
