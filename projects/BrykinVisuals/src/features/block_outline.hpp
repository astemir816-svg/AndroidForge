#pragma once
#include <string_view>

namespace brykin::block_outline {
bool initialize();
void shutdown();
void setEnabled(bool enabled);
void setColor(std::string_view hex);
void setOpacity(int percent);
void setThickness(float value);
void setGlow(bool enabled);
}
