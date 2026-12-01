#include "MapwarGame.h"

const FMatchResultRow* FMatchResult::Local() const {
    return Rows.FindByPredicate([this](const auto& row){return row.Seat==LocalSeat;});
}

int FMatchResult::WinningTeam() const {
    if (Mode==district::Mode::Sabotage) return SabotageWinner;
    return TeamScore[0]==TeamScore[1] ? -1 : TeamScore[0]>TeamScore[1] ? 0 : 1;
}

void FMatchResult::RankAndReward() {
    const bool team=district::teamMode(Mode),walk=Mode==district::Mode::Explore;
    const auto place=[](const FMatchResultRow& row){return district::placement(row.Kills,row.Deaths);};
    Rows.Sort([&](const FMatchResultRow& a,const FMatchResultRow& b) {
        if (!walk && place(a)!=place(b)) return place(a)>place(b);
        return a.Seat<b.Seat;
    });
    int rank=1;
    for (int i=0;i<Rows.Num();++i) {
        auto& row=Rows[i];
        if (i && place(row)!=place(Rows[i-1])) rank=i+1;
        row.Rank=walk ? 0 : rank;
        const bool winner=team ? (row.Team>=0 && row.Team==WinningTeam()) :
            (rank==1 && (Rows.Num()==1 || place(Rows[0])>place(Rows[1])));
        row.Reward=walk ? district::exploreReward(row.Seconds) : district::combatReward(row.Kills,row.Detail,winner);
    }
}

void AMapwarController::CaptureMatchResult(bool departingGuest) {
    if (MatchResult) return;
    FMatchResult report;
    const bool online=Room.Stage!=ERoomStage::Offline;
    report.Mode=Game.mode;
    report.Session=departingGuest ? EResultSession::DepartedGuest : !online ? EResultSession::Solo :
        Room.Master ? EResultSession::Host : EResultSession::Guest;
    report.LocalSeat=online ? Room.LocalId : 0;
    report.TeamScore=Game.mode==district::Mode::Sabotage ? Game.sabotage.wins : Game.battery.captures;
    if (Game.mode==district::Mode::Sabotage && !departingGuest) report.SabotageWinner=Game.sabotage.winner;
    for (int id=0;id<district::maxPlayers;++id) {
        const auto* seat=online ? Room.Seats.Find(id) : nullptr;
        if (online ? !seat : id>Game.soloBotCount()) continue;
        auto& row=report.Rows.AddDefaulted_GetRef();
        row.Seat=id; row.Name=UTF8_TO_TCHAR(Room.PlayerName(id,online));
        row.Team=Game.battery.teams[id]; row.CPU=!online && id!=0;
        row.Level=online ? Room.PlayerLevel(id) : row.CPU ? 0 : district::playerLevel(Profiles.Experience);
        row.Seconds=FMath::Max(0,int(Game.elapsed));
        row.Detail=Game.matchDetails[id];
        if (seat) {
            row.Kills=seat->Score; row.Deaths=seat->Respawns; row.Shots=seat->Shots;
            const auto& final=Room.FinalRows[id];
            if (final.Seconds>=0) { row.Detail=final.Detail; row.Seconds=final.Seconds; }
        } else {
            const district::Runner& runner=id==0 ? static_cast<const district::Runner&>(Game) : Game.bots[id-1];
            row.Kills=runner.score; row.Deaths=runner.respawns; row.Shots=runner.shots;
        }
    }
    report.RankAndReward();
    const auto* local=report.Local();
    if (!local) return;
    report.Seconds=local->Seconds;
    Profiles.Award(local->Reward);
    report.TotalXP=Profiles.Experience;
    report.PreviousXP=report.TotalXP-local->Reward.xp;
    report.TotalTP=Profiles.ToyPoints;
    MatchResult=MoveTemp(report);
}

