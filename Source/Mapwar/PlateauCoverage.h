#pragma once

#include "CoreMinimal.h"
#include <atomic>
#include <mutex>

namespace pinmap {
enum class CoverageLayer;
inline const FColor coverageBasic(143, 89, 207);
inline const FColor coverageDetailed(0, 158, 131);
inline constexpr int coveragePointZoom = 8;

class PlateauCoverage {
public:
    static const PlateauCoverage& get();
    bool available() const { return !Details.IsEmpty(); }
    int detailFlagsAt(double latitude, double longitude) const;
    bool snapOverview(int zoom, CoverageLayer layer, double& latitude, double& longitude) const;
    TArray<FColor> tileMask(int zoom, int tileX, int tileY, CoverageLayer layer) const;

private:
    PlateauCoverage();
    struct DetailRun { int32 Row, West, East, Flags; };
    int DetailRows = 0, DetailColumns = 0, DetailWest = 0, DetailEast = 0;
    TArray<DetailRun> Details;
    struct OverviewPoint { FIntPoint Pixel; int Row, Column; };
    struct Overview {
        std::once_flag Init;
        std::atomic<bool> Ready{false};
        TArray<OverviewPoint> Points;
    };
    mutable Overview Overviews[coveragePointZoom+1][4];
    TArray<FColor> overviewMask(int zoom, int tileX, int tileY, CoverageLayer layer) const;
};
}
