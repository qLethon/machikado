#pragma once

#include "District.h"
#include "KeyBindings.h"
#include "PlayableCharacters.h"
#include <cstdio>
#include <functional>

namespace menu {
inline constexpr char gameTitle[] = "街角トリガー";
inline constexpr char apartmentName[] = "おちゃづけ・イン・ザ・ハウス";
inline constexpr char factoryName[] = "トイキャスト工場";
inline constexpr char gardenName[] = "泉の宮廷庭園";
inline constexpr char castName[] = "キャスト";
inline const char* teamArenaName(district::MapKind kind) {
    if (kind==district::MapKind::FountainGarden) return gardenName;
    if (kind==district::MapKind::Cast) return castName;
    if (kind==district::MapKind::NightWorkshop) return "真夜中の天文室";
    return kind==district::MapKind::Factory ? factoryName : apartmentName;
}

// Both renderers draw and hit-test in the same 1280 x 720 coordinate space.
struct Rect {
    float x, y, w, h;
    bool contains(float px, float py) const { return px >= x && px < x+w && py >= y && py < y+h; }
};
enum class Ink { Background, Panel, Paper, Muted, Mint, Orange, Grid, Glass, Cream, Teal, Seafoam, Rule,
                 CoverageBasic, CoverageDetailed, BuildingLod3, BuildingLod4, RedTeam, BlueTeam };
enum class Style { Normal, Primary, Quiet, Disabled };
enum class Glyph { None,Play,Solo,Host,Join,Back,Exit,Check,Close,Settings,Equipment,Person,People,
                   Pin,Target,Walk,Battery,Timer,Ammo,Reload,Heat,Power,Speed,Control,
                   Starter,Light,Balanced,Heavy,Mouse,Move,Jump,View,Link,Copy,Lock,Search,
                   ChevronLeft,ChevronRight,Health,Shield,Waiting,Retry,Sound,
                   City,Telescope,Room,Expo,House,Globe,Flag,
                   Trophy,Medal,Coin,Experience,Accuracy,Headshot,Skull,Keyboard,Monitor,Cursor,Blur,
                   Infinity,Save,Trash,Plus,Minus,Upload,Download,Folder,Network,Pause,Pointer,
                   Photo,Road,Terrain,Building,Compass,Expand,Fly,Facade,ZoomIn,ZoomOut,Sun,Moon,
                   Warning,ArrowUp,ArrowDown,Crouch,LookBack,Swap,EyeClosed,Radar,Fountain,Antenna };
enum class LobbyPanel { None, Rules, Character, Location, Members };
enum class GraphicsOption { IndirectLight, Reflections, CloudShadow, AntiAliasing, Count };
enum class GraphicsQuality { Auto, Low, High };

constexpr Rect start{738,503,462,52};
constexpr Rect soloEntry{80,234,360,290}, hostEntry{460,234,360,290}, joinEntry{840,234,360,290};
constexpr Rect settingsStart{1022,34,72,54}, quitStart{1110,34,90,54};
constexpr Rect profileStart{934,34,72,54};
constexpr Rect equipmentStart{846,34,72,54}, equipmentLobby{1058,89,142,44}, equipmentTeam{788,61,146,44};
constexpr Rect equipmentBack{56,625,168,54}, equipmentApply{958,625,266,54};
inline Rect equipmentCategory(int slot) { return {56.f+168.f*slot,88,160,90}; }
inline Rect equipmentChoice(int row,int count=4) { return {56.f+(row+(4-count)*.5f)*296.f,222,280,267}; }
constexpr Rect primary{448,354,384,52}, secondary{448,416,384,52}, quitRound{448,492,384,46};
struct ResultCard {
    Rect replay{729,620,232,48},leave{974,620,242,48},quit{1059,29,176,43};
};
constexpr Rect quitHome{1044,590,156,40}, quitPrompt{280,36,158,42}, quitPicker{149,36,158,42};
constexpr Rect settingsHome{930,590,106,40}, settingsRound{738,169,94,42};
constexpr Rect changeRules{738,157,462,62}, changeCharacter{738,227,462,62}, changeLocation{738,297,462,62};
constexpr Rect members{738,384,202,44}, copy{950,384,250,44}, leaveLobby{738,590,184,40};
struct LobbyControls {
    Rect rules,character,location,invite;
};
constexpr LobbyControls standardLobby{changeRules,changeCharacter,changeLocation,copy};
constexpr LobbyControls teamLobby{{80,125,362,58},{459,125,362,58},{838,125,362,58},{950,61,250,44}};
constexpr Rect redRoster{80,202,550,286}, blueRoster{650,202,550,286}, autoTeam{80,509,220,42};
constexpr Rect closeCharacters{1042,125,134,39}, closePanel{752,187,122,39}, applyRules{406,503,468,48};
constexpr Rect defaultLocation{52,296,386,36}, worldMap{52,335,386,36}, workshopLocation{52,374,386,36},
               scanLocation{52,413,386,36}, expoLocation{52,452,386,36}, apartmentLocation{52,491,386,36},
               factoryLocation{52,530,386,36}, gardenLocation{52,569,386,36}, castLocation{52,608,386,36},
               closeLocation{52,652,386,40};
inline Rect characterCard(int index) { return {104.f+363.f*index,190,346,350}; }
constexpr Rect rifleToggle{514,126,220,52}, rifleHold{746,126,234,52};
constexpr Rect slower{514,274,42,42}, faster{938,274,42,42}, sensitivityTrack{570,274,354,42};
constexpr Rect resetSensitivity{514,353,466,39}, closeSettings{804,650,176,44};
constexpr Rect openBindings{300,650,229,44}, openGraphics{541,650,238,44}, resetBindings{228,609,223,45}, backBindings{866,609,186,45};
constexpr Rect backGraphics{840,643,180,44};
inline Rect graphicsTab(bool screen) { return {screen ? 650.f : 260.f,105,370,45}; }
inline Rect graphicsButton(GraphicsOption option,GraphicsQuality quality) {
    return {509.f+171.f*int(quality),191.f+99.f*int(option),163,55};
}
constexpr Rect smallerResolution{514,192,48,48}, largerResolution{932,192,48,48};
inline Rect vsyncButton(bool enabled) { return {enabled ? 753.f : 514.f,308,227,48}; }
constexpr Rect clearBinding{463,609,250,45};
constexpr Rect blurToggle{804,422,176,46};
constexpr Rect fpsToggle{804,594,176,42};
inline constexpr std::array<int,9> frameLimits{30,45,60,90,120,144,165,240,0};
inline Rect frameLimitButton(int index) { return {514.f+158.f*(index%3),484.f+35.f*(index/3),150,31}; }
inline Rect bindingRow(int action) {
    constexpr int split=int(EPlayAction::Fire);
    const bool right=action>=split;
    return {right ? 657.f : 228.f,148.f+33.f*(right ? action-split : action),395,30};
}

inline Glyph actionGlyph(EPlayAction a) {
    using A=EPlayAction;
    switch(a) {
    case A::Forward:return Glyph::ArrowUp;case A::Back:return Glyph::ArrowDown;
    case A::Left:return Glyph::ChevronLeft;case A::Right:return Glyph::ChevronRight;
    case A::Sprint:return Glyph::Speed;case A::Jump:return Glyph::Jump;case A::Crouch:return Glyph::Crouch;
    case A::View:return Glyph::View;case A::LookBack:return Glyph::LookBack;case A::ExploreFlight:return Glyph::Fly;
    case A::Scoreboard:return Glyph::Trophy;case A::CollisionView:return Glyph::Building;
    case A::Fire:return Glyph::Target;case A::Zoom:return Glyph::Search;case A::Reload:return Glyph::Reload;
    case A::PreviousWeapon:return Glyph::Swap;case A::Voice:return Glyph::Sound;
    case A::BuilderCursor:return Glyph::Cursor;default:return Glyph::Equipment;
    }
}
constexpr Rect paste{52,407,386,54}, back{52,477,386,50};

inline Rect quitButton(bool map, bool picker) {
    return map ? (picker ? quitPicker : quitHome) : quitRound;
}

struct MouseSettings {
    static constexpr int minimum = 25, maximum = 300, standard = 100;
    int percent = standard;
    bool opened = false, dragging = false, saveFailed = false, holdRifleScope = false;
    bool graphicsOpen = false, graphicsScreen = false;
    int graphicsRow = 0;

