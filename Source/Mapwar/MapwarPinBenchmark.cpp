#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"

namespace {
int64 FolderBytes(const std::filesystem::path& folder) {
    namespace fs = std::filesystem;
    int64 bytes = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(folder,ec), end; !ec && it!=end; it.increment(ec)) {
        if (it->is_regular_file(ec)) bytes += it->file_size(ec);
    }
    return ec ? -1 : bytes;
}
}

class FRunMapwarDistrictBenchmark : public IAutomationLatentCommand {
public:
    FRunMapwarDistrictBenchmark(AMapwarController* pc, FAutomationTestBase* test, FString root,
                                FVector2D a, FVector2D b)
        : Controller(pc), Test(test), Root(std::move(root)), A(a), B(b) {}

    bool Update() override {
        auto* pc = Controller.Get();
        if (!pc) return fail(TEXT("Missing game controller"));
        const bool save = Stage==2;
        if (!Waiting) {
            pc->Game.screen=district::Screen::Map;
            pc->OpenPin();
            Started=FPlatformTime::Seconds();
            if (save) {
                if (!pc->Pin.canSave) return fail(TEXT("Fresh map cannot be saved"));
                click(pc,pinmap::saveButton);
            } else if (Stage==4) {
                click(pc,pinmap::libraryButton);
                if (pc->Pin.saved.size()!=1) return fail(TEXT("Expected one explicitly saved map"));
                click(pc,pinmap::libraryRow(0));
            } else {
                const auto& point = Stage==3 ? B : A;
                pc->Pin.centerOn(point.X,point.Y);
                const auto view=pinmap::view;
                const float x=view.x+view.w/2, y=view.y+view.h/2;
                pc->UpdatePin({x,y,0,true,true,false,false,false});
                pc->UpdatePin({x,y,0,false,false,true,false,false});
                pc->UpdatePin({0,0,0,false,false,false,true,false});
            }
            Waiting=true;
        }
        if (!pc->Pin.error.empty()) return fail(UTF8_TO_TCHAR(pc->Pin.error.c_str()));
        if (FPlatformTime::Seconds()-Started>1500) return fail(TEXT("Pin timed out"));
        if (!save && pc->Game.screen!=district::Screen::Play) return false;
        const double seconds=FPlatformTime::Seconds()-Started;
        const auto point = Stage==3 ? B : A;
        if (!pc->Pin.atLoadedPin(point.X,point.Y)) return fail(TEXT("Unexpected loaded coordinates"));
        const int64 map=FolderBytes(*pc->DistrictFolder), retained=FolderBytes(*Root);
        if (map<=0 || retained<map) return fail(TEXT("Cannot measure district storage"));
        if (Stage==0) InitialBytes=map;
        if (Stage==1 && pc->DistrictFolder!=FirstFolder) return fail(TEXT("Replay replaced the active map"));
        if (Stage==0) FirstFolder=pc->DistrictFolder;
        if (save && (pc->Pin.canSave || pc->DistrictFolder==FirstFolder)) return fail(TEXT("Save did not publish the map"));
        const int64 expected=Stage==3 ? InitialBytes+map : InitialBytes;
        if (retained!=expected) return fail(TEXT("Unexpected retained map or temporary source files"));
        const TCHAR* names[]={TEXT("fresh"),TEXT("replay"),TEXT("save"),TEXT("switch"),TEXT("reopen")};
        const double generator = save ? 0. : pc->Pin.progress.generationSeconds;
        UE_LOG(LogTemp,Display,TEXT("MAPWAR_BENCH %s %.6f %.6f %lld %lld"),names[Stage],seconds,generator,map,retained);
        Waiting=false;
        return ++Stage==5;
    }
private:
    bool fail(const TCHAR* message) { Test->AddError(message); return true; }
    void click(AMapwarController* pc,pinmap::Rect r) {
        pc->UpdatePin({r.x+2,r.y+2,0,true,true,false,false,false});
    }
    TWeakObjectPtr<AMapwarController> Controller;
    FAutomationTestBase* Test;
    FString Root, FirstFolder;
    FVector2D A, B;
    int Stage=0;
    bool Waiting=false;
    double Started=0;
    int64 InitialBytes=0;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarDistrictBenchmark,"Mapwar.Live.DistrictBenchmark",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarDistrictBenchmark::RunTest(const FString&) {
    FString root;
    FVector2D a,b;
    const TCHAR* cmd=FCommandLine::Get();
    if (!FParse::Value(cmd,TEXT("MapwarPinStore="),root) ||
        !FParse::Value(cmd,TEXT("BenchLat="),a.X) || !FParse::Value(cmd,TEXT("BenchLon="),a.Y) ||
        !FParse::Value(cmd,TEXT("BenchSecondLat="),b.X) || !FParse::Value(cmd,TEXT("BenchSecondLon="),b.Y)) {
        AddInfo(TEXT("Run Tools/Test/bench_district.py to benchmark two pins in an isolated profile."));
        return true;
    }
    auto* world=GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
    auto* pc=world ? Cast<AMapwarController>(world->GetFirstPlayerController()) : nullptr;
    if (!TestNotNull(TEXT("Game controller"),pc)) return false;
    if (pc->Pin.atLoadedPin(a.X,a.Y) || !pc->PinService.districts.library().empty() || a.Equals(b,.0000001)) {
        AddError(TEXT("Use an empty benchmark store and two different pins; the first must differ from the starting map."));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(FRunMapwarDistrictBenchmark(pc,this,root,a,b));
    return true;
}
#endif
