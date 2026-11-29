#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "PinSearchWidget.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "Widgets/Input/SEditableTextBox.h"

// Network timings, empty libraries and storage history differ per player. Exercise the real picker
// and Slate views with in-memory presentation fixtures for those states, without writing a district.
class FReviewPinMap : public IAutomationLatentCommand {
    AMapwarController& PC;
    FAutomationTestBase& Test;
    const pinmap::Picker Original;
    const district::Screen OriginalScreen;
    enum class View { Map, Search, Selection, Library, BadQuery, Searching, NoResults, NetworkError,
                      Cache, Progress, GenerationError, Guest, Count };
    View Current=View::Map;
    enum class Phase { Set, Settle, File } Step=Phase::Set;
    double Since=FPlatformTime::Seconds(), Start=Since;
    FString File;

    void Restore() {
        PC.UpdatePinSearch(false);
        PC.PinService.request({});
        PC.Pin=Original;
        PC.Game.screen=OriginalScreen;
        PC.SwitchInput();
    }
    const TCHAR* SetView() {
        using State=pinmap::EPlaceSearchState;
        auto& p=PC.Pin;
        auto* search=PC.PinSearch.Get();
        switch (Current) {
            case View::Map:
                PC.Game.screen=district::Screen::Map;
                PC.SwitchInput();
                PC.OpenPin();
                p.pinned=false;
                return TEXT("Overview");
            case View::Search:
                search->Entry->SetText(FText::FromString(TEXT("35.4466, 139.6345")));
                search->Submit();
                Test.TestTrue(TEXT("The coordinate result is a real offline candidate"),search->ResultButtons.Num()==1);
                return TEXT("SearchResults");
            case View::Selection:
                search->Choose(0);
                Test.TestTrue(TEXT("Selecting a Slate result puts the map pin at its coordinates"),
                    p.pinned && FMath::IsNearlyEqual(p.latitude(),35.4466,1.e-6));
                p.coverageLayer=pinmap::CoverageLayer::Facade;
                return TEXT("SelectedPin");
            case View::Library:
                p.loadedLat=p.latitude(); p.loadedLon=p.longitude();
                p.saved={{ {},p.loadedLat,p.loadedLon },{ {},35.47030,139.48246 },{ {},34.6524,135.3830 }};
                p.canSave=false;
                p.input({pinmap::libraryButton.x+8,pinmap::libraryButton.y+8,0,true,true,false,false,false});
                Test.TestTrue(TEXT("The saved-city control opens the selected city's library"),p.showLibrary && p.loadedCitySaved());
                return TEXT("SavedCities");
            case View::BadQuery:
                p.showLibrary=false;
                search->Entry->SetText(FText::FromString(TEXT("91, 181")));
                search->Submit();
                Test.TestTrue(TEXT("Invalid coordinates display an error without candidates"),
                    search->Search.GetState()==State::Invalid && search->ResultButtons.IsEmpty());
                return TEXT("SearchInvalid");
            case View::Searching:
                search->Entry->SetText(FText::FromString(TEXT("関内駅")));
                search->DrawResults(State::Loading,{},TEXT("検索中…"));
                return TEXT("SearchWaiting");
            case View::NoResults:
                search->DrawResults(State::Empty,{},TEXT("該当する場所がありません"));
                return TEXT("SearchEmpty");
            case View::NetworkError:
                search->DrawResults(State::Failed,{},TEXT("検索サービスに接続できません。もう一度検索してください"));
                return TEXT("SearchUnavailable");
            case View::Cache:
                p.busy=true;
                p.progress={};
                p.progress.update("cached",0);
                return TEXT("LoadSaved");
            case View::Progress:
                p.progress={};
                p.progress.update("surfaces",650);
                p.progress.started-=std::chrono::seconds(15);
                p.progress.estimatedFinish=pinmap::Progress::Clock::now()+std::chrono::seconds(27);
                return TEXT("Generation");
            case View::GenerationError:
                p.busy=false;
                p.error="生成に失敗しました。再試行できます";
                return TEXT("GenerationRetry");
            case View::Guest:
                p.open(pinmap::Use::RoomGuest);
                return TEXT("Guest");
            default: return nullptr;
        }
    }
public:
    FReviewPinMap(AMapwarController& pc,FAutomationTestBase& test)
        : PC(pc),Test(test),Original(pc.Pin),OriginalScreen(pc.Game.screen) {}
    bool Update() override {
        const double now=FPlatformTime::Seconds();
        if (now-Start>60.) {
            Test.AddError(FString::Printf(TEXT("Pin capture timed out at view %d, file %s"),int(Current),*File));
            Restore(); return true;
        }
        if (Step==Phase::Set) {
            if (Current==View::Count) { Restore(); return true; }
            if (Current>=View::Search && Current<=View::NetworkError && !PC.PinSearch) return false;
            const auto* name=SetView();
            File=FPaths::ScreenShotDir()/FString::Printf(TEXT("Pin-%s.png"),name);
            Since=now; Step=Phase::Settle;
        } else if (Step==Phase::Settle) {
            if (now-Since<(Current==View::Map ? 1.8 : .35)) return false;
            FScreenshotRequest::RequestScreenshot(File,true,false);
            Step=Phase::File;
        } else if (!FScreenshotRequest::IsScreenshotRequested() && IFileManager::Get().FileSize(*File)>0) {
            Current=View(int(Current)+1); Step=Phase::Set;
        }
        return false;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPinMapCapture,"Mapwar.Visual.PinMap",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FPinMapCapture::RunTest(const FString&) {
    auto* world=GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
    auto* pc=world ? Cast<AMapwarController>(world->GetFirstPlayerController()) : nullptr;
    if (!TestTrue(TEXT("The staged game is on the offline title screen with its district loaded"),
        pc && pc->Game.screen==district::Screen::Start && pc->Room.Stage==ERoomStage::Offline && !pc->Game.nav.empty())) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FReviewPinMap(*pc,*this));
    return true;
}
#endif
