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
    const auto* me=report.Local();
    if (!me) return;
    const bool battery=report.Mode==district::Mode::CaptureBattery,sabotage=report.Mode==district::Mode::Sabotage;
    const bool team=district::teamMode(report.Mode),walk=report.Mode==district::Mode::Explore;
    auto label=[&](float x,float y,float size,const FString& value,Ink ink) {ui.text(x,y,size,TCHAR_TO_UTF8(*value),ink);};
    auto number=[&](float x,float y,int value,Ink ink,float size=16.f) {label(x,y,size,FString::FromInt(value),ink);};
    constexpr menu::ResultCard card{};
    ui.symbol({47,28,46,46},walk ? Glyph::Walk : battery ? Glyph::Battery : sabotage ? Glyph::Shield : Glyph::Target,Ink::Mint);
    ui.text(106,26,33,sabotage ? "試合結果" : "ラウンド結果",Ink::Paper);
    ui.text(345,41,16,district::modeName(report.Mode),Ink::Muted);
    ui.symbol({892,35,27,27},Glyph::Timer,Ink::Muted);
    label(931,37,21,FString::Printf(TEXT("%d:%02d"),report.Seconds/60,report.Seconds%60),Ink::Paper);
    ui.quit(card.quit);

    const int winningSide=report.WinningTeam();
    const bool scoresTied=winningSide==district::SabotageMatch::draw;
    const bool departed=sabotage && report.Session==EResultSession::DepartedGuest;
    const bool teamWin=team && me->Team>=0 && me->Team==winningSide;
    const bool tiedFirst=!team && me->Rank==1 && report.Rows.Num()>1 && report.Rows[1].Rank==1;
    const bool win=team ? teamWin : me->Rank==1 && !tiedFirst;
    const Ink accent=walk ? Ink::Mint : (win || (me->Rank==1 && !team)) ? Ink::Orange : Ink::Seafoam;
    ui.box({45,90,307,450},Ink::Panel);
    ui.box({45,90,307,4},accent);
    if ((team && scoresTied) || tiedFirst) {
        ui.box({134,134,88,14},accent); ui.box({134,165,88,14},accent);
    } else {
        const Glyph badge=departed ? Glyph::Exit : walk ? Glyph::Walk : win ? Glyph::Trophy : team ? Glyph::Shield : Glyph::Medal;
        ui.symbol({134,111,97,97},badge,accent);
        if (team && !win && !departed) ui.symbol({218,174,32,32},Glyph::Close,Ink::Orange);
        if (tiedFirst) ui.symbol({218,174,32,32},Glyph::People,accent);
    }
    if (team) {
        ui.text(76,218,34,departed ? "途中退出" : scoresTied ? "引き分け" : teamWin ? "勝利" : "敗北",accent);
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
        ui.text(76,218,32,"散策完了",accent);
        ui.symbol({72,278,39,39},Glyph::Timer,Ink::Seafoam);
        label(124,274,29,FString::Printf(TEXT("%d:%02d"),report.Seconds/60,report.Seconds%60),Ink::Paper);
    } else {
        label(76,214,40,FString::Printf(TEXT("%d 位"),me->Rank),accent);
        label(199,235,18,FString::Printf(TEXT("/ %d 人"),report.Rows.Num()),Ink::Muted);
        // Podium columns remain distinguishable by height even without the rank numerals.
        constexpr int ranks[]={2,1,3};
        constexpr float heights[]={36,56,23};
        for (int col=0;col<3;++col) {
            if (ranks[col]>report.Rows.Num()) continue;
            const float x=80+77.f*col;
            const bool own=ranks[col]==me->Rank;
            ui.box({x,341-heights[col],70,heights[col]},own ? accent : Ink::Grid);
            if (own) ui.symbol({x+23,315-heights[col],24,24},Glyph::Person,accent);
        }
    }
    ui.box({65,359,266,1},Ink::Grid);
    label(70,372,FMath::Min(23.f,250.f/FMath::Max(1,me->Name.Len())),me->Name,Ink::Paper);
    auto stat=[&](float x,Glyph icon,const char* title,int value,Ink ink) {
        ui.symbol({x,430,35,35},icon,ink); number(x+47,428,value,Ink::Paper,24);
        ui.text(x,478,14,title,Ink::Muted);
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
    ui.box({369,90,866,tableBottom-90},Ink::Panel);
    constexpr float rankX=393,levelX=454,nameX=526,killsX=746,deathsX=812,kdX=886,missionX=972,xpX=1060,tpX=1150;
    ui.symbol({rankX,98,21,21},walk ? Glyph::Person : Glyph::Medal,Ink::Muted);
    ui.text(levelX,101,14,"開始Lv",Ink::Muted);
    ui.text(nameX,99,16,walk ? "散策メンバー" : "プレイヤー",Ink::Paper);
    ui.symbol({killsX,98,21,21},Glyph::Target,Ink::Mint);
    ui.symbol({deathsX,98,21,21},Glyph::Skull,Ink::Orange);
    ui.text(kdX,101,14,"K/D",Ink::Muted);
    ui.symbol({missionX,98,21,21},battery ? Glyph::Battery : Glyph::Ammo,Ink::Muted);
    ui.symbol({xpX,98,21,21},Glyph::Experience,Ink::Mint);
    ui.symbol({tpX,98,21,21},Glyph::Coin,Ink::Orange);
    float y=131;
    auto group=[&](int side) {
        const Ink sideInk=side<0 ? Ink::Mint : side==0 ? Ink::RedTeam : Ink::BlueTeam;
        if (side>=0) {
            ui.box({383,y,835,18},Ink::Grid);
            ui.box({383,y,5,18},sideInk);
            ui.text(398,y,13,side==0 ? "レッドチーム" : "ブルーチーム",sideInk);
            if (side==winningSide)
                ui.symbol({509,y,17,17},Glyph::Trophy,sideInk);
            y+=20;
        }
        for (const auto& row:report.Rows) {
            if (side>=0 && row.Team!=side) continue;
            const bool own=row.Seat==report.LocalSeat;
            const auto ink=own ? Ink::Mint : Ink::Paper;
            if (own) ui.box({383,y-1,835,rowHeight-1},Ink::Teal);
            ui.box({383,y+rowHeight-2,835,1},Ink::Grid);
            number(rankX,y,walk ? row.Seat+1 : row.Rank,ink);
            label(levelX,y,15,row.CPU ? TEXT("CPU") : row.Level ? FString::FromInt(row.Level) : TEXT("—"),ink);
            if (own) ui.symbol({nameX-20,y+2,16,16},Glyph::Person,Ink::Mint);
            label(nameX,y,FMath::Min(16.f,190.f/FMath::Max(1,row.Name.Len())),row.Name,ink);
            number(killsX,y,row.Kills,ink); number(deathsX,y,row.Deaths,ink);
            label(kdX,y,15,FString::Printf(TEXT("%.2f"),double(row.Kills)/FMath::Max(1,row.Deaths)),ink);
            number(missionX,y,battery ? row.Detail.captures : row.Shots,ink);
            if (row.CPU || (!own && (row.Level==0 || report.Session==EResultSession::DepartedGuest))) {
                ui.text(xpX,y,15,"—",Ink::Muted); ui.text(tpX,y,15,"—",Ink::Muted);
            } else {
                number(xpX,y,row.Reward.xp,ink); number(tpX,y,row.Reward.tp,ink);
            }
            y+=rowHeight;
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
            ui.box({x,chartTop,119,chartHeight},Ink::Panel);
            ui.weaponArt({x+3,chartTop+3,113,artHeight},slot);
            ui.text(x+6,chartTop+artHeight+2,13,district::weapons[slot].categoryName,Ink::Paper);
            const float graphTop=chartTop+artHeight+24,graphHeight=FMath::Max(4.f,502.f-graphTop);
            ui.box({x+9,graphTop,18,graphHeight},Ink::Grid);
            const float filled=graphHeight*kills/peak;
            if (filled>0) ui.box({x+9,graphTop+graphHeight-filled,18,filled},Ink::Mint);
            number(x+48,graphTop+graphHeight*.5f-10,kills,kills ? Ink::Mint : Ink::Muted,20);
        }
    } else {
        ui.box({369,chartTop,866,chartHeight},Ink::Panel);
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
    ui.box({45,558,1190,125},Ink::Panel);
    ui.symbol({63,581,42,42},Glyph::Medal,advanced ? Ink::Orange : Ink::Seafoam);
    label(115,578,25,FString::Printf(TEXT("Lv. %d"),level),Ink::Paper);
    if (advanced) {ui.symbol({66,636,20,20},Glyph::Plus,Ink::Orange);ui.text(94,636,14,"レベルアップ",Ink::Orange);}
    ui.symbol({228,574,33,33},Glyph::Experience,Ink::Mint);
    label(272,574,23,FString::Printf(TEXT("+%d XP"),me->Reward.xp),Ink::Mint);
    const float before=max ? (advanced ? 0.f : 1.f) : fraction(report.PreviousXP),after=max ? 1.f : fraction(report.TotalXP);
    ui.box({226,617,306,12},Ink::Grid);
    if (before>0) ui.box({226,617,306*before,12},Ink::Seafoam);
    if (after>before) ui.box({226+306*before,617,306*(after-before),12},Ink::Mint);
    label(226,637,13,max ? TEXT("最高レベル") : FString::Printf(TEXT("次のレベルまで %lld XP"),next-report.TotalXP),Ink::Muted);
    label(226,656,12,FString::Printf(TEXT("累計 %lld XP"),report.TotalXP),Ink::Muted);
    ui.symbol({558,574,34,34},Glyph::Coin,Ink::Orange);
    label(600,576,21,FString::Printf(TEXT("+%d TP"),me->Reward.tp),Ink::Orange);
    const float earned=report.TotalTP>0 ? FMath::Clamp(float(me->Reward.tp)/float(report.TotalTP),0.f,1.f) : 0.f;
    ui.box({558,617,143,12},report.TotalTP>0 ? Ink::Muted : Ink::Grid);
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
