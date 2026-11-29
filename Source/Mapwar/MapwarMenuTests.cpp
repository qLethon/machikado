#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

class FCheckStartMenu final : public IAutomationLatentCommand {
public:
    FCheckStartMenu(AMapwarController* Controller,FAutomationTestBase* Test) : PC(Controller),Checks(Test) {}
    bool Update() override {
        if (FPlatformTime::Seconds()<Next) return false;
        Next=FPlatformTime::Seconds()+.14;
        using district::Screen;
        const auto ScreenNow=PC->Game.screen;
        if (Step==4 && DisplayStep<4) {
            auto& display=PC->DisplaySettings;
            auto* native=GEngine->GetGameUserSettings();
            auto* blur=IConsoleManager::Get().FindConsoleVariable(TEXT("r.MotionBlur.Amount"));
            const auto click=[&](menu::Rect r){ display.input(r.x+8,r.y+8,true,false,false,false); };
            switch (DisplayStep++) {
            case 0:
                OriginalBlur=display.motionBlur; OriginalLimit=display.frameLimit(); RuntimeLimit=GEngine->GetMaxFPS();
                OriginalFps=display.showFps;
                click(menu::fpsToggle);
                Checks->TestTrue(TEXT("FPS button toggles the HUD counter"),display.showFps!=OriginalFps);
                click(menu::frameLimitButton(0));
                Checks->TestEqual(TEXT("Click immediately caps rendering at 30 FPS"),GEngine->GetMaxFPS(),30.f);
                Tap(EKeys::B); break;
            case 1:
                Checks->TestTrue(TEXT("B toggles motion blur on the active renderer"),
                    display.motionBlur!=OriginalBlur && blur->GetFloat()==(display.motionBlur ? -1.f : 0.f));
                Tap(EKeys::F); break;
            case 2: {
                Checks->TestEqual(TEXT("F advances the live frame limit"),GEngine->GetMaxFPS(),45.f);
                native->SetFrameRateLimit(0);
                native->LoadSettings(true);
                menu::DisplaySettings reloaded;
                reloaded.load();
                Checks->TestTrue(TEXT("Reload restores both video choices"),reloaded.motionBlur!=OriginalBlur && reloaded.frameLimit()==45);
                Checks->TestTrue(TEXT("Reload restores FPS visibility"),reloaded.showFps!=OriginalFps);
                Tap(EKeys::V);
                FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/TEXT("DisplaySettings.png"),true,false);
                break;
            }
            case 3:
                Checks->TestEqual(TEXT("V restores the original FPS visibility"),display.showFps,OriginalFps);
                click(menu::frameLimitButton(int(menu::frameLimits.size())-1));
                Checks->TestEqual(TEXT("Unlimited releases the frame limiter"),GEngine->GetMaxFPS(),0.f);
                click(menu::blurToggle);
                Checks->TestTrue(TEXT("Click restores the original blur setting"),display.motionBlur==OriginalBlur);
                native->SetFrameRateLimit(OriginalLimit); native->SaveSettings(); GEngine->SetMaxFPS(RuntimeLimit);
                break;
            }
            return false;
        }
        if (Step==7 && SelectionStep<3) {
            switch (SelectionStep++) {
            case 0: Tap(EKeys::B); break;
            case 1:
                FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/TEXT("CharacterPicker.png"),true,false);
                break;
            case 2: Tap(EKeys::Two); break;
            }
            return false;
        }
        switch (Step++) {
        case 0: {
            if (!Checks->TestTrue(TEXT("Startup offers the session choices"),ScreenNow==Screen::Start)) return true;
            FString expected;
            if (FParse::Value(FCommandLine::Get(),TEXT("MapwarExpectedVersion="),expected)) {
                FString packaged;
                FFileHelper::LoadFileToString(packaged,*(FPaths::ProjectContentDir()/TEXT("District/build-version.txt")));
                Checks->TestEqual(TEXT("The packaged game carries this build's version"),packaged,expected);
            }
            FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/TEXT("StartMenu.png"),true,false);
            break;
        }
        case 1: Tap(EKeys::J); break;
        case 2:
            Checks->TestTrue(TEXT("Join opens the invitation prompt"),PC->Room.Stage==ERoomStage::JoinPrompt);
            Tap(EKeys::Escape); break;
        case 3:
            Checks->TestTrue(TEXT("Cancel join returns to start"),ScreenNow==Screen::Start && PC->Room.Stage==ERoomStage::Offline);
            Tap(EKeys::O); break;
        case 4:
            Checks->TestTrue(TEXT("Settings are accessible on start"),PC->MouseSettings.opened);
            Tap(EKeys::Escape); break;
        case 5:
            Checks->TestTrue(TEXT("Closing settings stays on start"),ScreenNow==Screen::Start && !PC->MouseSettings.opened);
            Tap(EKeys::Enter); break;
        case 6:
            Checks->TestTrue(TEXT("Solo opens the map before starting play"),ScreenNow==Screen::Map && PC->Room.Stage==ERoomStage::Offline);
            FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/TEXT("SoloLobby.png"),true,false);
            Tap(EKeys::J); break;
        case 7:
            Checks->TestEqual(TEXT("Solo picker selects Lumen"),PC->Room.LocalCharacter(),1);
            Tap(EKeys::Five); break;
        case 8:
            Checks->TestEqual(TEXT("Hidden choices ignore number keys"),PC->Game.killLimit,10);
            Checks->TestFalse(TEXT("Clicking the hidden map cannot start or select"),PC->LobbyInput(650,220,true));
            Checks->TestTrue(TEXT("Departure button opens its map"),PC->LobbyInput(menu::changeLocation.x+8,menu::changeLocation.y+8,true));
            Checks->TestTrue(TEXT("A map click returns to the lobby with a selected point"),PC->LobbyInput(650,220,true) &&
                PC->Departure.IsSet() && PC->LobbyPanel==menu::LobbyPanel::None && ScreenNow==Screen::Map);
            Tap(EKeys::R); break;
        case 9:
            Tap(EKeys::Five); break;
        case 10:
            Checks->TestEqual(TEXT("Draft goal is thirty"),PC->PendingKills,30);
            Tap(EKeys::Escape); break;
        case 11:
            Checks->TestEqual(TEXT("Cancel retains original rules"),PC->Game.killLimit,10);
            Tap(EKeys::R); break;
        case 12: Tap(EKeys::Two); break;
        case 13:
            Checks->TestTrue(TEXT("Explore can be selected in the rules panel"),PC->PendingMode==district::Mode::Explore);
            Tap(EKeys::One); break;
        case 14: Tap(EKeys::Four); break;
        case 15:
            FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/TEXT("SoloRules.png"),true,false);
            break;
        case 16: Tap(EKeys::Enter); break;
        case 17:
            Checks->TestTrue(TEXT("Apply confirms twenty kills without starting"),PC->Game.killLimit==20 && ScreenNow==Screen::Map);
            Checks->TestTrue(TEXT("Click opens rules"),PC->LobbyInput(menu::changeRules.x+8,menu::changeRules.y+8,true));
            break;
        case 18: {
            const auto goal=menu::killButton(0);
            PC->LobbyInput(goal.x+6,goal.y+6,true);
            PC->LobbyInput(menu::applyRules.x+6,menu::applyRules.y+6,true);
            Checks->TestEqual(TEXT("Click applies ten kills"),PC->Game.killLimit,10);
            Tap(EKeys::Enter); break;
        }
        case 19:
            Checks->TestTrue(TEXT("The selected solo match starts"),ScreenNow==Screen::Play);
            PC->Game.seconds=.01f; break;
        case 20:
            Checks->TestTrue(TEXT("The time limit opens the solo result card"),ScreenNow==Screen::Result);
            FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/(FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"))
                ? TEXT("SoloResultsNoText.png") : TEXT("SoloResults.png")),true,false);
            break;
        case 21: Tap(EKeys::Enter); break;
        case 22:
            Checks->TestTrue(TEXT("Replay starts a fresh match"),ScreenNow==Screen::Play && PC->Game.seconds>899.f);
            PC->Game.seconds=.01f; break;
        case 23: Tap(EKeys::M); break;
        case 24:
            Checks->TestTrue(TEXT("Return from results opens the map"),ScreenNow==Screen::Map);
            Tap(EKeys::Escape); break;
        default:
            Checks->TestTrue(TEXT("Back from solo map returns to start"),ScreenNow==Screen::Start);
            return true;
        }
        return false;
    }
