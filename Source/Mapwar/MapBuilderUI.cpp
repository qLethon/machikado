#include "MapBuilder.h"
#include "MapBuilderLayout.h"
#include "MapBuilderSave.h"
#include "MapwarGame.h"
#include "Camera/CameraActor.h"
#include "Engine/Font.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Layout/SScaleBox.h"

namespace mapbuilder::editor {
namespace {
using Event=menufeedback::Event;
using menu::Canvas;
using menu::Glyph;
using menu::Ink;
using menu::Rect;
using menu::Style;
const Glyph roleGlyphs[]={Glyph::Terrain,Glyph::Shield,Glyph::Building};
const char* const roleNames[]={"地形","遮蔽","建物"};
const char* const symmetryNames[]={"なし","反転X","反転Y","点対称"};

int Nav(const APlayerController& pc,FKey negative,FKey positive,FKey padNegative,FKey padPositive) {
    return int(pc.WasInputKeyJustPressed(positive) || pc.WasInputKeyJustPressed(padPositive))-
        int(pc.WasInputKeyJustPressed(negative) || pc.WasInputKeyJustPressed(padNegative));
}
bool Confirm(const APlayerController& pc) {
    return pc.WasInputKeyJustPressed(EKeys::Enter) || pc.WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Bottom);
}
bool Back(const APlayerController& pc) {
    return pc.WasInputKeyJustPressed(EKeys::Escape) || pc.WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Right);
}
bool Shift(const APlayerController& pc) {
    return pc.IsInputKeyDown(EKeys::LeftShift) || pc.IsInputKeyDown(EKeys::RightShift);
}
bool Ctrl(const APlayerController& pc) {
    return pc.IsInputKeyDown(EKeys::LeftControl) || pc.IsInputKeyDown(EKeys::RightControl);
}
int LastPage(int count,int perPage) { return count ? (count-1)/perPage : 0; }
FVector OverlayWorld(Point p) { return {100.*p.x,-100.*p.y,100.*p.z}; }
Glyph MarkGlyph(Kind kind) {
    return kind==Kind::Pad ? Glyph::Jump : kind==Kind::Blue ? Glyph::Shield : Glyph::Flag;
}
Ink MarkInk(Kind kind) {
    return kind==Kind::Pad ? Ink::Mint : kind==Kind::Blue ? Ink::BlueTeam : Ink::RedTeam;
}
class SBuilderNameBox final : public SEditableTextBox {
public:
    void Construct(const FArguments& args) {
        SEditableTextBox::Construct(args);
        if (FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"))) {
            EditableText->SetColorAndOpacity(FLinearColor::Transparent);
            EditableText->SetHintTextOpacity(0.f);
        }
    }
    FSimpleDelegate Cancel;
    FReply OnPreviewKeyDown(const FGeometry& geometry,const FKeyEvent& event) override {
        if (event.GetKey()==EKeys::Escape) { Cancel.ExecuteIfBound(); return FReply::Handled(); }
        return SEditableTextBox::OnPreviewKeyDown(geometry,event);
    }
};
}

