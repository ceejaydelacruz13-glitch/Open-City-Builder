// The city view's current occupant filter as the "view set" interfaces of the text decals and the lot base textures (View3D
// i386 vslot 0x48 GetCurrentViewFilterInfo: one reference on the filter). Their [3] ContainsOccupant is the filter's
// IsOccupantIncluded. Null without a city view or a filter.
#pragma once
#include <cstdint>

#include "app/NativeCitySystems.h"
#include "sc4/OccupantManager.h"
#include "sc4/View3DWin.h"

namespace native {

template <class ViewSet>
class ViewFilterSet final : public ViewSet {
public:
    static ViewSet* Acquire() {
        sc4::cSC4View3DWin* view = CityView3DWin();
        if (!view) return nullptr;
        sc4::cSC4ViewFilterInformation info;
        view->GetCurrentViewFilterInfo(info);   // one reference for the caller
        auto* filter = info.filter ? dynamic_cast<sc4::cISC4OccupantFilter*>(info.filter) : nullptr;
        if (!filter) {
            if (info.filter) info.filter->Release();
            return nullptr;
        }
        return new ViewFilterSet(filter, info.filter);
    }
    bool QueryInterface(std::uint32_t, void**) override { return false; }
    std::uint32_t AddRef() override { return ++refs_; }
    std::uint32_t Release() override {
        if (--refs_ != 0) return refs_;
        held_->Release();
        delete this;
        return 0;
    }
    bool ContainsOccupant(sc4::cISC4Occupant* occupant) override { return filter_->IsOccupantIncluded(occupant); }

private:
    ViewFilterSet(sc4::cISC4OccupantFilter* filter, cIGZUnknown* held) : filter_(filter), held_(held) {}
    sc4::cISC4OccupantFilter* filter_;
    cIGZUnknown* held_;   // the reference GetCurrentViewFilterInfo gave
    std::uint32_t refs_ = 1;
};

}  // namespace native
