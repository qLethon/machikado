#pragma once
#include "MenuUI.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace pinmap {
using menu::Rect;
using menu::Ink;
double mercator(double lat);
double north(double y);
constexpr Rect view{340, 24, 916, 672},
               minusButton{36, 293, 70, 44}, plusButton{114, 293, 70, 44},
               goButton{36, 496, 270, 52}, backButton{36, 569, 270, 46};
struct Tile { std::string key; int z, x, y; Rect dest, uv; };
struct Input { float x, y; int wheel; bool press, down, release, enter, escape; };
constexpr Rect saveButton{360,42,224,44}, libraryButton{596,42,206,44}, libraryPrev{370,426,100,42},
               libraryNext{482,426,100,42}, libraryPanel{358,90,412,391};
constexpr int libraryPageSize = 5;
inline Rect libraryRow(int row) { return {370,136.f + row*55,386,48}; }
enum class Action { None, Generate, Save, Load, Back, CancelGeneration };
enum class Use { Solo, RoomHost, RoomGuest };
enum class CoverageLayer { Lod2 = 0, Facade = 1, Ground = 2, Lod3 = 3 };
inline constexpr int coverageLayerCount = 4;
enum class SurveyState { Idle, Checking, Ready, Failed };
inline constexpr Rect coverageButton(int layer) {
    // Keep the catalog bit indices stable while placing the two building controls together.
    int column = layer == int(CoverageLayer::Lod3) ? 0 : layer+1;
    return {360.f + 102.f*column,556,98,64};
}
struct SavedMap { std::filesystem::path folder; double lat, lon; };

class DistrictStore {
    std::filesystem::path root, session, current, pending;
public:
    void open(const std::filesystem::path& storage);
    const std::filesystem::path& sessionFolder() const { return session; }
    std::filesystem::path beginRequest();
    void discardRequest();
    void installed(const std::filesystem::path& folder);
    bool canSave() const { return !current.empty(); }
    std::filesystem::path save(const std::filesystem::path& folder);
    std::vector<SavedMap> library() const;
    static bool currentGeneration(const std::filesystem::path& folder);
    static std::filesystem::path currentSavedVersion(const SavedMap& map);
    void close();
};

struct Progress {
    using Clock = std::chrono::steady_clock;
    int percent = 0;
    int stage = -1; // Cache lookup, seven generator stages, then loading at stage 7.
    const char* label = "保存済みの街を確認中";
    Clock::time_point started = Clock::now(), estimatedFinish{};
    double generationSeconds = 0.;
    void update(const std::string& phase, int permille);
    std::string remainingLabel(Clock::time_point now) const;
};

class Picker {
    double cx, cy, px = 0, py = 0;
    int zoom = 14;
    bool pressed = false, dragged = false, canPlaceOnRelease = false;
    float originX = 0, originY = 0, lastX = 0, lastY = 0;
    double scale() const { return double(256 << zoom); }
    void zoomAt(int amount, float x, float y);
public:
    Use use = Use::Solo;
    Action lastRequest = Action::None;
    CoverageLayer coverageLayer = CoverageLayer::Lod3;
    SurveyState surveyState = SurveyState::Idle;
    bool indexChecked = false, indexAvailable = false;
    int lod2Buildings = 0, lod3Buildings = 0, texturedBuildings = 0, roadTriangles = 0, terrainCells = 0;
    bool opened = false, pinned = false, busy = false, tileFailed = false;
    bool showLibrary = false, canSave = false;
    double loadedLat = 1000, loadedLon = 1000;
    int libraryPage = 0, selection = -1;
    std::vector<SavedMap> saved;
    std::string error, appearance;
    Progress progress;
    std::vector<Tile> tiles;
    Picker();
    void open(Use mapUse = Use::Solo);
    void showLocation(double lat, double lon);
    void selectSearchResult(double lat, double lon);
    void centerOn(double lat, double lon);
    void centerFromManifest(const std::string& json);
    bool hasLoadedLocation() const { return std::abs(loadedLat)<=85. && std::abs(loadedLon)<=180.; }
    bool atLoadedPin(double lat, double lon) const;
    bool loadedCitySaved() const;
    void layout();
    double latitude() const;
    double longitude() const { return px * 360.0 - 180.0; }
    std::pair<float,float> marker() const;
    float halfWidth() const;
    Action input(const Input &in);
};

// Downloads visible tiles off the game thread. Generated districts use the same worker in both games.
class Service {
    struct State;
    std::unique_ptr<State> state;
public:
    DistrictStore districts;
    Service();
    ~Service();
    void request(const std::vector<Tile>& tiles);
    bool image(const std::string& key, std::vector<unsigned char>& bytes, bool& failed);
    bool generate(const std::filesystem::path& exe, double lat, double lon, const std::filesystem::path& surveySources);
    bool poll(std::filesystem::path& result, std::string& error, Progress& progress);
    void cancel();
};

void drawPickerControls(const Picker& picker, const menu::Canvas& ui);
void drawCoverageLegend(const Picker& picker, const menu::Canvas& ui);

template<class Raster>
void draw(const Picker& p, const menu::Canvas& ui, Raster raster) {
    const auto& box = ui.box;
    using C = Ink;
    box({0,0,1280,720}, C::Background);
    ui.drawBackdrop();
    ui.panelBox({14,16,312,688},menu::SurfaceKind::Panel,C::Mint,10.f);
    box(view, C::Grid);
    for (const auto& tile : p.tiles) raster(tile);
    ui.frameAccent({view.x-1,view.y-1,view.w+2,view.h+2},C::Grid,false);
    if (p.pinned) {
        const auto pos = p.marker();
        float x = pos.first, y = pos.second;
        auto clipped = [&](float l, float t, float w, float h, C col) {
            float r = std::min(l+w, view.x+view.w), b = std::min(t+h, view.y+view.h);
            l = std::max(l,view.x); t = std::max(t,view.y);
            if (r > l && b > t) box({l,t,r-l,b-t},col);
        };
        float s = p.halfWidth();
        clipped(x-s,y-s,2*s,2,C::Orange); clipped(x-s,y+s,2*s,2,C::Orange);
        clipped(x-s,y-s,2,2*s,C::Orange); clipped(x+s,y-s,2,2*s,C::Orange);
        const Rect head{x-15,y-33,30,33};
        if (head.x>=view.x && head.y>=view.y && x+15<=view.x+view.w && y<=view.y+view.h && ui.glyph) {
            ui.symbol({head.x-1,head.y-1,head.w+2,head.h+2},menu::Glyph::Pin,C::Background);
            ui.symbol(head,menu::Glyph::Pin,C::Orange);
        } else {
            clipped(x-2,y-17,4,17,C::Background); clipped(x-7,y-26,14,12,C::Background);
            clipped(x-5,y-24,10,8,C::Orange);
        }
    }
    drawPickerControls(p,ui);
}
}
