#pragma once
#include <string_view>

namespace brykin::apple_colors {
bool initialize();
void shutdown();
void setGoldenEnabled(bool enabled);
void setGoldenColor(std::string_view hex);
void setEnchantedEnabled(bool enabled);
void setEnchantedColor(std::string_view hex);
}