private:
    void Tap(FKey Key) {
        for (const auto Event : {IE_Pressed,IE_Released})
            PC->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                Key,Event,FPlatformTime::Cycles64()));
    }
    AMapwarController* PC;
    FAutomationTestBase* Checks;
    int Step=0,SelectionStep=0;
    int DisplayStep=0;
    bool OriginalBlur=true,OriginalFps=true;
    float OriginalLimit=0,RuntimeLimit=0;
    double Next=0;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarChooseSession,"Mapwar.Gameplay.ChooseSession",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarChooseSession::RunTest(const FString&) {
    for (const auto& Context : GEngine->GetWorldContexts()) if (Context.WorldType==EWorldType::Game && Context.World()) {
        auto* PC=Cast<AMapwarController>(Context.World()->GetFirstPlayerController());
        if (PC && PC->LoadError.IsEmpty()) {
            ADD_LATENT_AUTOMATION_COMMAND(FCheckStartMenu(PC,this));
            return true;
        }
    }
    AddError(TEXT("Game controller unavailable"));
    return false;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarResultStats,"Mapwar.Gameplay.ResultStats",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarResultStats::RunTest(const FString&) {
    FMatchResult report;
    for (int i=0;i<3;++i) {
        auto& row=report.Rows.AddDefaulted_GetRef();
        row.Seat=i; row.Name=FString::Printf(TEXT("Player%d"),i);
        row.Kills=i<2 ? 3 : 0; row.Deaths=i==0 ? 2 : 0; row.Level=1;
    }
    report.RankAndReward();
    using menu::Glyph;
    using menu::Ink;
    TArray<FString> Cells;
    struct FCell {float X,Y; FString Text;};
    TArray<FCell> positions;
    Glyph badge=Glyph::None;
    int pictured=0,equalBars=0;
    bool xpIcon=false,coinIcon=false;
    menu::Canvas UI{[](menu::Rect,menu::Ink){},
        [&](float x,float y,float,const char* value,Ink){Cells.Add(UTF8_TO_TCHAR(value));positions.Add({x,y,Cells.Last()});},-1,-1};
    UI.weapon=[&](menu::Rect r,int slot,int){if (r.w>80) pictured|=1<<slot;};
    UI.glyph=[&](menu::Rect r,Glyph glyph,Ink) {
        if (r.w>=80 && r.x<350) badge=glyph;
        xpIcon|=glyph==Glyph::Experience && r.y>550;
        coinIcon|=glyph==Glyph::Coin && r.y>550;
    };
    UI.box=[&](menu::Rect r,Ink){if (r.x>50 && r.x<300 && r.y>100 && r.y<190 && r.w>60 && r.h==14) ++equalBars;};
    AMapwarHUD::DrawMatchResult(report,UI);
    for (const auto& weapon:district::weapons)
        TestTrue(TEXT("Result rows use the weapon category"),Cells.Contains(UTF8_TO_TCHAR(weapon.categoryName)));
    TestTrue(TEXT("Solo report shows K/D for ties and zero deaths"),Cells.Contains(TEXT("1.50")) &&
        Cells.Contains(TEXT("3.00")) && Cells.Contains(TEXT("0.00")) && report.Rows[0].Seat==1 && report.Rows[1].Rank==2 && report.Rows[2].Rank==3);
    TestTrue(TEXT("A second-place finish uses a medal alongside seven pictured categories and two distinct rewards"),
        badge==Glyph::Medal && pictured==127 && xpIcon && coinIcon);
    report.Mode=district::Mode::CaptureBattery;
    report.TeamScore={3,1};
    report.Rows[0].Team=1; report.Rows[1].Team=0; report.Rows[1].Detail.captures=1;
    report.Rows[2].Team=0; report.Rows[2].Detail.captures=2;
    report.RankAndReward();
    TestTrue(TEXT("CTB sorts by kills then fewer deaths across teams, independent of captures"),
        report.Rows[0].Seat==1 && report.Rows[0].Rank==1 && report.Rows[1].Rank==2 &&
        report.Rows[2].Seat==2 && report.Rows[2].Rank==3);
    TestTrue(TEXT("CTB pays captures and team victory independently of personal rank"),
        report.Rows[0].Reward.xp==85 && report.Rows[1].Reward.xp==160 && report.Rows[2].Reward.xp==165);
    UI.text=[](float,float,float,const char*,Ink){};
    AMapwarHUD::DrawMatchResult(report,UI);
    TestTrue(TEXT("The team winner receives the trophy even when second in the individual ranking"),badge==Glyph::Trophy);
    report.LocalSeat=1; AMapwarHUD::DrawMatchResult(report,UI);
    TestTrue(TEXT("The individual leader on the losing team has a different visual outcome"),badge==Glyph::Shield);
    report.TeamScore={1,1}; badge=Glyph::None; equalBars=0;
    AMapwarHUD::DrawMatchResult(report,UI);
    TestTrue(TEXT("A drawn team score uses an equal sign and no winner's trophy"),badge==Glyph::None && equalBars==2);
    report.TeamScore={3,1}; report.LocalSeat=0;
    report.Rows[1].Deaths=report.Rows[0].Deaths;
    report.RankAndReward();
    TestTrue(TEXT("Equal kills and deaths share rank despite unequal captures on opposite teams"),
        report.Rows[0].Rank==1 && report.Rows[1].Rank==1 && report.Rows[2].Rank==3);
    report.Mode=district::Mode::Explore;report.RankAndReward();
    badge=Glyph::None;pictured=0;AMapwarHUD::DrawMatchResult(report,UI);
    TestTrue(TEXT("Exploration has a walking emblem in place of competitive ranking and kill charts"),badge==Glyph::Walk && !pictured);
    FMatchResult draw;
    for(int id=0;id<2;++id) {
        auto& row=draw.Rows.AddDefaulted_GetRef();row.Seat=id;row.Name=TEXT("Tied");row.Kills=3;row.Deaths=1;
    }
    draw.RankAndReward();badge=Glyph::None;equalBars=0;
    AMapwarHUD::DrawMatchResult(draw,UI);
    TestTrue(TEXT("A tied solo lead uses the same equal-score symbol instead of a winner's trophy"),badge==Glyph::None && equalBars==2);
    positions.Reset();
    UI.text=[&](float x,float y,float,const char* value,Ink){positions.Add({x,y,UTF8_TO_TCHAR(value)});};
    UI.scoreboard({{{"Host",0,2,true,0},{"Guest",3,0,false,47},{"CPU",3,2,false}}},3);
    float previousY=-1;
    auto ranked=[&](const TCHAR* name,const TCHAR* rank,const TCHAR* kd,const TCHAR* ping) {
        const auto* player=positions.FindByPredicate([&](const FCell& cell){return cell.Text.Contains(name);});
        if (!player || player->Y<=previousY) return false;
        previousY=player->Y;
        auto row=positions.FilterByPredicate([&](const FCell& cell){return FMath::Abs(cell.Y-player->Y)<=3;});
        row.Sort([](const FCell& a,const FCell& b){return a.X<b.X;});
        return !row.IsEmpty() && row[0].Text==rank && row.Last().Text==ping &&
            row.ContainsByPredicate([&](const FCell& cell){return cell.Text==kd;});
    };
    TestTrue(TEXT("Live board keeps rank, K/D and local or remote latency on each correct row"),
        ranked(TEXT("Guest"),TEXT("1"),TEXT("3.00"),TEXT("47 ms")) &&
        ranked(TEXT("CPU"),TEXT("2"),TEXT("1.50"),TEXT("-")) &&
        ranked(TEXT("Host"),TEXT("3"),TEXT("0.00"),TEXT("0 ms")));
    return true;
}

class FCheckResultModes final : public IAutomationLatentCommand {
    AMapwarController& PC;
    FAutomationTestBase& Test;
    int Step=0;
    double Next=0;
    int64 StartXP=0;
    void Tap(FKey key) {
        for (auto event:{IE_Pressed,IE_Released})
            PC.InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                key,event,FPlatformTime::Cycles64()));
    }
