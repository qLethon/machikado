#include "MapwarGame.h"

namespace {
using namespace menu;
struct QualityRow {
    const char* name;
    const char* detail;
    Glyph icon;
    const char* low;
    const char* high;
};
constexpr QualityRow rows[]={
    {"間接照明","光の回り込み",Glyph::Sun,"オフ","Lumen"},
    {"反射","水面やガラスの映り込み",Glyph::View,"画面内のみ","Lumen"},
    {"雲の影","地面に映る影の精細さ",Glyph::Terrain,"軽量","高精細"},
    {"アンチエイリアス","輪郭補正の履歴解像度",Glyph::Photo,"100%","200%"}
};
static_assert(UE_ARRAY_COUNT(rows)==int(GraphicsOption::Count));

void rowLabel(const Canvas& ui,int index,float y,bool focused,Glyph glyph,const char* name,const char* detail) {
    const Ink ink=focused ? Ink::Pink : Ink::SubInk;
    if (focused) ui.symbol({238,y+16,16,18},Glyph::ChevronRight,Ink::Pink);
    ui.symbol({262,y+10,32,32},glyph,ink);
    ui.text(308,y+2,20,name,Ink::Background);
    ui.text(309,y+34,14,detail,Ink::SubInk);
    const char shortcut[]{char('1'+index),0};
    ui.keyPicture({480,y+15,22,23},shortcut);
}

void drawQuality(const Canvas& ui,const MouseSettings& prefs,const DisplaySettings& display) {
    for (int i=0;i<int(GraphicsOption::Count);++i) {
        const auto option=GraphicsOption(i);
        const auto& row=rows[i];
        const auto first=graphicsButton(option,GraphicsQuality::Auto);
        rowLabel(ui,i,first.y,prefs.graphicsRow==i,row.icon,row.name,row.detail);
        const bool locked=display.graphicsOverridden(option);
        const auto requested=display.graphics[i];
        const FString value=display.graphicsValue(option);
        const bool lumenRequested=requested==GraphicsQuality::High &&
            (option==GraphicsOption::IndirectLight || option==GraphicsOption::Reflections);
        const bool fallback=(lumenRequested && value!=TEXT("Lumen")) ||
            (option==GraphicsOption::AntiAliasing && requested!=GraphicsQuality::Auto && !value.EndsWith(TEXT("%")));
        for (auto quality : {GraphicsQuality::Auto,GraphicsQuality::Low,GraphicsQuality::High}) {
            const menu::Rect r=graphicsButton(option,quality);
            const bool selected=display.graphics[i]==quality && !locked;
            const bool hot=!locked && r.contains(ui.mouseX,ui.mouseY);
            ui.panelBox(r,selected ? SurfaceKind::Primary : locked ? SurfaceKind::Disabled : hot ? SurfaceKind::CardHot : SurfaceKind::Card,
                        selected ? Ink::Background : Ink::Pink,11.f);
            const Ink fg=locked ? Ink::SubInk : Ink::Background;
            const char* label=quality==GraphicsQuality::Auto ? "自動" : quality==GraphicsQuality::Low ? row.low : row.high;
            if (quality==GraphicsQuality::Auto) ui.symbol({r.x+13,r.y+7,18,18},Glyph::Settings,fg);
            else {
                const int bars=quality==GraphicsQuality::Low ? 1 : 3;
                for (int bar=0;bar<bars;++bar) {
                    const float height=7.f+4.f*bar;
                    ui.box({r.x+14.f+8.f*bar,r.y+23-height,5,height},fg);
                }
            }
            if (selected && (quality==GraphicsQuality::Auto || fallback)) {
                ui.text(r.x+38,r.y+7,15,label,fg);
                const FString caption=fallback ? TEXT("現在：")+value : value;
                ui.text(r.x+13,r.y+30,13,TCHAR_TO_UTF8(*caption),Ink::SubInk);
            } else ui.text(r.x+13,r.y+29,16,label,fg);
            if (selected) ui.symbol({r.x+r.w-31,r.y+8,19,19},Glyph::Check,fg);
        }
        if (locked) {
            ui.symbol({509,first.y+61,16,16},Glyph::Lock,Ink::SubInk);
            ui.text(532,first.y+61,13,"外部設定",Ink::SubInk);
            ui.text(605,first.y+61,13,TCHAR_TO_UTF8(*value),Ink::Background);
        }
        ui.box({260,first.y+85,760,2},Ink::Rule);
    }
}

void drawScreen(const Canvas& ui,const MouseSettings& prefs,const DisplaySettings& display) {
    rowLabel(ui,0,smallerResolution.y,prefs.graphicsRow==0,Glyph::Monitor,"画面解像度","ゲーム画面の幅 × 高さ");
    const auto resolutionStyle=display.resolutionChoices.Num()>1 ? Style::Normal : Style::Disabled;
    ui.action(smallerResolution,Glyph::ChevronLeft,"","",resolutionStyle);
    ui.action(largerResolution,Glyph::ChevronRight,"","",resolutionStyle);
    const auto size=display.displayResolution();
    char resolution[64];
    std::snprintf(resolution,sizeof(resolution),"%d × %d",size.X,size.Y);
    ui.panelBox({572,192,350,48},SurfaceKind::Recessed,Ink::Background,11.f);
    ui.centered({572,192,350,display.desktopResolution() ? 31.f : 48.f},resolution,22,Ink::Background);
    if (display.desktopResolution()) ui.centered({572,222,350,16},"デスクトップに合わせる",12,Ink::Pink);
    ui.box({260,274,760,2},Ink::Rule);
    rowLabel(ui,1,vsyncButton(false).y,prefs.graphicsRow==1,Glyph::Swap,"垂直同期","画面の更新に同期");
    const bool vsync=display.vsyncEnabled();
    for (bool enabled : {false,true}) {
        const auto r=vsyncButton(enabled);
        const bool selected=vsync==enabled;
        ui.action(r,enabled ? Glyph::Link : Glyph::Pause,enabled ? "オン" : "オフ","",selected ? Style::Primary : Style::Normal);
        if (selected) ui.symbol({r.x+r.w-33,r.y+14,20,20},Glyph::Check,Ink::Background);
    }
    ui.box({260,395,760,2},Ink::Rule);
    ui.displayControls(display);
    constexpr float focusY[]{424,483,594};
    constexpr Glyph pictures[]{Glyph::Blur,Glyph::Timer,Glyph::Monitor};
    for (int i=0;i<3;++i) {
        const bool focused=prefs.graphicsRow==i+2;
        const float y=focusY[i];
        if (focused) ui.symbol({238,y+15,16,18},Glyph::ChevronRight,Ink::Pink);
        ui.symbol({262,y+8,30,30},pictures[i],focused ? Ink::Pink : Ink::SubInk);
        const char shortcut[]{char('3'+i),0};
        ui.keyPicture({480,y+13,22,23},shortcut);
    }
}
}

