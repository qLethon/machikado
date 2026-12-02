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
    const bool low=hurt || hp<=.25f;
    const Ink barColor=guarded ? Ink::Seafoam : low ? Ink::Pink : Ink::Mint;
    // Theme 02: Bouncy Candy HP Card (#FFFDF5 cream card + thick black outline + hard shadow)
    ui.panelBox({36,632,208,60},menu::SurfaceKind::HudGlass,barColor,14.f);
    const float beat=hp<=.25f ? 2.f*(1.f+std::cos(game.elapsed*7.f)) : 0.f;
    ui.panelBox({44,640,32,32},guarded ? menu::SurfaceKind::CyanCard : low ? menu::SurfaceKind::PinkCard : menu::SurfaceKind::Primary,
                Ink::Background,9.f);
    ui.symbol({49-beat*.5f,645-beat*.5f,22+beat,22+beat},guarded ? Glyph::Shield : Glyph::Health,
              low && !guarded ? Ink::Paper : Ink::Background);
    number(ui,game.health,86,635,27,Ink::Background);
    char maxBuf[16]; std::snprintf(maxBuf,sizeof(maxBuf),"/%d",district::maxHealth);
    ui.text(168,647,12,maxBuf,Ink::SubInk);
    ui.meter({44,675,190,10},hp,guarded ? Ink::BlueTeam : low ? Ink::Pink : Ink::Seafoam,4);
    if (guarded) ui.meter({44,686,190,3},game.protection/district::spawnProtectionSeconds,Ink::BlueTeam,1);
}

void loadout(const Canvas& ui,const district::Round& game,const FMapwarBindings& keys) {
    // Theme 02: 7-Slot Toy Cassette Weapon Dock (Cream unselected, Popping Electric Lime active)
    float x=298;
    for (int slot=0;slot<int(game.loadout.size());++slot) {
        const bool active=slot==int(game.weapon);
        const float w=active ? 84.f : 54.f, y=active ? 624.f : 641.f, h=692.f-y;
        ui.panelBox({x,y,w,h},active ? menu::SurfaceKind::HudActive : menu::SurfaceKind::HudGlass,
                    active ? Ink::Background : Ink::Background,11.f);
        const bool spent=slot>0 && !game.ammo[slot].loaded && !game.ammo[slot].reserve;
        const char* key=keys.Label(keys.Weapon(slot));
        if (keys.Key(keys.Weapon(slot)).IsValid())
            ui.text(x+6,y+4,std::strlen(key)>5 ? 9.f : 11.f,key,Ink::Pink);
        ui.weaponArt({x+4,y+15,w-8,h-20},slot,int(game.loadout[slot]));
        if (spent) ui.symbol({x+w-15,y+5,11,11},Glyph::Close,Ink::Orange);
        else if (active && game.loadout[slot]!=district::WeaponVariant::Starter) {
            constexpr Glyph model[]={Glyph::Starter,Glyph::Light,Glyph::Balanced,Glyph::Heavy};
            ui.panelBox({x+w-19,y+4,15,15},menu::SurfaceKind::Keycap,Ink::Background,7.f);
            ui.symbol({x+w-17,y+6,11,11},model[int(game.loadout[slot])],Ink::Mint);
        }
        x+=w+4;
    }
}

void ammoCase(const Canvas& ui,float x,float y,Ink ink) {
    ui.box({x+2,y+4,20,13},ink);
    ui.box({x,y+1,24,5},ink);
    ui.box({x+6,y+6,2,8},Ink::Background);
    ui.box({x+16,y+6,2,8},Ink::Background);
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
    // Theme 02: Pop Ammo Tank (#14121F deep ink card + #FF2E93 hot pink hard shadow!)
    ui.panelBox({798,616,232,76},menu::SurfaceKind::DarkCard,unavailable ? Ink::Orange : Ink::Pink,15.f);
    ui.panelBox({808,624,28,28},unavailable ? menu::SurfaceKind::PinkCard : menu::SurfaceKind::Primary,Ink::Background,8.f);
    ui.symbol({812,628,20,20},automatic ? Glyph::Target : phaseIcon(state.phase),unavailable ? Ink::Paper : Ink::Background);
    if (melee) {
        ui.weaponArt({849,623,96,40},int(game.weapon),int(game.loadout[int(game.weapon)]));
        ui.tag({950,625,70,20},"MELEE!",Ink::Mint,Ink::Background);
    } else {
        ui.symbol({845,627,21,21},Glyph::Ammo,mag.loaded ? Ink::Mint : Ink::Orange);
        number(ui,mag.loaded,871,618,29,mag.loaded ? Ink::Mint : Ink::Orange);
        ui.box({934,627,2,23},Ink::Grid);
        ammoCase(ui,945,633,Ink::DarkSub);
        number(ui,mag.reserve,975,625,19,Ink::DarkSub);
    }
    // Small magazines have one cell per round. Belts and larger magazines show their remaining fraction.
    const int cells=std::clamp(spec.capacity,1,10);
    if (!melee) ui.meter({846,660,170,7},float(mag.loaded)/std::max(1,spec.capacity),
                          mag.loaded ? Ink::Seafoam : Ink::Orange,cells);
    if (rotary) {
        const float heat=game.gatling.heat/game.weaponBehavior(Weapon::Gatling).heat.limit;
        ui.symbol({811,665,18,18},Glyph::Heat,heat>.7f || game.gatling.overheated ? Ink::Orange : Ink::DarkSub);
        ui.meter({846,676,170,6},heat,Ink::Orange,8);
    }
    if (!ready && !unavailable && state.phase!=ShotPhase::Cold &&
        (state.phase!=ShotPhase::Cycling || game.weaponStats().interval>=.25f))
        ui.meter({808,656,28,4},state.progress,stateColor,1);
}

