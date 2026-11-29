// The platform half of the configuration rule manager (NativeConfigInfo.cpp): the machine information and the rule files' folders.
#pragma once
#include <cstdint>

namespace gd { class cIGZGDriver; }

namespace native {

struct ConfigMetrics { std::uint32_t screenWidth = 0, screenHeight = 0, screenDepth = 0; };
// The screen, the game's driver and whether this is the first start (the preference byte +0xf0c).
void InstallConfigRuleServices(ConfigMetrics (*metrics)(), gd::cIGZGDriver* (*driver)(), bool (*firstTime)());

}  // namespace native
