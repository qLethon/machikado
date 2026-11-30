#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

class FReviewVisualSettings final : public IAutomationLatentCommand {
    using Option=menu::GraphicsOption;
    using Quality=menu::GraphicsQuality;
    using Choices=std::array<Quality,int(Option::Count)>;
    AMapwarController& PC;
    FAutomationTestBase& Test;
    FString Folder;
    FString UserSettingsFile;
    double Next=0;
    int Step=0;
    Choices OriginalChoices{};
    const Choices Mixed{Quality::Low,Quality::High,Quality::Low,Quality::Low};
    bool OriginalVsync=false;
    float OriginalFrameLimit=0,OriginalRuntimeLimit=0;
    FIntPoint OriginalResolution{},NewResolution{};
    int ResolutionDirection=0;
    double ResizeDeadline=0;

    void SettingsClick(menu::Rect r) {
        PC.MouseSettings.input(menu::settingsStart,r.x+r.w*.5f,r.y+r.h*.5f,true,false,false,false,false,0);
    }
    void BindingClick(menu::Rect r) {PC.BindingMenuInput(r.x+r.w*.5f,r.y+r.h*.5f,true);}
    void GraphicsClick(menu::Rect r) {
        Test.TestTrue(TEXT("Graphics menu consumes its visible control"),
            PC.GraphicsMenuInput(r.x+r.w*.5f,r.y+r.h*.5f,true));
    }
    void CheckQuality(const Choices& expected) {
        Test.TestTrue(TEXT("Each quality row keeps its own selection"),PC.DisplaySettings.graphics==expected);
        std::array<int,int(Option::Count)> checks{};
        bool checkedWrongOption=false;
        menu::Canvas ui{[](menu::Rect,menu::Ink){},[](float,float,float,const char*,menu::Ink){},-1,-1};
        ui.glyph=[&](menu::Rect r,menu::Glyph glyph,menu::Ink) {
            if (glyph!=menu::Glyph::Check) return;
            for (int i=0;i<int(expected.size());++i) {
                for (auto choice:{Quality::Auto,Quality::Low,Quality::High}) {
                    if (menu::graphicsButton(Option(i),choice).contains(r.x+r.w*.5f,r.y+r.h*.5f)) {
                        ++checks[i];
                        checkedWrongOption|=choice!=expected[i];
                    }
                }
            }
        };
        ui.graphics(PC.MouseSettings,PC.DisplaySettings);
        Test.TestFalse(TEXT("Unselected quality options have no check mark"),checkedWrongOption);
        for (int count:checks) Test.TestEqual(TEXT("Each quality row shows one check mark"),count,1);
    }
    bool ViewportReady(FIntPoint requested) const {
        const FIntPoint actual=GEngine->GameViewport->Viewport->GetSizeXY();
        if (actual!=requested && FPlatformTime::Seconds()<ResizeDeadline) return false;
        Test.TestEqual(FString::Printf(TEXT("Active viewport %dx%d after choosing %dx%d"),actual.X,actual.Y,requested.X,requested.Y),actual,requested);
        return true;
    }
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
        case 0: {
            const auto* branch=GConfig->FindBranch(*GGameUserSettingsIni,GGameUserSettingsIni);
            if (!Test.TestNotNull(TEXT("Engine user-settings branch exists"),branch)) return true;
            UserSettingsFile=branch->IniPath;
            Folder=FPaths::ProjectSavedDir()/TEXT("Automation")/FGuid::NewGuid().ToString();
            IFileManager::Get().MakeDirectory(*Folder,true);
            PC.Game.screen=district::Screen::Start;
            PC.MouseSettings.close();PC.Bindings.Close();
            PC.MouseSettings.load(Folder/TEXT("settings.ini"));PC.Bindings.Load(Folder/TEXT("KeyBindings.ini"));
            PC.Bindings.Selected=int(move);
            SettingsClick(menu::settingsStart);SettingsClick(menu::rifleToggle);
            Test.TestTrue(TEXT("Settings opens from its title control"),PC.MouseSettings.opened);
            CheckScope(false);break;
        }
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
            OriginalChoices=PC.DisplaySettings.graphics;
            GraphicsClick(menu::openGraphics);
            Test.TestTrue(TEXT("Graphics opens on the quality tab"),PC.MouseSettings.graphicsOpen && !PC.MouseSettings.graphicsScreen);
            CheckQuality(OriginalChoices);
            break;
        }
        case 11: Screenshot(TEXT("Graphics-Quality"));break;
        case 12:
            GraphicsClick(menu::graphicsButton(Option::IndirectLight,Quality::Low));
            GraphicsClick(menu::graphicsButton(Option::Reflections,Quality::High));
            GraphicsClick(menu::graphicsButton(Option::CloudShadow,Quality::Low));
            GraphicsClick(menu::graphicsButton(Option::AntiAliasing,Quality::Auto));
            Press(EKeys::Four);
            break;
        case 13:
            PC.PlayedFeedback.Reset();PC.PlayedFeedbackPitch.Reset();
            Press(EKeys::Right);break;
        case 14: {
            CheckQuality(Mixed);
            Test.TestTrue(TEXT("Applying a graphics option plays the confirmation sound"),
                PC.PlayedFeedback.Contains(gameaudio::UiConfirm));
            const auto value=[](const TCHAR* name){return IConsoleManager::Get().FindConsoleVariable(name)->GetInt();};
            Test.TestTrue(TEXT("The quality controls apply independent GI, reflection, cloud and AA choices"),
                value(TEXT("r.Lumen.DiffuseIndirect.Allow"))==0 && value(TEXT("r.Lumen.Reflections.Allow"))==1 &&
                value(TEXT("r.VolumetricCloud.ShadowMap.MaxResolution"))==256 && value(TEXT("r.TSR.History.ScreenPercentage"))==100);
            if (FParse::Param(FCommandLine::Get(),TEXT("noraytracing")))
                Test.TestEqual(TEXT("With GI and hardware RT off the reflection selection reports its fallback"),
                    PC.DisplaySettings.graphicsValue(Option::Reflections),FString(TEXT("画面内")));
            menu::DisplaySettings loaded;loaded.load();
            Test.TestTrue(TEXT("A fresh settings object restores the chosen mix"),loaded.graphics==Mixed && !PC.DisplaySettings.saveFailed);
            FConfigFile disk;disk.Read(UserSettingsFile);
            const TCHAR* keys[]{TEXT("IndirectLight"),TEXT("Reflections"),TEXT("CloudShadow"),TEXT("AntiAliasing")};
            for (int i=0;i<int(UE_ARRAY_COUNT(keys));++i) {
                FString saved;
                Test.TestTrue(FString::Printf(TEXT("%s is saved to the user file"),keys[i]),
                    disk.GetValue(TEXT("Mapwar.Display"),keys[i],saved) && saved==(Mixed[i]==Quality::Low ? TEXT("Low") : TEXT("High")));
            }
            Screenshot(TEXT("Graphics-Mixed"));
            break;
        }
        case 15:
            GraphicsClick(menu::graphicsButton(Option::CloudShadow,Quality::Auto));
            { Choices expected=Mixed;expected[int(Option::CloudShadow)]=Quality::Auto;CheckQuality(expected); }
            Press(EKeys::Tab);
            break;
        case 16: {
            Test.TestTrue(TEXT("Tab opens the screen settings"),PC.MouseSettings.graphicsOpen && PC.MouseSettings.graphicsScreen);
            auto& display=PC.DisplaySettings;
            OriginalVsync=display.vsyncEnabled();
            GraphicsClick(menu::vsyncButton(!OriginalVsync));
            auto* vsync=IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"));
            Test.TestTrue(TEXT("Clicking vertical sync updates the renderer"),display.vsyncEnabled()!=OriginalVsync && (vsync->GetInt()!=0)!=OriginalVsync);
            auto* native=GEngine->GetGameUserSettings();
            native->LoadSettings(true);
            FConfigFile disk;disk.Read(UserSettingsFile);
            bool saved=false; // UE can omit false, the engine default.
            disk.GetValue(*native->GetClass()->GetPathName(),TEXT("bUseVSync"),saved);
            Test.TestTrue(TEXT("The user file and reloaded settings retain vertical sync"),
                saved!=OriginalVsync && native->IsVSyncEnabled()==saved && !display.saveFailed);
            OriginalFrameLimit=display.frameLimit();OriginalRuntimeLimit=GEngine->GetMaxFPS();
            Screenshot(TEXT("Graphics-Screen"));
            Press(EKeys::Four);Press(EKeys::Right);
            break;
        }
        case 17:
            Test.TestTrue(TEXT("Keyboard navigation selects the FPS row and changes the active cap"),
                PC.MouseSettings.graphicsRow==3 && PC.DisplaySettings.frameLimit()!=OriginalFrameLimit &&
                PC.DisplaySettings.frameLimit()==GEngine->GetMaxFPS());
            Press(EKeys::Left);break;
        case 18: {
            auto& display=PC.DisplaySettings;
            Test.TestEqual(TEXT("The opposite arrow restores the previous cap"),display.frameLimit(),OriginalFrameLimit);
            GEngine->SetMaxFPS(OriginalRuntimeLimit);
            GraphicsClick(menu::vsyncButton(OriginalVsync));
            OriginalResolution=GEngine->GameViewport->Viewport->GetSizeXY();
            ResolutionDirection=display.desktopResolution() ? -1 : 1;
            GraphicsClick(ResolutionDirection>0 ? menu::largerResolution : menu::smallerResolution);
            NewResolution=display.displayResolution();
            Test.TestTrue(TEXT("The resolution arrow selects a different size"),NewResolution!=OriginalResolution && !display.saveFailed);
            ResizeDeadline=FPlatformTime::Seconds()+3.;
            break;
        }
        case 19: {
            if (!ViewportReady(NewResolution)) {--Step;break;}
            auto* native=GEngine->GetGameUserSettings();
            native->LoadSettings(true);
            Test.TestEqual(TEXT("The selected resolution survives reloading settings"),native->GetScreenResolution(),NewResolution);
            FConfigFile disk;disk.Read(UserSettingsFile);
            const FString section=native->GetClass()->GetPathName();
            FIntPoint saved=FIntPoint::ZeroValue;
            Test.TestTrue(TEXT("The user file contains the applied resolution"),disk.GetValue(*section,TEXT("ResolutionSizeX"),saved.X) &&
                disk.GetValue(*section,TEXT("ResolutionSizeY"),saved.Y) && saved==NewResolution && !PC.DisplaySettings.saveFailed);
            GraphicsClick(ResolutionDirection>0 ? menu::smallerResolution : menu::largerResolution);
            ResizeDeadline=FPlatformTime::Seconds()+3.;
            break;
        }
        case 20:
            if (!ViewportReady(OriginalResolution)) {--Step;break;}
            GraphicsClick(menu::graphicsTab(false));
            Test.TestFalse(TEXT("Clicking the quality tab returns to the four quality rows"),PC.MouseSettings.graphicsScreen);
            for (int i=0;i<int(OriginalChoices.size());++i)
                GraphicsClick(menu::graphicsButton(Option(i),OriginalChoices[i]));
            CheckQuality(OriginalChoices);
            Press(EKeys::Escape);break;
        case 21:
            Test.TestTrue(TEXT("Escape from graphics returns to its parent"),PC.MouseSettings.opened && !PC.MouseSettings.graphicsOpen);
            Press(EKeys::G);break;
        case 22:
            Test.TestTrue(TEXT("G reopens the graphics page from settings"),PC.MouseSettings.graphicsOpen);
            GraphicsClick(menu::backGraphics);
            Test.TestTrue(TEXT("The graphics back button returns to settings"),PC.MouseSettings.opened && !PC.MouseSettings.graphicsOpen);
            SettingsClick(menu::closeSettings);
            Test.TestFalse(TEXT("Back from settings closes the overlay"),PC.MouseSettings.opened);
            PC.ApplyProfile();
            return true;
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
