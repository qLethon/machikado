#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

// Two packaged clients keep one room and the same installed arena while
// changing rules. Files only coordinate observations and share the join invite.
class FCheckTeamArenaRoom final : public IAutomationLatentCommand {
    enum class Phase { Open, Lobby, BatteryStart, BatteryTaken, BatteryScore, BatteryResult,
        ChangeRules, SabotageStart, ScannerReady, ScannerTaken, RoundEnd, NextRound, Leave };
    AMapwarController& pc;
    FAutomationTestBase& test;
    FString dir,originalFolder;
    district::Mode originalMode;
    district::MapKind venue;
    bool host;
    Phase phase=Phase::Open;
    int revision=0;
    double timeout=FPlatformTime::Seconds()+50;

    bool seen(const TCHAR* marker) const { return FPaths::FileExists(dir/marker); }
    void signal(const TCHAR* marker) const { FFileHelper::SaveStringToFile(TEXT("ok"),*(dir/marker)); }
    int played(gameaudio::Effect sound) const {
        int count=0;
        for (auto cue:pc.PlayedFeedback) if (cue==sound) ++count;
        return count;
    }
    void click(menu::Rect r) { pc.LobbyInput(r.x+r.w*.5f,r.y+r.h*.5f,true); }
    void choose(district::Mode mode) {
        click(district::teamMode(pc.Game.mode) ? menu::teamLobby.rules : menu::changeRules);
        click(menu::modeButton(mode)); click(menu::applyRules);
    }
    void placeAt(district::Runner& player,district::Point feet) {
        feet.z+=district::eyeHeight(player.crouch);
        player.player=feet;
    }
    int scannerTeam() const { return venue==district::MapKind::FountainGarden ? 0 : 1; }
    bool atAssignedEnds(int guestSide) const {
        const auto guestGate=pc.Game.sabotageGate(guestSide),hostGate=pc.Game.sabotageGate(1-guestSide);
        const auto nearEnd=[](district::Point p,district::Point gate) { return std::hypot(p.x-gate.x,p.y-gate.y)<12.f; };
        return nearEnd(pc.Game.player,guestGate) && nearEnd(pc.Room.Seats[0].Position,hostGate);
    }
    bool finish() {
        pc.Room.Leave(); pc.ResetRoomPin(); pc.InstallDistrict(originalFolder);
        pc.Game.mode=originalMode; pc.Game.screen=district::Screen::Start; pc.SwitchInput();
        return true;
    }
public:
    FCheckTeamArenaRoom(AMapwarController& controller,FAutomationTestBase& checks,FString path,bool master,district::MapKind kind)
        :pc(controller),test(checks),dir(MoveTemp(path)),originalFolder(pc.DistrictFolder),originalMode(pc.Game.mode),venue(kind),host(master) {}
    bool Update() override {
        using namespace district;
        auto& game=pc.Game;
        auto& room=pc.Room;
        if (FPlatformTime::Seconds()>timeout) {
            test.AddError(FString::Printf(TEXT("Arena %s timed out at phase %d: map %d, mode %d, round %d, scanner %d, stage %d"),
                host ? TEXT("host") : TEXT("guest"),int(phase),int(game.mapKind),int(game.mode),game.sabotage.round,game.sabotage.scanner,int(room.Stage)));
            return finish();
        }
        if (phase==Phase::Open) {
            FString invite;
            if (!host && (!FFileHelper::LoadFileToString(invite,*(dir/TEXT("invite"))) || !FMapwarRoom::IsInvite(invite))) return false;
            room.Open(host,invite); game.screen=Screen::Map; phase=Phase::Lobby; return false;
        }
        if (revision && room.Stage!=ERoomStage::Offline &&
            (game.mapKind!=venue || room.District.Revision!=revision || room.District.Fingerprint!=pc.DistrictFingerprint.ToLower())) {
            test.AddError(TEXT("The room changed its arena geometry or revision during a rule change"));
            return finish();
        }
        if (host) {
            switch (phase) {
            case Phase::Lobby:
                if (room.Stage!=ERoomStage::Lobby || room.Invite.IsEmpty() || !room.LocalDistrictReady()) break;
                click(district::teamMode(game.mode) ? menu::teamLobby.location : menu::changeLocation);
                click(venue==MapKind::FountainGarden ? menu::gardenLocation : menu::workshopLocation);
                choose(Mode::CaptureBattery);
                if (!test.TestTrue(TEXT("Choosing battery keeps the selected arena"),game.mapKind==venue && game.mode==Mode::CaptureBattery)) return finish();
                revision=room.District.Revision;
                room.SelectTeam(game,ERoomTeam::Red);
                FFileHelper::SaveStringToFile(room.Invite,*(dir/TEXT("invite")));
                phase=Phase::BatteryStart; break;
            case Phase::BatteryStart:
                if (!room.DistrictsReady() || room.Seats.Num()!=2 || !seen(TEXT("lobby"))) break;
                room.Start(game,0,0); phase=Phase::BatteryTaken; break;
            case Phase::BatteryTaken:
                if (!seen(TEXT("battery-start"))) break;
                placeAt(room.Runners[0].Sim,game.batteryBase(1)); phase=Phase::BatteryScore; break;
            case Phase::BatteryScore:
                if (!seen(TEXT("carried"))) break;
                placeAt(room.Runners[0].Sim,game.batteryBase(0)); phase=Phase::BatteryResult; break;
            case Phase::BatteryResult:
                if (!seen(TEXT("scored"))) break;
                room.Deadline=0; phase=Phase::ChangeRules; break;
            case Phase::ChangeRules:
                if (room.Stage!=ERoomStage::Results || !seen(TEXT("battery-result"))) break;
                room.ReturnToLobby(game); choose(Mode::Sabotage);
                room.SelectTeam(game,scannerTeam()==0 ? ERoomTeam::Blue : ERoomTeam::Red);
                test.TestTrue(TEXT("The same host lobby now uses Sabotage"),game.mode==Mode::Sabotage);
                phase=Phase::SabotageStart; break;
            case Phase::SabotageStart:
                if (!seen(TEXT("rule-change"))) break;
                room.Start(game,0,0); phase=Phase::ScannerReady; break;
            case Phase::ScannerReady:
                if (!seen(TEXT("sabotage-start"))) break;
                pc.PlayedFeedback.Reset();
                room.Deadline=FPlatformTime::Seconds()+60.; phase=Phase::ScannerTaken; break;
            case Phase::ScannerTaken:
                if (!seen(TEXT("scanner-ready"))) break;
                placeAt(room.Runners[1].Sim,game.scannerSpot()); phase=Phase::RoundEnd; break;
            case Phase::RoundEnd:
                if (!seen(TEXT("scanner-taken"))) break;
                test.TestEqual(TEXT("The host and guest agree on the scanner owner"),game.sabotage.scanner,scannerTeam());
                test.TestFalse(TEXT("The other team cannot see the scanner contacts"),game.scannerShowsEnemies(room.LocalId));
                test.TestTrue(TEXT("The host hears one ready cue and one enemy scanner pickup"),
                    played(gameaudio::Ready)==1 && played(gameaudio::BatteryStolen)==1 && !played(gameaudio::BatteryTake));
                room.Deadline=0; phase=Phase::NextRound; break;
            case Phase::NextRound:
                if (!seen(TEXT("draw"))) break;
                room.Deadline=0; phase=Phase::Leave; break;
            case Phase::Leave:
                if (seen(TEXT("round-reset"))) return finish();
                break;
            default: break;
            }
        } else {
            switch (phase) {
            case Phase::Lobby:
                if (!room.LocalDistrictReady() || game.mapKind!=venue || game.mode!=Mode::CaptureBattery) break;
                revision=room.District.Revision;
                signal(TEXT("lobby")); phase=Phase::BatteryStart; break;
            case Phase::BatteryStart:
                if (room.Stage!=ERoomStage::Playing || game.battery.teams[room.LocalId]!=1) break;
                test.TestTrue(TEXT("Blue appears on its own side"),atAssignedEnds(1));
                FScreenshotRequest::RequestScreenshot(dir/TEXT("Battery.png"),true,false);
                signal(TEXT("battery-start")); phase=Phase::BatteryTaken; break;
            case Phase::BatteryTaken:
                if (game.battery.cells[1].carrier!=0) break;
                signal(TEXT("carried")); phase=Phase::BatteryScore; break;
            case Phase::BatteryScore:
                if (game.battery.captures[0]!=1 || game.battery.cells[1].place!=BatteryPlace::Home) break;
                signal(TEXT("scored")); phase=Phase::BatteryResult; break;
            case Phase::BatteryResult:
                if (room.Stage!=ERoomStage::Results) break;
                signal(TEXT("battery-result")); phase=Phase::ChangeRules; break;
            case Phase::ChangeRules:
                if (room.Stage!=ERoomStage::Lobby || game.mode!=Mode::Sabotage) break;
                signal(TEXT("rule-change")); phase=Phase::SabotageStart; break;
            case Phase::SabotageStart:
                if (room.Stage!=ERoomStage::Playing || game.sabotage.round!=1) break;
                test.TestTrue(TEXT("Sabotage starts at the assigned gate with clean objectives"),
                    game.battery.teams[room.LocalId]==scannerTeam() && atAssignedEnds(scannerTeam()) &&
                    game.battery.captures[0]==0 && game.sabotage.scanner==SabotageMatch::scannerPending && game.seconds>110);
                pc.PlayedFeedback.Reset();
                signal(TEXT("sabotage-start")); phase=Phase::ScannerReady; break;
            case Phase::ScannerReady:
                if (game.sabotage.scanner!=SabotageMatch::scannerAvailable) break;
                test.TestTrue(TEXT("The centre scanner appears at the one-minute mark"),game.seconds<=60 && game.seconds>55);
                signal(TEXT("scanner-ready")); phase=Phase::ScannerTaken; break;
            case Phase::ScannerTaken:
                if (game.sabotage.scanner!=scannerTeam()) break;
                test.TestTrue(TEXT("The guest receives the scanner contacts from the authoritative pickup"),game.scannerShowsEnemies(room.LocalId));
                test.TestTrue(TEXT("The guest hears one ready cue and one friendly pickup after replication"),
                    played(gameaudio::Ready)==1 && played(gameaudio::BatteryTake)==1 && !played(gameaudio::BatteryStolen));
                FScreenshotRequest::RequestScreenshot(dir/TEXT("Scanner.png"),true,false);
                signal(TEXT("scanner-taken")); phase=Phase::RoundEnd; break;
            case Phase::RoundEnd:
                if (game.sabotage.winner!=SabotageMatch::draw) break;
                signal(TEXT("draw")); phase=Phase::NextRound; break;
            case Phase::NextRound:
                if (game.sabotage.round!=2 || !game.sabotage.playing()) break;
                test.TestTrue(TEXT("The new round clears the scan and restores the clock"),
                    game.sabotage.scanner==SabotageMatch::scannerPending && game.seconds>110 && game.health==maxHealth);
                signal(TEXT("round-reset")); phase=Phase::Leave; break;
            case Phase::Leave:
                if (room.Stage==ERoomStage::Offline) return finish();
                break;
            default: break;
            }
        }
        return false;
    }
};

