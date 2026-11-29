#pragma once

struct FImage;
class UTexture2D;

// Builds the mip levels in-place from a BGRA8 image.
UTexture2D* CreateFilteredHudTexture(FImage& image);
