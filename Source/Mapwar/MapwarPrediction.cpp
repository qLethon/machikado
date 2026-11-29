#include "MapwarRoom.h"
#include "Misc/CommandLine.h"

namespace {
enum EMoveBits {
    Sprint=1, Crouch=2, Jump=4, Flight=8, Ascend=16, Zoom=32,
    Trigger=64, Heavy=128, Reload=256, Fired=512
};
constexpr int BatchSize=16;
bool Uint(const FString& s,int& value,int limit) {
    return LexTryParseString(value,*s) && value>=0 && value<=limit;
}
bool Real(const FString& s,float& value,float limit) {
    return LexTryParseString(value,*s) && FMath::IsFinite(value) && FMath::Abs(value)<=limit;
}
bool SameSimulation(const district::Runner& a,const district::Runner& b) {
    auto close=[](double x,double y){return FMath::Abs(x-y)<.00002;};
    auto point=[&](district::Point x,district::Point y){return close(x.x,y.x) && close(x.y,y.y) && close(x.z,y.z);};
    if (!point(a.player,b.player) || !point(a.lastWalkableEye,b.lastWalkableEye) || !point(a.blastVelocity,b.blastVelocity) ||
        !close(a.crouch,b.crouch) || !close(a.verticalSpeed,b.verticalSpeed) || !close(a.lastWalkableCrouch,b.lastWalkableCrouch) ||
        !close(a.blastRecovery,b.blastRecovery) || !close(a.padMotion.vx,b.padMotion.vx) || !close(a.padMotion.vy,b.padMotion.vy) ||
        !close(a.padMotion.steering,b.padMotion.steering) || a.flying!=b.flying || a.airborne!=b.airborne || a.usedAirJump!=b.usedAirJump ||
        a.weapon!=b.weapon || a.loadout!=b.loadout || a.previousWeapon!=b.previousWeapon || a.spinning!=b.spinning || a.heavySwing!=b.heavySwing ||
        !close(a.drawRemaining,b.drawRemaining) || !close(a.fireCooldown,b.fireCooldown) ||
        !close(a.gatling.heat,b.gatling.heat) || !close(a.gatling.warmRemaining,b.gatling.warmRemaining) ||
        a.gatling.overheated!=b.gatling.overheated || !close(a.accuracy.scopeTime,b.accuracy.scopeTime) ||
        !close(a.accuracy.burstRecovery,b.accuracy.burstRecovery) || a.accuracy.burstShots!=b.accuracy.burstShots) return false;
    for (size_t i=1;i<a.ammo.size();++i) if (a.ammo[i].loaded!=b.ammo[i].loaded || a.ammo[i].reserve!=b.ammo[i].reserve ||
        !close(a.ammo[i].reloading,b.ammo[i].reloading)) return false;
    return true;
}
}

void FMapwarRoom::ResetMoves() {
    Moves.Reset(); LastFullState.Reset(); NextMove=SentMove=AckMove=0; LastControlTime=0;
    HostRemainder=MoveRemainder=0; SampledFlags=PartialMicros=0; LongMove=false; LastLocalStep=PartialStep={};
}

void FMapwarRoom::Step(district::Runner& sim,const district::Round& game,const FMove& m) {
    sim.yaw=m.Yaw; sim.pitch=m.Pitch;
    if (m.Slot) sim.equip(static_cast<district::Weapon>(m.Slot-1));
    if (m.Flags&Reload) sim.reload(sim.weapon);
    if (m.Flags&Flight && game.mode==district::Mode::Explore) sim.setFlight(game,!sim.flying);
    if (m.Flags&Jump) sim.jump();
    sim.setGatlingTrigger(m.Flags&Trigger);
    sim.move(game,m.Micros*.000001f,m.Axes/3-1,m.Axes%3-1,m.Flags&Sprint,m.Flags&Crouch,m.Flags&Ascend,m.Flags&Zoom);
}

