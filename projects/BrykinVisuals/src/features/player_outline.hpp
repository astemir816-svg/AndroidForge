#pragma once
#include <string_view>

namespace brykin::player_outline {
bool initialize();
void shutdown();
void setEnabled(bool enabled);
void setColor(std::string_view hex);
void setThickness(float value);
void setGlow(bool enabled);
}
