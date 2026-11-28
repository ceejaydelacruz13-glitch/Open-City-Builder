// The city file's situation manager, automata attractors and pedestrians for the game's serializable factory, on the game's
// pedestrian host (app/NativeSimHosts.cpp sets it before any city loads).
#include "app/NativeCityClasses.h"

#include <cstdint>

#include "platform/Unwired.h"
#include "sc4/AutomataAttractor.h"
#include "sc4/CitySituationManager.h"
#include "sc4/Pedestrian.h"
#include "sc4/PlainSerializableAdapter.h"
#include "sc4/RiotPolice.h"

namespace sc4 {
extern IPedestrianHost* g_loadPedestrianHost;   // app/NativeCityClassHosts.cpp
}

namespace native {

cIGZSerializable* CreateCityAutomataClass(std::uint32_t classId) {
    using namespace sc4;
    const auto counted = [](auto* object) -> cIGZSerializable* { object->AddRef(); return object; };
    switch (classId) {
        case 0x0bb14381: {   // its own cIGZSerializable view (+0x18), the object the automata's callback records name too
            cIGZSerializable* view = (new cSC4CitySituationManager())->AsSerializable();
            view->AddRef();
            return view;
        }
        case 0x6a1628ba: return counted(new cSC4AutomataAttractor());
        case 0x896e75af:
        case kGZCLSID_cSC4PedestrianOneShot:   // the crime layer's standing figures
        case kGZCLSID_cSC4RiotPolice:          // a patrol car's figures; Read finds the car
            if (!g_loadPedestrianHost) { SC4_UNWIRED("IPedestrianHost (loaded pedestrian)"); return nullptr; }
            if (classId == kGZCLSID_cSC4PedestrianOneShot) return counted(new cSC4PedestrianOneShot(g_loadPedestrianHost));
            if (classId == kGZCLSID_cSC4RiotPolice) return counted(new cSC4RiotPolice(nullptr, g_loadPedestrianHost));
            return counted(new cSC4Pedestrian(g_loadPedestrianHost));
        default: return nullptr;
    }
}

}  // namespace native
