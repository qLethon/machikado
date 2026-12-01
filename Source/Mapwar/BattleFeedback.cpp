#include "BattleFeedback.h"
#include "MatchResult.h"
#include "MenuUI.h"

namespace battlefeedback {
namespace {
using menu::Glyph;
using menu::Ink;
constexpr float noticeSeconds=2.f;
constexpr size_t maxNotices=3;

struct Appearance { int priority; Glyph from,to; Ink accent; const char* caption; };
Appearance appearance(const Event& event,int local,int team,district::Mode mode) {
    switch (event.kind) {
    case Kind::BatteryTake:
        return {5,Glyph::Battery,event.actor==local ? Glyph::Pointer : Glyph::People,Ink::Mint,
                event.actor==local ? "敵の電池を取った" : "味方が電池を取った"};
    case Kind::BatteryStolen: return {8,Glyph::Battery,Glyph::Warning,Ink::Orange,"自軍の電池が奪われた"};
    case Kind::BatteryDrop: return {5,Glyph::Battery,Glyph::Pin,Ink::Muted,"電池が落ちた"};
    case Kind::BatteryReturn: return {6,Glyph::Battery,Glyph::House,event.team==team ? Ink::Mint : Ink::Muted,
                                       event.team==team ? "自軍の電池が戻った" : "敵の電池が戻った"};
    case Kind::BatteryScore: return {9,Glyph::Battery,Glyph::Trophy,Ink::Mint,"味方が得点"};
    case Kind::EnemyScore: return {9,Glyph::Battery,Glyph::Warning,Ink::Orange,"敵が得点"};
    case Kind::HealthPickup: return {3,Glyph::Plus,Glyph::Health,Ink::Mint,"体力が回復"};
    case Kind::AmmoPickup: return {3,Glyph::Plus,Glyph::Ammo,Ink::Mint,"弾薬を補充"};
    case Kind::Kill: return {4,Glyph::Target,Glyph::Check,Ink::Mint,"撃破"};
    case Kind::Death: return {7,Glyph::Skull,district::teamMode(mode) ? Glyph::Timer : Glyph::Retry,Ink::Orange,
                              mode==district::Mode::Sabotage ? "脱落・次のラウンドを待機" :
                              mode==district::Mode::CaptureBattery ? "撃破された" : "撃破されて復活"};
    case Kind::Respawn: return {6,Glyph::Retry,Glyph::Shield,Ink::Mint,"復活"};
    case Kind::MatchStart: return {5,Glyph::Flag,Glyph::Play,Ink::Mint,"試合開始"};
    case Kind::RoundStart: return {5,Glyph::Flag,Glyph::Play,Ink::Mint,"ラウンド開始"};
    case Kind::RoundWon: return {9,Glyph::Flag,Glyph::Check,Ink::Mint,"ラウンド勝利"};
    case Kind::RoundLost: return {9,Glyph::Flag,Glyph::Close,Ink::Orange,"ラウンド敗北"};
    case Kind::RoundDrawn: return {9,Glyph::Timer,Glyph::Balanced,Ink::Paper,"ラウンド引き分け"};
    case Kind::ScannerAvailable: return {6,Glyph::Pin,Glyph::Radar,Ink::Paper,"中央にスキャナー出現"};
    case Kind::ScannerTaken: return {7,Glyph::Radar,Glyph::Check,Ink::Mint,"味方がスキャナーを取得"};
    case Kind::ScannerLost: return {7,Glyph::Radar,Glyph::Warning,Ink::Orange,"敵がスキャナーを取得"};
    case Kind::Victory: return {10,Glyph::Flag,Glyph::Trophy,Ink::Mint,"勝利"};
    case Kind::Defeat: return {10,Glyph::Flag,Glyph::Close,Ink::Orange,"敗北"};
    case Kind::Draw: return {10,Glyph::People,Glyph::Balanced,Ink::Paper,"引き分け"};
    }
    return {};
}

bool resultKind(Kind k) {return k==Kind::Victory || k==Kind::Defeat || k==Kind::Draw;}
int changedCell(const Event& e) {
    switch (e.kind) {
    case Kind::BatteryTake: case Kind::BatteryStolen: case Kind::BatteryDrop: case Kind::BatteryReturn:
        return e.team;
    default: return -1;
    }
}
std::optional<Kind> outcome(const FMatchResult& result) {
    const auto* me=result.Local();
    if (!me || result.Session==EResultSession::DepartedGuest || result.Mode==district::Mode::Explore) return {};
    if (district::teamMode(result.Mode)) {
        if (me->Team<0 || me->Team>1) return {};
        const int winner=result.WinningTeam();
        if (winner==district::SabotageMatch::undecided) return {};
        return winner==district::SabotageMatch::draw ? Kind::Draw : winner==me->Team ? Kind::Victory : Kind::Defeat;
    }
    if (me->Rank!=1) return Kind::Defeat;
    return result.Rows.Num()>1 && result.Rows[1].Rank==1 ? Kind::Draw : Kind::Victory;
}
}

void Tracker::reset() { *this=Tracker{}; }

std::vector<Event> Tracker::update(const district::Round& game,int local,int roundId,float dt,const FMatchResult* result) {
    using district::Screen;
    using district::BatteryPlace;
    std::vector<Event> events;
    if (game.screen==Screen::Map || game.screen==Screen::Start || !game.battle() || local<0 || local>=district::maxPlayers) {
        if (seat>=0) reset();
        sawLobby=game.screen==Screen::Map || game.screen==Screen::Start;
        return events;
    }
    const bool sabotage=game.mode==district::Mode::Sabotage;
    const int side=district::teamMode(game.mode) ? game.battery.teams[local] : -1;
    const bool nextRound=sabotage && seat==local && mode==game.mode && sabotageRound>0 &&
        game.sabotage.round>sabotageRound && screen!=Screen::Result;
    const bool newRound=seat!=local || generation!=roundId || game.mode!=mode || nextRound || (screen==Screen::Result && game.screen==Screen::Play);
    if (newRound) {
        const bool atStart=game.screen==Screen::Play && (sabotage ?
            game.sabotage.playing() && game.seconds>=district::SabotageMatch::roundSeconds-1.f :
            game.seconds>=district::ffaSeconds-1.f && !game.lastElimination && game.battery.captures==std::array<int,2>{} &&
            std::all_of(game.battery.cells.begin(),game.battery.cells.end(),[](const auto& c){return c.place==BatteryPlace::Home;}));
        if (atStart && nextRound) events.push_back({Kind::RoundStart,side});
        else if (atStart && (!sabotage || game.sabotage.round==1) && (sawLobby || (seat==local && roundId!=generation)))
            events.push_back({Kind::MatchStart,side});
        notices.clear();
        finished=game.screen==Screen::Result;
    } else {
        if (game.mode==district::Mode::CaptureBattery && side>=0 && side==team) {
            for (int owner=0;owner<2;++owner) {
                const int scoringSide=1-owner,scored=game.battery.captures[scoringSide]-scores[scoringSide];
                if (scored>0) events.push_back({scoringSide==side ? Kind::BatteryScore : Kind::EnemyScore,scoringSide,-1,scored});
                const auto& was=cells[owner];
                const auto& now=game.battery.cells[owner];
                if (now.place==was.place && now.carrier==was.carrier) continue;
                if (now.place==BatteryPlace::Carried)
                    events.push_back({owner==side ? Kind::BatteryStolen : Kind::BatteryTake,owner,now.carrier});
                else if (now.place==BatteryPlace::Dropped) events.push_back({Kind::BatteryDrop,owner});
                else if (!scored) events.push_back({Kind::BatteryReturn,owner});
            }
        }
        if (game.lastElimination>lastKill) {
            for (const auto& kill:game.eliminations)
                if (kill.serial>lastKill && kill.killer==local && kill.victim!=local)
                    events.push_back({Kind::Kill,-1,kill.victim,1,kill.lifeKills});
        }
        if (game.respawns>deaths) events.push_back({Kind::Death});
        else if (waiting && !game.waitingToRespawn() && game.health>0) events.push_back({Kind::Respawn});
        if (sabotage && side>=0 && side==team && screen==Screen::Play && game.screen==Screen::Play &&
            game.sabotage.playing() && scanner!=game.sabotage.scanner) {
            const int owner=game.sabotage.scanner;
            if (scanner==district::SabotageMatch::scannerPending && owner==district::SabotageMatch::scannerAvailable)
                events.push_back({Kind::ScannerAvailable});
            else if (scanner<0 && owner>=0) events.push_back({owner==side ? Kind::ScannerTaken : Kind::ScannerLost,owner});
        }
        if (sabotage && side>=0 && game.screen!=Screen::Result && sabotageWinner!=game.sabotage.winner && !game.sabotage.playing()) {
            const int winner=game.sabotage.winner;
            if (winner==district::SabotageMatch::draw) events.push_back({Kind::RoundDrawn});
            else events.push_back({winner==side ? Kind::RoundWon : Kind::RoundLost,side});
        }
        for (int i=0;i<2;++i) {
            const int count=game.pickupCounts[local][i];
            if (supplies[i]>=0 && count>supplies[i]) events.push_back({i==0 ? Kind::HealthPickup : Kind::AmmoPickup,-1,local,count-supplies[i]});
        }
    }
    if (!finished && game.screen==Screen::Result && result) {
        if (auto kind=outcome(*result)) events.push_back({*kind,side});
        finished=true;
    }
    seat=local;generation=roundId;team=side;mode=game.mode;screen=game.screen;sawLobby=false;
    sabotageRound=game.sabotage.round;sabotageWinner=game.sabotage.winner;
    scanner=game.sabotage.scanner;
    cells=game.battery.cells;scores=game.battery.captures;supplies=game.pickupCounts[local];
    lastKill=game.lastElimination;deaths=game.respawns;waiting=game.waitingToRespawn();
    for (auto& n:notices) n.remaining-=std::max(0.f,dt);
    std::erase_if(notices,[](const Notice& n){return n.remaining<=0;});
    for (const auto& e:events) {
        const bool scored=e.kind==Kind::BatteryScore || e.kind==Kind::EnemyScore;
        const int owner=scored ? 1-e.team : changedCell(e);
        std::erase_if(notices,[&](const Notice& n){
            return (n.event.kind==e.kind && n.event.team==e.team) || (owner>=0 && changedCell(n.event)==owner);
        });
        const int priority=appearance(e,seat,team,mode).priority;
        const auto pos=std::find_if(notices.begin(),notices.end(),[&](const Notice& n){return appearance(n.event,seat,team,mode).priority<=priority;});
        notices.insert(pos,{e,noticeSeconds});
        if (notices.size()>maxNotices) notices.pop_back();
    }
    return events;
}

void draw(const menu::Canvas& ui,const Tracker& t) {
    if (t.notices.empty() || t.screen==district::Screen::Pause) return;
    const auto& n=t.notices.front();
    const auto& e=n.event;
    const auto look=appearance(e,t.seat,t.team,t.mode);
    const float strength=n.remaining/noticeSeconds;
    if (t.screen==district::Screen::Result) {
        if (resultKind(e.kind)) ui.box({57,92,283*strength,4},look.accent);
        return;
    }
    const float x=36,y=184;
    ui.panelBox({x,y,282,44},menu::SurfaceKind::Toast,look.accent,12.f);
    float iconX=x+11;
    if (e.team>=0) {
        ui.symbol({iconX,y+9,24,24},e.team==0 ? Glyph::Sun : Glyph::Moon,e.team==0 ? Ink::RedTeam : Ink::BlueTeam);
        iconX+=29;
    }
    ui.symbol({iconX,y+7,29,29},look.from,Ink::Paper);
    ui.symbol({iconX+32,y+14,13,15},Glyph::ChevronRight,Ink::DarkSub);
    ui.symbol({iconX+47,y+7,29,29},look.to,look.accent);
    ui.text(iconX+83,y+12,15,look.caption,Ink::Paper);
    if (e.count>1 && (e.kind==Kind::HealthPickup || e.kind==Kind::AmmoPickup)) {
        char count[20];
        std::snprintf(count,sizeof(count),"×%d",e.count);
        ui.text(x+224,y+12,15,count,look.accent);
    }
    ui.box({x+8,y+40,(266.f)*strength,3},look.accent);
    const bool score=e.kind==Kind::BatteryScore || e.kind==Kind::EnemyScore;
    if (!t.waiting && t.mode==district::Mode::CaptureBattery && e.team>=0 && e.kind!=Kind::MatchStart) {
        const int owner=score ? 1-e.team : e.team;
        const float rowY=owner==t.team ? 43.f : 79.f;
        ui.box({31-5*strength,rowY,3+5*strength,27},look.accent);
    }
    for (const auto& notice:t.notices) {
        const Kind kind=notice.event.kind;
        if (kind!=Kind::HealthPickup && kind!=Kind::AmmoPickup) continue;
        const menu::Rect r=kind==Kind::HealthPickup ? menu::Rect{36,631,201,3} : menu::Rect{798,614,232,3};
        ui.box({r.x,r.y,r.w*notice.remaining/noticeSeconds,r.h},Ink::Mint);
    }
}
}
