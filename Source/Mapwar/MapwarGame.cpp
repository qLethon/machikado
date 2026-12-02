#include "MapwarGame.h"
#include "BuilderVolumeManifest.h"
#include "MapBuilder.h"
#include "DistrictMeshIO.h"
#include "Components/AudioComponent.h"
#include "LauncherEffects.h"
#include "ToyArmory.h"
#include "DistrictBackdrop.h"
#include "DistrictCollisionInput.h"
#include "DistrictPrepared.h"
#include "DistrictOverlay.h"
#include "DistrictWater.h"
#include "DistrictSky.h"
#include "PlateauCoverage.h"
#include "PinSearchWidget.h"
#include "HudTexture.h"
#include "VisualUI.h"
#include "GameHudVisual.h"
#include "Async/Async.h"
#include "MapwarRunner.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "CanvasItem.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Font.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "GameFramework/PlayerInput.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Compression.h"
#include "Misc/SecureHash.h"
#include "Misc/CommandLine.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderTimer.h"
#include "DynamicRHI.h"
#include "HAL/IConsoleManager.h"
#include "Serialization/JsonSerializer.h"
#include "ProceduralMeshComponent.h"
#include "TextureResource.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"

DEFINE_LOG_CATEGORY_STATIC(LogMapwar, Log, All);
DEFINE_LOG_CATEGORY_STATIC(LogMapwarPerformance, Log, All);

struct FMapwarCoverageTileJob {
    TArray<FColor> Pixels;
    bool IndexAvailable = false;
    TAtomic<bool> Ready{false};
};

