#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace {
using Action=EPlayAction;
class FExerciseBindings final : public IAutomationLatentCommand {
public:
    FExerciseBindings(AMapwarController* InPC,FAutomationTestBase* InTest)
        : PC(InPC),Test(InTest),Original(InPC->Bindings) {}
    bool Update() override {
        if (FPlatformTime::Seconds()<Due) return false;
        Due=FPlatformTime::Seconds()+.12;
        auto& B=PC->Bindings;
        auto& Game=PC->Game;
        switch (Step++) {
        case 0:
            File=FPaths::ProjectSavedDir()/TEXT("Automation")/(FGuid::NewGuid().ToString()+TEXT(".ini"));
            File=FPaths::ConvertRelativePathToFull(File);
            IFileManager::Get().MakeDirectory(*FPaths::GetPath(File),true);
            Test->TestTrue(TEXT("Created a layout from before the previous-weapon action"),
                FFileHelper::SaveStringToFile(TEXT("[Gameplay]\nReload=H\n"),*File));
            B.Load(File);
            Test->TestTrue(TEXT("Older layouts retain their bindings and leave previous weapon empty"),
                B.Key(Action::Reload)==EKeys::H && !B.Key(Action::PreviousWeapon).IsValid());
            Game.screen=district::Screen::Map;
            PC->MouseSettings.close(); B.Close();
            Tap(EKeys::O); break;
        case 1:
            Test->TestTrue(TEXT("Settings opens from map"),PC->MouseSettings.opened);
            Tap(EKeys::K); break;
        case 2:
            Test->TestTrue(TEXT("Binding page opens"),B.Open);
            Tap(EKeys::Enter); break;
        case 3:
            Test->TestTrue(TEXT("Selection listens for the next press"),B.Listening);
            Tap(EKeys::Up); break;
        case 4:
            Test->TestTrue(TEXT("Captured arrow rebinds forward"),!B.Listening && B.Key(Action::Forward)==EKeys::Up);
            Tap(EKeys::Right); break;
        case 5:
            Test->TestEqual(TEXT("Navigate to attack column"),B.Selected,int(Action::Fire));
            Tap(EKeys::Enter); break;
        case 6: Tap(EKeys::ThumbMouseButton); break;
        case 7:
            Test->TestTrue(TEXT("Mouse side button captured"),B.Key(Action::Fire)==EKeys::ThumbMouseButton);
            Tap(EKeys::Enter); break;
        case 8: Tap(EKeys::Escape); break;
        case 9: {
            Test->TestTrue(TEXT("Escape cancels capture without closing the menu"),B.Open && !B.Listening);
            FMapwarBindings Reloaded;
            Reloaded.Load(File);
            Test->TestTrue(TEXT("New instance loads both edited assignments"),Reloaded.Key(Action::Forward)==EKeys::Up &&
                           Reloaded.Key(Action::Fire)==EKeys::ThumbMouseButton);
            FScreenshotRequest::RequestScreenshot(FPaths::Combine(FPaths::ScreenShotDir(),TEXT("KeyBindings.png")),true,false);
            break;
        }
        case 10: Tap(EKeys::Escape); break;
        case 11: Tap(EKeys::Escape); break;
        case 12: Tap(EKeys::Enter); break;
        case 13:
            Test->TestTrue(TEXT("Started solo game"),Game.screen==district::Screen::Play);
            Shots=Game.shots;
            Key(EKeys::Up,IE_Pressed); Key(EKeys::ThumbMouseButton,IE_Pressed); break;
        case 14:
            Test->TestTrue(TEXT("Held rebound attack fires in solo game"),Game.shots>Shots);
            Test->TestTrue(TEXT("Rebound forward drives movement input"),B.Down(*PC,Action::Forward));
            Key(EKeys::Up,IE_Released); Key(EKeys::ThumbMouseButton,IE_Released);
            Facing=Game.yaw;
            Key(EKeys::MiddleMouseButton,IE_Pressed); break;
        case 15:
            Test->TestTrue(TEXT("Holding the wheel looks behind the runner"),CameraAlignment()<-.98f);
            Test->TestEqual(TEXT("Looking back preserves gameplay heading"),Game.yaw,Facing);
            Key(EKeys::MiddleMouseButton,IE_Released); break;
        case 16:
            Test->TestTrue(TEXT("Releasing the wheel restores the forward view"),CameraAlignment()>.98f);
            Tap(EKeys::V); break;
        case 17:
            Key(EKeys::MiddleMouseButton,IE_Pressed); break;
        case 18:
            Test->TestTrue(TEXT("Look back also works in the other camera mode"),CameraAlignment()<-.98f);
            Key(EKeys::MiddleMouseButton,IE_Released); break;
        case 19:
            Test->TestTrue(TEXT("Release restores the other camera mode"),CameraAlignment()>.98f);
            Tap(EKeys::V); break;
        case 20: Tap(EKeys::Escape); break;
        case 21: Tap(EKeys::O); break;
        case 22: Tap(EKeys::K); break;
        case 23:
            Test->TestTrue(TEXT("Binding page opens in pause menu"),B.Open && Game.screen==district::Screen::Pause);
            Tap(EKeys::R); break;
        case 24: {
            FMapwarBindings Reloaded;
            Reloaded.Load(File);
            Test->TestTrue(TEXT("Reset restores and saves defaults"),Reloaded.Key(Action::Forward)==EKeys::W &&
                           Reloaded.Key(Action::Fire)==EKeys::LeftMouseButton && Reloaded.Key(Action::ExploreFlight)==EKeys::F &&
                           !Reloaded.Key(Action::PreviousWeapon).IsValid());
            B.Assign(Action::PreviousWeapon,EKeys::Three);
            Reloaded.Load(File);
            Test->TestTrue(TEXT("Taking an occupied key persists the swap with an empty binding"),
                Reloaded.Key(Action::PreviousWeapon)==EKeys::Three && !Reloaded.Key(Action::Weapon3).IsValid());
            B.Clear(Action::PreviousWeapon);
            B.Assign(Action::Weapon3,EKeys::Three);
            B.Assign(Action::PreviousWeapon,EKeys::ThumbMouseButton2);
            Reloaded.Load(File);
            Test->TestTrue(TEXT("Custom previous weapon binding survives reload"),
                Reloaded.Key(Action::PreviousWeapon)==EKeys::ThumbMouseButton2);
            B.Close(); PC->MouseSettings.close(); Game.screen=district::Screen::Play;
            B.Assign(Action::ExploreFlight,EKeys::G);
            Tap(EKeys::G); break;
        }
        case 25:
            Test->TestFalse(TEXT("Flight binding is inactive during a match"),Game.flying);
            Game.mode=district::Mode::Explore; Game.start(Game.mapStart.x,Game.mapStart.y);
            Tap(EKeys::ThumbMouseButton2);
            Height=Game.player.z;
            Shots=Game.shots;
            Key(EKeys::LeftMouseButton,IE_Pressed);
            Tap(EKeys::F); break;
        case 26:
            Test->TestTrue(TEXT("A fresh round has no previous weapon to draw"),
                !Game.previousWeapon && Game.weapon==district::Weapon::MachineGun);
            Test->TestFalse(TEXT("Previous flight key stays unbound"),Game.flying);
            Test->TestTrue(TEXT("The normal fire binding works while exploring on foot"),Game.shots>Shots);
            Shots=Game.shots;
            Tap(EKeys::G); Key(EKeys::SpaceBar,IE_Pressed); break;
        case 27:
            Test->TestTrue(TEXT("Rebound toggle and held jump raise the explorer"),Game.flying && Game.player.z>Height);
            Test->TestTrue(TEXT("Held fire continues during flight"),Game.shots>Shots);
            Key(EKeys::LeftMouseButton,IE_Released);
            Tap(EKeys::Four);
            Height=Game.player.z;
            Key(EKeys::SpaceBar,IE_Released); Key(EKeys::LeftControl,IE_Pressed); break;
        case 28:
            Test->TestTrue(TEXT("Number keys switch weapons during flight"),Game.weapon==district::Weapon::Rifle);
            Test->TestTrue(TEXT("Held crouch lowers the explorer"),Game.flying && Game.player.z<Height);
            Key(EKeys::LeftControl,IE_Released); Tap(EKeys::G); break;
        case 29:
            Test->TestFalse(TEXT("Second toggle restores walking"),Game.flying);
            Tap(EKeys::Two);break;
        case 30:
            Game.advanceFireCooldown(1.f);
            Shots=Game.shots;
            Tap(EKeys::LeftMouseButton);break;
        case 31:
            Test->TestTrue(TEXT("Primary fire consumes a machine-gun round"),Game.shots==Shots+1 && Game.ammo[1].loaded<35);
            Tap(EKeys::R);break;
        case 32:
            Test->TestTrue(TEXT("R starts a partial magazine reload during play"),Game.ammo[1].reloading>0);
            Tap(EKeys::One);break;
        case 33:
            Game.advanceFireCooldown(1.f);Shots=Game.shots;
            Tap(EKeys::LeftMouseButton);break;
        case 34:
            Test->TestTrue(TEXT("Left click triggers the one-handed attack"),Game.shots==Shots+1 && !Game.heavySwing);
            Game.advanceFireCooldown(1.f);
            Tap(EKeys::RightMouseButton);break;
        case 35:
            Test->TestTrue(TEXT("Right click triggers the two-handed attack"),Game.shots==Shots+2 && Game.heavySwing);
            Tap(EKeys::One); break;
        case 36:
            Tap(EKeys::ThumbMouseButton2); break;
        case 37:
            Test->TestTrue(TEXT("The bound button recalls the last different slot"),Game.weapon==district::Weapon::MachineGun);
            Tap(EKeys::ThumbMouseButton2); break;
        case 38:
            Test->TestTrue(TEXT("Tapping again returns to the other weapon even during its draw"),Game.weapon==district::Weapon::Spade);
            if (!FParse::Param(FCommandLine::Get(),TEXT("MapwarScreenshots"))) return Finish();
            B.Reset();
            Height=Game.player.z; Game.pitch=-.48f; Game.yaw=1.2f;
            Tap(EKeys::F); Key(EKeys::LeftShift,IE_Pressed); Key(EKeys::SpaceBar,IE_Pressed);
            CaptureDeadline=FPlatformTime::Seconds()+8;
            break;
        case 39:
            if (Game.player.z<Height+60 && FPlatformTime::Seconds()<CaptureDeadline) { --Step; break; }
            Test->TestTrue(TEXT("Flying with the default controls reaches the skyline"),Game.flying && Game.player.z>=Height+60);
            Key(EKeys::LeftShift,IE_Released); Key(EKeys::SpaceBar,IE_Released);
            FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/TEXT("ExploreFlight.png"),true,false);
            break;
        case 40: Tap(EKeys::F); break;
        default: return Finish();
        }
        return false;
    }
