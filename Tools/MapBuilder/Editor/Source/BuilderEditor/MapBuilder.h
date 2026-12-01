#pragma once

#include "CoreMinimal.h"
#include "MapBuilderModel.h"
#include "BuilderFeedback.h"
#include "UObject/StrongObjectPtr.h"

class ABuilderController;
class ABuilderHUD;
class SEditableTextBox;
class SWidget;
class UMaterialInterface;
class UProceduralMeshComponent;
class UTexture2D;
class FExerciseBuilderApp;
namespace menu { struct Canvas; }

namespace mapbuilder::editor {
class FMapwarBuilder {
public:
    void Open(ABuilderController& pc);
    void Close(ABuilderController& pc);
    void Tick(ABuilderController& pc,float dt,float x,float y,bool click);
    void Draw(ABuilderHUD& hud,const ABuilderController& pc,const menu::Canvas& ui,float scale,float x,float y) const;
    bool ShowsCursor() const { return Screen!=Page::Editing || Cursor || Modal!=Dialog::None; }
    bool IsClosed() const { return PendingExit; }

private:
    friend class ::FExerciseBuilderApp;
    enum class Page { Stages, Saves, Editing };
    enum class Dialog { None, Save, Overwrite, Leave, Block };
    enum class BlockMode { New, Selected, Preview };
    enum class Tool { Pick, Prop, Red, Blue, Pad, Grab, Landing, Tunnel, Antenna };
    using Item=mapbuilder::Item;
    using Id=mapbuilder::Id;
    using Point=mapbuilder::Point;
    using Symmetry=mapbuilder::Symmetry;
    struct Stage {
        FString id,name;
        std::vector<mapbuilder::Surface> build,walk;
        TStrongObjectPtr<UTexture2D> thumb;
        float extent=0;
        bool hasFall=false,hasRoadOverlay=false;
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
        TArray<mapbuilder::RailSocket> rail;
        int railWidth=0;
        bool catalogHidden=false;
        bool thumbTried=false;
        TStrongObjectPtr<UTexture2D> thumb;
        TUniquePtr<AssetGeometry> geometry;
    };
    struct Preview {
        TOptional<Item> item,mate;
        TOptional<Point> railJoint;
        bool valid=false;
        Id hovered=0;
    };
    struct WorldRay { Point from,to; };
    struct PadLink { Id id=0; int32 slot=INDEX_NONE; };
    struct RenderProp {
        TWeakObjectPtr<UProceduralMeshComponent> mesh;
        FString prop;
        Point dims{};
        std::string texture;
    };
    struct BlockTexture { FString id,name; };
    struct BlockCategory { FString name; TArray<BlockTexture> textures; };

    Page Screen=Page::Stages;
    Dialog Modal=Dialog::None;
    Tool Active=Tool::Pick;
    enum class Status { None, StageError, DataError, NoSurface, PairedSurface, Limit, ReadError, WriteError, BlockSize, BlockImage, TunnelPath, TunnelMirror, TunnelWidth, TunnelHeight };
    Status Notice=Status::None;
    bool Cursor=true,Dirty=false,Replacing=false,Exporting=false,Duplicating=false;
    FString SaveName,PendingName,OverwriteName;
    TOptional<int> PendingStage;
    uint64 LaunchFrame=0;
    int CatalogFocus=0,Role=INDEX_NONE,PaletteFocus=0,PalettePage=0;
    int EditingStage=INDEX_NONE;
    int PaletteAsset=INDEX_NONE;
    Id Selected=0;
    float Yaw=0,SizeScale=1.f;
    TOptional<Item> PadStart;
    bool PickingOrigin=false;
    TOptional<Point> OriginGhost;
    TOptional<float> AirZ;
    bool DuplicateReflected=false;
    Preview Ghost;
    TArray<FString> Saves;
    TArray<Stage> Stages;
    TArray<Prop> Props;
    TMap<FString,int32> PropIndex;
    TArray<int32> Palette;
    mapbuilder::History Map;
    mapbuilder::TunnelGeometry Carved;
    mapbuilder::Tunnel DraftTunnel{0,{},"tunnel-tile-wall",false,mapbuilder::defaultTunnelWidth,"tunnel-tile-floor","tunnel-tile-ceiling"};
    Id SelectedTunnel=0;
    int SelectedNode=INDEX_NONE;
    bool ShowVolumes=true;
    struct AxisArrow { FVector2D origin{},direction{}; float unitsPerPixel=0; };
    struct AxisDrag { int axis; FVector2D start,direction; Point before,preview; float unitsPerPixel; };
    TOptional<AxisDrag> AxisMove;
    struct TunnelInsert { Id id; int index; Point point; };
    TOptional<Point> TunnelGhost;
    TOptional<Point> TunnelHitNormal;
    bool ReattachingTunnelPortal=false;
    bool TunnelTextureDialog=false;
    int TunnelSurfaceIndex=1;
    std::array<std::string,3> TunnelDialogTextures;
    mapbuilder::OrbitCamera Orbit;
    TOptional<Point> OrbitGrab;
    FVector2D OrbitGrabCursor{};
    TStrongObjectPtr<UMaterialInterface> Photo,GhostMaterial;
    TMap<Id,RenderProp> Rendered;
    RenderProp GhostMesh[2];
    TArray<PadLink> Pads;
    TSharedPtr<SEditableTextBox> NameBox;
    TSharedPtr<SWidget> NameLayer;
    TSharedPtr<SEditableTextBox> BlockFields[3];
    Item BlockDraft;
    bool BlockDialogHollow=false;
    BlockMode BlockDialogMode=BlockMode::New;
    std::string BlockDialogTexture=mapbuilder::defaultBlockTexture;
    int BlockCategoryIndex=0,BlockTextureFocus=0;
    TArray<BlockCategory> BlockCategories;
    TArray<BlockCategory> TunnelCategories;
    mutable TMap<FString,TStrongObjectPtr<UTexture2D>> BlockImages;
    TMap<FString,TStrongObjectPtr<UMaterialInterface>> BlockPaints;
    bool SaveRequested=false,CancelRequested=false;
    bool PendingExit=false;
    bool WalkSpawnPending=false;