UTexture2D* CreateFilteredHudTexture(FImage& Image) {
    auto* Texture = UTexture2D::CreateTransient(Image.SizeX,Image.SizeY,PF_B8G8R8A8,NAME_None,Image.RawData);
    if (!Texture) return nullptr;
    // Keep thin details filtered when scaling down to HUD size.
    while (Image.SizeX > 1 || Image.SizeY > 1) {
        FImageCore::ResizeImageInPlace(Image,FMath::Max(1,Image.SizeX/2),FMath::Max(1,Image.SizeY/2));
        auto* Mip = new FTexture2DMipMap(Image.SizeX,Image.SizeY,1);
        Texture->GetPlatformData()->Mips.Add(Mip);
        Mip->BulkData.Lock(LOCK_READ_WRITE);
        FMemory::Memcpy(Mip->BulkData.Realloc(Image.RawData.Num()),Image.RawData.GetData(),Image.RawData.Num());
        Mip->BulkData.Unlock();
    }
    Texture->Filter = TF_Trilinear;
    Texture->AddressX = Texture->AddressY = TA_Clamp;
    Texture->UpdateResource();
    return Texture;
}
namespace {
void ConfigureGardenReflections(ACameraActor* Camera, district::MapKind MapKind) {
    if (!Camera) return;
    auto& Post = Camera->GetCameraComponent()->PostProcessSettings;
    // The procedural garden meshes have no baked Lumen cards for off-screen mirror hits.
    Post.bOverride_LumenRayLightingMode = MapKind == district::MapKind::FountainGarden;
    Post.LumenRayLightingMode = ELumenRayLightingModeOverride::HitLightingForReflections;
}

bool ReadPreparedDistrict(const FString& Path,const FSHAHash& Key,const district::Mesh& Geometry,
                          int Width,bool Measured,district::PreparedDistrict& Prepared) {
    TArray<uint8> File;
    if (!FFileHelper::LoadFileToArray(File,*Path) || File.Num()<48 ||
        FMemory::Memcmp(File.GetData(),"MWP1",4) || FMemory::Memcmp(File.GetData()+4,Key.Hash,20)) return false;
    uint32 Size=0;
    FMemory::Memcpy(&Size,File.GetData()+24,4);
    if (!Size || Size>512u*1024*1024) return false;
    FSHAHash Hash;
    FSHA1::HashBuffer(File.GetData()+48,File.Num()-48,Hash.Hash);
    if (FMemory::Memcmp(Hash.Hash,File.GetData()+28,20)) return false;
    TArray<uint8> Raw;
    Raw.SetNumUninitialized(Size);
    if (!FCompression::UncompressMemory(NAME_Zlib,Raw.GetData(),Size,File.GetData()+48,File.Num()-48)) return false;
    district::PreparedReader Reader{Raw.GetData(),Size};
    district::PreparedDistrict Loaded;
    if (!Loaded.archive(Reader,Geometry,Width,Measured) || Reader.left) return false;
    Prepared=std::move(Loaded);
    return true;
}
void CachePreparedDistrict(const FString& Path,const FSHAHash& Key,district::PreparedDistrict& Prepared,
                           const district::Mesh& Geometry,int Width,bool Measured) {
    TArray<uint8> Raw;
    auto put=[&](const void* P,size_t N) {
        if (N>512u*1024*1024-size_t(Raw.Num())) return false;
        Raw.Append(static_cast<const uint8*>(P),int32(N)); return true;
    };
    district::PreparedWriter<decltype(put)> Writer{put};
    if (!Prepared.archive(Writer,Geometry,Width,Measured)) return;
    Async(EAsyncExecution::ThreadPool,[Path,Key,Raw=MoveTemp(Raw)] {
        int64 CompressedSize=FCompression::CompressMemoryBound(NAME_Zlib,Raw.Num());
        TArray<uint8> File;
        File.SetNumUninitialized(48+CompressedSize);
        if (!FCompression::CompressMemory(NAME_Zlib,File.GetData()+48,CompressedSize,Raw.GetData(),Raw.Num())) return;
        File.SetNum(48+CompressedSize,EAllowShrinking::No);
        const uint32 Size=Raw.Num();
        FMemory::Memcpy(File.GetData(),"MWP1",4);
        FMemory::Memcpy(File.GetData()+4,Key.Hash,20);
        FMemory::Memcpy(File.GetData()+24,&Size,4);
        FSHA1::HashBuffer(File.GetData()+48,CompressedSize,File.GetData()+28);
        auto& Files=IFileManager::Get();
        const FString Temp=Path+FGuid::NewGuid().ToString()+TEXT(".tmp");
        if (Files.MakeDirectory(*FPaths::GetPath(Path),true) && FFileHelper::SaveArrayToFile(File,*Temp) &&
            Files.Move(*Path,*Temp,true)) return;
        Files.Delete(*Temp);
    });
}
FString Data(const FString &Name) {
    return FPaths::Combine(FPaths::ProjectContentDir(), TEXT("District"), Name);
}
const char* GameVersionLabel() {
    static const std::string label=[]() -> std::string {
        FString version;
        if (FFileHelper::LoadFileToString(version,*Data(TEXT("build-version.txt")))) {
            version.TrimStartAndEndInline();
            if (!version.IsEmpty()) return TCHAR_TO_UTF8(*version);
        }
        return "開発版";
    }();
    return label.c_str();
}
FString FixedRoomFolder(district::MapKind kind) {
    if (kind==district::MapKind::NightWorkshop) return Data(TEXT("NightWorkshop"));
    if (kind==district::MapKind::ScanRoom) return Data(TEXT("ScanRoom"));
    if (kind==district::MapKind::OsakaExpo) return Data(TEXT("OsakaExpo"));
    if (kind==district::MapKind::Apartment) return Data(TEXT("Primavera"));
    if (kind==district::MapKind::Factory) return Data(TEXT("Factory"));
    if (kind==district::MapKind::FountainGarden) return Data(TEXT("FountainGarden"));
    if (kind==district::MapKind::Cast) return Data(TEXT("Cast"));
    return {};
}
}
bool ReadMapwarDistrictMesh(const TArray<uint8>& Bytes,district::Mesh& Geometry) {
    if (Bytes.Num()<8 || FMemory::Memcmp(Bytes.GetData(),"MWZ4",4))
        return district::readMesh(Bytes.GetData(),Bytes.Num(),Geometry);
    uint32 Size;
    FMemory::Memcpy(&Size,Bytes.GetData()+4,4);
    if (Size<8 || Size>512u*1024*1024) return false;
    TArray<uint8> Raw;
    Raw.SetNumUninitialized(Size);
    return FCompression::UncompressMemory(NAME_Zlib,Raw.GetData(),Size,Bytes.GetData()+8,Bytes.Num()-8) &&
           district::readMesh(Raw.GetData(),Size,Geometry);
}
namespace {
// Upload the precomputed native-resolution blocks directly to the GPU.
UTexture2D* LoadSurveyBlocks(const FString& Path) {
    TArray<uint8> File;
    if (!FFileHelper::LoadFileToArray(File,*Path) || File.Num()<12 || FMemory::Memcmp(File.GetData(),"MBC7",4)) return nullptr;
    uint32 W,H;
    FMemory::Memcpy(&W,File.GetData()+4,4);
    FMemory::Memcpy(&H,File.GetData()+8,4);
    if (!W || !H || W>8192 || H>8192 || W%4 || H%4) return nullptr;
    TArray<uint8> Blocks;
    Blocks.SetNumUninitialized(W*H);
    if (!FCompression::UncompressMemory(NAME_Zlib,Blocks.GetData(),Blocks.Num(),File.GetData()+12,File.Num()-12)) return nullptr;
    auto* Texture=UTexture2D::CreateTransient(W,H,PF_BC7,NAME_None,Blocks);
    if (Texture) {
        Texture->AddressX=Texture->AddressY=TA_Clamp;
        Texture->UpdateResource();
    }
    return Texture;
}
FVector World(district::Point P) {
    return FVector(P.x, -P.y, P.z) * 100.;
}
district::Point DistrictPoint(FVector V) {
    return {float(V.X*.01),float(-V.Y*.01),float(V.Z*.01)};
}
bool ReadManifestPoint(const FJsonObject& Object,const TCHAR* Name,district::Point& Point) {
    const TArray<TSharedPtr<FJsonValue>>* Values=nullptr;
    if (!Object.TryGetArrayField(Name,Values) || Values->Num()!=3) return false;
    double xyz[3];
    for (int i=0;i<3;++i) {
        const auto& value=(*Values)[i];
        if (!value || value->Type!=EJson::Number || !value->TryGetNumber(xyz[i]) ||
            !FMath::IsFinite(xyz[i]) || FMath::Abs(xyz[i])>(i==2 ? 1000. : district::extent)) return false;
    }
    Point={float(xyz[0]),float(xyz[1]),float(xyz[2])};
    return true;
}
// "hazards": [{"min": [x,y,z], "max": [x,y,z], "damage": 9999}] in game metres; damage is optional.
bool ReadHazards(const FJsonObject& Json,std::vector<district::Hazard>& Hazards) {
    if (!Json.HasField(TEXT("hazards"))) return true;
    const TArray<TSharedPtr<FJsonValue>>* Entries=nullptr;
    if (!Json.TryGetArrayField(TEXT("hazards"),Entries)) return false;
    for (const auto& Entry : *Entries) {
        const TSharedPtr<FJsonObject>* Object=nullptr;
        district::Hazard Box{};
        if (!Entry || !Entry->TryGetObject(Object) || !ReadManifestPoint(**Object,TEXT("min"),Box.min) ||
            !ReadManifestPoint(**Object,TEXT("max"),Box.max) ||
            Box.min.x>Box.max.x || Box.min.y>Box.max.y || Box.min.z>Box.max.z) return false;
        double Damage=district::Hazard::lethalDamage;
        if ((*Object)->HasField(TEXT("damage")) &&
            (!(*Object)->TryGetNumberField(TEXT("damage"),Damage) || !(Damage>=1 && Damage<=district::Hazard::lethalDamage) ||
             Damage!=FMath::FloorToDouble(Damage))) return false;
        Box.damage=int(Damage);
        Hazards.push_back(Box);
    }
    return true;
}
bool ReadJumpPads(const FJsonObject& Json,std::vector<district::JumpPad>& Pads) {
    if (!Json.HasField(TEXT("jump_pads"))) return true;
    const TArray<TSharedPtr<FJsonValue>>* Entries=nullptr;
    if (!Json.TryGetArrayField(TEXT("jump_pads"),Entries)) return false;
    const auto readPoint=ReadManifestPoint;
    for (const auto& Entry : *Entries) {
        const TSharedPtr<FJsonObject>* Object=nullptr;
        district::JumpPad Pad{};
        double Radius;
        if (!Entry || !Entry->TryGetObject(Object) || !readPoint(**Object,TEXT("center"),Pad.center) ||
            !readPoint(**Object,TEXT("landing"),Pad.landing) || !(*Object)->TryGetNumberField(TEXT("radius"),Radius) ||
            !FMath::IsFinite(Radius) || Radius<=0 || Radius>district::extent) return false;
        Pad.radius=float(Radius);
        Pads.push_back(Pad);
    }
    return true;
}
bool ReadDistrictSettings(const FString& Manifest,size_t Count,size_t FirstRoad,std::vector<district::SurfaceUse>& Use,
                         std::vector<district::JumpPad>& Pads,std::vector<district::Hazard>& Hazards,
                         std::vector<district::BuilderVolume>& Volumes,
                         TArray<int32>& TextureIndices,bool& AuthoredShotFloors,
                         std::optional<district::Point>& ScannerSpot,
                         std::array<std::vector<district::Round::AuthoredSpawn>,2>& Spawns,
                         std::optional<district::Round::AuthoredChart>& Chart) {
    TSharedPtr<FJsonObject> Json;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Manifest),Json) || !Json) return true;
    // "scanner_spot": [x,y,z] is the sabotage antenna's floor point placed in the builder.
    if (Json->HasField(TEXT("scanner_spot")) && !ReadManifestPoint(*Json,TEXT("scanner_spot"),ScannerSpot.emplace())) return false;
    // "authored_spawns": [{"team": "red"|"blue", "position": [x,y,z], "yaw_rad": r}] are the builder's floor points.
    if (const TArray<TSharedPtr<FJsonValue>>* Entries=nullptr; Json->TryGetArrayField(TEXT("authored_spawns"),Entries)) {
        for (const auto& Entry:*Entries) {
            const TSharedPtr<FJsonObject>* Object=nullptr;
            FString Team;
            double Yaw;
            district::Point Feet;
            if (!Entry || !Entry->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("team"),Team) ||
                (Team!=TEXT("red") && Team!=TEXT("blue")) || !ReadManifestPoint(**Object,TEXT("position"),Feet) ||
                !(*Object)->TryGetNumberField(TEXT("yaw_rad"),Yaw) || !FMath::IsFinite(Yaw)) return false;
            Spawns[Team==TEXT("red") ? 0 : 1].push_back({Feet,float(Yaw)});
        }
    }
    // "chart": {"center": [x,y], "extent": half} is the square drawn by chart.png and the selector panel.
    if (const TSharedPtr<FJsonObject>* Square=nullptr; Json->TryGetObjectField(TEXT("chart"),Square)) {
        const TArray<TSharedPtr<FJsonValue>>* Center=nullptr;
        double X,Y,Extent;
        if (!(*Square)->TryGetArrayField(TEXT("center"),Center) || Center->Num()!=2 ||
            !(*Center)[0]->TryGetNumber(X) || !(*Center)[1]->TryGetNumber(Y) ||
            !(*Square)->TryGetNumberField(TEXT("extent"),Extent) || !FMath::IsFinite(X) || !FMath::IsFinite(Y) ||
            !(Extent>1 && Extent<=district::extent) || FMath::Abs(X)>district::extent || FMath::Abs(Y)>district::extent) return false;
        Chart=district::Round::AuthoredChart{{float(X),float(Y),0},float(Extent)};
    }
    // Builder exports have this array even when no spawn markers were placed.
    AuthoredShotFloors=Json->HasTypedField<EJson::Array>(TEXT("authored_spawns")) &&
        Json->HasTypedField<EJson::Object>(TEXT("stage"));
    if (Json->HasField(TEXT("survey_texture_indices"))) {
        const TArray<TSharedPtr<FJsonValue>>* Values=nullptr;
        if (!Json->TryGetArrayField(TEXT("survey_texture_indices"),Values) ||
            size_t(Values->Num())!=Count-district::materialCount) return false;
        for (const auto& Value : *Values) {
            double Index;
            if (!Value || !Value->TryGetNumber(Index) || !(Index>=0 && Index<=TextureIndices.Num()) ||
                Index!=std::floor(Index)) return false;
            TextureIndices.Add(int32(Index));
        }
    }
    auto Read=[&](const TCHAR* Name,district::SurfaceUse Kind) {
        if (!Json->HasField(Name)) return true;
        const TArray<TSharedPtr<FJsonValue>>* Values=nullptr;
        if (!Json->TryGetArrayField(Name,Values)) return false;
        for (const auto& Value : *Values) {
            double Index;
            if (!Value || Value->Type!=EJson::Number || !Value->TryGetNumber(Index) || !FMath::IsFinite(Index) ||
                Index<district::materialCount || Index>=FirstRoad || Index!=std::floor(Index)) return false;
            if (Use.empty()) Use.assign(Count,district::SurfaceUse::Always);
            if (Use[size_t(Index)]!=district::SurfaceUse::Always) return false;
            Use[size_t(Index)]=Kind;
        }
        return true;
    };
    return Read(TEXT("indoor_batches"),district::SurfaceUse::Indoor) &&
           Read(TEXT("indoor_door_batches"),district::SurfaceUse::ClosedDoor) && ReadJumpPads(*Json,Pads) &&
           ReadHazards(*Json,Hazards) && ReadBuilderVolumes(*Json,Volumes);
}
UTexture2D* LoadHudTexture(const FString& Path,std::vector<uint8_t>* WaterCells=nullptr,int Width=district::grid) {
    FImage Image;
    if (!FPaths::FileExists(Path) || !FImageUtils::LoadImage(*Path,Image)) return nullptr;
    Image.ChangeFormat(ERawImageFormat::BGRA8,EGammaSpace::sRGB);
    if (WaterCells)
        *WaterCells=district::collisionInput::waterCells(Image.RawData.GetData(),Image.RawData.Num(),Image.SizeX,Image.SizeY,Width);
    return CreateFilteredHudTexture(Image);
}
UTexture2D* GetCoverageTile(FMapwarPinTileTextures& textures,const pinmap::Tile& tile,pinmap::Picker& picker) {
    const int layerIndex = int(picker.coverageLayer);
    const uint8 bit = 1 << layerIndex;
    if (textures.CheckedLayers & bit) return textures.Coverage[layerIndex];
    auto& job = textures.Jobs[layerIndex];
    if (!job) {
        job = MakeShared<FMapwarCoverageTileJob,ESPMode::ThreadSafe>();
        TWeakPtr<FMapwarCoverageTileJob,ESPMode::ThreadSafe> weakJob = job;
        AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask,
            [weakJob,z=tile.z,x=tile.x,y=tile.y,layer=picker.coverageLayer] {
                if (auto task = weakJob.Pin()) {
                    const auto& index = pinmap::PlateauCoverage::get();
                    task->IndexAvailable = index.available();
                    task->Pixels = index.tileMask(z,x,y,layer);
                    task->Ready.Store(true);
                }
            });
        return nullptr;
    }
    if (!job->Ready.Load()) return nullptr;
    picker.indexChecked = true;
    picker.indexAvailable = job->IndexAvailable;
    const auto& pixels = job->Pixels;
    if (!pixels.IsEmpty()) {
        const TArrayView64<const uint8> bytes(reinterpret_cast<const uint8*>(pixels.GetData()),pixels.Num()*sizeof(FColor));
        auto* texture = UTexture2D::CreateTransient(256,256,PF_B8G8R8A8,NAME_None,bytes);
        if (texture) {
            texture->AddressX = texture->AddressY = TA_Clamp;
            texture->UpdateResource();
            textures.Coverage[layerIndex] = texture;
        }
    }
    job.Reset();
    textures.CheckedLayers |= bit;
    return textures.Coverage[layerIndex];
}
const FLinearColor Ink(FColor(20, 18, 31, 255)), Mint(FColor(200, 255, 0, 255));
} // namespace
AMapwarMode::AMapwarMode() {
    PlayerControllerClass = AMapwarController::StaticClass();
    HUDClass = AMapwarHUD::StaticClass();
    DefaultPawnClass = nullptr;
}
AMapwarController::AMapwarController() {
    bAutoManageActiveCameraTarget = false;
    std::fill_n(LastShotTake,district::maxPlayers,-1);
}
void AMapwarController::BeginPlay() {
    Super::BeginPlay();
    if (!IsLocalController())
        return;
    DisplaySettings.load();
    WeaponIcons=LoadHudTexture(Data(TEXT("weapon-icons.png")));
    ScopeLens=LoadHudTexture(Data(TEXT("rifle-scope.png")));
    const FString LocalSettings=FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
    FString Profile;
    const FString InputFolder=!FParse::Value(FCommandLine::Get(),TEXT("UserDir="),Profile) && !LocalSettings.IsEmpty()
        ? LocalSettings / TEXT("Mapwar") : FPaths::ProjectSavedDir() / TEXT("Config");
    Profiles.Open(InputFolder);
    Room.OnResults=[this]() { CaptureMatchResult(); };
    ApplyProfile();
    for (int i=0;i<int(playable::characters.size());++i) {
        const auto& character=playable::characters[i];
        ResultPostcards.Add(LoadHudTexture(Data(UTF8_TO_TCHAR(character.postcard))));
    }
    FString PinRoot;
    if (!FParse::Value(FCommandLine::Get(),TEXT("MapwarPinStore="),PinRoot)) {
        const FString Local = FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
        if (!Local.IsEmpty()) PinRoot = Local / TEXT("Mapwar/Districts");
    }
    PinService.districts.open(*PinRoot);
    if (!BuildScene() && LoadError.IsEmpty())
        LoadError = TEXT("Cannot load city data from Content/District.");
    RoomFont = NewObject<UFont>(this);
    RoomFont->FontCacheType = EFontCacheType::Runtime;
    RoomFont->LegacyFontSize = 16;
    RoomFont->GetMutableInternalCompositeFont().DefaultTypeface.Fonts.Emplace(
        FName(TEXT("Regular")), FPaths::ConvertRelativePathToFull(Data(TEXT("room-font.ttf"))),
        EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
    RoomFont->GetMutableInternalCompositeFont().FallbackTypeface.Typeface.Fonts.Emplace(
        FName(TEXT("Regular")),FPaths::EngineContentDir()/TEXT("Slate/Fonts/DroidSansFallback.ttf"),
        EFontHinting::Default,EFontLoadingPolicy::LazyLoad);
    Game.screen=district::Screen::Start;
    Updater.Initialize();
    Updater.MaybeAutoCheck();
    SwitchInput();
}
void AMapwarController::EndPlay(const EEndPlayReason::Type Reason) {
    Updater.Shutdown();
    FlushFrameTelemetry(FPlatformTime::Seconds(),true);
    StopNoxVoice();
    EndProfileEdit();
    if (Builder) { Builder->Close(*this); Builder.Reset(); }
    Profiles.Flush();
    UpdatePinSearch(false);
    PinSurvey.close();
    Room.Leave();
    PinService.request({});
    PinService.cancel();
    PinService.districts.close();
    Super::EndPlay(Reason);
}
bool AMapwarController::InstallDistrict(const FString& NewFolder,bool BuilderStage) {
    const bool Custom = !NewFolder.IsEmpty();
    const FString Folder = Custom ? NewFolder : Data(TEXT(""));
    district::Round Candidate;
    if (Custom) {
        Candidate.mapKind=district::MapKind::Pin;
        for (auto kind : district::fixedRooms)
            if (FPaths::IsSamePath(Folder,FixedRoomFolder(kind))) { Candidate.mapKind=kind; break; }
    }
    // Builder exports shipped as a map keep the stage's stacked floors, but are full game maps.
    const bool AuthoredStage=BuilderStage || Candidate.mapKind==district::MapKind::Cast;
    Candidate.builderStage=AuthoredStage;
    if (Candidate.nightWorkshop()) Candidate.mapStart={0,-22,0};
    if (Candidate.mapKind==district::MapKind::ScanRoom) Candidate.mapStart={1,1,0};
    if (Candidate.mapKind==district::MapKind::Apartment) {
        Candidate.mapStart={4,-56,0};
        Candidate.randomState=FMath::Rand();
    }
    if (Candidate.mapKind==district::MapKind::OsakaExpo) Candidate.mapStart={387,-1,0};
    if (Candidate.mapKind==district::MapKind::Factory) Candidate.mapStart={-district::SabotageMatch::gateX,0,0};
    if (Candidate.mapKind==district::MapKind::FountainGarden) Candidate.mapStart={-21,-7,0};
    const bool leavingRestricted=Game.mapKind==district::MapKind::Apartment || Game.mapKind==district::MapKind::Factory;
    const auto preferred=leavingRestricted && !district::supportsTeamMode(Candidate.mapKind,Game.mode) ? PreferredMapMode : Game.mode;
    Candidate.mode=BuilderStage ? district::Mode::Explore : district::mapMode(Candidate.mapKind,preferred);
    Candidate.killLimit = Game.killLimit;
    TArray<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(Bytes, *FPaths::Combine(Folder, TEXT("district.nav"))) ||
        !Candidate.load(Bytes.GetData(), Bytes.Num()))
        return false;
    FSHA1 CollisionHash;
    CollisionHash.Update(Bytes.GetData(),Bytes.Num());
    district::Mesh Geometry;
    if (!FFileHelper::LoadFileToArray(Bytes, *FPaths::Combine(Folder, TEXT("district.mesh"))) ||
        !ReadMapwarDistrictMesh(Bytes,Geometry))
        return false;
    FSHA1 PreparedHash;
    PreparedHash.Update(Bytes.GetData(),Bytes.Num());
    Bytes.Empty();
    const FString SelectorPath=FPaths::Combine(Folder,TEXT("selector.png"));
    auto *NewSelector = FImageUtils::ImportFileAsTexture2D(SelectorPath);
    if (!NewSelector)
        return false;
    std::vector<uint8_t> WaterCells;
    UTexture2D* NewChart = LoadHudTexture(FPaths::Combine(Folder,TEXT("chart.png")),AuthoredStage ? nullptr : &WaterCells,Candidate.gridWidth);
    if (!AuthoredStage && WaterCells.empty()) {
        FImage SelectorImage;
        if (FImageUtils::LoadImage(*SelectorPath,SelectorImage)) {
            SelectorImage.ChangeFormat(ERawImageFormat::BGRA8,EGammaSpace::sRGB);
            WaterCells=district::collisionInput::waterCells(SelectorImage.RawData.GetData(),SelectorImage.RawData.Num(),
                                                           SelectorImage.SizeX,SelectorImage.SizeY,Candidate.gridWidth,true);
        }
    }
    if (AuthoredStage) WaterCells.assign(Candidate.nav.size(),0); // authored drop-offs and hazards own this contact
    const bool HasWaterChart=!AuthoredStage && !WaterCells.empty();
    if (!HasWaterChart && !AuthoredStage) {
        // Legacy districts without a readable chart retain their original movement limits.
        WaterCells.resize(Candidate.nav.size());
        for (size_t i=0;i<WaterCells.size();++i) WaterCells[i]=Candidate.nav[i]==0;
    }
    FString Manifest;
    FFileHelper::LoadFileToString(Manifest,*FPaths::Combine(Folder,TEXT("district.json")));
    const size_t FirstRoad=district::collisionInput::firstRoadPhotoBatch(Geometry);
    std::vector<district::SurfaceUse> BatchUse;
    TArray<int32> TextureIndices;
    std::vector<district::BuilderVolume> Volumes;
    if (!ReadDistrictSettings(Manifest,Geometry.batch.size(),FirstRoad,BatchUse,Candidate.jumpPads,Candidate.hazards,Volumes,
                              TextureIndices,Candidate.authoredShotFloors,Candidate.authoredScanner,Candidate.authoredSpawns,Candidate.authoredChart)) return false;
    uint32 Layout[]={uint32(Candidate.gridWidth),uint32(Candidate.meshFloor)};
    PreparedHash.Update(reinterpret_cast<const uint8*>(Layout),sizeof(Layout));
    if (!BatchUse.empty()) PreparedHash.Update(reinterpret_cast<const uint8*>(BatchUse.data()),BatchUse.size());
    PreparedHash.Final();
    FSHAHash CacheKey;
    PreparedHash.GetHash(CacheKey.Hash);
    district::PreparedDistrict Prepared;
    const FString LocalCache=FPaths::ProjectSavedDir()/TEXT("DistrictCache")/(CacheKey.ToString()+TEXT(".prep"));
    auto ReadCache=[&](const FString& Path){return ReadPreparedDistrict(Path,CacheKey,Geometry,Candidate.gridWidth,Candidate.meshFloor,Prepared);};
    const bool Cached=ReadCache(Folder/TEXT("district.prep")) || ReadCache(LocalCache);
    if (!Cached) {
        Prepared.build(Geometry,Candidate.gridWidth,Candidate.meshFloor,BatchUse);
        CachePreparedDistrict(LocalCache,CacheKey,Prepared,Geometry,Candidate.gridWidth,Candidate.meshFloor);
    }
    Candidate.floor=std::move(Prepared.floor);
    Candidate.collision=std::move(Prepared.collision);
    Candidate.collision.blocked=std::move(WaterCells);
    for (size_t i=0;i<Volumes.size();++i) {
        const auto& V=Volumes[i];
        Candidate.collision.setBuilderVolume(uint32_t(0xff000000+i),V);
        const float Values[]={float(V.kind),V.pos.x,V.pos.y,V.pos.z,V.size.x,V.size.y,V.size.z,V.yaw};
        CollisionHash.Update(reinterpret_cast<const uint8*>(Values),sizeof(Values));
    }
    if (Candidate.meshFloor) {
        // Hash the floor geometry without lighting or UVs.
        for (const auto& Face : Candidate.floor.faces) {
            CollisionHash.Update(reinterpret_cast<const uint8*>(&Face.a),sizeof(Face.a));
            CollisionHash.Update(reinterpret_cast<const uint8*>(&Face.b),sizeof(Face.b));
            CollisionHash.Update(reinterpret_cast<const uint8*>(&Face.c),sizeof(Face.c));
        }
    }
    for (const auto& Box : Candidate.hazards) {  // Host and guests must agree on what eliminates a body.
        const float Values[]={Box.min.x,Box.min.y,Box.min.z,Box.max.x,Box.max.y,Box.max.z,float(Box.damage)};
        CollisionHash.Update(reinterpret_cast<const uint8*>(Values),sizeof(Values));
    }
    for (const auto& Pad : Candidate.jumpPads) {
        const float Values[]={Pad.center.x,Pad.center.y,Pad.center.z,Pad.radius,Pad.landing.x,Pad.landing.y,Pad.landing.z};
        CollisionHash.Update(reinterpret_cast<const uint8*>(Values),sizeof(Values));
    }
    if (Candidate.mapKind==district::MapKind::OsakaExpo) Candidate.collision.waterCeiling=2.f;
    // Garden rills have modeled, walkable beds 28 cm below the bridge decks.
    if (Candidate.mapKind==district::MapKind::FountainGarden) Candidate.collision.waterCeiling=-.5f;
    CollisionHash.Update(Candidate.collision.blocked.data(),Candidate.collision.blocked.size());
    const auto& SolidFaces=Candidate.collision.faces;
    static_assert(sizeof(district::WorldCollision::Face)==9*sizeof(float));
    if (!SolidFaces.empty())
        CollisionHash.Update(reinterpret_cast<const uint8*>(SolidFaces.data()),SolidFaces.size()*sizeof(SolidFaces.front()));
    if (!Candidate.collision.faceUse.empty())
        CollisionHash.Update(reinterpret_cast<const uint8*>(Candidate.collision.faceUse.data()),Candidate.collision.faceUse.size());
    auto* BoundaryMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Generated/M_DistrictBoundary.M_DistrictBoundary"));
    if (!BoundaryMaterial) {
        LoadError = TEXT("Cannot load the district boundary material.");
        return false;
    }
    UMaterialInterface *Master =
        LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Generated/M_District.M_District"));
    if (!Master) {
        LoadError = TEXT("Run Start-UE.ps1 to prepare M_District.");
        return false;
    }
    const bool outdoor=AuthoredStage ? Manifest.Contains(TEXT("\"outdoor_day\"")) :
                       !district::isFixedRoom(Candidate.mapKind) || Candidate.mapKind==district::MapKind::OsakaExpo ||
                       Candidate.mapKind==district::MapKind::Factory || Candidate.mapKind==district::MapKind::FountainGarden;
    auto *TreeMaterial = LoadObject<UMaterialInterface>(nullptr,outdoor ?
        TEXT("/Game/Generated/M_SummerFoliage.M_SummerFoliage") : TEXT("/Game/Generated/M_StreetTree.M_StreetTree"));
    if (!TreeMaterial) return false;
    auto* SurveyMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Generated/M_SurveyPhoto.M_SurveyPhoto"));
    if (!SurveyMaterial) return false;
    UMaterialInterface* StreetMaterial = Master;
    UTexture2D* Paving = nullptr;
    const FString PavingPath = FPaths::Combine(Folder, TEXT("pavement.png"));
    if (FPaths::FileExists(PavingPath)) {
        Paving = FImageUtils::ImportFileAsTexture2D(PavingPath);
        if (!Paving) return false;
        if (Paving->GetSizeX() > 1) {
            StreetMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Generated/M_PavedStreet.M_PavedStreet"));
            if (!StreetMaterial) return false;
            Paving->Filter = TF_Nearest;
            Paving->AddressX = Paving->AddressY = TA_Clamp;
            Paving->UpdateResource();
        }
    }
    pinmap::Picker metadata;
    metadata.centerFromManifest(TCHAR_TO_UTF8(*Manifest));
    if (Candidate.mapKind==district::MapKind::Pin && !metadata.hasLoadedLocation()) {
        for (const auto& saved : PinService.districts.library()) {
            if (NewFolder==saved.folder.c_str()) { metadata.loadedLat=saved.lat; metadata.loadedLon=saved.lon; break; }
        }
        if (!metadata.hasLoadedLocation() && Room.Stage!=ERoomStage::Offline) {
            LoadError=TEXT("この街のピンの座標を読み込めません。");
            return false;
        }
    }
    UWorld *W = GetWorld();
    auto *Streets = W->SpawnActor<AActor>();
    auto *Mesh = NewObject<UProceduralMeshComponent>(Streets);
    Streets->SetRootComponent(Mesh);
    Streets->AddInstanceComponent(Mesh);
    Mesh->RegisterComponent();
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    TArray<UMaterialInterface*> Finishes;
    Finishes.SetNumZeroed(Geometry.batch.size()+1);
    TMap<int32,UTexture2D*> SurveyTextures;
    auto loadImage=[&](const FString& base) {
        const FString png=base+TEXT(".png");
        const FString file=FPaths::FileExists(png) ? png : base+TEXT(".jpg");
        return Candidate.nightWorkshop() ? LoadHudTexture(file) : FImageUtils::ImportFileAsTexture2D(file);
    };
    UTexture2D *Grain=nullptr,*Normal=nullptr,*StreetColor=nullptr;
    auto LoadGrain=[&] {
        if (Grain && Normal) return true;
        Grain=FImageUtils::ImportFileAsTexture2D(Data(TEXT("asphalt-grain.jpg")));
        Normal=FImageUtils::ImportFileAsTexture2D(Data(TEXT("asphalt-normal.png")));
        if (!Grain || !Normal) return false;
        Normal->SRGB=false;
        Normal->CompressionSettings=TC_Normalmap;
        Normal->UpdateResource();
        return true;
    };
    TBitArray<> Used(false,Geometry.batch.size());
    for (const auto& Chunk:Prepared.chunks) if (!Chunk.concrete) Used[Chunk.batch]=true;
    for (int I = 0; I < Used.Num(); ++I) {
        if (!Used[I]) continue;
        const bool FootprintWall = I==6 && (Candidate.mapKind==district::MapKind::City || Candidate.mapKind==district::MapKind::Pin);
        if (FootprintWall) {
            auto* Finish=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_UntexturedWall.M_UntexturedWall"));
            if (!Finish) { LoadError=TEXT("Cannot load the exterior wall material."); Streets->Destroy(); return false; }
            Finishes[I]=Finish;
            continue;
        }
        FString Name(UTF8_TO_TCHAR(district::materialName(I).c_str()));
        const bool IsSurvey = I >= district::materialCount;
        const bool IsTree = I == 7 && (Custom || Geometry.batch.size() > district::materialCount);
        UTexture2D *Color;
        if (IsSurvey && !Custom)
            Color = LoadObject<UTexture2D>(nullptr, *FString::Printf(TEXT("/Game/Generated/Facades/%s.%s"), *Name, *Name));
        else if (IsSurvey) {
            const int32 Index=I-district::materialCount;
            const int32 Sheet=TextureIndices.IsEmpty() ? Index : TextureIndices[Index];
            auto& Shared=SurveyTextures.FindOrAdd(Sheet);
            if (!Shared) {
                const FString Base=Folder/TEXT("Facades")/FString::Printf(TEXT("Kannai_%d"),Sheet);
                const FString Blocks=Base+TEXT(".bc7");
                Shared=FPaths::FileExists(Blocks) ? LoadSurveyBlocks(Blocks) : loadImage(Base);
            }
            Color=Shared;
        }
        else if (I==0) Color=loadImage(FPaths::Combine(Folder,Name));
        else {
            Color = FImageUtils::ImportFileAsTexture2D(Data(IsTree ? FString(TEXT("tree-cards.png")) : Name + TEXT(".jpg")));
        }
        if (!Color) {
            LoadError = TEXT("Missing surface texture: ") + Name;
            Streets->Destroy();
            return false;
        }
        if (!IsSurvey) {
            Color->AddressX = Color->AddressY = I == 0 || IsTree ? TA_Clamp : TA_Wrap;
            Color->UpdateResource();
        }
        auto* Parent = IsSurvey ? SurveyMaterial : (IsTree ? TreeMaterial : Master);
        auto *Material = UMaterialInstanceDynamic::Create(I == 0 ? StreetMaterial : Parent, Streets);
        Material->SetTextureParameterValue(TEXT("Surface"), Color);
        if (I == 0) {
            StreetColor=Color;
            if (StreetMaterial != Master) Material->SetTextureParameterValue(TEXT("PavingDirection"), Paving);
            if (!LoadGrain()) { Streets->Destroy(); return false; }
            Material->SetTextureParameterValue(TEXT("StreetGrain"), Grain);
            Material->SetTextureParameterValue(TEXT("StreetNormal"), Normal);
        }
        if (I >= 2 && I <= 5) {
            FString MaskFile = FString(UTF8_TO_TCHAR(district::materials[I])) + TEXT("-rough.png");
            if (auto *Mask = FImageUtils::ImportFileAsTexture2D(Data(MaskFile)))
                Material->SetTextureParameterValue(TEXT("RoughMask"), Mask);
        }
        Material->SetScalarParameterValue(TEXT("Roughness"), I >= 2 && I <= 5 ? 1.f : .78f);
        // A small lift keeps detail in photographed shade. Let captured skylight
        // and bounced sunlight light the street and the undersides of buildings.
        const float fill=outdoor ? (IsSurvey ? 420.f : 120.f) :
                         Candidate.nightWorkshop() ? 1800.f : IsSurvey ? 3400.f : 1850.f;
        Material->SetScalarParameterValue(TEXT("DiffuseFill"),fill);
        Finishes[I]=Material;
    }
    if (std::any_of(Prepared.chunks.begin(),Prepared.chunks.end(),[](const auto& C){return C.concrete;})) {
        if (!LoadGrain()) { Streets->Destroy(); return false; }
        const int Index=static_cast<int>(Geometry.batch.size());
        auto* Concrete=UMaterialInstanceDynamic::Create(Master,Streets);
        Concrete->SetVectorParameterValue(TEXT("Tint"),FLinearColor(.32f,.30f,.27f));
        Concrete->SetTextureParameterValue(TEXT("StreetGrain"),Grain);
        Concrete->SetTextureParameterValue(TEXT("StreetNormal"),Normal);
        Concrete->SetScalarParameterValue(TEXT("DiffuseFill"),outdoor ? 120.f : 1850.f);
        Finishes[Index]=Concrete;
    }
    TArray<FIndoorChunk> NewIndoorChunks;
    int64 RenderVertices=0,RenderTriangles=0;
    for (const auto& Chunk:Prepared.chunks) {
        const auto& Source=Geometry.batch[Chunk.batch];
        const bool Footprint=!Chunk.concrete && Chunk.batch==6 &&
            (Candidate.mapKind==district::MapKind::City || Candidate.mapKind==district::MapKind::Pin);
        const bool Atlas=!Chunk.concrete && Chunk.batch>=district::materialCount;
        TArray<FVector> Positions,Normals;
        TArray<FVector2D> UV,FineUV;
        TArray<FProcMeshTangent> Tangents;
        TArray<int32> Indices;
        Positions.Reserve(Chunk.vertices.size()); Normals.Reserve(Chunk.vertices.size()); UV.Reserve(Chunk.vertices.size());
        if (Atlas || Footprint) FineUV.Reserve(Chunk.vertices.size());
        for (uint32 J:Chunk.vertices) {
            const auto& V=Source[J];
            Positions.Emplace(V.x*100.,-V.y*100.,V.z*100.);
            Normals.Emplace(V.nx,-V.ny,V.nz);
            if (Chunk.concrete) UV.Emplace((-V.ny*V.x+V.nx*V.y)/500.,-V.z/500.);
            else if (Footprint) {
                const uint32 T=J-J%3;
                const float Bottom=FMath::Min3(Source[T].z,Source[T+1].z,Source[T+2].z);
                const float Top=FMath::Max3(Source[T].z,Source[T+1].z,Source[T+2].z);
                UV.Emplace(V.x*V.ny-V.y*V.nx,V.z);
                FineUV.Emplace(V.z-Bottom,Top-V.z);
                Tangents.Emplace(FVector(V.ny,V.nx,0),false);
            } else if (Atlas) {
                const FVector2D Scaled(V.u*1024.,V.v*1024.);
                const FVector2D Whole(FMath::FloorToDouble(Scaled.X),FMath::FloorToDouble(Scaled.Y));
                UV.Add(Whole/1024.);
                FineUV.Add(Scaled-Whole);
            } else UV.Emplace(V.u,V.v);
        }
        Indices.Reserve(Chunk.indices.size());
        // Coincident corners in source art can now refer to the same vertex. UE drops
        // these zero-area triangles; skip them before submitting the section.
        for (size_t T=0;T<Chunk.indices.size();T+=3) {
            const uint32 A=Chunk.indices[T], B=Chunk.indices[T+1], C=Chunk.indices[T+2];
            if (A!=B && B!=C && C!=A) Indices.Append({int32(A),int32(B),int32(C)});
        }
        auto* Part=NewObject<UProceduralMeshComponent>(Streets);
        Part->SetupAttachment(Mesh);
        Streets->AddInstanceComponent(Part);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->CreateMeshSection_LinearColor(0,Positions,Indices,Normals,UV,FineUV,{},{},{},Tangents,false);
        Part->SetMaterial(0,Finishes[Chunk.concrete ? Geometry.batch.size() : Chunk.batch]);
        Part->ComponentTags.Add(FName(TEXT("DistrictBatch"),int32(Chunk.concrete ? Geometry.batch.size() : Chunk.batch)+1));
        Part->RegisterComponent();
        if (!BatchUse.empty() && BatchUse[Chunk.batch]!=district::SurfaceUse::Always && !Chunk.concrete)
            NewIndoorChunks.Add({Part,BatchUse[Chunk.batch]});
        RenderVertices+=Positions.Num(); RenderTriangles+=Indices.Num()/3;
    }
    UE_LOG(LogMapwar,Display,TEXT("District geometry: %lld triangles, %lld vertices, %d chunks (%s)"),
        RenderTriangles,RenderVertices,int(Prepared.chunks.size()),Cached ? TEXT("prepared") : TEXT("built"));
    if (!InstallDistrictWater(*Streets,Folder,Candidate,HasWaterChart)) {
        Streets->Destroy();
        LoadError=TEXT("Cannot load the district water surface.");
        return false;
    }
    if (!AuthoredStage) AddCityBackdrop(*Streets,Candidate,Geometry,Master,StreetColor);
    if (DistrictActor) DistrictActor->Destroy();
    DistrictActor = Streets;
    if (Candidate.nightWorkshop()) {
        auto lamp=[&](float x,float y,float z,FLinearColor color,float power,float radius) {
            auto* light=NewObject<UPointLightComponent>(Streets);
            light->SetupAttachment(Mesh);
            Streets->AddInstanceComponent(light);
            light->SetMobility(EComponentMobility::Movable);
            light->SetRelativeLocation(World({x,y,z}));
            light->SetLightColor(color);
            light->SetIntensityUnits(ELightUnits::Candelas);
            light->SetIntensity(power);
            light->SetAttenuationRadius(radius*100.f);
            light->SetSourceRadius(70.f);
            light->RegisterComponent();
        };
        for (float sign : {-1.f,1.f}) {
            lamp(-sign*3,sign*35,12.4f,FLinearColor(1,.71f,.41f),1400000,47);
            lamp(sign*39,0,15,FLinearColor(.44f,.64f,1),950000,58);
        }
        lamp(0,0,16,FLinearColor(1,.87f,.64f),1150000,40);
    }
    BoundaryMesh = NewObject<UProceduralMeshComponent>(Streets);
    BoundaryMesh->SetupAttachment(Mesh);
    Streets->AddInstanceComponent(BoundaryMesh);
    BoundaryMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    BoundaryMesh->SetCastShadow(false);
    BoundaryMesh->SetVisibility(false);
    BoundaryMesh->SetMaterial(0,BoundaryMaterial);
    BoundaryMesh->RegisterComponent();
    Selector = NewSelector;
    DistrictChart = NewChart;
    MinimapBuildingLod = LoadHudTexture(FPaths::Combine(Folder,TEXT("minimap-lod.png")));
    DistrictFolder = NewFolder;
    if (Candidate.authoredShotFloors) {
        constexpr uint8 ShotFloorRule=1;
        CollisionHash.Update(&ShotFloorRule,sizeof(ShotFloorRule));
    }
    CollisionHash.Final();
    FSHAHash Digest;
    CollisionHash.GetHash(Digest.Hash);
    DistrictFingerprint = Digest.ToString();
    Pin.loadedLat=metadata.loadedLat;
    Pin.loadedLon=metadata.loadedLon;
    Pin.appearance=std::move(metadata.appearance);
    if (Pin.hasLoadedLocation()) Pin.centerOn(Pin.loadedLat,Pin.loadedLon);
    if (!BuilderStage) {
        PinService.districts.installed(*NewFolder);
        PreferredMapMode=preferred;
    }
    Game = std::move(Candidate);
    ConfigureGardenReflections(DistrictCamera, Game.mapKind);
    Game.setLoadout(Room.LocalLoadout());
    Game.onElimination=[this](const district::Round& source,const district::Elimination& e) {
        if (&source==&Game && (!Game.builderStage || Game.mapKind==district::MapKind::Cast))
            Profiles.Record(Room.Stage==ERoomStage::Offline ? 0 : Room.LocalId,e.killer,e.victim,e.weapon,e.victimWeapon);
    };
    if (!DistrictSky) DistrictSky=W->SpawnActor<ADistrictSky>();
    DistrictSky->SetOutdoor(outdoor);
    IndoorSections=MoveTemp(NewIndoorChunks);
    IndoorSectionsOpen=!Game.indoorAccess();
    UpdateIndoorSections();
    Departure.Reset();
    return true;
}
void AMapwarController::UpdateIndoorSections() {
    const bool Explore=Game.indoorAccess();
    if (Explore==IndoorSectionsOpen) return;
    for (const auto& Chunk:IndoorSections)
        if (auto* Part=Chunk.Mesh.Get()) Part->SetVisibility(district::visibleSurface(Chunk.Use,Explore));
    IndoorSectionsOpen=Explore;
}
bool AMapwarController::EnsureCharacter(int Index) {
    if (CharacterTextures.IsValidIndex(Index) && CharacterTextures[Index] && MarkerTextures[Index]) return true;
    if (!playable::valid(Index) || !CharacterJobs[Index].IsValid()) return false;
    auto DataSet=CharacterJobs[Index].Get();
    CharacterJobs[Index]=TFuture<FCharacterData>();
    if (DataSet.Body && DataSet.Hands) {
        auto texture=[](const std::vector<uint8_t>& bytes) {
            return FImageUtils::ImportBufferAsTexture2D(TArrayView64<const uint8>(bytes.data(),bytes.size()));
        };
        auto* body=texture(DataSet.Body->texture);
        auto* hands=DataSet.Hands->texture==DataSet.Body->texture ? body : texture(DataSet.Hands->texture);
        if (body && hands) {
            CharacterTextures[Index]=body;
            MarkerTextures[Index]=hands;
            CharacterModels[Index]=MoveTemp(DataSet.Body);
            MarkerModels[Index]=MoveTemp(DataSet.Hands);
            std::vector<uint8_t>().swap(MarkerModels[Index]->texture);
            return true;
        }
    }
    LoadError=FString::Printf(TEXT("Cannot load character: %s"),UTF8_TO_TCHAR(playable::characters[Index].id));
    return false;
}