void FMapwarRoom::PredictedShot(district::Round& game,FMove& m,bool replay) {
    if (!(m.Flags&Trigger) || !game.readyToFire() || (replay && !(m.Flags&Fired))) return;
    game.startShot(game.weapon,m.Flags&Heavy);
    if (replay) return;
    ++LocalShots;
    m.Flags|=Fired; m.Origin=game.player;
    if (district::isLauncher(game.weapon)) {
        auto shot=district::launchToy(-m.Seq,LocalId,game.weapon,game.player,game.aim(),game.loadout[int(game.weapon)]);
        shot.ownerLife=game.respawns;
        game.projectiles.push_back(shot);
        game.addTrail(LocalId,shot.position,district::along(shot.position,game.aim(),.55f),shot.weapon,shot.serial);
        return;
    }
    std::array<district::Runner,district::maxPlayers> targets{};
    district::Participants visible{};
    for (const auto& pair:Seats) if (pair.Key!=LocalId) {
        auto& target=targets[pair.Key];
        target.player=pair.Value.Position; target.crouch=pair.Value.Crouch;
        target.protection=pair.Value.Protection; target.health=pair.Value.Health;
        visible[pair.Key]=&target;
    }
    game.traceWeapon(LocalId,game,visible);
}

void FMapwarRoom::Predict(district::Round& game,float dt,float forward,float right,int flags,int slot) {
    const double now=FPlatformTime::Seconds();
    if (dt<0) dt=LastControlTime ? float(now-LastControlTime) : 1.f/60;
    LastControlTime=now;
    const int axes=(FMath::Clamp(FMath::RoundToInt(forward),-1,1)+1)*3+FMath::Clamp(FMath::RoundToInt(right),-1,1)+1;
    MoveRemainder+=FMath::Clamp(double(dt),0.,.1)*1.e6;
    const bool action=slot || (flags&(Jump|Flight|Reload)) ||
        ((flags^SampledFlags)&(Trigger|Heavy));
    const int priorFlags=SampledFlags;
    SampledFlags=flags;
    // Ordinary motion uses a fixed clock. An input edge splits that tick at the
    // sampled microsecond; it never grants extra simulation time on the host.
    bool pending=action;
    constexpr int maxPending=8*MoveHz;
    while (MoveRemainder>=MoveMicros && Moves.Num()<maxPending) {
        MoveRemainder-=MoveMicros;
        const bool atEdge=pending && MoveRemainder<1.;
        const int held=pending && !atEdge ? (flags&~(Jump|Flight|Reload|Trigger|Heavy))|(priorFlags&(Trigger|Heavy)) : flags;
        const int tickMicros=int(MoveMicros)+int(LongMove);
        QueueMove(game,tickMicros-PartialMicros,axes,held,atEdge ? slot : 0,now,
            MoveRemainder<MoveMicros && (!pending || atEdge));
        LongMove=!LongMove;
        LastLocalStep=PartialStep;
        PartialStep={};
        PartialMicros=0;
        if (atEdge) {pending=false; flags&=~(Jump|Flight|Reload);slot=0;}
    }
    if (pending && Moves.Num()<maxPending) {
        const int tickMicros=int(MoveMicros)+int(LongMove);
        const int elapsed=FMath::Min(tickMicros-1,FMath::Max(PartialMicros+1,int(MoveRemainder+(LongMove ? .5 : 0.))));
        if (elapsed>PartialMicros) {
            QueueMove(game,elapsed-PartialMicros,axes,flags,slot,now,true);
            PartialMicros=elapsed;
        }
    }
    if (Moves.Num()>=maxPending) {MoveRemainder=0;PartialMicros=0;PartialStep={};}
}

void FMapwarRoom::QueueMove(district::Round& game,int micros,int axes,int flags,int slot,double now,bool endOfFrame) {
    FMove m{++NextMove,micros,axes,flags,slot,ViewId,
        FMath::RoundToFloat(game.yaw*10000.f)/10000.f,FMath::RoundToFloat(game.pitch*10000.f)/10000.f};
    const float yaw=game.yaw,pitch=game.pitch;
    const auto previous=game.player;
    Step(game,game,m); PredictedShot(game,m,false);
    PartialStep=district::along(PartialStep,district::difference(game.player,previous),1.f);
    m.Result=static_cast<const district::Runner&>(game);
    game.yaw=yaw; game.pitch=pitch;
    Moves.Add(m);
    const bool edge=axes!=LastMovement.X || flags!=LastMovement.Y || slot || (m.Flags&Fired);
    const bool active=axes!=4 || flags || game.airborne || game.yaw!=LastYaw || game.pitch!=LastPitch;
    const int count=NextMove-SentMove;
    if (!edge && count<BatchSize && (!endOfFrame || (!active && now-LastSent<.12))) return;
    const int first=Moves.Num()-count;
    const auto batch=EncodeMoves(game.respawns,first);
    if ((m.Flags&Fired) && UseCombatDatagrams) {
        // Include preceding input so a shot can pass a delayed movement packet
        // while the host still simulates every control in sequence.
        const int backup=FMath::Max(0,Moves.Num()-BatchSize);
        Send(0,backup==first ? batch : EncodeMoves(game.respawns,backup),true);
    }
    Send(0,batch);
    SentMove=NextMove; LastSent=now; LastMovement={axes,flags,0}; LastYaw=yaw; LastPitch=pitch;
}

