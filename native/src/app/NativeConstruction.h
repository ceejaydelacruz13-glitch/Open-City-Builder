// The construction occupant on the native application: NativeConstruction.cpp.
#pragma once

#include <cstdint>

namespace sc4 { class cSC4Lot; class cISC4Occupant; }

namespace native {

void InstallConstructionOccupantHost();                 // before the city's components are created
void StartNativeConstructionOccupant(sc4::cSC4Lot* lot);   // the lot developer's StartConstruction with `construct`
bool NativeConstructionOccupantStage(sc4::cISC4Occupant* occupant, std::uint32_t& stage);
void NativeConstructionReport();   // kit verb "constructions"   // the debug query: false when not one

}  // namespace native
