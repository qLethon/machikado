#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

// Alternate the old ordered path and the expedited path on the same live
// connection. Every measured press must damage the other human seat.
class FMeasureShotConfirmation final : public IAutomationLatentCommand {
    AMapwarController& pc;
    FAutomationTestBase& test;
    FString folder,expectedPath;
    bool host,opened=false,positioned=false;
    double deadline=FPlatformTime::Seconds()+75,next=0,press=0,visible=0,accepted=0,marker=0,snapshot=0,lastProbe=0;
    float limit;
    int sample=0,shots=0,hits=0;
    int motionPass=0;
    double motionStart=0,lastPositionTime=0;
    float originX=0,lastX=0;
    TArray<double> intervals;
    void measurePositionUpdates(double now) {
        auto& room=pc.Room;
        const float x=room.Seats[0].Position.x;
        room.UseCombatDatagrams=motionPass==1;
        if (!motionStart) { motionStart=now; lastX=x; }
        if (x!=lastX && now-motionStart>.25) {
            if (lastPositionTime) intervals.Add(1000.*(now-lastPositionTime));
            lastPositionTime=now;
        }
        lastX=x;
        if (now-motionStart<2.25) return;
        if (test.TestTrue(TEXT("The guest observes the moving host throughout the sample"),intervals.Num()>=10)) {
            intervals.Sort();
            test.AddInfo(FString::Printf(TEXT("MOTION_INTERVAL %s %s samples=%d median_ms=%.2f p95_ms=%.2f"),
                *room.PathKind,motionPass ? TEXT("fast") : TEXT("full"),intervals.Num(),
                intervals[intervals.Num()/2],intervals[FMath::CeilToInt(intervals.Num()*.95)-1]));
        }
        intervals.Reset(); motionStart=lastPositionTime=0;
        if (++motionPass==2) {
            FFileHelper::SaveStringToFile(TEXT("ok"),*(folder/TEXT("motion-done")));
            GEngine->SetMaxFPS(120);
            next=now+.5;
        }
    }
    void trigger(bool down) {
        pc.InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
            pc.Bindings.Key(EPlayAction::Fire),down ? IE_Pressed : IE_Released,FPlatformTime::Cycles64()));
    }
    bool finish() {
        trigger(false); pc.Room.UseCombatDatagrams=true; pc.Room.Leave();
        pc.Game.screen=district::Screen::Start; pc.SwitchInput(); GEngine->SetMaxFPS(limit);
        return true;
    }
