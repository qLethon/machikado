#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "UnrealClient.h"

namespace {
bool WalkLevel(district::Round& game,float x,float y) {
    // Keep the same input, movement and collision as a runner holding forward.
    game.yaw=std::atan2(y-game.player.y,x-game.player.x);
    for (int i=0;i<720;++i) {
        if (std::hypot(x-game.player.x,y-game.player.y)<.08f)
            return !game.airborne && FMath::IsNearlyEqual(game.player.z,district::eyeHeight(0),.05f);
        game.move(game,1.f/120,1,0,true);
    }
    return false;
}

void CheckFactoryGeometry(const district::Round& game,FAutomationTestBase& test) {
    FBox2D bounds(ForceInit);
    for (const auto& face:game.floor.faces)
        for (auto p:{face.a,face.b,face.c}) bounds+=FVector2D(p.x,p.y);
    test.TestTrue(TEXT("The actual yard floor is 96 by 64 game metres"),
        bounds.bIsValid && bounds.GetSize().Equals(FVector2D(96,64),.01));
    bool mirror=true;
    for (int y=0;y<game.gridWidth;++y) for (int x=0;x<game.gridWidth;++x) {
        const int row=y*game.gridWidth;
        mirror&=game.nav[row+x]==game.nav[row+game.gridWidth-1-x];
    }
    test.TestTrue(TEXT("Every walkable cell has a mirrored counterpart"),mirror);
    const auto scanner=game.scannerSpot();
    const district::Point eye{scanner.x,scanner.y,scanner.z+district::eyeHeight(0)};
    test.TestTrue(TEXT("The centre scanner is on a platform with standing headroom"),
        scanner.x==0 && scanner.y==0 && FMath::IsNearlyEqual(scanner.z,4.80f) &&
        game.bodyFits(scanner.x,scanner.y,scanner.z,district::standingHeight));
    for (int side:{-1,1}) {
        for (int x:{35,39}) for (int y:{1,5,-3,9,-7}) {
            const auto id=game.index(float(side*x),float(y));
            test.TestTrue(TEXT("Each team seat has a standing body clearance and navigation cell"),
                id>=0 && game.nav[id]==2 && game.bodyFits(float(side*x),float(y),0,district::standingHeight));
            test.TestFalse(TEXT("The scanner platform has no direct sight to a respawn seat"),
                game.clear(eye,{float(side*x),float(y),district::eyeHeight(0)}));
        }
        const district::Point lookout{side*5.35f,3.45f,eye.z};
        test.TestTrue(TEXT("The deck overlooks open approaches on both sides"),
            game.clear(lookout,{side*21.f,3.60f,district::eyeHeight(0)}) &&
            game.clear(lookout,{side*28.f,1,district::eyeHeight(0)}) &&
            game.clear(lookout,{side*22.f,-5,district::eyeHeight(0)}));
        for (int door:{-1,1})
            test.TestFalse(TEXT("The offset entrance hides a returning runner from the upper deck"),
                game.clear(lookout,{side*37.f,door*13.35f,district::eyeHeight(0)}));
        test.TestFalse(TEXT("Each coloured freight container has a solid face"),
            game.clear({side*16.f,-12,1},{side*16.f,-6,1}));
        for (float y:{8.01f,23.04f})
            test.TestFalse(TEXT("The triangular gable closes the ends of the sawtooth roof"),
                game.clear({side*16.6f,y-.35f,7.65f},{side*16.6f,y+.35f,7.65f}));
        district::Runner visitor;
        visitor.player={side*16.2f,5.68f,.18f+district::eyeHeight(0)};
        visitor.yaw=district::pi*.5f;
        for (int i=0;i<260 && visitor.player.y<15.15f;++i)
            visitor.move(game,1.f/60,1,0,false);
        test.TestTrue(FString::Printf(TEXT("The %s staircase can be climbed normally (y %.2f, feet %.2f)"),
            side<0 ? TEXT("west") : TEXT("east"),visitor.player.y,visitor.player.z-district::eyeHeight(0)),
            visitor.player.y>=15.15f && FMath::IsNearlyEqual(visitor.player.z-district::eyeHeight(0),3.06f,.04f));
    }
    test.TestTrue(TEXT("A second route passes underneath the service gallery"),
        game.clear({0,11.8f,1},{0,19,1}) && game.bodyFits(0,15.3f,0,district::standingHeight));
}
}