void AMapwarHUD::DrawMatchResult(const FMatchResult& report,const menu::Canvas& ui) {
    using menu::Glyph;
    using menu::Ink;
    using menu::SurfaceKind;
    const auto* me=report.Local();
    if (!me) return;
    const bool battery=report.Mode==district::Mode::CaptureBattery,sabotage=report.Mode==district::Mode::Sabotage;
    const bool team=district::teamMode(report.Mode),walk=report.Mode==district::Mode::Explore;
    auto label=[&](float x,float y,float size,const FString& value,Ink ink) {ui.text(x,y,size,TCHAR_TO_UTF8(*value),ink);};
    auto number=[&](float x,float y,int value,Ink ink,float size=16.f) {label(x,y,size,FString::FromInt(value),ink);};
    constexpr menu::ResultCard card{};
    ui.panelBox({0,0,1280,82},SurfaceKind::HudGlass,Ink::Mint,0.f);
    ui.symbol({47,30,40,40},walk ? Glyph::Walk : battery ? Glyph::Battery : sabotage ? Glyph::Shield : Glyph::Target,Ink::Mint);
    ui.text(100,28,30,sabotage ? "試合結果" : "ラウンド結果",Ink::Paper);
    ui.panelBox({334,34,152,28},SurfaceKind::Recessed,Ink::Mint,6.f);
    ui.centered({334,34,152,28},district::modeName(report.Mode),14,Ink::Muted);
    ui.panelBox({882,31,154,36},SurfaceKind::Recessed,Ink::Mint,7.f);
    ui.symbol({894,37,24,24},Glyph::Timer,Ink::Muted);
    label(928,37,20,FString::Printf(TEXT("%d:%02d"),report.Seconds/60,report.Seconds%60),Ink::Paper);
    ui.quit(card.quit);

    const int winningSide=report.WinningTeam();
    const bool scoresTied=winningSide==district::SabotageMatch::draw;
    const bool departed=sabotage && report.Session==EResultSession::DepartedGuest;
    const bool teamWin=team && me->Team>=0 && me->Team==winningSide;
    const bool tiedFirst=!team && me->Rank==1 && report.Rows.Num()>1 && report.Rows[1].Rank==1;
    const bool win=team ? teamWin : me->Rank==1 && !tiedFirst;
    const Ink accent=walk ? Ink::Mint : (win || (me->Rank==1 && !team)) ? Ink::Orange : Ink::Seafoam;
    ui.panelBox({45,90,307,450},SurfaceKind::Panel,accent,10.f);
    ui.box({55,90,287,4},accent);
    if ((team && scoresTied) || tiedFirst) {
        ui.panelBox({114,116,132,82},SurfaceKind::Recessed,accent,8.f);
        ui.box({134,134,88,14},accent); ui.box({134,165,88,14},accent);
    } else {
        const Glyph badge=departed ? Glyph::Exit : walk ? Glyph::Walk : win ? Glyph::Trophy : team ? Glyph::Shield : Glyph::Medal;
        ui.panelBox({122,106,120,104},SurfaceKind::Recessed,accent,10.f);
        ui.symbol({134,111,97,97},badge,accent);
        if (team && !win && !departed) ui.symbol({218,174,32,32},Glyph::Close,Ink::Orange);
        if (tiedFirst) ui.symbol({218,174,32,32},Glyph::People,accent);
    }
    if (team) {
        ui.text(76,218,32,departed ? "途中退出" : scoresTied ? "引き分け" : teamWin ? "勝利" : "敗北",accent);
        const int target=sabotage ? district::SabotageMatch::target : district::BatteryMatch::target;
        for (int side=0;side<2;++side) {
            const float y=283+36.f*side;
            const auto ink=side==0 ? Ink::RedTeam : Ink::BlueTeam;
            ui.symbol({70,y,24,24},battery ? Glyph::Battery : side==0 ? Glyph::Sun : Glyph::Moon,ink);
            ui.meter({107,y+6,148,12},float(report.TeamScore[side])/target,ink,target);
            number(267,y-2,report.TeamScore[side],ink,22);
            if (side==me->Team) ui.symbol({308,y,22,22},Glyph::Person,Ink::Paper);
        }
    } else if (walk) {
        ui.text(76,218,30,"散策完了",accent);
        ui.symbol({72,278,38,38},Glyph::Timer,Ink::Seafoam);
        label(122,275,28,FString::Printf(TEXT("%d:%02d"),report.Seconds/60,report.Seconds%60),Ink::Paper);
    } else {
        label(76,214,38,FString::Printf(TEXT("%d 位"),me->Rank),accent);
        label(199,235,17,FString::Printf(TEXT("/ %d 人"),report.Rows.Num()),Ink::Muted);
        // Podium columns remain distinguishable by height even without the rank numerals.
        constexpr int ranks[]={2,1,3};
        constexpr float heights[]={36,56,23};
        for (int col=0;col<3;++col) {
            if (ranks[col]>report.Rows.Num()) continue;
            const float x=80+77.f*col;
            const bool own=ranks[col]==me->Rank;
            ui.panelBox({x,341-heights[col],70,heights[col]},own ? SurfaceKind::CardActive : SurfaceKind::Card,own ? accent : Ink::Grid,5.f);
            if (own) {
                ui.box({x+6,341-heights[col],58,4},accent);
                ui.symbol({x+23,314-heights[col],24,24},Glyph::Person,accent);
            }
        }
    }
    ui.box({65,359,266,1},Ink::Grid);
    label(70,372,FMath::Min(22.f,250.f/FMath::Max(1,me->Name.Len())),me->Name,Ink::Paper);
    auto stat=[&](float x,Glyph icon,const char* title,int value,Ink ink) {
        ui.panelBox({x-6,422,126,84},SurfaceKind::Recessed,ink,7.f);
        ui.symbol({x+4,432,32,32},icon,ink); number(x+48,430,value,Ink::Paper,24);
        ui.text(x+4,478,13,title,Ink::Muted);
    };
    if (walk) {
        stat(71,Glyph::Ammo,"発射数",me->Shots,Ink::Seafoam);
        stat(207,Glyph::People,"参加人数",report.Rows.Num(),Ink::Seafoam);
    } else {
        stat(71,Glyph::Headshot,"ヘッドショット",me->Detail.headshots,Ink::Mint);
        stat(207,Glyph::Power,"最多連続キル",me->Detail.bestStreak,Ink::Orange);
    }

    const float rowHeight=FMath::Clamp((260.f-(team ? 40.f : 0.f))/report.Rows.Num(),22.f,38.f);
    const float tableBottom=137+rowHeight*report.Rows.Num()+(team ? 40.f : 0.f);
    ui.panelBox({369,90,866,tableBottom-90},SurfaceKind::Panel,Ink::Mint,10.f);
    ui.panelBox({379,95,846,30},SurfaceKind::Recessed,Ink::Mint,5.f);
    constexpr float rankX=393,levelX=454,nameX=526,killsX=746,deathsX=812,kdX=886,missionX=972,xpX=1060,tpX=1150;
    ui.symbol({rankX,99,20,20},walk ? Glyph::Person : Glyph::Medal,Ink::Muted);
    ui.text(levelX,102,13,"開始Lv",Ink::Muted);
    ui.text(nameX,100,15,walk ? "散策メンバー" : "プレイヤー",Ink::Paper);
    ui.symbol({killsX,99,20,20},Glyph::Target,Ink::Mint);
    ui.symbol({deathsX,99,20,20},Glyph::Skull,Ink::Orange);
    ui.text(kdX,102,13,"K/D",Ink::Muted);
    ui.symbol({missionX,99,20,20},battery ? Glyph::Battery : Glyph::Ammo,Ink::Muted);
    ui.symbol({xpX,99,20,20},Glyph::Experience,Ink::Mint);
    ui.symbol({tpX,99,20,20},Glyph::Coin,Ink::Orange);
    float y=132;
    auto group=[&](int side) {
        const Ink sideInk=side<0 ? Ink::Mint : side==0 ? Ink::RedTeam : Ink::BlueTeam;
        if (side>=0) {
            ui.panelBox({383,y,835,18},side==0 ? SurfaceKind::RedHeader : SurfaceKind::BlueHeader,sideInk,4.f);
            ui.text(398,y+1,12,side==0 ? "レッドチーム" : "ブルーチーム",Ink::Paper);
            if (side==winningSide)
                ui.symbol({509,y+1,16,16},Glyph::Trophy,Ink::Orange);
            y+=20;
        }
        int idx=0;
        for (const auto& row:report.Rows) {
            if (side>=0 && row.Team!=side) continue;
            const bool own=row.Seat==report.LocalSeat;
            const auto ink=own ? Ink::Mint : Ink::Paper;
            if (own) ui.panelBox({383,y-1,835,rowHeight-2},SurfaceKind::CardActive,Ink::Mint,4.f);
            else if (idx%2==1) ui.panelBox({383,y-1,835,rowHeight-2},SurfaceKind::Recessed,Ink::Grid,3.f);
            number(rankX,y+2,walk ? row.Seat+1 : row.Rank,ink);
            label(levelX,y+2,15,row.CPU ? TEXT("CPU") : row.Level ? FString::FromInt(row.Level) : TEXT("—"),ink);
            if (own) ui.symbol({nameX-20,y+4,15,15},Glyph::Person,Ink::Mint);
            label(nameX,y+2,FMath::Min(16.f,190.f/FMath::Max(1,row.Name.Len())),row.Name,ink);
            number(killsX,y+2,row.Kills,ink); number(deathsX,y+2,row.Deaths,ink);
            label(kdX,y+2,15,FString::Printf(TEXT("%.2f"),double(row.Kills)/FMath::Max(1,row.Deaths)),ink);
            number(missionX,y+2,battery ? row.Detail.captures : row.Shots,ink);
            if (row.CPU || (!own && (row.Level==0 || report.Session==EResultSession::DepartedGuest))) {
                ui.text(xpX,y+2,15,"—",Ink::Muted); ui.text(tpX,y+2,15,"—",Ink::Muted);
            } else {
                number(xpX,y+2,row.Reward.xp,ink); number(tpX,y+2,row.Reward.tp,ink);
            }
            y+=rowHeight;
            ++idx;
        }
    };
    if (team) {group(0);group(1);} else group(-1);

    const float chartTop=tableBottom+32,chartHeight=510-chartTop;
    if (!walk) {
        ui.text(372,tableBottom+8,14,"武器種別キル",Ink::Muted);
        const int peak=std::max(1,*std::max_element(me->Detail.weaponKills.begin(),me->Detail.weaponKills.end()));
        for (int slot=0;slot<int(me->Detail.weaponKills.size());++slot) {
            const float x=369+124.f*slot;
            const int kills=me->Detail.weaponKills[slot];
            const float artHeight=FMath::Min(78.f,chartHeight*.45f);
            ui.panelBox({x,chartTop,119,chartHeight},kills>0 ? SurfaceKind::Card : SurfaceKind::Panel,kills>0 ? Ink::Mint : Ink::Grid,8.f);
            ui.panelBox({x+5,chartTop+5,109,artHeight-2},SurfaceKind::Recessed,Ink::Grid,5.f);
            ui.weaponArt({x+5,chartTop+4,109,artHeight},slot);
            ui.centered({x+4,chartTop+artHeight+4,111,18},district::weapons[slot].categoryName,12,kills>0 ? Ink::Paper : Ink::Muted);
            const float graphTop=chartTop+artHeight+26,graphHeight=FMath::Max(6.f,500.f-graphTop);
            ui.panelBox({x+12,graphTop,14,graphHeight},SurfaceKind::Recessed,Ink::Grid,4.f);
            const float filled=graphHeight*kills/peak;
            if (filled>0) ui.panelBox({x+12,graphTop+graphHeight-filled,14,filled},SurfaceKind::Primary,Ink::Mint,4.f);
            ui.centered({x+34,graphTop,78,graphHeight},TCHAR_TO_UTF8(*FString::FromInt(kills)),22,kills ? Ink::Mint : Ink::Muted);
        }
    } else {
        ui.panelBox({369,chartTop,866,chartHeight},SurfaceKind::Panel,Ink::Mint,10.f);
        ui.text(372,tableBottom+8,14,"散策ボーナス",Ink::Muted);
        const int minutes=FMath::Clamp(me->Seconds/60,0,30);
        const float side=FMath::Clamp(chartHeight*.26f,32.f,62.f),iconsY=chartTop+chartHeight*.21f;
        const float arrowY=iconsY+(side-26)*.5f;
        ui.symbol({397,iconsY,side,side},Glyph::Walk,Ink::Mint);
        ui.symbol({480,arrowY,26,26},Glyph::ChevronRight,Ink::Muted);
        ui.symbol({541,iconsY,side,side},Glyph::Timer,Ink::Paper);
        number(610,iconsY+7,minutes,Ink::Paper,29);
        ui.text(660,iconsY+20,15,"分",Ink::Muted);
        ui.symbol({712,arrowY,26,26},Glyph::ChevronRight,Ink::Muted);
        ui.symbol({774,iconsY,side,side},Glyph::Experience,Ink::Mint);
        number(843,iconsY+7,me->Reward.xp,Ink::Paper,28);
        ui.symbol({995,iconsY,side,side},Glyph::Coin,Ink::Orange);
        number(1064,iconsY+7,me->Reward.tp,Ink::Paper,28);
        ui.meter({398,478,804,10},minutes/30.f,Ink::Mint,30);
        ui.text(398,491,13,"0 分",Ink::Muted); ui.text(1153,491,13,"30 分",Ink::Muted);
    }
    FString breakdown;
    if (walk) breakdown=FString::Printf(TEXT("散策ボーナス   %d 分 × 10 XP"),FMath::Clamp(me->Seconds/60,0,30));
    else {
        breakdown=FString::Printf(TEXT("経験値内訳    参加 40    撃破 %d    ヘッドショット %d"),15*me->Kills,5*me->Detail.headshots);
        if (battery) breakdown+=FString::Printf(TEXT("    持ち帰り %d"),50*me->Detail.captures);
        if (win) breakdown+=TEXT("    勝利 25");
    }
    label(375,521,13,breakdown,Ink::Muted);

    const int level=district::playerLevel(report.TotalXP);
    const int64 start=district::levelStart(level),next=district::levelStart(level+1);
    const bool max=level==district::maxPlayerLevel,advanced=district::playerLevel(report.PreviousXP)<level;
    auto fraction=[&](int64 xp){return FMath::Clamp(float(xp-start)/float(next-start),0.f,1.f);};
    ui.panelBox({45,558,1190,125},SurfaceKind::Panel,Ink::Mint,10.f);
    ui.panelBox({58,572,148,96},SurfaceKind::Recessed,advanced ? Ink::Orange : Ink::Mint,8.f);
    ui.symbol({68,582,38,38},Glyph::Medal,advanced ? Ink::Orange : Ink::Seafoam);
    label(114,585,23,FString::Printf(TEXT("Lv. %d"),level),Ink::Paper);
    if (advanced) {ui.symbol({68,635,19,19},Glyph::Plus,Ink::Orange);ui.text(94,636,13,"レベルアップ",Ink::Orange);}
    ui.symbol({228,574,32,32},Glyph::Experience,Ink::Mint);
    label(270,574,23,FString::Printf(TEXT("+%d XP"),me->Reward.xp),Ink::Mint);
    const float before=max ? (advanced ? 0.f : 1.f) : fraction(report.PreviousXP),after=max ? 1.f : fraction(report.TotalXP);
    ui.panelBox({226,617,306,12},SurfaceKind::Recessed,Ink::Grid,4.f);
    if (before>0) ui.box({226,617,306*before,12},Ink::Seafoam);
    if (after>before) ui.box({226+306*before,617,306*(after-before),12},Ink::Mint);
    label(226,637,13,max ? TEXT("最高レベル") : FString::Printf(TEXT("次のレベルまで %lld XP"),next-report.TotalXP),Ink::Muted);
    label(226,656,12,FString::Printf(TEXT("累計 %lld XP"),report.TotalXP),Ink::Muted);
    ui.symbol({558,574,32,32},Glyph::Coin,Ink::Orange);
    label(598,576,21,FString::Printf(TEXT("+%d TP"),me->Reward.tp),Ink::Orange);
    const float earned=report.TotalTP>0 ? FMath::Clamp(float(me->Reward.tp)/float(report.TotalTP),0.f,1.f) : 0.f;
    ui.panelBox({558,617,143,12},SurfaceKind::Recessed,Ink::Orange,4.f);
    if (earned>0) ui.box({558+143*(1-earned),617,143*earned,12},Ink::Orange);
    label(556,638,14,FString::Printf(TEXT("所持 %lld TP"),report.TotalTP),Ink::Paper);
    if (report.Session==EResultSession::Guest)
        ui.action(card.replay,menu::Glyph::Waiting,"ホストを待っています","",menu::Style::Disabled);
    else if (report.Session!=EResultSession::DepartedGuest) {
        const bool replay=report.Session==EResultSession::Solo;
        ui.action(card.replay,replay ? menu::Glyph::Retry : menu::Glyph::People,
                  replay ? "リトライ" : "ロビーに戻る","Enter",menu::Style::Primary);
    }
    const bool online=report.Session==EResultSession::Host || report.Session==EResultSession::Guest;
    ui.action(card.leave,report.Session==EResultSession::Host ? menu::Glyph::Close : menu::Glyph::Back,
        report.Session==EResultSession::Solo ? "ロビーに戻る" :
        report.Session==EResultSession::Host ? "部屋を解散" : online ? "部屋を退出" : "タイトルに戻る",online ? "Esc" : "M");
}
