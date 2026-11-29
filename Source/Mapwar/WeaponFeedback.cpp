#include "WeaponFeedback.h"

namespace weaponfeedback {
std::vector<Event> Tracker::update(const district::Round& g,int round,float dt,bool triggerPressed,bool reloadPressed,bool jumpPressed) {
    remaining=std::max(0.f,remaining-dt);emptyCooldown=std::max(0.f,emptyCooldown-dt);
    const auto& mag=g.ammo[int(g.weapon)];
    const bool active=g.screen==district::Screen::Play && !g.waitingToRespawn();
    const bool pad=g.padMotion.vx!=0 || g.padMotion.vy!=0;
    const Sample now{g.weapon,g.respawns,g.shots,mag.loaded,round,mag.reloading,active,g.spinning,g.gatling.overheated,
        g.airborne,g.usedAirJump,pad,g.flying};
    std::vector<Event> events;
    if (!initialized || !active || !last.active || last.round!=round || last.life!=g.respawns) {
        initialized=true;last=now;waitingReload=waitingCycle=false;
        remaining=0;
        return events;
    }
    const auto emit=[&](Event event) {
        events.push_back(event);
        if (event==Event::Jump || event==Event::AirJump || event==Event::JumpPad) return;
        visible=event;remaining=event==Event::Overheat ? 1.7f : .8f;
    };
    const bool changed=last.weapon!=g.weapon,newShot=g.shots>last.shots;
    if (changed) {waitingReload=waitingCycle=false;remaining=0;}
    if (newShot) waitingReload=false; // The shot itself already confirms that the completed reload was usable.
    if (!changed && mag.reloading>0 && (last.reload<=0 || newShot)) {emit(Event::ReloadStart);waitingReload=true;waitingCycle=false;}
    if (waitingReload && mag.reloading<=0 && mag.loaded<=last.loaded && last.reload>0) waitingReload=false; // A cancelled reload is not completion.
    if (waitingReload && mag.reloading<=0 && g.timeToNextShot()<=0 && mag.loaded>0) {
        emit(Event::ReloadReady);waitingReload=false;
    }
    if (g.weapon==district::Weapon::Gatling) {
        if (!last.overheated && g.gatling.overheated) emit(Event::Overheat);
        else if (!changed && last.overheated && !g.gatling.overheated) emit(Event::Cooled);
        else if (g.spinning && !last.spinning && g.fireCooldown>0 && g.gatling.warmRemaining<=0) emit(Event::Spooling);
    }
    // Only slow cycling guns need another audible ready signal; automatic fire must not chatter.
    if (newShot && !changed && g.weapon!=district::Weapon::Spade && g.weaponStats().interval>=.45f && mag.reloading<=0) waitingCycle=true;
    else if (waitingCycle && !newShot && g.timeToNextShot()<=0 && mag.loaded>0) {emit(Event::Ready);waitingCycle=false;}
    if (!changed && !newShot && emptyCooldown<=0 && g.weapon!=district::Weapon::Spade && mag.reloading<=0 &&
        (g.weapon!=district::Weapon::Gatling || !g.gatling.overheated)) {
        if ((triggerPressed && mag.loaded==0) || (reloadPressed && mag.loaded<g.ammoSpec(g.weapon).capacity && mag.reserve==0)) {
            emit(Event::Empty);emptyCooldown=.25f;
        } else if (reloadPressed && mag.loaded==g.ammoSpec(g.weapon).capacity) {emit(Event::Full);emptyCooldown=.25f;}
    }
    if (g.flying!=last.flying) emit(g.flying ? Event::Flight : Event::Walking);
    else if (!g.flying && pad && !last.pad) emit(Event::JumpPad);
    else if (!g.flying && g.usedAirJump && !last.airJump) emit(Event::AirJump);
    else if (!g.flying && jumpPressed && !last.airborne && g.airborne && g.verticalSpeed>0 && !pad) emit(Event::Jump);
    last=now;
    return events;
}

void Tracker::draw(const menu::Canvas& ui) const {
    if (remaining<=0) return;
    using menu::Glyph;using menu::Ink;
    Glyph glyph=Glyph::Check;const char* label="発射できます";Ink ink=Ink::Mint;
    switch (visible) {
    case Event::ReloadStart:glyph=Glyph::Reload;label="装填開始";break;
    case Event::ReloadReady:glyph=Glyph::Ammo;label="装填完了";break;
    case Event::Empty:glyph=Glyph::Ammo;label="弾薬がありません";ink=Ink::Orange;break;
    case Event::Full:glyph=Glyph::Ammo;label="弾倉は満タンです";break;
    case Event::Spooling:glyph=Glyph::Speed;label="回転準備";break;
    case Event::Overheat:glyph=Glyph::Heat;label="過熱・冷却中";ink=Ink::Orange;break;
    case Event::Cooled:glyph=Glyph::Heat;label="冷却完了";break;
    case Event::Jump:case Event::AirJump:case Event::JumpPad:return; // Movement itself and its sound provide the immediate response.
    case Event::Flight:glyph=Glyph::Fly;label="飛行";break;
    case Event::Walking:glyph=Glyph::Walk;label="徒歩";break;
    default:break;
    }
    const float enter=1.f-std::clamp(remaining/.8f,0.f,1.f);
    const menu::Rect r{478,554+3*enter,324,44};
    ui.box(r,Ink::Glass);ui.box({r.x,r.y,4,r.h},ink);
    ui.symbol({r.x+13,r.y+9,26,26},glyph,ink);ui.text(r.x+52,r.y+11,18,label,Ink::Paper);
    if (visible!=Event::Flight && visible!=Event::Walking) {
        const float thick=remaining>.55f ? 3.f : 1.f;
        ui.box({798,618,232,thick},ink);ui.box({798,691-thick,232,thick},ink);
        ui.box({798,618,thick,73},ink);ui.box({1030-thick,618,thick,73},ink);
    }
}
}