bool AMapwarController::BuildScene() {
    if (!ScopeLens) {LoadError=TEXT("Cannot load the rifle scope HUD.");return false;}
    CharacterTextures.SetNum(playable::characters.size());
    MarkerTextures.SetNum(playable::characters.size());
    const int selected=Room.LocalCharacter();
    for (int n=0;n<int(playable::characters.size());++n) {
        const int i=(selected+n)%playable::characters.size();
        CharacterJobs[i]=Async(EAsyncExecution::ThreadPool,[i]() -> FCharacterData {
            const auto& character=playable::characters[i];
            const FString id=UTF8_TO_TCHAR(character.id);
            const FString folder=Data(TEXT("FPS"));
            auto loadModel=[&](const FString& name) -> TSharedPtr<runner::Model> {
                TArray<uint8> bytes;
                auto model=MakeShared<runner::Model>();
                if (!FFileHelper::LoadFileToArray(bytes,*(folder/name)) || !model->load(bytes.GetData(),bytes.Num())) return {};
                return model;
            };
            auto body=loadModel(UTF8_TO_TCHAR(character.model));
            auto hands=loadModel(i==0 ? TEXT("pulse-marker.glb") : FString::Printf(TEXT("pulse-marker-%s.glb"),*id));
            TArray<uint8> clips;
            if (!body || !hands || !body->fitStandingHeight(district::standingHeight) ||
                !FFileHelper::LoadFileToArray(clips,*(folder/FString::Printf(TEXT("motion-%s.bin"),*id))) ||
                !body->animations.load(clips.GetData(),clips.Num())) return {};
            const FString local=FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
            if (!local.IsEmpty()) {
                const FString file=local/TEXT("Mapwar/MotionStudio")/(id+TEXT(".mws"));
                TArray<uint8> picks;
                if (FFileHelper::LoadFileToArray(picks,*file) && !body->animations.applySelection(picks.GetData(),picks.Num()))
                    UE_LOG(LogMapwar,Warning,TEXT("Incompatible motion selection in %s"),*file);
            }
            for (auto& bone:body->bones) bone.animationIndex=body->animations.index(bone.name);
            return {body,hands};
        });
    }
    FString Initial;
    FParse::Value(FCommandLine::Get(), TEXT("MapwarDistrict="), Initial);
    if (!InstallDistrict(Initial) || !EnsureCharacter(selected)) return false;
    UWorld* W = GetWorld();
    PulseMaterial=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_PulseFlash.M_PulseFlash"));
    if (!PulseMaterial) {
        LoadError=TEXT("Cannot load the pulse flash material.");
        return false;
    }
    auto* TrailMaterial=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_PulseTrail.M_PulseTrail"));
    if (!TrailMaterial) {
        LoadError=TEXT("Cannot load the pulse trail material.");
        return false;
    }
    auto* SmokeMaterial=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_RocketSmoke.M_RocketSmoke"));
    if (!SmokeMaterial) {
        LoadError=TEXT("Cannot load the rocket smoke material.");
        return false;
    }
    auto* TrailActor=W->SpawnActor<AActor>();
    TrailMesh=NewObject<UProceduralMeshComponent>(TrailActor);
    TrailActor->SetRootComponent(TrailMesh);
    TrailActor->AddInstanceComponent(TrailMesh);
    TrailMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    TrailMesh->SetCastShadow(false);
    TrailMesh->SetMaterial(0,TrailMaterial);
    TrailMesh->SetMaterial(1,toyarmory::paint(this));
    TrailMesh->SetMaterial(2,TrailMaterial);
    TrailMesh->SetMaterial(3,SmokeMaterial);
    TrailMesh->RegisterComponent();
    LocalBody=W->SpawnActor<AMapwarRunner>();
    const int character=Room.LocalCharacter();
    LocalBody->SetModel(CharacterModels[character],CharacterTextures[character],PulseMaterial,character!=0);
    LocalBody->SetActorHiddenInGame(true);
    HandMarker=W->SpawnActor<AMapwarRunner>();
    HandMarker->SetModel(MarkerModels[character],MarkerTextures[character],PulseMaterial);
    HandMarker->SetFirstPerson();
    HandMarker->SetActorHiddenInGame(true);
    DistrictCamera = W->SpawnActor<ACameraActor>();
    ConfigureGardenReflections(DistrictCamera, Game.mapKind);
    DistrictCamera->GetCameraComponent()->FieldOfView = 90;
    DistrictCamera->GetCameraComponent()->SetEnableFirstPersonScale(true);
    DistrictCamera->GetCameraComponent()->SetFirstPersonScale(.72f);
    auto &Post = DistrictCamera->GetCameraComponent()->PostProcessSettings;
    Post.bOverride_AutoExposureMinBrightness = Post.bOverride_AutoExposureMaxBrightness = true;
    Post.AutoExposureMinBrightness = 11.5f;
    Post.AutoExposureMaxBrightness = 13.5f;
    Post.bOverride_ColorGammaShadows = true;
    Post.ColorGammaShadows = FVector4(1.f, 1.f, 1.f, 1.20f);
    Post.bOverride_BloomIntensity = true;
    Post.BloomIntensity = .12f;
    Effects.Reset(gameaudio::Silent);
    for (int Index=0; Index<gameaudio::Silent; ++Index) {
        const auto Name = gameaudio::assetName(static_cast<gameaudio::Effect>(Index));
        const FString AssetName(UTF8_TO_TCHAR(Name.c_str()));
        Effects.Add(LoadObject<USoundBase>(nullptr, *FString::Printf(TEXT("/Game/Generated/%s.%s"), *AssetName, *AssetName)));
    }
    RoomAttenuation = NewObject<USoundAttenuation>(this);
    RoomAttenuation->Attenuation.AttenuationShapeExtents = FVector(150.f);
    RoomAttenuation->Attenuation.FalloffDistance = 3500.f;
    LoadNoxVoice();
    SetViewTarget(DistrictCamera);
    UE_LOG(LogMapwar, Display, TEXT("District loaded from %s; map selection ready."), *DistrictFolder);
    return true;
}
void AMapwarController::PlayEffect(gameaudio::Cue Cue, const district::Point* Source) {
    if (!Effects.IsValidIndex(Cue.effect) || !Effects[Cue.effect]) return;
#if WITH_DEV_AUTOMATION_TESTS
    if (Cue.effect>=gameaudio::FirstFeedback) {
        if (PlayedFeedback.Num()>=128) {PlayedFeedback.RemoveAt(0);PlayedFeedbackPitch.RemoveAt(0);}
        PlayedFeedback.Add(Cue.effect);
        PlayedFeedbackPitch.Add(Cue.pitch);
    }
#endif
    const auto play=[&](gameaudio::Effect effect,float pitch) {
        if (!Effects.IsValidIndex(effect) || !Effects[effect]) return;
        if (Source) UGameplayStatics::PlaySoundAtLocation(this, Effects[effect], World(*Source), Cue.gain, pitch, 0.f, RoomAttenuation);
        else UGameplayStatics::PlaySound2D(this, Effects[effect], Cue.gain, pitch);
    };
    if (Cue.effect==gameaudio::KillConfirm) {
        play(Cue.effect,1.f); // Keep the impact's physical weight throughout the streak.
        play(gameaudio::KillResonance,Cue.pitch);
    } else play(Cue.effect,Cue.pitch);
}
void AMapwarController::PlayDraw(district::Weapon Weapon, const district::Point* Source) {
    // The equip latch is audible to nearby players, up to eight metres.
    const float Gain = Source ? FMath::Clamp((8.f - gameaudio::distance(Game.player,*Source))/7.f,0.f,1.f) : 1.f;
    if (Gain > 0.f) PlayEffect({gameaudio::draw(Weapon),Gain},Source);
}
int AMapwarController::NextShotTake(int Seat) {
    int& take=LastShotTake[Seat];
    constexpr int count=gameaudio::takesPerWeapon;
    take=take<0 ? FMath::RandRange(0,count-1) : (take+FMath::RandRange(1,count-1))%count;
    return take;
}

void AMapwarController::PlayHitConfirmation(int LocalId) {
    const auto cue=gameaudio::hit(Game.hits);
    for (const auto& trail:Game.trails) {
        if (Game.screen==district::Screen::Play && trail.audioPending && trail.weapon==district::Weapon::Spade && trail.muzzleOwner==LocalId) {
            MeleeAudio[LocalId].Confirmation=cue;
            return;
        }
    }
    PlayEffect({cue});
}

