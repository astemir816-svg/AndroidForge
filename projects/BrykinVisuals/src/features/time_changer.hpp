#pragma once

namespace brykin::time_changer {
bool targetBuildVerified();
bool initialize();
void shutdown();
void setEnabled(bool enabled);
void setMode(int mode);
void setManualTime(int ticks);
void setSmooth(bool enabled);
}
