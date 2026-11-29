#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

// Run a custom district with -MapwarIndoorProbe=<file>. Three local metre positions
// (X=... Y=... Z=...) describe the exterior approach, the surveyed floor inside,
// and a point on the opposite side of an adjacent solid wall.
class FWalkMapwarInterior : public IAutomationLatentCommand {
public:
    FWalkMapwarInterior(AMapwarController* PC, FAutomationTestBase* Test, const TArray<FVector>& Probe)
        : Controller(PC), Checks(Test), Points(Probe) {}

    bool Update() override {
        auto* PC=Controller.Get();
        if (!PC) { Checks->AddError(TEXT("Missing the walking controller")); return true; }
        auto& G=PC->Game;
        const double Now=FPlatformTime::Seconds();
        auto forward=[&](EInputEvent Event) {
            PC->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                PC->Bindings.Key(EPlayAction::Forward),Event,FPlatformTime::Cycles64()));
        };
        const auto face=[&](const FVector& Target) {
            G.yaw=float(FMath::Atan2(Target.Y-G.player.y,Target.X-G.player.x)); G.pitch=0;
        };
        const FVector Feet(G.player.x,G.player.y,G.player.z-district::eyeHeight(G.crouch));
        if (Stage==0) {
            G.mode=district::Mode::Explore;
            G.start(float(Points[0].X),float(Points[0].Y));
            G.player={float(Points[0].X),float(Points[0].Y),float(Points[0].Z)+district::eyeHeight(0)};
            Stage=1;
            return false;
        }
        if (Stage==1) {
            face(Points[1]);
            forward(IE_Pressed);
            Deadline=Now+3.+FVector::Dist2D(Points[0],Points[1])/3.;
            Stage=2;
        } else if (Stage==2) {
            if (FVector::Dist2D(Feet,Points[1])<.32) {
                forward(IE_Released);
                Deadline=Now+.65;
                Stage=3;
            } else if (Now>Deadline) {
                forward(IE_Released);
                Checks->AddError(FString::Printf(TEXT("Could not walk from outdoors to the indoor floor: %.2f m short, feet %.2f m"),
                    FVector::Dist2D(Feet,Points[1]),Feet.Z));
                return true;
            }
        } else if (Stage==3 && Now>Deadline) {
            if (!Checks->TestTrue(TEXT("The player stands on the surveyed indoor floor"),
                    FMath::Abs(Feet.Z-Points[1].Z)<.18 && !G.airborne)) return true;
            if (FParse::Param(FCommandLine::Get(),TEXT("MapwarScreenshots")))
                FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/TEXT("IndoorWalk.png"),true,false);
            Deadline=Now+.3;
            Stage=4;
        } else if (Stage==4 && Now>Deadline) {
            face(Points[2]);
            forward(IE_Pressed);
            Deadline=Now+1.5+FVector::Dist2D(Feet,Points[2])/3.;
            Stage=5;
        } else if (Stage==5) {
            const FVector Path=Points[2]-Points[1];
            const double Along=((Feet.X-Points[1].X)*Path.X+(Feet.Y-Points[1].Y)*Path.Y)/Path.Size2D();
            if (Along>=Path.Size2D()-.12 || Now>Deadline) {
                forward(IE_Released);
                Checks->TestTrue(TEXT("An adjacent wall arrests normal forward movement"),Along<Path.Size2D()-.25);
                Checks->TestTrue(TEXT("The floor still supports the player at the wall"),!G.airborne);
                return true;
            }
        }
        return false;
    }

private:
    TWeakObjectPtr<AMapwarController> Controller;
    FAutomationTestBase* Checks;
    TArray<FVector> Points;
    double Deadline=0;
    int32 Stage=0;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarLiveIndoorWalkTest, "Mapwar.Live.IndoorWalk",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMapwarLiveIndoorWalkTest::RunTest(const FString&) {
    FString Filename;
    if (!FParse::Value(FCommandLine::Get(),TEXT("MapwarIndoorProbe="),Filename)) {
        AddInfo(TEXT("Use -MapwarDistrict and -MapwarIndoorProbe to walk a surveyed interior."));
        return true;
    }
    TArray<FString> Lines;
    TArray<FVector> Points;
    if (FFileHelper::LoadFileToStringArray(Lines,*Filename)) {
        for (const auto& Line:Lines) {
            FVector Point;
            if (!Point.InitFromString(Line) || Point.ContainsNaN()) break;
            Points.Add(Point);
        }
    }
    if (!TestTrue(TEXT("Probe has distinct start, indoor floor, and wall positions"),Points.Num()==3 &&
        FVector::Dist2D(Points[0],Points[1])>1. && FVector::Dist2D(Points[1],Points[2])>.6)) return false;
    for (const auto& Context:GEngine->GetWorldContexts()) {
        auto* World=Context.World();
        auto* PC=World ? Cast<AMapwarController>(World->GetFirstPlayerController()) : nullptr;
        if (!PC || !PC->IsLocalController()) continue;
        if (!TestTrue(TEXT("The selected district loaded"),PC->LoadError.IsEmpty() && !PC->DistrictFolder.IsEmpty())) return false;
        ADD_LATENT_AUTOMATION_COMMAND(FWalkMapwarInterior(PC,this,Points));
        return true;
    }
    AddError(TEXT("Missing game world"));
    return false;
}