void FMapwarBuilder::Tell(AMapwarController& pc,Event event,Status status) {
    Notice=status;
    pc.MenuFeedback.report(event);
}
void FMapwarBuilder::LoadThumbs() {
    using namespace builderui;
    if (Screen==Page::Stages) {
        const int start=CatalogFocus/catalogCount*catalogCount;
        for (int i=start;i<FMath::Min(start+catalogCount,Stages.Num());++i) {
            auto& stage=Stages[i];
            if (!stage.thumb.Get())
                stage.thumb.Reset(FImageUtils::ImportFileAsTexture2D(
                    FPaths::ProjectContentDir()/TEXT("District/Stages")/stage.id/TEXT("selector.png")));
        }
    } else if (Screen==Page::Editing && Cursor) {
        const int start=PalettePage*paletteCount;
        for (int i=start;i<FMath::Min(start+paletteCount,Palette.Num());++i) {
            auto& prop=Props[Palette[i]];
            if (!prop.thumbTried) {
                prop.thumb.Reset(FImageUtils::ImportFileAsTexture2D(
                    FPaths::ProjectContentDir()/TEXT("District/Props")/prop.id/TEXT("icon.png")));
                prop.thumbTried=prop.thumb.IsValid();
            }
        }
    }
}
void FMapwarBuilder::RefreshPalette() {
    const auto* selected=SelectedItem();
    const auto* base=Replacing && selected && selected->kind==Kind::Prop ? FindProp(selected->prop) : nullptr;
    Replacing=base!=nullptr;
    Palette.Reset();
    for (int i=0;i<Props.Num();++i) {
        const auto& prop=Props[i];
        if (base ? (base!=&prop && similarSize(base->size,prop.size)) : prop.role==Role)
            Palette.Add(i);
    }
    PalettePage=FMath::Clamp(PalettePage,0,LastPage(Palette.Num(),builderui::paletteCount));
    PaletteFocus=FMath::Clamp(PaletteFocus,PalettePage*builderui::paletteCount,
        FMath::Max(PalettePage*builderui::paletteCount,FMath::Min(Palette.Num()-1,(PalettePage+1)*builderui::paletteCount-1)));
    LoadThumbs();
}
void FMapwarBuilder::SelectTool(AMapwarController& pc,Tool tool) {
    const auto* item=SelectedItem();
    if (tool==Tool::Grab && !item) return;
    ResetTool();
    Active=tool;
    if (tool==Tool::Grab) Yaw=item->yaw;
    if (tool!=Tool::Grab && tool!=Tool::Pick) Selected=0;
    RefreshPalette();
    Tell(pc,Event::Select);
}
void FMapwarBuilder::ChooseProp(AMapwarController& pc,int index) {
    if (!Props.IsValidIndex(index)) return;
    auto& next=Props[index];
    if (Replacing) {
        const auto* prev=SelectedItem();
        if (!prev) return;
        const auto* base=FindProp(prev->prop);
        Item item=*prev;
        if (!base || !replaceProp(item,TCHAR_TO_UTF8(*next.id),base->size,next.size)) return;
        const TOptional<Item> mate=item.mate ? TOptional<Item>(mirrorItem(item,item.pairMode)) : TOptional<Item>();
        if (!FitsWorld(pc.Game.worldExtent(),item) || (mate && !FitsWorld(pc.Game.worldExtent(),*mate)) || !PrepareProp(next)) {
            Tell(pc,Event::Rejected,Status::DataError); return;
        }
        EditSelection(pc,item,mate);
        Replacing=false; PalettePage=PaletteFocus=0;
        RefreshPalette();
        return;
    }
    if (!PrepareProp(next)) { Tell(pc,Event::Rejected,Status::DataError); return; }
    const float rotation=Active==Tool::Prop ? Yaw : 0.f;
    ResetTool(); Selected=0;
    PaletteAsset=index; Yaw=rotation;
    Active=Tool::Prop;
    Tell(pc,Event::Select);
}
void FMapwarBuilder::OpenSave(AMapwarController& pc) {
    auto* viewport=pc.GetWorld()->GetGameViewport();
    if (!viewport || !pc.RoomFont || !FSlateApplication::IsInitialized()) {
        Tell(pc,Event::Rejected,Status::WriteError); return;
    }
    using namespace builderui;
    auto font=pc.RoomFont->GetLegacySlateFontInfo();
    font.Size=20;
    TSharedPtr<SBuilderNameBox> entry;
    NameLayer=SNew(SScaleBox).Stretch(EStretch::ScaleToFit).Visibility(EVisibility::SelfHitTestInvisible)
        .HAlign(HAlign_Center).VAlign(VAlign_Center)[
        SNew(SBox).WidthOverride(1280).HeightOverride(720).Visibility(EVisibility::SelfHitTestInvisible)[
        SNew(SConstraintCanvas).Visibility(EVisibility::SelfHitTestInvisible)
        +SConstraintCanvas::Slot().Alignment(FVector2D::ZeroVector)
            .Offset(FMargin(inputName.x,inputName.y,inputName.w,inputName.h))[
            SAssignNew(entry,SBuilderNameBox).Font(font).Text(FText::FromString(SaveName))
            .HintText(FText::FromString(TEXT("マップ名"))).SelectAllTextWhenFocused(true)
            .OnTextCommitted_Lambda([this](const FText&,ETextCommit::Type why) {
                if (why==ETextCommit::OnEnter) SaveRequested=true;
            })
        ]]];
    entry->Cancel=FSimpleDelegate::CreateLambda([this]{CancelRequested=true;});
    NameBox=entry;
    Modal=Dialog::Save; Notice=Status::None;
    pc.SwitchInput();
    viewport->AddViewportWidgetContent(NameLayer.ToSharedRef(),20);
    FSlateApplication::Get().SetKeyboardFocus(NameBox);
    Tell(pc,Event::Select);
}
void FMapwarBuilder::CloseSave(AMapwarController& pc) {
    if (NameLayer) {
        if (auto* world=pc.GetWorld())
            if (auto* viewport=world->GetGameViewport()) viewport->RemoveViewportWidgetContent(NameLayer.ToSharedRef());
        NameLayer.Reset(); NameBox.Reset();
        if (FSlateApplication::IsInitialized()) FSlateApplication::Get().SetUserFocusToGameViewport(0);
    }
    SaveRequested=CancelRequested=false;
}
void FMapwarBuilder::ConfirmSave(AMapwarController& pc,bool overwrite) {
    const FString name=overwrite ? OverwriteName : NameBox ? NameBox->GetText().ToString() : FString();
    if (!validSaveName(name)) { Tell(pc,Event::Rejected,Status::WriteError); return; }
    if (!overwrite && !name.Equals(SaveName,ESearchCase::IgnoreCase) &&
        FPaths::FileExists(FPaths::ProjectSavedDir()/TEXT("MapBuilder")/(name+TEXT(".json")))) {
        OverwriteName=name;
        CloseSave(pc);
        Modal=Dialog::Overwrite;
        Tell(pc,Event::Select);
        return;
    }
    if (!writeSave(name,Map.doc)) { Tell(pc,Event::Rejected,Status::WriteError); return; }
    Dirty=false; SaveName=name; OverwriteName.Reset();
    CloseSave(pc); Modal=Dialog::None; pc.SwitchInput();
    Tell(pc,Event::Saved);
}
bool FMapwarBuilder::UpdateModal(AMapwarController& pc,float x,float y,bool click) {
    using namespace builderui;
    if (Modal==Dialog::None) return false;
    if (CancelRequested || Back(pc) || (click && cancel.contains(x,y))) {
        CloseSave(pc); Modal=Dialog::None; pc.SwitchInput(); Tell(pc,Event::Back);
        return true;
    }
    if ((click && accept.contains(x,y)) || SaveRequested || Confirm(pc)) {
        SaveRequested=false;
        if (Modal==Dialog::Leave) EndSession(pc);
        else ConfirmSave(pc,Modal==Dialog::Overwrite);
    }
    return true;
}
bool FMapwarBuilder::CatalogInput(AMapwarController& pc,float x,float y,bool click) {
    using namespace builderui;
    const bool saved=Screen==Page::Saves;
    if (LaunchFrame) {
        if (GFrameCounter<=LaunchFrame) return true;
        LaunchFrame=0;
        Document doc;
        int index=INDEX_NONE;
        if (saved) {
            if (readSave(PendingName,doc)) {
                const FString id=UTF8_TO_TCHAR(doc.stage.c_str());
                index=Stages.IndexOfByPredicate([&](const Stage& stage){return stage.id==id;});
            }
        } else if (PendingStage && Stages.IsValidIndex(*PendingStage)) {
            index=*PendingStage;
            doc.stage=TCHAR_TO_UTF8(*Stages[index].id);
        }
        if (!Start(pc,index,std::move(doc),saved ? PendingName : FString()))
            Tell(pc,Event::Rejected,saved ? Status::ReadError : Status::StageError);
        PendingStage.Reset(); PendingName.Reset();
        return true;
    }
    auto hit=[&](Rect r){return click && r.contains(x,y);};
    if (Back(pc) || hit(back)) {
        if (saved) { Screen=Page::Stages; CatalogFocus=0; LoadThumbs(); Tell(pc,Event::Back); }
        else EndSession(pc);
        return true;
    }
    if (hit(catalogToggle) || pc.WasInputKeyJustPressed(EKeys::L) || pc.WasInputKeyJustPressed(EKeys::Gamepad_LeftShoulder)) {
        Screen=saved ? Page::Stages : Page::Saves; CatalogFocus=0;
        if (!saved) ListSaves();
        LoadThumbs(); Tell(pc,Event::Select);
        return true;
    }
    const int count=saved ? Saves.Num() : Stages.Num();
    if (!count) return true;
    const int page=CatalogFocus/catalogCount;
    int offset=Nav(pc,EKeys::Left,EKeys::Right,EKeys::Gamepad_DPad_Left,EKeys::Gamepad_DPad_Right)+
        catalogCols*Nav(pc,EKeys::Up,EKeys::Down,EKeys::Gamepad_DPad_Up,EKeys::Gamepad_DPad_Down);
    int pages=int(hit(next) || pc.WasInputKeyJustPressed(EKeys::PageDown))-
        int(hit(previous) || pc.WasInputKeyJustPressed(EKeys::PageUp));
    bool boot=hit(open) || Confirm(pc);
    const int old=CatalogFocus;
    if (pages) CatalogFocus=catalogCount*FMath::Clamp(page+pages,0,LastPage(count,catalogCount));
    else if (offset) CatalogFocus=FMath::Clamp(CatalogFocus+offset,0,count-1);
    else if (click) for (int i=0;i<catalogCount && page*catalogCount+i<count;++i)
        if (hit(card(i))) { CatalogFocus=page*catalogCount+i; boot=true; break; }
    if (CatalogFocus!=old) { LoadThumbs(); Tell(pc,Event::Select); }
    if (boot) {
        if (saved) PendingName=Saves[CatalogFocus];
        else PendingStage=CatalogFocus;
        LaunchFrame=GFrameCounter+1; Tell(pc,Event::Select);
    }
    return true;
}
bool FMapwarBuilder::EditingInput(AMapwarController& pc,float x,float y,bool click) {
    using namespace builderui;
    auto hit=[&](Rect r){return Cursor && click && r.contains(x,y);};
    auto press=[&](FKey key){return pc.WasInputKeyJustPressed(key);};
    const bool ctrl=Ctrl(pc);
    if (pc.Bindings.Pressed(pc,EPlayAction::BuilderCursor) || hit(mode) ||
        (!Cursor && Back(pc))) {
        Cursor=!Cursor;
        Ghost={}; pc.SwitchInput(); LoadThumbs(); Tell(pc,Event::Select);
        return true;
    }
    if (Cursor && hit(builderui::exit)) {
        if (Dirty) { Modal=Dialog::Leave; pc.SwitchInput(); Tell(pc,Event::Select); }
        else EndSession(pc);
        return true;
    }
    if (press(EKeys::RightMouseButton) || (Cursor && Back(pc))) {
        ResetTool(); Selected=0;
        RefreshPalette(); Tell(pc,Event::Back); return true;
    }
    if (hit(save) || (ctrl && press(EKeys::S))) { OpenSave(pc); return true; }
    if (hit(undo) || (ctrl && press(EKeys::Z) && !Shift(pc))) {
        if (Map.canUndo()) { ResetTool(); ApplyEdit(pc,Map.undo(),false); RefreshPalette(); }
        return true;
    }
    if (hit(redo) || (ctrl && (press(EKeys::Y) || (Shift(pc) && press(EKeys::Z))))) {
        if (Map.canRedo()) { ResetTool(); ApplyEdit(pc,Map.redo(),true); RefreshPalette(); }
        return true;
    }
    if (hit(trash) || press(EKeys::Delete)) {
        if (SelectedItem()) { ResetTool(); EditSelection(pc,{}); RefreshPalette(); }
        return true;
    }
    if (hit(pick) || press(EKeys::Zero)) { SelectTool(pc,Tool::Pick); return true; }
    if (hit(red) || press(EKeys::Four)) { SelectTool(pc,Tool::Red); return true; }
    if (hit(blue) || press(EKeys::Five)) { SelectTool(pc,Tool::Blue); return true; }
    if (hit(pad) || press(EKeys::Six)) { SelectTool(pc,Tool::Pad); return true; }
    if (hit(grab) || press(EKeys::Seven)) { SelectTool(pc,Tool::Grab); return true; }
    if (hit(replace) || (Cursor && press(EKeys::Eight))) {
        if (const auto* item=SelectedItem();item && item->kind==Kind::Prop) {
            Active=Tool::Pick; Replacing=!Replacing;
            PalettePage=PaletteFocus=0; RefreshPalette(); Tell(pc,Event::Select);
        }
        return true;
    }
    for (int i=0;i<4;++i) if (hit(symmetry(i))) {
        if (Active==Tool::Landing) { PadStart.Reset(); Active=Tool::Pad; }
        ChangeSymmetry(pc,Symmetry(i)); return true;
    }
    const bool onPalette=Cursor && palettePanel.contains(x,y);
    const int wheel=int(press(EKeys::MouseScrollUp))-int(press(EKeys::MouseScrollDown));
    const int turn=int(hit(rotateRight) || press(EKeys::RightBracket))-
        int(hit(rotateLeft) || press(EKeys::LeftBracket)) + (onPalette ? 0 : wheel);
    if (turn) { Rotate(pc,district::pi/180.f*(Shift(pc) ? 1.f : 15.f)*turn); return true; }
    if (!Cursor) return false;
    for (int i=0;i<3;++i) if (hit(tab(i)) || press(i==0 ? EKeys::One : i==1 ? EKeys::Two : EKeys::Three)) {
        Role=i; Replacing=false; PalettePage=PaletteFocus=0;
        RefreshPalette(); Tell(pc,Event::Select); return true;
    }
    const int pages=int(hit(paletteNext) || press(EKeys::PageDown))-int(hit(palettePrev) || press(EKeys::PageUp)) -
        (onPalette ? wheel : 0);
    if (pages) {
        PalettePage=FMath::Clamp(PalettePage+pages,0,LastPage(Palette.Num(),paletteCount));
        PaletteFocus=PalettePage*paletteCount;
        LoadThumbs(); Tell(pc,Event::Select); return true;
    }
    const int delta=Nav(pc,EKeys::Left,EKeys::Right,EKeys::Gamepad_DPad_Left,EKeys::Gamepad_DPad_Right)+
        paletteCols*Nav(pc,EKeys::Up,EKeys::Down,EKeys::Gamepad_DPad_Up,EKeys::Gamepad_DPad_Down);
    if (delta && !Palette.IsEmpty()) {
        PaletteFocus=FMath::Clamp(PaletteFocus+delta,0,Palette.Num()-1);
        PalettePage=PaletteFocus/paletteCount;
        LoadThumbs(); Tell(pc,Event::Select); return true;
    }
    if (Confirm(pc) && Palette.IsValidIndex(PaletteFocus)) { ChooseProp(pc,Palette[PaletteFocus]); return true; }
    if (click && onPalette) {
        const int base=PalettePage*paletteCount;
        for (int i=0;i<paletteCount && Palette.IsValidIndex(base+i);++i)
            if (hit(tile(i))) { PaletteFocus=base+i; ChooseProp(pc,Palette[base+i]); break; }
    }
    return Cursor && (toolStrip.contains(x,y) || onPalette);
}
void FMapwarBuilder::Tick(AMapwarController& pc,float dt,float x,float y,bool click) {
    if (Screen!=Page::Editing) { CatalogInput(pc,x,y,click); return; }
    const bool handled=UpdateModal(pc,x,y,click) || EditingInput(pc,x,y,click);
    if (PendingExit) return;
    auto& game=pc.Game;
    auto& keys=pc.Bindings;
    using Action=EPlayAction;
    if (!ShowsCursor()) {
        float dx=0,dy=0;
        pc.GetInputMouseDelta(dx,dy);
        const float scale=pc.WeaponLookScale();
        game.look(-dx*scale,dy*scale);
    }
    const int life=game.respawns;
    const bool move=Modal==Dialog::None;
    game.update(dt,move ? keys.Down(pc,Action::Forward)-keys.Down(pc,Action::Back) : 0,
        move ? keys.Down(pc,Action::Right)-keys.Down(pc,Action::Left) : 0,
        move && keys.Down(pc,Action::Sprint),move && keys.Pressed(pc,Action::Jump),move && keys.Down(pc,Action::Crouch));
    if (life!=game.respawns) TrySpawn(pc);
    pc.UpdateShotAudio(dt);
    pc.UpdatePlayers(dt);
    pc.UpdateCamera();
    if (Modal==Dialog::None && !handled) {
        PreviewAt(pc,MakeRay(pc));
        if (click || (!Cursor && (Confirm(pc) || keys.Pressed(pc,Action::Fire)))) {
            CommitAt(pc);
            PreviewAt(pc,MakeRay(pc));
        }
    } else Ghost={};
    SyncGhosts(pc);
}