void menu::Canvas::graphics(const MouseSettings& prefs,const DisplaySettings& display) const {
    panelBox({215,24,850,673},SurfaceKind::Modal,Ink::Background,18.f);
    tag({260,12,116,24},"GRAPHICS!",Ink::Seafoam,Ink::Background);
    panelBox({260,44,244,44},SurfaceKind::Primary,Ink::Background,11.f);
    symbol({272,52,28,28},Glyph::Monitor,Ink::Background);
    text(308,48,24,"グラフィック",Ink::Background);
    if (display.saveFailed) {
        symbol({800,57,22,22},Glyph::Warning,Ink::Orange);
        text(830,56,15,"保存できませんでした",Ink::Orange);
    }
    for (bool screen : {false,true}) {
        const auto r=graphicsTab(screen);
        const bool active=prefs.graphicsScreen==screen;
        action(r,screen ? Glyph::Monitor : Glyph::Photo,screen ? "画面" : "描画品質",active ? "" : "Tab",
               active ? Style::Primary : Style::Normal);
        if (active) symbol({r.x+r.w-37,r.y+13,21,20},Glyph::Check,Ink::Background);
    }
    if (prefs.graphicsScreen) drawScreen(*this,prefs,display);
    else drawQuality(*this,prefs,display);
    symbol({260,657,20,20},Glyph::Keyboard,Ink::SubInk);
    text(292,655,15,"↑ ↓  項目を選択       ← →  値を変更",Ink::SubInk);
    action(backGraphics,Glyph::Back,"戻る","Esc",Style::Primary);
}

