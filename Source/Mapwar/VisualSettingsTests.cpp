#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

class FReviewVisualSettings final : public IAutomationLatentCommand {
    AMapwarController& PC;
    FAutomationTestBase& Test;
    FString Folder;
    double Next=0;
    int Step=0;

    void SettingsClick(menu::Rect r) {
        PC.MouseSettings.input(menu::settingsStart,r.x+r.w*.5f,r.y+r.h*.5f,true,false,false,false,false,0);
    }
    void BindingClick(menu::Rect r) {PC.BindingMenuInput(r.x+r.w*.5f,r.y+r.h*.5f,true);}
    void Press(FKey key) {
        for (auto event:{IE_Pressed,IE_Released})
            PC.InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                key,event,FPlatformTime::Cycles64()));
    }
    void Screenshot(const TCHAR* name) {
        const bool noText=FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"));
        const auto file=FString(name)+(noText ? TEXT("NoText.png") : TEXT(".png"));
        FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/file,true,false);
    }
    void CheckScope(bool hold) {
        menu::MouseSettings loaded;loaded.load(Folder/TEXT("settings.ini"));
        Test.TestTrue(TEXT("Clicking the scope card updates and saves the selected input mode"),
            PC.MouseSettings.holdRifleScope==hold && loaded.holdRifleScope==hold && !PC.MouseSettings.saveFailed);
        bool toggleChecked=false,holdChecked=false;
        menu::Canvas ui{[](menu::Rect,menu::Ink){},[](float,float,float,const char*,menu::Ink){},-1,-1};
        ui.glyph=[&](menu::Rect area,menu::Glyph glyph,menu::Ink) {
            const float x=area.x+area.w*.5f,y=area.y+area.h*.5f;
            if (glyph!=menu::Glyph::Check) return;
            toggleChecked|=menu::rifleToggle.contains(x,y);
            holdChecked|=menu::rifleHold.contains(x,y);
        };
        ui.settings(PC.MouseSettings,PC.DisplaySettings,"",&PC.Bindings);
        Test.TestTrue(TEXT("Only the saved scope option is marked as selected"),toggleChecked!=hold && holdChecked==hold);
    }
    void CheckKeyboard() {
        const auto command=EPlayAction(PC.Bindings.Selected);
        const auto row=menu::bindingRow(PC.Bindings.Selected);
        bool selectedName=false,selectedKey=false,selectedArt=false,waiting=false;
        menu::Canvas ui{[](menu::Rect,menu::Ink){},[&](float x,float y,float,const char* value,menu::Ink) {
            if (!row.contains(x,y)) return;
            selectedName|=FCStringAnsi::Strcmp(value,PC.Bindings.ActionName(command))==0;
            selectedKey|=FCStringAnsi::Strcmp(value,PC.Bindings.Label(command))==0;
            waiting|=FCStringAnsi::Strcmp(value,"キーを押す")==0;
        },-1,-1};
        ui.glyph=[&](menu::Rect r,menu::Glyph icon,menu::Ink) {
            if (!row.contains(r.x+r.w*.5f,r.y+r.h*.5f)) return;
            selectedArt|=icon==menu::actionGlyph(command);
        };
        ui.weapon=[&](menu::Rect r,int slot,int) {
            if (row.contains(r.x+r.w*.5f,r.y+r.h*.5f) && command==FMapwarBindings::Weapon(slot)) selectedArt=true;
        };
        ui.bindings(PC.Bindings);
        Test.TestTrue(TEXT("The selected row names and pictures the action"),selectedName && selectedArt);
        Test.TestTrue(TEXT("The selected row shows its current binding or indicates that a new key is expected"),
            waiting==PC.Bindings.Listening && (waiting || selectedKey));
    }
    FMapwarBindings ReadBindings() const {FMapwarBindings saved;saved.Load(Folder/TEXT("KeyBindings.ini"));return saved;}