void matchStatus(const Canvas& ui,const district::Round& game,int local) {
    if (game.mode==district::Mode::Sabotage) return;
    if (!game.battle()) {
        ui.panelBox({36,36,108,40},menu::SurfaceKind::HudGlass,Ink::Mint,12.f);
        ui.panelBox({42,42,28,28},menu::SurfaceKind::Primary,Ink::Background,8.f);
        ui.symbol({45,45,22,22},game.flying ? Glyph::Fly : Glyph::Walk,Ink::Background);
        ui.text(77,47,15,game.flying ? "飛行" : "散策",Ink::Background);
        return;
    }
    const bool battery=game.mode==district::Mode::CaptureBattery;
    const int seconds=std::max(0,int(std::ceil(game.seconds)));
    char score[24];
    std::snprintf(score,sizeof(score),"%02d:%02d",seconds/60,seconds%60);
    if (!battery) {
        // Theme 02 FFA Top Bar: Cream clock + Electric Lime kill goal pill
        ui.panelBox({506,20,136,48},menu::SurfaceKind::HudGlass,Ink::Background,13.f);
        ui.symbol({518,33,20,20},Glyph::Timer,Ink::Pink);
        ui.text(544,29,22,score,Ink::Background);
        ui.panelBox({648,20,126,48},menu::SurfaceKind::Primary,Ink::Background,13.f);
        ui.symbol({660,33,20,20},Glyph::Target,Ink::Background);
        std::snprintf(score,sizeof(score),"%d / %d",game.score,game.killLimit);
        ui.text(687,30,19,score,Ink::Background);
        return;
    }
    // Theme 02 Tug-of-War Battery Score Bar (Hot Pink Red | Cream Clock | Electric Cyan Blue)
    ui.panelBox({442,24,148,44},menu::SurfaceKind::RedHeader,Ink::Background,13.f);
    ui.symbol({454,35,22,22},teamEmblem(0),Ink::Paper);
    number(ui,game.battery.captures[0],482,30,24,Ink::Paper);
    ui.meter({514,41,60,9},float(game.battery.captures[0])/district::BatteryMatch::target,Ink::Mint,district::BatteryMatch::target);

    ui.panelBox({690,24,148,44},menu::SurfaceKind::BlueHeader,Ink::Background,13.f);
    ui.meter({706,41,60,9},float(game.battery.captures[1])/district::BatteryMatch::target,Ink::Mint,district::BatteryMatch::target);
    number(ui,game.battery.captures[1],776,30,24,Ink::Background);
    ui.symbol({804,35,22,22},teamEmblem(1),Ink::Background);

    ui.panelBox({584,16,112,56},menu::SurfaceKind::HudGlass,Ink::Background,15.f);
    ui.centered({584,18,112,30},score,22,Ink::Background);
    ui.tag({598,50,84,16},"電池を運ぶ",Ink::Background,Ink::Mint);

    const int team=game.battery.teams[std::clamp(local,0,district::maxPlayers-1)]==1 ? 1 : 0;
    using Place=district::BatteryPlace;
    const int opponent=1-team;
    const auto& own=game.battery.cells[team];
    const auto& enemy=game.battery.cells[opponent];
    // Theme 02 Mission Sticker (preserves exact test hitboxes ours{36,40,282,34}, theirs{36,76,282,34}, goal{36,117,282,48})
    ui.panelBox({36,36,284,130},menu::SurfaceKind::HudGlass,teamInk(team),14.f);
    for (int row=0;row<2;++row) {
        const int owner=row==0 ? team : opponent;
        const auto& cell=game.battery.cells[owner];
        const float y=43.f+row*36;
        const auto color=owner==0 ? Ink::RedTeam : Ink::CyanInk;
        ui.panelBox({42,y-2,272,32},menu::SurfaceKind::Recessed,Ink::Background,8.f);
        ui.symbol({46,y+1,26,26},teamEmblem(owner),color);
        if (owner==team) ui.symbol({68,y+17,11,11},Glyph::Pointer,Ink::Background);
        ui.symbol({83,y+1,29,26},Glyph::Battery,color);
        ui.symbol({119,y+7,14,15},Glyph::ChevronRight,Ink::SubInk);
        const bool carried=cell.place==Place::Carried;
        const auto holder=cell.place==Place::Home ? Glyph::House : cell.place==Place::Dropped ? Glyph::Pin :
            cell.carrier==local ? Glyph::Pointer : game.battery.allies(local,cell.carrier) ? Glyph::People : Glyph::Target;
        const auto holderColor=carried ? (1-owner==0 ? Ink::RedTeam : Ink::CyanInk) : color;
        ui.symbol({141,y,27,27},holder,holderColor);
        if (carried) ui.symbol({171,y+5,18,18},teamEmblem(1-owner),holderColor);
        const char* status=cell.place==Place::Home ? "拠点" : cell.place==Place::Dropped ? "落下" :
            cell.carrier==local ? "自分が運搬" : game.battery.allies(local,cell.carrier) ? "味方が運搬" : "敵が運搬";
        ui.text(198,y+4,15,status,Ink::Background);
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
    // Hot Electric Lime Action Row (Theme 02: pop-ms-flow.hot)
    ui.panelBox({42,117,272,43},recover ? menu::SurfaceKind::PinkCard : menu::SurfaceKind::Primary,teamInk(objectiveSide),10.f);
    const Ink goalFg=recover ? Ink::Paper : Ink::Background;
    ui.symbol({48,126,25,25},source,goalFg);
    ui.symbol({78,132,16,15},Glyph::ChevronRight,goalFg);
    ui.symbol({101,124,29,29},destination,goalFg);
    ui.text(141,130,15,caption,goalFg);
}

float capWidth(const char* label) {
    return std::clamp(10.f+6.5f*float(std::strlen(label)),20.f,65.f);
}

void keycap(const Canvas& ui,float x,float y,const char* label) {
    const float width=capWidth(label);
    ui.panelBox({x,y,width,19},menu::SurfaceKind::Keycap,Ink::Mint,5.f);
    ui.centered({x,y,width,19},label,std::strlen(label)>8 ? 9.f : 11.f,Ink::Mint);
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
    ui.symbol({x,y-3,23,25},Glyph::Mouse,Ink::Background);
    ui.box({x+(key==EKeys::LeftMouseButton ? 6.f : 12.f),y+2,5,7},Ink::Pink);
    return 23;
}

void controls(const Canvas& ui,const district::Round& game,const FMapwarBindings& keys) {
    using A=EPlayAction;
    if (game.elapsed>=8.f && !game.flying) return;
    constexpr float top=575.f;
    float x=36;
    const auto action=[&](Glyph glyph,A command) {
        if (!keys.Key(command).IsValid()) return;
        const float width=43.f+std::max(23.f,capWidth(keys.Label(command)));
        ui.panelBox({x,top,width,48},menu::SurfaceKind::HudGlass,Ink::Background,10.f);
        ui.symbol({x+6,top+13,22,22},glyph,Ink::Pink);
        binding(ui,x+33,top+15,keys,command);
        x+=width+5;
    };
    if (game.flying) {
        action(Glyph::Upload,A::Jump);
        action(Glyph::Download,A::Crouch);
        action(Glyph::Speed,A::Sprint);
        action(Glyph::Walk,A::ExploreFlight);
        return;
    }
    const auto moveWidthFor=[&](A direction) { return std::max(23.f,capWidth(keys.Label(direction))); };
    const float leftWidth=moveWidthFor(A::Left);
    const float middleWidth=std::max(moveWidthFor(A::Forward),moveWidthFor(A::Back));
    const float rightWidth=moveWidthFor(A::Right);
    const float moveWidth=43+leftWidth+middleWidth+rightWidth;
    ui.panelBox({x,top,moveWidth,48},menu::SurfaceKind::HudGlass,Ink::Background,10.f);
    ui.symbol({x+6,top+13,23,22},Glyph::Move,Ink::CyanInk);
    const float left=x+33, middle=left+leftWidth+2;
    binding(ui,middle+(middleWidth-moveWidthFor(A::Forward))*.5f,top+3,keys,A::Forward);
    binding(ui,left,top+25,keys,A::Left);
    binding(ui,middle+(middleWidth-moveWidthFor(A::Back))*.5f,top+25,keys,A::Back);
    binding(ui,middle+middleWidth+2,top+25,keys,A::Right);
    x+=moveWidth+5;
    action(Glyph::Target,A::Fire);
    action(Glyph::Reload,A::Reload);
    action(Glyph::View,A::View);
    if (!game.battle()) action(Glyph::Fly,A::ExploreFlight);
    ui.panelBox({x,top,74,48},menu::SurfaceKind::HudGlass,Ink::Background,10.f);
    ui.symbol({x+7,top+14,22,22},Glyph::Pause,Ink::SubInk);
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
    // Theme 02 Tug-of-War Sabotage Score Bar
    ui.panelBox({406,24,182,56},menu::SurfaceKind::RedHeader,Ink::Background,14.f);
    ui.panelBox({692,24,182,56},menu::SurfaceKind::BlueHeader,Ink::Background,14.f);
    for (int team=0;team<2;++team) {
        const float x=team==0 ? 418.f : 708.f;
        const auto fg=team==0 ? Ink::Paper : Ink::Background;
        ui.symbol({x,30,24,24},teamEmblem(team),fg);
        number(ui,match.wins[team],x+30,26,23,fg);
        ui.symbol({x+68,33,18,18},Glyph::Person,fg);
        number(ui,alive[team],x+90,30,16,fg);
        ui.meter({x,62,150,8},float(match.wins[team])/match.target,Ink::Mint,match.target);
        if (match.playing() && match.scanner==team) ui.symbol({x+124,31,19,19},Glyph::Radar,Ink::Mint);
    }
    char label[32];
    const int seconds=std::max(0,int(std::ceil(game.seconds)));
    std::snprintf(label,sizeof(label),"%02d:%02d",seconds/60,seconds%60);
    ui.panelBox({582,16,116,68},menu::SurfaceKind::HudGlass,Ink::Background,16.f);
    ui.symbol({592,27,18,18},Glyph::Timer,Ink::Pink);
    ui.text(615,22,22,label,Ink::Background);
    std::snprintf(label,sizeof(label),"ROUND %d",match.round);
    ui.tag({596,55,88,20},label,Ink::Background,Ink::Mint);
    if (!match.playing()) {
        const bool draw=match.winner==district::SabotageMatch::draw;
        ui.panelBox({500,98,280,52},draw ? menu::SurfaceKind::DarkCard : match.winner==0 ? menu::SurfaceKind::RedHeader : menu::SurfaceKind::BlueHeader,
                    Ink::Background,14.f);
        const Ink fg=draw || match.winner==0 ? Ink::Paper : Ink::Background;
        ui.symbol({516,109,28,28},draw ? Glyph::Timer : teamEmblem(match.winner),fg);
        if (!draw) ui.symbol({550,113,22,22},Glyph::Trophy,Ink::Mint);
        ui.text(584,111,20,draw ? "引き分け" : match.winner==0 ? "赤チーム勝利！" : "青チーム勝利！",fg);
    }
}

void drawRespawn(const menu::Canvas& ui,const district::Round& game) {
    ui.panelBox({490,564,300,69},menu::SurfaceKind::HudGlass,Ink::Pink,15.f);
    ui.panelBox({500,574,40,40},menu::SurfaceKind::PinkCard,Ink::Background,10.f);
    ui.symbol({506,580,28,28},Glyph::Skull,Ink::Paper);
    ui.symbol({547,586,18,19},Glyph::ChevronRight,Ink::SubInk);
    if (game.mode==district::Mode::Sabotage) {
        ui.symbol({573,578,32,32},Glyph::Flag,Ink::CyanInk);
        ui.text(620,581,16,"次のラウンドで復帰",Ink::Background);
        return;
    }
    ui.symbol({573,578,32,32},Glyph::Retry,Ink::CyanInk);
    ui.symbol({611,582,23,23},Glyph::Timer,Ink::SubInk);
    number(ui,int(std::ceil(game.respawnRemaining)),640,572,24,Ink::Background);
    ui.text(679,580,14,"復帰まで",Ink::SubInk);
    ui.meter({572,614,197,9},remainingProgress(float(game.respawnRemaining),float(district::batteryRespawnSeconds)),Ink::Mint,7);
}
}