void AMapwarController::PlaySwingAudio(const AMapwarRunner& Avatar,int Seat,const district::Point* Source) {
    const auto& pose=Avatar.Animation();
    if (pose.swingSound) TriggerNoxVoice(noxvoice::Cue::Attack,Seat);
    auto& pending=MeleeAudio[Seat];
    if (pose.swingSound && (!Source || gameaudio::distance(*Source,Game.player)<36.5f))
        PlayEffect({gameaudio::swing(pose.heavySound,NextShotTake(Seat))},Source);
    if (pose.swingContact) {
        if (pending.Surface.IsSet()) PlayEffect({gameaudio::Impact,.62f},&pending.Surface.GetValue());
        if (pending.Confirmation!=gameaudio::Silent) PlayEffect({pending.Confirmation});
    }
    if (pose.swingContact || !pose.awaitingSwingContact()) pending={};
}

void AMapwarController::UpdateShotAudio(float Dt) {
    const int LocalId = Room.Stage==ERoomStage::Playing || Room.Stage==ERoomStage::Results ? Room.LocalId : 0;
    const auto* voice=NoxVoiceComponents.FindRef(LocalId).Get();
    const int voiceLine=LocalId>=0 && LocalId<district::maxPlayers ? NoxVoicePlayingLine[LocalId] : -1;
    const bool speaking=IsValid(voice) && voice->IsPlaying() && noxvoice::valid(voiceLine) &&
        !noxvoice::reaction(noxvoice::bank[voiceLine].cue) && noxvoice::bank[voiceLine].cue!=noxvoice::Cue::Quiet &&
        noxvoice::bank[voiceLine].cue!=noxvoice::Cue::Death;
    // Leave incoming fire and world sounds at their normal level. Make room only
    // in the owner's direct shot/return while an actual spoken line is playing.
    const float spokenShotGain=speaking ? .5f : 1.f;
    bool hurt=false;
    for (auto& hit:Game.impacts) {
        hurt |= hit.audioPending && hit.victim==LocalId;
        hit.audioPending=false;
    }
    if (hurt && (Game.screen==district::Screen::Play || Game.screen==district::Screen::Result))
        PlayEffect({gameaudio::Hurt});
    if (Game.screen != district::Screen::Play) {
        DelayedSounds.Reset();
        for (auto& pending:MeleeAudio) pending={};
        for (auto& Trail : Game.trails) Trail.audioPending = false;
        for (auto& Burst : Game.blasts) Burst.audioPending=false;
        return;
    }
    for (int I=DelayedSounds.Num()-1; I>=0; --I) {
        auto& Sound = DelayedSounds[I];
        Sound.Delay -= Dt;
        if (Sound.Delay <= 0) {
            PlayEffect(Sound.Cue,&Sound.Position);
            DelayedSounds.RemoveAtSwap(I);
        }
    }
    for (auto& Burst : Game.blasts) {
        const auto Blast = Burst.weapon==district::Weapon::Bazooka ? gameaudio::RocketBlast : gameaudio::GrenadeBlast;
        if (Burst.audioPending) PlayEffect({Blast},&Burst.position);
        Burst.audioPending=false;
    }
    for (auto& Trail : Game.trails) {
        if (!Trail.audioPending) continue;
        Trail.audioPending = false;
        if (Trail.muzzleOwner<0 || Trail.muzzleOwner>=UE_ARRAY_COUNT(LastShotTake)) continue;
        if (Trail.weapon==district::Weapon::Spade) {
            auto& surface=MeleeAudio[Trail.muzzleOwner].Surface;
            surface.Reset();
            if (gameaudio::distance(Trail.end,Game.player)<36.5f && gameaudio::surfaceHit(Game,Trail))
                surface=Trail.end;
            continue;
        }
        const bool Local = Trail.muzzleOwner==LocalId;
        const float Direct = gameaudio::distance(Trail.start,Game.player);
        if (Local || Direct < 36.5f) {
            const float voiceGain=Local ? spokenShotGain : 1.f;
            const gameaudio::Cue Shot{gameaudio::shot(Trail.weapon,NextShotTake(Trail.muzzleOwner)),voiceGain};
            if (Local) PlayEffect(Shot);
            else DelayedSounds.Add({Shot,Trail.start,Direct/343.f});
            const auto Wall = gameaudio::wallReturn(Game,Trail.start,Game.player);
            if (Wall.gain > 0) DelayedSounds.Add({{gameaudio::reflection(Trail.weapon),.52f*Wall.gain*voiceGain},Wall.position,Wall.delay});
        }
        if (district::isLauncher(Trail.weapon)) continue;
        const float FromHit = gameaudio::distance(Trail.end,Game.player);
        if (FromHit < 36.5f && gameaudio::surfaceHit(Game,Trail))
            DelayedSounds.Add({{gameaudio::Impact,.62f},Trail.end,FromHit/343.f});
    }
}
void AMapwarController::OpenPin() {
    Pin.saved = PinService.districts.library();
    Pin.canSave = PinService.districts.canSave();
    Pin.open(Room.Master ? pinmap::Use::RoomHost : pinmap::Use::Solo);
    if (Room.Master && Room.District.Revision>0 && !district::isFixedRoom(Room.District.Kind))
        Pin.showLocation(Room.District.Latitude,Room.District.Longitude);
}
void AMapwarController::BeginPinDistrict(double Lat,double Lon,const pinmap::SavedMap* Saved,bool GenerateFresh) {
    Pin.error.clear();
    Pin.progress = {};
    PendingPinDistrict.Reset();
    Pin.busy = true;
    if (!GenerateFresh) {
        const bool Guest = !Room.Master && Room.Stage==ERoomStage::Lobby;
        if (Saved) {
            // Explicit library selections retain the saved geometry, including old offline maps.
            if (Room.Stage==ERoomStage::Offline || FPaths::FileExists((Saved->folder/L"water.mesh").c_str()))
                PendingPinDistrict = FString(Saved->folder.c_str());
        } else {
            if (Pin.atLoadedPin(Lat,Lon)) {
                FString custom;
                const bool customSelected = FParse::Value(FCommandLine::Get(),TEXT("MapwarDistrict="),custom) &&
                                            !DistrictFolder.IsEmpty() && FPaths::IsSamePath(DistrictFolder,custom);
                if (Guest ? DistrictFingerprint.Equals(Room.District.Fingerprint,ESearchCase::IgnoreCase) :
                            DistrictFolder.IsEmpty() || customSelected || pinmap::DistrictStore::currentGeneration(*DistrictFolder))
                    PendingPinDistrict = DistrictFolder;
            }
            for (const auto& Map : Pin.saved) {
                if (PendingPinDistrict.IsSet()) break;
                if (std::llround(Map.lat*1e7)!=std::llround(Lat*1e7) || std::llround(Map.lon*1e7)!=std::llround(Lon*1e7)) continue;
                auto candidate = pinmap::DistrictStore::currentSavedVersion(Map);
                // A host may explicitly select an older library map. Guests still verify its collision fingerprint.
                if (Guest && (candidate.empty() || DistrictFolder==candidate.c_str()) &&
                    FPaths::FileExists((Map.folder/L"water.mesh").c_str())) candidate = Map.folder;
                if (!candidate.empty() && (!Guest || DistrictFolder!=candidate.c_str()))
                    PendingPinDistrict = FString(candidate.c_str());
            }
        }
        if (PendingPinDistrict.IsSet()) {
            Pin.progress.update("cached",0);
            return;
        }
    }
    const auto Exe = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(),TEXT("Binaries/DistrictBuilder/DistrictBuilder.exe")));
    Pin.busy = PinService.generate(*Exe,Lat,Lon,PinSurvey.prepareSourcesForGeneration());
    if (!Pin.busy) Pin.error = "生成ツールを起動できません";
}
bool AMapwarController::FinishPinDistrict() {
    if (!Pin.busy) return false;
    if (!PendingPinDistrict.IsSet()) {
        std::filesystem::path Result;
        if (PinService.poll(Result,Pin.error,Pin.progress)) {
            if (Result.empty()) Pin.busy = false;
            else PendingPinDistrict = FString(Result.c_str());
        }
        // Give the loading state a frame before constructing the district scene.
        return false;
    }
    const FString Folder = MoveTemp(PendingPinDistrict.GetValue());
    PendingPinDistrict.Reset();
    Pin.busy = false;
    if (Folder==DistrictFolder || InstallDistrict(Folder)) return true;
    PinService.districts.discardRequest();
    UE_LOG(LogMapwar, Warning, TEXT("Could not load district %s: %s"), *Folder, *LoadError);
    LoadError.Empty();
    Pin.error = "街を読み込めません。再試行できます";
    return false;
}
void AMapwarController::UpdatePin(const pinmap::Input& Input) {
    auto action = Pin.input(Input);
    if (action == pinmap::Action::Back || action == pinmap::Action::CancelGeneration) {
        PinService.cancel();
        Pin.busy = false;
        PendingPinDistrict.Reset();
        if (action == pinmap::Action::Back) {
            PinService.request({});
            PinTiles.Reset();
        }
        return;
    }
    if (action == pinmap::Action::Save) {
        auto saved = PinService.districts.save(*DistrictFolder);
        if (saved.empty()) Pin.error = "街を保存できませんでした";
        else {
            DistrictFolder = saved.c_str();
            Pin.saved = PinService.districts.library();
            Pin.canSave = false;
            Pin.error.clear();
            Pin.showLibrary = true;
            Pin.libraryPage = 0;
        }
    }
    if (action == pinmap::Action::Generate || action == pinmap::Action::Load) {
        const auto* chosen = action == pinmap::Action::Load ? &Pin.saved[Pin.selection] : nullptr;
        const double lat = chosen ? chosen->lat : Pin.latitude(), lon = chosen ? chosen->lon : Pin.longitude();
        BeginPinDistrict(lat,lon,chosen);
        if (Pin.busy && PendingPinDistrict.IsSet() && PendingPinDistrict.GetValue()!=DistrictFolder) return;
    }
    PinService.request(Pin.tiles);
    if (FinishPinDistrict()) StartPinRound();
}
void AMapwarController::StartPinRound() {
    MenuFeedback.report(menufeedback::Event::MapReady);
    Pin.busy = Pin.opened = false;
    LobbyPanel=menu::LobbyPanel::None;
    Departure.Reset();
    PinService.request({});
    PinTiles.Reset();
    if (Room.Master && Room.Stage==ERoomStage::Lobby) {
        PublishDistrictSelection();
        return;
    }
    Game.start(0,0);
    LastEast = Game.player.x;
    LastNorth = Game.player.y;
    SwitchInput();
    UpdateCamera();
    const double Seconds = std::chrono::duration<double>(pinmap::Progress::Clock::now() - Pin.progress.started).count();
    UE_LOG(LogMapwar, Display, TEXT("Pin district started: %s (playable in %.3f s)"), *DistrictFolder,Seconds);
}
void AMapwarController::ResetRoomPin() {
    PinService.cancel();
    PinService.request({});
    PinTiles.Reset();
    PreparingRoomRevision=0;
    PendingPinDistrict.Reset();
    Pin.busy=Pin.opened=false;
    Pin.error.clear();
}
void AMapwarController::PublishDistrictSelection() {
    if (district::isFixedRoom(Game.mapKind)) Room.SetHostDistrict(Game.mapKind,0,0,DistrictFingerprint);
    else Room.SetHostDistrict(Game.mapKind,Pin.loadedLat,Pin.loadedLon,DistrictFingerprint);
}
void AMapwarController::BeginRoomDistrict(bool GenerateFresh) {
    PinService.cancel();
    PendingPinDistrict.Reset();
    PreparingRoomRevision=Room.District.Revision;
    if (Room.District.Kind==district::MapKind::Pin) {
        Pin.saved=PinService.districts.library();
        BeginPinDistrict(Room.District.Latitude,Room.District.Longitude,nullptr,GenerateFresh);
    } else {
        // The empty folder is InstallDistrict's packaged city, including when joining after solo play.
        PendingPinDistrict=FixedRoomFolder(Room.District.Kind);
        Pin.error.clear();
        Pin.progress={};
        Pin.progress.update("cached",0);
        Pin.busy=true;
    }
    if (!Pin.busy) Room.ReportDistrict(PreparingRoomRevision,{});
}
void AMapwarController::RetryRoomDistrict() {
    if (Room.Master || Room.Stage!=ERoomStage::Lobby || !Room.District.Revision || Room.LocalDistrictReady() || Pin.busy) return;
    Room.RetryDistrict(Room.District.Revision);
    BeginRoomDistrict(true);
}
void AMapwarController::SyncRoomDistrict() {
    if (Room.Master && !Room.District.Revision &&
        (Room.Stage==ERoomStage::Connecting || Room.Stage==ERoomStage::Lobby)) {
        if (!district::isFixedRoom(Game.mapKind) && !Pin.hasLoadedLocation() && !InstallDistrict(FString())) {
            Room.Leave(TEXT("部屋の最初の街を読み込めませんでした"));
            Game.screen=district::Screen::Start;
            return;
        }
        PublishDistrictSelection();
    }
    if (Room.Master || Room.Stage!=ERoomStage::Lobby || !Room.District.Revision || Room.LocalId<=0) return;
    if (PreparingRoomRevision!=Room.District.Revision ||
        (!Pin.busy && Room.DistrictState(Room.LocalId)==ERoomDistrictState::Loading)) BeginRoomDistrict(false);
    if (!Pin.busy) return;
    if (FinishPinDistrict()) {
        const bool RightLocation=Room.District.Kind!=district::MapKind::Pin || Pin.atLoadedPin(Room.District.Latitude,Room.District.Longitude);
        Room.ReportDistrict(PreparingRoomRevision,RightLocation ? DistrictFingerprint : FString());
        if (!Room.LocalDistrictReady()) Pin.error="マスターの街と一致しません。再取得できます";
        else MenuFeedback.report(menufeedback::Event::MapReady);
    } else if (!Pin.busy) Room.ReportDistrict(PreparingRoomRevision,{});
}
void AMapwarController::SwitchInput() {
    TriggerHeld = false;
    ScopedLife = INDEX_NONE;
    Bindings.Close();
    if (Game.screen!=district::Screen::Play) NoxVoiceOpen=false;
    bShowMouseCursor = Game.screen != district::Screen::Play || NoxVoiceOpen || (Builder && Builder->ShowsCursor());
    if (bShowMouseCursor) {
        FInputModeGameAndUI Mode;
        Mode.SetHideCursorDuringCapture(false);
        Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
        SetInputMode(Mode);
    } else {
        FInputModeGameOnly Mode;
        Mode.SetConsumeCaptureMouseDown(false);
        SetInputMode(Mode);
    }
}
bool AMapwarController::ReadTrigger() {
    TriggerHeld = Bindings.Pressed(*this,EPlayAction::Fire) || (TriggerHeld && Bindings.Down(*this,EPlayAction::Fire));
    return TriggerHeld;
}
int AMapwarController::WeaponKey() const {
    static_assert(int(EPlayAction::Weapon7)-int(EPlayAction::Weapon1)+1==district::weapons.size());
    for (int i=0;i<int(district::weapons.size());++i) if (Bindings.Pressed(*this,Bindings.Weapon(i))) return i;
    if (Game.previousWeapon && Bindings.Pressed(*this,EPlayAction::PreviousWeapon)) return int(*Game.previousWeapon);
    return INDEX_NONE;
}
bool AMapwarController::InputKey(const FInputKeyEventArgs& Params) {
    if (PinSearch && Params.Event==IE_Pressed && Params.Key==EKeys::F &&
        (IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl))) {
        PinSearch->FocusEntry();
        return true;
    }
    // Slate handles text, paste and selection. Keep unhandled typing keys out of menu shortcuts.
    if (PinSearch && PinSearch->HasAnyUserFocusOrFocusedDescendants() &&
        !Params.Key.IsMouseButton() && !Params.Key.IsAnalog() && Params.Event!=IE_Released) return true;
    if (MouseSettings.opened && Bindings.Open && Bindings.Listening &&
        (Params.Event==IE_Pressed || Params.Event==IE_DoubleClick)) {
        if (Params.Key==EKeys::LeftMouseButton) {
            float x=0,y=0;int32 width=0,height=0;GetViewportSize(width,height);
            const float scale=FMath::Min(width/1280.f,height/720.f);
            if (scale>0 && GetMousePosition(x,y)) {
                x=(x-(width-1280*scale)*.5f)/scale;y=(y-(height-720*scale)*.5f)/scale;
                bool control=menu::backBindings.contains(x,y) || menu::resetBindings.contains(x,y) || menu::clearBinding.contains(x,y);
                for(int i=0;i<Bindings.Count;++i) control|=menu::bindingRow(i).contains(x,y);
                if(control) {Bindings.Listening=false;return Super::InputKey(Params);}
            }
        }
        if (Params.Key==EKeys::Escape) {
            Bindings.Listening=false;
            Bindings.Notice.clear();
            Bindings.Result=FMapwarBindings::Feedback::None;
        } else if (Bindings.Assign(EPlayAction(Bindings.Selected),Params.Key)) Bindings.Listening=false;
        return true;
    }
#if !UE_BUILD_SHIPPING
    // Development packages also ship UE debug shortcuts (e.g. F2 changes the view mode).
    // A key assigned to gameplay must keep its normal key state without executing that command.
    if (PlayerInput && !Params.Key.IsAnalog() && (Builder || MouseSettings.opened ||
        (Game.screen==district::Screen::Play && Bindings.Uses(Params.Key)))) {
        TArray<int,TInlineAllocator<4>> Disabled;
        for (int i=0;i<PlayerInput->DebugExecBindings.Num();++i) {
            auto& Bind=PlayerInput->DebugExecBindings[i];
            if (Bind.Key==Params.Key && !Bind.bDisabled) { Disabled.Add(i); Bind.bDisabled=true; }
        }
        const bool Handled=Super::InputKey(Params);
        for (int i : Disabled) PlayerInput->DebugExecBindings[i].bDisabled=false;
        return Handled;
    }
