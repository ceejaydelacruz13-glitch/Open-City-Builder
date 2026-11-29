#include <cstdio>

#include "rz/PortMemoryStreams.h"
#include "sc4/NeighborConnection.h"
#include "sc4/SCPropertyHelp.h"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

using namespace sc4;

namespace {
struct Host final : INeighborConnectionHost {
    int city = 0, convX = -1, convZ = -1;
    int CityCellsX() override { return 64; }
    int CityCellsZ() override { return 64; }
    bool CityEntryAtCell(int x, int z, void*& c) override { if (x == 3 && z == 4) { c = &city; return true; } return false; }
    void ConvertConnectionCell(int x, int z, int& ox, int& oz, void*) override { convX = x; convZ = z; ox = 3; oz = 4; }
    cSCPropertyHolder other;
    bool hasOther = true;
    cISCPropertyHolder* OtherSideProperties(cISC4NeighborConnection*) override { return hasOther ? &other : nullptr; }
};
}  // namespace

int main() {
    Host host;
    SetNeighborConnectionHost(&host);
    auto* c = new cSC4NeighborConnection();
    c->AddRef();
    int x = 0, z = 0;
    c->Repair(nullptr);   // sets the other-side cell from the connection cell (0,0 -> 3,4)
    CHECK(host.convX == 0 && c->GetCityOnOtherSideOfConnection() == &host.city);
    c->GetRegionCellOnOtherSideOfConnection(x, z); CHECK(x == 3 && z == 4);
    CHECK(!c->GetConnectionInnerCell(x, z));   // (0,0) is inside on both axes
    CHECK(c->GetIsActive() && !c->GetVisitedThisCycle());
    c->SetIsActive(false); c->SetVisitedThisCycle(true);
    CHECK(!c->GetIsActive() && c->GetVisitedThisCycle());
    c->SetIsActive(true); c->SetVisitedThisCycle(false);
    CHECK(c->GetIsActive() && !c->GetVisitedThisCycle());
    PortMemoryOStream os;
    CHECK(c->Write(os));
    PortMemoryIStream is(os.bytes().data(), os.bytes().size());
    auto* r = new cSC4NeighborConnection();
    r->AddRef();
    CHECK(r->Read(is) && is.RemainingBytes() == 0);
    r->GetRegionCellOnOtherSideOfConnection(x, z); CHECK(x == 3 && z == 4);
    void* iface = nullptr;
    CHECK(r->QueryInterface(kGZIID_cISC4NeighborConnection, &iface) && iface == static_cast<cISC4NeighborConnection*>(r) && !r->QueryInterface(2, &iface));
    // i386 0x0004d3b2: the trips become the other side's last-cycle volumes (0xaa9ea81d + wealth, nine purposes), once.
    {
        cSCPropertyHelp::SetPropertyValue(&host.other, 0xaa9ea81du, std::vector<std::uint32_t>{5, 0, 0, 0, 0, 0, 0, 0, 2});
        cSCPropertyHelp::SetPropertyValue(&host.other, 0xaa9ea81eu, std::vector<std::uint32_t>{0, 3});
        auto* t = new cSC4NeighborConnection();
        t->AddRef();
        t->UpdateTrafficVolume();
        std::uint32_t total = 0, found = 0;
        for (const cSC4TripData& trip : t->GetTripDataList()) {
            total += trip.count;
            if (trip.type == 0 && trip.index == 0 && trip.count == 5 && trip.flags == 4 && trip.kind == 0) ++found;
            if (trip.type == 0 && trip.index == 8 && trip.count == 2) ++found;
            if (trip.type == 1 && trip.index == 1 && trip.count == 3) ++found;
        }
        CHECK(t->GetTripDataList().size() == 3 && total == 10 && found == 3);
        cSCPropertyHelp::SetPropertyValue(&host.other, 0xaa9ea81du, std::vector<std::uint32_t>{1});
        t->UpdateTrafficVolume();   // only once per connection: unchanged
        CHECK(t->GetTripDataList().size() == 3);
        int cells[4] = {-1, -1, -1, -1};
        t->GetSourceCells(cells);
        CHECK(cells[0] == 0 && cells[1] == 0 && cells[2] == 0 && cells[3] == 0);
        t->Release();
        host.hasOther = false;   // no connection on the other side: no trips
        auto* none = new cSC4NeighborConnection();
        none->AddRef();
        none->UpdateTrafficVolume();
        CHECK(none->GetTripDataList().empty());
        none->Release();
    }
    r->Release(); r->Release(); c->Release();
    std::printf(failures ? "FAILED\n" : "sc4_neighborconnection ok\n");
    return failures ? 1 : 0;
}