    float lookScale() const { return .0022f * (percent / 100.f); }
    FString filename;
    void load(const FString& file);
    void close() { opened = dragging = graphicsOpen = graphicsScreen = false; }
    bool input(Rect opener, float x, float y, bool click, bool down, bool openKey,
               bool backKey, bool resetKey, int direction, bool toggleScopeKey=false, bool holdScopeKey=false);
};

struct DisplaySettings {
    bool motionBlur = true, showFps = true, saveFailed = false;
    std::array<GraphicsQuality,int(GraphicsOption::Count)> graphics{};
    bool lowGpu=false;
    uint32 feedbackRevision=0;
    TArray<FIntPoint> resolutionChoices;
    bool windowedResolutionFallback=false;
    void load();
    float frameLimit() const;
    bool setGraphics(GraphicsOption option,GraphicsQuality quality);
    bool graphicsOverridden(GraphicsOption option) const;
    FString graphicsValue(GraphicsOption option) const;
    bool stepFrameLimit(int direction);
    void refreshResolutions();
    FIntPoint displayResolution() const;
    bool desktopResolution() const;
    bool stepResolution(int direction);
    bool vsyncEnabled() const;
    bool setVsync(bool enabled);
    bool input(float x,float y,bool click,bool toggleBlur,bool nextLimit,bool toggleFps);
};

inline Rect killButton(int index) { return {406.f+158.f*index,428,152,44}; }
inline bool chooseKillLimit(int& limit,float x,float y,bool click,const std::array<bool,3>& keys) {
    for (int i=0;i<int(district::killLimits.size());++i) {
        if (keys[i] || (click && killButton(i).contains(x,y))) {
            limit=district::killLimits[i];
            return true;
        }
    }
    return false;
}
inline Rect modeButton(district::Mode mode) {
    return {406.f+118.f*int(mode),265,114,112};
}
inline bool chooseMode(district::Mode& mode,float x,float y,bool click,bool one,bool two,bool battery=false,bool sabotage=false) {
    if (one || (click && modeButton(district::Mode::FreeForAll).contains(x,y))) mode = district::Mode::FreeForAll;
    else if (two || (click && modeButton(district::Mode::Explore).contains(x,y))) mode = district::Mode::Explore;
    else if (battery || (click && modeButton(district::Mode::CaptureBattery).contains(x,y))) mode=district::Mode::CaptureBattery;
    else if (sabotage || (click && modeButton(district::Mode::Sabotage).contains(x,y))) mode=district::Mode::Sabotage;
    else return false;
    return true;
}

struct Score { const char* name; int points; int deaths; bool local; int ping = -1; };
using Scores = std::array<Score,district::maxPlayers>;
inline void sortByKills(Scores& rows,int count) {
    std::stable_sort(rows.begin(),rows.begin()+count,[](const Score& a,const Score& b) { return district::placement(a.points,a.deaths)>district::placement(b.points,b.deaths); });
}

struct Canvas {
    std::function<void(Rect,Ink)> box;
    std::function<void(float,float,float,const char*,Ink)> text;
    float mouseX, mouseY;
    std::function<void(Rect,int,Ink)> icon{};
    std::function<void(Rect,Glyph,Ink)> glyph{};
    std::function<void(Rect,int,int)> weapon{};
    std::function<void(Rect,int)> portrait{};
    std::function<void(Rect)> mapPreview{};
    double seconds=0;

    void symbol(Rect r,Glyph g,Ink color=Ink::Paper) const { if (glyph) glyph(r,g,color); }
    void weaponArt(Rect r,int slot,int variant=0) const {
        if (weapon) weapon(r,slot,variant); else if (icon) icon(r,slot,Ink::Paper);
    }
    void characterArt(Rect r,int character=-1) const {
        if (portrait) portrait(r,character); else symbol(r,Glyph::Person);
    }
    void mapArt(Rect r) const {
        if (mapPreview) mapPreview(r); else {box(r,Ink::Panel);symbol(r,Glyph::Pin,Ink::Mint);}
    }
    void meter(Rect r,float amount,Ink color=Ink::Mint,int steps=8) const {
        amount=std::clamp(amount,0.f,1.f);
        const float gap=3.f,cell=(r.w-gap*(steps-1))/steps;
        for (int i=0;i<steps;++i) {
            const Rect part{r.x+i*(cell+gap),r.y,cell,r.h};
            box(part,Ink::Grid);
            const float value=std::clamp(amount*steps-i,0.f,1.f);
            if (value>0) box({part.x,part.y,part.w*value,part.h},color);
        }
    }