FString FMapwarRoom::EncodeMoves(int life,int first) const {
    FString batch=FString::Printf(TEXT("MOVES %d %d %d"),RoundId,life,Moves[first].Seq);
    for (int i=first;i<Moves.Num();++i) {
        const auto& cmd=Moves[i];
        if (i>first) {
            const auto& last=Moves[i-1];
            if (cmd.Axes==last.Axes && cmd.Flags==last.Flags && cmd.Slot==last.Slot &&
                cmd.Yaw==last.Yaw && cmd.Pitch==last.Pitch && (!(cmd.Flags&Fired) || cmd.View==last.View)) {
                batch+=FString::Printf(TEXT(" -%d"),cmd.Micros);
                continue;
            }
        }
        batch+=FString::Printf(TEXT(" %d %d %d %d %.4f %.4f %d"),cmd.Micros,cmd.Axes,cmd.Flags,cmd.Slot,
            cmd.Yaw,cmd.Pitch,(cmd.Flags&Fired) ? cmd.View : 0);
    }
    return batch;
}

void FMapwarRoom::ReadMoves(district::Round& game,int peer,FRunner& r,const TArray<FString>& w) {
    static const bool timeShots=FParse::Param(FCommandLine::Get(),TEXT("MapwarMeasureShots"));
    const double received=timeShots ? FPlatformTime::Seconds() : 0;
    int first;
    if (w.Num()<11 || w.Num()>4+7*BatchSize || !Uint(w[3],first,MAX_int32-BatchSize)) return;
    const bool newLife=r.MoveLife!=r.Sim.respawns;
    const int expected=newLife ? 1 : r.MoveAck+1;
    if (!first || expected-first>=BatchSize || first-expected>=BatchSize) return;
    TArray<FMove,TInlineAllocator<BatchSize>> batch;
    for (int k=4;k<w.Num();) {
        if (batch.Num()==BatchSize) return;
        FMove m;
        if (w[k].StartsWith(TEXT("-")) && batch.Num()) {
            m=batch.Last();
            if (!Uint(w[k].Mid(1),m.Micros,100000) || !m.Micros) return;
            ++k;
        } else {
            if (k+7>w.Num() || !Uint(w[k],m.Micros,100000) || !m.Micros || !Uint(w[k+1],m.Axes,8) ||
                !Uint(w[k+2],m.Flags,1023) || !Uint(w[k+3],m.Slot,int(district::weapons.size())) ||
                !Real(w[k+4],m.Yaw,3.15f) || !Real(w[k+5],m.Pitch,1.5f) || !Uint(w[k+6],m.View,MAX_int32)) return;
            k+=7;
        }
        m.Seq=first+batch.Num();
        batch.Add(m);
    }
    auto& Net=PeerNetwork.FindOrAdd(peer);
    if (Net.PendingGapRound!=RoundId || Net.PendingGapLife!=r.Sim.respawns) {
        Net.PendingGapExpected=0;
        Net.PendingGapRound=RoundId;
        Net.PendingGapLife=r.Sim.respawns;
    }
    if (first>expected) {
        // A valid later command arrived first. Delay/reordering can cause this without packet loss.
        if (Net.PendingGapExpected!=expected) {
            ++Net.AppMoveGapEvents;
            Net.PendingGapExpected=expected;
            const double Time=FPlatformTime::Seconds();
            if (Process.IsValid() && Time-Net.LastGapEventAt>=10.) {
                UE_LOG(LogTemp,Display,TEXT("MAPWAR_NET_EVENT role=host peer=%d session_s=%.1f event=app_move_gap expected=%d first=%d"),
                    peer,Started>0 ? FMath::Max(0.,Time-Started) : 0.,expected,first);
                Net.LastGapEventAt=Time;
            }
        }
        return;
    }
    if (batch.Last().Seq<expected) { ++Net.AppMoveDuplicateBatches; return; }
    if (Net.PendingGapExpected==expected) {
        ++Net.AppMoveGapRecoveredEvents;
        Net.PendingGapExpected=0;
    }
    const double now=FPlatformTime::Seconds();
    r.Budget=newLife ? .20 : FMath::Min(.35,r.Budget+now-r.BudgetTime);
    r.BudgetTime=r.LastInput=now;
    r.MoveLife=r.Sim.respawns;
    for (const auto& m:batch) {
        if (m.Seq<expected) continue;
        r.MoveAck=m.Seq;
        // Client durations never grant more simulation time than the host's clock.
        const double seconds=m.Micros*1.e-6;
        if (seconds>r.Budget) continue;
        r.Budget-=seconds;
        r.Forward=m.Axes/3-1; r.Right=m.Axes%3-1; r.Sprint=m.Flags&Sprint; r.Crouch=m.Flags&Crouch;
        r.Ascend=m.Flags&Ascend; r.Zoom=m.Flags&Zoom;
        r.HeavyHeld=m.Flags&Heavy; r.TriggerLife=(m.Flags&Trigger) ? r.MoveLife : -1;
        Step(r.Sim,game,m);
        if (m.Flags&Trigger) {
            if ((m.Flags&Fired) && r.Sim.readyToFire()) {
                Fire(game,peer,r.MoveLife,m.Yaw,m.Pitch,m.View,m.Seq);
                if (timeShots) UE_LOG(LogTemp,Display,TEXT("SHOT_HOST move=%d validate_and_reply_ms=%.3f"),m.Seq,(FPlatformTime::Seconds()-received)*1000.);
            }
            else if (r.Sim.weapon==district::Weapon::Gatling) r.Sim.readyToFire();
        }
        if (Stage!=ERoomStage::Playing || r.Sim.respawns!=r.MoveLife || r.Sim.waitingToRespawn()) break;
    }
}