bool AMapwarController::GraphicsMenuInput(float X,float Y,bool Click) {
    using namespace menu;
    auto& prefs=MouseSettings;
    if (!prefs.opened || Bindings.Open) return false;
    const auto pressed=[this](const FKey& key) {return WasInputKeyJustPressed(key);};
    const auto hit=[=](menu::Rect r) {return Click && r.contains(X,Y);};
    if (!prefs.graphicsOpen) {
        if (!pressed(EKeys::G) && !hit(openGraphics)) return false;
        prefs.graphicsOpen=true;
        prefs.graphicsScreen=false;
        prefs.graphicsRow=0;
        prefs.dragging=false;
        return true;
    }
    if (pressed(EKeys::Escape) || hit(backGraphics)) {
        prefs.graphicsOpen=false;
        return true;
    }
    if (pressed(EKeys::Tab) || hit(graphicsTab(!prefs.graphicsScreen))) {
        prefs.graphicsScreen=!prefs.graphicsScreen;
        prefs.graphicsRow=0;
        if (prefs.graphicsScreen) DisplaySettings.refreshResolutions();
        return true;
    }
    const int rowCount=prefs.graphicsScreen ? 5 : int(GraphicsOption::Count);
    const int vertical=int(pressed(EKeys::Down))-int(pressed(EKeys::Up));
    prefs.graphicsRow=FMath::Clamp(prefs.graphicsRow+vertical,0,rowCount-1);
    const FKey shortcuts[]{EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four,EKeys::Five};
    for (int i=0;i<rowCount;++i) if (pressed(shortcuts[i])) prefs.graphicsRow=i;
    const int horizontal=int(pressed(EKeys::Right))-int(pressed(EKeys::Left));
    if (prefs.graphicsScreen) {
        const bool blurKey=pressed(EKeys::B), limitKey=pressed(EKeys::F), fpsKey=pressed(EKeys::V);
        if (hit(smallerResolution) || hit(largerResolution)) {
            prefs.graphicsRow=0;
            DisplaySettings.stepResolution(hit(smallerResolution) ? -1 : 1);
        } else if (hit(vsyncButton(false)) || hit(vsyncButton(true))) {
            prefs.graphicsRow=1;
            DisplaySettings.setVsync(hit(vsyncButton(true)));
        } else if (horizontal) {
            const bool enabled=horizontal>0;
            switch (prefs.graphicsRow) {
            case 0: DisplaySettings.stepResolution(horizontal); break;
            case 1: DisplaySettings.setVsync(enabled); break;
            case 2: if (enabled!=DisplaySettings.motionBlur) DisplaySettings.input(X,Y,false,true,false,false); break;
            case 3: DisplaySettings.stepFrameLimit(horizontal); break;
            case 4: if (enabled!=DisplaySettings.showFps) DisplaySettings.input(X,Y,false,false,false,true); break;
            }
        } else if (DisplaySettings.input(X,Y,Click,blurKey,limitKey,fpsKey)) {
            prefs.graphicsRow=blurKey || hit(blurToggle) ? 2 : fpsKey || hit(fpsToggle) ? 4 : 3;
        }
        return true;
    }
    if (Click) for (int i=0;i<rowCount;++i) {
        const auto option=GraphicsOption(i);
        for (auto quality : {GraphicsQuality::Auto,GraphicsQuality::Low,GraphicsQuality::High}) {
            if (!hit(graphicsButton(option,quality))) continue;
            prefs.graphicsRow=i;
            if (!DisplaySettings.graphicsOverridden(option)) DisplaySettings.setGraphics(option,quality);
            return true;
        }
    }
    const auto option=GraphicsOption(prefs.graphicsRow);
    if (horizontal && !DisplaySettings.graphicsOverridden(option)) {
        const int quality=int(DisplaySettings.graphics[prefs.graphicsRow])+horizontal;
        DisplaySettings.setGraphics(option,GraphicsQuality(FMath::Clamp(quality,0,int(GraphicsQuality::High))));
    }
    return true;
}
