#pragma once
#include <string_view>

namespace brykin::particles {
bool initialize();
void shutdown();
void setHitEnabled(bool enabled);
void setHitColor(std::string_view hex);
void setHitStyle(int style);
void setHitIntensity(float intensity);
void setWorldEnabled(bool enabled);
void setWorldColor(std::string_view hex);
void setWorldStyle(int style);
void setWorldAmount(int amount);
void setWorldDistance(float distance);
}
