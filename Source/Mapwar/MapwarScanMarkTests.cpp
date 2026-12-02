#include "DistrictOverlay.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarScanMarkTest,"Mapwar.Gameplay.SabotageScanMarks",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMapwarScanMarkTest::RunTest(const FString&) {
    using namespace district;
    using overlay::scanMarkAlpha;
    TestTrue(TEXT("No mark before the claim or while the 0.3 s diamonds close"),
        scanMarkAlpha(-1)==0 && scanMarkAlpha(0)==0 && scanMarkAlpha(.29f)==0);
    TestTrue(TEXT("The first scan lands at full opacity and fades to half opacity over one second"),
        scanMarkAlpha(.3f)==1 && FMath::IsNearlyEqual(scanMarkAlpha(.8f),.75f,1.e-4f) &&
        FMath::IsNearlyEqual(scanMarkAlpha(1.3f),.5f,1.e-4f));
    TestTrue(TEXT("The wall marker stays half transparent throughout the gap between scans"),
        scanMarkAlpha(3.f)==.5f && scanMarkAlpha(5.29f)==.5f);
    TestTrue(TEXT("The scan repeats every five seconds"),
        FMath::IsNearlyEqual(scanMarkAlpha(5.3f),1.f,1.e-4f) && FMath::IsNearlyEqual(scanMarkAlpha(10.8f),.75f,1.e-3f));

    Round game;
    game.gridWidth=60;
    game.nav.assign(60*60,2);
    game.elev.assign(60*60,0);
    game.mapKind=MapKind::Factory;
    const auto factory=game.scannerSpot();
    TestTrue(TEXT("The factory keeps its hand-placed antenna"),factory.x==0 && factory.y==0 && factory.z==4.8f);
    game.authoredScanner=Point{3,-2,1.5f};
    const auto authored=game.scannerSpot();
    TestTrue(TEXT("A builder export's antenna overrides the default"),
        authored.x==3 && authored.y==-2 && authored.z==1.5f);
    game.authoredScanner.reset();
    game.builderStage=true;
    const auto centre=game.scannerSpot();
    TestTrue(TEXT("A builder stage without an antenna uses the map centre"),centre.x==0 && centre.y==0 && centre.z==0);
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "MapwarGame.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