#endif
    return Super::InputKey(Params);
}
bool AMapwarController::BindingMenuInput(float X,float Y,bool Click) {
    if (!MouseSettings.opened) return false;
    if (!Bindings.Open) {
        if (!((Click && menu::openBindings.contains(X,Y)) || WasInputKeyJustPressed(EKeys::K))) return false;
        Bindings.Open=true;
        MouseSettings.dragging=false;
        return true;
    }
    if (Bindings.Listening) return true;
    if (WasInputKeyJustPressed(EKeys::Escape) || (Click && menu::backBindings.contains(X,Y))) Bindings.Close();
    else if (WasInputKeyJustPressed(EKeys::R) || (Click && menu::resetBindings.contains(X,Y))) Bindings.Reset();
    else if (WasInputKeyJustPressed(EKeys::Delete) || (Click && menu::clearBinding.contains(X,Y))) Bindings.Clear(EPlayAction(Bindings.Selected));
    else {
        const int vertical=int(WasInputKeyJustPressed(EKeys::Down))-int(WasInputKeyJustPressed(EKeys::Up));
        const int split=int(EPlayAction::Fire);
        const bool right=Bindings.Selected>=split;
        if (vertical) Bindings.Selected=FMath::Clamp(Bindings.Selected+vertical,right ? split : 0,right ? Bindings.Count-1 : split-1);
        if (!right && WasInputKeyJustPressed(EKeys::Right)) Bindings.Selected=FMath::Min(Bindings.Selected+split,Bindings.Count-1);
        if (right && WasInputKeyJustPressed(EKeys::Left)) Bindings.Selected=FMath::Min(Bindings.Selected-split,split-1);
        if (Click) for (int i=0;i<Bindings.Count;++i) if (menu::bindingRow(i).contains(X,Y)) {
            Bindings.Selected=i;
            Bindings.Listening=true;
            break;
        }
        if (WasInputKeyJustPressed(EKeys::Enter)) Bindings.Listening=true;
        if (Bindings.Listening) {Bindings.Notice.clear();Bindings.Result=FMapwarBindings::Feedback::None;}
    }
    return true;
}
bool AMapwarController::IsLookingBack() const {
    return Game.screen==district::Screen::Play && Bindings.Down(*this,EPlayAction::LookBack);
}
bool AMapwarController::WantsWeaponZoom() const {
    return !Game.waitingToRespawn() && ScopedLife==Game.respawns && Game.screen==district::Screen::Play &&
        Game.weapon==ZoomWeapon && !IsLookingBack();
}
bool AMapwarController::IsWeaponZoomed() const {
    return WantsWeaponZoom() && (Game.weapon!=district::Weapon::Rifle || Game.rifleScoped());
}
bool AMapwarController::IsRifleScoped() const {
    return WantsWeaponZoom() && Game.rifleScoped();
}
float AMapwarController::WeaponLookScale() const {
    return MouseSettings.lookScale()*(IsWeaponZoomed() ? Game.weaponBehavior(Game.weapon).zoomLookScale : 1.f);
}
float AMapwarController::ScopeFocus() const {
    const float elapsed=Game.weapon==district::Weapon::Rifle ? Game.accuracy.scopeTime : float(GetWorld()->GetTimeSeconds()-ScopeOpenedAt);
    return FMath::SmoothStep(0.f,1.f,elapsed/Game.weaponBehavior(Game.weapon).focusSeconds);
}
void AMapwarController::UpdateCamera() {
    UpdateBoundary();
    LocalBody->SetLoadout(Game.loadout);
    HandMarker->SetLoadout(Game.loadout);
    LocalBody->SetSpawnProtection(Game.protection);
    HandMarker->SetSpawnProtection(Game.protection);
    const bool Zoom=IsRifleScoped();
    const bool WeaponZoomed=IsWeaponZoomed();
    if (!WantsWeaponZoom()) ScopedLife=INDEX_NONE;
    const auto& behavior=Game.weaponBehavior(Game.weapon);
    DistrictCamera->GetCameraComponent()->SetFieldOfView(WeaponZoomed ? FMath::Lerp(90.f,behavior.zoomFovDegrees,ScopeFocus()) : 90.f);
    if (Game.screen==district::Screen::Result) {
        HandMarker->SetActorHiddenInGame(true);
        LocalBody->SetActorHiddenInGame(true);
        TrailMesh->SetVisibility(false);
        return;
    }
    if (Game.waitingToRespawn()) {
        HandMarker->SetActorHiddenInGame(true);
        LocalBody->SetActorHiddenInGame(true);
        district::Runner subject;
        subject.player=Game.player;
        subject.yaw=Game.yaw;
        subject.pitch=Game.pitch;
        subject.crouch=Game.crouch;
        const int id=Game.deathCameraSeat;
        if (auto* avatar=Avatars.FindRef(id).Get()) {
            if (Room.Stage==ERoomStage::Playing) {
                if (const auto* seat=Room.Seats.Find(id)) {
                    subject.crouch=seat->Crouch;
                    subject.yaw=seat->Yaw;
                    subject.pitch=seat->AimPitch;
                }
            } else if (id>=1 && id<=Game.soloBotCount()) {
                subject=Game.bots[id-1];
            }
            subject.player=DistrictPoint(avatar->GetActorLocation());
            subject.player.z+=district::eyeHeight(subject.crouch);
        }
        const auto direction=subject.aim();
        const auto eye=district::chaseEye(Game,subject,subject.yaw,direction);
        const auto target=district::along(subject.player,direction,8.f);
        DistrictCamera->SetActorLocationAndRotation(World(eye),(World(target)-World(eye)).Rotation());
        UpdateTrails(nullptr);
        return;
    }
    const FVector eyeOffset(0,0,100.f*district::eyeHeight(Game.crouch));
    FVector Feet=Room.Stage==ERoomStage::Playing && !Room.Master ? SmoothedFeet : World(Game.player)-eyeOffset;
    if (Room.Stage==ERoomStage::Playing && (Room.Master || Room.PredictsInput())) {
        const FVector Offset=World(Room.CameraMoveOffset());
        if (Offset.SizeSquared()<FMath::Square(100.)) Feet+=Offset;
    }
    const FVector Eye=Feet+eyeOffset;
    const float Heading=-FMath::RadiansToDegrees(Game.yaw);
    const FRotator Aim(FMath::RadiansToDegrees(Game.pitch),Heading,0);
    const bool LookBack=IsLookingBack();
    const float ViewYaw=Game.yaw+(LookBack ? district::pi : 0.f);
    const auto Direction=district::viewDirection(ViewYaw,Game.pitch);
    const float Dt=GetWorld()->GetDeltaSeconds();
    const bool Play=Game.screen==district::Screen::Play;
    const FVector Follow=ChaseView && !Zoom ? World(district::chaseEye(Game,ViewYaw,Direction)) : World(Game.player);
    const bool Chase=FVector::DistSquared(Follow,World(Game.player))>42.f*42.f;
    if (Play && CollisionView) DrawCollisionView(Chase);
    HandMarker->SetActorHiddenInGame(Builder || Zoom || !Play || Chase || LookBack);
    LocalBody->SetActorHiddenInGame(!Chase);
    motion::Input state;
    state.weapon=Game.weapon;
    state.flying=Game.flying;state.secondJump=Game.usedAirJump;state.spinning=Game.spinning;
    state.heavySwing=Game.heavySwing;
    state.zoom=Zoom;state.trigger=Play && !Builder && (TriggerHeld || (Game.weapon==district::Weapon::Spade && Bindings.Down(*this,EPlayAction::Zoom)));state.sprint=Play && Bindings.Down(*this,EPlayAction::Sprint);
    state.pitch=Game.pitch;state.vertical=Game.verticalSpeed;state.shots=Room.VisualShots(Game);
    state.delayedRespawn=district::teamMode(Game.mode);
    state.health=Game.health;state.life=Game.respawns;state.hitSide=Game.hitSide;
    const auto step=LocalBody->PoseAt(Feet,Heading,Game.crouch,Game.flying || Game.airborne,
                                      Play ? Dt : 0.f,&state,Chase);
    if (Play && !Room.MenuOpen) {
        PlayEffect(step);
        PlaySwingAudio(*LocalBody,Room.Stage==ERoomStage::Playing ? Room.LocalId : 0,nullptr);
    }
    HandMarker->SetWeapon(static_cast<district::Weapon>(LocalBody->VisibleSlot()));
    if (Chase) {
        const FVector Offset=Eye-World(Game.player);
        const FVector Target=World(district::along(Game.player,Direction,25.f));
        DistrictCamera->SetActorLocationAndRotation(Follow+Offset,(Target-Follow).Rotation());
    } else {
        const FVector viewEye=Eye+FVector(0,0,Zoom ? 0.f : LocalBody->ViewBob());
        DistrictCamera->SetActorLocationAndRotation(viewEye,FRotator(Aim.Pitch,-FMath::RadiansToDegrees(ViewYaw),0));
        const auto delta=LocalBody->ViewGrip();
        const auto shown=static_cast<district::Weapon>(LocalBody->VisibleSlot());
        const bool spade=shown==district::Weapon::Spade;
        const bool bulky=district::isLauncher(shown) || shown==district::Weapon::Gatling;
        const FVector grip=spade ? FVector(48,18,-11) : bulky ? FVector(62,27,-26) : FVector(50,19,-18);
        const auto rest=spade ? FRotator(37,-20,-33) : FRotator(3,-7,0);
        const auto eyeDrop=100.f*(district::standingHeight-district::bodyHeight(Game.crouch));
        const auto offset=(delta.GetLocation()+FVector(0,0,eyeDrop)).GetClampedToMaxSize(40.)*(spade ? .42 : .55);
        const auto swing=FQuat::Slerp(FQuat::Identity,delta.GetRotation(),spade ? .36 : .65);
        HandMarker->SetActorLocationAndRotation(viewEye+Aim.RotateVector(grip+offset),
            Aim.Quaternion()*swing*rest.Quaternion());
        if (Game.flash!=LastFlash) {
            runner::Pose Pose;
            Pose.flash=FMath::Clamp((Game.flash-.035f)/.085f,0.f,1.f);
            HandMarker->SetPose(Pose);
            LastFlash=Game.flash;
        }
        const FTransform mount(swing*rest.Quaternion(),grip+offset,FVector(LocalBody->PropScale));
        HandMarker->SetViewProp(mount,*LocalBody);
    }
    const float Flash=Play ? Game.flash : 0.f;
    LocalBody->SetFlash(Chase ? Flash : 0.f);
    HandMarker->SetFlash(Chase ? 0.f : Flash);
    UpdateTrails(Chase || Zoom ? LocalBody.Get() : HandMarker.Get());
}

void AMapwarController::UpdateTrails(AMapwarRunner* LocalWeapon) {
    const bool Visible = Game.screen==district::Screen::Play &&
        (!Game.trails.empty() || !Game.projectiles.empty() || !Game.rocketSmoke.empty() || !Game.blasts.empty() || !Game.impacts.empty() ||
         Game.captureEffect[0]>0 || Game.captureEffect[1]>0);
    TrailMesh->SetVisibility(Visible);
    if (!Visible) return;
    const int LocalId = Room.Stage==ERoomStage::Playing ? Room.LocalId : 0;
    const auto Eye = DistrictPoint(DistrictCamera->GetActorLocation());
    TArray<FVector> Vertices;
    TArray<FLinearColor> Colors;
    auto Ribbon = [&](const district::PulseTrail& Trail,float Width,FLinearColor Tint) {
        for (const auto& V : district::trailRibbon(Trail,Eye,Width)) {
            Vertices.Add(World(V.position));
            Colors.Emplace(V.red*Tint.R,V.green*Tint.G,V.blue*Tint.B,V.alpha);
        }
    };
    for (auto& Trail : Game.trails) {
        if (Trail.weapon==district::Weapon::Spade) {
            const auto ray=district::difference(Trail.end,Trail.start);
            const float yaw=std::atan2(ray.y,ray.x);
            const float reach=std::min(1.7f,std::hypot(ray.x,ray.y));
            const auto center=district::along(Trail.start,{0,0,-1},.32f);
            auto tip=[&](float a) { return district::along(center,{std::cos(yaw+a),std::sin(yaw+a),0},reach); };
            for (int i=0;i<8;++i)
                Ribbon({tip(-.88f+.22f*i),tip(-.88f+.22f*(i+1)),-1,Trail.remaining},2.f,FLinearColor(1.6f,.80f,.20f));
            continue;
        }
        if (Trail.muzzleOwner>=0) {
            auto* Gun = Trail.muzzleOwner==LocalId ? LocalWeapon : Avatars.FindRef(Trail.muzzleOwner).Get();
            if (Gun) {
                const auto muzzle=DistrictPoint(Gun->MuzzleWorld());
                if (Trail.weapon==district::Weapon::Bazooka && Trail.projectile)
                    Game.bindRocketMuzzle(Trail.projectile,district::difference(muzzle,Trail.start));
                Trail.bindMuzzle(muzzle);
            }
            else Trail.muzzleOwner=-1;
        }
        if (!district::isLauncher(Trail.weapon)) Ribbon(Trail,1.f,FLinearColor::White);
    }
    launchervfx::draw(TrailMesh,DistrictCamera->GetActorLocation(),Game,LocalId);
    auto* Section = TrailMesh->GetProcMeshSection(0);
    if (Section && Section->ProcVertexBuffer.Num()==Vertices.Num()) {
        TrailMesh->UpdateMeshSection_LinearColor(0,Vertices,{}, {},Colors,{});
    } else {
        TArray<int32> Indices;
        for (int I=0;I<Vertices.Num()/20;++I)
            for (int Index : district::trailIndices) Indices.Add(I*20+Index);
        TrailMesh->CreateMeshSection_LinearColor(0,Vertices,Indices,{}, {},Colors,{},false);
    }
}
void AMapwarController::ChooseCharacter(int Index) {
    if (!EnsureCharacter(Index)) return;
    const int previousCharacter=Room.LocalCharacter();
    Room.SelectCharacter(Index);
    LocalBody->SetModel(CharacterModels[Index],CharacterTextures[Index],PulseMaterial,Index!=0);
    HandMarker->SetModel(MarkerModels[Index],MarkerTextures[Index],PulseMaterial);
    auto& files=IFileManager::Get();
    const auto temp=CharacterFile+TEXT(".")+FGuid::NewGuid().ToString()+TEXT(".tmp");
    const bool saved=files.MakeDirectory(*FPaths::GetPath(CharacterFile),true) &&
        FFileHelper::SaveStringToFile(UTF8_TO_TCHAR(playable::characters[Index].id),*temp,
            FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) && ReplacePlayerFile(CharacterFile,temp);
    CharacterNotice=saved ? TEXT("") : TEXT("設定を保存できませんでした");
    if (!saved) files.Delete(*temp,false);
    if (Index==2 && previousCharacter!=2) TriggerNoxVoice(noxvoice::Cue::Select);
}