    void button(Rect r, const char* label, const char* key = "", Style style = Style::Normal) const {
        const bool hot = style != Style::Disabled && r.contains(mouseX, mouseY);
        const bool primaryAction = style == Style::Primary;
        const Ink fill = primaryAction ? Ink::Mint : Ink::Panel;
        const Ink fg = primaryAction ? Ink::Background : style == Style::Disabled ? Ink::Muted : Ink::Paper;
        box(r, hot ? (primaryAction ? Ink::Paper : Ink::Mint) : fill);
        if (hot && !primaryAction) box({r.x+2,r.y+2,r.w-4,r.h-4},fill);
        const float size = style == Style::Quiet ? 16.f : 20.f;
        text(r.x+14,r.y+(r.h-size)/2-2,size,label,fg);
        if (*key) {
            const float width = key[1] ? 52.f : 28.f;
            const float x = r.x+r.w-width-10, y = r.y+(r.h-24)/2;
            box({x,y,width,24},primaryAction ? Ink::Background : Ink::Grid);
            text(x+(key[1] ? 6.f : 8.f),y+2,15,key,primaryAction ? Ink::Mint : Ink::Paper);
        }
    }
    void action(Rect r,Glyph picture,const char* label,const char* key="",Style style=Style::Normal) const {
        const bool disabled=style==Style::Disabled,primaryAction=style==Style::Primary;
        const bool hot=!disabled && r.contains(mouseX,mouseY);
        const Ink fill=primaryAction ? Ink::Mint : Ink::Panel;
        const Ink fg=primaryAction ? Ink::Background : disabled ? Ink::Muted : Ink::Paper;
        box(r,hot ? Ink::Paper : fill);
        if (hot && !primaryAction) box({r.x+2,r.y+2,r.w-4,r.h-4},fill);
        if (r.w<140) {
            const float side=std::min(28.f,r.h-(*label ? 20.f : 12.f));
            symbol({r.x+(r.w-side)*.5f,r.y+(*label ? 3.f : (r.h-side)*.5f),side,side},picture,fg);
            if(*label) text(r.x+7,r.y+r.h-14,11,label,fg);
            if (*key) text(r.x+r.w-19,r.y+3,10,key,fg);
        } else {
            symbol({r.x+12,r.y+(r.h-28)*.5f,28,28},picture,fg);
            text(r.x+51,r.y+(r.h-18)*.5f-1,18,label,fg);
            if (*key) {
                const float width=key[1] ? 49.f : 23.f;
                box({r.x+r.w-width-9,r.y+(r.h-23)*.5f,width,23},primaryAction ? Ink::Background : Ink::Grid);
                text(r.x+r.w-width-4,r.y+(r.h-16)*.5f-1,12,key,primaryAction ? Ink::Mint : Ink::Paper);
            }
        }
    }
    void quit(Rect r) const { action(r,Glyph::Exit,"終了","Q",Style::Quiet); }