// Plays a solo factory round to the last minute, claims the antenna and records
// the floating antenna, the closing diamonds, a fresh enemy mark and its fade.
class FReviewScanMarks final : public IAutomationLatentCommand {
public:
    FReviewScanMarks(AMapwarController* pc,FAutomationTestBase* test)
        : PC(pc),Test(test),OriginalFolder(pc->DistrictFolder),OriginalMode(pc->Game.mode),OriginalChase(pc->ChaseView) {}
    bool Update() override {
        const double now=FPlatformTime::Seconds();
        if (now<Next || FScreenshotRequest::IsScreenshotRequested()) return false;
        Next=now+.18;
        using namespace district;
        auto& game=PC->Game;
        auto* hud=Cast<AMapwarHUD>(PC->GetHUD());
        auto scanAt=[&](float since) {
            if (hud && PC->GetWorld()) hud->ScanStartedAt=PC->GetWorld()->GetRealTimeSeconds()-since;
        };
        auto lookFromRedBase=[&](Point target) {
            game.player={-27,-13.65f,eyeHeight(0)};
            game.face(target);
            PC->ChaseView=false;
            PC->UpdateCamera();
        };
        switch (Stage++) {
        case 0:
            if (!Test->TestTrue(TEXT("Start a fresh solo session"),game.screen==Screen::Start)) return Finish();
            Tap(EKeys::Enter);
            break;
        case 1:
            Click(menu::changeRules);
            Click(menu::modeButton(Mode::Sabotage));
            Click(menu::applyRules);
            if (!Test->TestTrue(TEXT("Sabotage installs the factory"),game.mode==Mode::Sabotage && game.mapKind==MapKind::Factory))
                return Finish();
            break;
        case 2:
            Tap(EKeys::Enter);
            break;
        case 3:
            if (!Test->TestTrue(TEXT("The round is live"),game.screen==Screen::Play && game.sabotage.playing())) return Finish();
            game.seconds=SabotageMatch::scannerSeconds+.05f;
            game.nextBotShot[0]=game.elapsed+60;
            lookFromRedBase(game.scannerSpot());
            Next=now+.5;
            break;
        case 4:
            Test->TestTrue(TEXT("The antenna is on the floor at one minute left"),game.scannerOnFloor());
            Test->TestFalse(TEXT("A wall stands between the red base and the antenna"),
                game.clear(game.player,{game.scannerSpot().x,game.scannerSpot().y,game.scannerSpot().z+.65f}));
            Capture(TEXT("Scan-Antenna"));
            break;
        case 5: {
            const auto spot=game.scannerSpot();
            game.player={spot.x-.4f,spot.y,spot.z+eyeHeight(0)};
            Next=now+.3;
            break;
        }
        case 6:
            if (!Test->TestTrue(TEXT("Touching the antenna gives red the scan"),game.scannerShowsEnemies(0))) return Finish();
            game.nextBotShot[0]=game.elapsed+60;
            game.bots[0].player={38,6,eyeHeight(0)};
            lookFromRedBase({38,6,eyeHeight(0)});
            Next=now+.3;
            break;
        case 7: scanAt(.15f); Capture(TEXT("Scan-Claim")); break;
        case 8: scanAt(.36f); Capture(TEXT("Scan-Mark")); break;
        case 9: scanAt(.9f); Capture(TEXT("Scan-Fade")); break;
        case 10: scanAt(3.f); Capture(TEXT("Scan-Between")); break;
        default: return Finish();
        }
        return false;
    }
private:
    bool Finish() {
        PC->ChaseView=OriginalChase;
        PC->InstallDistrict(OriginalFolder);
        PC->Game.mode=OriginalMode;
        PC->Game.screen=district::Screen::Start;
        PC->SwitchInput();
        return true;
    }
    void Click(menu::Rect rect) {
        Test->TestTrue(TEXT("The visible lobby control handles a click"),PC->LobbyInput(rect.x+rect.w/2,rect.y+rect.h/2,true));
    }
    void Tap(FKey key) {
        for (const auto event:{IE_Pressed,IE_Released})
            PC->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                key,event,FPlatformTime::Cycles64()));
    }
    void Capture(const TCHAR* name) {
        const TCHAR* suffix=FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText")) ? TEXT("-NoText.png") : TEXT(".png");
        FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/(FString(name)+suffix),true,false);
    }
    AMapwarController* PC;
    FAutomationTestBase* Test;
    FString OriginalFolder;
    district::Mode OriginalMode;
    bool OriginalChase;
    int Stage=0;
    double Next=0;
};

