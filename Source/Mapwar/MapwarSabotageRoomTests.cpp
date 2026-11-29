#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarSabotageRoomTest,"Mapwar.Gameplay.SabotageRoom",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarSabotageRoomTest::RunTest(const FString&) {
    district::Round game;
    game.mapKind=district::MapKind::Factory;
    game.mode=district::Mode::Sabotage;
    game.nav.assign(district::grid*district::grid,2);
    game.elev.assign(district::grid*district::grid,0.f);
    FMapwarRoom host;
    host.Master=true; host.LocalId=0; host.Stage=ERoomStage::Lobby; host.Runners.Add(0);
    const FString hash=TEXT("0123456789abcdef0123456789abcdef");
    host.SetHostDistrict(game.mapKind,0,0,hash);
    auto join=[&](int id) {
        host.Line(FString::Printf(TEXT("UP %d"),id),game);
        host.Line(FString::Printf(TEXT("DATA %d MAPSTATUS 1 %s"),id,*hash),game);
    };
    auto input=[&](int id,int epoch) {
        host.Line(FString::Printf(TEXT("DATA %d I %d %d 1 0 0 0 0 0 0"),id,epoch,host.Runners[id].Sim.respawns),game);
    };
    join(1);
    host.SelectTeam(game,ERoomTeam::Red);
    host.Line(TEXT("DATA 1 TEAM 0 1"),game);
    host.Start(game,0,0);
    TestTrue(TEXT("Two red players cannot start an elimination match"),host.Stage==ERoomStage::Lobby);
    host.Line(TEXT("DATA 1 TEAM 0 2"),game);
    host.Start(game,0,0);
    if (!TestTrue(TEXT("Both sides start the first round"),host.Stage==ERoomStage::Playing && game.sabotage.round==1)) return false;
    const int firstEpoch=host.Generation();
    join(2);
    host.TickHost(game,0);
    const int ally=game.battery.teams[2]==game.battery.teams[0] ? 0 : 1;
    TestTrue(TEXT("A late join watches a living teammate"),host.Runners[2].Sim.health==0 && host.Runners[2].Sim.deathCameraSeat==ally);
    // A spectator can arrive after the pickup. A full state plus the reliable
    // scanner record is sufficient even if this client never saw it on the floor.
    FMapwarRoom lateGuest;
    lateGuest.Stage=ERoomStage::Lobby; lateGuest.LocalId=2; lateGuest.District=host.District;
    lateGuest.LocalDistrictStatus=ERoomDistrictState::Ready;
    district::Round local=game;
    auto sendFull=[&]() {
        host.Snapshot(game);
        lateGuest.Line(FString::Printf(TEXT("DATA 0 S %d 1 %d %.3f %d%s"),host.Generation(),int(game.mode),
            game.seconds,game.killLimit,*host.LastSeatRows),local);
    };
    lateGuest.Line(FString::Printf(TEXT("DATA 0 SCANNER %d 3"),firstEpoch),local);
    sendFull();
    TestEqual(TEXT("The first playable snapshot already has the awarded scanner"),local.sabotage.scanner,1);
    sendFull();
    TestTrue(TEXT("A late guest can recover the blue team scan and keep it across position updates"),
        local.waitingToRespawn() && local.sabotage.scanner==1 && lateGuest.Generation()==firstEpoch);
    input(2,firstEpoch);
    TestEqual(TEXT("Spectator input does not move their runner"),host.Runners[2].Forward,0.f);
    host.Deadline=0;
    host.TickHost(game,.016f);
    TestTrue(TEXT("The host's time limit with survivors on both teams is a draw"),game.sabotage.winner==-1 && game.sabotage.wins[0]==0 && game.sabotage.wins[1]==0);
    input(1,firstEpoch);
    TestEqual(TEXT("An intermission blocks living runner input too"),host.Runners[1].Forward,0.f);
    host.Deadline=0;
    host.TickHost(game,.016f);
    TestTrue(TEXT("The late join enters at the next round start"),game.sabotage.round==2 && host.Runners[2].Sim.health==district::maxHealth);
    sendFull();
    lateGuest.Line(FString::Printf(TEXT("DATA 0 SCANNER %d 3"),firstEpoch),local);
    TestTrue(TEXT("Previous-round scanner ownership cannot leak into the next round"),
        local.sabotage.round==2 && local.sabotage.scanner==district::SabotageMatch::scannerPending);
    input(1,firstEpoch);
    TestEqual(TEXT("Old input cannot move a survivor into the new round"),host.Runners[1].Forward,0.f);
    input(1,host.Generation());
    TestEqual(TEXT("New round input works for the same life"),host.Runners[1].Forward,1.f);
    host.Line(TEXT("DOWN 2"),game);
    host.Line(TEXT("DOWN 1"),game);
    host.TickHost(game,.016f);
    TestTrue(TEXT("An empty team forfeits with the actual round score"),host.Stage==ERoomStage::Results &&
        game.sabotage.winner==0 && game.sabotage.wins[0]==0 && game.battery.teams[1]==-1);
    host.ReturnToLobby(game);
    TestTrue(TEXT("The connected host returns to a fresh lobby"),host.Stage==ERoomStage::Lobby && game.sabotage.round==0);
    return true;
}

