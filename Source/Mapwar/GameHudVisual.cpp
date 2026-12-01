#include "GameHudVisual.h"
#include "MapwarRoom.h"
#include "MenuUI.h"
#include <cstring>

namespace gamehud {
namespace {
using menu::Canvas;
using menu::Glyph;
using menu::Ink;
using menu::Rect;
using district::Weapon;

float remainingProgress(float remaining,float duration) {
    return duration>0 ? std::clamp(1.f-remaining/duration,0.f,1.f) : 1.f;
}

void number(const Canvas& ui,int value,float x,float y,float size,Ink color) {
    char label[16];
    std::snprintf(label,sizeof(label),"%d",value);
    ui.text(x,y,size,label,color);
}

void vitality(const Canvas& ui,const district::Round& game,int local) {
    const float hp=std::clamp(float(game.health)/district::maxHealth,0.f,1.f);
    const bool hurt=std::any_of(game.impacts.begin(),game.impacts.end(),
        [local](const auto& hit){return hit.victim==local && hit.remaining>0;});
    const bool guarded=game.protection>0;
    const Ink color=guarded ? Ink::BlueTeam : hurt || hp<=.25f ? Ink::Orange : Ink::Mint;
    ui.panelBox({36,634,202,57},menu::SurfaceKind::HudGlass,color,7.f);
    ui.box({36,640,3,45},color);
    const float beat=hp<=.25f ? 2.f*(1.f+std::cos(game.elapsed*7.f)) : 0.f;
    ui.symbol({47-beat*.5f,645-beat*.5f,30+beat,30+beat},guarded ? Glyph::Shield : Glyph::Health,color);
    number(ui,game.health,88,638,24,Ink::Paper);
    ui.meter({88,673,136,8},hp,color,4);
    if (guarded) ui.meter({46,682,32,3},game.protection/district::spawnProtectionSeconds,Ink::BlueTeam,1);
}

void loadout(const Canvas& ui,const district::Round& game,const FMapwarBindings& keys) {
    float x=298;
    for (int slot=0;slot<int(game.loadout.size());++slot) {
        const bool active=slot==int(game.weapon);
        const float w=active ? 80.f : 55.f, y=active ? 628.f : 643.f, h=691.f-y;
        ui.panelBox({x,y,w,h},active ? menu::SurfaceKind::HudActive : menu::SurfaceKind::HudGlass,Ink::Mint,6.f);
        const bool spent=slot>0 && !game.ammo[slot].loaded && !game.ammo[slot].reserve;
        const char* key=keys.Label(keys.Weapon(slot));
        if (keys.Key(keys.Weapon(slot)).IsValid())
            ui.text(x+6,y+5,std::strlen(key)>5 ? 9.f : 11.f,key,active ? Ink::Mint : Ink::Muted);
        ui.weaponArt({x+4,y+17,w-8,h-21},slot,int(game.loadout[slot]));
        if (spent) ui.symbol({x+w-14,y+5,11,11},Glyph::Close,Ink::Orange);
        else if (active && game.loadout[slot]!=district::WeaponVariant::Starter) {
            constexpr Glyph model[]={Glyph::Starter,Glyph::Light,Glyph::Balanced,Glyph::Heavy};
            ui.symbol({x+w-18,y+5,13,13},model[int(game.loadout[slot])],Ink::Mint);
        }
        x+=w+4;
    }
}

void ammoCase(const Canvas& ui,float x,float y,Ink ink) {
    ui.box({x+2,y+4,20,13},ink);
    ui.box({x,y+1,24,5},ink);
    ui.box({x+6,y+6,2,8},Ink::Grid);
    ui.box({x+16,y+6,2,8},Ink::Grid);
}

Glyph phaseIcon(ShotPhase phase) {
    switch (phase) {
    case ShotPhase::Reloading: return Glyph::Reload;
    case ShotPhase::Drawing: return Glyph::Equipment;
    case ShotPhase::Spooling:
    case ShotPhase::Cold: return Glyph::Speed;
    case ShotPhase::Cooling: return Glyph::Heat;
    case ShotPhase::Empty: return Glyph::Close;
    case ShotPhase::Cycling: return Glyph::Timer;
    case ShotPhase::Ready: return Glyph::Check;
    }
    return Glyph::None;
}

void magazine(const Canvas& ui,const district::Round& game) {
    const auto state=shotStatus(game);
    const auto& mag=game.ammo[int(game.weapon)];
    const auto& spec=game.ammoSpec(game.weapon);
    const bool rotary=game.weapon==Weapon::Gatling;
    const bool melee=game.weapon==Weapon::Spade;
    const bool unavailable=state.phase==ShotPhase::Cooling || state.phase==ShotPhase::Empty;
    const bool ready=state.phase==ShotPhase::Ready;
    const bool automatic=game.weaponStats().interval<.25f && (ready || state.phase==ShotPhase::Cycling);
    const Ink stateColor=unavailable ? Ink::Orange : ready || automatic ? Ink::Mint : Ink::Seafoam;
    ui.panelBox({798,618,232,73},menu::SurfaceKind::HudGlass,stateColor,7.f);
    ui.box({1027,624,3,61},stateColor);
    ui.symbol({809,626,25,25},automatic ? Glyph::Target : phaseIcon(state.phase),stateColor);
    if (melee) {
        ui.weaponArt({849,625,91,38},int(game.weapon),int(game.loadout[int(game.weapon)]));
    } else {
        ui.symbol({846,627,23,23},Glyph::Ammo,mag.loaded ? Ink::Paper : Ink::Orange);
        number(ui,mag.loaded,874,620,27,mag.loaded ? Ink::Paper : Ink::Orange);
        ui.box({932,628,1,23},Ink::Grid);
        ammoCase(ui,946,634,Ink::Muted);
        number(ui,mag.reserve,977,626,19,Ink::Muted);
    }
    // Small magazines have one cell per round. Belts and larger magazines show their remaining fraction.
    const int cells=std::clamp(spec.capacity,1,12);
    if (!melee) ui.meter({847,659,166,7},float(mag.loaded)/std::max(1,spec.capacity),
                          mag.loaded ? Ink::Paper : Ink::Orange,cells);
    if (rotary) {
        const float heat=game.gatling.heat/game.weaponBehavior(Weapon::Gatling).heat.limit;
        ui.symbol({810,663,18,18},Glyph::Heat,heat>.7f || game.gatling.overheated ? Ink::Orange : Ink::Muted);
        ui.meter({847,676,166,5},heat,Ink::Orange,8);
    }
    // Rapid automatic follow-up shots are already visible in the ammo counter and the reticle.
    if (!ready && !unavailable && state.phase!=ShotPhase::Cold &&
        (state.phase!=ShotPhase::Cycling || game.weaponStats().interval>=.25f))
        ui.meter({809,653,25,3},state.progress,stateColor,1);
}

void matchStatus(const Canvas& ui,const district::Round& game,int local) {
    if (game.mode==district::Mode::Sabotage) return;
    if (!game.battle()) {
        ui.panelBox({36,38,98,38},menu::SurfaceKind::HudGlass,Ink::Mint,7.f);
        ui.box({36,44,3,26},Ink::Mint);
        ui.symbol({45,45,24,24},game.flying ? Glyph::Fly : Glyph::Walk,Ink::Mint);
        ui.text(74,46,15,game.flying ? "飛行" : "散策",Ink::Paper);
        return;
    }
    const bool battery=game.mode==district::Mode::CaptureBattery;
    ui.panelBox({518,24,244,44},menu::SurfaceKind::HudGlass,Ink::Mint,8.f);
    ui.symbol({531,35,21,21},Glyph::Timer,Ink::Muted);
    const int seconds=std::max(0,int(std::ceil(game.seconds)));
    char score[24];
    std::snprintf(score,sizeof(score),"%02d:%02d",seconds/60,seconds%60);
    ui.text(560,30,21,score,Ink::Paper);
    ui.box({635,35,1,22},Ink::Grid);
    if (!battery) {
        ui.symbol({650,35,21,21},Glyph::Target,Ink::Mint);
        std::snprintf(score,sizeof(score),"%d / %d",game.score,game.killLimit);
        ui.text(680,32,18,score,Ink::Paper);
        return;
    }
    for (int team=0;team<2;++team) {
        const float x=647.f+team*54.f;
        const auto ink=teamInk(team);
        ui.symbol({x,35,20,20},teamEmblem(team),ink);
        number(ui,game.battery.captures[team],x+23,31,19,ink);
        ui.meter({x,58,38,4},float(game.battery.captures[team])/district::BatteryMatch::target,ink,district::BatteryMatch::target);
    }
    const int team=game.battery.teams[std::clamp(local,0,district::maxPlayers-1)]==1 ? 1 : 0;
    using Place=district::BatteryPlace;
    const int opponent=1-team;
    const auto& own=game.battery.cells[team];
    const auto& enemy=game.battery.cells[opponent];
    ui.panelBox({36,38,282,128},menu::SurfaceKind::HudGlass,teamInk(team),8.f);
    // Each row follows one team's battery from its emblem to its current holder or resting place.
    for (int row=0;row<2;++row) {
        const int owner=row==0 ? team : opponent;
        const auto& cell=game.battery.cells[owner];
        const float y=43.f+row*36;
        const auto color=teamInk(owner);
        ui.symbol({46,y+1,26,26},teamEmblem(owner),color);
        if (owner==team) ui.symbol({68,y+17,11,11},Glyph::Pointer,Ink::Paper);
        ui.symbol({83,y+1,29,26},Glyph::Battery,color);
        ui.symbol({119,y+7,14,15},Glyph::ChevronRight,Ink::Muted);
        const bool carried=cell.place==Place::Carried;
        const auto holder=cell.place==Place::Home ? Glyph::House : cell.place==Place::Dropped ? Glyph::Pin :
            cell.carrier==local ? Glyph::Pointer : game.battery.allies(local,cell.carrier) ? Glyph::People : Glyph::Target;
        ui.symbol({141,y,27,27},holder,carried ? teamInk(1-owner) : color);
        if (carried) ui.symbol({171,y+5,18,18},teamEmblem(1-owner),teamInk(1-owner));
        const char* status=cell.place==Place::Home ? "拠点" : cell.place==Place::Dropped ? "落下" :
            cell.carrier==local ? "自分が運搬" : game.battery.allies(local,cell.carrier) ? "味方が運搬" : "敵が運搬";
        ui.text(198,y+4,15,status,Ink::Paper);
    }
    const bool recover=own.place!=Place::Home;
    const bool returning=enemy.place==Place::Carried && enemy.carrier==local;
    const bool escort=!returning && enemy.place==Place::Carried;
    const int objectiveSide=recover || returning || escort ? team : opponent;
    const auto source=recover ? (own.place==Place::Dropped ? Glyph::Pin : Glyph::Target) :
        returning ? Glyph::Pointer : escort ? Glyph::People : enemy.place==Place::Dropped ? Glyph::Pin : Glyph::House;
    const auto destination=recover ? Glyph::Reload : returning ? Glyph::House : escort ? Glyph::Shield : Glyph::Battery;
    const char* caption=recover ? "自軍の電池を取り戻す" : returning ? "自陣に運ぶ" :
        escort ? "運搬中の味方を守る" : "敵の電池を取る";
    ui.panelBox({42,117,270,43},menu::SurfaceKind::Recessed,teamInk(objectiveSide),6.f);
    ui.box({42,122,3,33},teamInk(objectiveSide));
    ui.symbol({48,126,25,25},source,Ink::Paper);
    ui.symbol({78,132,16,15},Glyph::ChevronRight,Ink::Muted);
    ui.symbol({101,124,29,29},destination,teamInk(objectiveSide));
    ui.text(141,130,15,caption,Ink::Paper);
}

float capWidth(const char* label) {
    return std::clamp(10.f+6.5f*float(std::strlen(label)),20.f,65.f);
}

void keycap(const Canvas& ui,float x,float y,const char* label) {
    const float width=capWidth(label);
    ui.panelBox({x,y,width,19},menu::SurfaceKind::Keycap,Ink::Mint,4.f);
    ui.centered({x,y,width,19},label,std::strlen(label)>8 ? 9.f : 11.f,Ink::Paper);
}

float binding(const Canvas& ui,float x,float y,const FMapwarBindings& keys,EPlayAction action) {
    const auto& key=keys.Key(action);
    if (!key.IsValid()) return 0;
    if (key!=EKeys::LeftMouseButton && key!=EKeys::RightMouseButton) {
        const char* label=keys.Label(action);
        keycap(ui,x,y,label);
        return capWidth(label);
    }
    // The lit button follows remapping, including left-handed layouts.
    ui.symbol({x,y-3,23,25},Glyph::Mouse,Ink::Paper);
    ui.box({x+(key==EKeys::LeftMouseButton ? 6.f : 12.f),y+2,5,7},Ink::Mint);
    return 23;
}

void controls(const Canvas& ui,const district::Round& game,const FMapwarBindings& keys) {
    using A=EPlayAction;
    if (game.elapsed>=8.f && !game.flying) return;
    // Keep the first few seconds of play legible on both photographic and very dark maps.
    constexpr float top=575.f;
    float x=36;
    const auto action=[&](Glyph glyph,A command) {
        if (!keys.Key(command).IsValid()) return;
        const float width=43.f+std::max(23.f,capWidth(keys.Label(command)));
        ui.panelBox({x,top,width,48},menu::SurfaceKind::HudGlass,Ink::Mint,6.f);
        ui.symbol({x+6,top+13,22,22},glyph,Ink::Seafoam);
        binding(ui,x+33,top+15,keys,command);
        x+=width+4;
    };
    if (game.flying) {
        action(Glyph::Upload,A::Jump);
        action(Glyph::Download,A::Crouch);
        action(Glyph::Speed,A::Sprint);
        action(Glyph::Walk,A::ExploreFlight);
        return;
    }
    // Use the physical movement cluster: forward above back, left and right beside it.
    const auto moveWidthFor=[&](A direction) { return std::max(23.f,capWidth(keys.Label(direction))); };
    const float leftWidth=moveWidthFor(A::Left);
    const float middleWidth=std::max(moveWidthFor(A::Forward),moveWidthFor(A::Back));
    const float rightWidth=moveWidthFor(A::Right);
    const float moveWidth=43+leftWidth+middleWidth+rightWidth;
    ui.panelBox({x,top,moveWidth,48},menu::SurfaceKind::HudGlass,Ink::Mint,6.f);
    ui.symbol({x+6,top+13,23,22},Glyph::Move,Ink::Seafoam);
    const float left=x+33, middle=left+leftWidth+2;
    binding(ui,middle+(middleWidth-moveWidthFor(A::Forward))*.5f,top+3,keys,A::Forward);
    binding(ui,left,top+25,keys,A::Left);
    binding(ui,middle+(middleWidth-moveWidthFor(A::Back))*.5f,top+25,keys,A::Back);
    binding(ui,middle+middleWidth+2,top+25,keys,A::Right);
    x+=moveWidth+4;
    action(Glyph::Target,A::Fire);
    action(Glyph::Reload,A::Reload);
    action(Glyph::View,A::View);
    if (!game.battle()) action(Glyph::Fly,A::ExploreFlight);
    ui.panelBox({x,top,74,48},menu::SurfaceKind::HudGlass,Ink::Mint,6.f);
    ui.symbol({x+7,top+14,22,22},Glyph::Pause,Ink::Muted);
    keycap(ui,x+33,top+15,"Esc");
}
}

ShotStatus shotStatus(const district::Runner& runner) {
    const auto& mag=runner.ammo[int(runner.weapon)];
    const bool rotary=runner.weapon==Weapon::Gatling;
    const auto& behavior=runner.weaponBehavior(runner.weapon);
    if (runner.weapon!=Weapon::Spade && !mag.loaded && !mag.reserve) return {ShotPhase::Empty,0};
    if (rotary && runner.gatling.overheated)
        return {ShotPhase::Cooling,remainingProgress(runner.gatling.heat,behavior.heat.limit)};
    if (mag.reloading>0)
        return {ShotPhase::Reloading,remainingProgress(mag.reloading,runner.ammoSpec(runner.weapon).reloadSeconds)};
    if (runner.drawRemaining>0)
        return {ShotPhase::Drawing,remainingProgress(float(runner.drawRemaining),runner.weaponStats().drawSeconds())};
    if (runner.weapon!=Weapon::Spade && !mag.loaded) return {ShotPhase::Empty,0};
    if (rotary && runner.gatling.warmRemaining<=0) {
        if (!runner.spinning) return {ShotPhase::Cold,0};
        if (runner.fireCooldown>0)
            return {ShotPhase::Spooling,remainingProgress(runner.fireCooldown,behavior.heat.warmupSeconds)};
    }
    if (runner.fireCooldown>0) {
        const float interval=runner.heavySwing && runner.weapon==Weapon::Spade ? behavior.heavyInterval : runner.weaponStats().interval;
        return {ShotPhase::Cycling,remainingProgress(runner.fireCooldown,interval)};
    }
    return {ShotPhase::Ready,1};
}

void draw(const menu::Canvas& ui,const district::Round& game,const FMapwarBindings& keys,int local) {
    matchStatus(ui,game,local);
    controls(ui,game,keys);
    vitality(ui,game,local);
    loadout(ui,game,keys);
    magazine(ui,game);
}

void drawSabotageStatus(const Canvas& ui,const district::Round& game,const FMapwarRoom& room) {
    const auto& match=game.sabotage;
    std::array<int,2> alive{};
    const auto count=[&](int id,int health) {
        if (id<0 || id>=district::maxPlayers || health<=0) return;
        const int team=game.battery.teams[id];
        if (team==0 || team==1) ++alive[team];
    };
    if (room.Stage==ERoomStage::Playing) {
        for (const auto& seat:room.Seats) count(seat.Key,seat.Key==room.LocalId ? game.health : seat.Value.Health);
    } else {
        count(0,game.health);
        for (int i=0;i<game.soloBotCount();++i) count(i+1,game.bots[i].health);
    }
    ui.panelBox({431,22,418,70},menu::SurfaceKind::HudGlass,Ink::Mint,8.f);
    for (int team=0;team<2;++team) {
        const float x=team==0 ? 442.f : 721.f;
        const auto ink=teamInk(team);
        ui.symbol({x,31,26,26},teamEmblem(team),ink);
        number(ui,match.wins[team],x+32,26,24,Ink::Paper);
        ui.symbol({x+68,35,18,18},Glyph::Person,ink);
        number(ui,alive[team],x+90,32,16,Ink::Paper);
        ui.meter({x,70,111,5},float(match.wins[team])/match.target,ink,match.target);
        if (match.playing() && match.scanner==team) ui.symbol({x+54,51,17,17},Glyph::Radar,ink);
    }
    char label[32];
    const int seconds=std::max(0,int(std::ceil(game.seconds)));
    std::snprintf(label,sizeof(label),"%02d:%02d",seconds/60,seconds%60);
    ui.symbol({585,34,20,20},Glyph::Timer,Ink::Muted);
    ui.text(614,27,23,label,Ink::Paper);
    std::snprintf(label,sizeof(label),"ROUND %d",match.round);
    ui.text(606,62,13,label,Ink::Muted);
    if (!match.playing()) {
        const bool draw=match.winner==district::SabotageMatch::draw;
        ui.panelBox({505,101,270,51},menu::SurfaceKind::Toast,draw ? Ink::Muted : teamInk(match.winner),7.f);
        ui.symbol({519,111,30,30},draw ? Glyph::Timer : teamEmblem(match.winner),draw ? Ink::Muted : teamInk(match.winner));
        if (!draw) ui.symbol({554,115,22,22},Glyph::Trophy,Ink::Orange);
        ui.text(588,112,20,draw ? "引き分け" : match.winner==0 ? "赤チーム勝利" : "青チーム勝利",Ink::Paper);
    }
}

void drawRespawn(const menu::Canvas& ui,const district::Round& game) {
    ui.panelBox({490,564,300,69},menu::SurfaceKind::HudGlass,Ink::Mint,9.f);
    ui.box({490,571,3,55},Ink::Orange);
    ui.symbol({505,578,34,34},Glyph::Skull,Ink::Orange);
    ui.symbol({545,586,18,19},Glyph::ChevronRight,Ink::Muted);
    if (game.mode==district::Mode::Sabotage) {
        ui.symbol({573,578,32,32},Glyph::Flag,Ink::Mint);
        ui.text(620,579,16,"次のラウンドで復帰",Ink::Paper);
        return;
    }
    ui.symbol({573,578,32,32},Glyph::Retry,Ink::Mint);
    ui.symbol({611,582,23,23},Glyph::Timer,Ink::Muted);
    number(ui,int(std::ceil(game.respawnRemaining)),640,572,24,Ink::Paper);
    ui.text(679,580,14,"復帰まで",Ink::Muted);
    ui.meter({572,616,197,6},remainingProgress(float(game.respawnRemaining),float(district::batteryRespawnSeconds)),Ink::Mint,7);
}
}
