#pragma once

#include "District.h"
#include "KeyBindings.h"
#include "PlayableCharacters.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>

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
enum class SurfaceKind {
    Panel, Card, CardHot, CardActive, Primary, PrimaryHot, Quiet, QuietHot, Disabled,
    HudGlass, HudActive, Modal, Keycap, KeycapPrimary, Recessed, RedHeader, BlueHeader, Toast
};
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
enum class UpdateState { Idle, Checking, UpToDate, Available, Downloading, Verifying, Extracting, Restarting, Failed };

struct UpdateView {
    UpdateState state = UpdateState::Idle;
    bool modalOpen = false;
    bool canApply = false;
    bool hasSha256 = false;
    int progressPercent = 0;
    int64_t downloadedBytes = 0;
    int64_t totalBytes = 0;
    std::string currentLabel;
    std::string latestLabel;
    std::string latestPublished;
    std::string message;
};

constexpr Rect start{738,503,462,52};
constexpr Rect soloEntry{80,234,360,290}, hostEntry{460,234,360,290}, joinEntry{840,234,360,290};
constexpr Rect updateStart{478,34,352,54};
constexpr Rect updateSettings{686,54,294,40};
constexpr Rect updateClose{818,156,120,38};
constexpr Rect updatePrimary{342,494,376,50}, updateSecondary{732,494,206,50};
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
    std::function<void(Rect,SurfaceKind,Ink,float)> surface{};
    std::function<void(Rect,const char*,float,Ink)> textCenter{};
    std::function<void(Rect,float,Ink,int)> bar{};
    std::function<void(Rect,Ink,bool)> frame{};
    std::function<void()> menuBackdrop{};
    std::function<void(float)> heroBackdrop{};

    void panelBox(Rect r,SurfaceKind kind,Ink accent=Ink::Mint,float radius=0.f) const {
        if (surface) { surface(r,kind,accent,radius); return; }
        Ink fallback=Ink::Panel;
        switch (kind) {
        case SurfaceKind::Panel: case SurfaceKind::Modal: case SurfaceKind::Recessed: fallback=Ink::Background; break;
        case SurfaceKind::HudGlass: case SurfaceKind::Toast: fallback=Ink::Glass; break;
        case SurfaceKind::Primary: case SurfaceKind::PrimaryHot: fallback=Ink::Mint; break;
        case SurfaceKind::CardActive: case SurfaceKind::HudActive: fallback=Ink::Teal; break;
        case SurfaceKind::Keycap: fallback=Ink::Grid; break;
        case SurfaceKind::KeycapPrimary: fallback=Ink::Background; break;
        case SurfaceKind::RedHeader: fallback=Ink::RedTeam; break;
        case SurfaceKind::BlueHeader: fallback=Ink::BlueTeam; break;
        default: fallback=Ink::Panel; break;
        }
        box(r,fallback);
    }
    void centered(Rect r,const char* str,float size,Ink color=Ink::Paper) const {
        if (!str || !*str) return;
        if (textCenter) { textCenter(r,str,size,color); return; }
        text(r.x+6,r.y+(r.h-size)*.5f,size,str,color);
    }
    void frameAccent(Rect r,Ink color=Ink::Mint,bool brackets=true) const {
        if (frame) frame(r,color,brackets);
    }
    void drawBackdrop() const { if (menuBackdrop) menuBackdrop(); }
    void drawHero(float darkness=.76f) const { if (heroBackdrop) heroBackdrop(darkness); }
    void badge(Rect r,const char* key,bool isPrimary=false) const {
        if (!key || !*key) return;
        panelBox(r,isPrimary ? SurfaceKind::KeycapPrimary : SurfaceKind::Keycap,Ink::Mint,4.f);
        const float fontSize=r.h<=18.f ? 9.f : r.h<=22.f ? 11.f : 12.f;
        centered(r,key,fontSize,isPrimary ? Ink::Mint : Ink::Paper);
    }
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
        if (bar) { bar(r,amount,color,steps); return; }
        const float gap=3.f,cell=(r.w-gap*(steps-1))/steps;
        for (int i=0;i<steps;++i) {
            const Rect part{r.x+i*(cell+gap),r.y,cell,r.h};
            box(part,Ink::Grid);
            const float value=std::clamp(amount*steps-i,0.f,1.f);
            if (value>0) box({part.x,part.y,part.w*value,part.h},color);
        }
    }

    void button(Rect r, const char* label, const char* key = "", Style style = Style::Normal) const {
        const bool disabled = style == Style::Disabled;
        const bool hot = !disabled && r.contains(mouseX, mouseY);
        const bool primaryAction = style == Style::Primary;
        const Ink fg = primaryAction ? Ink::Background : disabled ? Ink::Muted : (hot ? Ink::Mint : Ink::Paper);
        const SurfaceKind kind = disabled ? SurfaceKind::Disabled :
            primaryAction ? (hot ? SurfaceKind::PrimaryHot : SurfaceKind::Primary) :
            style == Style::Quiet ? (hot ? SurfaceKind::QuietHot : SurfaceKind::Quiet) :
            (hot ? SurfaceKind::CardHot : SurfaceKind::Card);
        panelBox(r, kind, Ink::Mint, 6.f);
        const float size = style == Style::Quiet ? 16.f : 19.f;
        if (!*key && r.w <= 60.f) {
            centered(r, label, size, fg);
        } else {
            text(r.x+15, r.y+(r.h-size)*.5f-1.f, size, label, fg);
        }
        if (*key) {
            const float width = key[1] ? (key[2] ? 46.f : 34.f) : 24.f;
            const float kh = std::min(24.f, r.h-10.f);
            badge({r.x+r.w-width-10.f, r.y+(r.h-kh)*.5f, width, kh}, key, primaryAction);
        }
    }
    void action(Rect r,Glyph picture,const char* label,const char* key="",Style style=Style::Normal) const {
        const bool disabled=style==Style::Disabled, primaryAction=style==Style::Primary;
        const bool hot=!disabled && r.contains(mouseX,mouseY);
        const Ink fg=primaryAction ? Ink::Background : disabled ? Ink::Muted : (hot ? Ink::Mint : Ink::Paper);
        const SurfaceKind kind=disabled ? SurfaceKind::Disabled :
            primaryAction ? (hot ? SurfaceKind::PrimaryHot : SurfaceKind::Primary) :
            style==Style::Quiet ? (hot ? SurfaceKind::QuietHot : SurfaceKind::Quiet) :
            (hot ? SurfaceKind::CardHot : SurfaceKind::Card);
        panelBox(r,kind,Ink::Mint,6.f);
        if (!*label) {
            const float side=std::min(24.f,std::min(r.w,r.h)-12.f);
            symbol({r.x+(r.w-side)*.5f,r.y+(r.h-side)*.5f,side,side},picture,fg);
            return;
        }
        if (r.w<92.f) {
            const float side=std::min(22.f,r.h-24.f);
            symbol({r.x+(r.w-side)*.5f,r.y+6.f,side,side},picture,fg);
            const float labelSize=std::strlen(label)>12 ? 10.f : 11.f;
            centered({r.x+2.f,r.y+r.h-18.f,r.w-4.f,15.f},label,labelSize,fg);
            if (*key) badge({r.x+r.w-20.f,r.y+4.f,16.f,15.f},key,primaryAction);
        } else if (r.w<140.f) {
            const float side=std::min(20.f,r.h-14.f);
            symbol({r.x+10.f,r.y+(r.h-side)*.5f,side,side},picture,fg);
            const float kw=*key ? (key[1] ? 32.f : 20.f) : 0.f;
            const float kh=std::min(20.f,r.h-12.f);
            text(r.x+10.f+side+6.f,r.y+(r.h-15.f)*.5f-1.f,14.f,label,fg);
            if (*key) badge({r.x+r.w-kw-7.f,r.y+(r.h-kh)*.5f,kw,kh},key,primaryAction);
        } else {
            const float side=std::min(24.f,r.h-14.f);
            symbol({r.x+14.f,r.y+(r.h-side)*.5f,side,side},picture,fg);
            const float fontSize=style==Style::Quiet ? 16.f : 18.f;
            text(r.x+14.f+side+11.f,r.y+(r.h-fontSize)*.5f-1.f,fontSize,label,fg);
            if (*key) {
                const float width=key[1] ? (key[3] ? 52.f : 40.f) : 24.f;
                const float kh=std::min(24.f,r.h-12.f);
                badge({r.x+r.w-width-10.f,r.y+(r.h-kh)*.5f,width,kh},key,primaryAction);
            }
        }
    }
    void quit(Rect r) const { action(r,Glyph::Exit,"終了","Q",Style::Quiet); }

    void entryChoice(Rect r,const char* title,const char* detail,const char* shortcut,Glyph picture=Glyph::Play) const {
        const bool hot=r.contains(mouseX,mouseY);
        const bool solo=picture==Glyph::Solo;
        const Ink accent=hot || solo ? Ink::Mint : Ink::Seafoam;
        panelBox(r,hot ? SurfaceKind::CardHot : SurfaceKind::Card,accent,10.f);
        if (hot || solo) box({r.x+12,r.y,r.w-24,3},accent);
        if (hot) frameAccent({r.x+5,r.y+5,r.w-10,r.h-10},Ink::Mint,true);
        panelBox({r.x+95,r.y+26,170,146},SurfaceKind::Recessed,accent,10.f);
        symbol({r.x+115,r.y+34,130,130},picture,hot ? Ink::Mint : Ink::Seafoam);
        text(r.x+26,r.y+192,26,title,hot ? Ink::Mint : Ink::Paper);
        if (detail && *detail) text(r.x+26,r.y+230,13,detail,Ink::Muted);
        const float width=shortcut[1] ? 56.f : 30.f;
        badge({r.x+r.w-width-22,r.y+r.h-44,width,26},shortcut,false);
    }
    void rules(district::MapKind kind,district::Mode selected,int limit) const {
        panelBox({374,164,532,416},SurfaceKind::Modal,Ink::Mint,10.f);
        box({406,184,4,30},Ink::Mint);
        text(420,185,28,"ルール設定",Ink::Paper);
        action(closePanel,Glyph::Back,"戻る","Esc",Style::Quiet);
        box({406,238,468,1},Ink::Grid);
        for (auto mode : {district::Mode::FreeForAll,district::Mode::Explore,district::Mode::CaptureBattery,district::Mode::Sabotage}) {
            if (!district::teamMode(mode) && district::mapMode(kind,mode)!=mode) continue;
            const auto r=modeButton(mode);const bool chosen=selected==mode;
            const bool hot=r.contains(mouseX,mouseY);
            panelBox(r,chosen ? SurfaceKind::CardActive : hot ? SurfaceKind::CardHot : SurfaceKind::Card,Ink::Mint,7.f);
            if (chosen) box({r.x+8,r.y,r.w-16,3},Ink::Mint);
            symbol({r.x+(r.w-48)*.5f,r.y+16,48,48},mode==district::Mode::Explore ? Glyph::Walk :
                mode==district::Mode::CaptureBattery ? Glyph::Battery : mode==district::Mode::Sabotage ? Glyph::Trophy : Glyph::Target,
                chosen || hot ? Ink::Mint : Ink::Paper);
            centered({r.x+4,r.y+72,r.w-8,28},mode==district::Mode::FreeForAll ? "撃ち合い" : mode==district::Mode::Explore ? "散策" :
                mode==district::Mode::Sabotage ? "サボタージュ" : "電池を運ぶ",15,chosen ? Ink::Mint : Ink::Paper);
            if (chosen) symbol({r.x+r.w-24,r.y+8,16,16},Glyph::Check,Ink::Mint);
        }
        if (selected==district::Mode::Sabotage) {
            panelBox({406,392,468,96},SurfaceKind::Recessed,Ink::Orange,7.f);
            symbol({422,408,34,34},Glyph::Sun,Ink::RedTeam);
            symbol({464,413,22,22},Glyph::ChevronRight,Ink::Muted);
            symbol({494,404,42,42},Glyph::Trophy,Ink::Orange);
            symbol({544,413,22,22},Glyph::ChevronLeft,Ink::Muted);
            symbol({574,408,34,34},Glyph::Moon,Ink::BlueTeam);
            text(638,404,19,"5ラウンド先取",Ink::Paper);
            text(638,432,14,"1ラウンド 2:00",Ink::Muted);
            text(422,458,14,teamArenaName(district::teamArena(kind,selected)),Ink::Muted);
        } else if (selected==district::Mode::CaptureBattery) {
            panelBox({406,392,468,96},SurfaceKind::Recessed,Ink::BlueTeam,7.f);
            symbol({432,406,36,36},Glyph::House,Ink::RedTeam);
            symbol({508,408,32,32},Glyph::ChevronLeft,Ink::Muted);
            symbol({584,406,36,36},Glyph::Battery,Ink::BlueTeam);
            symbol({660,408,32,32},Glyph::ChevronLeft,Ink::Muted);
            symbol({736,406,36,36},Glyph::House,Ink::BlueTeam);
            text(422,458,14,teamArenaName(district::teamArena(kind,selected)),Ink::Muted);
        }
        if (selected==district::Mode::FreeForAll) {
            symbol({406,391,22,22},Glyph::Target,Ink::Mint);
            text(436,392,15,"勝利キル数",Ink::Muted);
            symbol({766,391,22,22},Glyph::Timer,Ink::Muted);
            text(796,392,16,"15:00",Ink::Paper);
            for (int i=0;i<int(district::killLimits.size());++i) {
                char label[32];
                std::snprintf(label,sizeof(label),"%d",district::killLimits[i]);
                const char key[]{char('3'+i),0};
                const auto r=killButton(i);
                const bool chosen=limit==district::killLimits[i];
                const auto ink=chosen ? Ink::Background : Ink::Paper;
                button(r,"",key,chosen ? Style::Primary : Style::Normal);
                for (int tick=0;tick<=i;++tick) symbol({r.x+10+19.f*tick,r.y+14,16,16},Glyph::Target,ink);
                text(r.x+76,r.y+12,16,label,ink);
            }
        }
        if (selected==district::Mode::Explore) {
            panelBox({406,392,468,96},SurfaceKind::Recessed,Ink::Mint,7.f);
            symbol({486,416,44,44},Glyph::Walk,Ink::Mint);
            symbol({618,416,44,44},Glyph::Pin,Ink::Seafoam);
            symbol({750,416,44,44},Glyph::View,Ink::Mint);
        }
        action(applyRules,Glyph::Check,"決定","Enter",Style::Primary);
    }
    void updateTrigger(Rect r,const UpdateView& u,const char* key) const {
        const bool compact=r.h<=44.f;
        const bool hot=r.contains(mouseX,mouseY);
        const bool busy=u.state==UpdateState::Downloading || u.state==UpdateState::Verifying ||
                        u.state==UpdateState::Extracting;
        const bool available=u.state==UpdateState::Available;
        const bool failed=u.state==UpdateState::Failed;
        const bool checking=u.state==UpdateState::Checking;
        const bool restarting=u.state==UpdateState::Restarting;
        const bool upToDate=u.state==UpdateState::UpToDate;
        const Ink accent=failed ? Ink::Orange : Ink::Mint;
        const SurfaceKind kind=available || restarting ? (hot ? SurfaceKind::PrimaryHot : SurfaceKind::Primary) :
            busy ? SurfaceKind::CardActive :
            failed ? (hot ? SurfaceKind::CardHot : SurfaceKind::Card) :
            checking ? SurfaceKind::Recessed :
            (hot ? SurfaceKind::QuietHot : SurfaceKind::Quiet);
        panelBox(r,kind,accent,6.f);
        if (available) {
            const float pulse=0.5f+0.5f*std::sin(float(seconds*4.5));
            box({r.x+10,r.y,r.w-20,3},pulse>.45f ? Ink::Paper : Ink::Mint);
        } else if (failed) {
            box({r.x+10,r.y,r.w-20,2},Ink::Orange);
        }
        const Glyph badgeGlyph=available || u.state==UpdateState::Downloading ? Glyph::Download :
            u.state==UpdateState::Verifying ? Glyph::Shield :
            u.state==UpdateState::Extracting ? Glyph::Retry :
            restarting || upToDate ? Glyph::Check :
            checking ? Glyph::Waiting :
            failed ? Glyph::Warning : Glyph::Retry;
        const Ink iconInk=available || restarting ? Ink::Background :
            failed ? Ink::Orange :
            upToDate || busy || hot ? Ink::Mint : Ink::Seafoam;
        const Ink textInk=available || restarting ? Ink::Background :
            failed ? Ink::Orange : hot ? Ink::Mint : Ink::Paper;
        const float side=compact ? 19.f : 22.f;
        symbol({r.x+12.f,r.y+(r.h-side)*.5f,side,side},badgeGlyph,iconInk);
        char label[96];
        if (available) {
            if (!u.latestLabel.empty() && !compact)
                std::snprintf(label,sizeof(label),"更新あり · %s",u.latestLabel.c_str());
            else
                std::snprintf(label,sizeof(label),"更新あり・アップデート");
        } else if (u.state==UpdateState::Downloading) {
            std::snprintf(label,sizeof(label),"ダウンロード中 %d%%",u.progressPercent);
        } else if (u.state==UpdateState::Verifying) {
            std::snprintf(label,sizeof(label),"SHA-256 検証中…");
        } else if (u.state==UpdateState::Extracting) {
            std::snprintf(label,sizeof(label),"展開中 %d%%",u.progressPercent);
        } else if (restarting) {
            std::snprintf(label,sizeof(label),"適用して再起動中…");
        } else if (checking) {
            std::snprintf(label,sizeof(label),"更新を確認中…");
        } else if (upToDate) {
            std::snprintf(label,sizeof(label),"最新バージョン");
        } else if (failed) {
            std::snprintf(label,sizeof(label),"更新を確認（再試行）");
        } else {
            std::snprintf(label,sizeof(label),"更新を確認");
        }
        const float fontSize=compact ? 14.f : 16.f;
        text(r.x+12.f+side+10.f,r.y+(r.h-fontSize)*.5f-1.f,fontSize,label,textInk);
        if (key && *key && !checking && !restarting) {
            const float kh=compact ? 20.f : 24.f;
            badge({r.x+r.w-24.f-10.f,r.y+(r.h-kh)*.5f,24.f,kh},key,available);
        }
        if (busy) {
            const float p=u.state==UpdateState::Verifying ? .5f+.5f*std::sin(float(seconds*4.0)) : u.progressPercent/100.f;
            meter({r.x+10.f,r.y+r.h-6.f,r.w-20.f,3.f},p,Ink::Mint,1);
        } else if (checking) {
            const float sweep=std::fmod(float(seconds*.65),1.f);
            box({r.x+10.f,r.y+r.h-5.f,r.w-20.f,2.f},Ink::Grid);
            const float seg=(r.w-20.f)*.32f;
            box({r.x+10.f+sweep*(r.w-20.f-seg),r.y+r.h-5.f,seg,2.f},Ink::Mint);
        }
    }
    void updateModal(const UpdateView& u) const {
        const bool busy=u.state==UpdateState::Downloading || u.state==UpdateState::Verifying ||
                        u.state==UpdateState::Extracting;
        const bool available=u.state==UpdateState::Available;
        const bool failed=u.state==UpdateState::Failed;
        const bool checking=u.state==UpdateState::Checking;
        const bool restarting=u.state==UpdateState::Restarting;
        const bool upToDate=u.state==UpdateState::UpToDate;
        const Ink accent=failed ? Ink::Orange : Ink::Mint;
        panelBox({310,134,660,452},SurfaceKind::Modal,accent,10.f);
        box({342,158,4,30},accent);
        const Glyph headerIcon=available || u.state==UpdateState::Downloading ? Glyph::Download :
            u.state==UpdateState::Verifying ? Glyph::Shield :
            restarting || upToDate ? Glyph::Check :
            checking ? Glyph::Waiting :
            failed ? Glyph::Warning : Glyph::Retry;
        symbol({356,158,30,30},headerIcon,accent);
        text(398,158,28,"アップデート",Ink::Paper);
        if (!restarting) action(updateClose,Glyph::Back,"戻る","Esc",Style::Quiet);
        box({342,208,596,1},Ink::Grid);

        // Current -> Latest version comparison cards
        panelBox({342,224,274,80},SurfaceKind::Recessed,Ink::Grid,7.f);
        text(360,236,12,"現在のバージョン",Ink::Muted);
        text(360,260,18,u.currentLabel.empty() ? "開発版" : u.currentLabel.c_str(),Ink::Paper);

        symbol({624,248,32,32},Glyph::ChevronRight,available || busy || restarting ? Ink::Mint : Ink::Muted);

        panelBox({664,224,274,80},available ? SurfaceKind::CardActive : SurfaceKind::Recessed,available ? Ink::Mint : Ink::Grid,7.f);
        text(682,236,12,"最新リリース (GitHub)",available ? Ink::Mint : Ink::Muted);
        if (!u.latestLabel.empty()) {
            text(682,258,18,u.latestLabel.c_str(),available ? Ink::Mint : Ink::Paper);
            if (!u.latestPublished.empty()) text(682,282,12,u.latestPublished.c_str(),Ink::Muted);
        } else {
            text(682,260,16,checking ? "確認中…" : "未取得",Ink::Muted);
        }

        // Visual 3-stage pipeline + status area (understandable without text)
        panelBox({342,320,596,152},SurfaceKind::Recessed,accent,8.f);
        const auto stageBox=[&](int idx,Glyph g,const char* caption,bool active,bool complete) {
            const Rect sr{362.f+idx*190.f,336.f,176.f,54.f};
            const SurfaceKind sk=active ? SurfaceKind::CardActive : complete ? SurfaceKind::Card : SurfaceKind::Panel;
            panelBox(sr,sk,active || complete ? Ink::Mint : Ink::Grid,6.f);
            symbol({sr.x+12.f,sr.y+15.f,24.f,24.f},complete ? Glyph::Check : g,active || complete ? Ink::Mint : Ink::Muted);
            text(sr.x+44.f,sr.y+18.f,14,caption,active ? Ink::Mint : complete ? Ink::Paper : Ink::Muted);
        };
        const bool dlDone=u.state==UpdateState::Verifying || u.state==UpdateState::Extracting || restarting;
        const bool shaDone=u.state==UpdateState::Extracting || restarting;
        stageBox(0,Glyph::Download,"ダウンロード",u.state==UpdateState::Downloading,dlDone);
        stageBox(1,Glyph::Shield,"SHA-256 検証",u.state==UpdateState::Verifying,shaDone);
        stageBox(2,Glyph::Retry,"適用・再起動",u.state==UpdateState::Extracting || restarting,restarting);

        if (busy || restarting) {
            float barVal=u.progressPercent/100.f;
            if (u.state==UpdateState::Verifying) barVal=0.5f+0.5f*std::sin(float(seconds*4.5));
            else if (restarting) barVal=1.f;
            meter({362,406,556,10},barVal,Ink::Mint,1);
            char detail[128];
            if (u.state==UpdateState::Downloading && u.totalBytes>0) {
                std::snprintf(detail,sizeof(detail),"ダウンロード中  %d%%  (%.0f / %.0f MB)",
                    u.progressPercent,u.downloadedBytes/1048576.0,u.totalBytes/1048576.0);
            } else if (u.state==UpdateState::Downloading) {
                std::snprintf(detail,sizeof(detail),"ダウンロード中  %d%%",u.progressPercent);
            } else if (u.state==UpdateState::Verifying) {
                std::snprintf(detail,sizeof(detail),"SHA-256 ハッシュを検証しています…");
            } else if (u.state==UpdateState::Extracting) {
                std::snprintf(detail,sizeof(detail),"ファイルを展開しています  %d%%",u.progressPercent);
            } else {
                std::snprintf(detail,sizeof(detail),"更新を適用して再起動しています…");
            }
            text(362,428,16,detail,Ink::Paper);
        } else if (checking) {
            const float sweep=std::fmod(float(seconds*.65),1.f);
            box({362,408,556,6},Ink::Grid);
            box({362+sweep*380.f,408,176,6},Ink::Mint);
            symbol({362,426,22,22},Glyph::Waiting,Ink::Mint);
            text(394,427,16,"GitHub Releases の最新バージョンを確認しています…",Ink::Paper);
        } else if (available) {
            char detail[160];
            if (u.totalBytes>0) {
                std::snprintf(detail,sizeof(detail),"新しい版があります (%.0f MB)・%s",
                    u.totalBytes/1048576.0,u.hasSha256 ? "SHA-256 検証対応" : "検証後に自動再起動");
            } else {
                std::snprintf(detail,sizeof(detail),"新しい版があります。更新後に自動で再起動します");
            }
            symbol({362,418,24,24},Glyph::Download,Ink::Mint);
            text(396,418,16,detail,Ink::Mint);
            if (!u.message.empty()) text(396,444,13,u.message.c_str(),Ink::Muted);
        } else if (upToDate) {
            symbol({362,420,24,24},Glyph::Check,Ink::Mint);
            text(396,421,17,"現在のバージョンは最新です",Ink::Paper);
        } else if (failed) {
            symbol({362,418,24,24},Glyph::Warning,Ink::Orange);
            text(396,418,16,u.message.empty() ? "更新を確認できませんでした" : u.message.c_str(),Ink::Orange);
            text(396,444,13,"通信環境を確認して再試行してください",Ink::Muted);
        } else {
            symbol({362,420,24,24},Glyph::Retry,Ink::Muted);
            text(396,421,16,"最新リリースの確認を開始できます",Ink::Muted);
        }

        // Bottom actions
        if (available) {
            action(updatePrimary,Glyph::Download,"更新して再起動",u.canApply ? "Enter" : "",u.canApply ? Style::Primary : Style::Disabled);
            action(updateSecondary,Glyph::Retry,"再確認","R",Style::Quiet);
        } else if (busy) {
            action(updatePrimary,Glyph::Waiting,"更新を準備中…","",Style::Disabled);
            action(updateSecondary,Glyph::Close,"中止","Esc",Style::Quiet);
        } else if (restarting) {
            action(updatePrimary,Glyph::Check,"再起動しています…","",Style::Primary);
            action(updateSecondary,Glyph::Waiting,"待機中","",Style::Disabled);
        } else if (checking) {
            action(updatePrimary,Glyph::Waiting,"確認中…","",Style::Disabled);
            action(updateSecondary,Glyph::Back,"閉じる","Esc",Style::Quiet);
        } else if (failed) {
            action(updatePrimary,Glyph::Retry,"再試行","Enter",Style::Primary);
            action(updateSecondary,Glyph::Back,"閉じる","Esc",Style::Quiet);
        } else {
            action(updatePrimary,Glyph::Retry,"更新を確認","Enter",Style::Normal);
            action(updateSecondary,Glyph::Back,"閉じる","Esc",Style::Quiet);
        }
    }
    void startMenu(const char* notice,const char* version,const char* player,const UpdateView* update=nullptr) const {
        drawHero(.76f);
        panelBox({0,0,1280,104},SurfaceKind::HudGlass,Ink::Mint,0.f);
        box({80,40,4,30},Ink::Mint);
        text(96,38,30,gameTitle,Ink::Paper);
        panelBox({292,44,174,26},SurfaceKind::Recessed,Ink::Mint,5.f);
        centered({292,44,174,26},version,13,Ink::Muted);
        if (update) updateTrigger(updateStart,*update,"U");
        action(settingsStart,Glyph::Settings,"設定","O",Style::Quiet);
        action(profileStart,Glyph::Person,"プレイヤー","P",Style::Quiet);
        action(equipmentStart,Glyph::Equipment,"装備","E",Style::Quiet);
        quit(quitStart);
        box({0,104,1280,1},Ink::Grid);
        box({80,103,180,2},Ink::Mint);
        text(80,136,12,"SELECT MODE",Ink::Mint);
        text(80,156,36,"プレイ",Ink::Paper);
        entryChoice(soloEntry,"ひとりで遊ぶ","ソロ対戦・街の散策","Enter",Glyph::Solo);
        entryChoice(hostEntry,"部屋を作る","オンラインルームを作成","H",Glyph::Host);
        entryChoice(joinEntry,"部屋に入る","招待コードで合流","J",Glyph::Join);
        panelBox({80,550,310,46},SurfaceKind::HudGlass,Ink::Mint,8.f);
        box({80,558,3,30},Ink::Mint);
        symbol({96,561,24,24},Glyph::Person,Ink::Mint);
        text(132,562,17,player,Ink::Paper);
        if (*notice) {
            panelBox({80,610,560,42},SurfaceKind::Toast,Ink::Orange,7.f);
            symbol({96,620,22,22},Glyph::Warning,Ink::Orange);
            text(128,621,16,notice,Ink::Orange);
        }
    }
    void lobbyRow(Rect r,const char* title,const char* value,const char* key,Glyph picture=Glyph::Target,int avatar=-2,bool map=false) const {
        const bool editable=*key!=0;
        const bool hot=editable && r.contains(mouseX,mouseY);
        panelBox(r,editable ? (hot ? SurfaceKind::CardHot : SurfaceKind::Card) : SurfaceKind::Recessed,Ink::Mint,7.f);
        if (editable) {
            const float kw=key[1] ? 38.f : 24.f;
            badge({r.x+r.w-kw-12.f,r.y+(r.h-24.f)*.5f,kw,24.f},key,false);
        }
        if(avatar>=-1) {
            box({r.x+7,r.y+5,48,r.h-10},Ink::Grid);
            characterArt({r.x+8,r.y+6,46,r.h-12},avatar);
        }
        else if(map) {
            box({r.x+7,r.y+5,48,r.h-10},Ink::Grid);
            mapArt({r.x+8,r.y+6,46,r.h-12});
            symbol({r.x+37,r.y+29,21,25},Glyph::Pin,Ink::Mint);
        }
        else {
            panelBox({r.x+8,r.y+7,44,r.h-14},SurfaceKind::Recessed,Ink::Mint,6.f);
            symbol({r.x+14,r.y+(r.h-30)*.5f,32,30},picture,editable ? Ink::Mint : Ink::Muted);
        }
        text(r.x+66,r.y+8,12,title,Ink::Muted);
        text(r.x+66,r.y+28,17,value,hot ? Ink::Mint : Ink::Paper);
    }
    void lobby(bool solo,bool master,district::Mode mode,int limit,int character,const char* location,
               int players,const char* notice,bool districtReady=true,bool retry=false) const {
        const bool teams=!solo && district::teamMode(mode);
        const auto& controls=teams ? teamLobby : standardLobby;
        if (teams) {
            panelBox({52,43,1176,607},SurfaceKind::Panel,Ink::Mint,10.f);
            box({80,66,4,28},Ink::Mint);
            text(94,63,30,"チームロビー",Ink::Paper);
            char seats[48];
            std::snprintf(seats,sizeof(seats),"参加者  %d / %d 人",players,district::maxPlayers);
            panelBox({316,66,182,30},SurfaceKind::Recessed,Ink::Mint,6.f);
            centered({316,66,182,30},seats,15,Ink::Muted);
        } else {
            panelBox({704,64,530,592},SurfaceKind::Panel,Ink::Mint,10.f);
            box({738,96,4,30},Ink::Mint);
            text(752,93,32,solo ? "ソロ" : "オンラインロビー",Ink::Paper);
        }
        const bool edit=solo || master;
        action(teams ? equipmentTeam : equipmentLobby,Glyph::Equipment,"装備","E",Style::Quiet);
        lobbyRow(controls.rules,"ルール","",edit ? "R" : "",mode==district::Mode::Explore ? Glyph::Walk :
            mode==district::Mode::CaptureBattery ? Glyph::Battery : mode==district::Mode::Sabotage ? Glyph::Trophy : Glyph::Target);
        const auto rule=controls.rules;
        if(mode==district::Mode::FreeForAll) {
            char goal[20];std::snprintf(goal,sizeof(goal),"%d",limit);
            symbol({rule.x+66,rule.y+31,18,18},Glyph::Target,Ink::Mint);text(rule.x+92,rule.y+27,20,goal,Ink::Paper);
            symbol({rule.x+150,rule.y+31,18,18},Glyph::Timer,Ink::Muted);text(rule.x+176,rule.y+28,18,"15:00",Ink::Paper);
        } else if(mode==district::Mode::Sabotage) {
            text(rule.x+66,rule.y+28,18,"サボタージュ",Ink::Paper);
            symbol({rule.x+202,rule.y+31,19,19},Glyph::Trophy,Ink::Orange);
            text(rule.x+228,rule.y+28,17,"5",Ink::Paper);
        } else if(mode==district::Mode::CaptureBattery) {
            symbol({rule.x+66,rule.y+30,22,22},Glyph::Sun,Ink::RedTeam);
            symbol({rule.x+96,rule.y+32,16,17},Glyph::ChevronLeft,Ink::Muted);
            symbol({rule.x+120,rule.y+30,23,22},Glyph::Battery,Ink::BlueTeam);
            symbol({rule.x+152,rule.y+32,16,17},Glyph::ChevronLeft,Ink::Muted);
            symbol({rule.x+176,rule.y+30,22,22},Glyph::Moon,Ink::BlueTeam);
        } else {
            symbol({rule.x+66,rule.y+30,22,22},Glyph::Walk,Ink::Mint);
            symbol({rule.x+102,rule.y+30,22,22},Glyph::View,Ink::Paper);
            symbol({rule.x+138,rule.y+30,22,22},Glyph::Fly,Ink::Seafoam);
        }
        lobbyRow(controls.character,"キャラ",playable::characters[character].name,"B",Glyph::Person,character);
        lobbyRow(controls.location,edit ? "出発地点" : "部屋の地図",location,"M",Glyph::Pin,-2,true);
        if (!solo && !teams) {
            char count[48];
            std::snprintf(count,sizeof(count),"参加者  %d / %d",players,district::maxPlayers);
            action(members,Glyph::People,count,"T",Style::Quiet);
        }
        if (!solo && master) action(controls.invite,Glyph::Copy,"招待をコピー","C",Style::Quiet);
        if (*notice) text(teams ? 80.f : 738.f,teams ? 558.f : 451.f,15,notice,Ink::Orange);
        if (edit) action(start,districtReady ? Glyph::Play : Glyph::Waiting,solo ? "出発する" : districtReady ? "スタート" : "準備中",
                         districtReady ? "Enter" : "",districtReady ? Style::Primary : Style::Disabled);
        else if (retry) action(start,Glyph::Retry,"再読み込み","Enter",Style::Primary);
        else action(start,Glyph::Waiting,"スタート待ち","",Style::Disabled);
        if (teams) box({80,581,1120,1},Ink::Grid);
        else box({738,574,462,1},Ink::Grid);
        action(leaveLobby,Glyph::Back,"戻る","Esc",Style::Quiet);
        action(settingsHome,Glyph::Settings,"設定","O",Style::Quiet);
        quit(quitHome);
    }
    void location(district::MapKind kind,bool editable,bool teamGates=false) const {
        const bool workshop=kind==district::MapKind::NightWorkshop, scan=kind==district::MapKind::ScanRoom;
        panelBox({0,24,494,68},SurfaceKind::Panel,Ink::Mint,0.f);
        box({52,44,4,26},Ink::Mint);
        text(66,43,24,gameTitle,Ink::Paper);
        panelBox({0,212,494,508},SurfaceKind::Panel,Ink::Mint,0.f);
        const bool expo=kind==district::MapKind::OsakaExpo;
        const bool apartment=kind==district::MapKind::Apartment;
        const bool factory=kind==district::MapKind::Factory;
        const bool garden=kind==district::MapKind::FountainGarden;
        const bool cast=kind==district::MapKind::Cast;
        text(52,238,20,workshop ? "真夜中の天文室　96 m × 96 m" : scan ? "スキャンルーム" :
             expo ? "大阪・関西万博　2 km × 2 km" : apartment ? apartmentName : factory ? "トイキャスト工場　96 m × 64 m" :
             garden ? "泉の宮廷庭園　96 m × 64 m" : cast ? "キャスト（ビルダー製）" : "地図をクリックして出発地点を選択",Ink::Paper);
        if (expo) text(52,272,14,"出典　国土交通省 PLATEAU（2025年度）・非営利利用",Ink::Muted);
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
        panelBox({80,104,1120,464},SurfaceKind::Modal,Ink::Mint,10.f);
        box({104,124,4,30},Ink::Mint);
        text(118,121,30,"操作キャラを選ぶ",Ink::Paper);
        action(closeCharacters,Glyph::Back,"戻る","Esc",Style::Quiet);
        box({104,174,1072,1},Ink::Grid);
        for (int i=0;i<int(playable::characters.size());++i) {
            const Rect r=characterCard(i);
            const bool active=i==selected;
            const bool hot=r.contains(mouseX,mouseY);
            panelBox(r,active ? SurfaceKind::CardActive : hot ? SurfaceKind::CardHot : SurfaceKind::Card,Ink::Mint,8.f);
            portrait({r.x+4,r.y+4,r.w-8,274},i);
            if (active) {
                box({r.x+4,r.y+4,r.w-8,3},Ink::Mint);
                panelBox({r.x+r.w-44,r.y+12,32,32},SurfaceKind::Primary,Ink::Mint,6.f);
                symbol({r.x+r.w-40,r.y+16,24,24},Glyph::Check,Ink::Background);
            }
            text(r.x+16,r.y+292,23,playable::characters[i].name,active || hot ? Ink::Mint : Ink::Paper);
            const char shortcut[]={char('1'+i),0};
            badge({r.x+r.w-40,r.y+294,26,26},shortcut,false);
        }
    }
    void panel(const char* title,bool wide=false) const {
        const float w=wide ? 780.f : 464.f;
        panelBox({408,132,w,442},SurfaceKind::Modal,Ink::Mint,10.f);
        box({448,176,4,30},Ink::Mint);
        text(462,175,30,title,Ink::Paper);
        box({448,220,w-80,1},Ink::Grid);
    }
    void ranking(Scores rows,int count,float x,float y) const {
        sortByKills(rows,count);
        const bool wide=count>4;
        int rank=0;
        for (int i=0;i<count;++i) {
            if (i==0 || district::placement(rows[i].points,rows[i].deaths)!=district::placement(rows[i-1].points,rows[i-1].deaths)) rank=i+1;
            const float left=x+(wide ? (i/5)*366.f : 0.f),top=y+(wide ? 22.f*(i%5) : 28.f*i);
            const auto ink=rows[i].local ? Ink::Mint : Ink::Paper;
            if (rows[i].local) panelBox({left-6,top-2,wide ? 330.f : 384.f,24},SurfaceKind::CardActive,Ink::Mint,4.f);
            char line[96];
            symbol({left,top+2,17,17},rank==1 ? Glyph::Trophy : Glyph::Person,ink);
            std::snprintf(line,sizeof(line),"%d  %s%s",rank,rows[i].name,rows[i].local ? "（自分）" : "");
            const float nameSize=std::min(16.f,(wide ? 211.f : 226.f)/std::max(1,FString(UTF8_TO_TCHAR(line)).Len()));
            text(left+25,top,nameSize,line,ink);
            symbol({left+(wide ? 248.f : 263.f),top+3,14,14},Glyph::Target,Ink::Muted);
            std::snprintf(line,sizeof(line),"%d",rows[i].points);
            text(left+(wide ? 270.f : 285.f),top,17,line,ink);
        }
    }
    void scoreboard(Scores rows,int count) const {
        sortByKills(rows,count);
        const float height=108.f+34.f*count, top=(720-height)*.5f;
        panelBox({304,top,672,height},SurfaceKind::Modal,Ink::Mint,10.f);
        box({326,top+14,4,24},Ink::Mint);
        text(340,top+11,23,"スコアボード",Ink::Paper);
        panelBox({318,top+48,644,30},SurfaceKind::Recessed,Ink::Mint,5.f);
        constexpr float columns[]={329,390,648,728,804,888};
        const char* headings[]={"#","プレイヤー","キル","デス","K/D","Ping"};
        constexpr Glyph headingsArt[]={Glyph::Trophy,Glyph::People,Glyph::Target,Glyph::Skull,Glyph::Accuracy,Glyph::Network};
        for (int j=0;j<6;++j) {symbol({columns[j],top+54,18,18},headingsArt[j],Ink::Muted);text(columns[j]+24,top+56,11,headings[j],Ink::Muted);}
        int mostKills=1,mostDeaths=1;
        for(int i=0;i<count;++i) {mostKills=std::max(mostKills,rows[i].points);mostDeaths=std::max(mostDeaths,rows[i].deaths);}
        int rank=0;
        for (int i=0;i<count;++i) {
            const auto& row=rows[i];
            const float y=top+86+34*i;
            if (i==0 || district::placement(row.points,row.deaths)!=district::placement(rows[i-1].points,rows[i-1].deaths)) rank=i+1;
            if (row.local) panelBox({318,y-3,644,32},SurfaceKind::CardActive,Ink::Mint,5.f);
            else if (i%2==1) panelBox({318,y-3,644,32},SurfaceKind::Recessed,Ink::Grid,4.f);
            const auto ink=row.local ? Ink::Mint : Ink::Paper;
            char value[80];
            std::snprintf(value,sizeof(value),"%d",rank); text(columns[0],y+1,17,value,ink);
            std::snprintf(value,sizeof(value),"%s%s",row.name,row.local ? "（自分）" : "");
            text(columns[1],y+1,std::min(17.f,235.f/std::max(1,FString(UTF8_TO_TCHAR(value)).Len())),value,ink);
            meter({columns[2],y+24,56.f,3},float(row.points)/mostKills,Ink::Mint,1);
            meter({columns[3],y+24,56.f,3},float(row.deaths)/mostDeaths,Ink::Orange,1);
            std::snprintf(value,sizeof(value),"%d",row.points); text(columns[2],y+1,17,value,ink);
            std::snprintf(value,sizeof(value),"%d",row.deaths); text(columns[3],y+1,17,value,ink);
            std::snprintf(value,sizeof(value),"%.2f",double(row.points)/std::max(1,row.deaths));
            text(columns[4],y+1,17,value,ink);
            if (row.ping>=0) std::snprintf(value,sizeof(value),"%d ms",row.ping);
            text(columns[5],y+1,16,row.ping>=0 ? value : "-",ink);
        }
    }
    void teamResult(const district::Round& game,float x,float y,bool finished) const {
        const bool rounds=game.mode==district::Mode::Sabotage;
        const auto& scores=rounds ? game.sabotage.wins : game.battery.captures;
        const int target=rounds ? district::SabotageMatch::target : district::BatteryMatch::target;
        for(int side=0;side<2;++side) {
            const float left=x+side*196.f;const auto color=side ? Ink::BlueTeam : Ink::RedTeam;
            panelBox({left-8,y-8,176,66},SurfaceKind::Recessed,color,7.f);
            symbol({left,y,30,30},side ? Glyph::Moon : Glyph::Sun,color);
            symbol({left+40,y+3,26,25},rounds ? Glyph::Trophy : Glyph::Battery,color);
            const int count=scores[side];char score[16];std::snprintf(score,sizeof(score),"%d",count);
            text(left+82,y-1,26,score,Ink::Paper);
            meter({left,y+40,154,7},float(count)/target,color,target);
            if(finished && count>scores[1-side]) symbol({left+123,y+4,24,24},Glyph::Trophy,Ink::Orange);
        }
    }
    void solo(const district::Round& game,const char* player="プレイヤー") const {
        const Scores rows{{{player,game.score,game.respawns,true},{"CPU 1",game.bots[0].score,game.bots[0].respawns,false},
                           {"CPU 2",game.bots[1].score,game.bots[1].respawns,false}}};
        const int count=game.mode==district::Mode::FreeForAll ? 3 : 0;
        panel("一時停止");
        action(settingsRound,Glyph::Settings,"設定","O",Style::Quiet);
        if (count) ranking(rows,count,448,240);
        else if (district::teamMode(game.mode)) teamResult(game,448,250,false);
        else text(448,250,20,"散策",Ink::Mint);
        action(primary,Glyph::Play,"再開","Enter",Style::Primary);
        action(secondary,Glyph::Back,game.mode==district::Mode::Explore ? "散策を終える" : "ロビーに戻る","M");
        quit(quitRound);
    }
    void keyPicture(Rect r,const char* label,bool active=false) const {
        badge(r,label,active);
    }
    void controlPicture(Rect r,EPlayAction command,Ink color=Ink::Paper) const {
        if (command>=EPlayAction::Weapon1 && command<=EPlayAction::Weapon7) weaponArt(r,int(command)-int(EPlayAction::Weapon1));
        else symbol(r,actionGlyph(command),color);
    }
    void switchControl(Rect r,bool on,const char* key) const {
        panelBox(r,r.contains(mouseX,mouseY) ? SurfaceKind::CardHot : SurfaceKind::Card,Ink::Mint,6.f);
        panelBox({r.x+8,r.y+13,79,32},on ? SurfaceKind::Primary : SurfaceKind::Recessed,Ink::Mint,12.f);
        const float x=r.x+(on ? 54.f : 12.f);
        panelBox({x,r.y+17,25,24},SurfaceKind::Card,Ink::Paper,8.f);
        symbol({x+4,r.y+21,17,16},on ? Glyph::Check : Glyph::Close,on ? Ink::Mint : Ink::Muted);
        if (*key) keyPicture({r.x+94,r.y+19,20,23},key);
    }
    void settingsChoice(Rect r,bool active,const char* label,const char* key) const {
        button(r,label,key,active ? Style::Primary : Style::Normal);
        if(active) symbol({r.x+r.w-62,r.y+(r.h-18)*.5f,18,18},Glyph::Check,Ink::Background);
    }
    void displayControls(const DisplaySettings& display) const {
        text(300,435,20,"モーションブラー",Ink::Paper);
        settingsChoice(blurToggle,display.motionBlur,display.motionBlur ? "オン" : "オフ","B");
        text(300,494,20,"FPS上限",Ink::Paper);
        const float limit=display.frameLimit();
        for(int i=0;i<int(frameLimits.size());++i) {
            char label[16];
            std::snprintf(label,sizeof(label),"%d",frameLimits[i]);
            const auto r=frameLimitButton(i);const bool active=limit==frameLimits[i];
            const bool hot=r.contains(mouseX,mouseY);
            panelBox(r,active ? SurfaceKind::Primary : hot ? SurfaceKind::CardHot : SurfaceKind::Card,Ink::Mint,5.f);
            text(r.x+13,r.y+5,16,frameLimits[i] ? label : "無制限",active ? Ink::Background : hot ? Ink::Mint : Ink::Paper);
            if(active) symbol({r.x+r.w-25,r.y+7,17,17},Glyph::Check,Ink::Background);
        }
        text(300,604,20,"FPS表示",Ink::Paper);
        settingsChoice(fpsToggle,display.showFps,display.showFps ? "オン" : "オフ","V");
    }
    void graphics(const MouseSettings& prefs,const DisplaySettings& display) const;
    void settings(const MouseSettings& prefs,const DisplaySettings& display,const char* version,
                  const FMapwarBindings* controls=nullptr,const UpdateView* update=nullptr) const {
        panelBox({254,22,772,684},SurfaceKind::Modal,Ink::Mint,10.f);
        symbol({300,54,32,32},Glyph::Settings,Ink::Mint);
        text(344,53,30,"設定",Ink::Paper);
        panelBox({506,61,168,26},SurfaceKind::Recessed,Ink::Mint,5.f);
        centered({506,61,168,26},version,13,Ink::Muted);
        if (update) updateTrigger(updateSettings,*update,"U");
        box({300,104,680,1},Ink::Grid);
        text(300,140,20,"スコープ操作",Ink::Paper);
        settingsChoice(rifleToggle,!prefs.holdRifleScope,"クリックで切替","1");
        settingsChoice(rifleHold,prefs.holdRifleScope,"押している間","2");
        const char* zoom="右クリック";
        if(controls) {
            const auto key=controls->Key(EPlayAction::Zoom);
            zoom=key==EKeys::LeftMouseButton ? "左クリック" : key==EKeys::RightMouseButton ? "右クリック" : controls->Label(EPlayAction::Zoom);
        }
        text(514,187,13,zoom,Ink::Muted);
        box({300,216,680,1},Ink::Grid);
        text(300,240,20,"マウス感度",Ink::Paper);
        char label[64];std::snprintf(label,sizeof(label),"%d%%",prefs.percent);
        panelBox({888,232,92,32},SurfaceKind::Recessed,Ink::Mint,6.f);
        centered({888,232,92,32},label,21,Ink::Mint);
        button(slower,"−","",prefs.percent==prefs.minimum ? Style::Disabled : Style::Normal);
        button(faster,"+","",prefs.percent==prefs.maximum ? Style::Disabled : Style::Normal);
        const float fraction=float(prefs.percent-prefs.minimum)/(prefs.maximum-prefs.minimum);
        const float middle=sensitivityTrack.y+sensitivityTrack.h*.5f,thumb=sensitivityTrack.x+fraction*sensitivityTrack.w;
        meter({sensitivityTrack.x,middle-4,sensitivityTrack.w,8},fraction,Ink::Mint,1);
        const bool thumbHot=sensitivityTrack.contains(mouseX,mouseY) || prefs.dragging;
        panelBox({thumb-8,middle-13,16,26},thumbHot ? SurfaceKind::PrimaryHot : SurfaceKind::Primary,Ink::Mint,5.f);
        box({thumb-2,middle-6,4,12},Ink::Background);
        text(570,324,12,"25%",Ink::Muted);text(937,324,12,"300%",Ink::Muted);
        button(resetSensitivity,"感度を標準（100%）に戻す","R",prefs.percent==prefs.standard ? Style::Disabled : Style::Quiet);
        box({300,408,680,1},Ink::Grid);
        displayControls(display);
        action(openBindings,Glyph::Keyboard,"キー割り当て","K");
        action(openGraphics,Glyph::Monitor,"グラフィック","G");
        action(closeSettings,Glyph::Back,"戻る","Esc",Style::Primary);
        if(prefs.saveFailed || display.saveFailed) {
            symbol({506,30,19,19},Glyph::Warning,Ink::Orange);text(532,30,14,"保存できませんでした",Ink::Orange);
        }
    }
    void bindings(const FMapwarBindings& keys) const {
        panelBox({188,30,904,660},SurfaceKind::Modal,Ink::Mint,10.f);
        symbol({228,54,32,32},Glyph::Keyboard,Ink::Mint);
        text(272,53,30,"キー割り当て",Ink::Paper);
        box({228,108,3,18},Ink::Mint); text(240,105,16,"移動・視点",Ink::Mint);
        box({657,108,3,18},Ink::Mint); text(669,105,16,"攻撃・武器",Ink::Mint);
        box({228,136,395,1},Ink::Grid);box({657,136,395,1},Ink::Grid);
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
            const bool hot=r.contains(mouseX,mouseY);
            panelBox(r,active ? SurfaceKind::CardActive : hot ? SurfaceKind::CardHot : SurfaceKind::Card,Ink::Mint,5.f);
            controlPicture({r.x+8,r.y+5,24,20},command,active || hot ? Ink::Mint : Ink::Muted);
            text(r.x+42,r.y+6,16,keys.ActionName(command),Ink::Paper);
            const Rect value{r.x+239,r.y+3,148,24};
            panelBox(value,listen ? SurfaceKind::Primary : SurfaceKind::Keycap,Ink::Mint,4.f);
            if(listen) {
                symbol({value.x+7,value.y+3,18,18},Glyph::Keyboard,Ink::Background);
                text(value.x+34,value.y+3,14,"キーを押す",Ink::Background);
            } else text(value.x+10,value.y+3,14,keyName(command),keys.Key(command).IsValid() ? Ink::Mint : Ink::Muted);
        }
        using Feedback=FMapwarBindings::Feedback;
        if(keys.Result!=Feedback::None && !keys.Notice.empty()) {
            const bool failed=keys.Result==Feedback::Failed;
            panelBox({228,548,824,36},SurfaceKind::Toast,failed ? Ink::Orange : Ink::Mint,6.f);
            symbol({242,555,22,22},failed ? Glyph::Warning : keys.Result==Feedback::Swapped ? Glyph::Swap : Glyph::Check,failed ? Ink::Orange : Ink::Mint);
            text(274,557,15,keys.Notice.c_str(),failed ? Ink::Orange : Ink::Paper);
        } else {
            panelBox({228,548,824,36},SurfaceKind::Recessed,Ink::Mint,6.f);
            text(242,557,14,keys.Listening ? "使いたいキーを押してください。Escで中止。" : "変更する操作をクリックし、使いたいキーを押してください。",Ink::Muted);
            if(keys.Listening) symbol({1016,554,23,23},Glyph::Waiting,Ink::Mint);
        }
        button(resetBindings,"標準に戻す","R",Style::Quiet);
        action(clearBinding,Glyph::Trash,"割り当て解除","Del",Style::Quiet);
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
