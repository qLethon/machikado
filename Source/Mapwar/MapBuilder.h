#pragma once

#include "CoreMinimal.h"
#include "MapBuilderModel.h"
#include "MenuFeedback.h"
#include "UObject/StrongObjectPtr.h"

class AMapwarController;
class AMapwarHUD;
class SEditableTextBox;
class SWidget;
class UMaterialInterface;
class UProceduralMeshComponent;
class UTexture2D;

namespace mapbuilder::editor {
class FMapwarBuilder {
public:
    void Open(AMapwarController& pc);
    void Close(AMapwarController& pc);
    void Tick(AMapwarController& pc,float dt,float x,float y,bool click);
    void Draw(AMapwarHUD& hud,const AMapwarController& pc,const menu::Canvas& ui,float scale,float x,float y) const;
    bool ShowsCursor() const { return Screen!=Page::Editing || Cursor || Modal!=Dialog::None; }
    bool IsClosed() const { return PendingExit; }

private:
    enum class Page { Stages, Saves, Editing };
    enum class Dialog { None, Save, Overwrite, Leave };
    enum class Tool { Pick, Prop, Red, Blue, Pad, Grab, Landing };
    using Item=mapbuilder::Item;
    using Id=mapbuilder::Id;
    using Point=mapbuilder::Point;
    using Symmetry=mapbuilder::Symmetry;
    struct Stage {
        FString id,name;
        std::vector<mapbuilder::Surface> build,walk;
        TStrongObjectPtr<UTexture2D> thumb;
        float extent=0;
        bool hasFall=false;
    };
    struct AssetGeometry {
        struct Section {
            TArray<FVector> positions,normals;
            TArray<FVector2D> uv,fineUV;
            TArray<int32> indices;
            TStrongObjectPtr<UMaterialInterface> paint;
        };
        TArray<Section> sections;
        std::vector<district::WorldCollision::Face> faces;
    };
    struct Prop {
        FString id,name;
        int role=0;
        Point size{};
        bool thumbTried=false;
        TStrongObjectPtr<UTexture2D> thumb;
        TUniquePtr<AssetGeometry> geometry;
    };
    struct Preview {
        TOptional<Item> item,mate;
        bool valid=false;
        Id hovered=0;
    };
    struct WorldRay { Point from,to; };
    struct PadLink { Id id=0; int32 slot=INDEX_NONE; };
    struct RenderProp { TWeakObjectPtr<UProceduralMeshComponent> mesh; FString prop; };

    Page Screen=Page::Stages;
    Dialog Modal=Dialog::None;
    Tool Active=Tool::Pick;
    enum class Status { None, StageError, DataError, NoSurface, PairedSurface, Limit, ReadError, WriteError };
    Status Notice=Status::None;
    bool Cursor=true,Dirty=false,OldChase=true,OldCollision=false,Replacing=false;
    district::Mode OldMode=district::Mode::FreeForAll;
    FString ReturnFolder,SaveName,PendingName,OverwriteName;
    TOptional<int> PendingStage;
    uint64 LaunchFrame=0;
    int CatalogFocus=0,Role=0,PaletteFocus=0,PalettePage=0;
    int EditingStage=INDEX_NONE;
    int PaletteAsset=INDEX_NONE;
    Id Selected=0;
    float Yaw=0;
    TOptional<Item> PadStart;
    Preview Ghost;
    TArray<FString> Saves;
    TArray<Stage> Stages;
    TArray<Prop> Props;
    TMap<FString,int32> PropIndex;
    TArray<int32> Palette;
    mapbuilder::History Map;
    TStrongObjectPtr<UMaterialInterface> Photo,GhostMaterial;
    TMap<Id,RenderProp> Rendered;
    RenderProp GhostMesh[2];
    TArray<PadLink> Pads;
    TSharedPtr<SEditableTextBox> NameBox;
    TSharedPtr<SWidget> NameLayer;
    bool SaveRequested=false,CancelRequested=false;
    bool PendingExit=false;

    void ReadCatalog();
    void ListSaves();
    bool Start(AMapwarController& pc,int index,mapbuilder::Document doc,const FString& name);
    void EndSession(AMapwarController& pc);
    void RefreshPalette();
    void LoadThumbs();
    bool PrepareProp(Prop& prop);
    Prop* FindProp(const std::string& id);
    const Prop* FindProp(const std::string& id) const;
    const Item* SelectedItem() const;
    void SelectTool(AMapwarController& pc,Tool tool);
    void ChooseProp(AMapwarController& pc,int index);
    void OpenSave(AMapwarController& pc);
    void CloseSave(AMapwarController& pc);
    void ConfirmSave(AMapwarController& pc,bool overwrite);
    void Tell(AMapwarController& pc,menufeedback::Event event,Status status=Status::None);
    bool CatalogInput(AMapwarController& pc,float x,float y,bool click);
    bool EditingInput(AMapwarController& pc,float x,float y,bool click);
    bool UpdateModal(AMapwarController& pc,float x,float y,bool click);
    void ResetTool();
    void ChangeSymmetry(AMapwarController& pc,Symmetry mode);
    void Rotate(AMapwarController& pc,float angle);
    void EditSelection(AMapwarController& pc,const TOptional<Item>& changed,
                       const TOptional<Item>& changedMate={});
    void ApplyEdit(AMapwarController& pc,const mapbuilder::Edit* edit,bool forward);
    void ApplyObject(AMapwarController& pc,const Item* before,const Item* after);
    void SyncPad(AMapwarController& pc,Id id,const Item* after);
    TOptional<WorldRay> MakeRay(AMapwarController& pc) const;
    void PreviewAt(AMapwarController& pc,const TOptional<WorldRay>& ray);
    void CommitAt(AMapwarController& pc);
    bool FitsWorld(float extent,const Item& item) const;
    bool FindContact(const AMapwarController& pc,Point pos,Id ignore,Id mate,bool buildOnly) const;
    bool IsSupported(const AMapwarController& pc,const mapbuilder::Hit& hit,bool buildOnly) const;
    void UpdateModel(AMapwarController& pc,RenderProp& state,const Item* item,bool ghost);
    void SyncGhosts(AMapwarController& pc);
    void TrySpawn(AMapwarController& pc) const;
};
}