void FMapwarRoom::SendCorrection(int peer,FRunner& r) {
    const auto& s=r.Sim;
    const int bits=int(s.airborne) | (int(s.usedAirJump)<<1) | (int(s.flying)<<2) | (int(s.spinning)<<3) | (int(s.heavySwing)<<4);
    FString state=FString::Printf(TEXT("%.5f %.5f %.5f %.6f %.6f %d %.5f %.5f %.5f %.6f %.5f %.5f %.6f %.5f %.5f %.5f %.6f %d %d %.6f %.6f"),
        s.player.x,s.player.y,s.player.z,s.crouch,s.verticalSpeed,bits,
        s.blastVelocity.x,s.blastVelocity.y,s.blastVelocity.z,s.blastRecovery,s.padMotion.vx,s.padMotion.vy,s.padMotion.steering,
        s.lastWalkableEye.x,s.lastWalkableEye.y,s.lastWalkableEye.z,s.lastWalkableCrouch,int(s.weapon),
        s.previousWeapon ? int(*s.previousWeapon)+1 : 0,s.drawRemaining,s.fireCooldown);
    for (size_t i=1;i<s.ammo.size();++i)
        state+=FString::Printf(TEXT(" %d %d %.6f"),s.ammo[i].loaded,s.ammo[i].reserve,s.ammo[i].reloading);
    if (GatlingStatePeers.Contains(peer))
        state+=FString::Printf(TEXT(" %.6f %.6f %d"),s.gatling.heat,s.gatling.warmRemaining,int(s.gatling.overheated));
    if (AccuracyPeers.Contains(peer))
        state+=FString::Printf(TEXT(" %.6f %.6f %d"),s.accuracy.scopeTime,s.accuracy.burstRecovery,s.accuracy.burstShots);
    const int ack=s.respawns==r.MoveLife ? r.MoveAck : 0;
    if (r.CorrectionLife!=s.respawns || state!=r.LastCorrection) {
        Send(peer,FString::Printf(TEXT("STATE %d %d %d "),RoundId,s.respawns,ack)+state);
        r.LastCorrection=MoveTemp(state);
        r.CorrectionLife=s.respawns;
    } else if (ack!=r.CorrectionAck) Send(peer,FString::Printf(TEXT("ACK %d %d %d"),RoundId,s.respawns,ack));
    r.CorrectionAck=ack;
}

