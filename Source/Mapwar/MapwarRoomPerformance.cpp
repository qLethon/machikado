#include "MapwarGame.h"
#include "CharacterVertices.h"
#include "ProfilingDebugging/CsvProfiler.h"

#if WITH_DEV_AUTOMATION_TESTS && CSV_PROFILER
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
// Both clients render the same street during both samples. Each role returns to
// its own online spawn for the solo sample so the view and GPU load are comparable.
class FMeasureRoomFrames final : public IAutomationLatentCommand {
    enum class Phase { Setup, SoloReady, Solo, Join, Start, Online, Finish };
    AMapwarController* pc;
    FAutomationTestBase& test;
    FString dir,role,other;
    bool host;
    Phase phase=Phase::Setup;
    double deadline=FPlatformTime::Seconds()+140,ready=0,nextPress=0,pressed=0,turnStart=0,nextProbe=0;
    int edges=0,turn=0,shot=0,beforeShots=0,beforeVisual=0,beforeAmmo=0;
    double firedAt=0,seenAt=0;
    bool awaiting=false,held=false,capturing=false;
    float originalLimit;
    int originalParallel=runner::ParallelVertices.GetValueOnGameThread();
    TArray<double> response;
    TSharedFuture<FString> write;
    void key(EPlayAction action,bool down) {
        pc->InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
            pc->Bindings.Key(action),down ? IE_Pressed : IE_Released,FPlatformTime::Cycles64()));
    }
    void crouch(bool down) { key(EPlayAction::Crouch,down); }
    void warmup(double now) {
        pc->Game.yaw=district::pi*.5f; pc->Game.pitch=0;
        ready=now+2.; edges=turn=shot=0; turnStart=firedAt=seenAt=0; awaiting=held=false; response.Reset();
    }
    bool sampleTurn(double now,const TCHAR* scene) {
        // Warm the same 360-degree sweep before each capture, then record two
        // complete turns. Leave the camera, model detail and simulation identical.
        constexpr double orbit=3.;
        const bool parallel=turn==2;
        if (!turnStart) {
            if (!write.IsReady()) return false;
            runner::ParallelVertices->Set(int(parallel),ECVF_SetByCode);
            turnStart=now;
        }
        const double elapsed=now-turnStart;
        pc->Game.yaw=FMath::UnwindRadians(float(district::pi*(.5+2.*elapsed/orbit)));
        if (elapsed<orbit) return false;
        if (!capturing) {
            const FString mode=parallel ? TEXT("-turn-parallel.csv") : TEXT("-turn-serial.csv");
            FCsvProfiler::Get()->BeginCapture(-1,dir,role+TEXT("-")+scene+mode);
            capturing=true;
        }
        if (elapsed<3.*orbit) return false;
        write=FCsvProfiler::Get()->EndCapture(); capturing=false; turnStart=0;
        pc->Game.yaw=district::pi*.5f;
        ++turn;
        return false;
    }
    bool sampleFire(double now,const TCHAR* scene) {
        auto& g=pc->Game;
        const auto w=shot<5 ? district::Weapon::MachineGun : shot<7 ? district::Weapon::Bazooka : district::Weapon::Grenade;
        const bool online=pc->Room.Stage==ERoomStage::Playing;
        const int id=online ? pc->Room.LocalId : 0;
        if (!firedAt) {
            if (g.weapon!=w) {
                const auto action=pc->Bindings.Weapon(int(w)); key(action,true); key(action,false);
                return false;
            }
            if (g.drawRemaining>0 || g.fireCooldown>0 || g.flash>0 || now<ready) return false;
            g.pitch=.9f;
            beforeShots=g.shots; beforeVisual=pc->Room.VisualShots(g); beforeAmmo=g.ammo[int(w)].loaded;
            firedAt=now; key(EPlayAction::Fire,true);
            return false;
        }
        key(EPlayAction::Fire,false);
        // Rendering has already bound the trail to the gun and cleared muzzleOwner.
        if (!seenAt && g.flash>0 && pc->Room.VisualShots(g)>beforeVisual &&
            std::any_of(g.trails.begin(),g.trails.end(),[w](const auto& t){return t.weapon==w;})) {
            seenAt=now;
            if (district::isLauncher(w)) test.TestTrue(TEXT("A launch displays the owner's projectile with its muzzle flash"),
                std::any_of(g.projectiles.begin(),g.projectiles.end(),[&](const auto& p){return p.owner==id && p.weapon==w;}));
        }
        if (!seenAt || g.shots<=beforeShots) {
            if (now-firedAt<4.) return false;
            test.AddError(FString::Printf(TEXT("%s %s slot %d did not complete: local=%d confirmed=%d ammo=%d"),
                *role,scene,int(w),pc->Room.VisualShots(g)-beforeVisual,g.shots-beforeShots,g.ammo[int(w)].loaded));
            firedAt=seenAt=0; ready=now+.5;
            return ++shot==9;
        }
        test.TestEqual(TEXT("One trigger press consumes one round"),g.ammo[int(w)].loaded,beforeAmmo-1);
        test.TestEqual(TEXT("One trigger press produces one confirmed shot"),g.shots,beforeShots+1);
        test.AddInfo(FString::Printf(TEXT("ROOMFIRE %s %s slot %d local %.1f ms confirmed %.1f ms"),*role,scene,int(w),
            (seenAt-firedAt)*1000,(now-firedAt)*1000));
        ready=now+FMath::Max(.28f,district::weapons[int(w)].interval+.05f); firedAt=seenAt=0;
        return ++shot==9;
    }
    bool sample(double now,const TCHAR* scene) {
        if (now<ready) return false;
        if (turn==3) {
            if (!capturing) {
                if (!write.IsReady()) return false;
                FCsvProfiler::Get()->BeginCapture(-1,dir,role+TEXT("-")+scene+TEXT("-fire.csv"));
                capturing=true;
            }
            if (!sampleFire(now,scene)) return false;
            write=FCsvProfiler::Get()->EndCapture();
            capturing=false;
            return true;
        }
        if (turn) return sampleTurn(now,scene);
        if (!capturing) {
            FCsvProfiler::Get()->BeginCapture(-1,dir,role+TEXT("-")+scene+TEXT(".csv"));
            capturing=true; nextPress=now+.5;
        }
        if (awaiting && (held ? pc->Game.crouch>.02f : pc->Game.crouch<.98f)) {
            response.Add(1000.*(now-pressed)); awaiting=false;
        }
        if (!awaiting && now>=nextPress && edges<10) {
            held=!held; crouch(held); pressed=now; awaiting=true; ++edges;
            nextPress=now+.65;
        }
        if (edges<10 || awaiting || now<nextPress) return false;
        write=FCsvProfiler::Get()->EndCapture(); capturing=false;
        response.Sort();
        test.AddInfo(FString::Printf(TEXT("ROOMPERF %s %s input to first crouch change: median %.1f ms, max %.1f ms (%d edges)"),
            *role,scene,response[response.Num()/2],response.Last(),response.Num()));
        turn=1;
        return false;
    }
    void mark(const TCHAR* name) { FFileHelper::SaveStringToFile(TEXT("ok"),*(dir/(role+name))); }
    bool marked(const TCHAR* name) const { return FPaths::FileExists(dir/(other+name)); }