static bool RunArenaRoom(FAutomationTestBase& test,district::MapKind venue) {
    FString dir;
    if (!FParse::Value(FCommandLine::Get(),TEXT("MapwarPairDir="),dir)) return true;
    dir/=venue==district::MapKind::FountainGarden ? TEXT("FountainGarden") : TEXT("Observatory");
    IFileManager::Get().MakeDirectory(*dir,true);
    for (const auto& ctx:GEngine->GetWorldContexts()) if (ctx.WorldType==EWorldType::Game && ctx.World()) {
        if (auto* pc=Cast<AMapwarController>(ctx.World()->GetFirstPlayerController())) {
            ADD_LATENT_AUTOMATION_COMMAND(FCheckTeamArenaRoom(*pc,test,dir,FParse::Param(FCommandLine::Get(),TEXT("MapwarPairHost")),venue));
            return true;
        }
    }
    test.AddError(TEXT("The arena room test requires a game controller"));
    return false;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObservatoryRoomTest,"Mapwar.Online.ObservatoryTeams",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FObservatoryRoomTest::RunTest(const FString&) {
    return RunArenaRoom(*this,district::MapKind::NightWorkshop);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFountainGardenRoomTest,"Mapwar.Online.FountainGardenTeams",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FFountainGardenRoomTest::RunTest(const FString&) {
    return RunArenaRoom(*this,district::MapKind::FountainGarden);
}
#endif
