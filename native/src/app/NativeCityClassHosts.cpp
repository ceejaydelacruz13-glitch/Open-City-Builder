// The hosts the city file's loaded vehicles, pedestrians and automata generators are made with (app/NativeCityClasses*.cpp).
// The game sets each at startup: NativeSimHosts.cpp (traffic, vehicle, pedestrian), NativeDispatch.cpp (emergency vehicles),
// NativeAutomataGenerator.cpp (the generator class). The city probe has its own (tools/city_probe_hostglobals.cpp).
namespace sc4 {
class ITrafficAutomatonHost;
class IVehicleHost;
class IPedestrianHost;
class IEmergencyVehicleHost;
class IFireTruckHost;
class IPatrolCarHost;
}  // namespace sc4
class cIGZSerializable;

namespace sc4 {
ITrafficAutomatonHost* g_loadTrafficHost = nullptr;
IVehicleHost* g_loadVehicleHost = nullptr;
IPedestrianHost* g_loadPedestrianHost = nullptr;
IEmergencyVehicleHost* g_loadEmergencyHost = nullptr;
IFireTruckHost* g_loadFireTruckHost = nullptr;
IPatrolCarHost* g_loadPatrolCarHost = nullptr;
cIGZSerializable* (*g_createLoadedGenerator)() = nullptr;
}  // namespace sc4
