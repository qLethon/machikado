#include "MapwarGame.h"
#include "NoxVoiceUI.h"

void AMapwarHUD::DrawNoxVoice(AMapwarController* pc,const menu::Canvas& ui) {
    using namespace menu;
    if (pc->Room.LocalCharacter()!=2 || pc->Game.screen!=district::Screen::Play) return;
    const double now=FPlatformTime::Seconds();
    const auto hint=noxvoice::voiceHint;
    ui.panelBox(hint,SurfaceKind::HudGlass,Ink::Mint,7.f);
    ui.symbol({hint.x+9,hint.y+8,26,26},Glyph::Sound,Ink::Mint);
    ui.badge({hint.x+44,hint.y+9,38,24},pc->Bindings.Label(EPlayAction::Voice),false);
    ui.text(hint.x+90,hint.y+12,14,"呼びかけ",Ink::Paper);
    if (now<pc->NoxVoiceNoticeUntil) {
        Glyph state=pc->NoxVoiceNotice==1 ? Glyph::Waiting : pc->NoxVoiceNotice==3 ? Glyph::Close :
                    pc->NoxVoiceNotice==4 ? Glyph::Check : Glyph::Sound;
        ui.symbol({hint.x+165,hint.y+11,21,21},state,pc->NoxVoiceNotice==3 ? Ink::Orange : Ink::Mint);
        if (pc->NoxVoiceNotice==2) {
            for (int i=0;i<3;++i) {
                const float h=3.f+7.f*float(.5+.5*std::sin(now*13.+i*1.9));
                ui.box({hint.x+143+i*5,hint.y+27-h*.5f,2,h},Ink::Mint);
            }
        }
    }
    if (!pc->NoxVoiceOpen) return;
    ui.box({0,0,1280,720},Ink::Glass);
    ui.panelBox({220,112,840,470},SurfaceKind::Modal,Ink::Mint,10.f);
    ui.box({240,126,60,55},Ink::Grid);
    ui.characterArt({241,127,58,53},2);
    ui.symbol({313,131,32,32},Glyph::Sound,Ink::Mint);
    ui.text(355,131,24,"ノクスの呼びかけ",Ink::Paper);
    ui.button(noxvoice::closeVoice,"","",Style::Quiet);
    ui.symbol({998,138,20,20},Glyph::Close,Ink::Paper);
    for (int i=0;i<int(noxvoice::callouts.size());++i) {
        const auto rect=noxvoice::calloutRect(i);
        const auto& callout=noxvoice::callouts[i];
        const bool selected=i==pc->NoxVoiceSelection;
        const bool ready=pc->NoxVoiceGate.ready(pc->Room.LocalId>=0 ? pc->Room.LocalId : 0,callout.cue,now) && pc->NoxVoicePending<0;
        const bool hot=rect.contains(ui.mouseX,ui.mouseY);
        ui.panelBox(rect,selected ? SurfaceKind::CardActive : hot ? SurfaceKind::CardHot : SurfaceKind::Card,Ink::Mint,7.f);
        ui.symbol({rect.x+14,rect.y+12,34,34},callout.icon,ready ? Ink::Mint : Ink::Muted);
        ui.text(rect.x+14,rect.y+63,16,callout.label,ready ? Ink::Paper : Ink::Muted);
        ui.symbol({rect.x+149,rect.y+17,22,22},selected ? Glyph::Pointer : ready ? Glyph::Play : Glyph::Waiting,
                  ready ? Ink::Paper : Ink::Muted);
        if (selected) ui.box({rect.x,rect.y+6,4,rect.h-12},Ink::Mint);
    }
    ui.symbol({245,536,27,27},Glyph::Keyboard,Ink::Muted);
    ui.symbol({282,540,18,18},Glyph::ChevronLeft,Ink::Paper);
    ui.symbol({309,540,18,18},Glyph::ChevronRight,Ink::Paper);
    ui.symbol({339,540,18,18},Glyph::ArrowUp,Ink::Paper);
    ui.symbol({366,540,18,18},Glyph::ArrowDown,Ink::Paper);
    ui.text(410,539,15,"Enter",Ink::Paper);
    ui.symbol({465,538,23,23},Glyph::Play,Ink::Mint);
    if (pc->NoxVoiceNotice==3 && now<pc->NoxVoiceNoticeUntil) {
        ui.symbol({655,538,23,23},Glyph::Waiting,Ink::Orange);
        ui.text(689,539,14,"声が終わってから、もう一度",Ink::Muted);
    }
}