public:
    FMeasureRoomFrames(AMapwarController* p,FAutomationTestBase& t,FString path,bool master)
        :pc(p),test(t),dir(MoveTemp(path)),role(master ? TEXT("host") : TEXT("guest")),
         other(master ? TEXT("guest") : TEXT("host")),host(master),originalLimit(GEngine->GetMaxFPS()) {}
    bool Update() override {
        const double now=FPlatformTime::Seconds();
        auto& room=pc->Room;
        auto& game=pc->Game;
        if (now>deadline) {
            test.AddError(FString::Printf(TEXT("Room performance sample timed out (%s phase %d, edges %d)"),*role,int(phase),edges));
            if (capturing) FCsvProfiler::Get()->EndCapture();
            crouch(false); room.Leave(); GEngine->SetMaxFPS(originalLimit);
            runner::ParallelVertices->Set(originalParallel,ECVF_SetByCode); return true;
        }
        switch (phase) {
        case Phase::Setup:
            GEngine->SetMaxFPS(120);
            game.mode=district::Mode::Explore;
            game.start(host ? 39.f : 41.f,host ? -35.f : -33.f);
            pc->SwitchInput(); mark(TEXT("-solo-ready")); phase=Phase::SoloReady; break;
        case Phase::SoloReady:
            if (marked(TEXT("-solo-ready"))) { warmup(now); phase=Phase::Solo; }
            break;
        case Phase::Solo:
            if (sample(now,TEXT("solo"))) { mark(TEXT("-solo-done")); phase=Phase::Join; }
            break;
        case Phase::Join: {
            if (!marked(TEXT("-solo-done")) || !write.IsReady()) break;
            FString invite;
            if (!host && !FFileHelper::LoadFileToString(invite,*(dir/TEXT("perf-invite")))) break;
            room.Open(host,invite); game.screen=district::Screen::Map;
            phase=Phase::Start; break;
        }
        case Phase::Start:
            if (host && room.Stage==ERoomStage::Lobby) {
                const FString ticket=dir/TEXT("perf-invite");
                if (!FPaths::FileExists(ticket)) FFileHelper::SaveStringToFile(room.Invite,*ticket);
                if (room.Seats.Num()==2 && room.DistrictsReady()) {
                    room.SetLobbyRules(game,district::Mode::Explore,10); room.Start(game,39,-35);
                }
            }
            if (room.Stage!=ERoomStage::Playing) break;
            if (host) {
                if (!marked(TEXT("-route-ready"))) break;
            } else {
                const bool relay=FPlatformMisc::GetEnvironmentVariable(TEXT("MAPWAR_RELAY_ONLY"))==TEXT("1");
                const bool correct=relay ? (room.PathKind==TEXT("RELAY") || room.PathKind==TEXT("REGIONAL")) : room.PathKind==TEXT("DIRECT");
                if (!correct) {
                    if (now>=nextProbe) {
                        FPlatformProcess::WritePipe(room.WritePipe,TEXT("PATH 0 selected"));
                        nextProbe=now+.25;
                    }
                    break;
                }
                test.AddInfo(FString::Printf(TEXT("ROOMPERF measured route %s, RTT %.1f ms"),*room.PathKind,room.PathRttUs*.001));
                mark(TEXT("-route-ready"));
            }
            pc->SwitchInput(); warmup(now); phase=Phase::Online;
            break;
        case Phase::Online:
            if (sample(now,TEXT("online"))) { mark(TEXT("-online-done")); phase=Phase::Finish; }
            break;
        case Phase::Finish:
            if (!marked(TEXT("-online-done")) || !write.IsReady()) break;
            room.Leave(); game.screen=district::Screen::Start; pc->SwitchInput(); GEngine->SetMaxFPS(originalLimit);
            runner::ParallelVertices->Set(originalParallel,ECVF_SetByCode);
            return true;
        }
        return false;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarRoomPerformance,"Mapwar.Live.RoomPerformance",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarRoomPerformance::RunTest(const FString&) {
    FString dir;
    if (!FParse::Value(FCommandLine::Get(),TEXT("MapwarPairDir="),dir)) {
        AddError(TEXT("Start this paired benchmark through Play-UE.cmd -Test -Suite Mapwar.Live.RoomPerformance"));
        return false;
    }
    auto* world=GEngine->GameViewport->GetWorld();
    auto* pc=Cast<AMapwarController>(world->GetFirstPlayerController());
    if (!TestNotNull(TEXT("Local player"),pc)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FMeasureRoomFrames(pc,*this,dir,FParse::Param(FCommandLine::Get(),TEXT("MapwarPairHost"))));
    return true;
}
#endif