bool AMapwarController::LobbyInput(float X,float Y,bool Click) {
    using Panel=menu::LobbyPanel;
    const auto press=[&](FKey key) { return WasInputKeyJustPressed(key); };
    const auto hit=[&](menu::Rect rect) { return Click && rect.contains(X,Y); };
    const bool solo=Room.Stage==ERoomStage::Offline;
    const bool edit=solo || Room.Master;
    const bool teams=!solo && district::teamMode(Game.mode);
    const auto& controls=teams ? menu::teamLobby : menu::standardLobby;
    switch (LobbyPanel) {
    case Panel::None:
        if (teams && (press(EKeys::One) || hit(menu::autoTeam))) Room.SelectTeam(Game,ERoomTeam::Auto);
        else if (teams && (press(EKeys::Left) || press(EKeys::Two) || hit(menu::redRoster))) Room.SelectTeam(Game,ERoomTeam::Red);
        else if (teams && (press(EKeys::Right) || press(EKeys::Three) || hit(menu::blueRoster))) Room.SelectTeam(Game,ERoomTeam::Blue);
        else if (edit && (press(EKeys::R) || hit(controls.rules))) {
            PendingMode=Game.mode;
            PendingKills=Game.killLimit;
            LobbyPanel=Panel::Rules;
        } else if (press(EKeys::B) || hit(controls.character)) LobbyPanel=Panel::Character;
        else if (!edit && (press(EKeys::M) || press(EKeys::P) || hit(controls.location))) {
            if (district::isFixedRoom(Room.District.Kind) && Game.mapKind==Room.District.Kind) LobbyPanel=Panel::Location;
            else if (!district::isFixedRoom(Room.District.Kind)) {
                GuestMapRevision=INDEX_NONE;
                GuestMap.open(pinmap::Use::RoomGuest);
            }
        } else if (press(EKeys::M) || hit(controls.location)) LobbyPanel=Panel::Location;
        else if (press(EKeys::P)) {
            LobbyPanel=Panel::Location;
            OpenPin();
        }
        else if (!solo && !teams && (press(EKeys::T) || hit(menu::members))) LobbyPanel=Panel::Members;
        else return false;
        break;
    case Panel::Rules:
        if (press(EKeys::Escape) || hit(menu::closePanel)) LobbyPanel=Panel::None;
        else if (press(EKeys::Enter) || hit(menu::applyRules)) {
            const auto arena=district::teamArena(Game.mapKind,PendingMode);
            if (Game.mapKind!=arena) {
                if (!InstallDistrict(FixedRoomFolder(arena))) {
                    CharacterNotice=FString::Printf(TEXT("「%s」を読み込めませんでした"),UTF8_TO_TCHAR(menu::teamArenaName(arena)));
                    MenuFeedback.report(menufeedback::Event::Rejected);
                    LoadError.Reset(); LobbyPanel=Panel::None; break;
                }
                if (!solo) PublishDistrictSelection();
            }
            if (solo) { Game.mode=PendingMode; Game.killLimit=PendingKills; }
            else Room.SetLobbyRules(Game,PendingMode,PendingKills);
            MenuFeedback.report(menufeedback::Event::Applied);
            LobbyPanel=Panel::None;
        } else {
            menu::chooseMode(PendingMode,X,Y,Click,press(EKeys::One),press(EKeys::Two),press(EKeys::Six),press(EKeys::Seven));
            if (!district::teamMode(PendingMode)) PendingMode=district::mapMode(Game.mapKind,PendingMode);
            if (PendingMode==district::Mode::FreeForAll)
                menu::chooseKillLimit(PendingKills,X,Y,Click,{press(EKeys::Three),press(EKeys::Four),press(EKeys::Five)});
        }
        break;
    case Panel::Character: {
        if (press(EKeys::Escape) || press(EKeys::B) || hit(menu::closeCharacters)) LobbyPanel=Panel::None;
        else {
            const FKey keys[]={EKeys::One,EKeys::Two,EKeys::Three};
            for (int i=0;i<UE_ARRAY_COUNT(keys);++i) if (press(keys[i]) || hit(menu::characterCard(i))) {
                ChooseCharacter(i);
                MenuFeedback.report(CharacterNotice.IsEmpty() && Room.LocalCharacter()==i ? menufeedback::Event::Applied : menufeedback::Event::Rejected);
                LobbyPanel=Panel::None;
                break;
            }
        }
        break;
    }
    case Panel::Location: {
        district::Point point{};
        if (press(EKeys::Escape) || hit(menu::closeLocation)) LobbyPanel=Panel::None;
        else if (edit && (press(EKeys::N) || hit(menu::workshopLocation) || press(EKeys::G) || hit(menu::scanLocation) ||
                          press(EKeys::E) || hit(menu::expoLocation) || press(EKeys::H) || hit(menu::apartmentLocation) ||
                          press(EKeys::F) || hit(menu::factoryLocation) || press(EKeys::J) || hit(menu::gardenLocation) ||
                          press(EKeys::L) || hit(menu::castLocation))) {
            const auto selected=(press(EKeys::L) || hit(menu::castLocation)) ? district::MapKind::Cast :
                (press(EKeys::J) || hit(menu::gardenLocation)) ? district::MapKind::FountainGarden :
                (press(EKeys::F) || hit(menu::factoryLocation)) ? district::MapKind::Factory :
                (press(EKeys::H) || hit(menu::apartmentLocation)) ? district::MapKind::Apartment :
                (press(EKeys::E) || hit(menu::expoLocation)) ? district::MapKind::OsakaExpo :
                (press(EKeys::G) || hit(menu::scanLocation)) ? district::MapKind::ScanRoom : district::MapKind::NightWorkshop;
            if (InstallDistrict(selected==Game.mapKind ? FString() : FixedRoomFolder(selected))) {
                MenuFeedback.report(menufeedback::Event::Applied);
                LobbyPanel=Panel::None;
                if (!solo) PublishDistrictSelection();
            } else {
                CharacterNotice=TEXT("マップを読み込めませんでした");
                MenuFeedback.report(menufeedback::Event::Rejected);
                LoadError.Reset();
                LobbyPanel=Panel::None;
            }
        } else if (edit && (press(EKeys::Enter) || hit(menu::defaultLocation))) {
            Departure.Reset();
            LobbyPanel=Panel::None;
            MenuFeedback.report(menufeedback::Event::Applied);
        } else if (edit && (press(EKeys::P) || hit(menu::worldMap))) OpenPin();
        else if (edit && !district::teamMode(Game.mode) && Click && Game.mapPoint(X,Y,point)) {
            if (point.x==Game.mapStart.x && point.y==Game.mapStart.y) Departure.Reset();
            else Departure=point;
            LobbyPanel=Panel::None;
            MenuFeedback.report(menufeedback::Event::Applied);
        }
        break;
    }
    case Panel::Members:
        if (press(EKeys::Escape) || press(EKeys::T) || hit(menu::closePanel)) LobbyPanel=Panel::None;
        break;
    }
    return true;
}
void AMapwarController::CloseGuestMap() {
    GuestMap.opened=false;
    PinService.request({});
    PinTiles.Reset();
}
void AMapwarController::UpdatePinSearch(bool Visible) {
    UGameViewportClient* Viewport=GetWorld() ? GetWorld()->GetGameViewport() : nullptr;
    if (!Visible && PinSearch) {
        PinSearch->Dismiss();
        if (Viewport) Viewport->RemoveViewportWidgetContent(PinSearch.ToSharedRef());
        PinSearch.Reset();
    } else if (Visible && Viewport) {
        if (!PinSearch) {
            SAssignNew(PinSearch,SPinSearchWidget).OnPlacePicked_UObject(this,&AMapwarController::PickSearchResult)
                .OnSearchFeedback_Lambda([this](pinmap::EPlaceSearchState state){ MenuFeedback.search(state); });
            Viewport->AddViewportWidgetContent(PinSearch.ToSharedRef(),10);
        }
        PinSearch->Refresh();
    }
}
void AMapwarController::PickSearchResult(double Latitude,double Longitude) {
    if (Game.screen!=district::Screen::Map) return;
    auto& Picker=GuestMap.opened ? GuestMap : Pin;
    Picker.selectSearchResult(Latitude,Longitude);
}
void AMapwarController::ReadWorldMapInput(float X,float Y,bool Click) {
    const bool Escape=WasInputKeyJustPressed(EKeys::Escape);
    const bool ClosedSearch=PinSearch && (Click || Escape) && PinSearch->Dismiss();
    const int wheel=int(WasInputKeyJustPressed(EKeys::MouseScrollUp))-int(WasInputKeyJustPressed(EKeys::MouseScrollDown));
    const pinmap::Input input{X,Y,wheel,Click,IsInputKeyDown(EKeys::LeftMouseButton),
        WasInputKeyJustReleased(EKeys::LeftMouseButton),WasInputKeyJustPressed(EKeys::Enter),Escape && !ClosedSearch};
    if (!GuestMap.opened) {
        UpdatePin(input);
        return;
    }
    if (GuestMapRevision!=Room.District.Revision) {
        GuestMapRevision=Room.District.Revision;
        if (GuestMapRevision>0) GuestMap.showLocation(Room.District.Latitude,Room.District.Longitude);
        else GuestMap.pinned=false;
    }
    if (GuestMap.input(input)==pinmap::Action::Back) CloseGuestMap();
    else PinService.request(GuestMap.tiles);
}
void AMapwarController::FinishHitchBurst() {
    auto& window=FrameTelemetry.Window;
    if (!window.ActiveHitch.Frames) return;
    ++window.TotalHitchBursts;
    if (window.HitchBursts<int(window.Hitches.size())) {
        window.Hitches[window.HitchBursts++]=window.ActiveHitch;
    } else {
        ++window.DroppedHitchDetails;
        int weakest=0;
        for (int i=1;i<window.HitchBursts;++i)
            if (window.Hitches[i].FrameMs<window.Hitches[weakest].FrameMs) weakest=i;
        if (window.ActiveHitch.FrameMs>window.Hitches[weakest].FrameMs)
            window.Hitches[weakest]=window.ActiveHitch;
    }
    window.ActiveHitch={};
}
void AMapwarController::FlushFrameTelemetry(double Now, bool Synchronous) {
    auto& telemetry=FrameTelemetry;
    if (!telemetry.Window.Frames) return;
    FinishHitchBurst();
    const FFrameWindow report=telemetry.Window;
    telemetry.Window={};
    const double sessionSeconds=Now-telemetry.SessionStartAt;
    const double windowSeconds=Now-report.StartedAt;
    const FDateTime sessionUtc=telemetry.SessionStartUtc;
    int32 width=0,height=0;
    GetViewportSize(width,height);
    const float limit=GEngine->GetMaxFPS();
    static const auto* vsyncCVar=IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"));
    const int32 vsync=vsyncCVar->GetInt();
    // Routine formatting and file logging run outside the game thread. EndPlay writes the last partial window before shutdown.
    auto writeReport=[report,sessionSeconds,windowSeconds,sessionUtc,width,height,limit,vsync] {
        const auto percentile=[&](double fraction) {
            const uint32 target=FMath::Max(1,FMath::CeilToInt(fraction*report.Frames));
            uint32 cumulative=0;
            for (int ms=0;ms<int(report.Histogram.size());++ms) {
                cumulative+=report.Histogram[ms];
                if (cumulative>=target) return ms;
            }
            return 256;
        };
        const TCHAR* role=report.Role==EFrameRole::Solo ? TEXT("solo") :
                          report.Role==EFrameRole::Host ? TEXT("host") : TEXT("guest");
        const auto gpuTime=[](double ms) {
            return ms>0 ? FString::Printf(TEXT("%.2f"),ms) : FString(TEXT("unavailable"));
        };
        const FString summaryUtc=(sessionUtc+FTimespan::FromSeconds(sessionSeconds)).ToIso8601();
        UE_LOG(LogMapwarPerformance,Display,
            TEXT("MAPWAR_FRAME_SUMMARY utc=%s role=%s round=%d mode=%d map=%d players_max=%d session_s=%.3f window_s=%.3f frames=%u mean_ms=%.2f p50_ms=%d p95_ms=%d p99_ms=%d max_ms=%.2f over33=%u over50=%u over100=%u background_frames=%u dt_max_ms=%.2f tick_max_ms=%.2f online_input_max_ms=%.2f room_pump_max_ms=%.2f update_players_max_ms=%.2f draw_hud_max_ms=%.2f engine_game_cpu_max_ms=%.2f render_cpu_max_ms=%.2f rhi_cpu_max_ms=%.2f swap_buffer_max_ms=%.2f hitch_threshold_ms=33.3 hitch_bursts=%u detail_cap=4 details_dropped=%u frame_basis=tick_start_to_start engine_time_sample=latest gpu_mean_ms=%s gpu_samples=%u viewport=%dx%d cap_fps=%.2f vsync=%d"),
            *summaryUtc,role,report.Round,report.Mode,report.Map,report.PlayersMax,sessionSeconds,windowSeconds,
            report.Frames,report.SumFrameMs/report.Frames,percentile(.5),percentile(.95),percentile(.99),
            report.MaxFrameMs,report.Over33,report.Over50,report.Over100,report.BackgroundFrames,
            report.MaxDtMs,report.MaxTickMs,report.MaxOnlineMs,report.MaxPumpMs,report.MaxPlayersMs,report.MaxHudMs,
            report.MaxEngineGameMs,report.MaxRenderMs,report.MaxRhiMs,report.MaxSwapMs,
            report.TotalHitchBursts,report.DroppedHitchDetails,
            *gpuTime(report.GpuSamples ? report.SumGpuMs/report.GpuSamples : 0),report.GpuSamples,width,height,limit,vsync);
        for (int i=0;i<report.HitchBursts;++i) {
            const auto& h=report.Hitches[i];
            const FString hitchUtc=(sessionUtc+FTimespan::FromSeconds(h.PeakSeconds)).ToIso8601();
            UE_LOG(LogMapwarPerformance,Display,
                TEXT("MAPWAR_HITCH utc=%s role=%s round=%d mode=%d map=%d session_s=%.3f burst_start_s=%.3f end_s=%.3f frame=%llu burst_frames=%d peak_frame_ms=%.2f dt_ms=%.2f tick_ms=%.2f online_input_ms=%.2f room_pump_ms=%.2f update_players_ms=%.2f draw_hud_ms=%.2f engine_game_cpu_ms=%.2f render_cpu_ms=%.2f rhi_cpu_ms=%.2f swap_buffer_ms=%.2f foreground=%d sector20m_x=%d sector20m_y=%d engine_time_sample=latest gpu_ms=%s"),
                *hitchUtc,role,report.Round,report.Mode,report.Map,h.PeakSeconds,h.AtSeconds,h.EndSeconds,static_cast<unsigned long long>(h.Frame),h.Frames,
                h.FrameMs,h.DtMs,h.TickMs,h.OnlineMs,h.PumpMs,h.PlayersMs,h.HudMs,
                h.EngineGameMs,h.RenderMs,h.RhiMs,h.SwapMs,int(h.Foreground),h.SectorX,h.SectorY,*gpuTime(h.GpuMs));
        }
    };
    if (Synchronous) writeReport();
    else AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask,MoveTemp(writeReport));
}
void AMapwarController::ObserveFrameStart(double Now) {
    auto& t=FrameTelemetry;
    if (t.PreviousStartAt>0 && t.PreviousActive) {
        const float frameMs=float((Now-t.PreviousStartAt)*1000.);
        if (frameMs>0) {
            auto& w=t.Window;
            if (w.Frames && (w.Round!=t.PreviousRound || w.Role!=t.PreviousRole ||
                             w.Mode!=t.PreviousMode || w.Map!=t.PreviousMap)) {
                FlushFrameTelemetry(Now);
                t.SessionStartAt=0;
            }
            if (t.SessionStartAt<=0) {
                t.SessionStartAt=t.PreviousStartAt;
                t.SessionStartUtc=FDateTime::UtcNow()-FTimespan::FromSeconds(Now-t.PreviousStartAt);
            }
            if (!w.Frames) {
                w.StartedAt=t.PreviousStartAt;
                w.Round=t.PreviousRound;
                w.Role=t.PreviousRole;
                w.Mode=t.PreviousMode;
                w.Map=t.PreviousMap;
            }
            ++w.Frames;
            w.PlayersMax=FMath::Max(w.PlayersMax,t.PreviousPlayers);
            w.SumFrameMs+=frameMs;
            w.MaxFrameMs=FMath::Max(w.MaxFrameMs,frameMs);
            w.MaxDtMs=FMath::Max(w.MaxDtMs,t.LastDtMs);
            w.MaxTickMs=FMath::Max(w.MaxTickMs,t.LastTickMs);
            w.MaxOnlineMs=FMath::Max(w.MaxOnlineMs,t.LastOnlineMs);
            w.MaxPumpMs=FMath::Max(w.MaxPumpMs,t.LastPumpMs);
            w.MaxPlayersMs=FMath::Max(w.MaxPlayersMs,t.LastPlayersMs);
            w.MaxHudMs=FMath::Max(w.MaxHudMs,t.LastHudMs);
            const float engineGameMs=FPlatformTime::ToMilliseconds(GGameThreadTime);
            const float renderMs=FPlatformTime::ToMilliseconds(GRenderThreadTime);
            const float rhiMs=FPlatformTime::ToMilliseconds(GRHIThreadTime);
            const float swapMs=FPlatformTime::ToMilliseconds(GSwapBufferTime);
            // Latest completed GPU timing, as used by UE's stat unit. No query or render-thread wait.
            const float gpuMs=FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles());
            if (gpuMs>0) {
                w.SumGpuMs+=gpuMs;
                ++w.GpuSamples;
            }
            w.MaxEngineGameMs=FMath::Max(w.MaxEngineGameMs,engineGameMs);
            w.MaxRenderMs=FMath::Max(w.MaxRenderMs,renderMs);
            w.MaxRhiMs=FMath::Max(w.MaxRhiMs,rhiMs);
            w.MaxSwapMs=FMath::Max(w.MaxSwapMs,swapMs);
            ++w.Histogram[FMath::Clamp(FMath::FloorToInt(frameMs),0,256)];
            const bool foreground=FApp::HasFocus();
            if (!t.PreviousForeground || !foreground) ++w.BackgroundFrames;
            if (frameMs>=33.333f) {
                ++w.Over33;
                if (frameMs>=50.f) ++w.Over50;
                if (frameMs>=100.f) ++w.Over100;
                const double atSeconds=t.PreviousStartAt-t.SessionStartAt;
                if (w.ActiveHitch.Frames && atSeconds-w.ActiveHitch.EndSeconds>.25)
                    FinishHitchBurst();
                auto& hitch=w.ActiveHitch;
                if (!hitch.Frames) hitch.AtSeconds=atSeconds;
                hitch.EndSeconds=Now-t.SessionStartAt;
                ++hitch.Frames;
                if (frameMs>hitch.FrameMs) {
                    hitch.FrameMs=frameMs;
                    hitch.Frame=t.PreviousFrame;
                    hitch.PeakSeconds=atSeconds;
                    hitch.DtMs=t.LastDtMs;
                    hitch.TickMs=t.LastTickMs;
                    hitch.OnlineMs=t.LastOnlineMs;
                    hitch.PumpMs=t.LastPumpMs;
                    hitch.PlayersMs=t.LastPlayersMs;
                    hitch.HudMs=t.LastHudMs;
                    hitch.EngineGameMs=engineGameMs;
                    hitch.RenderMs=renderMs;
                    hitch.RhiMs=rhiMs;
                    hitch.SwapMs=swapMs;
                    hitch.GpuMs=gpuMs;
                    hitch.Foreground=t.PreviousForeground && foreground;
                    hitch.SectorX=t.PreviousSectorX;
                    hitch.SectorY=t.PreviousSectorY;
                }
            }
            if (Now-w.StartedAt>=10.) FlushFrameTelemetry(Now);
        }
    } else {
        if (t.Window.Frames) FlushFrameTelemetry(Now);
        t.SessionStartAt=0;
    }
    t.PreviousStartAt=Now;
    t.PreviousFrame=GFrameCounter;
    t.PreviousActive=false;
    t.LastHudMs=0;
}
bool AMapwarController::UpdateMenuInput(float X,float Y,bool Click) {
    if (!LoadError.IsEmpty()) return false;
    const auto hit=[&](menu::Rect r){ return Click && r.contains(X,Y); };
    const auto pressed=[&](FKey key){ return WasInputKeyJustPressed(key); };
    if (Updater.IsModalOpen()) {
        const auto st=Updater.GetState();
        const bool busy=st==menu::UpdateState::Downloading || st==menu::UpdateState::Verifying || st==menu::UpdateState::Extracting;
        if (st==menu::UpdateState::Restarting) return true;
        if (pressed(EKeys::Escape) || hit(menu::updateClose)) {
            if (busy) Updater.CancelUpdate();
            else Updater.CloseModal();
            return true;
        }
        if (busy) {
            if (hit(menu::updateSecondary)) Updater.CancelUpdate();
            return true;
        }
        if (st==menu::UpdateState::Available) {
            if (pressed(EKeys::Enter) || hit(menu::updatePrimary)) {
                if (Updater.CanApply()) Updater.StartUpdate();
            } else if (pressed(EKeys::R) || hit(menu::updateSecondary)) {
                Updater.CheckForUpdates(true);
            }
            return true;
        }
        if (st==menu::UpdateState::Failed) {
            if (pressed(EKeys::Enter) || hit(menu::updatePrimary)) {
                if (Updater.CanApply()) Updater.StartUpdate();
                else Updater.CheckForUpdates(true);
            } else if (hit(menu::updateSecondary)) {
                Updater.CloseModal();
            }
            return true;
        }
        if (st==menu::UpdateState::Checking) {
            if (hit(menu::updateSecondary)) Updater.CloseModal();
            return true;
        }
        if (pressed(EKeys::Enter) || hit(menu::updatePrimary)) {
            Updater.CheckForUpdates(true);
        } else if (hit(menu::updateSecondary)) {
            Updater.CloseModal();
        }
        return true;
    }
    const bool atSettingsMain=MouseSettings.opened && !Bindings.Open && !MouseSettings.graphicsOpen;
    const bool atTitleMain=Game.screen==district::Screen::Start && !ProfileOpen && !EquipmentOpen && !MouseSettings.opened;
    if (!atTitleMain && !atSettingsMain) return false;
    const menu::Rect trigger=atSettingsMain ? menu::updateSettings : menu::updateStart;
    if (pressed(EKeys::U) || hit(trigger)) {
        Updater.OpenModal();
        return true;
    }
    return false;
}
void AMapwarController::PlayerTick(float Dt) {
    const double tickStarted=FPlatformTime::Seconds();
    Super::PlayerTick(Dt);
    const bool localController=IsLocalController();
    if (localController) ObserveFrameStart(tickStarted);
    float onlineMs=0, roomPumpMs=0, playersMs=0;
    ON_SCOPE_EXIT {
        if (localController) {
            auto& t=FrameTelemetry;
            t.LastDtMs=Dt*1000.f;
            t.LastTickMs=float((FPlatformTime::Seconds()-tickStarted)*1000.);
            t.LastOnlineMs=onlineMs;
            t.LastPumpMs=roomPumpMs;
            t.LastPlayersMs=playersMs;
            const bool online=Room.Stage==ERoomStage::Playing;
            t.PreviousActive=(online || Room.Stage==ERoomStage::Offline) && Game.screen==district::Screen::Play;
            t.PreviousRound=online ? Room.Generation() : 0;
            t.PreviousRole=!online ? EFrameRole::Solo : Room.Master ? EFrameRole::Host : EFrameRole::Guest;
            t.PreviousMode=int(Game.mode);
            t.PreviousMap=int(Game.mapKind);
            t.PreviousPlayers=online ? Room.Seats.Num() : 1;
            t.PreviousForeground=FApp::HasFocus();
            t.PreviousSectorX=FMath::FloorToInt(Game.player.x/20.f);
            t.PreviousSectorY=FMath::FloorToInt(Game.player.y/20.f);
        }
    };
    UpdateIndoorSections();
    UpdateBatteryProps();
    UpdatePickupProps();
    if (!localController)
        return;
    auto Before = Game.screen;
    ON_SCOPE_EXIT { UpdateInteractionFeedback(Dt,Before); };
    using district::Screen;
    if (Before==Screen::Result) { CaptureMatchResult(); Game.ageTrails(Dt); }
    else {
        MatchResult.Reset();
        if (Room.Stage==ERoomStage::Lobby || Room.Stage==ERoomStage::Offline)
            Room.SetPlayerLevel(district::playerLevel(Profiles.Experience));
    }
    bool Click = WasInputKeyJustPressed(EKeys::LeftMouseButton);
    int32 W, H;
    GetViewportSize(W, H);
    float S = FMath::Min(W / 1280.f, H / 720.f), MX = -1, MY = -1;
    if (S <= 0)
        return;
    if (GetMousePosition(MX, MY)) {
        MX = (MX - (W - 1280 * S) / 2) / S;
        MY = (MY - (H - 720 * S) / 2) / S;
    }
    MenuPointer = FVector2D(MX, MY);
    const double now=FPlatformTime::Seconds();
    if (now>=NextProfileFlush) {Profiles.Flush(); NextProfileFlush=now+2.;}
    bool RequestUpdateQuit=false;
    Updater.Tick(Dt,RequestUpdateQuit);
    if (RequestUpdateQuit) {
        Profiles.Flush();
        UKismetSystemLibrary::QuitGame(this,this,EQuitPreference::Quit,false);
        return;
    }
    if (Builder) {
        Builder->Tick(*this,Dt,MX,MY,Click);
        if (Builder->IsClosed()) { Builder.Reset(); SwitchInput(); }
        return;
    }
    if (UpdateMenuInput(MX,MY,Click)) return;
    if (Before==Screen::Start && !EquipmentOpen && !MouseSettings.opened && LoadError.IsEmpty() && ProfileInput(MX,MY,Click)) return;
    const bool AtStart = Before == Screen::Start;
    if ((AtStart || Before==Screen::Map) && LoadError.IsEmpty()) {
        for (int i=0;i<int(CharacterJobs.size());++i)
            if (CharacterJobs[i].IsValid() && CharacterJobs[i].IsReady()) { EnsureCharacter(i); break; }
    }
    const bool AtMap = Before == Screen::Map;
    const bool RootMap = AtMap && !Pin.opened && !GuestMap.opened &&
        (Room.Stage == ERoomStage::Offline || Room.Stage == ERoomStage::Lobby);
    if (EquipmentOpen) {
        if (RootMap && Room.Stage==ERoomStage::Lobby) {
            OnlineInput(Dt,false,MX,MY,true);
            if (Game.screen!=Before || Room.Stage!=ERoomStage::Lobby) {
                EquipmentOpen=false;
                SwitchInput();
                return;
            }
        }
        if ((AtStart || RootMap) && LoadError.IsEmpty()) {
            EquipmentInput(MX,MY,Click);
            return;
        }
        EquipmentOpen=false;
    } else if (!ProfileOpen && !MouseSettings.opened && LoadError.IsEmpty() &&
               (AtStart || (RootMap && LobbyPanel==menu::LobbyPanel::None)) && EquipmentInput(MX,MY,Click)) {
        return;
    }
    const auto SettingsButton = AtStart ? menu::settingsStart : AtMap ? menu::settingsHome : menu::settingsRound;
    constexpr menu::ResultCard resultCard{};
    const bool prompt=AtMap && (Room.Stage==ERoomStage::JoinPrompt || Room.Stage==ERoomStage::Connecting);
    const bool worldMapOpen=Pin.opened || GuestMap.opened;
    UpdatePinSearch(AtMap && worldMapOpen && (GuestMap.opened || !Pin.busy) &&
        !MouseSettings.opened && LoadError.IsEmpty() && DistrictCamera);
    PinSurvey.update(AtMap && worldMapOpen ? (GuestMap.opened ? &GuestMap : &Pin) : nullptr,PinService.districts.sessionFolder());
    const auto QuitButton = Before==Screen::Result ? resultCard.quit : AtStart ? menu::quitStart :
        prompt ? menu::quitPrompt : menu::quitButton(AtMap,worldMapOpen);
    const bool freeMenu=LobbyPanel==menu::LobbyPanel::None;
    const bool SettingsInput = freeMenu && (AtStart || RootMap || Before == Screen::Pause) && LoadError.IsEmpty() && DistrictCamera &&
        (GraphicsMenuInput(MX,MY,Click) || BindingMenuInput(MX,MY,Click) ||
         (MouseSettings.opened && DisplaySettings.input(MX,MY,Click,WasInputKeyJustPressed(EKeys::B),
             WasInputKeyJustPressed(EKeys::F),WasInputKeyJustPressed(EKeys::V))) ||
         MouseSettings.input(SettingsButton, MX, MY, Click,
            IsInputKeyDown(EKeys::LeftMouseButton), WasInputKeyJustPressed(EKeys::O),
            WasInputKeyJustPressed(EKeys::Escape), WasInputKeyJustPressed(EKeys::R),
            int(WasInputKeyJustPressed(EKeys::Right)) - int(WasInputKeyJustPressed(EKeys::Left)),
            WasInputKeyJustPressed(EKeys::One), WasInputKeyJustPressed(EKeys::Two)));
    if (SettingsInput && Room.Stage == ERoomStage::Offline) return;
    if (!SettingsInput && (freeMenu || worldMapOpen) && Before != Screen::Play &&
        (WasInputKeyJustPressed(EKeys::Q) || (AtStart && WasInputKeyJustPressed(EKeys::Escape)) ||
         (Click && QuitButton.contains(MX, MY)))) {
        UKismetSystemLibrary::QuitGame(this, this, EQuitPreference::Quit, false);
        return;
    }
    if (!LoadError.IsEmpty() || !DistrictCamera)
        return;
    const bool VoiceInput=!SettingsInput && NoxVoiceInput(MX,MY,Click);
    if (AtStart) {
        AudioRound=-1;
        Departure.Reset();
        if (WasInputKeyJustPressed(EKeys::Enter) || (Click && menu::soloEntry.contains(MX,MY))) {
            Room.Notice.Empty();
            Game.setLoadout(Room.LocalLoadout());
            Game.screen=Screen::Map;
        } else if (WasInputKeyJustPressed(EKeys::H) || (Click && menu::hostEntry.contains(MX,MY))) {
            Room.Open(true);
            if (Room.Stage!=ERoomStage::Offline) { Game.screen=Screen::Map; SyncRoomDistrict(); }
        } else if (WasInputKeyJustPressed(EKeys::J) || (Click && menu::joinEntry.contains(MX,MY))) {
            Room.Notice.Empty();
            Room.Stage=ERoomStage::JoinPrompt;
            Game.screen=Screen::Map;
        }
        return;
    }
    if (Before==Screen::Play && !Game.waitingToRespawn() && !VoiceInput && !NoxVoiceOpen) {
        if (Game.weapon==district::Weapon::Rifle && MouseSettings.holdRifleScope) {
            ScopedLife=Bindings.Down(*this,EPlayAction::Zoom) && !IsLookingBack() ? Game.respawns : INDEX_NONE;
            ZoomWeapon=Game.weapon;
        } else if ((Game.weapon==district::Weapon::Rifle || Game.weapon==district::Weapon::MachineGun) &&
            !IsLookingBack() && Bindings.Pressed(*this,EPlayAction::Zoom)) {
            ScopedLife=WantsWeaponZoom() ? INDEX_NONE : Game.respawns;
            ZoomWeapon=Game.weapon;
            ScopeOpenedAt=GetWorld()->GetTimeSeconds();
        }
        if (!IsRifleScoped() && Bindings.Pressed(*this,EPlayAction::View)) ChaseView=!ChaseView;
        if (Bindings.Pressed(*this,EPlayAction::CollisionView)) CollisionView=!CollisionView;
    }
    if (Before == Screen::Map && Room.Stage == ERoomStage::Offline) {
        if (!Pin.opened && LobbyInput(MX,MY,Click)) return;
        if (Pin.opened) {
            ReadWorldMapInput(MX,MY,Click);
            return;
        }
        if (WasInputKeyJustPressed(EKeys::Escape) || (Click && menu::leaveLobby.contains(MX,MY))) {
            Game.screen=Screen::Start;
            return;
        }
    }
    const bool hadRoom=Room.Stage!=ERoomStage::Offline;
    const double onlineStarted=FPlatformTime::Seconds();
    const bool onlineHandled=OnlineInput(Dt, Click, MX, MY, SettingsInput || VoiceInput || NoxVoiceOpen);
    onlineMs=float((FPlatformTime::Seconds()-onlineStarted)*1000.);
    if (hadRoom) roomPumpMs=Room.LastPumpMilliseconds();
    if (onlineHandled) {
        UpdateShotAudio(Dt);
        const double playersStarted=FPlatformTime::Seconds();
        UpdatePlayers(Dt);
        playersMs+=float((FPlatformTime::Seconds()-playersStarted)*1000.);
        if (Game.screen != Before) {
            MouseSettings.close();
            SwitchInput();
        }
        if (Game.screen != Screen::Map && Game.screen != Screen::Start) UpdateCamera();
        return;
    }
    if (Before == Screen::Map) {
        if (WasInputKeyJustPressed(EKeys::Enter) || (Click && menu::start.contains(MX, MY))) {
            const auto point=Departure.Get(Game.mapStart);
            Game.start(point.x,point.y);
        }
        if (Game.screen == Screen::Play) {
            UE_LOG(LogMapwar, Display, TEXT("Round started at %.1f, %.1f m."), Game.player.x, Game.player.y);
            LastEast = Game.player.x;
            LastNorth = Game.player.y;
        }
    } else if (Before == Screen::Play) {
        if (VoiceInput || NoxVoiceOpen) {
            Game.setGatlingTrigger(false);
            Game.update(Dt,0,0,false,false,false,false,false);
        } else if (WasInputKeyJustPressed(EKeys::Escape))
            Game.screen = Screen::Pause;
        else {
            float DX, DY;
            GetInputMouseDelta(DX, DY);
            const float Scale = WeaponLookScale();
            Game.look(-DX * Scale, DY * Scale);
            const int HitsBefore=Game.hits;
            using A=EPlayAction;
            const int Slot = WeaponKey();
            if (!Game.waitingToRespawn() && Slot != INDEX_NONE && Slot != int(Game.weapon)) {
                Game.equip(static_cast<district::Weapon>(Slot));
                PlayDraw(Game.weapon);
            }
            if (Game.mode==district::Mode::Explore && Bindings.Pressed(*this,A::ExploreFlight))
                Game.setFlight(Game,!Game.flying);
            const bool Jump=Bindings.Pressed(*this,A::Jump);
            const bool firing=ReadTrigger();
            Game.setGatlingTrigger(firing);
            Game.update(Dt, Bindings.Down(*this,A::Forward)-Bindings.Down(*this,A::Back),
                        Bindings.Down(*this,A::Right)-Bindings.Down(*this,A::Left),
                        Bindings.Down(*this,A::Sprint),Jump,Bindings.Down(*this,A::Crouch),
                        Jump || Bindings.Down(*this,A::Jump),WantsWeaponZoom() && Game.weapon==district::Weapon::Rifle);
            if (Game.screen == Screen::Play) {
                if (Bindings.Pressed(*this,A::Reload)) Game.reload(Game.weapon);
                const bool heavy=Game.weapon==district::Weapon::Spade &&
                    (Bindings.Pressed(*this,A::Zoom) || Bindings.Down(*this,A::Zoom));
                if (firing || heavy) Game.shoot(heavy);
            }
            if (Game.hits>HitsBefore) PlayHitConfirmation(0);
        }
    } else {
        const bool result=Before==Screen::Result;
        const bool departed=result && MatchResult && MatchResult->Session==EResultSession::DepartedGuest;
        if (WasInputKeyJustPressed(EKeys::M) || (departed && WasInputKeyJustPressed(EKeys::Enter)) ||
            (Click && (result ? resultCard.leave : menu::secondary).contains(MX, MY))) {
            if (!result && Game.mode==district::Mode::Explore) Game.screen=Screen::Result;
            else Game.screen=departed ? Screen::Start : Screen::Map;
        } else if (WasInputKeyJustPressed(EKeys::Enter) ||
                 (Before == Screen::Pause && WasInputKeyJustPressed(EKeys::Escape)) ||
                 (Click && !departed && (result ? resultCard.replay : menu::primary).contains(MX, MY))) {
            if (Before == Screen::Result)
                Game.start(LastEast, LastNorth);
            else
                Game.screen = Screen::Play;
        }
    }
    if (Game.screen==Screen::Result) CaptureMatchResult();
    UpdateShotAudio(Dt);
    const double playersStarted=FPlatformTime::Seconds();
    UpdatePlayers(Dt);
    playersMs+=float((FPlatformTime::Seconds()-playersStarted)*1000.);
    if (Game.screen != Before)
        SwitchInput();
    if (Game.screen != Screen::Map)
        UpdateCamera();
}
void AMapwarHUD::DrawHUD() {
    const double hudStarted=FPlatformTime::Seconds();
    Super::DrawHUD();
    auto *PC = Cast<AMapwarController>(GetOwningPlayerController());
    if (!PC || !Canvas)
        return;
    ON_SCOPE_EXIT { PC->FrameTelemetry.LastHudMs=float((FPlatformTime::Seconds()-hudStarted)*1000.); };
    DrawGameHUD(PC);
    if (!PC->DisplaySettings.showFps || FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"))) {
        FrameSampleStart=0;
        return;
    }
    const double now=FPlatformTime::Seconds();
    if (!FrameSampleStart) {
        FrameSampleStart=now;
        FramesInSample=0;
        FrameRateText.Reset();
    } else {
        ++FramesInSample;
        const double elapsed=now-FrameSampleStart;
        if (elapsed>=.5) {
            FrameRateText=FString::Printf(TEXT("%d FPS"),int(FMath::RoundToInt(FramesInSample/elapsed)));
            FrameSampleStart=now;
            FramesInSample=0;
        }
    }
    const float scale=FMath::Min(Canvas->ClipX/1280.f,Canvas->ClipY/720.f);
    if (!FrameRateText.IsEmpty()) {
        const menu::Rect pill{8.f,6.f,78.f,22.f};
        visualui::surface(Canvas,pill,menu::SurfaceKind::CreamPill,Mint,11.f,scale,0.f,0.f);
        DrawRect(FLinearColor(FColor(255,46,147,255)),15.f*scale,14.f*scale,6.f*scale,6.f*scale);
        if (PC->RoomFont) {
            visualui::centeredText(Canvas,PC->RoomFont,{22.f,6.f,60.f,22.f},TCHAR_TO_UTF8(*FrameRateText),12.f,
                Ink,false,scale,0.f,0.f);
        } else {
            DrawText(FrameRateText,Ink,24*scale,8*scale,GEngine->GetMediumFont(),scale*.9f);
        }
    }
}