private:
    bool Finish() {
        PC->Game.mode=district::Mode::FreeForAll; PC->Game.screen=district::Screen::Map; PC->Bindings=Original;
        IFileManager::Get().Delete(*File);
        return true;
    }
    float CameraAlignment() const {
        const FVector FacingDirection(std::cos(Facing),-std::sin(Facing),0);
        return FVector::DotProduct(PC->GetViewTarget()->GetActorForwardVector().GetSafeNormal2D(),FacingDirection);
    }
    void Key(FKey K,EInputEvent Event) {
        PC->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
            K,Event,FPlatformTime::Cycles64()));
    }
    void Tap(FKey K) { Key(K,IE_Pressed); Key(K,IE_Released); }
    AMapwarController* PC;
    FAutomationTestBase* Test;
    FMapwarBindings Original;
    FString File;
    double Due=0,CaptureDeadline=0;
    float Facing=0,Height=0;
    int Step=0,Shots=0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarKeyboardTest,"Mapwar.Gameplay.KeyBindings",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarKeyboardTest::RunTest(const FString&) {
    FMapwarBindings B;
    TestTrue(TEXT("Occupied key exchanges both actions"),B.Assign(Action::Jump,EKeys::W) &&
             B.Key(Action::Forward)==EKeys::SpaceBar && B.Key(Action::Jump)==EKeys::W);
    TestFalse(TEXT("Escape remains available for menus"),B.Assign(Action::Jump,EKeys::Escape));
    TestTrue(TEXT("Look back defaults to the middle button"),B.Key(Action::LookBack)==EKeys::MiddleMouseButton);
    TestFalse(TEXT("Look back requires a holdable key"),B.Assign(Action::LookBack,EKeys::MouseScrollDown));
    TestTrue(TEXT("Wheel can select a weapon"),B.Assign(Action::Weapon7,EKeys::MouseScrollUp));
    TestFalse(TEXT("A wheel cannot replace a held movement through a swap"),B.Assign(Action::Weapon7,EKeys::SpaceBar));
    TestTrue(TEXT("Rejected swap preserves both keys"),B.Key(Action::Weapon7)==EKeys::MouseScrollUp &&
             B.Key(Action::Forward)==EKeys::SpaceBar);
    for (const auto& Context : GEngine->GetWorldContexts()) if (Context.WorldType==EWorldType::Game && Context.World()) {
        auto* PC=Cast<AMapwarController>(Context.World()->GetFirstPlayerController());
        if (PC && PC->LoadError.IsEmpty()) {
            ADD_LATENT_AUTOMATION_COMMAND(FExerciseBindings(PC,this));
            return true;
        }
    }
    AddError(TEXT("Game controller unavailable"));
    return false;
}
#endif
