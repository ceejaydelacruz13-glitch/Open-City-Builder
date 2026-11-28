// The city's region view thumbnail on the native application (app/NativeRegionThumbnail.cpp): the host of
// sc4/RegionViewThumbnail.h, for cSC4City::WriteRegionViewThumbnail's two fallbacks.
#pragma once

class cIGZPersistDBSegment;

namespace native {
// SC4WriteCityRegionViewThumbnail: the city rendered from the region view's angle into the segment; false when it could
// not be (the stock picture was written instead).
bool WriteCityRegionViewThumbnail(cIGZPersistDBSegment& segment);
// SC4WriteDefaultCityRegionViewThumbnail for the current city's size.
void WriteDefaultCityRegionViewThumbnail(cIGZPersistDBSegment& segment);
}  // namespace native
