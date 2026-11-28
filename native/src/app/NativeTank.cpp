// The tank in a native city: the services cSC4Tank reaches beyond the automaton and vehicle hosts (sc4::ITankHost): the city
// view's terrain pick under the mouse (the turret's aim) and the AEMS turret / barrel / turn-in-place loops.
#include <cstdint>

#include "app/NativeCitySystems.h"
#include "sc4/ServiceLocator.h"
#include "sc4/Tank.h"
#include "sc4audio/AEMSEvents.h"

namespace native {
namespace {
using namespace sc4;

class TankHostImpl final : public ITankHost {
public:
    // SL::spView3D vslot 0x90 PickTerrain(x, y, out, false)
    bool PickTerrain(int x, int y, cS3DVector3& out) override {
        float hit[3] = {0.0f, 0.0f, 0.0f};
        if (!CityViewPickTerrain(x, y, hit, false)) return false;
        out = cS3DVector3{hit[0], hit[1], hit[2]};
        return true;
    }
    // SL::AEMS() StartSound / EndSound; nothing without an audio event system.
    void AemsEvent(std::uint32_t event, bool start) override {
        cIGZUnknown* service = SL::AEMS();
        void* raw = nullptr;
        if (!service || !service->QueryInterface(kGZIID_cISC4AEMSEvents, &raw) || !raw) return;
        auto* events = static_cast<cISC4AEMSEvents*>(raw);
        if (start) events->StartSound(static_cast<cISC4AEMSEvents::AEMSEventType>(event));
        else events->EndSound(static_cast<cISC4AEMSEvents::AEMSEventType>(event));
        events->Release();
    }
} g_tankHost;
}  // namespace

void InstallTankHost() { SetTankHost(&g_tankHost); }

}  // namespace native
