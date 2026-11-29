#include "CharacterMotion.h"
#include <algorithm>
#include <cmath>

namespace motion {
using district::Weapon;
const char* weaponName(Weapon weapon) {
    static constexpr const char* names[]={"Spade","MachineGun","Shotgun","Rifle","Gatling","Bazooka","Grenade"};
    return names[int(weapon)];
}
void Track::play(const std::string& next,float dt,float start) {
    time=name==next ? time+dt : start;
    name=next;
}
void Player::reset() { *this={}; }

static const char* direction(float forward,float right) {
    static constexpr const char* names[]={"F","FR","R","BR","B","BL","L","FL"};
    const int sector=int(std::lround(std::atan2(right,forward)*1.273239545f));
    return names[(sector+8)%8];
}
static std::string usePose(const Input& i,bool moving) {
    if (i.air) return "AirUse";
    const bool low=i.crouch>.45f;
    if (!moving) return low ? "LowUse" : "";
    const std::string gait=low ? "Low" : (i.sprint || i.speed>5.4f ? "Run" : "Walk");
    const std::string dir=direction(i.forward,i.right);
    if (gait=="Walk" && dir=="F") return "WalkUse";
    if (gait=="Walk" && (dir=="L" || dir=="R")) return "Side"+dir+"Use";
    if (low && dir=="F") return "LowMoveUse";
    return gait+dir+"Use";
}
const Frame& Player::advance(const Bank& bank,const Input& i,float dt) {
    if (started && (i.life<prior.life || i.shots<prior.shots)) reset();
    dt=std::clamp(dt,0.f,.15f);
    const auto w=i.weapon;
    const std::string prefix=std::string(weaponName(w))+"_";
    const bool moving=i.speed>.45f, low=i.crouch>.45f;
    const bool sprint=moving && i.sprint && !low && !i.air;
    const bool wasSprint=prior.sprint && prior.speed>.45f && prior.crouch<=.45f && !prior.air;
    const bool switched=started && i.armed && prior.armed && w!=prior.weapon;
    const bool revived=started && i.life!=prior.life;
    swingSound=false;
    swingContact=false;
    if (!i.armed || switched || revived || i.health<=0) swingSoundPending=swingContactPending=false;
    const bool fired=i.armed && started && !revived && i.shots>prior.shots;
    auto length=[&](const std::string& id) { return bank.clips.at(id).duration; };
    auto bodyEvent=[&](const std::string& name,float limit=10.f) {
        transition=name;transitionClock=0;transitionLeft=std::min(limit,length(name));
    };
    auto armEvent=[&](const std::string& name,const std::string& next={},float limit=10.f) {
        action=name;follow=next;actionClock=0;actionLeft=std::min(length(name),limit);
    };
    auto spadeEvent=[&](const std::string& name,float duration) {
        armEvent(name);
        actionLeft=duration;
    };
    constexpr float spadeCycle=district::heavySwingInterval;
    transitionLeft-=dt;transitionClock+=dt;actionLeft-=dt;actionClock+=dt;
    // Carry elapsed time across melee sections even on a slow render frame.
    while (i.armed && !switched && !revived && w==Weapon::Spade && actionLeft<=0 &&
           (action=="Spade_Windup" || action=="Spade_Swoosh")) {
        const float overrun=-actionLeft;
        if (action=="Spade_Windup") spadeEvent("Spade_Swoosh",spadeCycle*.27f);
        else spadeEvent("Spade_Recover",spadeCycle*.25f);
        actionClock=overrun;actionLeft-=overrun;
    }
    if (transition=="Knockout" && transitionLeft<=0) bodyEvent("Respawn");
    if (actionLeft<=0 && !follow.empty()) {
        const auto next=follow;
        const bool draw=action.find("_Stow")!=std::string::npos;
        armEvent(next,{},draw ? length(next)*.76f : length(next));
    }
    if (!started || !i.armed || revived) {
        equipped=int(w);
        if (!i.armed || revived) {actionLeft=0;action.clear();follow.clear();}
    }
    if (revived && i.delayedRespawn && i.health>0) bodyEvent("Respawn");
    else if (revived || (started && prior.health>0 && i.health<=0)) bodyEvent("Knockout");
    else if (transitionLeft>0 && (transition=="Knockout" || transition=="Respawn")) {}
    else if (started && i.health<prior.health) {
        static constexpr const char* hit[]={"HitFront","HitBack","HitLeft","HitRight"};
        bodyEvent(hit[std::clamp(i.hitSide,0,3)]);
    } else if (i.flying) transitionLeft=0;
    else if (started && i.air && !prior.air) bodyEvent("JumpTakeoff",.12f);
    else if (started && !i.air && prior.air) bodyEvent(moving ? "LandRun" : "LandStand",.24f);
    else if (!i.air && started && ((i.crouch>.001f && i.crouch<.999f && (!moving || i.crouch!=prior.crouch)) || low!=(prior.crouch>.45f))) {
        const bool down=i.crouch==prior.crouch ? transition!="CrouchExit" : i.crouch>prior.crouch;
        bodyEvent(down ? "CrouchEnter" : "CrouchExit",.02f);
    }
    else if (!i.air && sprint && !wasSprint) bodyEvent(prior.speed>.45f ? "RunToSprint" : "SprintStart",.26f);
    else if (!i.air && !sprint && wasSprint) bodyEvent(moving ? "SprintBrake" : "SprintStop",.27f);
    else if (moving && !i.air && prior.speed>.45f && i.right*prior.right+i.forward*prior.forward<-.55f) {
        bodyEvent(i.turn<0 || (i.turn==0 && i.right<0) ? "ReverseL" : "ReverseR",.29f);
    } else if (!i.armed && moving && prior.speed<=.45f && !i.air && !low) bodyEvent("ExploreStart",.24f);

    if (i.armed) {
        if (!started || !prior.armed) armEvent(prefix+"Equip");
        if (switched) {
            const auto outgoing=std::string(weaponName(static_cast<Weapon>(equipped)))+"_Stow";
            armEvent(outgoing,prefix+(i.air && w==Weapon::Spade ? "AirDraw" : "Swap"),length(prefix+"Swap")*.24f);
        }
        if (actionLeft<=0 || action.find("_Stow")==std::string::npos) equipped=int(w);
        if (!switched && started && !revived) {
            if (w==Weapon::Rifle && i.zoom!=prior.zoom) armEvent(prefix+(i.zoom ? "ZoomIn" : "ZoomOut"));
            if (w==Weapon::Gatling && i.spinning!=prior.spinning)
                armEvent(prefix+(i.spinning ? "WindUp" : (action=="Gatling_WindUp" && actionLeft>0 ? "Cancel" : "WindDown")));
            if (w==Weapon::MachineGun && prior.trigger && !i.trigger) armEvent(prefix+"End");
            if (district::isLauncher(w) && action==prefix+"Swap" && actionLeft<=0) armEvent(prefix+"Lift");
            if (i.secondJump && !prior.secondJump && w==Weapon::Spade) bodyEvent(prefix+"DoubleJump");
            if (fired) {
                equipped=int(w);
                switch (w) {
                case Weapon::Spade:
                    heavySound=i.heavySwing;
                    swingSoundPending=swingContactPending=i.health>0;
                    if (!i.heavySwing) spadeEvent(prefix+"Light",district::weapons[int(w)].interval);
                    else if (i.air) spadeEvent(prefix+(prior.trigger ? "AirUse" : "AirSwing"),spadeCycle);
                    else if (prior.trigger) spadeEvent(prefix+"Combo",spadeCycle);
                    else spadeEvent(prefix+"Windup",spadeCycle*.48f);
                    break;
                case Weapon::MachineGun:
                    if (action!=prefix+"Start" || actionLeft<=0)
                        if (action!=prefix+"Burst" || actionLeft<=0) armEvent(prefix+(prior.trigger ? "Burst" : "Start"));
                    break;
                case Weapon::Rifle: armEvent(prefix+(i.zoom ? "Pulse" : "HipPulse"));break;
                case Weapon::Gatling:
                    if (action!=prefix+"SpinFire" || actionLeft<=0) armEvent(prefix+"SpinFire");
                    break;
                default: armEvent(prefix+"Pulse",prefix+"Recover");break;
                }
            }
        }
    }
    const std::string dir=direction(i.forward,i.right);
    const std::string gait=low ? "Low" : (sprint || i.speed>5.4f ? "Run" : "Walk");
    std::string lower,upper;
    if (i.flying) lower=i.armed ? prefix+"Hover" : "ExploreFly";
    else if (transitionLeft>0) lower=transition;
    else if (i.air) lower=i.vertical>1.f ? "JumpRise" : i.vertical< -1.f ? "JumpFall" : "JumpApex";
    else if (sprint) lower=dir=="F" ? "SprintLoop" : gait+dir;
    else if (moving && !i.armed && !low && dir=="F") lower=i.speed>5.4f ? "ExploreJog" : "ExploreWalk";
    else if (moving) lower=gait+dir;
    else if (low) lower="CrouchIdle";
    else if (std::abs(i.turn)>40.f) lower=i.turn<0 ? "TurnL" : "TurnR";
    else lower=i.armed ? "Stand" : "ExploreIdle";

    if (i.armed && lower!="Knockout" && lower!="Respawn" && lower.rfind("Hit",0)!=0) {
        if (actionLeft>0) {
            upper=action;
            if (fired || (i.trigger && action.find("_Stow")==std::string::npos && action.find("_Swap")==std::string::npos)) {
                const auto use=usePose(i,moving);
                if (!i.air && !use.empty() && transitionLeft<=0) lower=prefix+use;
            }
        } else if (i.flying && !i.zoom && !i.trigger && std::abs(i.pitch)<=.20f) upper.clear();
        else if (lower==prefix+"DoubleJump") upper=lower;
        else if (i.air && i.trigger && w!=Weapon::Spade) upper=prefix+"AirUse";
        else if (lower=="CrouchEnter" || lower=="CrouchExit") upper=prefix+lower;
        else if (w==Weapon::Rifle && i.zoom) upper=prefix+"ZoomHold";
        else if (std::abs(i.pitch)>.20f && (w!=Weapon::Spade || (!moving && !low && !i.air)))
            upper=prefix+(i.pitch>0 ? "AimUp" : "AimDown");
        else upper=prefix+(moving && !i.air ? gait+dir : low ? "Low" : "Ready");
    } else if (!i.armed && !i.flying && !moving && !low && !i.air && transitionLeft<=0 && std::abs(i.turn)<40.f) {
        if (std::abs(i.pitch)>.2f) upper=i.pitch>0 ? "LookUp" : "LookDown";
        else if (std::abs(prior.pitch)>.2f || (arms.name=="LookCenter" && arms.time<.35f)) upper="LookCenter";
    }
    if (!i.armed && lower=="SprintLoop") upper="ExploreJog";
    // Generic airborne full takes supply the upper-body counterbalance when the hands are free.
    if (!i.armed && i.air && !i.flying && lower!="Knockout" && lower!="Respawn" && lower.rfind("Hit",0)!=0) upper=moving ? "JumpRunning" : "Jump";
    std::string nextAirStage;
    const bool bodyTimed=transitionLeft>0 && lower==transition;
    if (i.armed && !i.flying && lower.find('_')==std::string::npos) {
        const std::string prop=std::string(weaponName(static_cast<Weapon>(equipped)))+"_";
        const bool landing=lower=="LandStand" || lower=="LandRun";
        const bool flight=lower=="JumpTakeoff" || lower=="JumpRise" || lower=="JumpApex" || lower=="JumpFall";
        if (flight || landing) {
            nextAirStage=landing ? "Land" : lower;
            lower=prop+nextAirStage+(moving ? dir : "Still");
            if (actionLeft<=0 && (w==Weapon::Spade || (!i.zoom && !i.trigger && std::abs(i.pitch)<=.2f))) upper.clear();
        } else if (lower.rfind("Hit",0)==0 || lower=="Knockout" || lower=="Respawn" ||
                   lower.rfind("Sprint",0)==0 || lower=="RunToSprint" ||
                   lower.rfind("Reverse",0)==0 || lower.rfind("Turn",0)==0) {
            lower=prop+lower;
            if (actionLeft<=0 && (w==Weapon::Spade || (!i.zoom && std::abs(i.pitch)<=.2f))) upper.clear();
        }
    }
    const bool changed=body.name!=lower || arms.name!=upper;
    if (changed && started) {
        previous=display;blendLeft=.085f;
        if (w==Weapon::Spade && (upper=="Spade_Swoosh" || upper=="Spade_Recover") &&
            (arms.name=="Spade_Windup" || arms.name=="Spade_Swoosh")) blendLeft=0;
    }
    // Changing direction or changing toys during one flight phase keeps its clock.
    const bool stride=moving && !i.air && !i.flying && !bodyTimed && bank.clips.at(lower).loop;
    float resume=!nextAirStage.empty() && nextAirStage==airStage ? body.time+dt : 0.f;
    // Use one travelled stride phase for the legs and upper body, including
    // direction changes, selected variants and moving attack overlays.
    if (stride) {
        const float priorPhase=striding ? body.time/length(body.name) : 0.f;
        const float cyclesPerSecond=std::min(i.speed/(low ? 1.95f : 4.f),low ? 1.35f : 2.05f);
        resume=std::fmod(priorPhase+dt*cyclesPerSecond,1.f)*length(lower);
    }
    body.play(lower,dt,resume);arms.play(upper,dt);
    if (stride) body.time=resume;
    striding=stride;
    airStage=nextAirStage;
    if (bodyTimed) body.time=transitionClock;
    const bool crouching=bodyTimed && (transition=="CrouchEnter" || transition=="CrouchExit");
    if (crouching) {
        const float drop=1.f-std::cos(1.57079633f*std::clamp(i.crouch,0.f,1.f));
        // The baked lowering uses smoothstep. Sample the pose matching the
        // actual clearance, including a partial release under a low ceiling.
        const float progress=.5f-std::sin(std::asin(1.f-2.f*drop)/3.f);
        body.time=length(lower)*(transition=="CrouchEnter" ? progress : 1.f-progress);
        if (upper==prefix+transition) arms.time=body.time*length(upper)/length(lower);
    }
    if (actionLeft>0 && upper==action) {
        arms.time=actionClock;
        if (action.find("_Stow")!=std::string::npos ||
            (w==Weapon::Spade && (action==prefix+"Light" || action==prefix+"Windup" || action==prefix+"Swoosh" ||
             action==prefix+"Recover" || action==prefix+"Combo" || action==prefix+"AirSwing" || action==prefix+"AirUse")))
            arms.time=length(action)*actionClock/(actionLeft+actionClock);
        if (action.find("_Swap")!=std::string::npos || action.find("_AirDraw")!=std::string::npos)
            arms.time=std::min(length(action),actionClock/.76f);
    }
    if (swingContactPending) {
        if (upper!=action || actionLeft<=0) {
            swingSoundPending=swingContactPending=false;
        } else {
            // Progress is continuous across the three standing overhead clips.
            float phase=actionClock/(actionLeft+actionClock);
            if (action=="Spade_Windup") phase*=.48f;
            else if (action=="Spade_Swoosh") phase=.48f+.27f*phase;
            else if (action=="Spade_Recover") phase=.75f+.25f*phase;
            // Fastest pencil-tip frames in the baked swipe and overhead.
            const float contact=heavySound ? .64f : .43f;
            const float duration=heavySound ? spadeCycle : district::weapons[int(w)].interval;
            const float attackTime=heavySound ? .086f : .044f;
            // In the recorded Windows master mix, a new voice starts about
            // 75 ms after the game thread requests it, before the WAV attack.
            constexpr float mixLead=.075f;
            const float audiblePhase=phase+mixLead/duration;
            if (swingSoundPending && audiblePhase>=contact-attackTime/duration) {
                swingSound=true;
                swingSoundPending=false;
            }
            if (audiblePhase>=contact) {
                swingContact=true;
                swingContactPending=false;
            }
        }
    }
    const Clip* base=&bank.clips.at(lower);
    float baseTime=body.time;
    if (i.armed && lower.find('_')==std::string::npos) {
        const auto stance=prefix+(lower=="Stand" ? "Ready" : lower=="CrouchIdle" ? "Low" : lower);
        const auto clip=bank.clips.find(stance);
        if (clip!=bank.clips.end()) {
            baseTime*=clip->second.duration/base->duration;
            base=&clip->second;
        }
    }
    bank.sample(*base,baseTime,display);
    if (!upper.empty() && upper!=lower) {
        // Use the selected whole-body stance or gait on the ground. An action
        // on top of a jump or locomotion replaces only the upper-body tracks.
        const bool whole=i.armed && (upper==prefix+lower ||
            (lower=="Stand" && upper==prefix+"Ready") || (lower=="CrouchIdle" && upper==prefix+"Low"));
        float upperTime=arms.time;
        if ((whole && upper==prefix+lower) || (stride && upper=="ExploreJog"))
            upperTime=body.time*length(upper)/length(lower);
        bank.sample(bank.clips.at(upper),upperTime,display,!whole);
    }
    if (blendLeft>0 && !previous.joints.empty()) {
        blendLeft=std::max(0.f,blendLeft-dt);
        display.mix(previous,blendLeft/.085f);
    }
    started=true;prior=i;
    return display;
}
}