void FMapwarRoom::Correct(district::Round& game,const TArray<FString>& record) {
    int round,life,ack,bits,weapon,previous;
    const bool shortAck=record[0]==TEXT("ACK");
    const auto& w=shortAck ? LastFullState : record;
    const int afterAmmo=25+3*(int(game.ammo.size())-1);
    if ((shortAck && record.Num()!=4) || (w.Num()!=afterAmmo && w.Num()!=afterAmmo+3 && w.Num()!=afterAmmo+6) ||
        !Uint(record[1],round,MAX_int32) || round!=RoundId || !Uint(record[2],life,MAX_int32) || life!=game.respawns ||
        !Uint(record[3],ack,SentMove) || ack<AckMove) return;
    auto base=static_cast<const district::Runner&>(game);
    const float extent=game.worldExtent()+1;
    float draw;
    if (!Real(w[4],base.player.x,extent) || !Real(w[5],base.player.y,extent) || !Real(w[6],base.player.z,1000) ||
        !Real(w[7],base.crouch,1) || !Real(w[8],base.verticalSpeed,100) || !Uint(w[9],bits,31) ||
        !Real(w[10],base.blastVelocity.x,100) || !Real(w[11],base.blastVelocity.y,100) || !Real(w[12],base.blastVelocity.z,100) ||
        !Real(w[13],base.blastRecovery,10) || !Real(w[14],base.padMotion.vx,100) || !Real(w[15],base.padMotion.vy,100) ||
        !Real(w[16],base.padMotion.steering,1) || !Real(w[17],base.lastWalkableEye.x,extent) ||
        !Real(w[18],base.lastWalkableEye.y,extent) || !Real(w[19],base.lastWalkableEye.z,1000) || !Real(w[20],base.lastWalkableCrouch,1) ||
        !Uint(w[21],weapon,int(district::weapons.size())-1) || !Uint(w[22],previous,int(district::weapons.size())) ||
        !Real(w[23],draw,10) || !Real(w[24],base.fireCooldown,10)) return;
    base.airborne=bits&1; base.usedAirJump=bits&2; base.flying=bits&4; base.spinning=bits&8; base.heavySwing=bits&16;
    base.weapon=static_cast<district::Weapon>(weapon); base.drawRemaining=draw;
    base.previousWeapon.reset();
    if (previous) base.previousWeapon=static_cast<district::Weapon>(previous-1);
    for (int i=1;i<int(base.ammo.size());++i) {
        const int k=25+3*(i-1);
        const auto& spec=base.ammoSpec(static_cast<district::Weapon>(i));
        if (!Uint(w[k],base.ammo[i].loaded,spec.capacity) || !Uint(w[k+1],base.ammo[i].reserve,spec.reserve) ||
            !Real(w[k+2],base.ammo[i].reloading,spec.reloadSeconds+.001f)) return;
    }
    if (w.Num()>afterAmmo) {
        int locked;
        const auto& heat=base.weaponBehavior(district::Weapon::Gatling).heat;
        if (!Real(w[afterAmmo],base.gatling.heat,heat.limit) || base.gatling.heat<0 ||
            !Real(w[afterAmmo+1],base.gatling.warmRemaining,heat.retainedSeconds) || base.gatling.warmRemaining<0 ||
            !Uint(w[afterAmmo+2],locked,1)) return;
        base.gatling.overheated=locked!=0;
    }
    if (w.Num()==afterAmmo+6) {
        auto& a=base.accuracy;
        const auto& machineGun=base.weaponBehavior(district::Weapon::MachineGun);
        const float focus=base.weaponBehavior(district::Weapon::Rifle).focusSeconds;
        if (!Real(w[afterAmmo+3],a.scopeTime,std::max(1.f,focus)) ||
            (a.scopeTime<0 && a.scopeTime!=-1) || a.scopeTime>focus+.000001f ||
            !Real(w[afterAmmo+4],a.burstRecovery,machineGun.burstRecovery) || a.burstRecovery<0 ||
            !Uint(w[afterAmmo+5],a.burstShots,machineGun.burstLimit)) return;
    }
    if (!shortAck) LastFullState=record;
    AckMove=ack;
    const auto* predicted=Moves.FindByPredicate([ack](const FMove& m){return m.Seq==ack;});
    const bool matched=predicted && SameSimulation(predicted->Result,base);
    Moves.RemoveAll([ack](const FMove& m){return m.Seq<=ack;});
    game.projectiles.erase(std::remove_if(game.projectiles.begin(),game.projectiles.end(),
        [ack](const district::ToyProjectile& shot){return shot.serial<0 && -shot.serial<=ack;}),game.projectiles.end());
    if (matched) return;
    ++PeerNetwork.FindOrAdd(0).PredictionCorrections;
    static_cast<district::Runner&>(game)=base;
    for (auto& m:Moves) {
        Step(game,game,m); PredictedShot(game,m,true);
        m.Result=static_cast<const district::Runner&>(game);
    }
    game.yaw=base.yaw; game.pitch=base.pitch; game.flash=base.flash; game.distanceWalked=base.distanceWalked;
}