    void entryChoice(Rect r,const char* title,const char* detail,const char* shortcut,Glyph picture=Glyph::Play) const {
        const bool hot=r.contains(mouseX,mouseY);
        box(r,hot ? Ink::Mint : Ink::Grid);
        box({r.x+2,r.y+2,r.w-4,r.h-4},Ink::Panel);
        symbol({r.x+105,r.y+32,150,150},picture,hot ? Ink::Mint : Ink::Seafoam);
        text(r.x+26,r.y+207,27,title,hot ? Ink::Mint : Ink::Paper);
        const float width=shortcut[1] ? 58.f : 30.f;
        box({r.x+r.w-width-22,r.y+r.h-42,width,26},Ink::Background);
        text(r.x+r.w-width-14,r.y+r.h-40,15,shortcut,Ink::Mint);
        (void)detail;
    }
    void rules(district::MapKind kind,district::Mode selected,int limit) const {
        box({374,164,532,416},Ink::Background);
        text(406,187,30,"ルール設定",Ink::Paper);
        action(closePanel,Glyph::Back,"戻る","Esc",Style::Quiet);
        for (auto mode : {district::Mode::FreeForAll,district::Mode::Explore,district::Mode::CaptureBattery,district::Mode::Sabotage}) {
            if (!district::teamMode(mode) && district::mapMode(kind,mode)!=mode) continue;
            const auto r=modeButton(mode);const bool chosen=selected==mode;
            box(r,chosen ? Ink::Teal : Ink::Panel);
            if (chosen) box({r.x,r.y,r.w,4},Ink::Mint);
            symbol({r.x+(r.w-54)*.5f,r.y+13,54,54},mode==district::Mode::Explore ? Glyph::Walk :
                mode==district::Mode::CaptureBattery ? Glyph::Battery : mode==district::Mode::Sabotage ? Glyph::Trophy : Glyph::Target,chosen ? Ink::Mint : Ink::Paper);
            text(r.x+8,r.y+79,16,mode==district::Mode::FreeForAll ? "撃ち合い" : mode==district::Mode::Explore ? "散策" :
                mode==district::Mode::Sabotage ? "サボタージュ" : "電池を運ぶ",Ink::Paper);
            if (chosen) symbol({r.x+r.w-25,r.y+7,18,18},Glyph::Check,Ink::Mint);
        }
        if (selected==district::Mode::Sabotage) {
            symbol({412,404,35,35},Glyph::Sun,Ink::RedTeam);
            symbol({456,409,24,24},Glyph::ChevronRight,Ink::Muted);
            symbol({490,400,45,45},Glyph::Trophy,Ink::Orange);
            symbol({545,409,24,24},Glyph::ChevronLeft,Ink::Muted);
            symbol({580,404,35,35},Glyph::Moon,Ink::BlueTeam);
            text(650,400,20,"5ラウンド先取",Ink::Paper);
            text(650,431,16,"1ラウンド 2:00",Ink::Muted);
            text(406,468,16,teamArenaName(district::teamArena(kind,selected)),Ink::Paper);
        } else if (selected==district::Mode::CaptureBattery) {
            symbol({426,412,37,37},Glyph::House,Ink::RedTeam);
            symbol({506,412,37,37},Glyph::ChevronLeft,Ink::Paper);
            symbol({586,412,37,37},Glyph::Battery,Ink::BlueTeam);
            symbol({666,412,37,37},Glyph::ChevronLeft,Ink::Paper);
            symbol({746,412,37,37},Glyph::House,Ink::BlueTeam);
            text(406,468,14,teamArenaName(district::teamArena(kind,selected)),Ink::Muted);
        }
        if (selected==district::Mode::FreeForAll) {
            symbol({406,389,23,23},Glyph::Target,Ink::Mint);
            symbol({764,389,23,23},Glyph::Timer,Ink::Muted);
            text(797,392,17,"15:00",Ink::Paper);
            for (int i=0;i<int(district::killLimits.size());++i) {
                char label[32];
                std::snprintf(label,sizeof(label),"%d",district::killLimits[i]);
                const char key[]{char('3'+i),0};
                const auto r=killButton(i);
                const auto ink=limit==district::killLimits[i] ? Ink::Background : Ink::Paper;
                button(r,"",key,limit==district::killLimits[i] ? Style::Primary : Style::Normal);
                for (int tick=0;tick<=i;++tick) symbol({r.x+10+20.f*tick,r.y+13,17,17},Glyph::Target,ink);
                text(r.x+79,r.y+13,15,label,ink);
            }
        }
        if (selected==district::Mode::Explore) {
            symbol({489,408,46,46},Glyph::Walk,Ink::Mint);
            symbol({616,408,46,46},Glyph::Pin,Ink::Seafoam);
            symbol({743,408,46,46},Glyph::View,Ink::Mint);
        }
        action(applyRules,Glyph::Check,"決定","Enter",Style::Primary);
    }
    void startMenu(const char* notice,const char* version,const char* player) const {
        text(80,39,28,gameTitle,Ink::Paper);
        text(290,49,16,version,Ink::Muted);
        action(settingsStart,Glyph::Settings,"設定","O",Style::Quiet);
        action(profileStart,Glyph::Person,"プレイヤー","P",Style::Quiet);
        action(equipmentStart,Glyph::Equipment,"装備","E",Style::Quiet);
        quit(quitStart);
        box({80,114,1120,1},Ink::Grid);
        text(80,155,36,"プレイ",Ink::Paper);
        entryChoice(soloEntry,"ひとりで遊ぶ","","Enter",Glyph::Solo);
        entryChoice(hostEntry,"部屋を作る","","H",Glyph::Host);
        entryChoice(joinEntry,"部屋に入る","","J",Glyph::Join);
        symbol({80,559,26,26},Glyph::Person,Ink::Mint);
        text(118,562,18,player,Ink::Mint);
        if (*notice) text(80,612,18,notice,Ink::Orange);
    }
    void lobbyRow(Rect r,const char* title,const char* value,const char* key,Glyph picture=Glyph::Target,int avatar=-2,bool map=false) const {
        const bool editable=*key!=0;
        if (editable) {
            button(r,"",key,Style::Quiet);
        } else {
            box(r,Ink::Background);
        }
        if(avatar>=-1) characterArt({r.x+7,r.y+5,49,r.h-10},avatar);
        else if(map) {mapArt({r.x+7,r.y+5,49,r.h-10});symbol({r.x+37,r.y+29,21,25},Glyph::Pin,Ink::Mint);}
        else symbol({r.x+12,r.y+10,38,38},picture,editable ? Ink::Mint : Ink::Muted);
        text(r.x+64,r.y+7,13,title,Ink::Muted);
        text(r.x+64,r.y+28,18,value,Ink::Paper);
    }
    void lobby(bool solo,bool master,district::Mode mode,int limit,int character,const char* location,
               int players,const char* notice,bool districtReady=true,bool retry=false) const {
        const bool teams=!solo && district::teamMode(mode);
        const auto& controls=teams ? teamLobby : standardLobby;
        if (teams) {
            box({52,43,1176,607},Ink::Background);
            text(80,63,32,"チームロビー",Ink::Paper);
            char seats[48];
            std::snprintf(seats,sizeof(seats),"参加者  %d / %d 人",players,district::maxPlayers);
            text(308,75,18,seats,Ink::Muted);
        } else {
            box({704,64,530,592},Ink::Background);
            text(738,93,34,solo ? "ソロ" : "オンラインロビー",Ink::Paper);
        }
        const bool edit=solo || master;
        action(teams ? equipmentTeam : equipmentLobby,Glyph::Equipment,"装備","E",Style::Quiet);
        lobbyRow(controls.rules,"ルール","",edit ? "R" : "",mode==district::Mode::Explore ? Glyph::Walk :
            mode==district::Mode::CaptureBattery ? Glyph::Battery : mode==district::Mode::Sabotage ? Glyph::Trophy : Glyph::Target);
        const auto rule=controls.rules;
        if(mode==district::Mode::FreeForAll) {
            char goal[20];std::snprintf(goal,sizeof(goal),"%d",limit);
            symbol({rule.x+64,rule.y+32,18,18},Glyph::Target,Ink::Mint);text(rule.x+90,rule.y+28,21,goal,Ink::Paper);
            symbol({rule.x+150,rule.y+32,18,18},Glyph::Timer,Ink::Muted);text(rule.x+177,rule.y+29,19,"15:00",Ink::Paper);
        } else if(mode==district::Mode::Sabotage) {
            text(rule.x+64,rule.y+28,19,"サボタージュ",Ink::Paper);
            symbol({rule.x+202,rule.y+32,19,19},Glyph::Trophy,Ink::Orange);
            text(rule.x+228,rule.y+29,17,"5",Ink::Paper);
        } else if(mode==district::Mode::CaptureBattery) {
            symbol({rule.x+64,rule.y+30,23,23},Glyph::Sun,Ink::RedTeam);
            symbol({rule.x+95,rule.y+32,17,18},Glyph::ChevronLeft,Ink::Muted);
            symbol({rule.x+120,rule.y+30,24,23},Glyph::Battery,Ink::BlueTeam);
            symbol({rule.x+153,rule.y+32,17,18},Glyph::ChevronLeft,Ink::Muted);
            symbol({rule.x+178,rule.y+30,23,23},Glyph::Moon,Ink::BlueTeam);
        } else {
            symbol({rule.x+64,rule.y+30,23,23},Glyph::Walk,Ink::Mint);
            symbol({rule.x+101,rule.y+30,23,23},Glyph::View,Ink::Paper);
            symbol({rule.x+138,rule.y+30,23,23},Glyph::Fly,Ink::Seafoam);
        }
        lobbyRow(controls.character,"キャラ",playable::characters[character].name,"B",Glyph::Person,character);
        lobbyRow(controls.location,edit ? "出発地点" : "部屋の地図",location,"M",Glyph::Pin,-2,true);
        if (!solo && !teams) {
            char count[48];
            std::snprintf(count,sizeof(count),"参加者   %d / %d",players,district::maxPlayers);
            action(members,Glyph::People,count,"T",Style::Quiet);
        }
        if (!solo && master) action(controls.invite,Glyph::Copy,"招待をコピー","C",Style::Quiet);
        if (*notice) text(teams ? 80.f : 738.f,teams ? 558.f : 451.f,16,notice,Ink::Orange);
        if (edit) action(start,districtReady ? Glyph::Play : Glyph::Waiting,solo ? "出発する" : districtReady ? "スタート" : "準備中",
                         districtReady ? "Enter" : "",districtReady ? Style::Primary : Style::Disabled);
        else if (retry) action(start,Glyph::Retry,"再読み込み","Enter",Style::Primary);
        else action(start,Glyph::Waiting,"スタート待ち","",Style::Disabled);
        if (teams) box({80,583,1120,1},Ink::Grid);
        else box({738,574,462,1},Ink::Grid);
        action(leaveLobby,Glyph::Back,"戻る","Esc",Style::Quiet);
        action(settingsHome,Glyph::Settings,"設定","O",Style::Quiet);
        quit(quitHome);
    }
    void location(district::MapKind kind,bool editable,bool teamGates=false) const {
        const bool workshop=kind==district::MapKind::NightWorkshop, scan=kind==district::MapKind::ScanRoom;
        // Cached district selectors can still have a title baked into this row.
        box({0,28,494,60},Ink::Background);
        text(52,45,24,gameTitle,Ink::Paper);
        box({0,215,494,505},Ink::Background);
        const bool expo=kind==district::MapKind::OsakaExpo;
        const bool apartment=kind==district::MapKind::Apartment;
        const bool factory=kind==district::MapKind::Factory;
        const bool garden=kind==district::MapKind::FountainGarden;
        const bool cast=kind==district::MapKind::Cast;
        text(52,243,20,workshop ? "真夜中の天文室　96 m × 96 m" : scan ? "スキャンルーム" :
             expo ? "大阪・関西万博　2 km × 2 km" : apartment ? apartmentName : factory ? "トイキャスト工場　96 m × 64 m" :
             garden ? "泉の宮廷庭園　96 m × 64 m" : cast ? "キャスト（ビルダー製）" : "地図をクリックして出発地点を選択",Ink::Paper);
        if (expo) text(52,278,15,"出典　国土交通省 PLATEAU（2025年度）・非営利利用",Ink::Muted);
        if (editable) {
            action(defaultLocation,teamGates ? Glyph::Check : Glyph::Play,teamGates ? "このマップを選ぶ" : "ここから出発","Enter",Style::Primary);
            action(worldMap,Glyph::Globe,"世界地図","P");
            action(workshopLocation,workshop ? Glyph::City : Glyph::Telescope,workshop ? "横浜・関内" : "真夜中の天文室","N");
            action(scanLocation,scan ? Glyph::City : Glyph::Room,scan ? "横浜・関内" : "スキャンルーム","G");
            action(expoLocation,expo ? Glyph::City : Glyph::Expo,expo ? "横浜・関内" : "大阪・関西万博","E");
            action(apartmentLocation,apartment ? Glyph::City : Glyph::House,apartment ? "横浜・関内" : "おちゃづけの部屋","H");
            action(factoryLocation,factory ? Glyph::City : Glyph::Building,factory ? "横浜・関内" : factoryName,"F");
            action(gardenLocation,garden ? Glyph::City : Glyph::Fountain,garden ? "横浜・関内" : gardenName,"J");
            action(castLocation,cast ? Glyph::City : Glyph::Antenna,cast ? "横浜・関内" : castName,"L");
        }
        action(closeLocation,Glyph::Back,"戻る","Esc",Style::Quiet);
    }
    template<class Portrait>
    void characters(int selected,Portrait portrait) const {
        box({80,104,1120,464},Ink::Background);
        text(104,121,31,"操作キャラを選ぶ",Ink::Paper);
        action(closeCharacters,Glyph::Back,"戻る","Esc",Style::Quiet);
        for (int i=0;i<int(playable::characters.size());++i) {
            const Rect r=characterCard(i);
            const bool active=i==selected;
            box(r,active || r.contains(mouseX,mouseY) ? Ink::Mint : Ink::Grid);
            box({r.x+3,r.y+3,r.w-6,r.h-6},Ink::Panel);
            portrait({r.x+3,r.y+3,r.w-6,274},i);
            text(r.x+15,r.y+290,24,playable::characters[i].name,active ? Ink::Mint : Ink::Paper);
            if (active) {
                box({r.x+r.w-45,r.y+10,32,32},Ink::Mint);
                symbol({r.x+r.w-41,r.y+14,24,24},Glyph::Check,Ink::Background);
            }
            const char shortcut[]={char('1'+i),0};
            text(r.x+r.w-34,r.y+294,19,shortcut,Ink::Muted);
        }
    }
    void panel(const char* title,bool wide=false) const {
        box({408,132,wide ? 780.f : 464.f,442},Ink::Background);
        box({448,162,36,4},Ink::Mint);
        text(448,181,32,title,Ink::Paper);
    }
    void ranking(Scores rows,int count,float x,float y) const {
        sortByKills(rows,count);
        const bool wide=count>4;
        int rank=0;
        for (int i=0;i<count;++i) {
            if (i==0 || district::placement(rows[i].points,rows[i].deaths)!=district::placement(rows[i-1].points,rows[i-1].deaths)) rank=i+1;
            const float left=x+(wide ? (i/5)*366.f : 0.f),top=y+(wide ? 21.f*(i%5) : 26.f*i);
            const auto ink=rows[i].local ? Ink::Mint : Ink::Paper;
            char line[96];
            symbol({left,top+1,17,17},rank==1 ? Glyph::Trophy : Glyph::Person,ink);
            std::snprintf(line,sizeof(line),"%d  %s%s",rank,rows[i].name,rows[i].local ? "（自分）" : "");
            const float nameSize=std::min(16.f,(wide ? 211.f : 226.f)/std::max(1,FString(UTF8_TO_TCHAR(line)).Len()));
            text(left+25,top,nameSize,line,ink);
            symbol({left+(wide ? 248.f : 263.f),top+2,14,14},Glyph::Target,Ink::Muted);
            std::snprintf(line,sizeof(line),"%d",rows[i].points);
            text(left+(wide ? 270.f : 285.f),top,17,line,ink);
        }
    }
    void scoreboard(Scores rows,int count) const {
        sortByKills(rows,count);
        const float height=104.f+32.f*count, top=(720-height)*.5f;
        box({304,top,672,height},Ink::Background);
        box({304,top,4,42},Ink::Mint);
        text(329,top+9,24,"スコアボード",Ink::Paper);
        constexpr float columns[]={329,390,648,728,804,888};
        const char* headings[]={"#","プレイヤー","キル","デス","K/D","Ping"};
        constexpr Glyph headingsArt[]={Glyph::Trophy,Glyph::People,Glyph::Target,Glyph::Skull,Glyph::Accuracy,Glyph::Network};
        for (int j=0;j<6;++j) {symbol({columns[j],top+52,20,20},headingsArt[j],Ink::Muted);text(columns[j]+26,top+55,11,headings[j],Ink::Muted);}
        int mostKills=1,mostDeaths=1;
        for(int i=0;i<count;++i) {mostKills=std::max(mostKills,rows[i].points);mostDeaths=std::max(mostDeaths,rows[i].deaths);}
        int rank=0;
        for (int i=0;i<count;++i) {
            const auto& row=rows[i];
            const float y=top+84+32*i;
            if (i==0 || district::placement(row.points,row.deaths)!=district::placement(rows[i-1].points,rows[i-1].deaths)) rank=i+1;
            if (row.local) box({317,y-3,646,31},Ink::Panel);
            box({317,y-4,646,1},Ink::Grid);
            const auto ink=row.local ? Ink::Mint : Ink::Paper;
            char value[80];
            std::snprintf(value,sizeof(value),"%d",rank); text(columns[0],y,17,value,ink);
            std::snprintf(value,sizeof(value),"%s%s",row.name,row.local ? "（自分）" : "");
            text(columns[1],y,std::min(18.f,235.f/std::max(1,FString(UTF8_TO_TCHAR(value)).Len())),value,ink);
            box({columns[2],y+24,56.f*row.points/mostKills,3},Ink::Mint);
            box({columns[3],y+24,56.f*row.deaths/mostDeaths,3},Ink::Orange);
            std::snprintf(value,sizeof(value),"%d",row.points); text(columns[2],y,18,value,ink);
            std::snprintf(value,sizeof(value),"%d",row.deaths); text(columns[3],y,18,value,ink);
            std::snprintf(value,sizeof(value),"%.2f",double(row.points)/std::max(1,row.deaths));
            text(columns[4],y,18,value,ink);
            if (row.ping>=0) std::snprintf(value,sizeof(value),"%d ms",row.ping);
            text(columns[5],y+1,16,row.ping>=0 ? value : "-",ink);
        }
    }
    void teamResult(const district::Round& game,float x,float y,bool finished) const {
        const bool rounds=game.mode==district::Mode::Sabotage;
        const auto& scores=rounds ? game.sabotage.wins : game.battery.captures;
        const int target=rounds ? district::SabotageMatch::target : district::BatteryMatch::target;
        for(int side=0;side<2;++side) {
            const float left=x+side*186.f;const auto color=side ? Ink::BlueTeam : Ink::RedTeam;
            symbol({left,y,31,31},side ? Glyph::Moon : Glyph::Sun,color);
            symbol({left+42,y+3,28,26},rounds ? Glyph::Trophy : Glyph::Battery,color);
            const int count=scores[side];char score[16];std::snprintf(score,sizeof(score),"%d",count);
            text(left+85,y-1,27,score,Ink::Paper);
            meter({left,y+40,150,7},float(count)/target,color,target);
            if(finished && count>scores[1-side]) symbol({left+123,y+4,25,25},Glyph::Trophy,Ink::Orange);
        }
    }
    void solo(const district::Round& game,const char* player="プレイヤー") const {
        const Scores rows{{{player,game.score,game.respawns,true},{"CPU 1",game.bots[0].score,game.bots[0].respawns,false},
                           {"CPU 2",game.bots[1].score,game.bots[1].respawns,false}}};
        const int count=game.mode==district::Mode::FreeForAll ? 3 : 0;
        panel("一時停止");
        action(settingsRound,Glyph::Settings,"設定","O",Style::Quiet);
        if (count) ranking(rows,count,448,242);
        else if (district::teamMode(game.mode)) teamResult(game,448,250,false);
        else text(448,250,20,"散策",Ink::Mint);
        action(primary,Glyph::Play,"再開","Enter",Style::Primary);
        action(secondary,Glyph::Back,game.mode==district::Mode::Explore ? "散策を終える" : "ロビーに戻る","M");
        quit(quitRound);
    }
    void keyPicture(Rect r,const char* label,bool active=false) const {
        box(r,active ? Ink::Mint : Ink::Grid);
        box({r.x+1,r.y+1,r.w-2,r.h-4},active ? Ink::Mint : Ink::Panel);
        text(r.x+5,r.y+(r.h-13)*.5f,13,label,active ? Ink::Background : Ink::Paper);
    }
    void controlPicture(Rect r,EPlayAction command,Ink color=Ink::Paper) const {
        if (command>=EPlayAction::Weapon1 && command<=EPlayAction::Weapon7) weaponArt(r,int(command)-int(EPlayAction::Weapon1));
        else symbol(r,actionGlyph(command),color);
    }
    void switchControl(Rect r,bool on,const char* key) const {
        box(r,r.contains(mouseX,mouseY) ? Ink::Teal : Ink::Panel);
        box({r.x+8,r.y+13,79,32},on ? Ink::Mint : Ink::Grid);
        const float x=r.x+(on ? 54.f : 12.f);
        box({x,r.y+17,25,24},Ink::Paper);
        symbol({x+4,r.y+21,17,16},on ? Glyph::Check : Glyph::Close,Ink::Background);
        if (*key) keyPicture({r.x+94,r.y+19,20,23},key);
    }
    void settingsChoice(Rect r,bool active,const char* label,const char* key) const {
        button(r,label,key,active ? Style::Primary : Style::Normal);
        if(active) symbol({r.x+r.w-62,r.y+(r.h-18)*.5f,18,18},Glyph::Check,Ink::Background);
    }
    void displayControls(const DisplaySettings& display) const {
        text(300,435,20,"モーションブラー",Ink::Paper);
        settingsChoice(blurToggle,display.motionBlur,display.motionBlur ? "オン" : "オフ","B");
        text(300,494,21,"FPS上限",Ink::Paper);
        const float limit=display.frameLimit();
        for(int i=0;i<int(frameLimits.size());++i) {
            char label[16];
            std::snprintf(label,sizeof(label),"%d",frameLimits[i]);
            const auto r=frameLimitButton(i);const bool active=limit==frameLimits[i];
            box(r,active ? Ink::Mint : r.contains(mouseX,mouseY) ? Ink::Teal : Ink::Panel);
            text(r.x+13,r.y+5,17,frameLimits[i] ? label : "無制限",active ? Ink::Background : Ink::Paper);
            if(active) symbol({r.x+r.w-25,r.y+7,17,17},Glyph::Check,Ink::Background);
        }
        text(300,604,21,"FPS表示",Ink::Paper);
        settingsChoice(fpsToggle,display.showFps,display.showFps ? "オン" : "オフ","V");
    }
    void graphics(const MouseSettings& prefs,const DisplaySettings& display) const;
    void settings(const MouseSettings& prefs,const DisplaySettings& display,const char* version,const FMapwarBindings* controls=nullptr) const {
        box({260,24,760,680},Ink::Background);
        text(300,57,32,"設定",Ink::Paper);text(516,72,15,version,Ink::Muted);
        box({300,106,680,1},Ink::Grid);
        text(300,140,21,"スコープ操作",Ink::Paper);
        settingsChoice(rifleToggle,!prefs.holdRifleScope,"クリックで切替","1");
        settingsChoice(rifleHold,prefs.holdRifleScope,"押している間","2");
        const char* zoom="右クリック";
        if(controls) {
            const auto key=controls->Key(EPlayAction::Zoom);
            zoom=key==EKeys::LeftMouseButton ? "左クリック" : key==EKeys::RightMouseButton ? "右クリック" : controls->Label(EPlayAction::Zoom);
        }
        text(514,189,14,zoom,Ink::Muted);
        box({300,218,680,1},Ink::Grid);
        text(300,240,21,"マウス感度",Ink::Paper);
        char label[64];std::snprintf(label,sizeof(label),"%d%%",prefs.percent);text(898,234,25,label,Ink::Mint);
        button(slower,"−","",prefs.percent==prefs.minimum ? Style::Disabled : Style::Normal);
        button(faster,"+","",prefs.percent==prefs.maximum ? Style::Disabled : Style::Normal);
        const float fraction=float(prefs.percent-prefs.minimum)/(prefs.maximum-prefs.minimum);
        const float middle=sensitivityTrack.y+sensitivityTrack.h*.5f,thumb=sensitivityTrack.x+fraction*sensitivityTrack.w;
        box({sensitivityTrack.x,middle-3,sensitivityTrack.w,6},Ink::Grid);
        box({sensitivityTrack.x,middle-3,thumb-sensitivityTrack.x,6},Ink::Mint);
        box({thumb-5,middle-13,10,26},Ink::Paper);
        text(570,326,13,"25%",Ink::Muted);text(937,326,13,"300%",Ink::Muted);
        button(resetSensitivity,"感度を標準（100%）に戻す","R",prefs.percent==prefs.standard ? Style::Disabled : Style::Quiet);
        box({300,410,680,1},Ink::Grid);
        displayControls(display);
        action(openBindings,Glyph::Keyboard,"キー割り当て","K");
        action(openGraphics,Glyph::Monitor,"グラフィック","G");
        action(closeSettings,Glyph::Back,"戻る","Esc",Style::Primary);
        if(prefs.saveFailed || display.saveFailed) {
            symbol({762,69,21,21},Glyph::Warning,Ink::Orange);text(790,69,15,"保存できませんでした",Ink::Orange);
        }
    }
    void bindings(const FMapwarBindings& keys) const {
        box({191,35,898,651},Ink::Grid);box({192,36,896,649},Ink::Background);
        text(228,57,32,"キー割り当て",Ink::Paper);
        text(228,106,17,"移動・視点",Ink::Mint);text(657,106,17,"攻撃・武器",Ink::Mint);
        box({228,140,395,1},Ink::Grid);box({657,140,395,1},Ink::Grid);
        const auto keyName=[&](EPlayAction command) -> const char* {
            const auto key=keys.Key(command);
            if(key==EKeys::LeftMouseButton) return "左クリック";
            if(key==EKeys::RightMouseButton) return "右クリック";
            if(key==EKeys::MiddleMouseButton) return "中クリック";
            if(key==EKeys::ThumbMouseButton) return "サイド1";
            if(key==EKeys::ThumbMouseButton2) return "サイド2";
            return keys.Label(command);
        };
        for(int i=0;i<keys.Count;++i) {
            const auto r=bindingRow(i);const auto command=EPlayAction(i);
            const bool active=keys.Selected==i,listen=active && keys.Listening;
            box(r,active ? Ink::Mint : r.contains(mouseX,mouseY) ? Ink::Teal : Ink::Panel);
            if(active) box({r.x+2,r.y+2,r.w-4,r.h-4},Ink::Teal);
            controlPicture({r.x+7,r.y+5,25,21},command,active ? Ink::Mint : Ink::Muted);
            text(r.x+42,r.y+6,17,keys.ActionName(command),Ink::Paper);
            const Rect value{r.x+239,r.y+3,148,24};
            box(value,listen ? Ink::Mint : Ink::Background);
            if(listen) {
                symbol({value.x+7,value.y+3,18,18},Glyph::Keyboard,Ink::Background);
                text(value.x+34,value.y+3,14,"キーを押す",Ink::Background);
            } else text(value.x+9,value.y+3,15,keyName(command),keys.Key(command).IsValid() ? Ink::Mint : Ink::Muted);
        }
        using Feedback=FMapwarBindings::Feedback;
        if(keys.Result!=Feedback::None && !keys.Notice.empty()) {
            const bool failed=keys.Result==Feedback::Failed;
            symbol({228,553,22,22},failed ? Glyph::Warning : keys.Result==Feedback::Swapped ? Glyph::Swap : Glyph::Check,failed ? Ink::Orange : Ink::Mint);
            text(262,554,15,keys.Notice.c_str(),failed ? Ink::Orange : Ink::Paper);
        } else {
            text(228,554,15,keys.Listening ? "使いたいキーを押してください。Escで中止。" : "変更する操作をクリックし、使いたいキーを押してください。",Ink::Paper);
            if(keys.Listening) symbol({1020,553,23,23},Glyph::Waiting,Ink::Mint);
        }
        button(resetBindings,"標準に戻す","R");
        action(clearBinding,Glyph::Trash,"割り当て解除","Del");
        action(backBindings,Glyph::Back,"戻る","Esc",Style::Primary);
    }
    void play(const district::Round& game,const char* appearance,const FMapwarBindings& keys,int local=0) const {
        if (!game.battle()) {
            box({36,32,game.flying ? 158.f : 120.f,42},Ink::Glass);
            text(49,41,18,game.flying ? "散策  /  飛行中" : district::modeName(game.mode),Ink::Mint);
            exploreHint(game.elapsed<8.f ? appearance : "",keys,game.flying);
            weaponBar(game,keys,478.f);
            return;
        }
        char value[40];
        const int remaining=int(std::ceil(game.seconds));
        box({526,22,228,40},Ink::Glass);
        std::snprintf(value,sizeof(value),"%02d:%02d",remaining/60,remaining%60);
        text(540,25,24,value,Ink::Paper);
        box({628,31,1,21},Ink::Muted);
        if (game.mode==district::Mode::CaptureBattery) {
            std::snprintf(value,sizeof(value),"赤 %d – %d 青",game.battery.captures[0],game.battery.captures[1]);
            text(640,27,19,value,Ink::Paper);
            const int team=game.battery.teams[local]==1 ? 1 : 0;
            const auto& enemy=game.battery.cells[1-team];
            const auto& ours=game.battery.cells[team];
            box({36,32,346,89},Ink::Glass);
            text(49,40,18,team==0 ? "赤チーム" : "青チーム",team==0 ? Ink::RedTeam : Ink::BlueTeam);
            const char* order=enemy.carrier==local ? (ours.place==district::BatteryPlace::Home ? "敵の電池を自陣に持ち帰ろう" : "得点には自軍の電池を取り戻そう") :
                ours.place==district::BatteryPlace::Dropped ? "落ちた自軍の電池に触れて返還" :
                ours.place==district::BatteryPlace::Carried ? "自軍の電池が奪われた" :
                enemy.place==district::BatteryPlace::Dropped ? "落ちた敵の電池を拾おう" :
                enemy.place==district::BatteryPlace::Carried ? "味方が敵の電池を運搬中" : "敵の電池を取る";
            text(49,67,17,order,Ink::Paper);
            text(49,94,14,"3点先取",Ink::Muted);
        } else {
            std::snprintf(value,sizeof(value),"%d / %d",game.score,game.killLimit);
            text(642,27,20,value,Ink::Paper);
            text(710,32,13,"キル",Ink::Mint);
        }

        if (game.protection>0) text(581,401,16,"リスポーン",Ink::Mint);

        box({36,636,178,52},Ink::Glass);
        const auto hpColor=game.health<=district::maxHealth/4 ? Ink::Orange : Ink::Mint;
        text(48,648,15,"HP",hpColor);
        std::snprintf(value,sizeof(value),"%d",game.health);
        text(82,638,27,value,Ink::Paper);
        box({48,676,154,4},Ink::Grid);
        box({48,676,154.f*game.health/district::maxHealth,4},hpColor);

        weaponBar(game,keys,369.f);
    }
    void weaponBar(const district::Round& game,const FMapwarBindings& keys,float startX) const {
        if (game.weapon!=district::Weapon::Spade) {
            const auto& mag=game.ammo[int(game.weapon)];
            char count[32];
            std::snprintf(count,sizeof(count),"%d / %d",mag.loaded,mag.reserve);
            const float top=game.mode==district::Mode::Explore ? 586.f : 640.f;
            box({923,top,game.weapon==district::Weapon::Rifle ? 130.f : 104.f,48},Ink::Glass);
            const char* status=mag.reloading>0 ? "リロード中" : "装弾 / 予備";
            char wait[48];
            if (game.weapon==district::Weapon::Rifle) {
                const float remaining=game.timeToNextShot();
                if (!mag.loaded && mag.reloading<=0) status=mag.reserve ? "リロード" : "弾切れ";
                else if (remaining>0) {
                    std::snprintf(wait,sizeof(wait),"次弾まで %.1f秒",std::ceil(remaining*10.f)*.1);
                    status=wait;
                } else status="射撃可能";
            }
            text(933,top+1,13,status,Ink::Muted);
            text(933,top+15,23,count,mag.loaded ? Ink::Paper : Ink::Orange);
        }
        for (int i=0;i<int(district::weapons.size());++i) {
            const bool active=i==int(game.weapon);
            const float left=startX+78.f*i;
            box({left,640,74,48},Ink::Glass);
            text(left+5,641,12,keys.Label(keys.Weapon(i)),active ? Ink::Mint : Ink::Muted);
            icon({left+6,655,62,30},i,active ? Ink::Mint : Ink::Paper);
            if (active) {
                const float drawn=std::clamp(1.f-float(game.drawRemaining)/game.weaponStats().drawSeconds(),0.f,1.f);
                box({left,685,74,3},Ink::Grid);
                box({left,685,74*drawn,3},Ink::Mint);
            }
        }
    }
    void exploreHint(const char* appearance,const FMapwarBindings& keys,bool flying) const {
        using A=EPlayAction;
        const float top=flying ? 605.f : 636.f;
        if (*appearance) {
            box({36,top-44,276,32},Ink::Background);
            text(48,top-39,16,appearance,Ink::Paper);
        }
        box({36,top,430,680.f-top},Ink::Background);
        char controls[256];
        std::snprintf(controls,sizeof(controls),"Esc  メニュー     %s  視点     %s  %s",
                      keys.Label(A::View),keys.Label(A::ExploreFlight),flying ? "歩行に戻る" : "飛行・壁抜け");
        text(49,top+10,17,controls,Ink::Paper);
        if (flying) {
            std::snprintf(controls,sizeof(controls),"%s  上昇     %s  下降     %s  加速",
                          keys.Label(A::Jump),keys.Label(A::Crouch),keys.Label(A::Sprint));
            text(49,top+42,17,controls,Ink::Mint);
        }
    }
};
}