public:
    FReviewVisualSettings(AMapwarController& pc,FAutomationTestBase& test):PC(pc),Test(test) {}
    bool Update() override {
        if (FPlatformTime::Seconds()<Next || FScreenshotRequest::IsScreenshotRequested()) return false;
        Next=FPlatformTime::Seconds()+.18;
        constexpr auto move=EPlayAction::Forward,weapon=EPlayAction::Weapon4;
        switch (Step++) {
        case 0:
            Folder=FPaths::ProjectSavedDir()/TEXT("Automation")/FGuid::NewGuid().ToString();
            IFileManager::Get().MakeDirectory(*Folder,true);
            PC.Game.screen=district::Screen::Start;
            PC.MouseSettings.close();PC.Bindings.Close();
            PC.MouseSettings.load(Folder/TEXT("settings.ini"));PC.Bindings.Load(Folder/TEXT("KeyBindings.ini"));
            PC.Bindings.Selected=int(move);
            SettingsClick(menu::settingsStart);SettingsClick(menu::rifleToggle);
            Test.TestTrue(TEXT("Settings opens from its title control"),PC.MouseSettings.opened);
            CheckScope(false);break;
        case 1: Screenshot(TEXT("Settings-Toggle"));break;
        case 2: SettingsClick(menu::rifleHold);CheckScope(true);break;
        case 3: Screenshot(TEXT("Settings-Hold"));break;
        case 4:
            BindingClick(menu::openBindings);
            Test.TestTrue(TEXT("Keyboard control opens the action list"),PC.Bindings.Open && !PC.Bindings.Listening);
            CheckKeyboard();break;
        case 5: Screenshot(TEXT("Bindings-Move"));break;
        case 6:
            BindingClick(menu::bindingRow(int(move)));
            Test.TestTrue(TEXT("Selecting the movement row starts listening"),PC.Bindings.Listening);
            Press(EKeys::F9);
            Test.TestTrue(TEXT("Pressing F9 binds and saves it for the selected action"),
                !PC.Bindings.Listening && PC.Bindings.Key(move)==EKeys::F9 && ReadBindings().Key(move)==EKeys::F9);
            BindingClick(menu::bindingRow(int(weapon)));
            Test.TestTrue(TEXT("The rifle row selects that weapon and starts listening"),
                PC.Bindings.Selected==int(weapon) && PC.Bindings.Listening);
            CheckKeyboard();break;
        case 7: Screenshot(TEXT("Bindings-Listening"));break;
        case 8: {
            Press(EKeys::F9);
            const auto saved=ReadBindings();
            Test.TestTrue(TEXT("Pressing the occupied F9 while listening swaps both saved assignments"),
                !PC.Bindings.Listening && saved.Key(weapon)==EKeys::F9 && saved.Key(move)==EKeys::Four);
            CheckKeyboard();break;
        }
        case 9: Screenshot(TEXT("Bindings-Weapon"));break;
        case 10: {
            BindingClick(menu::clearBinding);
            const auto saved=ReadBindings();
            Test.TestTrue(TEXT("The trash control clears only the selected action and persists the change"),
                !PC.Bindings.Key(weapon).IsValid() && !saved.Key(weapon).IsValid() && saved.Key(move)==EKeys::Four);
            BindingClick(menu::backBindings);
            Test.TestTrue(TEXT("Back closes the action list and retains its parent settings"),!PC.Bindings.Open && PC.MouseSettings.opened);
            SettingsClick(menu::closeSettings);
            Test.TestFalse(TEXT("Back from settings closes the overlay"),PC.MouseSettings.opened);
            PC.ApplyProfile();
            return true;
        }
        }
        return false;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarSettingsCapture,"Mapwar.Visual.Settings",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarSettingsCapture::RunTest(const FString&) {
    FString isolated;
    if (!FParse::Value(FCommandLine::Get(),TEXT("UserDir="),isolated)) {
        AddError(TEXT("Settings review requires an isolated user directory"));return false;
    }
    for (const auto& world:GEngine->GetWorldContexts()) if (world.WorldType==EWorldType::Game && world.World())
        if (auto* pc=Cast<AMapwarController>(world.World()->GetFirstPlayerController())) {
            ADD_LATENT_AUTOMATION_COMMAND(FReviewVisualSettings(*pc,*this));return true;
        }
    return false;
}
#endif
