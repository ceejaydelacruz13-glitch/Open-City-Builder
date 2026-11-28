// The city file's vehicles (cars, buses, trains, the U-Drive-It tank and limo, trailers, the crime layer's cars, the emergency
// vehicles) and the view state's saved camera for the game's serializable factory. The vehicles take the game's traffic,
// automaton and vehicle hosts (app/NativeSimHosts.cpp) and the emergency ones the dispatch hosts (app/NativeDispatch.cpp).
#include "app/NativeCityClasses.h"

#include <cstdint>

#include "platform/Unwired.h"
#include "sc4/Ambulance.h"
#include "sc4/CameraControl.h"
#include "sc4/FireTruck.h"
#include "sc4/PatrolCar.h"
#include "sc4/SpecialVehicles.h"
#include "sc4/Tank.h"
#include "sc4/TrailerVehicle.h"
#include "sc4/Train.h"
#include "sc4/Vehicle.h"

namespace sc4 {
extern ITrafficAutomatonHost* g_loadTrafficHost;   // app/NativeCityClassHosts.cpp
extern IVehicleHost* g_loadVehicleHost;
extern IEmergencyVehicleHost* g_loadEmergencyHost;
extern IFireTruckHost* g_loadFireTruckHost;
extern IPatrolCarHost* g_loadPatrolCarHost;
}  // namespace sc4

namespace native {
namespace {

bool HostsReady() {
    if (sc4::g_loadTrafficHost && sc4::AutomatonHost() && sc4::g_loadVehicleHost) return true;
    SC4_UNWIRED("ITrafficAutomatonHost / IAutomatonHost / IVehicleHost (loaded vehicle)");
    return false;
}

template <class T, class... Extra>
cIGZSerializable* NewVehicle(Extra... extra) {
    if (!HostsReady()) return nullptr;
    auto* object = new T(sc4::g_loadTrafficHost, sc4::AutomatonHost(), sc4::g_loadVehicleHost, extra...);
    object->AddRef();
    return object;
}

}  // namespace

cIGZSerializable* CreateCityVehicleClass(std::uint32_t classId) {
    using namespace sc4;
    switch (classId) {
        case 0x896e714a: return NewVehicle<cSC4Vehicle>();
        case 0x4a5b69ed: return NewVehicle<cSC4TrailerVehicle>();   // a vehicle pulling trailer cars (its leader refs point at it)
        case kBusGZCLSID: return NewVehicle<cSC4Bus>();
        case kTankGZCLSID: return NewVehicle<cSC4Tank>();           // the U-Drive-It army tank
        case kMayorLimoGZCLSID: return NewVehicle<cSC4MayorLimo>();
        case kTrainCarGZCLSID: return NewVehicle<cSC4TrainCar>();
        case kTrainGZCLSID: return NewVehicle<cSC4Train>();
        case kMassTransitTrainGZCLSID: return NewVehicle<cSC4MassTransitTrain>();
        case kCarjackedVehicleGZCLSID: return NewVehicle<cSC4CarjackedVehicle>();
        case kGetawayVanGZCLSID: return NewVehicle<cSC4GetawayVan>();
        case 0x4a222b98:
            if (!g_loadEmergencyHost || !g_loadPatrolCarHost) { SC4_UNWIRED("IPatrolCarHost / IEmergencyVehicleHost (loaded patrol car)"); return nullptr; }
            return NewVehicle<cSC4PatrolCar>(g_loadEmergencyHost, g_loadPatrolCarHost);
        case 0xaa222b83:
            if (!g_loadEmergencyHost || !g_loadFireTruckHost) { SC4_UNWIRED("IFireTruckHost / IEmergencyVehicleHost (loaded fire truck)"); return nullptr; }
            return NewVehicle<cSC4FireTruck>(g_loadEmergencyHost, g_loadFireTruckHost);
        case 0x6c1acde1:
            if (!g_loadEmergencyHost) { SC4_UNWIRED("IEmergencyVehicleHost (loaded ambulance)"); return nullptr; }
            return NewVehicle<cSC4Ambulance>(g_loadEmergencyHost);
        case 0xc9c628ec: {   // cSC4CameraControl: the view state record's saved camera (target, zoom, rotation)
            auto* object = new cSC4CameraControl();
            object->AddRef();
            return object;
        }
        default: return nullptr;
    }
}

}  // namespace native
