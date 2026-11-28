// The game's creators for the city file's classes the GZCOM table cannot make directly (app/NativeCityClasses*.cpp), consulted
// by the city's serializable factory (app/NativeCity.cpp). Each returns a cIGZSerializable with one reference, or null.
#pragma once
#include <cstdint>

class cIGZSerializable;
namespace sc4 {
class ICrimeHost;
class IClockHost;
}  // namespace sc4

namespace native {
cIGZSerializable* CreateCityClass(std::uint32_t classId);                // simulators, grids, lots (NativeCityClasses.cpp)
cIGZSerializable* CreateCityLotConfigurationManager();                   // NativeCityClassesLotConfig.cpp
cIGZSerializable* CreateCityAutomataClass(std::uint32_t classId);        // situations, attractors, pedestrians (NativeCityClassesAutomata.cpp)
cIGZSerializable* CreateCityVehicleClass(std::uint32_t classId);         // vehicles and the saved camera (NativeCityClassesVehicles.cpp)
void SetCityClassCrimeHost(sc4::ICrimeHost* host);                       // the loaded crime simulator's host (app/NativeCrime.cpp)
void SetCityClassClockHost(sc4::IClockHost* host);                       // the loaded 24-hour clock's host (app/NativeLighting.cpp)
}  // namespace native