// The builder-made Cast map: chosen from the location list, played as Sabotage from
// its authored red/blue spawns, with the antenna on the floor point placed in the builder.
class FReviewCastMap final : public IAutomationLatentCommand {
public:
    FReviewCastMap(AMapwarController* pc,FAutomationTestBase* test)
        : PC(pc),Test(test),OriginalFolder(pc->DistrictFolder),OriginalMode(pc->Game.mode),OriginalChase(pc->ChaseView) {}
    bool Update() override {
        const double now=FPlatformTime::Seconds();
        if (now<Next || FScreenshotRequest::IsScreenshotRequested()) return false;
        Next=now+.18;
        using namespace district;
        auto& game=PC->Game;
        auto near=[](Point a,Point b){return std::hypot(a.x-b.x,a.y-b.y)<.05f && std::abs(a.z-b.z)<.08f;};
        switch (Stage++) {
        case 0:
            if (!Test->TestTrue(TEXT("Start a fresh solo session"),game.screen==Screen::Start)) return Finish();
            Tap(EKeys::Enter);
            break;
        case 1:
            Click(menu::changeLocation);
            Click(menu::castLocation);
            if (!Test->TestTrue(TEXT("The location list loads the builder-made Cast map"),
                game.mapKind==MapKind::Cast && game.builderStage && game.authoredScanner.has_value() &&
                game.authoredSpawns[0].size()==5 && game.authoredSpawns[1].size()==5)) return Finish();
            Click(menu::changeRules);
            Click(menu::modeButton(Mode::Sabotage));
            Click(menu::applyRules);
            Test->TestTrue(TEXT("Cast keeps Sabotage"),game.mode==Mode::Sabotage && game.mapKind==MapKind::Cast);
            break;
        case 2:
            Tap(EKeys::Enter);
            break;
        case 3: {
            if (!Test->TestTrue(TEXT("The Cast round is live"),game.screen==Screen::Play && game.sabotage.playing())) return Finish();
            const auto red=game.authoredSpawns[0].front().feet,blue=game.authoredSpawns[1].front().feet;
            Test->TestTrue(TEXT("Both sides start on their builder spawn points"),
                near(game.player,{red.x,red.y,red.z+eyeHeight(0)}) && near(game.bots[0].player,{blue.x,blue.y,blue.z+eyeHeight(0)}));
            game.nextBotShot[0]=game.elapsed+60;
            PC->ChaseView=false;
            PC->UpdateCamera();
            Start=game.player;
            Next=now+1.;
            break;
        }
        case 4:
            Test->TestTrue(TEXT("The red spawn holds the runner on the desk after a second"),
                std::abs(game.player.z-Start.z)<.1f && !game.waitingToRespawn());
            Capture(TEXT("Cast-Spawn"));
            break;
        case 5: {
            const auto spot=game.scannerSpot();
            Test->TestTrue(TEXT("The antenna point comes from the builder export"),
                near(spot,*game.authoredScanner));
            game.seconds=SabotageMatch::scannerSeconds+.05f;
            game.face({spot.x,spot.y,spot.z+.5f});
            PC->UpdateCamera();
            Next=now+.5;
            break;
        }
        case 6:
            Test->TestTrue(TEXT("The antenna appears on Cast at one minute left"),game.scannerOnFloor());
            Capture(TEXT("Cast-Antenna"));
            break;
        default: return Finish();
        }
        return false;
    }
private:
    bool Finish() {
        PC->ChaseView=OriginalChase;
        PC->InstallDistrict(OriginalFolder);
        PC->Game.mode=OriginalMode;
        PC->Game.screen=district::Screen::Start;
        PC->SwitchInput();
        return true;
    }
    void Click(menu::Rect rect) {
        Test->TestTrue(TEXT("The visible lobby control handles a click"),PC->LobbyInput(rect.x+rect.w/2,rect.y+rect.h/2,true));
    }
    void Tap(FKey key) {
        for (const auto event:{IE_Pressed,IE_Released})
            PC->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                key,event,FPlatformTime::Cycles64()));
    }
    void Capture(const TCHAR* name) {
        const TCHAR* suffix=FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText")) ? TEXT("-NoText.png") : TEXT(".png");
        FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/(FString(name)+suffix),true,false);
    }
    AMapwarController* PC;
    FAutomationTestBase* Test;
    FString OriginalFolder;
    district::Mode OriginalMode;
    bool OriginalChase;
    district::Point Start{};
    int Stage=0;
    double Next=0;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarCastMap,"Mapwar.Live.CastMap",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarCastMap::RunTest(const FString&) {
    for (const auto& context:GEngine->GetWorldContexts()) {
        if (context.WorldType!=EWorldType::Game || !context.World()) continue;
        if (auto* pc=Cast<AMapwarController>(context.World()->GetFirstPlayerController())) {
            ADD_LATENT_AUTOMATION_COMMAND(FReviewCastMap(pc,this));
            return true;
        }
    }
    AddError(TEXT("A staged game is required"));
    return false;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarScanMarkCapture,"Mapwar.Live.SabotageScanMarks",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarScanMarkCapture::RunTest(const FString&) {
    for (const auto& context:GEngine->GetWorldContexts()) {
        if (context.WorldType!=EWorldType::Game || !context.World()) continue;
        if (auto* pc=Cast<AMapwarController>(context.World()->GetFirstPlayerController())) {
            ADD_LATENT_AUTOMATION_COMMAND(FReviewScanMarks(pc,this));
            return true;
        }
    }
    AddError(TEXT("A staged game is required"));
    return false;
}
#endif
