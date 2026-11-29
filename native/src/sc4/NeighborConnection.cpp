#include "sc4/NeighborConnection.h"
#include "sc4/SCPropertyHelp.h"
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "sc4/DBSegment.h"

namespace sc4 {

static INeighborConnectionHost* g_host = nullptr;
INeighborConnectionHost* NeighborConnectionHost() { return g_host; }
void SetNeighborConnectionHost(INeighborConnectionHost* host) { g_host = host; }

bool cSC4NeighborConnection::QueryInterface(std::uint32_t iid, void** out) {
    if (iid == kGZIID_cIGZSerializable) {
        *out = static_cast<cIGZSerializable*>(this);
    } else if (iid == 1 || iid == kGZIID_cISC4NeighborConnection) {
        *out = static_cast<cISC4NeighborConnection*>(this);
    } else {
        return false;
    }
    AddRef();
    return true;
}

std::uint32_t cSC4NeighborConnection::Release() {
    if (refCount_ > 1) return --refCount_;
    delete this;
    return 0;
}

void* cSC4NeighborConnection::GetCityOnOtherSideOfConnection() const {
    void* city = nullptr;
    return g_host->CityEntryAtCell(otherX_, otherZ_, city) ? city : nullptr;
}

// The connection cell lies just outside the city on exactly one axis; the inner cell is that cell clamped
// back onto the city's edge. Returns false when it is outside on both axes or on neither.
bool cSC4NeighborConnection::GetConnectionInnerCell(int& x, int& z) const {
    const int cellsX = g_host->CityCellsX();
    const int cellsZ = g_host->CityCellsZ();
    const bool outX = cellX_ < 0 || cellX_ >= cellsX;
    const bool outZ = cellZ_ < 0 || cellZ_ >= cellsZ;
    if (outX == outZ) return false;
    x = cellX_;
    z = cellZ_;
    if (outX) {
        x = cellX_ < 0 ? 0 : cellsX - 1;
    } else {
        z = cellZ_ < 0 ? 0 : cellsZ - 1;
    }
    return true;
}

void cSC4NeighborConnection::Repair(void* regionalCity) {
    g_host->ConvertConnectionCell(cellX_, cellZ_, otherX_, otherZ_, regionalCity);
}

bool cSC4NeighborConnection::Write(cIGZOStream& stream) const {
    stream.SetUint16(1);
    stream.SetUint32(type_);
    stream.SetSint32(cellX_);
    stream.SetSint32(cellZ_);
    stream.SetSint32(otherX_);
    stream.SetSint32(otherZ_);
    stream.SetUint8(flags_);
    cSCPropertyHolder::Write(stream);
    return !stream.GetError();
}

bool cSC4NeighborConnection::Read(cIGZIStream& stream) {
    std::uint16_t version = 0;
    stream.GetUint16(version);
    if (version != 1) return false;
    stream.GetUint32(type_);
    stream.GetSint32(cellX_);
    stream.GetSint32(cellZ_);
    stream.GetSint32(otherX_);
    stream.GetSint32(otherZ_);
    stream.GetUint8(flags_);
    cSCPropertyHolder::Read(stream);
    return !stream.GetError();
}

void cSC4NeighborConnection::UpdateTrafficVolume() {
    if (!trafficVolumeDirty_) return;
    trafficVolumeDirty_ = false;
    INeighborConnectionHost* host = NeighborConnectionHost();
    cISCPropertyHolder* other = host ? host->OtherSideProperties(this) : nullptr;
    if (!other) tripData_.clear();
    std::uint32_t current[3][9] = {};
    for (const cSC4TripData& trip : tripData_)
        if (trip.type < 3 && trip.index < 9) current[trip.type][trip.index] += trip.count;   // the original indexes the purpose unchecked
    for (std::uint32_t wealth = 0; wealth < 3 && other; ++wealth) {
        std::vector<std::uint32_t> wanted;
        cSCPropertyHelp::GetPropertyValue(other, 0xaa9ea81du + wealth, wanted);
        wanted.resize(9, 0);
        for (std::uint32_t purpose = 0; purpose < 9; ++purpose) {
            const std::uint32_t have = current[wealth][purpose], want = wanted[purpose];
            if (have < want) {
                std::uint16_t add = static_cast<std::uint16_t>(want - have);
                for (cSC4TripData& trip : tripData_) {
                    if (add == 0) break;
                    if (trip.type == wealth && trip.index == purpose && trip.kind == 5) {
                        trip.count += add;
                        add = 0;
                    }
                }
                if (add != 0) {
                    cSC4TripData trip;
                    trip.count = add;
                    trip.type = static_cast<std::uint8_t>(wealth);
                    trip.index = static_cast<std::uint8_t>(purpose);
                    trip.flags = 4;
                    trip.kind = 0;
                    trip.distance = 0.0f;
                    tripData_.push_back(trip);
                }
            } else if (want < have) {
                std::uint32_t remove = have - want;
                const auto take = [&](bool kindFiveOnly) {
                    for (auto it = tripData_.begin(); it != tripData_.end() && remove != 0;) {
                        if (it->type == wealth && it->index == purpose && (!kindFiveOnly || it->kind == 5)) {
                            if (remove < it->count) {
                                it->count -= remove;
                                remove = 0;
                                ++it;
                            } else {
                                remove -= it->count;
                                it = tripData_.erase(it);
                            }
                        } else {
                            ++it;
                        }
                    }
                };
                take(true);
                take(false);
            }
        }
    }
    if (std::getenv("SC4_TRAFFICDEBUG")) {
        std::uint32_t total = 0;
        for (const cSC4TripData& trip : tripData_) total += trip.count;
        std::uint32_t sideSum[3] = {0, 0, 0};
        int has = 0;
        for (std::uint32_t w = 0; w < 3; ++w) {
            std::vector<std::uint32_t> v;
            if (other && cSCPropertyHelp::GetPropertyValue(other, 0xaa9ea81du + w, v)) has |= 1 << w;
            for (std::uint32_t n : v) sideSum[w] += n;
        }
        std::fprintf(stderr, "traffic: neighbor connection type %u at %d,%d: %zu trips, %u commuters from the other side (other side %s, volume "
                     "properties %d, sums %u/%u/%u)\n", type_, cellX_, cellZ_, tripData_.size(), total, other ? "found" : "none", has, sideSum[0],
                     sideSum[1], sideSum[2]);
    }
}

}  // namespace sc4