// Exercise the actual walk-on trigger and desk collision in an imported district.
class FWalkMapwarJumpPad final : public IAutomationLatentCommand {
public:
    FWalkMapwarJumpPad(AMapwarController* InPC,FAutomationTestBase* InTest,bool FromMenu)
        : PC(InPC),Test(InTest),FromLobby(FromMenu),Stage(FromMenu ? -4 : 0) {}
    bool Update() override {
        if (!PC.IsValid()) { Test->AddError(TEXT("Missing game controller")); return true; }
        auto& game=PC->Game;
        if (Stage<0) {
            if (Stage==-4) Tap(EKeys::Enter);
            if (Stage==-3) Tap(EKeys::M);
            if (Stage==-2) {
                if (!Test->TestTrue(TEXT("Solo departure picker opened"),PC->LobbyPanel==menu::LobbyPanel::Location)) return true;
                Tap(EKeys::G);
            }
            if (Stage==-1) {
                if (!Test->TestTrue(TEXT("Picker installed the bundled scan"),game.mapKind==district::MapKind::ScanRoom &&
                        PC->LobbyPanel==menu::LobbyPanel::None && PC->DistrictChart && PC->LoadError.IsEmpty())) return true;
                game.mode=district::Mode::Explore;
                Tap(EKeys::Enter);
            }
            ++Stage;
            return false;
        }
        if (game.jumpPads.empty()) { Test->AddError(TEXT("The selected district has no jump pad")); return true; }
        const auto& pad=game.jumpPads.front();
        const double now=FPlatformTime::Seconds();
        const float feet=game.player.z-district::eyeHeight(game.crouch);
        if (now>Deadline) { Forward(IE_Released); Test->AddError(TEXT("Timed out walking to or landing from the pad")); return true; }
        switch (Stage) {
        case 0: {
            if (FromLobby) {
                if (!Test->TestTrue(TEXT("Started at the normal room entrance"),game.screen==district::Screen::Play &&
                        std::hypot(game.player.x-game.mapStart.x,game.player.y-game.mapStart.y)<2)) return true;
                Next=now+.6; ++Stage; break;
            }
            game.mode=district::Mode::Explore;
            game.start(pad.center.x,pad.center.y);
            game.yaw=std::atan2(pad.landing.y-pad.center.y,pad.landing.x-pad.center.x);
            const float approach=pad.radius+1.7f;
            const float x=pad.center.x-std::cos(game.yaw)*approach, y=pad.center.y-std::sin(game.yaw)*approach;
            game.player={x,y,game.floorZ(x,y)+district::eyeHeight(0)};
            Next=now+.6; ++Stage; break;
        }
        case 1:
            if (now<Next) break;
            Capture(TEXT("JumpPad-Floor.png"));
            Forward(IE_Pressed); ++Stage; break;
        case 2:
            if (game.airborne && feet>pad.center.z+.45f) { Forward(IE_Released); ++Stage; }
            break;
        case 3:
            if (game.airborne) break;
            Test->TestTrue(TEXT("Landed on the designated surface"),std::abs(feet-pad.landing.z)<.4f &&
                std::hypot(game.player.x-pad.landing.x,game.player.y-pad.landing.y)<1.5f);
            game.yaw+=district::pi; game.pitch=-.18f;
            Next=now+.5; ++Stage; break;
        case 4:
            if (now<Next) break;
            Test->TestTrue(TEXT("The tabletop continues to support the player"),
                !game.airborne && std::abs(feet-pad.landing.z)<.4f);
            Capture(TEXT("JumpPad-Landing.png"));
            Next=now+.35; ++Stage; break;
        default: return now>=Next;
        }
        return false;
    }
private:
    void Key(FKey key,EInputEvent event) {
        PC->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
            key,event,FPlatformTime::Cycles64()));
    }
    void Tap(FKey key) { Key(key,IE_Pressed); Key(key,IE_Released); }
    void Forward(EInputEvent event) { Key(PC->Bindings.Key(EPlayAction::Forward),event); }
    void Capture(const TCHAR* Name) {
        if (FParse::Param(FCommandLine::Get(),TEXT("MapwarScreenshots")))
            FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/Name,true,false);
    }
    TWeakObjectPtr<AMapwarController> PC;
    FAutomationTestBase* Test;
    bool FromLobby;
    int Stage;
    double Next=0,Deadline=FPlatformTime::Seconds()+12.;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarLiveJumpPadTest,"Mapwar.Live.JumpPad",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarLiveJumpPadTest::RunTest(const FString&) {
    FString folder;
    const bool custom=FParse::Value(FCommandLine::Get(),TEXT("MapwarDistrict="),folder);
    for (const auto& context:GEngine->GetWorldContexts()) {
        auto* world=context.World();
        auto* pc=world ? Cast<AMapwarController>(world->GetFirstPlayerController()) : nullptr;
        if (!pc || !pc->IsLocalController()) continue;
        if (custom && !TestTrue(TEXT("Loaded the requested district"),pc->LoadError.IsEmpty() &&
            FPaths::IsSamePath(pc->DistrictFolder,folder))) return false;
        ADD_LATENT_AUTOMATION_COMMAND(FWalkMapwarJumpPad(pc,this,!custom));
        return true;
    }
    AddError(TEXT("Missing game world")); return false;
}
#endif