void AMapwarHUD::DrawGameHUD(AMapwarController* PC) {
    auto &G = PC->Game;
    const bool noText=FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"));
    using district::Screen;
    float W = Canvas->ClipX, H = Canvas->ClipY, S = FMath::Min(W / 1280.f, H / 720.f), X = (W - 1280 * S) / 2,
          Y = (H - 720 * S) / 2;
    auto Box = [&](float x, float y, float w, float h, FLinearColor C) {
        DrawRect(C, X + x * S, Y + y * S, w * S, h * S);
    };
    auto Label = [&](const FString &Str, float x, float y, float Size, FLinearColor C) {
        if (noText) return;
        DrawText(Str, C, X + x * S, Y + y * S, GEngine->GetMediumFont(), Size * S / 14.f);
    };
    const auto srgb=[](uint8 r,uint8 g,uint8 b,uint8 a=255) {
        FLinearColor c(FColor(r,g,b,a)); c.A=a/255.f; return c;
    };
    // Theme 02: POP STREET — MACHIKADO SPLASH!
    const FLinearColor Palette[] = {
        Ink,                                 // Background (#14121F Deep Ink Black)
        srgb(27,23,46,255),                  // Panel (#1B172E Armory Deep Plum)
        srgb(255,253,245,255),               // Paper (#FFFDF5 Warm Cream White)
        srgb(110,104,133,255),               // Muted (#6E6885 Plum Muted)
        Mint,                                // Mint (#C8FF00 Electric Lime)
        srgb(255,107,0,255),                 // Orange (#FF6B00 Pop Orange)
        srgb(45,41,66,255),                  // Grid (#2D2942 Dark Plum Rule)
        srgb(20,18,31,232),                  // Glass (#14121F @ 91%)
        srgb(255,253,245,255),               // Cream (#FFFDF5 Sticker Paper)
        srgb(35,32,54,255),                  // Teal (#232036 Dark Plum Chip)
        srgb(0,229,255,255),                 // Seafoam (#00E5FF Electric Cyan)
        srgb(230,226,211,255),               // Rule (#E6E2D3 Cream Divider)
        FLinearColor(pinmap::coverageBasic),
        FLinearColor(pinmap::coverageDetailed),
        srgb(0,229,255,255),                 // BuildingLod3 (#00E5FF Cyan Chip)
        srgb(255,46,147,255),                // BuildingLod4 (#FF2E93 Pink Chip)
        srgb(255,46,147,255),                // RedTeam (#FF2E93 Hot Street Pink)
        srgb(0,200,255,255),                 // BlueTeam (#00C8FF Electric Cyan)
        srgb(255,46,147,255),                // Pink (#FF2E93 Hot Pink)
        srgb(91,85,112,255),                 // SubInk (#5B5570 Light-surface subtext)
        srgb(181,174,201,255),               // DarkSub (#B5AEC9 Dark-surface subtext)
        srgb(0,149,217,255),                 // CyanInk (#0095D9 High-contrast cyan on cream)
        srgb(118,176,0,255)                  // LimeInk (#76B000 High-contrast lime on cream)
    };
    const auto lightText=[](menu::Ink c) {
        return c==menu::Ink::Paper || c==menu::Ink::Cream || c==menu::Ink::Mint || c==menu::Ink::Seafoam || c==menu::Ink::DarkSub;
    };
    const auto drawPostcard=[&]() {
        const int idx=PC->Room.LocalCharacter();
        if (!PC->ResultPostcards.IsValidIndex(idx)) return;
        auto* art=PC->ResultPostcards[idx].Get();
        if (!art) return;
        const float aspect=float(art->GetSizeX())/art->GetSizeY();
        const float u=FMath::Min(1.f,(16.f/9.f)/aspect), v=FMath::Min(1.f,aspect/(16.f/9.f));
        DrawTexture(art,X,Y,1280*S,720*S,(1-u)*.5f,(1-v)*.5f,u,v,FLinearColor::White,BLEND_Opaque);
    };
    const double nowSeconds=FPlatformTime::Seconds();
    menu::Canvas UI{
        [&](menu::Rect r,menu::Ink c) { Box(r.x,r.y,r.w,r.h,Palette[int(c)]); },
        [&](float l,float t,float size,const char* str,menu::Ink c) {
            if (noText || !str || !*str) return;
            if (PC->RoomFont) {
                auto Font=PC->RoomFont->GetLegacySlateFontInfo();
                Font.Size=FMath::Max(1.f,Font.Size*size*S/21.f);
                FCanvasTextItem Item(FVector2D(X+l*S,Y+t*S),FText::FromString(UTF8_TO_TCHAR(str)),Font,Palette[int(c)]);
                if (lightText(c))
                    Item.EnableShadow(FLinearColor(0.03f,0.02f,0.05f,.68f),FVector2D(FMath::Max(1.f,1.2f*S),FMath::Max(1.f,1.2f*S)));
                Canvas->DrawItem(Item);
                return;
            }
            DrawText(UTF8_TO_TCHAR(str),Palette[int(c)],X+l*S,Y+t*S,PC->RoomFont,size*S/21.f);
        },
        float(PC->MenuPointer.X), float(PC->MenuPointer.Y),
        [&](menu::Rect r,int slot,menu::Ink c) {
            if (PC->WeaponIcons) DrawTexture(PC->WeaponIcons,X+r.x*S,Y+r.y*S,r.w*S,r.h*S,
                slot/8.f,0,1.f/8.f,1,Palette[int(c)],BLEND_Translucent);
        },
        [&](menu::Rect r,menu::Glyph g,menu::Ink c) { visualui::glyph(Canvas,r,g,Palette[int(c)],S,X,Y); },
        [&](menu::Rect r,int slot,int variant) { visualui::weapon(Canvas,r,slot,variant,S,X,Y); },
        [&](menu::Rect r,int character) {
            const int chosen=playable::valid(character) ? character : PC->Room.LocalCharacter();
            auto* art=PC->ResultPostcards[chosen].Get();
            if (!art) return;
            const float aspect=float(art->GetSizeX())/art->GetSizeY();
            const bool tall=r.h>r.w*1.25f;
            const float v=tall ? .78f : .43f;
            const float u=FMath::Min(1.f,(r.w/r.h)*v/aspect);
            const float left=tall ? 0.f : .22f-u*.5f;
            DrawTexture(art,X+r.x*S,Y+r.y*S,r.w*S,r.h*S,FMath::Max(0.f,left),tall ? 0.f : .035f,u,v,FLinearColor::White,BLEND_Opaque);
        },
        [&](menu::Rect r) {
            const bool chart=PC->DistrictChart && G.mapKind!=district::MapKind::ScanRoom;
            const menu::Rect uv=chart ? menu::Rect{0,0,1,1} : menu::Rect{district::panelX/1280.f,district::panelY/720.f,district::panelSize/1280.f,district::panelSize/720.f};
            DrawTexture(chart ? PC->DistrictChart.Get() : PC->Selector.Get(),X+r.x*S,Y+r.y*S,r.w*S,r.h*S,uv.x,uv.y,uv.w,uv.h,FLinearColor::White,BLEND_Opaque);
        },
        nowSeconds,
        [&](menu::Rect r,menu::SurfaceKind k,menu::Ink accent,float radius) {
            visualui::surface(Canvas,r,k,Palette[int(accent)],radius,S,X,Y);
        },
        [&](menu::Rect r,const char* str,float size,menu::Ink c) {
            visualui::centeredText(Canvas,PC->RoomFont,r,str,size,Palette[int(c)],lightText(c),S,X,Y);
        },
        [&](menu::Rect r,float amount,menu::Ink c,int steps) {
            visualui::progressBar(Canvas,r,amount,Palette[int(c)],steps,S,X,Y);
        },
        [&](menu::Rect r,menu::Ink c,bool brackets) {
            visualui::frame(Canvas,r,Palette[int(c)],brackets,S,X,Y);
        },
        [&]() { visualui::backdrop(Canvas,W,H,S,X,Y,nowSeconds); },
        [&](float darkness) {
            drawPostcard();
            visualui::heroScrim(Canvas,W,H,S,X,Y,darkness);
        }
    };
    ON_SCOPE_EXIT {
        if (G.screen==Screen::Play || G.screen==Screen::Result) battlefeedback::draw(UI,PC->BattleFeedback);
        if (G.screen==Screen::Play && !PC->MouseSettings.opened) PC->WeaponFeedback.draw(UI);
        PC->MenuFeedback.draw(UI);
    };
    if (PC->Builder) {
        PC->Builder->Draw(*this,*PC,UI,S,X,Y);
        return;
    }
    if (!PC->LoadError.IsEmpty()) {
        UI.drawBackdrop();
        UI.panelBox({48,144,1184,220},menu::SurfaceKind::Modal,menu::Ink::Orange,16.f);
        UI.symbol({76,184,84,84},menu::Glyph::Warning,menu::Ink::Orange);
        Label(PC->LoadError, 184, 214, 20, Ink);
        UI.action(G.screen==Screen::Start ? menu::quitStart : menu::quitHome,menu::Glyph::Exit,"終了","Q",menu::Style::Primary);
        return;
    }
    if (PC->Updater.IsModalOpen()) {
        UI.drawBackdrop();
        const auto UpdateView=PC->Updater.BuildView();
        UI.updateModal(UpdateView);
        return;
    }
    if (PC->EquipmentOpen && (G.screen==Screen::Start || G.screen==Screen::Map)) {
        UI.drawBackdrop();
        DrawEquipment(*PC,UI);
        return;
    }
    if (PC->MouseSettings.opened) {
        UI.drawBackdrop();
        if (PC->Bindings.Open) UI.bindings(PC->Bindings);
        else if (PC->MouseSettings.graphicsOpen) UI.graphics(PC->MouseSettings,PC->DisplaySettings);
        else {
            const auto UpdateView=PC->Updater.BuildView();
            UI.settings(PC->MouseSettings,PC->DisplaySettings,GameVersionLabel(),&PC->Bindings,&UpdateView);
        }
        return;
    }
    if (G.screen == Screen::Start) {
        DrawRect(Ink,0,0,W,H);
        if (PC->ProfileOpen) {
            UI.drawBackdrop();
            DrawProfile(*PC,UI);
        } else {
            const int lv=district::playerLevel(PC->Profiles.Experience);
            const int64 startXp=district::levelStart(lv), nextXp=district::levelStart(lv+1);
            const float xpFrac=lv==district::maxPlayerLevel ? 1.f : FMath::Clamp(float(PC->Profiles.Experience-startXp)/float(FMath::Max<int64>(1,nextXp-startXp)),0.f,1.f);
            const auto UpdateView=PC->Updater.BuildView();
            UI.startMenu(TCHAR_TO_UTF8(*PC->Room.Notice),GameVersionLabel(),TCHAR_TO_UTF8(*PC->Profiles.Current.Name),
                         lv,xpFrac,PC->Profiles.ToyPoints,PC->Room.LocalCharacter(),&UpdateView);
        }
        return;
    }
    if (G.screen == Screen::Map) {
        DrawRect(Ink, 0, 0, W, H);
        if (PC->Pin.opened || PC->GuestMap.opened) {
            auto& picker=PC->GuestMap.opened ? PC->GuestMap : PC->Pin;
            picker.tileFailed = false;
            TSet<FString> visible;
            auto raster = [&](const pinmap::Tile& tile) {
                FString key(UTF8_TO_TCHAR(tile.key.c_str()));
                visible.Add(key);
                auto& textures = PC->PinTiles.FindOrAdd(key);
                if (!textures.Basemap) {
                    std::vector<unsigned char> bytes;
                    if (PC->PinService.image(tile.key,bytes,picker.tileFailed))
                        textures.Basemap = FImageUtils::ImportBufferAsTexture2D(TArrayView64<const uint8>(bytes.data(),int64(bytes.size())));
                }
                auto* coverageTexture = GetCoverageTile(textures,tile,picker);
                auto r=tile.dest, uv=tile.uv;
                if (textures.Basemap) DrawTexture(textures.Basemap,X+r.x*S,Y+r.y*S,r.w*S,r.h*S,
                    uv.x,uv.y,uv.w,uv.h,FLinearColor::White,BLEND_Opaque);
                if (coverageTexture) DrawTexture(coverageTexture,X+r.x*S,Y+r.y*S,r.w*S,r.h*S,
                    uv.x,uv.y,uv.w,uv.h,FLinearColor::White,BLEND_Translucent);
                PC->PinSurvey.patches(tile,picker.coverageLayer,[&](UTexture2D* mask,menu::Rect dest,menu::Rect base,menu::Rect survey) {
                    const auto patch = [&](UTexture2D* image,menu::Rect area,EBlendMode blend) {
                        DrawTexture(image,X+dest.x*S,Y+dest.y*S,dest.w*S,dest.h*S,
                            area.x,area.y,area.w,area.h,FLinearColor::White,blend);
                    };
                    // Verified empty parts of the survey also supersede the national index.
                    if (textures.Basemap) patch(textures.Basemap,base,BLEND_Opaque);
                    else UI.box(dest,menu::Ink::Grid);
                    patch(mask,survey,BLEND_Translucent);
                });
            };
            pinmap::draw(picker,UI,raster);
            for(auto it=PC->PinTiles.CreateIterator();it;++it) if (!visible.Contains(it.Key())) it.RemoveCurrent();
            return;
        }
        using Panel=menu::LobbyPanel;
        const bool solo=PC->Room.Stage==ERoomStage::Offline;
        if (PC->LobbyPanel==Panel::Location) {
            DrawTexture(PC->Selector,X,Y,1280*S,720*S,0,0,1,1,FLinearColor::White,BLEND_Opaque);
            const bool teamGates=district::teamMode(G.mode);
            UI.location(G.mapKind,solo || PC->Room.Master,teamGates);
            if (teamGates) {
                for (int team=0;team<2;++team) {
                    const auto gate=G.mode==district::Mode::Sabotage ? G.sabotageGate(team) : G.batteryBase(team);
                    const auto center=G.chartCenter();
                    const float px=district::panelX+(1+(gate.x-center.x)/G.chartExtent())*district::panelSize*.5f;
                    const float py=district::panelY+(1-(gate.y-center.y)/G.chartExtent())*district::panelSize*.5f;
                    UI.box({px-16,py-16,32,32},menu::Ink::Background);
                    UI.symbol({px-13,py-13,26,26},gamehud::teamEmblem(team),gamehud::teamInk(team));
                }
            } else if (PC->Departure.IsSet() || G.mapKind==district::MapKind::OsakaExpo) {
                const auto point=PC->Departure.Get(G.mapStart);
                const float radius=G.chartExtent();
                const auto center=G.chartCenter();
                const float px=district::panelX+(point.x-center.x+radius)/(2*radius)*district::panelSize;
                const float py=district::panelY+(radius+center.y-point.y)/(2*radius)*district::panelSize;
                UI.symbol({px-14,py-30,28,32},menu::Glyph::Pin,menu::Ink::Mint);
            }
            return;
        }
        const int selected=PC->Room.LocalCharacter();
        UI.drawHero(.92f);
        if (!solo && PC->Room.Stage!=ERoomStage::Lobby) {
            DrawRoom(PC,S,X,Y,UI);
            UI.quit(menu::quitPrompt);
            return;
        }
        const auto& room=PC->Room;
        FString location=PC->Departure.IsSet() ? TEXT("地図で選択した地点") :
            PC->DistrictFolder.IsEmpty() ? TEXT("おすすめ地点") : TEXT("ピンの近く");
        if (!solo && room.District.Revision>0 && (!room.Master || !PC->Departure.IsSet()))
            location=FString::Printf(TEXT("%.5f, %.5f"),room.District.Latitude,room.District.Longitude);
        const auto kind=solo ? G.mapKind : room.District.Kind;
        if (kind==district::MapKind::NightWorkshop) location=TEXT("真夜中の天文室");
        if (kind==district::MapKind::ScanRoom) location=TEXT("スキャンルーム");
        if (kind==district::MapKind::Apartment) location=UTF8_TO_TCHAR(menu::apartmentName);
        if (kind==district::MapKind::Factory) location=UTF8_TO_TCHAR(menu::factoryName);
        if (kind==district::MapKind::Cast) location=UTF8_TO_TCHAR(menu::castName);
        if (kind==district::MapKind::FountainGarden) location=UTF8_TO_TCHAR(menu::gardenName);
        if (kind==district::MapKind::OsakaExpo) location=TEXT("大阪・関西万博（夢洲）");
        const bool ready=solo || room.DistrictsReady();
        const auto localState=room.LocalId>=0 ? room.DistrictState(room.LocalId) : ERoomDistrictState::Loading;
        const bool retry=!solo && !room.Master && (localState==ERoomDistrictState::Failed || localState==ERoomDistrictState::Mismatch);
        FString notice=PC->CharacterNotice.IsEmpty() ? room.Notice : PC->CharacterNotice;
        if (retry) notice=localState==ERoomDistrictState::Mismatch ? TEXT("マスターと街のデータが一致しません。") : TEXT("街を読み込めませんでした。");
        else if (!solo && !room.Master && PC->Pin.busy)
            notice=FString::Printf(TEXT("%s  %d%%"),UTF8_TO_TCHAR(PC->Pin.progress.label),PC->Pin.progress.percent);
        else if (!ready && room.Master)
            notice=FString::Printf(TEXT("街の準備完了  %d / %d 人"),room.ReadyDistrictCount(),room.DistrictSeatCount());
        else if (notice.IsEmpty() && room.DirectOnly) notice=TEXT("中継に接続できません。直接接続を試せます。");
        UI.lobby(solo,room.Master,G.mode,G.killLimit,selected,TCHAR_TO_UTF8(*location),room.DistrictSeatCount(),
                 TCHAR_TO_UTF8(*notice),ready,retry);
        if (!solo && district::teamMode(G.mode)) DrawRoom(PC,S,X,Y,UI);
        if (PC->LobbyPanel!=Panel::None) {
            DrawRect(FLinearColor(0,0,0,.75f),0,0,W,H);
            if (PC->LobbyPanel==Panel::Rules) UI.rules(kind,PC->PendingMode,PC->PendingKills);
            else if (PC->LobbyPanel==Panel::Members) DrawRoom(PC,S,X,Y,UI);
            else if (PC->LobbyPanel==Panel::Character) UI.characters(selected,[&](menu::Rect r,int i) {
                const auto portrait=PC->ResultPostcards[i];
                const float uw=(r.w/r.h)*.78f*portrait->GetSizeY()/float(portrait->GetSizeX());
                DrawTexture(portrait,X+r.x*S,Y+r.y*S,r.w*S,r.h*S,0,0,uw,.78f,FLinearColor::White,BLEND_Opaque);
            });
        }
        return;
    }
    if (G.screen != Screen::Play) {
        if (G.screen==Screen::Result) {
            DrawRect(Ink,0,0,W,H);
            UI.drawBackdrop();
            if (PC->MatchResult) DrawMatchResult(*PC->MatchResult,UI);
            return;
        }
        DrawRect(FLinearColor(0,0,0,.65f),0,0,W,H);
        if (PC->Room.Stage == ERoomStage::Offline)
            UI.solo(G,PC->Room.PlayerName(0,false));
        else
            DrawRoom(PC, S, X, Y, UI);
        if (!PC->Pin.appearance.empty()) UI.text(36,681,12,PC->Pin.appearance.c_str(),menu::Ink::Muted);
        return;
    }
    if (G.waitingToRespawn()) {
        DrawDamageFeedback(G,FMath::Max(0,PC->Room.LocalId),G.yaw,false);
        if (G.mode==district::Mode::Sabotage) gamehud::drawSabotageStatus(UI,G,PC->Room);
        gamehud::drawRespawn(UI,G);
        DrawBattleOverlay(PC,UI);
        return;
    }
    const bool scoped=PC->IsRifleScoped();
    if (G.battle()) DrawPlayerMarkers(PC,S);
    if (G.mode==district::Mode::Sabotage) DrawScanMarks(PC,S);
    else ScanStartedAt=ScanSince=-1;
    if (scoped) DrawRifleScope(PC->ScopeLens,PC->ScopeFocus(),G.timeToNextShot()<=0);
    else if (!PC->IsLookingBack()) DrawWeaponReticle(G);
    if (G.battle() && !G.impacts.empty()) {
        const int localId=PC->Room.Stage==ERoomStage::Playing ? PC->Room.LocalId : 0;
        DrawDamageFeedback(G,localId,G.yaw+(PC->IsLookingBack() ? district::pi : 0.f),scoped);
    }
    gamehud::draw(UI,G,PC->Bindings,FMath::Max(0,PC->Room.LocalId));
    if (G.mode==district::Mode::Sabotage) gamehud::drawSabotageStatus(UI,G,PC->Room);
    if (PC->CollisionView) DrawCollisionLegend(*PC,UI,S,X,Y);
    using district::overlay::Pixel;
    district::overlay::minimap(UI,G,PC->MinimapBuildingLod!=nullptr,[&](menu::Rect R) {
        // The scan's selector frames the room. Its full-world chart encodes the measured collision boundary.
        const bool useChart=PC->DistrictChart && G.mapKind!=district::MapKind::ScanRoom;
        const menu::Rect UV = useChart ? menu::Rect{0,0,1,1} :
            menu::Rect{district::panelX/1280.f,district::panelY/720.f,district::panelSize/1280.f,district::panelSize/720.f};
        DrawTexture(useChart ? PC->DistrictChart.Get() : PC->Selector.Get(),X+R.x*S,Y+R.y*S,
                    R.w*S,R.h*S,UV.x,UV.y,UV.w,UV.h,FLinearColor::White,BLEND_Opaque);
        if (PC->MinimapBuildingLod)
            DrawTexture(PC->MinimapBuildingLod.Get(),X+R.x*S,Y+R.y*S,R.w*S,R.h*S,
                        0,0,1,1,FLinearColor::White,BLEND_Translucent);
    },[&](Pixel A,Pixel B,Pixel C,menu::Ink Color) {
        FCanvasUVTri Tri{};
        Tri.V0_Pos = {X+A.x*S,Y+A.y*S};
        Tri.V1_Pos = {X+B.x*S,Y+B.y*S};
        Tri.V2_Pos = {X+C.x*S,Y+C.y*S};
        Tri.V0_Color = Tri.V1_Color = Tri.V2_Color = Palette[int(Color)];
        Canvas->K2_DrawTriangle(nullptr,{Tri});
    },[&] {
        auto Party=district::overlay::partyMap(G,PC->Room,Canvas);
        Party.scanPulse=district::overlay::scanMarkAlpha(ScanSince)>0;
        return Party;
    }());
    if (G.battle()) DrawBattleOverlay(PC,UI);
    DrawNoxVoice(PC,UI);
}

