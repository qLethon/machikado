#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "PlateauCoverage.h"
#include "ImageUtils.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Misc/Guid.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"
#include <fstream>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarSurveyImageTest, "Mapwar.Gameplay.PinSurveyImage",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMapwarSurveyImageTest::RunTest(const FString&) {
    // Pin worker RGBA encoding: two independent LOD bits in R, facade/road/terrain in G/B/A.
    const FString encoded = TEXT("iVBORw0KGgoAAAANSUhEUgAAAAQAAAABCAYAAAD5PA/NAAAAF0lEQVR4nGMI/c/AsIqB4f9/hv8MIAAAMzME/BiWBpEAAAAASUVORK5CYII=");
    TArray<uint8> png;
    FImage image;
    if (!TestTrue(TEXT("The runtime PNG decoder accepts the survey channel image"),
        FBase64::Decode(encoded,png) && FImageUtils::DecompressImage(png.GetData(),png.Num(),image) &&
        image.SizeX==4 && image.SizeY==1)) return false;
    image.ChangeFormat(ERawImageFormat::BGRA8,EGammaSpace::sRGB);
    const auto pixels = image.AsBGRA8();
    TestTrue(TEXT("LOD2 with photos survives in cells without terrain"),pixels[0]==FColor(85,255,0,0));
    TestTrue(TEXT("LOD3 on measured terrain survives unpacking"),pixels[1]==FColor(170,0,0,255));
    TestTrue(TEXT("A shared pixel retains both LODs and the road"),pixels[2]==FColor(255,0,255,0));
    TestTrue(TEXT("An empty pixel stays empty"),pixels[3]==FColor::Transparent);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarPlateauCoverageTest, "Mapwar.Gameplay.PlateauCoverage",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMapwarPlateauCoverageTest::RunTest(const FString&) {
    const auto& coverage = pinmap::PlateauCoverage::get();
    if (!TestTrue(TEXT("Verified survey footprints are packaged for offline browsing"), coverage.available())) return false;
    const int photoBuilding = coverage.detailFlagsAt(35.447497467,139.635223821);
    const int untexturedBuilding = coverage.detailFlagsAt(35.530364127,139.699134402);
    TestTrue(TEXT("The detailed Kannai building cell includes LOD3 and wall photos"),
        photoBuilding>=0 && (photoBuilding & 10)==10);
    TestEqual(TEXT("The nearby Kannai roof model is present only on the LOD2 shape layer"),
        coverage.detailFlagsAt(35.4464889,139.6343825) & 9,1);
    TestEqual(TEXT("A neighboring cell occupied only by LOD3 buildings stays off the LOD2 layer"),
        coverage.detailFlagsAt(35.444661458,139.634960938) & 9,8);
    // This LOD1 building is in the same 1 km source file as the photographed Kannai building.
    TestEqual(TEXT("Survey evidence does not fill the entire source mesh"),
        coverage.detailFlagsAt(35.442612289,139.627052863) & 11,0);
    TestTrue(TEXT("The Kawasaki LOD2 building is absent from LOD3 and facade layers"),
        untexturedBuilding>=0 && (untexturedBuilding & 11)==1);
    TestEqual(TEXT("Paris is outside the indexed surveys"), coverage.detailFlagsAt(48.8534,2.3488), 0);
    // No surveyed buildings in Yokohama bay mesh 53391543.
    constexpr double bayLat = 35.4541666667;
    // Match the actual picker tile and its clipped texture coordinates to the mask it displays.
    pinmap::Picker picker;
    picker.open();
    const float x = pinmap::view.x + pinmap::view.w/2;
    const float y = pinmap::view.y + pinmap::view.h/2;
    using Layer = pinmap::CoverageLayer;
    TestTrue(TEXT("The pin map opens with LOD3 buildings selected"),picker.coverageLayer==Layer::Lod3);
    auto centerPixel = [&](double lat,double lon,Layer layer) {
        picker.showLocation(lat,lon);
        for (const auto& tile : picker.tiles) if (tile.dest.contains(x,y)) {
            const int px = int((tile.uv.x + (x-tile.dest.x)/tile.dest.w*tile.uv.w)*256);
            const int py = int((tile.uv.y + (y-tile.dest.y)/tile.dest.h*tile.uv.h)*256);
            const auto mask = coverage.tileMask(tile.z,tile.x,tile.y,layer);
            if (mask.IsEmpty()) return FColor::Transparent;
            if (mask.Num()==256*256 && px>=0 && py>=0 && px<256 && py<256) return mask[py*256+px];
            break;
        }
        AddError(TEXT("Pin projection did not resolve to a pixel of a 256 x 256 coverage tile"));
        return FColor::Transparent;
    };
    // These points are inside actual surveyed buildings. Both cities publish LOD2+ meshes.
    for (const int wheel : {0,2}) {
        picker.input({x,y,wheel,false,false,false,false,false});
        TestTrue(TEXT("The Kannai building has photographed exterior walls"),
            centerPixel(35.447497467,139.635223821,Layer::Facade).A>0);
        TestTrue(TEXT("The detailed Kannai building is visible on the LOD3 layer"),
            centerPixel(35.447497467,139.635223821,Layer::Lod3).A>0);
        TestTrue(TEXT("The nearby roof model is visible on the LOD2 layer"),
            centerPixel(35.4464889,139.6343825,Layer::Lod2).A>0);
        TestEqual(TEXT("The neighboring LOD1 area stays clear on the facade layer"),
            int(centerPixel(35.442612289,139.627052863,Layer::Facade).A),0);
        TestTrue(TEXT("The surveyed street beside the Kannai building is shown"),
            centerPixel(35.447556,139.63524,Layer::Ground).A>0);
        TestTrue(TEXT("The Kawasaki building has surveyed shape"),
            centerPixel(35.530364127,139.699134402,Layer::Lod2).A>0);
        TestEqual(TEXT("A Kawasaki LOD2 building stays clear on the LOD3 layer"),
            int(centerPixel(35.530364127,139.699134402,Layer::Lod3).A),0);
        TestEqual(TEXT("LOD2 shape alone cannot mark a photographed facade"),
            int(centerPixel(35.530364127,139.699134402,Layer::Facade).A),0);
        TestEqual(TEXT("Tokyo Bay's uncataloged area stays transparent"),
            int(centerPixel(bayLat,139.66875,Layer::Lod2).A),0);
    }
    for (auto use : {pinmap::Use::Solo,pinmap::Use::RoomHost,pinmap::Use::RoomGuest}) {
        picker.open(use);
        picker.showLocation(35.4466,139.6345);
        const double lat = picker.latitude(), lon = picker.longitude();
        for (int i=0; i<pinmap::coverageLayerCount; ++i) {
            const auto button = pinmap::coverageButton(i);
            const float bx = button.x+button.w/2, by = button.y+button.h/2;
            picker.input({bx,by,0,true,true,false,false,false});
            picker.input({bx,by,0,false,false,true,false,false});
            TestTrue(TEXT("Changing the survey layer preserves the selected pin"),
                picker.coverageLayer==static_cast<Layer>(i) && picker.latitude()==lat && picker.longitude()==lon);
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarLodOverviewPinTest, "Mapwar.Gameplay.LodOverviewPin",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMapwarLodOverviewPinTest::RunTest(const FString&) {
    using Layer = pinmap::CoverageLayer;
    const auto& coverage = pinmap::PlateauCoverage::get();
    const float x = pinmap::view.x + pinmap::view.w/2, y = pinmap::view.y + pinmap::view.h/2;
    // These are visible national overview dots. An unsnapped click three pixels from
    // their centers would put the 500 m play area several kilometres away.
    for (Layer layer : {Layer::Lod3, Layer::Lod2}) {
        const int gx = layer==Layer::Lod3 ? 7276 : 7271;
        const int gy = layer==Layer::Lod3 ? 3225 : 3234;
        const auto mask = coverage.tileMask(5,gx/256,gy/256,layer);
        if (!TestTrue(TEXT("The fixture selects a drawn overview marker"),
            mask.Num()==256*256 && mask[(gy%256)*256 + gx%256].A>0)) return false;
        pinmap::Picker picker;
        picker.open();
        picker.coverageLayer = layer;
        picker.indexChecked = picker.indexAvailable = true;
        picker.centerOn(pinmap::north((gy+.5)/8192.), (gx+.5)/8192.*360.-180.);
        picker.input({x,y,-9,false,false,false,false,false});
        picker.input({x+3,y,0,true,true,false,false,false});
        picker.input({x+3,y,0,false,false,true,false,false});
        const double row = picker.latitude()*3840-.5;
        const double col = (picker.longitude()-100)*2560-.5;
        TestTrue(TEXT("Clicking the rim of a national LOD marker selects the represented building cell"),
            picker.pinned && (coverage.detailFlagsAt(picker.latitude(),picker.longitude()) & (1<<int(layer)))!=0 &&
            std::abs(std::round(row)-row)<1.e-6 && std::abs(std::round(col)-col)<1.e-6);
        picker.centerOn(33.,145.);
        picker.input({x,y,0,true,true,false,false,false});
        picker.input({x,y,0,false,false,true,false,false});
        TestTrue(TEXT("An unmarked point keeps its requested coordinates"),
            std::abs(picker.latitude()-33.)<1.e-7 && std::abs(picker.longitude()-145.)<1.e-7);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarPinNavigationTest, "Mapwar.Gameplay.PinNavigation",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMapwarPinNavigationTest::RunTest(const FString&) {
    pinmap::Picker picker;
    picker.open();
    const float x=pinmap::view.x+pinmap::view.w/2, y=pinmap::view.y+pinmap::view.h/2;
    const auto click=[&](float atX,float atY) {
        picker.input({atX,atY,0,true,true,false,false,false});
        picker.input({atX,atY,0,false,false,true,false,false});
    };
    const auto drag=[&]() {
        picker.input({x,y,0,true,true,false,false,false});
        picker.input({x+70,y-30,0,false,true,false,false,false});
        picker.input({x+80,y-40,0,false,false,true,false,false});
    };
    click(x,y);
    const double lat=picker.latitude(), lon=picker.longitude();
    TestTrue(TEXT("A click selects the requested location"),picker.pinned);
    for (const bool loading : {false,true}) {
        picker.busy=loading;
        const auto before=picker.marker();
        drag();
        const auto moved=picker.marker();
        TestTrue(TEXT("Dragging moves the map under the pointer"),
                 FMath::IsNearlyEqual(moved.first-before.first,80.f) &&
                 FMath::IsNearlyEqual(moved.second-before.second,-40.f));
        const float radius=picker.halfWidth();
        picker.input({moved.first,moved.second,1,false,false,false,false,false});
        const auto zoomed=picker.marker();
        TestTrue(TEXT("Wheel zooms about the cursor"),
                 FMath::IsNearlyEqual(picker.halfWidth(),radius*2) &&
                 FMath::IsNearlyEqual(zoomed.first,moved.first) && FMath::IsNearlyEqual(zoomed.second,moved.second));
    }
    click(x+100,y+30);
    TestTrue(TEXT("Panning, zooming and clicking preserve the coordinates being generated"),
             picker.latitude()==lat && picker.longitude()==lon);
    TestTrue(TEXT("Enter cannot replace an in-flight request"),
             picker.input({x,y,0,false,false,false,true,false})==pinmap::Action::None);
    TestTrue(TEXT("Cancel returns to selection on the same world map"),
             picker.input({x,y,0,false,false,false,false,true})==pinmap::Action::CancelGeneration && picker.opened);
    picker.busy=false;
    click(x,y);
    TestTrue(TEXT("A new location can be selected after cancelling"),
             picker.latitude()!=lat && picker.longitude()!=lon);
    const auto library=pinmap::libraryButton;
    click(library.x+5,library.y+5);
    TestTrue(TEXT("The saved locations list is visible"),picker.showLibrary);
    const float radius=picker.halfWidth();
    picker.input({pinmap::view.x+pinmap::view.w-60,y,1,false,false,false,false,false});
    TestTrue(TEXT("The uncovered map can zoom beside the saved locations list"),
             FMath::IsNearlyEqual(picker.halfWidth(),radius*2));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarPinStorageTest, "Mapwar.Gameplay.PinStorage",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMapwarPinStorageTest::RunTest(const FString&) {
    namespace fs=std::filesystem;
    const auto root=fs::temp_directory_path() / fs::path(*FGuid::NewGuid().ToString());
    pinmap::DistrictStore store, other;
    store.open(root);
    auto stage=[&](const char* name) {
        auto folder=store.beginRequest() / name / "auto-test";
        std::error_code ec;
        fs::create_directories(folder,ec);
        std::ofstream(folder/"district.json")<<"{}";
        return folder;
    };
    auto a=stage("35.0_139.0");
    store.installed(a);
    auto b=stage("36.0_138.0");
    store.discardRequest();
    TestTrue(TEXT("Cancel keeps the playable map"),fs::exists(a) && !fs::exists(b));
    other.open(root);
    TestTrue(TEXT("A second controller preserves another session"),fs::exists(a));
    b=stage("36.0_138.0");
    store.installed(b);
    TestTrue(TEXT("Installing a new pin evicts the previous one"),fs::exists(b) && !fs::exists(a));
    auto saved=store.save(b);
    TestTrue(TEXT("Saving retains a single offline copy"),!saved.empty() && fs::exists(saved) && !fs::exists(b));
    auto c=stage("37.0_137.0");
    store.installed(c);
    store.close();
    auto library=other.library();
    TestTrue(TEXT("Only the saved map survives exit"),!fs::exists(c) && library.size()==1 && library[0].folder==saved);
    if (library.size()==1) {
        auto& map=library[0];
        std::ofstream(map.folder/"water.mesh");
        TestFalse(TEXT("A water mesh alone cannot qualify a saved pin"),store.currentGeneration(map.folder));
        std::ofstream(map.folder/"district.json")<<R"({"revision":"auto-previous"})";
        const auto oldLibrary=other.library();
        TestTrue(TEXT("An obsolete city remains available for explicit library selection"),oldLibrary.size()==1 && oldLibrary[0].folder==map.folder);
        TestTrue(TEXT("A new pin skips the obsolete city"),store.currentSavedVersion(map).empty());
        FString bundled;
        TSharedPtr<FJsonObject> metadata;
        FString revision;
        if (FFileHelper::LoadFileToString(bundled,*(FPaths::ProjectContentDir()/TEXT("District/district.json"))) &&
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(bundled),metadata) && metadata.IsValid())
            metadata->TryGetStringField(TEXT("revision"),revision);
        if (TestFalse(TEXT("The packaged manifest identifies the generator"),revision.IsEmpty())) {
            auto sibling=map.folder.parent_path()/(*revision);
            fs::create_directory(sibling);
            std::ofstream(sibling/"water.mesh");
            FFileHelper::SaveStringToFile(bundled,(sibling/"district.json").c_str());
            TestTrue(TEXT("The current generation wins even when the library lists a newer save from an older generator"),
                     store.currentSavedVersion(map)==sibling && store.currentGeneration(sibling));
            fs::path partial=sibling;
            partial+=L"-partial";
            fs::rename(sibling,partial);
            std::ofstream(partial/"district.json")<<"{\"revision\":\""<<TCHAR_TO_UTF8(*revision)<<"-partial\"}";
            TestTrue(TEXT("Recent current-generation partial maps can be reused"),store.currentSavedVersion(map)==partial);
            fs::last_write_time(partial,fs::file_time_type::clock::now()-std::chrono::minutes(16));
            TestTrue(TEXT("A stale partial map is retried"),store.currentSavedVersion(map).empty());
        }
    }
    other.close();
    std::error_code ec;
    fs::remove_all(root,ec);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarSearchPinTest, "Mapwar.Gameplay.SearchPin",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMapwarSearchPinTest::RunTest(const FString&) {
    constexpr double stationLat = 35.47030, stationLon = 139.48246;
    constexpr double roomLat = 35.4466, roomLon = 139.6345;
    const float x = pinmap::view.x + pinmap::view.w / 2, y = pinmap::view.y + pinmap::view.h / 2;
    for (const auto use : {pinmap::Use::Solo, pinmap::Use::RoomHost, pinmap::Use::RoomGuest}) {
        pinmap::Picker picker;
        picker.open(use);
        picker.showLocation(roomLat,roomLon);
        picker.surveyState = pinmap::SurveyState::Ready;
        picker.coverageLayer = pinmap::CoverageLayer::Facade;
        picker.input({x,y,-9,false,false,false,false,false});
        picker.selectSearchResult(stationLat,stationLon);
        const bool guest = use == pinmap::Use::RoomGuest;
        TestTrue(TEXT("Selecting a search result respects ownership of the pin"),
            picker.pinned && FMath::IsNearlyEqual(picker.latitude(),guest ? roomLat : stationLat,1.e-7) &&
            FMath::IsNearlyEqual(picker.longitude(),guest ? roomLon : stationLon,1.e-7));
        TestTrue(TEXT("Only a newly selected pin needs a new local survey"),
            picker.surveyState == (guest ? pinmap::SurveyState::Ready : pinmap::SurveyState::Idle));
        TestTrue(TEXT("Search preserves the chosen coverage layer"),picker.coverageLayer == pinmap::CoverageLayer::Facade);
        const auto center = std::find_if(picker.tiles.begin(),picker.tiles.end(),
            [&](const pinmap::Tile& tile) { return tile.dest.contains(x,y); });
        if (!TestTrue(TEXT("The result has a visible map tile"),center != picker.tiles.end())) return false;
        TestEqual(TEXT("Searching from the national overview zooms into the neighborhood"),center->z,16);
        const double tilesPerWorld = double(1 << center->z);
        const double centerLon = (double(center->x) + center->uv.x + (x-center->dest.x)/center->dest.w*center->uv.w)
            / tilesPerWorld*360. - 180.;
        const double centerLat = pinmap::north((double(center->y) + center->uv.y + (y-center->dest.y)/center->dest.h*center->uv.h)
            / tilesPerWorld);
        TestTrue(TEXT("Every role sees the selected result at the center of the map"),
            FMath::IsNearlyEqual(centerLat,stationLat,1.e-6) && FMath::IsNearlyEqual(centerLon,stationLon,1.e-6));
        TestTrue(TEXT("Only the host or a solo player can confirm the destination"),
            picker.input({x,y,0,false,false,false,true,false}) == (guest ? pinmap::Action::None : pinmap::Action::Generate));
        const double selectedLat = picker.latitude(), selectedLon = picker.longitude();
        picker.busy = true;
        picker.selectSearchResult(48.8534,2.3488);
        TestTrue(TEXT("A late search result cannot change a district being generated"),
            picker.latitude()==selectedLat && picker.longitude()==selectedLon);
    }
    pinmap::Picker guest;
    guest.open(pinmap::Use::RoomGuest);
    guest.selectSearchResult(stationLat,stationLon);
    TestFalse(TEXT("Browsing cannot create a room pin for a guest"),guest.pinned);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarPinEstimateTest, "Mapwar.Gameplay.PinEstimate",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMapwarPinEstimateTest::RunTest(const FString&) {
    pinmap::Progress progress;
    const auto now = progress.started;
    TestTrue(TEXT("No ETA before the workload is known"),progress.remainingLabel(now) == "残り時間を計算中");
    progress.estimatedFinish = now + std::chrono::seconds(61);
    TestTrue(TEXT("Long estimates round to quarter minutes"),progress.remainingLabel(now) == "残り 約 1 分 15 秒");
    TestTrue(TEXT("The estimate counts down"),progress.remainingLabel(now + std::chrono::seconds(55)) == "残り 約 6 秒");
    TestTrue(TEXT("Overdue work requests a fresh estimate"),progress.remainingLabel(progress.estimatedFinish) == "残り時間を再計算中");
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPinVisualControls,"Mapwar.Gameplay.PinVisualControls",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FPinVisualControls::RunTest(const FString&) {
    using G=menu::Glyph;
    using namespace pinmap;
    std::vector<std::pair<menu::Rect,G>> marks;
    const auto has=[&](menu::Rect region,G g) {
        return std::any_of(marks.begin(),marks.end(),[&](const auto& item) {
            const auto r=item.first;
            return item.second==g && region.contains(r.x+r.w*.5f,r.y+r.h*.5f);
        });
    };
    menu::Canvas ui{[](menu::Rect,menu::Ink){},[](float,float,float,const char*,menu::Ink){},-1,-1};
    ui.glyph=[&](menu::Rect r,G g,menu::Ink){ marks.emplace_back(r,g); };
    Picker p;
    p.open();
    auto drawState=[&]{ marks.clear(); draw(p,ui,[](const Tile&){}); };
    drawState();
    TestTrue(TEXT("Zoom and library controls have identifiable shapes"),has(plusButton,G::ZoomIn) &&
        has(minusButton,G::ZoomOut) && has(libraryButton,G::Folder));
    const G layers[]{G::House,G::Facade,G::Terrain,G::City};
    for (int i=0;i<coverageLayerCount;++i) {
        const auto choice=coverageButton(i);
        p.input({choice.x+8,choice.y+8,0,true,true,false,false,false});
        drawState();
        TestTrue(TEXT("The active layer has both its geometry and a checkmark"),has(choice,layers[i]) && has(choice,G::Check));
    }
    p.showLocation(35.4466,139.6345);
    p.loadedLat=p.latitude(); p.loadedLon=p.longitude();
    p.saved.push_back({{},p.loadedLat,p.loadedLon});
    p.showLibrary=true;
    drawState();
    TestTrue(TEXT("A saved city shows a pin and identifies the currently loaded row"),
        has(saveButton,G::Check) && has(libraryRow(0),G::Pin) && has(libraryRow(0),G::Check));
    const double lat=p.latitude(),lon=p.longitude();
    p.input({saveButton.x+9,saveButton.y+9,0,true,true,false,false,false});
    p.input({saveButton.x+9,saveButton.y+9,0,false,false,true,false,false});
    TestTrue(TEXT("The saved indicator cannot accidentally place a pin"),p.latitude()==lat && p.longitude()==lon);
    p.open();
    p.error="error";
    drawState();
    TestTrue(TEXT("A failed generation exposes the retry control"),has(goButton,G::Retry));
    p.canSave=true;
    p.input({saveButton.x+9,saveButton.y+9,0,true,true,false,false,false});
    drawState();
    TestTrue(TEXT("A save failure retries the save instead of the generator"),has(saveButton,G::Retry) && has(goButton,G::Play));
    p.error.clear();
    p.busy=true;
    p.progress.update("terrain",500);
    drawState();
    TestTrue(TEXT("Generator stages, percentage and cancel follow the real progress state"),
        p.progress.stage==1 && p.progress.percent==21 && has({36,154,270,125},G::Terrain) &&
        has({36,154,270,125},G::Check) && has(backButton,G::Close));
    p.progress.update("cached",0);
    drawState();
    TestTrue(TEXT("Cache loading skips the generator diagram"),p.progress.stage==7 && p.progress.percent==100 &&
        has({36,154,270,125},G::Folder) && !has({36,154,270,125},G::Terrain));
    p.busy=false;
    p.open(Use::RoomGuest);
    drawState();
    TestTrue(TEXT("The guest map conveys read-only ownership without an enabled play action"),has(goButton,G::Lock));
    return true;
}

// Run explicitly on a pin with -MapwarPinLat and -MapwarPinLon; a new pin needs network access.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarPinProgressTest, "Mapwar.Live.PinProgress",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

class FWaitForMapwarPin : public IAutomationLatentCommand {
public:
    FWaitForMapwarPin(AMapwarController* controller, FAutomationTestBase* test)
        : Controller(controller), Test(test) {}

    bool Update() override {
        auto* pc = Controller.Get();
        if (!pc || FPlatformTime::Seconds() > Deadline) {
            Test->AddError(TEXT("Timed out waiting for the selected pin"));
            return true;
        }
        const auto& pin = pc->Pin;
        if (!pin.error.empty()) {
            Test->AddError(UTF8_TO_TCHAR(pin.error.c_str()));
            return true;
        }
        if (pin.busy) {
            if (!Started) {
                pc->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                                                EKeys::Enter,IE_Released,FPlatformTime::Cycles64()));
                Started = true;
            }
            const int percent = pin.progress.percent;
            if (percent < Last || percent > 100) {
                Test->AddError(TEXT("Pin progress moved outside its expected range"));
                return true;
            }
            if (!SawGeneration && percent > 0 && percent < 100 &&
                pin.progress.estimatedFinish > pinmap::Progress::Clock::now()) {
                SawGeneration = true;
                if (FParse::Param(FCommandLine::Get(),TEXT("MapwarScreenshots")))
                    FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/TEXT("PinProgress.png"),true,false);
            }
            Last = percent;
        }
        if (pc->Game.screen != district::Screen::Play) return false;
        Test->TestTrue(TEXT("The selected pin finished loading"),pin.progress.percent == 100 && !pin.opened);
        if (!Started)
            pc->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                                            EKeys::Enter,IE_Released,FPlatformTime::Cycles64()));
        if (FParse::Param(FCommandLine::Get(),TEXT("MapwarExpectFreshPin")))
            Test->TestTrue(TEXT("The generator reported progress with a numeric ETA"),SawGeneration);
        if (FParse::Param(FCommandLine::Get(),TEXT("MapwarExpectCachedPin")))
            Test->TestTrue(TEXT("A cached district skips the generation ETA"),
                pin.progress.estimatedFinish == pinmap::Progress::Clock::time_point{});
        return true;
    }
private:
    TWeakObjectPtr<AMapwarController> Controller;
    FAutomationTestBase* Test;
    double Deadline = FPlatformTime::Seconds()+300.;
    int Last = 0;
    bool Started = false, SawGeneration = false;
};

bool FMapwarPinProgressTest::RunTest(const FString&) {
    double lat, lon;
    if (!FParse::Value(FCommandLine::Get(),TEXT("MapwarPinLat="),lat) ||
        !FParse::Value(FCommandLine::Get(),TEXT("MapwarPinLon="),lon)) {
        AddInfo(TEXT("Set -MapwarPinLat and -MapwarPinLon to run the live generation test."));
        return true;
    }
    auto* world = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
    auto* pc = world ? Cast<AMapwarController>(world->GetFirstPlayerController()) : nullptr;
    if (!TestNotNull(TEXT("Game controller"),pc)) return false;
    pc->Pin.centerOn(lat,lon);
    pc->OpenPin();
    const auto view = pinmap::view;
    const float x = view.x+view.w/2, y = view.y+view.h/2;
    pc->Pin.input({x,y,0,true,true,false,false,false});
    pc->Pin.input({x,y,0,false,false,true,false,false});
    pc->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                                    EKeys::Enter,IE_Pressed,FPlatformTime::Cycles64()));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitForMapwarPin(pc,this));
    return true;
}
#endif
