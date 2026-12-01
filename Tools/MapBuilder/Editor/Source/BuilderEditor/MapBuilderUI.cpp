#include "MapBuilder.h"
#include "BuilderBlockTextures.h"
#include "MapBuilderLayout.h"
#include "MapBuilderSave.h"
#include "BuilderController.h"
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
#include "ProceduralMeshComponent.h"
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
const Glyph roleGlyphs[]={Glyph::Terrain,Glyph::Shield,Glyph::Building,Glyph::Equipment};
const char* const roleNames[]={"地形","遮蔽","建物","箱類"};
const Glyph volumeGlyphs[]={Glyph::Shield,Glyph::Target,Glyph::Skull};
const char* const volumeNames[]={"透明壁・箱","透明壁・円柱","即死エリア"};
int VolumeIndex(const FString& id) {
    return int(propVolume(TCHAR_TO_UTF8(*id)))-1;
}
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
    if (kind==Kind::Antenna) return Glyph::Antenna;
    return kind==Kind::Pad ? Glyph::Jump : kind==Kind::Blue ? Glyph::Shield : Glyph::Flag;
}
Ink MarkInk(Kind kind) {
    return kind==Kind::Pad || kind==Kind::Antenna ? Ink::Mint : kind==Kind::Blue ? Ink::BlueTeam : Ink::RedTeam;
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

void FMapwarBuilder::Tell(ABuilderController& pc,Event event,Status status) {
    Notice=status;
    pc.Report(int(event));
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
            if (VolumeIndex(prop.id)>=0) { prop.thumbTried=true; continue; }
            if (prop.id==TEXT("terrain-block")) { prop.thumbTried=true; continue; }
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
    if (base && VolumeIndex(base->id)>=0) base=nullptr;
    Replacing=base!=nullptr;
    Palette.Reset();
    for (int i=0;i<Props.Num();++i) {
        const auto& prop=Props[i];
        if (prop.catalogHidden || (base && (prop.id==TEXT("terrain-block") || VolumeIndex(prop.id)>=0))) continue;
        if (base ? (base!=&prop && similarSize(base->size,prop.size)) : (Role==INDEX_NONE || prop.role==Role))
            Palette.Add(i);
    }
    PalettePage=FMath::Clamp(PalettePage,0,LastPage(Palette.Num(),builderui::paletteCount));
    PaletteFocus=FMath::Clamp(PaletteFocus,PalettePage*builderui::paletteCount,
        FMath::Max(PalettePage*builderui::paletteCount,FMath::Min(Palette.Num()-1,(PalettePage+1)*builderui::paletteCount-1)));
    LoadThumbs();
}
void FMapwarBuilder::SelectTool(ABuilderController& pc,Tool tool) {
    const auto* item=SelectedItem();
    if (tool==Tool::Grab && !item) return;
    ResetTool();
    Active=tool;
    if (tool==Tool::Grab) { Yaw=item->yaw; SizeScale=item->scale; if (isBlock(*item)) BlockDraft=*item; }
    if (tool!=Tool::Grab && tool!=Tool::Pick) Selected=0;
    RefreshPalette();
    Tell(pc,Event::Select);
}
void FMapwarBuilder::CancelTool(ABuilderController& pc) {
    if (Active==Tool::Pick && !Replacing && !Selected) return;
    if (Active==Tool::Pick && !Replacing) Selected=0;
    ResetTool();
    RefreshPalette();
    Tell(pc,Event::Back);
}
void FMapwarBuilder::BeginDuplicate(ABuilderController& pc) {
    const auto* item=SelectedItem();
    if (Active!=Tool::Pick || !item || item->kind!=Kind::Prop) return;
    const int32* index=PropIndex.Find(UTF8_TO_TCHAR(item->prop.c_str()));
    if (!index) return;
    auto& prop=Props[*index];
    if (!PrepareProp(prop)) { Tell(pc,Event::Rejected,Status::DataError); return; }
    ResetTool();
    if (isBlock(*item)) BlockDraft=*item;
    Active=Tool::Prop; PaletteAsset=*index; Yaw=item->yaw; SizeScale=item->scale; Duplicating=true;
    DuplicateReflected=item->reflected;
    RefreshPalette();
    Tell(pc,Event::Select);
}
void FMapwarBuilder::ChooseProp(ABuilderController& pc,int index) {
    if (!Props.IsValidIndex(index)) return;
    auto& next=Props[index];
    if (!Replacing && next.id==TEXT("terrain-block")) { OpenBlock(pc,true); return; }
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
void FMapwarBuilder::OpenSave(ABuilderController& pc,bool exporting) {
    auto* viewport=pc.GetWorld()->GetGameViewport();
    if (!viewport || !pc.RoomFont || !FSlateApplication::IsInitialized()) {
        Tell(pc,Event::Rejected,Status::WriteError); return;
    }
    using namespace builderui;
    Exporting=exporting;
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
void FMapwarBuilder::OpenBlock(ABuilderController& pc,bool forceNew,bool textureOnly) {
    using namespace builderui;
    auto* viewport=pc.GetWorld()->GetGameViewport();
    if (!viewport || !pc.RoomFont || !FSlateApplication::IsInitialized()) {
        Tell(pc,Event::Rejected,Status::DataError); return;
    }
    TunnelTextureDialog=textureOnly;
    const auto* selected=SelectedItem();
    const bool preview=!forceNew && ((Active==Tool::Grab && selected && isBlock(*selected)) ||
        (Active==Tool::Prop && Props.IsValidIndex(PaletteAsset) && Props[PaletteAsset].id==TEXT("terrain-block")));
    BlockDialogMode=preview ? BlockMode::Preview :
        !forceNew && Active==Tool::Pick && selected && isBlock(*selected) ? BlockMode::Selected : BlockMode::New;
    const Item& draft=BlockDialogMode==BlockMode::Selected ? *selected : BlockDraft;
    const Point dim=preview ? district::along({},draft.boxSize,SizeScale) :
        BlockDialogMode==BlockMode::Selected ? localScale(draft) : draft.boxSize;
    const float sides[3]={dim.x,dim.y,dim.z};
    BlockDialogHollow=draft.hollow;
    const auto t=Map.doc.tunnels.find(SelectedTunnel);
    const auto& tunnel=t==Map.doc.tunnels.end() ? DraftTunnel : t->second;
    if (textureOnly) {
        TunnelSurfaceIndex=1;
        TunnelDialogTextures={tunnel.floorTexture,tunnel.texture,tunnel.ceilingTexture};
    }
    BlockDialogTexture=textureOnly ? TunnelDialogTextures[TunnelSurfaceIndex] : draft.texture;
    FocusBlockTexture();
    auto font=pc.RoomFont->GetLegacySlateFontInfo();
    font.Size=18;
    auto fields=SNew(SConstraintCanvas).Visibility(EVisibility::SelfHitTestInvisible);
    for (int i=0;i<(textureOnly ? 2 : 3);++i) {
        TSharedPtr<SBuilderNameBox> entry;
        const auto r=textureOnly ? (i==0 ? tunnelWidthField : tunnelHeightField) : blockField(i);
        fields->AddSlot().Alignment(FVector2D::ZeroVector).Offset(FMargin(r.x,r.y,r.w,r.h))[
            SAssignNew(entry,SBuilderNameBox).Font(font).Text(FText::FromString(FString::SanitizeFloat(textureOnly ? (i==0 ? tunnel.width : tunnel.height) : sides[i])))
            .SelectAllTextWhenFocused(true)
            .OnTextCommitted_Lambda([this](const FText&,ETextCommit::Type why) {
                if (why==ETextCommit::OnEnter) SaveRequested=true;
            })];
        entry->Cancel=FSimpleDelegate::CreateLambda([this]{CancelRequested=true;});
        BlockFields[i]=entry;
    }
    NameLayer=SNew(SScaleBox).Stretch(EStretch::ScaleToFit).Visibility(EVisibility::SelfHitTestInvisible)
        .HAlign(HAlign_Center).VAlign(VAlign_Center)[
        SNew(SBox).WidthOverride(1280).HeightOverride(720).Visibility(EVisibility::SelfHitTestInvisible)[fields]];
    Modal=Dialog::Block; Notice=Status::None;
    pc.SwitchInput();
    viewport->AddViewportWidgetContent(NameLayer.ToSharedRef(),20);
    if (BlockFields[0]) FSlateApplication::Get().SetKeyboardFocus(BlockFields[0]);
    Tell(pc,Event::Select);
}
bool FMapwarBuilder::SetBlockProperties(ABuilderController& pc,Point size,const std::string& texture,BlockMode modeValue) {
    const auto* old=SelectedItem();
    Item edited;
    if (modeValue==BlockMode::Selected) {
        if (!old || !isBlock(*old)) return false;
        edited=*old;
    }
    edited.prop=terrainBlock; edited.boxSize=size; edited.texture=texture; edited.scale=1.f;
    if (Modal==Dialog::Block) edited.hollow=BlockDialogHollow;
    if (!validBox(edited)) { Tell(pc,Event::Rejected,Status::BlockSize); return false; }
    auto* model=FindProp(terrainBlock);
    if (!model || !PrepareProp(*model) || !BlockPaint(texture)) {
        Tell(pc,Event::Rejected,Status::BlockImage); return false;
    }
    if (modeValue==BlockMode::Selected) {
        const TOptional<Item> pair=edited.mate ? TOptional<Item>(mirrorItem(edited,edited.pairMode)) : TOptional<Item>();
        const float extent=pc.Game.worldExtent();
        if (!FitsWorld(extent,edited) || (pair.IsSet() && !FitsWorld(extent,*pair))) {
            Tell(pc,Event::Rejected,Status::BlockSize); return false;
        }
        if (!sameItem(*old,edited)) EditSelection(pc,edited,pair);
    } else {
        if (modeValue==BlockMode::New) {
            ResetTool();
            Selected=0; Active=Tool::Prop; PaletteAsset=PropIndex.FindRef(model->id);
            RefreshPalette();
        }
        BlockDraft=edited; SizeScale=1.f;
        Tell(pc,Event::Select);
    }
    return true;
}
bool FMapwarBuilder::BlockInput(ABuilderController& pc,float x,float y,bool click) {
    using namespace builderui;
    auto hit=[&](Rect r){return click && r.contains(x,y);};
    if (CancelRequested || Back(pc) || hit(blockCancel)) {
        CloseSave(pc); Modal=Dialog::None; pc.SwitchInput(); Tell(pc,Event::Back);
    } else if (TunnelTextureDialog && (hit(tunnelSurface(0)) || hit(tunnelSurface(1)) || hit(tunnelSurface(2)))) {
        TunnelDialogTextures[TunnelSurfaceIndex]=BlockDialogTexture;
        TunnelSurfaceIndex=hit(tunnelSurface(0)) ? 0 : hit(tunnelSurface(1)) ? 1 : 2;
        BlockDialogTexture=TunnelDialogTextures[TunnelSurfaceIndex];
        FocusBlockTexture(); Tell(pc,Event::Select);
    } else if (!TunnelTextureDialog && hit(blockHollow)) {
        BlockDialogHollow=!BlockDialogHollow; Tell(pc,Event::Select);
    } else if (hit(blockImport) || pc.WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Left)) {
        FString filename;
        if (pickBlockTexture(filename)) {
            if (importBlockTexture(filename,BlockDialogTexture)) Tell(pc,Event::Select);
            else Tell(pc,Event::Rejected,Status::BlockImage);
        }
    } else if (hit(blockAccept) || SaveRequested || Confirm(pc)) {
        SaveRequested=false;
        if (TunnelTextureDialog) {
            float width=0;
            if (!BlockFields[0] || !LexTryParseString(width,*BlockFields[0]->GetText().ToString().TrimStartAndEnd()) ||
                !(width>=minTunnelWidth && width<=maxTunnelWidth)) {
                Tell(pc,Event::Rejected,Status::TunnelWidth); return true;
            }
            float height=0;
            if (!BlockFields[1] || !LexTryParseString(height,*BlockFields[1]->GetText().ToString().TrimStartAndEnd()) ||
                !(height>=minTunnelHeight && height<=maxTunnelHeight)) {
                Tell(pc,Event::Rejected,Status::TunnelHeight); return true;
            }
            TunnelDialogTextures[TunnelSurfaceIndex]=BlockDialogTexture;
            for (const auto& tile:TunnelDialogTextures)
                if (!BlockImage(tile)) { Tell(pc,Event::Rejected,Status::BlockImage); return true; }
            auto fill=[&](Tunnel& t) {
                t.width=width; t.height=height; t.floorTexture=TunnelDialogTextures[0]; t.texture=TunnelDialogTextures[1];
                t.ceilingTexture=TunnelDialogTextures[2];
            };
            if (Map.doc.tunnels.contains(SelectedTunnel)) {
                auto t=Map.doc.tunnels.at(SelectedTunnel);
                fill(t);
                if (!CommitTunnel(pc,t)) return true;
            }
            fill(DraftTunnel);
            CloseSave(pc); Modal=Dialog::None; pc.SwitchInput();
            return true;
        }
        float sides[3];
        for (int i=0;i<3;++i) if (!BlockFields[i] ||
            !LexTryParseString(sides[i],*BlockFields[i]->GetText().ToString().TrimStartAndEnd())) {
            Tell(pc,Event::Rejected,Status::BlockSize); return true;
        }
        if (SetBlockProperties(pc,{sides[0],sides[1],sides[2]},BlockDialogTexture,BlockDialogMode)) {
            CloseSave(pc); Modal=Dialog::None; pc.SwitchInput();
        }
    } else {
        const int moveCat=Nav(pc,EKeys::PageUp,EKeys::PageDown,EKeys::Gamepad_LeftShoulder,EKeys::Gamepad_RightShoulder);
        const int count=BlockCategoryCount();
        if (moveCat && count) {
            BlockCategoryIndex=FMath::Clamp(BlockCategoryIndex+moveCat,0,count-1);
            BlockTextureFocus=0;
        }
        for (int i=0;i<count;++i) if (hit(blockTab(i,count))) {
            BlockCategoryIndex=i; BlockTextureFocus=0; Tell(pc,Event::Select); return true;
        }
        if (BlockCategoryIndex>=0 && BlockCategoryIndex<count) {
            const auto& options=BlockCategoryAt(BlockCategoryIndex).textures;
            const int delta=Nav(pc,EKeys::Invalid,EKeys::Invalid,EKeys::Gamepad_DPad_Left,EKeys::Gamepad_DPad_Right)+
                3*Nav(pc,EKeys::Invalid,EKeys::Invalid,EKeys::Gamepad_DPad_Up,EKeys::Gamepad_DPad_Down);
            for (int i=0;i<options.Num();++i) if (hit(blockTile(i))) {
                BlockTextureFocus=i; BlockDialogTexture=TCHAR_TO_UTF8(*options[i].id); Tell(pc,Event::Select); return true;
            }
            if (delta) {
                BlockTextureFocus=FMath::Clamp(BlockTextureFocus+delta,0,options.Num()-1);
                BlockDialogTexture=TCHAR_TO_UTF8(*options[BlockTextureFocus].id);
                Tell(pc,Event::Select);
            }
        }
    }
    return true;
}
void FMapwarBuilder::CloseSave(ABuilderController& pc) {
    if (NameLayer) {
        if (auto* world=pc.GetWorld())
            if (auto* viewport=world->GetGameViewport()) viewport->RemoveViewportWidgetContent(NameLayer.ToSharedRef());
        NameLayer.Reset(); NameBox.Reset();
        if (FSlateApplication::IsInitialized()) FSlateApplication::Get().SetUserFocusToGameViewport(0);
    }
    for (auto& field:BlockFields) field.Reset();
    SaveRequested=CancelRequested=false;
}
void FMapwarBuilder::ConfirmSave(ABuilderController& pc,bool overwrite) {
    const FString name=overwrite ? OverwriteName : NameBox ? NameBox->GetText().ToString() : FString();
    if (!validSaveName(name)) { Tell(pc,Event::Rejected,Status::WriteError); return; }
    const FString target=Exporting ? exportPath(name) : FPaths::ProjectSavedDir()/TEXT("MapBuilder")/(name+TEXT(".json"));
    if (!overwrite && (Exporting || !name.Equals(SaveName,ESearchCase::IgnoreCase)) && FPaths::FileExists(target)) {
        OverwriteName=name;
        CloseSave(pc);
        Modal=Dialog::Overwrite;
        Tell(pc,Event::Select);
        return;
    }
    if (!(Exporting ? writeExport(name,ExportDocument(pc)) : writeSave(name,Map.doc))) {
        Tell(pc,Event::Rejected,Status::WriteError); return;
    }
    if (!Exporting) { Dirty=false; SaveName=name; }
    OverwriteName.Reset();
    CloseSave(pc); Modal=Dialog::None; pc.SwitchInput();
    Tell(pc,Event::Saved);
}
bool FMapwarBuilder::UpdateModal(ABuilderController& pc,float x,float y,bool click) {
    using namespace builderui;
    if (Modal==Dialog::None) return false;
    if (Modal==Dialog::Block) return BlockInput(pc,x,y,click);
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
bool FMapwarBuilder::CatalogInput(ABuilderController& pc,float x,float y,bool click) {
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
    if (catalogBackAction(saved,Back(pc),hit(back))) {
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
bool FMapwarBuilder::EditingInput(ABuilderController& pc,float x,float y,bool click,bool& previewChanged) {
    using namespace builderui;
    auto hit=[&](Rect r){return Cursor && click && r.contains(x,y);};
    auto press=[&](FKey key){return pc.WasInputKeyJustPressed(key);};
    const bool ctrl=Ctrl(pc);
    if (pc.Bindings.Pressed(pc,EPlayAction::BuilderCursor) || hit(mode) ||
        (!Cursor && (Back(pc) || (click && walkHint.contains(x,y))))) {
        Cursor=!Cursor;
        PickingOrigin=false; OriginGhost.Reset();
        if (Cursor) pc.StopWalkCombat();
        else if (WalkSpawnPending || !pc.Game.bodyFits(pc.Game.player.x,pc.Game.player.y,
                pc.Game.player.z-district::eyeHeight(pc.Game.crouch),district::bodyHeight(pc.Game.crouch))) {
            TrySpawn(pc); WalkSpawnPending=false;
        }
        for (auto& part:pc.BuilderEnclosure) if (part.IsValid()) part->SetVisibility(!Cursor);
        Ghost={}; pc.SwitchInput(); LoadThumbs(); Tell(pc,Event::Select);
        return true;
    }
    if (!Cursor) return false;
    if (Cursor && hit(builderui::exit)) {
        if (Dirty) { Modal=Dialog::Leave; pc.SwitchInput(); Tell(pc,Event::Select); }
        else EndSession(pc);
        return true;
    }
    if (press(EKeys::RightMouseButton) || (Cursor && Back(pc))) {
        if (ReattachingTunnelPortal) { ReattachingTunnelPortal=false; Tell(pc,Event::Back); return true; }
        if (Active==Tool::Tunnel && (!DraftTunnel.path.empty() || SelectedTunnel)) {
            DraftTunnel.path.clear(); SelectedNode=INDEX_NONE; SelectedTunnel=0; AirZ.Reset();
            Tell(pc,Event::Back); return true;
        }
        if (PickingOrigin) {
            PickingOrigin=false; OriginGhost.Reset(); Tell(pc,Event::Back); return true;
        }
        CancelTool(pc); return true;
    }
    if (hit(save) || (ctrl && press(EKeys::S))) { OpenSave(pc); return true; }
    if (hit(exportMap)) { OpenSave(pc,true); return true; }
    if (hit(frameView) || press(EKeys::F)) { FrameOrbit(); Tell(pc,Event::Select); return true; }
    const bool undoing=hit(undo) || (ctrl && press(EKeys::Z) && !Shift(pc));
    const bool redoing=hit(redo) || (ctrl && (press(EKeys::Y) || (Shift(pc) && press(EKeys::Z))));
    if (undoing || redoing) {
        if (const auto* edit=undoing ? Map.undo() : Map.redo()) {
            ApplyEdit(pc,edit,redoing);
            if (Active==Tool::Grab && !SelectedItem()) ResetTool();
            RefreshPalette();
        }
        return true;
    }
    if (hit(tunnelTool) || (!ctrl && press(EKeys::T))) {
        const bool enable=Active!=Tool::Tunnel;
        ResetTool(); Selected=0; Active=enable ? Tool::Tunnel : Tool::Pick;
        Tell(pc,Event::Select); return true;
    }
    if (hit(editMode)) { SelectTool(pc,Tool::Pick); return true; }
    if (hit(volumeVisibility)) {
        ShowVolumes=!ShowVolumes;
        if (!ShowVolumes) if (const auto* selected=SelectedItem();
            selected && propVolume(selected->prop)!=district::VolumeKind::None) {
            ResetTool(); Selected=0; RefreshPalette();
        }
        Tell(pc,Event::Select); return true;
    }
    if (hit(symmetryOrigin) || (!ctrl && press(EKeys::P))) {
        PickingOrigin=!PickingOrigin; OriginGhost.Reset();
        Tell(pc,PickingOrigin ? Event::Select : Event::Back); return true;
    }
    if (PickingOrigin)
        return toolStrip.contains(x,y) || contextPanel.contains(x,y) ||
            (Active==Tool::Tunnel ? tunnelPanel.contains(x,y) : palettePanel.contains(x,y));
    const bool alt=pc.IsInputKeyDown(EKeys::LeftAlt) || pc.IsInputKeyDown(EKeys::RightAlt);
    const int scroll=int(press(EKeys::MouseScrollUp))-int(press(EKeys::MouseScrollDown));
    const bool hollowTool=(Active==Tool::Prop && Props.IsValidIndex(PaletteAsset) &&
        Props[PaletteAsset].id==TEXT("terrain-block") && BlockDraft.hollow) ||
        (Active==Tool::Grab && SelectedItem() && SelectedItem()->hollow);
    if ((Active==Tool::Tunnel || hollowTool) && alt && scroll) {
        const float level=!DraftTunnel.path.empty() ? DraftTunnel.path.back().z : Orbit.pivot.z;
        AirZ=FMath::Clamp(AirZ.Get(level)+scroll*.5f,-900.f,990.f);
        previewChanged=true; return true;
    }
    if (Active==Tool::Tunnel) {
        if (hit(tunnelTexture)) { OpenBlock(pc,false,true); return true; }
        if (hit(tunnelNew) || press(EKeys::Enter)) {
            DraftTunnel.path.clear(); SelectedNode=INDEX_NONE; SelectedTunnel=0; AirZ.Reset();
            ReattachingTunnelPortal=false;
            Tell(pc,Event::Select); return true;
        }
        if (hit(tunnelCurve)) {
            if (Map.doc.tunnels.contains(SelectedTunnel)) {
                auto t=Map.doc.tunnels.at(SelectedTunnel); t.rounded=!t.rounded;
                if (CommitTunnel(pc,t)) DraftTunnel.rounded=t.rounded;
            } else DraftTunnel.rounded=!DraftTunnel.rounded;
            return true;
        }
        if (hit(trash) || press(EKeys::Delete)) {
            if (Map.doc.tunnels.contains(SelectedTunnel)) {
                Edit edit{{},Map.doc.symmetry,Map.doc.symmetry};
                edit.tunnel=Edit::TunnelChange{Map.doc.tunnels.at(SelectedTunnel),{}};
                ApplyEdit(pc,Map.commit(std::move(edit)),true);
                DraftTunnel.path.clear(); SelectedNode=INDEX_NONE;
                ReattachingTunnelPortal=false;
            }
            return true;
        }
        if (hit(tunnelAttach)) {
            if (const auto it=Map.doc.tunnels.find(SelectedTunnel);it!=Map.doc.tunnels.end() &&
                (SelectedNode==0 || SelectedNode==int(it->second.path.size())-1)) {
                ReattachingTunnelPortal=!ReattachingTunnelPortal; AirZ.Reset(); Tell(pc,Event::Select);
            }
            return true;
        }
        for (int i=0;i<4;++i) if (hit(symmetry(i))) { ChangeSymmetry(pc,Symmetry(i)); return true; }
        if (toolStrip.contains(x,y) || contextPanel.contains(x,y) || tunnelPanel.contains(x,y)) return true;
        if (ReattachingTunnelPortal) return false;
        if (click && DraftTunnel.path.empty()) {
            Id id=0;
            if (const int node=TunnelHandle(pc,x,y,id);node!=INDEX_NONE) {
                SelectedTunnel=id; SelectedNode=node;
                AirZ.Reset(); Tell(pc,Event::Select); return true;
            }
            if (const auto insert=FindTunnelInsert(pc,{x,y})) {
                const auto plan=insertTunnelPoint(Map.doc.tunnels.at(insert->id),insert->index,insert->point,
                    Map.doc.symmetry,Map.doc.symmetryOrigin.value_or(Point{}));
                if (!plan) Tell(pc,Event::Rejected,Map.doc.symmetry==Symmetry::Off ? Status::TunnelPath : Status::TunnelMirror);
                else if (CommitTunnel(pc,plan->tunnel)) SelectedNode=plan->index;
                return true;
            }
            if (ctrl) return true;
        }
        return false;
    }
    if (Active!=Tool::Landing) for (int i=0;i<3;++i) {
        if (hit(volumeTool(i))) {
            const FString id=FString(TEXT("volume-"))+UTF8_TO_TCHAR(district::volumeNames[i]);
            if (const auto* index=PropIndex.Find(id)) { Replacing=false; ChooseProp(pc,*index); }
            return true;
        }
        if (volumeTool(i).contains(x,y)) return true;
    }
    if (hit(trash) || press(EKeys::Delete)) {
        if (SelectedItem()) { ResetTool(); EditSelection(pc,{}); RefreshPalette(); }
        return true;
    }
    if (hit(pick) || press(EKeys::Zero)) { SelectTool(pc,Tool::Pick); return true; }
    if (hit(red) || press(EKeys::Four)) { SelectTool(pc,Tool::Red); return true; }
    if (hit(blue) || press(EKeys::Five)) { SelectTool(pc,Tool::Blue); return true; }
    if (hit(pad) || press(EKeys::Six)) { SelectTool(pc,Tool::Pad); return true; }
    if (hit(antenna)) { SelectTool(pc,Tool::Antenna); return true; }
    if (hit(grab) || press(EKeys::Seven)) {
        if (const auto* item=SelectedItem();item && item->kind==Kind::Prop && !Shift(pc)) {
            SelectTool(pc,Tool::Pick);
        } else SelectTool(pc,Tool::Grab);
        return true;
    }
    if (hit(terrain) || press(EKeys::B)) { OpenBlock(pc); return true; }
    if (hit(duplicate) || press(EKeys::Nine)) { BeginDuplicate(pc); return true; }
    if (hit(replace) || (Cursor && press(EKeys::Eight))) {
        if (const auto* item=SelectedItem();item && item->kind==Kind::Prop) {
            const bool entering=!Replacing;
            ResetTool(); Replacing=entering;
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
    if (ctrl && wheel && Resize(pc,wheel)) {
        previewChanged=!onPalette && !toolStrip.contains(x,y);
        return true;
    }
    const int turn=int(hit(rotateRight) || press(EKeys::E) || press(EKeys::RightBracket))-
        int(hit(rotateLeft) || press(EKeys::Q) || press(EKeys::LeftBracket));
    if (turn) { Rotate(pc,district::pi/180.f*(Shift(pc) ? 1.f : 15.f)*turn); return true; }
    for (int i=-1;i<4;++i) if (hit(tab(i+1)) ||
        (i>=0 && i<3 && press(i==0 ? EKeys::One : i==1 ? EKeys::Two : EKeys::Three))) {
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
    return toolStrip.contains(x,y) || contextPanel.contains(x,y) || onPalette;
}
bool FMapwarBuilder::OrbitInput(ABuilderController& pc,float x,float y) {
    using namespace builderui;
    if (!Cursor || Modal!=Dialog::None) return false;
    if (pc.IsInputKeyDown(EKeys::MiddleMouseButton)) {
        float dx=0,dy=0;
        pc.GetInputMouseDelta(dx,dy);
        if (Shift(pc)) {
            float px,py;
            FVector a,b,u,v;
            if (pc.GetMousePosition(px,py) && pc.DeprojectScreenPositionToWorld(px-dx,py+dy,a,u) &&
                pc.DeprojectScreenPositionToWorld(px,py,b,v) && std::abs(u.Z)>.035 && std::abs(v.Z)>.035) {
                const double z=Orbit.pivot.z*100.,ta=(z-a.Z)/u.Z,tb=(z-b.Z)/v.Z;
                if (ta>0 && tb>0) {
                    const auto d=a+u*ta-b-v*tb;
                    if (d.Size()<Orbit.distance*100.) {
                        Orbit.pivot.x=FMath::Clamp(Orbit.pivot.x+float(d.X*.01),-4096.f,4096.f);
                        Orbit.pivot.y=FMath::Clamp(Orbit.pivot.y-float(d.Y*.01),-4096.f,4096.f);
                    } else Orbit.pan(dx,dy);
                } else Orbit.pan(dx,dy);
            } else Orbit.pan(dx,dy);
        } else {
            int32 w,h; pc.GetViewportSize(w,h);
            if (pc.WasInputKeyJustPressed(EKeys::MiddleMouseButton) && w>0 && h>0) {
                OrbitGrab.Reset();
                float px,py;
                if (pc.GetMousePosition(px,py)) {
                    OrbitGrabCursor={px-dx,py+dy};
                    FVector start,dir;
                    if (pc.DeprojectScreenPositionToWorld(OrbitGrabCursor.X,OrbitGrabCursor.Y,start,dir)) {
                        auto toDistrict=[](const FVector& v){return Point{float(v.X*.01),float(-v.Y*.01),float(v.Z*.01)};};
                        const WorldRay ray{toDistrict(start),toDistrict(start+dir*std::max(Orbit.distance*300.,10000.))};
                        const auto hit=cast(pc.Game,ray.from,ray.to,0,0,&pc.StagePick,false);
                        OrbitGrab=hit ? TOptional<Point>(hit->pos) : PointOnPlane(ray,Orbit.pivot.z);
                    }
                }
            }
            const float factor=720.f/FMath::Max(h,240);
            Orbit.orbit(dx*factor,-dy*factor);
            if (OrbitGrab && w>0 && h>0 && (dx!=0 || dy!=0)) {
                OrbitGrabCursor+=FVector2D(dx,-dy);
                const auto eye=Orbit.eye();
                const auto forward=district::along({},district::difference(Orbit.pivot,eye),1/Orbit.distance);
                const Point right{-std::sin(Orbit.yaw),std::cos(Orbit.yaw),0};
                const auto up=district::cross(right,forward);
                const float depth=district::dot(district::difference(*OrbitGrab,eye),forward);
                if (depth>0.f) {
                    auto target=district::along(eye,forward,depth);
                    target=district::along(target,right,depth*float(2*OrbitGrabCursor.X/w-1));
                    target=district::along(target,up,depth*float((h-2*OrbitGrabCursor.Y)/w));
                    const auto diff=district::difference(*OrbitGrab,target);
                    if (district::dot(diff,diff)<Orbit.distance*Orbit.distance) {
                        Orbit.pivot.x=FMath::Clamp(Orbit.pivot.x+diff.x,-4096.f,4096.f);
                        Orbit.pivot.y=FMath::Clamp(Orbit.pivot.y+diff.y,-4096.f,4096.f);
                        Orbit.pivot.z=FMath::Clamp(Orbit.pivot.z+diff.z,-900.f,1000.f);
                    }
                }
            }
        }
        return true;
    }
    OrbitGrab.Reset();
    if (toolStrip.contains(x,y) || palettePanel.contains(x,y)) return false;
    const int zoomInSteps=int(pc.WasInputKeyJustPressed(EKeys::MouseScrollUp))-
        int(pc.WasInputKeyJustPressed(EKeys::MouseScrollDown));
    if (zoomInSteps) { Orbit.zoom(zoomInSteps); return true; }
    return false;
}
void FMapwarBuilder::Tick(ABuilderController& pc,float dt,float x,float y,bool click) {
    if (Screen!=Page::Editing) { CatalogInput(pc,x,y,click); return; }
    bool previewChanged=false;
    const bool handled=UpdateModal(pc,x,y,click) || AxisInput(pc,x,y,click) ||
        EditingInput(pc,x,y,click,previewChanged) || OrbitInput(pc,x,y);
    if (PendingExit || Screen!=Page::Editing) return;
    auto& game=pc.Game;
    if (!ShowsCursor()) {
        float dx=0,dy=0;
        pc.GetInputMouseDelta(dx,dy);
        const float scale=pc.LookScale;
        game.look(-dx*scale,dy*scale);
    }
    if (Cursor) {
        if (Modal==Dialog::None && !AxisMove && !Ctrl(pc) && !pc.IsInputKeyDown(EKeys::MiddleMouseButton)) {
            const auto down=[&](FKey key){return int(pc.IsInputKeyDown(key));};
            const int f=down(EKeys::W)-down(EKeys::S),r=down(EKeys::D)-down(EKeys::A);
            const int up=down(EKeys::SpaceBar)-int(Shift(pc));
            const float pace=FMath::Clamp(Orbit.distance*.75f,3.f,160.f)*FMath::Clamp(dt,0.f,.1f);
            const float c=std::cos(Orbit.yaw),s=std::sin(Orbit.yaw);
            Orbit.pivot.x=FMath::Clamp(Orbit.pivot.x+(-c*f-s*r)*pace,-4096.f,4096.f);
            Orbit.pivot.y=FMath::Clamp(Orbit.pivot.y+(-s*f+c*r)*pace,-4096.f,4096.f);
            Orbit.pivot.z=FMath::Clamp(Orbit.pivot.z+up*pace,-900.f,1000.f);
        }
        UpdateOrbit(pc);
    }
    else {
        const int life=game.respawns;
        pc.UpdateWalk(dt,!handled);
        if (life!=game.respawns) TrySpawn(pc);
        pc.UpdateCamera(dt);
    }
    if (Cursor && Modal==Dialog::None && (!handled || previewChanged)) {
        if (Active==Tool::Tunnel && !PickingOrigin) {
            Ghost={};
            PreviewTunnel(pc,MakeRay(pc));
            if (click && !handled) CommitTunnelPoint(pc,Ctrl(pc),Ctrl(pc) &&
                (pc.IsInputKeyDown(EKeys::LeftAlt) || pc.IsInputKeyDown(EKeys::RightAlt)));
        } else {
          PreviewAt(pc,MakeRay(pc));
          if (click && !handled) {
            CommitAt(pc);
            PreviewAt(pc,MakeRay(pc));
          }
        }
    } else { Ghost={}; OriginGhost.Reset(); TunnelGhost.Reset(); TunnelHitNormal.Reset(); }
    if (AxisMove && Active!=Tool::Tunnel) {
        if (const auto* item=SelectedItem()) {
            auto preview=*item;
            preview.pos=AxisMove->preview; preview.surfaceZ=preview.pos.z;
            Ghost.item=preview;
            if (preview.mate) Ghost.mate=mirrorItem(preview,preview.pairMode);
            const float extent=pc.Game.worldExtent();
            Ghost.valid=FitsWorld(extent,preview) && (!Ghost.mate || (FitsWorld(extent,*Ghost.mate) &&
                std::hypot(Ghost.mate->pos.x-preview.pos.x,Ghost.mate->pos.y-preview.pos.y)>.02f));
        }
    }
    SyncGhosts(pc);
}

void FMapwarBuilder::Draw(ABuilderHUD& hud,const ABuilderController& pc,const Canvas& ui,float scale,float x,float y) const {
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
        case Status::BlockSize: return "幅・奥行き・高さは 0.1〜200 m";
        case Status::BlockImage: return "PNG/JPEG（最大4096 px・32 MB）を選んでください";
        case Status::TunnelPath: return "幅に対して角の区間が短いか、折り返しが急です";
        case Status::TunnelMirror: return "対称側の経路か、点の間隔を確認してください";
        case Status::TunnelWidth: return "通路の内幅は 1.8〜20 m";
        case Status::TunnelHeight: return "通路の内高は 1.8〜20 m";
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
        action(back,saved ? Glyph::Back : Glyph::Exit,saved ? "戻る" : "終了",false,true,saved ? "Esc" : "");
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

    auto fallNotice=[&] {
        const auto& eliminations=pc.Game.eliminations;
        if (!eliminations.empty() && eliminations.back().hazard) {
            ui.box({1094,91,158,36},Ink::Glass);
            ui.symbol({1103,96,25,25},Glyph::ArrowDown,Ink::Orange);
            ui.text(1136,97,18,"落下",Ink::Orange);
        }
    };
    const char* modeKey=pc.Bindings.Label(EPlayAction::BuilderCursor);
    auto walkHUD=[&] {
        action(walkHint,Glyph::Cursor,"編集へ",false,true,modeKey);
        action({190,25,155,50},Glyph::Walk,"歩くモード",true);
        constexpr float width=66, gap=6;
        constexpr float start=(1280.f-(district::weapons.size()*(width+gap)-gap))*.5f;
        for (int slot=0;slot<int(district::weapons.size());++slot) {
            const Rect r{start+slot*(width+gap),642,width,49};
            const bool equipped=slot==int(pc.Game.weapon);
            ui.box(r,Ink::Glass);
            edge(r,Ink::Grid);
            ui.text(r.x+5,r.y+4,13,pc.Bindings.Label(FMapwarBindings::Weapon(slot)),Ink::Paper);
            ui.icon({r.x+7,r.y+15,r.w-14,28},slot,Ink::Paper);
            if (equipped) current(r);
        }
        const auto weapon=pc.Game.weapon;
        if (weapon!=district::Weapon::Spade) {
            const auto& ammo=pc.Game.ammo[int(weapon)];
            const bool empty=ammo.loaded==0;
            const bool reloading=ammo.reloading>0.f;
            ui.box({start,601,118,35},Ink::Glass);
            ui.symbol({start+4,606,25,25},reloading ? Glyph::Reload : Glyph::Ammo,empty ? Ink::Orange : Ink::Paper);
            ui.text(start+33,605,18,TCHAR_TO_UTF8(*FString::Printf(TEXT("%d / %d"),ammo.loaded,ammo.reserve)),Ink::Paper);
        }
        ui.box({635,359,10,2},Ink::Paper);
        ui.box({639,355,2,10},Ink::Paper);
        fallNotice();
    };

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
    const auto* selected=SelectedItem();
    const bool ghostHasAxes=Ghost.item && (Ghost.item->pairMode!=Symmetry::Off || Active==Tool::Grab);
    const auto* subject=PickingOrigin ? nullptr : ghostHasAxes ? &*Ghost.item :
        (Active==Tool::Pick || Active==Tool::Grab) && selected && selected->mate ? selected : nullptr;
    const auto axes=subject ? subject->pairMode : Map.doc.symmetry;
    const auto customOrigin=subject && subject->mate ?
        ((subject->pairOrigin.x || subject->pairOrigin.y || subject->pairOrigin.z) ?
            std::optional<Point>(subject->pairOrigin) : std::nullopt) : Map.doc.symmetryOrigin;
    const Point origin=subject ? subject->pairOrigin : customOrigin.value_or(Point{});
    if (Cursor && axes!=Symmetry::Off && Stages.IsValidIndex(EditingStage)) {
        for (const auto& s:Stages[EditingStage].build) {
            // Intersect each symmetry axis with the real build polygon. A
            // concave or split deck must not draw through its open segments.
            auto axis=[&](bool alongY) {
                std::vector<float> cuts;
                for (size_t i=0;i<s.polygon.size();++i) {
                    const Point a=s.polygon[i],b=s.polygon[(i+1)%s.polygon.size()];
                    const float off=alongY ? origin.x : origin.y;
                    const float n=(alongY ? a.x : a.y)-off,m=(alongY ? b.x : b.y)-off;
                    const float t=alongY ? a.y : a.x,k=alongY ? b.y : b.x;
                    if ((n>0)!=(m>0)) cuts.push_back(t+(k-t)*n/(n-m));
                    if (std::abs(n)<.0001f && std::abs(m)<.0001f) { cuts.push_back(t); cuts.push_back(k); }
                }
                std::sort(cuts.begin(),cuts.end());
                for (size_t i=1;i<cuts.size();++i) {
                    const float from=cuts[i-1],to=cuts[i];
                    if (!(to>from+.001f)) continue;
                    const auto p=[&](float at,float z) { return alongY ? Point{origin.x,at,z} : Point{at,origin.y,z}; };
                    if (!s.contains(p((from+to)*.5f,s.z))) continue;
                    for (float k=from;k<to;k+=2)
                        line(p(k,s.z+.035f),p(FMath::Min(to,k+1.15f),s.z+.035f),mint,2.f);
                }
            };
            if (axes==Symmetry::X) axis(true);
            else if (axes==Symmetry::Y) axis(false);
            else if (!customOrigin) {
                const float z=s.z+.04f;
                line({-.8f,0,z},{.8f,0,z},mint);
                line({0,-.8f,z},{0,.8f,z},mint);
            }
        }
    }
    auto pin=[&](Point p,const FLinearColor& color) {
        const float x=p.x,y=p.y,z=p.z+.055f,d=.48f;
        const Point e{x+d,y,z},n{x,y+d,z},w{x-d,y,z},s{x,y-d,z};
        line(e,n,color,3.f); line(n,w,color,3.f); line(w,s,color,3.f); line(s,e,color,3.f);
        if (axes!=Symmetry::Y) line({x,y-1.f,z},{x,y+1.f,z},color,2.f);
        if (axes!=Symmetry::X) line({x-1.f,y,z},{x+1.f,y,z},color,2.f);
        line({x,y,z},{x,y,z+.75f},color,2.f);
    };
    if (Cursor && (PickingOrigin || axes!=Symmetry::Off) && customOrigin) pin(origin,mint);
    if (Cursor && PickingOrigin && OriginGhost) pin(*OriginGhost,amber);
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
        const Point scalar=localScale(item);
        const Point s{prop->size.x*scalar.x,prop->size.y*scalar.y,prop->size.z*scalar.z};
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
    auto volumeOutline=[&](const Item& item,bool selected,bool failed) {
        const auto v=itemVolume(item);
        const auto ring=district::volumeRing(v,pc.Game.worldExtent());
        const int count=v.kind==district::VolumeKind::WallCylinder ? 32 : 4;
        const auto color=failed ? amber : v.kind==district::VolumeKind::FallBox ? redColor : blueColor;
        const float height=std::min(v.size.z,4096.f),stroke=selected ? 2.8f : 1.6f;
        for (int i=0;i<count;++i) {
            const auto a=ring[i],b=ring[(i+1)%count];
            const Point A{a.x,a.y,a.z+height},B{b.x,b.y,b.z+height};
            line(a,b,color,stroke); line(A,B,color,stroke);
            if (i% (count==32 ? 8 : 1)==0) line(a,A,color,stroke);
            if (count==4 && v.kind==district::VolumeKind::FallBox) line(A,ring[(i+2)%count],color);
        }
        FVector2D at;
        if (project({v.pos.x,v.pos.y,v.pos.z+std::min(v.size.z*.5f,1.f)},at)) {
            const Rect badge{float(at.X)-13,float(at.Y)-13,26,26};
            ui.box(badge,Ink::Background); edge(badge,selected ? Ink::Mint : Ink::Rule);
            ui.symbol({badge.x+3,badge.y+3,20,20},volumeGlyphs[int(v.kind)-1],
                v.kind==district::VolumeKind::FallBox ? Ink::Orange : Ink::Paper);
        }
    };
    auto marker=[&](const Item& item,bool selected,bool pending,float radius=padRadius) {
        const auto color=item.kind==Kind::Pad || item.kind==Kind::Antenna ? mint : item.kind==Kind::Blue ? blueColor : redColor;
        FVector2D at;
        const Point top{item.pos.x,item.pos.y,item.pos.z+.55f};
        if (!project(top,at)) return;
        const Rect r{float(at.X)-markerHalf,float(at.Y)-markerHalf,2*markerHalf,2*markerHalf};
        ui.box(r,Ink::Background); edge(r,selected ? Ink::Mint : MarkInk(item.kind));
        ui.symbol({r.x+3,r.y+3,r.w-6,r.h-6},pending ? Glyph::Waiting : MarkGlyph(item.kind),MarkInk(item.kind));
        if (selected) current(r);
        line(item.pos,top,color);
        if (item.kind==Kind::Antenna) return;
        if (item.kind!=Kind::Pad) { heading(item,color,1.15f); return; }
        Point before=item.pos;
        before.x+=radius; before.z+=.04f;
        for (int i=1;i<=16;++i) {
            const float angle=2*district::pi*i/16.f;
            const Point p{item.pos.x+radius*std::cos(angle),item.pos.y+radius*std::sin(angle),item.pos.z+.04f};
            line(before,p,color); before=p;
        }
        if (!pending && Cursor) {
            const Point a=top,b{item.landing.x,item.landing.y,item.landing.z+.10f};
            for (int i=0;i<12;i+=2)
                line(district::along(a,district::difference(b,a),i/12.f),district::along(a,district::difference(b,a),(i+1)/12.f),color);
            FVector2D landing;
            if (project(b,landing)) ui.symbol({float(landing.X)-10,float(landing.Y)-10,20,20},Glyph::Target,Ink::Mint);
        }
    };
    if (!Cursor && Modal==Dialog::None) {
        for (const auto& [id,item]:Map.doc.items)
            if (item.kind==Kind::Red || item.kind==Kind::Blue || item.kind==Kind::Antenna) marker(item,false,false);
        for (const auto& jumpPad:pc.Game.jumpPads) {
            Item item;
            item.kind=Kind::Pad; item.pos=jumpPad.center; item.landing=jumpPad.landing;
            marker(item,false,false,jumpPad.radius);
        }
        for (const auto& trail:pc.Game.trails) if (!trail.projectile) {
            auto tint=trail.weapon==district::Weapon::Spade ? amber : mint;
            tint.A=FMath::Clamp(trail.remaining/district::PulseTrail::duration,0.f,1.f);
            line(trail.start,trail.end,tint,2.2f);
        }
        for (const auto& shot:pc.Game.projectiles) {
            if (shot.weapon==district::Weapon::Bazooka)
                line(district::along(shot.position,shot.velocity,-.018f),shot.position,amber,4.f);
            FVector2D point;
            if (project(shot.position,point)) {
                const float px=float(point.X),py=float(point.Y);
                ui.box({px-3,py-3,6,6},shot.weapon==district::Weapon::Bazooka ? Ink::Orange : Ink::Mint);
            }
        }
        for (const auto& blast:pc.Game.blasts) {
            FVector2D point;
            if (!project(blast.position,point)) continue;
            const float s=12.f+40.f*(1.f-blast.remaining/district::blastDuration(blast.weapon));
            ui.symbol({float(point.X)-s*.5f,float(point.Y)-s*.5f,s,s},Glyph::Sun,Ink::Orange);
        }
        walkHUD();
        return;
    }
    const auto* chosen=SelectedItem();
    if (Cursor && Active==Tool::Tunnel) {
        const auto tunnelOrigin=Map.doc.symmetryOrigin.value_or(Point{});
        if (TunnelGhost && TunnelHitNormal) {
            const auto activeTunnel=Map.doc.tunnels.find(SelectedTunnel);
            const auto& dimensions=ReattachingTunnelPortal && activeTunnel!=Map.doc.tunnels.end() ? activeTunnel->second : DraftTunnel;
            const auto mouth=tunnelPortalOutline(*TunnelGhost,*TunnelHitNormal,dimensions.width,dimensions.height);
            for (size_t i=0;i<4;++i) line(mouth[i],mouth[(i+1)%4],mint,2.6f);
        }
        auto route=[&](const Tunnel& t,bool active) {
            const auto points=tunnelPath(t);
            const auto linked=active && t.id==SelectedTunnel ?
                pairedTunnelPoint(t,SelectedNode,Map.doc.symmetry,tunnelOrigin) : std::nullopt;
            for (size_t i=1;i<points.size();++i)
                line(points[i-1],points[i],active ? mint : blueColor,active ? 2.8f : 1.4f);
            if (t.rounded) for (size_t i=1;i<t.path.size();++i) {
                const auto a=t.path[i-1],d=district::difference(t.path[i],a);
                for (int j=0;j<10;j+=2)
                    line(district::along(a,d,j*.1f),district::along(a,d,(j+1)*.1f),mint,1.f);
            }
            for (size_t i=0;i<t.path.size();++i) {
                FVector2D p;
                if (!project(t.path[i],p)) continue;
                const Rect r{float(p.X)-12,float(p.Y)-12,24,24};
                const bool nodeSelected=active && t.id==SelectedTunnel && int(i)==SelectedNode;
                const bool partner=linked==int(i) && !nodeSelected;
                ui.box(r,nodeSelected ? Ink::Mint : partner ? Ink::Seafoam : Ink::Background);
                edge(r,active ? Ink::Mint : Ink::Seafoam);
                ui.symbol({r.x+3,r.y+3,18,18},partner ? Glyph::Link :
                    i==0 ? Glyph::Pin : i+1==t.path.size() ? Glyph::Exit : Glyph::Move,
                    nodeSelected || partner ? Ink::Background : active ? Ink::Mint : Ink::Paper);
            }
        };
        for (const auto& [id,t]:Map.doc.tunnels) {
            if (AxisMove && id==SelectedTunnel && SelectedNode>=0 && SelectedNode<int(t.path.size())) {
                route(moveTunnelPoint(t,SelectedNode,AxisMove->preview,Map.doc.symmetry,tunnelOrigin),true);
            } else route(t,id==SelectedTunnel);
        }
        if (!DraftTunnel.path.empty()) {
            auto preview=DraftTunnel;
            if (TunnelGhost) preview.path.push_back(*TunnelGhost);
            route(preview,true);
        } else if (!AxisMove && !contextPanel.contains(ui.mouseX,ui.mouseY) && !tunnelPanel.contains(ui.mouseX,ui.mouseY)
            && !toolStrip.contains(ui.mouseX,ui.mouseY) && !PickingOrigin) {
            if (const auto insert=FindTunnelInsert(pc,{ui.mouseX,ui.mouseY})) {
                const auto plan=insertTunnelPoint(Map.doc.tunnels.at(insert->id),insert->index,insert->point,
                    Map.doc.symmetry,tunnelOrigin);
                auto hint=[&](Point at,bool good) {
                    FVector2D p;
                    if (!project(at,p)) return;
                    const Rect r{float(p.X)-11,float(p.Y)-11,22,22};
                    ui.box(r,Ink::Background); edge(r,good ? Ink::Mint : Ink::Orange);
                    ui.symbol({r.x+2,r.y+2,18,18},good ? Glyph::Plus : Glyph::Close,good ? Ink::Mint : Ink::Orange);
                };
                if (plan) {
                    hint(plan->tunnel.path[plan->index],true);
                    if (plan->mirrorIndex && *plan->mirrorIndex!=plan->index)
                        hint(plan->tunnel.path[*plan->mirrorIndex],true);
                } else {
                    hint(insert->point,false);
                }
            } else if (TunnelGhost) {
                Tunnel preview{1,{*TunnelGhost},DraftTunnel.texture,DraftTunnel.rounded};
                if (Map.doc.symmetry!=Symmetry::Off) preview.path.push_back(mirror(*TunnelGhost,Map.doc.symmetry,
                    Map.doc.symmetryOrigin.value_or(Point{})));
                route(preview,true);
            }
        }
    }
    auto jointGlyph=[&](Point joint,bool snapped) {
        FVector2D point;
        if (!project(joint,point)) return;
        const float radius=snapped ? 17.f : 10.f, px=float(point.X),py=float(point.Y);
        const Rect badge{px-radius,py-radius,2*radius,2*radius};
        ui.box(badge,Ink::Background);
        edge(badge,snapped ? Ink::Mint : Ink::Seafoam);
        ui.symbol({badge.x+3,badge.y+3,badge.w-6,badge.h-6},Glyph::Link,snapped ? Ink::Mint : Ink::Paper);
    };
    for (const auto& [id,item]:Map.doc.items) {
        const bool picked=id==Selected || (chosen && chosen->mate==id);
        const bool hovered=id==Ghost.hovered;
        if (item.kind!=Kind::Prop) marker(item,picked || hovered,false);
        else if (propVolume(item.prop)!=district::VolumeKind::None) {
            if (ShowVolumes) volumeOutline(item,picked || hovered,false);
        } else if ((picked || hovered) && !(AxisMove && picked)) {
            outline(item,picked ? mint : FLinearColor(.82f,.87f,.82f,1.f));
            if (const auto* prop=FindProp(item.prop))
                for (const auto& socket:prop->rail) jointGlyph(worldRailSocket(item,socket).pos,false);
        }
    }
    if (PadStart.IsSet()) {
        marker(*PadStart,false,true);
        if (PadStart->pairMode!=Symmetry::Off) marker(mirrorItem(*PadStart,PadStart->pairMode),false,true);
    }
    auto drawGhost=[&](const Item& item,bool primary) {
        const auto color=Ghost.valid ? mint : amber;
        if (propVolume(item.prop)!=district::VolumeKind::None) volumeOutline(item,true,!Ghost.valid);
        else if (item.kind==Kind::Prop) outline(item,color);
        else if (item.kind==Kind::Pad && Active==Tool::Landing) {
            Point start=item.pos; start.z+=.55f;
            line(start,item.landing,color,2.8f);
        } else if (item.kind!=Kind::Antenna) heading(item,color,1.3f);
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
    if (Ghost.railJoint.IsSet() && Ghost.valid) jointGlyph(*Ghost.railJoint,true);
    if (!Ghost.item.IsSet() && Active!=Tool::Pick && Active!=Tool::Tunnel && Modal==Dialog::None &&
        (!Cursor || (!toolStrip.contains(ui.mouseX,ui.mouseY) && !palettePanel.contains(ui.mouseX,ui.mouseY) &&
            !contextPanel.contains(ui.mouseX,ui.mouseY)))) {
        const float cx=Cursor ? ui.mouseX : 640.f,cy=Cursor ? ui.mouseY : 360.f;
        ui.symbol({cx+12,cy+7,22,22},Glyph::Close,Ink::Orange);
    }
    if (Cursor && Modal==Dialog::None) if (const auto anchor=AxisAnchor()) {
        const auto arrows=ProjectAxes(pc,*anchor);
        const FLinearColor colors[]={{1.f,.24f,.19f,1.f},{.25f,1.f,.38f,1.f},{.25f,.65f,1.f,1.f}};
        const char* labels[]={"X","Y","Z"};
        auto stroke=[&](FVector2D a,FVector2D b,FLinearColor tint,float width) {
            hud.DrawLine(x+a.X*scale,y+a.Y*scale,x+b.X*scale,y+b.Y*scale,tint,width*scale);
        };
        for (int i=0;i<3;++i) {
            if (arrows[i].unitsPerPixel<=0) continue;
            const auto base=arrows[i].origin,d=arrows[i].direction,head=base+d*70,a=base+d*18;
            const FVector2D perp(-d.Y,d.X);
            const bool moving=AxisMove && AxisMove->axis==i;
            const auto tint=moving ? FLinearColor(1,.91f,.37f,1.f) : colors[i];
            stroke(a,head,FLinearColor::Black,moving ? 7.f : 6.f);
            stroke(a,head,tint,moving ? 4.f : 3.f);
            stroke(head,head-d*13+perp*6,tint,3.f);
            stroke(head,head-d*13-perp*6,tint,3.f);
            const auto label=head+d*11;
            ui.text(float(label.X)-4,float(label.Y)-7,13,labels[i],Ink::Paper);
        }
    }
    {
        ui.box(toolStrip,Ink::Background);
        action(editMode,Glyph::Pointer,"マップ編集",Active!=Tool::Tunnel);
        action(tunnelTool,Glyph::Link,"トンネル",Active==Tool::Tunnel,true,"T");
        action(mode,Glyph::Walk,"歩く",false,true,modeKey);
        action(undo,Glyph::Back,"戻す",false,Map.canUndo());
        action(redo,Glyph::Retry,"やり直し",false,Map.canRedo());
        action(save,Glyph::Save,"保存",false,true);
        action(builderui::exit,Glyph::Back,"一覧へ",false,true);
        action(frameView,Glyph::Target,"全体／選択",false,true,"F");
        action(exportMap,Glyph::ArrowDown,"書き出す");
        ui.box(contextPanel,Ink::Background);
        if (Active!=Tool::Tunnel) {
        action(pick,Glyph::Pointer,"選択",Active==Tool::Pick);
        action(red,Glyph::Flag,"赤出現",Active==Tool::Red);
        ui.box({red.x+4,red.y+4,4,15},Ink::RedTeam);
        action(blue,Glyph::Shield,"青出現",Active==Tool::Blue);
        ui.box({blue.x+4,blue.y+4,4,15},Ink::BlueTeam);
        action(pad,Glyph::Jump,Active==Tool::Landing ? "着地点" : "ジャンプ",Active==Tool::Pad || Active==Tool::Landing);
        action(antenna,Glyph::Antenna,"アンテナ",Active==Tool::Antenna);
        action(grab,Glyph::Move,"移動",Active==Tool::Grab,chosen!=nullptr);
        const bool canTurn=Active!=Tool::Landing && (Active!=Tool::Pick || chosen);
        action(rotateLeft,Glyph::ChevronLeft,"左回転",false,canTurn,"Q");
        action(rotateRight,Glyph::ChevronRight,"右回転",false,canTurn,"E");
        action(replace,Glyph::Swap,"置き換え",Replacing,chosen && chosen->kind==Kind::Prop);
        action(terrain,Glyph::Building,"地形ブロック",false,true,"B");
        action(duplicate,Glyph::Copy,"複製",Duplicating,Active==Tool::Pick && chosen && chosen->kind==Kind::Prop,"9");
        }
        action(trash,Glyph::Trash,"削除",false,chosen!=nullptr || (Active==Tool::Tunnel && SelectedTunnel));
        if (Active==Tool::Tunnel) {
            ui.box({360,590,617,44},Ink::Background);
            ui.symbol({370,598,26,26},SelectedNode!=INDEX_NONE ? Glyph::Move : Glyph::Link,Ink::Mint);
            ui.text(406,604,14,SelectedNode!=INDEX_NONE ? "X／Y／Zの矢印をドラッグ   右クリックで選択解除" :
                "入口と出口を先に置く   完成した線をクリックして点を追加",Ink::Paper);
        } else if (Active==Tool::Pick && !PickingOrigin) {
            ui.text(367,591,14,chosen && chosen->kind==Kind::Prop ? "モデルの矢印をドラッグ: XYZ移動" :
                "WASD: 移動  Shift: 下  Space: 上",Ink::Paper);
            ui.text(367,610,14,"中ドラッグ: 回転  Shift＋中ドラッグ: パン  ホイール: ズーム",Ink::Paper);
        } else {
            ui.box({366,593,340,42},Ink::Background);
            ui.symbol({373,600,27,27},Glyph::Check,Ink::Mint);
            ui.text(406,606,15,PickingOrigin ? "左クリックで設定" : "左クリックで確定",Ink::Paper);
            ui.symbol({538,600,27,27},Glyph::Close,Ink::Paper);
            ui.text(571,606,15,"右クリックで取消",Ink::Paper);
            const Prop* held=Ghost.item.IsSet() && Ghost.item->kind==Kind::Prop ? FindProp(Ghost.item->prop) : nullptr;
            if (held && !held->rail.IsEmpty()) {
                ui.box({715,593,151,42},Ink::Background);
                ui.symbol({721,600,27,27},Glyph::Link,Ghost.railJoint.IsSet() ? Ink::Mint : Ink::Paper);
                ui.text(751,606,14,"Alt: 自由配置",Ink::Paper);
            }
        }
        if (!PickingOrigin && ((chosen && chosen->kind==Kind::Prop) || Active==Tool::Prop)) {
            ui.box({877,593,223,42},Ink::Background);
            ui.symbol({884,600,27,27},Glyph::ZoomIn,Ink::Paper);
            ui.text(918,606,14,"Ctrl＋ホイール: 拡縮",Ink::Paper);
        }
        for (int i=0;i<4;++i) {
            const auto r=symmetry(i);
            const bool active=Map.doc.symmetry==Symmetry(i);
            action(r,i==0 ? Glyph::Close : i==3 ? Glyph::Target : Glyph::None,symmetryNames[i],active);
            if (i==1 || i==2) {
                const auto fg=active ? Ink::Background : Ink::Paper;
                const float cx=r.x+r.w*.5f,cy=r.y+12;
                if (i==1) {
                    ui.box({cx-1,cy-8,2,16},fg);
                    ui.box({cx-11,cy-2,6,4},fg); ui.box({cx+5,cy-2,6,4},fg);
                } else {
                    ui.box({cx-11,cy-1,22,2},fg);
                    ui.box({cx-2,cy-11,4,6},fg); ui.box({cx-2,cy+5,4,6},fg);
                }
            }
        }
        action(symmetryOrigin,Glyph::Target,PickingOrigin ? "面をクリック" : "対称の基準点",PickingOrigin,true,"P");
        action(volumeVisibility,ShowVolumes ? Glyph::View : Glyph::EyeClosed,
            ShowVolumes ? "判定：表示" : "判定：非表示",false);
        if (Active==Tool::Tunnel) {
            const auto t=Map.doc.tunnels.find(SelectedTunnel);
            const bool rounded=t==Map.doc.tunnels.end() ? DraftTunnel.rounded : t->second.rounded;
            action(tunnelCurve,rounded ? Glyph::Retry : Glyph::Move,rounded ? "曲線" : "直角／直線",rounded);
            action(tunnelTexture,Glyph::Settings,"通路設定");
            const bool portal=t!=Map.doc.tunnels.end() && (SelectedNode==0 || SelectedNode==int(t->second.path.size())-1);
            action(tunnelAttach,Glyph::Pin,"口を面に貼る",ReattachingTunnelPortal,portal);
            action(tunnelNew,Glyph::Plus,"新しい経路");
            ui.symbol({364,154,24,24},SelectedNode!=INDEX_NONE ? Glyph::Move : Glyph::Link,Ink::Mint);
            ui.text(401,157,17,ReattachingTunnelPortal ? "貼り付ける壁や床をクリック" : SelectedNode!=INDEX_NONE ? "経路点を編集中" :
                !DraftTunnel.path.empty() ? "出口を選ぶ" : "経路の線で点を追加",Ink::Paper);
            ui.box(tunnelPanel,Ink::Background);
            edge(tunnelPanel,Ink::Seafoam);
            ui.symbol({34,107,36,36},Glyph::Link,Ink::Mint);
            ui.text(84,109,22,"トンネル編集",Ink::Paper);
            const Glyph steps[]={Glyph::Pin,Glyph::Exit,Glyph::Plus,Glyph::Move};
            const char* lines[]={"入口をクリック","出口をクリック","完成した線をクリック","矢印をつかんで移動"};
            for (int i=0;i<4;++i) {
                const float at=153.f+i*41.f;
                ui.box({34,at,290,35},Ink::Panel);
                ui.symbol({42,at+5,25,25},steps[i],Ink::Mint);
                ui.text(80,at+7,16,lines[i],Ink::Paper);
            }
            ui.text(35,324,12,"Alt＋ホイール：空中の高さ",Ink::Muted);
        }
        if (Active!=Tool::Tunnel) {
        for (int i=0;i<3;++i)
            action(volumeTool(i),volumeGlyphs[i],volumeNames[i],
                Active==Tool::Prop && Props.IsValidIndex(PaletteAsset) && VolumeIndex(Props[PaletteAsset].id)==i);
        ui.box(palettePanel,Ink::Background);
        if (Replacing) {
            ui.symbol({37,108,38,35},Glyph::Swap,Ink::Mint);
            ui.text(86,117,21,"同じ大きさの部品",Ink::Paper);
        } else {
            action(tab(0),Glyph::Folder,"全て",Role==INDEX_NONE);
            for (int i=0;i<4;++i) action(tab(i+1),roleGlyphs[i],roleNames[i],Role==i);
        }

        const int start=PalettePage*paletteCount;
        for (int i=0;i<paletteCount && Palette.IsValidIndex(start+i);++i) {
            const int index=Palette[start+i];
            const auto& prop=Props[index];
            const Rect r=tile(i);
            ui.box(r,Ink::Panel); edge(r,r.contains(ui.mouseX,ui.mouseY) ? Ink::Seafoam : Ink::Grid);
            if (!image({r.x+6,r.y+4,r.w-12,r.h-8},prop.thumb.Get()))
                ui.symbol({r.x+24,r.y+15,50,50},VolumeIndex(prop.id)>=0 ? volumeGlyphs[VolumeIndex(prop.id)] :
                    prop.id==TEXT("terrain-block") ? Glyph::Building : roleGlyphs[prop.role],Ink::Muted);
            const float longest=FMath::Max3(prop.size.x,prop.size.y,prop.size.z);
            const int marks=1+int(longest>=2)+int(longest>=5)+int(longest>=12)+int(longest>=25);
            ui.box({r.x+4,r.y+r.h-15,31,11},Ink::Background);
            for (int j=0;j<5;++j)
                ui.box({r.x+7+j*5,r.y+r.h-11-j,3,3.f+j},j<marks ? Ink::Mint : Ink::Grid);
            if (PaletteAsset==index && Active==Tool::Prop) current(r);
            else if (PaletteFocus==start+i) edge(r,Ink::Paper);
        }
        if (Palette.IsEmpty()) {
            ui.symbol({150,289,64,64},Glyph::Search,Ink::Muted);
            ui.text(76,368,18,"候補がありません",Ink::Paper);
        }
        const Prop* detail=chosen && chosen->kind==Kind::Prop ? FindProp(chosen->prop) : nullptr;
        Point displaySize=detail && isBlock(*chosen) ? localScale(*chosen) :
            detail ? district::along({},detail->size,Active==Tool::Grab ? SizeScale : chosen->scale) : Point{};
        if (detail && Active==Tool::Grab && isBlock(*chosen)) displaySize=district::along({},BlockDraft.boxSize,SizeScale);
        if (Props.IsValidIndex(PaletteAsset) && Active==Tool::Prop) {
            detail=&Props[PaletteAsset];
            displaySize=district::along({},detail->id==TEXT("terrain-block") ? BlockDraft.boxSize : detail->size,SizeScale);
        }
        for (int i=0;i<paletteCount && Palette.IsValidIndex(start+i);++i)
            if (tile(i).contains(ui.mouseX,ui.mouseY)) {
                detail=&Props[Palette[start+i]];
                displaySize=detail->id==TEXT("terrain-block") ? BlockDraft.boxSize : detail->size;
                break;
            }
        if (detail) {
            ui.text(35,603,15,TCHAR_TO_UTF8(*detail->name.Left(23)),Ink::Paper);
            const auto s=displaySize;
            ui.text(35,622,13,TCHAR_TO_UTF8(*FString::Printf(TEXT("%.2f × %.2f × %.2f m"),s.x,s.y,s.z)),Ink::Muted);
        }
        action(palettePrev,Glyph::ChevronLeft,"前",false,PalettePage>0);
        action(paletteNext,Glyph::ChevronRight,"次",false,PalettePage<LastPage(Palette.Num(),paletteCount));
        ui.text(122,644,13,"小さい順",Ink::Paper);
        ui.text(122,663,13,TCHAR_TO_UTF8(*FString::Printf(TEXT("%d / %d"),PalettePage+1,LastPage(Palette.Num(),paletteCount)+1)),Ink::Muted);
        }
    }
    if (Active==Tool::Landing) {
        ui.box({514,205,252,48},Ink::Panel);
        ui.symbol({523,214,29,29},Glyph::Jump,Ink::Mint);
        ui.symbol({560,216,25,25},Glyph::ChevronRight,Ink::Paper);
        ui.symbol({592,214,28,28},Glyph::Target,Ink::Paper);
        ui.text(631,217,18,"着地点を選ぶ",Ink::Paper);
    }
    if (Modal==Dialog::None) {
        warning({359,648,366,42});
    } else if (Modal==Dialog::Block) {
        ui.box({0,0,1280,720},Ink::Glass);
        ui.box(blockPanel,Ink::Background); edge(blockPanel,Ink::Mint);
        ui.symbol({278,157,31,31},Glyph::Building,Ink::Mint);
        ui.text(322,158,23,TunnelTextureDialog ? "通路設定" : BlockDialogHollow ? "中空の箱" : "地形ブロック",Ink::Paper);
        if (!TunnelTextureDialog) {
        ui.symbol({288,209,29,29},Glyph::Move,Ink::Paper);
        ui.text(325,213,16,"大きさ (m)",Ink::Paper);
        const char* axesText[]={"幅 X","奥行き Y","高さ Z"};
        for (int i=0;i<3;++i) ui.text(blockField(i).x,190,15,axesText[i],Ink::Paper);
            action(blockHollow,Glyph::Room,"中空の箱",BlockDialogHollow);
        } else {
            ui.text(tunnelWidthField.x,190,15,"内幅 (m)",Ink::Paper);
            ui.text(tunnelHeightField.x,190,15,"内高 (m)",Ink::Paper);
            const char* faces[]={"床","壁","天井"};
            const Glyph icons[]={Glyph::Road,Glyph::Facade,Glyph::Sun};
            for (int i=0;i<3;++i) action(tunnelSurface(i),icons[i],faces[i],i==TunnelSurfaceIndex);
        }
        ui.box(blockSample,Ink::Panel); edge(blockSample,Ink::Grid);
        if (!image(blockSample,BlockImage(BlockDialogTexture))) ui.symbol({339,341,80,80},Glyph::Photo,Ink::Muted);
        const Glyph categoryGlyphs[]={Glyph::Terrain,Glyph::Road,Glyph::House,Glyph::Facade,Glyph::Settings,Glyph::Shield};
        const int count=BlockCategoryCount();
        const int extra=count-BlockCategories.Num();
        for (int i=0;i<count;++i) {
            const auto r=blockTab(i,count);
            ui.box(r,i==BlockCategoryIndex ? Ink::Mint : Ink::Panel);
            edge(r,Ink::Grid);
            const auto fg=i==BlockCategoryIndex ? Ink::Background : Ink::Paper;
            ui.symbol({r.x+3,r.y+8,17,17},i<extra ? Glyph::Link : categoryGlyphs[i-extra],fg);
            ui.text(r.x+22,r.y+10,11,i<extra ? "専用" : TCHAR_TO_UTF8(*BlockCategoryAt(i).name),fg);
            if (i==BlockCategoryIndex) ui.symbol({r.x+r.w-15,r.y+3,12,12},Glyph::Check,Ink::Background);
        }
        if (BlockCategoryIndex>=0 && BlockCategoryIndex<count) {
            const auto& options=BlockCategoryAt(BlockCategoryIndex).textures;
            for (int i=0;i<options.Num();++i) {
                const auto& option=options[i];
                const auto r=blockTile(i);
                const std::string key=TCHAR_TO_UTF8(*option.id);
                ui.box(r,Ink::Panel);
                image({r.x+4,r.y+4,r.w-8,r.h-23},BlockImage(key));
                ui.text(r.x+7,r.y+r.h-18,13,TCHAR_TO_UTF8(*option.name),Ink::Paper);
                edge(r,r.contains(ui.mouseX,ui.mouseY) ? Ink::Seafoam : Ink::Grid);
                if (key==BlockDialogTexture) current(r);
            }
        }
        warning({280,480,713,33});
        action(blockImport,Glyph::Upload,"画像を選ぶ");
        action(blockCancel,Glyph::Back,"戻る",false,true,"Esc");
        action(blockAccept,Glyph::Check,TunnelTextureDialog || BlockDialogMode==BlockMode::Selected ? "適用" : "配置へ",true);
    }
    else {
        ui.box({0,0,1280,720},Ink::Glass); ui.box(dialogPanel,Ink::Background); edge(dialogPanel,Ink::Mint);
        ui.symbol({417,249,42,42},Modal==Dialog::Save ? Glyph::Save : Glyph::Warning,
            Modal==Dialog::Save ? Ink::Mint : Ink::Orange);
        bool leave=Modal==Dialog::Leave;
        ui.text(474,251,24,leave ? "保存せず一覧に戻りますか？" :
            Modal==Dialog::Overwrite ? "同じ名前のマップを上書きしますか？" :
            Exporting ? "本体用に書き出す" : "マップを保存",Ink::Paper);
        if (Modal==Dialog::Overwrite) ui.text(419,326,19,TCHAR_TO_UTF8(*OverwriteName.Left(28)),Ink::Paper);
        if (Modal==Dialog::Save) warning({418,367,444,32});
        action(cancel,Glyph::Back,"戻る",false,true,"Esc");
        action(accept,leave ? Glyph::Back : Exporting ? Glyph::ArrowDown : Glyph::Save,
            leave ? "一覧へ" : Exporting ? "書き出す" : "保存",true,true,"Enter");
    }
}
}
