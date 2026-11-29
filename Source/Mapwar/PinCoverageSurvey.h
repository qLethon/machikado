#pragma once

#include "PinMap.h"
#include "Templates/Function.h"
#include <memory>

class UTexture2D;

namespace pinmap {
class CoverageSurvey {
public:
    CoverageSurvey();
    ~CoverageSurvey();
    void update(Picker* picker, const std::filesystem::path& session);
    std::filesystem::path prepareSourcesForGeneration();
    void close();
    // Each patch supplies the clipped destination, basemap UVs and survey UVs.
    void patches(const Tile& tile, CoverageLayer layer,
                 TFunctionRef<void(UTexture2D*, Rect, Rect, Rect)> draw);
private:
    struct State;
    std::unique_ptr<State> state;
};
}
