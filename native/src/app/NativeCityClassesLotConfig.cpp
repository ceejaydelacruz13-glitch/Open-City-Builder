// cSC4LotConfigurationManager for the game's serializable factory: its own translation unit because LotConfigurationManager.h
// and BuildingDevelopmentSimulator.h both define kGZCLSID_cSC4BuildingDevelopmentSimulator.
#include "app/NativeCityClasses.h"
#include "sc4/LotConfigurationManager.h"
#include "sc4/PlainSerializableAdapter.h"

namespace native {
cIGZSerializable* CreateCityLotConfigurationManager() { return sc4::WrapPlain(new sc4::cSC4LotConfigurationManager()); }
}  // namespace native