void AMapwarHUD::DrawRifleScope(UTexture2D* Lens,float Focus,bool Ready) {
    const float w=Canvas->ClipX,h=Canvas->ClipY;
    const FVector2D center(w*.5f,h*.5f);
    const float unit=FMath::Min(w,h)/1080.f;
    const float half=720.f*unit;
    const float x=center.X-half,y=center.Y-half;
    if (x>0) {
        DrawRect(FLinearColor::Black,0,0,x+1,h);
        DrawRect(FLinearColor::Black,w-x-1,0,x+1,h);
    }
    if (y>0) {
        DrawRect(FLinearColor::Black,0,0,w,y+1);
        DrawRect(FLinearColor::Black,0,h-y-1,w,y+1);
    }
    DrawTexture(Lens,x,y,2*half,2*half,0,0,1,1,FLinearColor::White,BLEND_Translucent);

    const FLinearColor ink(Ready ? FColor(42,191,88) : FColor(200,170,106));
    const float line=FMath::Max(1.f,unit*1.8f);
    if (Ready) DrawRect(ink,center.X-line,center.Y-line,2*line,2*line);
    TArray<FCanvasUVTri> arrows;
    arrows.Reserve(4);
    for (FVector2D axis : {FVector2D(1,0),FVector2D(-1,0),FVector2D(0,1),FVector2D(0,-1)}) {
        const FVector2D start=center+axis*(13*unit),end=center+axis*(34*unit);
        DrawLine(start.X,start.Y,end.X,end.Y,ink,line);
        const FVector2D base=center+axis*(unit*FMath::Lerp(155.f,59.f,Focus));
        const FVector2D side(-axis.Y*5*unit,axis.X*5*unit);
        auto& triangle=arrows.AddDefaulted_GetRef();
        triangle.V0_Pos=base+side;
        triangle.V1_Pos=base+axis*(10*unit);
        triangle.V2_Pos=base-side;
        triangle.V0_Color=triangle.V1_Color=triangle.V2_Color=ink;
    }
    FCanvasTriangleItem markers(arrows,Canvas->DefaultTexture->GetResource());
    Canvas->DrawItem(markers);
}