void FMapwarBuilder::Draw(AMapwarHUD& hud,const AMapwarController& pc,const Canvas& ui,float scale,float x,float y) const {
    using namespace builderui;
    if (scale<=0) return;
    auto image=[&](Rect rect,UTexture2D* texture) {
        if (!texture) return false;
        const float fit=FMath::Min(rect.w/texture->GetSizeX(),rect.h/texture->GetSizeY());
        const float w=texture->GetSizeX()*fit,h=texture->GetSizeY()*fit;
        hud.DrawTexture(texture,x+(rect.x+(rect.w-w)*.5f)*scale,y+(rect.y+(rect.h-h)*.5f)*scale,
            w*scale,h*scale,0,0,1,1,FLinearColor::White,BLEND_Translucent);
        return true;
    };
    auto edge=[&](Rect r,Ink ink,float w=2.f) {
        ui.box({r.x,r.y,r.w,w},ink); ui.box({r.x,r.y+r.h-w,r.w,w},ink);
        ui.box({r.x,r.y,w,r.h},ink); ui.box({r.x+r.w-w,r.y,w,r.h},ink);
    };
    auto current=[&](Rect r) {
        edge(r,Ink::Mint,3);
        ui.box({r.x+r.w-20,r.y+3,17,17},Ink::Mint);
        ui.symbol({r.x+r.w-19,r.y+4,15,15},Glyph::Check,Ink::Background);
    };
    auto action=[&](Rect r,Glyph glyph,const char* text,bool active=false,bool enabled=true,const char* key="") {
        ui.action(r,glyph,text,key,active ? Style::Primary : enabled ? Style::Normal : Style::Disabled);
        if (active) current(r);
    };
    auto statusText=[&]() -> const char* {
        switch (Notice) {
        case Status::StageError: return "舞台の読み込みに失敗しました";
        case Status::DataError: return "素材の読み込みに失敗しました";
        case Status::NoSurface: return "設置できる面を狙ってください";
        case Status::PairedSurface: return "対になる場所にも同じ高さの面が必要です";
        case Status::Limit: return "配置数の上限です";
        case Status::ReadError: return "保存したマップを読み込めません";
        case Status::WriteError: return "名前と保存先を確認してください";
        default: return "";
        }
    };
    auto warning=[&](Rect r) {
        if (Notice==Status::None) return;
        ui.box(r,Ink::Background); edge(r,Ink::Orange);
        ui.symbol({r.x+8,r.y+7,24,24},Glyph::Warning,Ink::Orange);
        ui.text(r.x+40,r.y+8,17,statusText(),Ink::Paper);
    };
    if (Screen!=Page::Editing) {
        hud.DrawRect(FLinearColor(.014f,.027f,.033f,1),0,0,1280*scale+2*x,720*scale+2*y);
        const bool saved=Screen==Page::Saves;
        ui.symbol({190,28,46,46},saved ? Glyph::Folder : Glyph::Building,Ink::Mint);
        ui.text(252,31,31,saved ? "保存したマップ" : "マップビルダー：舞台を選ぶ",Ink::Paper);
        action(back,Glyph::Back,"戻る",false,true,"Esc");
        action(catalogToggle,saved ? Glyph::Room : Glyph::Folder,saved ? "舞台一覧" : "保存から開く",false,true,"L");
        ui.box({28,91,1224,2},Ink::Rule);
        const int count=saved ? Saves.Num() : Stages.Num(),page=CatalogFocus/catalogCount;
        if (!count) {
            ui.symbol({590,266,100,100},saved ? Glyph::Folder : Glyph::Warning,Ink::Muted);
            ui.text(530,390,20,saved ? "保存したマップはありません" : "舞台がありません",Ink::Paper);
        }
        for (int i=0;i<catalogCount && page*catalogCount+i<count;++i) {
            const int index=page*catalogCount+i;
            const Rect r=card(i);
            ui.box(r,Ink::Panel); edge(r,r.contains(ui.mouseX,ui.mouseY) ? Ink::Seafoam : Ink::Grid);
            const Rect preview{r.x+6,r.y+6,r.w-12,183};
            if (saved || !image(preview,Stages[index].thumb.Get()))
                ui.symbol({r.x+r.w*.5f-37,r.y+60,74,74},saved ? Glyph::Folder : Glyph::Photo,Ink::Mint);
            const FString& name=saved ? Saves[index] : Stages[index].name;
            ui.text(r.x+11,r.y+197,19,TCHAR_TO_UTF8(*name.Left(22)),Ink::Paper);
            if (index==CatalogFocus) current(r);
        }
        action(previous,Glyph::ChevronLeft,"前へ",false,page>0);
        action(next,Glyph::ChevronRight,"次へ",false,page<LastPage(count,catalogCount));
        action(open,Glyph::Play,saved ? "開く" : "編集を始める",count>0,count>0,"Enter");
        ui.text(166,662,16,TCHAR_TO_UTF8(*FString::Printf(TEXT("%d / %d"),page+1,LastPage(count,catalogCount)+1)),Ink::Muted);
        warning({320,606,640,38});
        if (LaunchFrame) {
            ui.box({0,0,1280,720},Ink::Glass); ui.box(dialogPanel,Ink::Panel); edge(dialogPanel,Ink::Mint);
            const float travel=float(.5+.5*std::sin(ui.seconds*5));
            ui.symbol({606,282-travel*5,68,68},Glyph::Waiting,Ink::Mint);
            ui.text(533,378,22,"舞台を読み込み中…",Ink::Paper);
        }
        return;
    }

    const auto* camera=pc.DistrictCamera.Get();
    const FVector eye=camera ? camera->GetActorLocation() : FVector::ZeroVector;
    const FVector forward=camera ? camera->GetActorForwardVector() : FVector::ForwardVector;
    auto project=[&](Point p,FVector2D& v) {
        if (!pc.ProjectWorldLocationToScreen(OverlayWorld(p),v)) return false;
        v=(v-FVector2D(x,y))/scale;
        return v.X>=-100 && v.X<=1380 && v.Y>=-100 && v.Y<=820;
    };
    auto line=[&](Point a,Point b,const FLinearColor& color,float width=1.8f) {
        FVector u=OverlayWorld(a),v=OverlayWorld(b);
        const double d=FVector::DotProduct(u-eye,forward),e=FVector::DotProduct(v-eye,forward);
        constexpr double nearPlane=22.;
        if (d<nearPlane && e<nearPlane) return;
        if (d<nearPlane) u=FMath::Lerp(u,v,(nearPlane-d)/(e-d));
        if (e<nearPlane) v=FMath::Lerp(v,u,(nearPlane-e)/(d-e));
        FVector2D i,j;
        if (pc.ProjectWorldLocationToScreen(u,i) && pc.ProjectWorldLocationToScreen(v,j))
            hud.DrawLine(i.X,i.Y,j.X,j.Y,color,width*scale);
    };
    const FLinearColor mint(.30f,1.f,.70f,1.f),amber(1.f,.42f,.14f,1.f),blueColor(.25f,.68f,1.f,1.f),redColor(1.f,.28f,.35f,1.f);
    const auto axes=Ghost.item.IsSet() ? Ghost.item->pairMode : SelectedItem() && SelectedItem()->mate ?
        SelectedItem()->pairMode : Map.doc.symmetry;
    if (axes!=Symmetry::Off && Stages.IsValidIndex(EditingStage)) {
        for (const auto& s:Stages[EditingStage].build) {
            // Intersect each symmetry axis with the real build polygon. A
            // concave or split deck must not draw through its open segments.
            auto axis=[&](bool alongY) {
                std::vector<float> cuts;
                for (size_t i=0;i<s.polygon.size();++i) {
                    const Point a=s.polygon[i],b=s.polygon[(i+1)%s.polygon.size()];
                    const float n=alongY ? a.x : a.y,m=alongY ? b.x : b.y;
                    const float t=alongY ? a.y : a.x,k=alongY ? b.y : b.x;
                    if ((n>0)!=(m>0)) cuts.push_back(t+(k-t)*n/(n-m));
                    if (std::abs(n)<.0001f && std::abs(m)<.0001f) { cuts.push_back(t); cuts.push_back(k); }
                }
                std::sort(cuts.begin(),cuts.end());
                for (size_t i=1;i<cuts.size();++i) {
                    const float from=cuts[i-1],to=cuts[i];
                    if (!(to>from+.001f)) continue;
                    const auto p=[&](float at,float z) { return alongY ? Point{0,at,z} : Point{at,0,z}; };
                    if (!s.contains(p((from+to)*.5f,s.z))) continue;
                    for (float k=from;k<to;k+=2)
                        line(p(k,s.z+.035f),p(FMath::Min(to,k+1.15f),s.z+.035f),mint,2.f);
                }
            };
            if (axes==Symmetry::X) axis(true);
            else if (axes==Symmetry::Y) axis(false);
            else if (s.contains({0,0,s.z})) {
                const float z=s.z+.04f;
                line({-1.8f,0,z},{1.8f,0,z},mint,2.5f);
                line({0,-1.8f,z},{0,1.8f,z},mint,2.5f);
                line({-1.2f,-1.2f,z},{1.2f,1.2f,z},mint);
                line({-1.2f,1.2f,z},{1.2f,-1.2f,z},mint);
            } else {
                // Some split decks straddle the origin without covering it.
                // A small center cross still shows the rotation pivot.
                line({-.8f,0,s.z},{.8f,0,s.z},mint);
                line({0,-.8f,s.z},{0,.8f,s.z},mint);
            }
        }
    }
    auto heading=[&](const Item& item,const FLinearColor& color,float len) {
        const Point p{item.pos.x,item.pos.y,item.pos.z+.045f},d{std::cos(item.yaw),std::sin(item.yaw),0};
        const Point at=district::along(p,d,len);
        line(p,at,color,2.8f);
        const Point left{-d.y,d.x,0};
        line(at,district::along(district::along(at,d,-.28f),left,.17f),color);
        line(at,district::along(district::along(at,d,-.28f),left,-.17f),color);
    };
    auto outline=[&](const Item& item,const FLinearColor& color) {
        const auto* prop=FindProp(item.prop);
        if (!prop) return;
        const Point s=prop->size;
        const float c=std::cos(item.yaw),d=std::sin(item.yaw);
        Point corners[4];
        for (int i=0;i<4;++i) {
            const float u=i==0 || i==3 ? -.5f*s.x : .5f*s.x, v=i<2 ? -.5f*s.y : .5f*s.y;
            corners[i]={item.pos.x+c*u-d*v,item.pos.y+d*u+c*v,item.pos.z+.04f};
        }
        Point raised[4];
        for (int i=0;i<4;++i) raised[i]=district::along(corners[i],{0,0,1},s.z);
        for (int i=0;i<4;++i) {
            line(corners[i],corners[(i+1)%4],color);
            line(raised[i],raised[(i+1)%4],color);
            line(corners[i],raised[i],color);
        }
        heading(item,color,FMath::Max(.65f,s.x*.55f));
    };
    auto marker=[&](const Item& item,bool selected,bool pending) {
        const auto color=item.kind==Kind::Pad ? mint : item.kind==Kind::Blue ? blueColor : redColor;
        FVector2D at;
        const Point top{item.pos.x,item.pos.y,item.pos.z+.55f};
        if (!project(top,at)) return;
        const Rect r{float(at.X)-markerHalf,float(at.Y)-markerHalf,2*markerHalf,2*markerHalf};
        ui.box(r,Ink::Background); edge(r,selected ? Ink::Mint : MarkInk(item.kind));
        ui.symbol({r.x+3,r.y+3,r.w-6,r.h-6},pending ? Glyph::Waiting : MarkGlyph(item.kind),MarkInk(item.kind));
        if (selected) current(r);
        line(item.pos,top,color);
        if (item.kind!=Kind::Pad) { heading(item,color,1.15f); return; }
        Point before=item.pos;
        before.x+=padRadius; before.z+=.04f;
        for (int i=1;i<=16;++i) {
            const float angle=2*district::pi*i/16.f;
            const Point p{item.pos.x+padRadius*std::cos(angle),item.pos.y+padRadius*std::sin(angle),item.pos.z+.04f};
            line(before,p,color); before=p;
        }
        if (!pending) {
            const Point a=top,b{item.landing.x,item.landing.y,item.landing.z+.10f};
            for (int i=0;i<12;i+=2)
                line(district::along(a,district::difference(b,a),i/12.f),district::along(a,district::difference(b,a),(i+1)/12.f),color);
            FVector2D landing;
            if (project(b,landing)) ui.symbol({float(landing.X)-10,float(landing.Y)-10,20,20},Glyph::Target,Ink::Mint);
        }
    };
    const auto* chosen=SelectedItem();
    for (const auto& [id,item]:Map.doc.items) {
        const bool picked=id==Selected || (chosen && chosen->mate==id);
        const bool hovered=id==Ghost.hovered;
        if (item.kind!=Kind::Prop) marker(item,picked || hovered,false);
        else if (picked || hovered) outline(item,picked ? mint : FLinearColor(.82f,.87f,.82f,1.f));
    }
    if (PadStart.IsSet()) {
        marker(*PadStart,false,true);
        if (PadStart->pairMode!=Symmetry::Off) marker(mirrorItem(*PadStart,PadStart->pairMode),false,true);
    }
    auto drawGhost=[&](const Item& item,bool primary) {
        const auto color=Ghost.valid ? mint : amber;
        if (item.kind==Kind::Prop) outline(item,color);
        else if (item.kind==Kind::Pad && Active==Tool::Landing) {
            Point start=item.pos; start.z+=.55f;
            line(start,item.landing,color,2.8f);
        } else heading(item,color,1.3f);
        const Point p=item.kind==Kind::Pad && Active==Tool::Landing ? item.landing : item.pos;
        FVector2D end;
        if (project(p,end)) {
            const float ax=float(end.X),ay=float(end.Y);
            const Rect r{ax-15,ay-15,30,30};
            ui.box(r,Ink::Glass);
            ui.symbol(r,Ghost.valid ? Glyph::Check : Glyph::Close,Ghost.valid ? Ink::Mint : Ink::Orange);
            if (primary && item.kind!=Kind::Prop) {
                const Glyph g=item.kind==Kind::Pad && Active==Tool::Landing ? Glyph::Target : MarkGlyph(item.kind);
                ui.symbol({ax-12,ay-41,24,24},g,MarkInk(item.kind));
            }
        }
    };
    if (Ghost.item.IsSet()) drawGhost(*Ghost.item,true);
    if (Ghost.mate.IsSet()) drawGhost(*Ghost.mate,false);
    if (!Ghost.item.IsSet() && Active!=Tool::Pick && Modal==Dialog::None &&
        (!Cursor || (!toolStrip.contains(ui.mouseX,ui.mouseY) && !palettePanel.contains(ui.mouseX,ui.mouseY)))) {
        const float cx=Cursor ? ui.mouseX : 640.f,cy=Cursor ? ui.mouseY : 360.f;
        ui.symbol({cx+12,cy+7,22,22},Glyph::Close,Ink::Orange);
    }
    const Glyph toolGlyph=Active==Tool::Pick ? Glyph::Pointer : Active==Tool::Prop ? Glyph::Building :
        Active==Tool::Grab ? Glyph::Move : Active==Tool::Red ? Glyph::Flag : Active==Tool::Blue ? Glyph::Shield :
        Active==Tool::Landing ? Glyph::Target : Glyph::Jump;
    const char* modeKey=pc.Bindings.Label(EPlayAction::BuilderCursor);
    if (!Cursor && Modal==Dialog::None) {
        ui.symbol({628,348,24,24},Glyph::Target,Ink::Paper);
        action(walkHint,Glyph::Cursor,"編集に戻る",false,true,modeKey);
        ui.box({27,25,64,50},Ink::Panel);
        ui.symbol({43,34,32,32},toolGlyph,Ink::Mint);
    } else {
        ui.box(toolStrip,Ink::Background);
        action(mode,Glyph::Walk,"歩く",false,true,modeKey);
        action(pick,Glyph::Pointer,"選択",Active==Tool::Pick);
        action(red,Glyph::Flag,"赤出現",Active==Tool::Red);
        ui.box({red.x+4,red.y+4,4,15},Ink::RedTeam);
        action(blue,Glyph::Shield,"青出現",Active==Tool::Blue);
        ui.box({blue.x+4,blue.y+4,4,15},Ink::BlueTeam);
        action(pad,Glyph::Jump,Active==Tool::Landing ? "着地点" : "ジャンプ",Active==Tool::Pad || Active==Tool::Landing);
        action(grab,Glyph::Move,"移動",Active==Tool::Grab,chosen!=nullptr);
        const bool canTurn=Active!=Tool::Landing && (Active!=Tool::Pick || chosen);
        action(rotateLeft,Glyph::ChevronLeft,"左回転",false,canTurn);
        action(rotateRight,Glyph::ChevronRight,"右回転",false,canTurn);
        action(trash,Glyph::Trash,"削除",false,chosen!=nullptr);
        action(replace,Glyph::Swap,"置き換え",Replacing,chosen && chosen->kind==Kind::Prop);
        action(undo,Glyph::Back,"戻す",false,Map.canUndo());
        action(redo,Glyph::Retry,"やり直し",false,Map.canRedo());
        action(save,Glyph::Save,"保存",false,true);
        action(builderui::exit,Glyph::Exit,"終了",false,true);
        for (int i=0;i<4;++i) {
            const auto r=symmetry(i);
            const bool active=Map.doc.symmetry==Symmetry(i);
            action(r,i==0 ? Glyph::Close : i==3 ? Glyph::Target : Glyph::None,symmetryNames[i],active);
            if (i==1 || i==2) {
                const auto fg=active ? Ink::Background : Ink::Paper;
                const float cx=r.x+26,cy=r.y+17;
                if (i==1) {
                    ui.box({cx-1,cy-11,2,22},fg);
                    ui.box({cx-11,cy-2,6,4},fg); ui.box({cx+5,cy-2,6,4},fg);
                } else {
                    ui.box({cx-11,cy-1,22,2},fg);
                    ui.box({cx-2,cy-11,4,6},fg); ui.box({cx-2,cy+5,4,6},fg);
                }
            }
        }
        ui.box(palettePanel,Ink::Background);
        if (Replacing) {
            ui.symbol({37,108,38,35},Glyph::Swap,Ink::Mint);
            ui.text(86,117,21,"同じ大きさの部品",Ink::Paper);
        } else for (int i=0;i<3;++i) action(tab(i),roleGlyphs[i],roleNames[i],Role==i);

        const int start=PalettePage*paletteCount;
        for (int i=0;i<paletteCount && Palette.IsValidIndex(start+i);++i) {
            const int index=Palette[start+i];
            const auto& prop=Props[index];
            const Rect r=tile(i);
            ui.box(r,Ink::Panel); edge(r,r.contains(ui.mouseX,ui.mouseY) ? Ink::Seafoam : Ink::Grid);
            if (!image({r.x+6,r.y+4,r.w-12,r.h-8},prop.thumb.Get()))
                ui.symbol({r.x+24,r.y+15,50,50},roleGlyphs[prop.role],Ink::Muted);
            if (PaletteAsset==index && Active==Tool::Prop) current(r);
            else if (PaletteFocus==start+i) edge(r,Ink::Paper);
        }
        if (Palette.IsEmpty()) {
            ui.symbol({150,289,64,64},Glyph::Search,Ink::Muted);
            ui.text(76,368,18,"候補がありません",Ink::Paper);
        }
        const Prop* detail=chosen && chosen->kind==Kind::Prop ? FindProp(chosen->prop) : nullptr;
        if (Props.IsValidIndex(PaletteAsset) && Active==Tool::Prop) detail=&Props[PaletteAsset];
        for (int i=0;i<paletteCount && Palette.IsValidIndex(start+i);++i)
            if (tile(i).contains(ui.mouseX,ui.mouseY)) {detail=&Props[Palette[start+i]];break;}
        if (detail) ui.text(35,611,15,TCHAR_TO_UTF8(*detail->name.Left(27)),Ink::Paper);
        action(palettePrev,Glyph::ChevronLeft,"前",false,PalettePage>0);
        action(paletteNext,Glyph::ChevronRight,"次",false,PalettePage<LastPage(Palette.Num(),paletteCount));
        ui.text(147,653,15,TCHAR_TO_UTF8(*FString::Printf(TEXT("%d / %d"),PalettePage+1,LastPage(Palette.Num(),paletteCount)+1)),Ink::Muted);
    }
    if (Active==Tool::Landing) {
        ui.box({514,96,252,48},Ink::Panel);
        ui.symbol({523,105,29,29},Glyph::Jump,Ink::Mint);
        ui.symbol({560,107,25,25},Glyph::ChevronRight,Ink::Paper);
        ui.symbol({592,105,28,28},Glyph::Target,Ink::Paper);
        ui.text(631,108,18,"着地点を選ぶ",Ink::Paper);
    }
    if (Modal==Dialog::None) {
        warning({359,648,559,42});
        // The builder replaces the battle HUD, so show the real elimination here too.
        const auto& eliminations=pc.Game.eliminations;
        if (!eliminations.empty() && eliminations.back().hazard) {
            ui.box({1094,91,158,36},Ink::Glass);
            ui.symbol({1103,96,25,25},Glyph::ArrowDown,Ink::Orange);
            ui.text(1136,97,18,"落下",Ink::Orange);
        }
    }
    else {
        ui.box({0,0,1280,720},Ink::Glass); ui.box(dialogPanel,Ink::Background); edge(dialogPanel,Ink::Mint);
        ui.symbol({417,249,42,42},Modal==Dialog::Save ? Glyph::Save : Glyph::Warning,
            Modal==Dialog::Save ? Ink::Mint : Ink::Orange);
        bool leave=Modal==Dialog::Leave;
        ui.text(474,251,24,leave ? "保存せずに終了しますか？" :
            Modal==Dialog::Overwrite ? "同じ名前のマップを上書きしますか？" :
            "マップを保存",Ink::Paper);
        if (Modal==Dialog::Overwrite) ui.text(419,326,19,TCHAR_TO_UTF8(*OverwriteName.Left(28)),Ink::Paper);
        if (Modal==Dialog::Save) warning({418,367,444,32});
        action(cancel,Glyph::Back,"戻る",false,true,"Esc");
        action(accept,leave ? Glyph::Exit : Glyph::Save,leave ? "終了" : "保存",true,true,"Enter");
    }
}
}