class FCheckSabotageFactory final : public IAutomationLatentCommand {
public:
    FCheckSabotageFactory(AMapwarController* pc,FAutomationTestBase* test)
        : PC(pc),Test(test),OriginalFolder(pc->DistrictFolder),OriginalMode(pc->Game.mode),OriginalChase(pc->ChaseView) {}

    bool Update() override {
        if (FPlatformTime::Seconds()<Next || FScreenshotRequest::IsScreenshotRequested()) return false;
        Next=FPlatformTime::Seconds()+.18;
        using namespace district;
        auto& game=PC->Game;
        switch (Stage++) {
        case 0:
            if (!Test->TestTrue(TEXT("Start a fresh solo session"),game.screen==Screen::Start)) return true;
            Tap(EKeys::Enter);
            break;
        case 1:
            if (!Test->TestTrue(TEXT("Solo opens the lobby"),game.screen==Screen::Map)) return true;
            Click(menu::changeLocation);
            Click(menu::factoryLocation);
            break;
        case 2:
            if (!Test->TestTrue(TEXT("The location button loads the separate factory and its charts"),
                game.mapKind==MapKind::Factory && PC->DistrictChart && game.gridWidth==60)) return true;
            Click(menu::changeLocation);
            break;
        case 3:
            Capture(TEXT("Factory-Location"));
            break;
        case 4:
            Click(menu::factoryLocation);
            if (!Test->TestTrue(TEXT("The second click returns to the city"),game.mapKind==MapKind::City)) return true;
            Click(menu::changeRules);
            Click(menu::modeButton(Mode::Sabotage));
            break;
        case 5:
            Test->TestTrue(TEXT("The rule card selects Sabotage"),PC->PendingMode==Mode::Sabotage);
            Capture(TEXT("Factory-Rules"));
            break;
        case 6:
            Click(menu::applyRules);
            if (!Test->TestTrue(TEXT("Applying Sabotage automatically installs its own arena"),
                game.mode==Mode::Sabotage && game.mapKind==MapKind::Factory && PC->LobbyPanel==menu::LobbyPanel::None)) return true;
            CheckFactoryGeometry(game,*Test);
            break;
        case 7:
            Tap(EKeys::Enter);
            break;
        case 8:
            if (!Test->TestTrue(TEXT("Start enters a two-team round at the west gate"),
                game.screen==Screen::Play && game.mode==Mode::Sabotage && game.sabotage.round==1 &&
                game.soloBotCount()==1 && game.player.x<0 && game.bots[0].player.x>0)) return true;
            Capture(TEXT("Factory-Spawn"));
            break;
        case 9:
            // A standing player on the crate stack can see both halls and the mould press.
            game.player={-25,-16,5.41f+eyeHeight(0)};
            game.face({0,11,5.8f});
            PC->ChaseView=false;
            PC->UpdateCamera();
            Next=FPlatformTime::Seconds()+.48;
            break;
        case 10:
            Capture(TEXT("Factory-Yard"));
            break;
        case 11: {
            // Set up a close, unobstructed final hit. The ordinary trigger, hit test,
            // scoring, sound and HUD updates all run in the next controller tick.
            auto& opponent=game.bots[0];
            game.player={1,-2,eyeHeight(0)};
            opponent.player={1,1,eyeHeight(0)};
            opponent.health=1;
            opponent.protection=0;
            game.nextBotShot[0]=game.elapsed+10;
            game.equip(Weapon::MachineGun);
            game.drawRemaining=game.fireCooldown=0;
            game.face({1,1,eyeHeight(0)-.35f});
            PC->UpdateCamera();
            Tap(EKeys::LeftMouseButton);
            break;
        }
        case 12:
            Test->TestTrue(TEXT("A real trigger press eliminated the last rival and won the round"),
                game.shots>0 && game.hits>0 && game.bots[0].health==0 && game.sabotage.wins[0]==1 && game.sabotage.winner==0);
            Capture(TEXT("Factory-RoundWin"));
            RoundDeadline=FPlatformTime::Seconds()+SabotageMatch::intermissionSeconds+9;
            break;
        case 13:
            if (game.sabotage.round<2 && FPlatformTime::Seconds()<RoundDeadline) { --Stage; break; }
            if (!Test->TestTrue(TEXT("The next factory round opens with its scanner pending"),
                game.sabotage.round==2 && game.sabotage.scanner==SabotageMatch::scannerPending)) return true;
            game.seconds=SabotageMatch::scannerSeconds+.05f;
            game.nextBotShot[0]=game.elapsed+35;
            game.player={4.9f,2.7f,4.8f+eyeHeight(0)};
            game.face({0,0,5.37f});
            PC->UpdateCamera();
            Next=FPlatformTime::Seconds()+.55;
            break;
        case 14:
            Test->TestTrue(TEXT("The objective is visible on the real platform"),
                game.scannerOnFloor() && PC->ScannerProp && PC->ScannerProp->IsVisible());
            Capture(TEXT("Factory-ScannerDeck"));
            break;
        case 15: {
            auto& rival=game.bots[0];
            const auto scanner=game.scannerSpot();
            rival.player={scanner.x,scanner.y,scanner.z+eyeHeight(0)};
            game.player={-27,-13.65f,eyeHeight(0)};
            game.equip(Weapon::Spade);
            game.face({-37,-13.65f,eyeHeight(0)});
            PC->UpdateCamera();
            break;
        }
        case 16: {
            if (!Test->TestTrue(TEXT("Blue took the scanner and can track the red player"),
                game.scannerShowsEnemies(1) && !game.scannerShowsEnemies(0))) return true;
            if (!Test->TestTrue(TEXT("A scanned runner retreats through the screened south door"),
                WalkLevel(game,-37,-13.65f) && WalkLevel(game,-37,3) && WalkLevel(game,-40,3))) return true;
            const auto scanner=game.scannerSpot();
            Test->TestFalse(TEXT("The red base wall protects the scanned runner from the centre"),
                game.clear({scanner.x,scanner.y,scanner.z+eyeHeight(0)},game.player));
            game.face({-34,-5.5f,1.85f});
            PC->UpdateCamera();
            Next=FPlatformTime::Seconds()+.45;
            break;
        }
        case 17:
            Capture(TEXT("Factory-RedBase"));
            break;
        case 18:
            Test->TestTrue(TEXT("Red can rejoin the yard through the opposite door with enemy radar still on"),
                WalkLevel(game,-37,3) && WalkLevel(game,-37,13.65f) &&
                WalkLevel(game,-27,13.65f) && game.scannerShowsEnemies(1));
            game.face({0,0,5.70f});
            PC->UpdateCamera();
            Next=FPlatformTime::Seconds()+.45;
            break;
        case 19:
            Capture(TEXT("Factory-ReturnRoute"));
            break;
        case 20:
            game.player={40,3,eyeHeight(0)};
            game.face({34,-5.5f,1.85f});
            PC->UpdateCamera();
            Next=FPlatformTime::Seconds()+.45;
            break;
        case 21:
            Capture(TEXT("Factory-BlueBase"));
            break;
        default:
            PC->ChaseView=OriginalChase;
            Test->TestTrue(TEXT("Leave the session with the original district installed"),PC->InstallDistrict(OriginalFolder));
            game.mode=OriginalMode;
            game.screen=Screen::Start;
            PC->SwitchInput();
            return true;
        }
        return false;
    }

private:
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
    double Next=0,RoundDeadline=0;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarSabotageFactoryTest,"Mapwar.Live.SabotageFactory",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarSabotageFactoryTest::RunTest(const FString&) {
    for (const auto& ctx:GEngine->GetWorldContexts()) if (ctx.WorldType==EWorldType::Game && ctx.World()) {
        auto* pc=Cast<AMapwarController>(ctx.World()->GetFirstPlayerController());
        if (pc && pc->IsLocalController()) {
            ADD_LATENT_AUTOMATION_COMMAND(FCheckSabotageFactory(pc,this));
            return true;
        }
    }
    AddError(TEXT("The factory walkthrough requires a local game controller"));
    return false;
}
#endif