public:
    FCheckResultModes(AMapwarController& pc,FAutomationTestBase& test):PC(pc),Test(test) {}
    bool Update() override {
        const double now=FPlatformTime::Seconds();
        if (now<Next || FScreenshotRequest::IsScreenshotRequested()) return false;
        Next=now+.18;
        using namespace district;
        auto& game=PC.Game;
        switch (Step++) {
        case 0:
            StartXP=PC.Profiles.Experience; Tap(EKeys::Enter); break;
        case 1: Tap(EKeys::R); break;
        case 2: Tap(EKeys::Two); break;
        case 3: Tap(EKeys::Enter); break;
        case 4: Tap(EKeys::Enter); break;
        case 5:
            if (!Test.TestTrue(TEXT("Solo walk started through the lobby"),game.screen==Screen::Play && game.mode==Mode::Explore)) return true;
            game.elapsed=123; game.shoot(false); Tap(EKeys::Escape); break;
        case 6: Tap(EKeys::M); break;
        case 7: {
            if (!Test.TestTrue(TEXT("Pause ends the walk with actual shots and a per-minute payout"),PC.MatchResult &&
                PC.MatchResult->Mode==Mode::Explore && PC.MatchResult->Rows.Num()==1 &&
                PC.MatchResult->Local()->Shots==1 && PC.Profiles.Experience==StartXP+20)) return true;
            PC.CaptureMatchResult(); PC.CaptureMatchResult();
            Test.TestEqual(TEXT("Reopening the completed result cannot award it twice"),PC.Profiles.Experience,StartXP+20);
            FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/(FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"))
                ? TEXT("ExploreResultNoText.png") : TEXT("ExploreResult.png")),true,false); break;
        }
        case 8: Tap(EKeys::M); break;
        case 9: Tap(EKeys::M); break;
        case 10: Tap(EKeys::H); break;
        case 11: Tap(EKeys::R); break;
        case 12: Tap(EKeys::Six); break;
        case 13: Tap(EKeys::Enter); break;
        case 14: Tap(EKeys::Enter); break;
        case 15: {
            if (!Test.TestTrue(TEXT("CTB starts on the apartment"),game.screen==Screen::Play && game.mode==Mode::CaptureBattery)) return true;
            const auto players=game.soloPlayers();
            auto& bot=*players[1];
            bot.protection=0;
            game.hurt(game,&bot,maxHealth,players,Weapon::Rifle,bot.player,nullptr,true);
            const int side=game.battery.teams[0];
            game.player=BatteryMatch::bases[side]; game.player.z+=eyeHeight(0);
            for (int n=0;n<BatteryMatch::target;++n) {
                game.battery.cells[1-side]={BatteryPlace::Carried,0};
                game.updateBatteries(0,players);
            }
            break;
        }
        case 16: {
            if (!Test.TestTrue(TEXT("CTB team result captures every objective and its actual killing weapon"),PC.MatchResult &&
                PC.MatchResult->Mode==Mode::CaptureBattery && PC.MatchResult->Rows.Num()==2 && PC.MatchResult->Local() &&
                PC.MatchResult->Local()->Detail.captures==BatteryMatch::target &&
                PC.MatchResult->Local()->Detail.weaponKills[int(Weapon::Rifle)]==1 &&
                PC.MatchResult->Local()->Detail.headshots==1 && PC.MatchResult->Local()->Rank==1)) return true;
            FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/(FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"))
                ? TEXT("BatteryResultNoText.png") : TEXT("BatteryResult.png")),true,false); break;
        }
        case 17: Tap(EKeys::M); break;
        default:
            Test.TestTrue(TEXT("Return from CTB opens its lobby"),game.screen==Screen::Map);
            return true;
        }
        return false;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FResultModeReview,"Mapwar.Visual.MatchResults",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FResultModeReview::RunTest(const FString&) {
    FString isolated;
    if (!FParse::Value(FCommandLine::Get(),TEXT("UserDir="),isolated)) {AddError(TEXT("Result review requires an isolated profile"));return false;}
    for (const auto& world:GEngine->GetWorldContexts()) if (world.WorldType==EWorldType::Game && world.World()) {
        if (auto* pc=Cast<AMapwarController>(world.World()->GetFirstPlayerController())) {
            ADD_LATENT_AUTOMATION_COMMAND(FCheckResultModes(*pc,*this));return true;
        }
    }
    return false;
}
#endif