// Only rendezvous and observations use files. The packaged clients exchange every
// map, spawn, team, elimination, result and rematch through their normal room connection.
class FMapwarSabotagePair final : public IAutomationLatentCommand {
    AMapwarController* pc;
    FAutomationTestBase& test;
    FString dir,oldFolder;
    district::Mode oldMode;
    bool host;
    int step=0;
    battlefeedback::Tracker feedback;
    int roundLosses=0,roundStarts=0,draws=0;
    double expires=FPlatformTime::Seconds()+65.;
public:
    FMapwarSabotagePair(AMapwarController* controller,FAutomationTestBase& checks,FString path,bool master)
        :pc(controller),test(checks),dir(MoveTemp(path)),oldFolder(pc->DistrictFolder),oldMode(pc->Game.mode),host(master) {}
    bool Update() override {
        auto& room=pc->Room;
        auto& game=pc->Game;
        if (!host && room.LocalId>0) {
            const auto events=feedback.update(game,room.LocalId,room.Generation()+1,.016f,pc->MatchResult ? &*pc->MatchResult : nullptr);
            for (const auto& event:events) {
                if (event.kind==battlefeedback::Kind::RoundLost) ++roundLosses;
                if (event.kind==battlefeedback::Kind::RoundStart) ++roundStarts;
                if (event.kind==battlefeedback::Kind::RoundDrawn) ++draws;
            }
        }
        auto seen=[&](const TCHAR* file) { return FPaths::FileExists(dir/file); };
        auto signal=[&](const TCHAR* file) { FFileHelper::SaveStringToFile(TEXT("ok"),*(dir/file)); };
        auto finish=[&]() {
            room.Leave(); pc->ResetRoomPin(); pc->InstallDistrict(oldFolder);
            game.mode=oldMode; game.screen=district::Screen::Start; pc->SwitchInput(); return true;
        };
        if (FPlatformTime::Seconds()>expires) {
            test.AddError(FString::Printf(TEXT("Sabotage %s timed out at step %d: room=%d mode=%d round=%d winner=%d"),
                host ? TEXT("host") : TEXT("guest"),step,int(room.Stage),int(game.mode),game.sabotage.round,game.sabotage.winner));
            return finish();
        }
        if (!step) {
            FString invite;
            if (!host && (!FFileHelper::LoadFileToString(invite,*(dir/TEXT("sabotage-invite"))) || !FMapwarRoom::IsInvite(invite))) return false;
            room.Open(host,invite); game.screen=district::Screen::Map; ++step;
        } else if (host) {
            auto eliminateGuest=[&]() {
                district::Participants players{&room.Runners[0].Sim,&room.Runners[1].Sim};
                game.hurt(*players[0],players[1],district::maxHealth,players,district::Weapon::Rifle,players[1]->player);
            };
            if (step==1 && room.Stage==ERoomStage::Lobby && !room.Invite.IsEmpty()) {
                FFileHelper::SaveStringToFile(room.Invite,*(dir/TEXT("sabotage-invite"))); ++step;
            } else if (step==2 && room.ReadyDistrictCount()==2 && room.Seats.Num()==2) {
                for (auto rect:{menu::changeRules,menu::modeButton(district::Mode::Sabotage),menu::applyRules})
                    pc->LobbyInput(rect.x+8,rect.y+8,true);
                room.SelectTeam(game,ERoomTeam::Red); ++step;
            } else if (step==3 && room.DistrictsReady() && room.TeamChoice(1)==ERoomTeam::Blue && seen(TEXT("sabotage-lobby"))) {
                room.Start(game,0,0); ++step;
            } else if (step==4 && seen(TEXT("sabotage-start"))) {
                eliminateGuest(); ++step;
            } else if (step==5 && seen(TEXT("sabotage-down"))) {
                room.Deadline=0; ++step;
            } else if (step==6 && seen(TEXT("sabotage-revived"))) {
                if (room.Stage==ERoomStage::Results) ++step;
                else if (game.sabotage.round==2) {
                    if (game.sabotage.playing() || seen(TEXT("sabotage-draw"))) room.Deadline=0;
                }
                else if (game.sabotage.playing()) eliminateGuest();
                else room.Deadline=0;
            } else if (step==7 && seen(TEXT("sabotage-final"))) {
                room.ReturnToLobby(game); ++step;
            } else if (step==8 && seen(TEXT("sabotage-return"))) {
                room.Start(game,0,0); ++step;
            } else if (step==9 && seen(TEXT("sabotage-rematch"))) return finish();
        } else if (step==1 && room.LocalDistrictReady() && game.mapKind==district::MapKind::Factory &&
                   game.mode==district::Mode::Sabotage && room.HasDistrictSeat(room.LocalId)) {
            pc->PlayedFeedback.Reset(); pc->PlayedFeedbackPitch.Reset();
            room.SelectTeam(game,ERoomTeam::Blue);
            FScreenshotRequest::RequestScreenshot(dir/TEXT("Sabotage-TeamLobby.png"),true,false);
            signal(TEXT("sabotage-lobby")); ++step;
        } else if (step==2 && room.Stage==ERoomStage::Playing && game.sabotage.round==1 &&
                   game.battery.teams[room.LocalId]==1 && game.health==district::maxHealth && game.seconds>110 && game.player.x>0) {
            FScreenshotRequest::RequestScreenshot(dir/TEXT("Sabotage-Factory.png"),true,false);
            signal(TEXT("sabotage-start")); ++step;
        } else if (step==3 && game.waitingToRespawn() && game.sabotage.winner==0 && game.sabotage.wins[0]==1) {
            const int moves=room.NextMove;
            room.Controls(game,1,0,true,true,true,false,-1,false,false,false,false,false,.05f);
            test.TestEqual(TEXT("Guest spectator cannot queue a predicted move"),room.NextMove,moves);
            test.TestEqual(TEXT("Guest feedback distinguishes the lost round"),roundLosses,1);
            FScreenshotRequest::RequestScreenshot(dir/TEXT("Sabotage-Eliminated.png"),true,false);
            signal(TEXT("sabotage-down")); ++step;
        } else if (step==4 && game.sabotage.round==2 && game.sabotage.playing() && game.health==district::maxHealth &&
                   game.respawns==1 && game.sabotage.wins[0]==1 && room.Seats[0].Score==1) {
            test.TestEqual(TEXT("Revival at the new round emits one round start"),roundStarts,1);
            test.TestEqual(TEXT("The first loss was only announced once"),roundLosses,1);
            signal(TEXT("sabotage-revived")); ++step;
        } else if (step==5 && game.sabotage.round==2 && game.sabotage.winner==district::SabotageMatch::draw) {
            test.TestTrue(TEXT("A replicated timeout draws once without giving a point"),draws==1 && game.sabotage.wins[0]==1 && game.sabotage.wins[1]==0);
            const auto countSound=[&](gameaudio::Effect sound) {
                int count=0;
                for (auto played:pc->PlayedFeedback) if (played==sound) ++count;
                return count;
            };
            test.TestTrue(TEXT("The guest controller plays the two starts, loss and draw from its room snapshots exactly once"),
                countSound(gameaudio::MatchStart)==2 && countSound(gameaudio::EnemyScore)==1 && countSound(gameaudio::Draw)==1);
            signal(TEXT("sabotage-draw")); ++step;
        } else if (step==6 && room.Stage==ERoomStage::Results && game.sabotage.winner==0 &&
                   game.sabotage.wins[0]==district::SabotageMatch::target && game.respawns==5 && room.FinalRows[0].Seconds>=0) {
            test.TestEqual(TEXT("The replicated draw was only announced once"),draws,1);
            FScreenshotRequest::RequestScreenshot(dir/TEXT("Sabotage-Results.png"),true,false);
            signal(TEXT("sabotage-final")); ++step;
        } else if (step==7 && room.Stage==ERoomStage::Lobby && !game.sabotage.round) {
            signal(TEXT("sabotage-return")); ++step;
        } else if (step==8 && room.Stage==ERoomStage::Playing && game.sabotage.round==1 &&
                   game.sabotage.wins[0]==0 && game.sabotage.wins[1]==0 && game.respawns==0) {
            signal(TEXT("sabotage-rematch")); ++step;
        } else if (step==9 && room.Stage==ERoomStage::Offline) return finish();
        return false;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarSabotagePairTest,"Mapwar.Online.SabotageRooms",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarSabotagePairTest::RunTest(const FString&) {
    FString dir;
    if (!FParse::Value(FCommandLine::Get(),TEXT("MapwarPairDir="),dir)) return true;
    for (const auto& ctx:GEngine->GetWorldContexts()) if (ctx.World()) {
        if (auto* pc=Cast<AMapwarController>(ctx.World()->GetFirstPlayerController())) {
            ADD_LATENT_AUTOMATION_COMMAND(FMapwarSabotagePair(pc,*this,dir,FParse::Param(FCommandLine::Get(),TEXT("MapwarPairHost"))));
            return true;
        }
    }
    AddError(TEXT("Missing sabotage room controller")); return false;
}
#endif