    void ReadCatalog();
    void ReadBlockLibrary();
    int BlockCategoryCount() const;
    const BlockCategory& BlockCategoryAt(int i) const;
    void FocusBlockTexture();
    UTexture2D* BlockImage(const std::string& id) const;
    UMaterialInterface* BlockPaint(const std::string& id);
    void OpenBlock(ABuilderController& pc,bool forceNew=false,bool textureOnly=false);
    bool SetBlockProperties(ABuilderController& pc,Point size,const std::string& texture,BlockMode mode);
    bool BlockInput(ABuilderController& pc,float x,float y,bool click);
    void ListSaves();
    bool Start(ABuilderController& pc,int index,mapbuilder::Document doc,const FString& name);
    void EndSession(ABuilderController& pc);
    void RefreshPalette();
    void LoadThumbs();
    bool PrepareProp(Prop& prop);
    Prop* FindProp(const std::string& id);
    const Prop* FindProp(const std::string& id) const;
    const Item* SelectedItem() const;
    void SelectTool(ABuilderController& pc,Tool tool);
    void ChooseProp(ABuilderController& pc,int index);
    void OpenSave(ABuilderController& pc,bool exporting=false);
    void CloseSave(ABuilderController& pc);
    void ConfirmSave(ABuilderController& pc,bool overwrite);
    void Tell(ABuilderController& pc,menufeedback::Event event,Status status=Status::None);
    bool CatalogInput(ABuilderController& pc,float x,float y,bool click);
    bool EditingInput(ABuilderController& pc,float x,float y,bool click,bool& previewChanged);
    bool UpdateModal(ABuilderController& pc,float x,float y,bool click);
    bool OrbitInput(ABuilderController& pc,float x,float y);
    void FrameOrbit();
    void UpdateOrbit(ABuilderController& pc) const;
    void ResetTool();
    void CancelTool(ABuilderController& pc);
    void BeginDuplicate(ABuilderController& pc);
    void ChangeSymmetry(ABuilderController& pc,Symmetry mode);
    void Rotate(ABuilderController& pc,float angle);
    bool Resize(ABuilderController& pc,int steps);
    void EditSelection(ABuilderController& pc,const TOptional<Item>& changed,
                       const TOptional<Item>& changedMate={});
    void ApplyEdit(ABuilderController& pc,const mapbuilder::Edit* edit,bool forward);
    void ApplyObject(ABuilderController& pc,const Item* before,const Item* after);
    void SyncPad(ABuilderController& pc,Id id,const Item* after);
    TOptional<WorldRay> MakeRay(ABuilderController& pc) const;
    void PreviewAt(ABuilderController& pc,const TOptional<WorldRay>& ray);
    bool SnapRail(const ABuilderController& pc,const WorldRay& ray,const std::optional<Hit>& hit,
                  Id ignore,Id mate,Item& item,Point& joint) const;
    void CommitAt(ABuilderController& pc);
    bool FitsWorld(float extent,const Item& item) const;
    bool OnRoadDeck(Point p) const;
    bool FindContact(const ABuilderController& pc,Point pos,Id ignore,Id mate,bool forProp) const;
    // The document as exported: without a placed antenna, one goes on the highest
    // surface at the map centre so the game always receives a scanner point.
    mapbuilder::Document ExportDocument(const ABuilderController& pc) const;
    bool IsSupported(const ABuilderController& pc,const mapbuilder::Hit& hit,bool forProp) const;
    void UpdateModel(ABuilderController& pc,RenderProp& state,const Item* item,bool ghost);
    void SyncGhosts(ABuilderController& pc);
    void TrySpawn(ABuilderController& pc) const;
    void UpdateCarvedScene(ABuilderController& pc);
    void ApplyCarvedProp(ABuilderController& pc,const Item& item);
    void PreviewTunnel(ABuilderController& pc,const TOptional<WorldRay>& ray);
    void CommitTunnelPoint(ABuilderController& pc,bool waypoint,bool orthogonal);
    bool CommitTunnel(ABuilderController& pc,const mapbuilder::Tunnel& tunnel);
    int TunnelHandle(const ABuilderController& pc,float x,float y,Id& id) const;
    TOptional<TunnelInsert> FindTunnelInsert(const ABuilderController& pc,FVector2D pointer) const;
    bool ProjectEditPoint(const ABuilderController& pc,Point point,FVector2D& out) const;
    TOptional<Point> AxisAnchor() const;
    std::array<AxisArrow,3> ProjectAxes(const ABuilderController& pc,Point point) const;
    bool AxisInput(ABuilderController& pc,float x,float y,bool click);
    bool ApplyAxisDestination(ABuilderController& pc,Point position);
    static TOptional<Point> PointOnPlane(const WorldRay& ray,float z);
};
}