public:
    FMeasureShotConfirmation(AMapwarController& controller,FAutomationTestBase& t,FString dir)
        :pc(controller),test(t),folder(MoveTemp(dir)),expectedPath(TEXT("DIRECT")),
         host(FParse::Param(FCommandLine::Get(),TEXT("MapwarPairHost"))),limit(GEngine->GetMaxFPS()) {
        if (FParse::Param(FCommandLine::Get(),TEXT("MapwarExpectRelay")))
            expectedPath=FPlatformMisc::GetEnvironmentVariable(TEXT("MAPWAR_REGIONAL_RELAY")).IsEmpty() ? TEXT("RELAY") : TEXT("REGIONAL");
    }
    bool Update() override {
        auto& room=pc.Room;
        auto& game=pc.Game;
        const double now=FPlatformTime::Seconds();
        const FString ticket=folder/TEXT("perf-invite");
        if (now>deadline || (press && now-press>3.)) {
            test.AddError(FString::Printf(TEXT("Shot measurement timed out: sample %d, path %s, shots %d, hits %d, marker %d, stage %d"),
                sample,*room.PathKind,game.shots,game.hits,int(marker>0),int(room.Stage)));
            return finish();
        }
        if (!opened) {
            FString code;
            if (!host && !FFileHelper::LoadFileToString(code,*ticket)) return false;
            GEngine->SetMaxFPS(240); room.Open(host,code); opened=true; game.screen=district::Screen::Map;
            return false;
        }
        if (host && room.Stage==ERoomStage::Lobby) {
            if (!FPaths::FileExists(ticket)) FFileHelper::SaveStringToFile(room.Invite,*ticket);
            if (room.Seats.Num()!=2 || !room.DistrictsReady()) return false;
            room.SetLobbyRules(game,district::Mode::FreeForAll,10);
            room.Start(game,39,-35);
            auto& shooter=room.Runners[1].Sim;
            auto& target=room.Runners[0].Sim;
            shooter.player=game.roadSpawn(39,-35);
            // Both actors occupy the same clear ground lane for the whole test.
            for (int i=0;i<8;++i) {
                const float angle=i*district::pi*.25f;
                auto p=shooter.player; p.x+=3.f*std::cos(angle); p.y+=3.f*std::sin(angle);
                p.z=game.floorZ(p.x,p.y)+district::eyeHeight(0);
                if (game.free(p.x,p.y) && game.clear(shooter.player,p)) { target.player=p; positioned=true; break; }
            }
            if (!positioned) { test.AddError(TEXT("No clear firing lane at the test spawn")); return finish(); }
            originX=target.player.x;
            room.Snapshot(game); pc.SwitchInput();
        }
        if (host) {
            if (FPaths::FileExists(folder/TEXT("shots-done"))) return finish();
            if (positioned && room.Runners.Contains(0)) {
                auto& target=room.Runners[0].Sim;
                target.health=district::maxHealth;
                if (motionPass==0) {
                    if (!motionStart) motionStart=now;
                    target.player.x=originX+.35f*float(std::sin((now-motionStart)*3.));
                    if (FPaths::FileExists(folder/TEXT("motion-done"))) {
                        target.player.x=originX; motionPass=2; GEngine->SetMaxFPS(120);
                    }
                }
            }
            return false;
        }
        if (room.Stage!=ERoomStage::Playing) return false;
        if (now-lastProbe>.2) {
            FPlatformProcess::WritePipe(room.WritePipe,TEXT("PATH 0 selected")); lastProbe=now;
        }
        if (!positioned) { pc.SwitchInput(); positioned=true; next=now+2.; }
        if (motionPass<2) {
            if (now>=next && room.PathKind==expectedPath && room.Seats.Contains(0)) measurePositionUpdates(now);
            return false;
        }
        if (!press) {
            if (now<next || room.PathKind!=expectedPath || !room.Seats.Contains(0)) return false;
            auto target=room.Seats[0].Position; target.z-=.55f; game.face(target);
            room.UseCombatDatagrams=(sample%2)==0;
            shots=game.shots; hits=game.hits;
            press=now; trigger(true); return false;
        }
        trigger(false);
        if (!visible && game.flash>0) visible=now;
        if (!accepted && game.shots>shots) accepted=now;
        if (!snapshot && room.Seats[room.LocalId].Shots>shots) snapshot=now;
        if (!marker && std::any_of(game.impacts.begin(),game.impacts.end(),[&](const auto& hit){
            return hit.attacker==room.LocalId && hit.victim==0 && hit.serial>sample;
        })) marker=now;
        if (!visible || !accepted || !marker || !snapshot || game.hits<=hits) return false;
        test.TestEqual(TEXT("Each measured shot hit the host exactly once"),game.hits,hits+1);
        test.TestEqual(TEXT("Each press produced one authoritative shot"),game.shots,shots+1);
        test.AddInfo(FString::Printf(TEXT("SHOT_TIMING %s %s sample=%d local=%.1f accepted=%.1f hit=%.1f snapshot=%.1f rtt=%.1f"),
            *room.PathKind,room.UseCombatDatagrams ? TEXT("fast") : TEXT("ordered"),sample,(visible-press)*1000.,
            (accepted-press)*1000.,(marker-press)*1000.,(snapshot-press)*1000.,room.PathRttUs*.001));
        press=visible=accepted=marker=snapshot=0; next=now+.25;
        if (++sample<26) return false;
        FFileHelper::SaveStringToFile(TEXT("ok"),*(folder/TEXT("shots-done")));
        return finish();
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarShotConfirmation,"Mapwar.Live.ShotConfirmation",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarShotConfirmation::RunTest(const FString&) {
    FString dir;
    if (!FParse::Value(FCommandLine::Get(),TEXT("MapwarPairDir="),dir)) {
        AddError(TEXT("Run Play-UE.cmd -Test -Suite Mapwar.Live.ShotConfirmation")); return false;
    }
    auto* pc=Cast<AMapwarController>(GEngine->GameViewport->GetWorld()->GetFirstPlayerController());
    if (!TestNotNull(TEXT("Local player"),pc)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FMeasureShotConfirmation(*pc,*this,dir));
    return true;
}
#endif
