#pragma once
#include "CoreMinimal.h"
#include "Async/Future.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "District.h"
#include "GameAudio.h"
#include "BattleFeedback.h"
#include "MenuFeedback.h"
#include "WeaponFeedback.h"
#include "NoxVoice.h"
#include "MapwarRoom.h"
#include "GameUpdater.h"
#include "PinMap.h"
#include "PinCoverageSurvey.h"
#include "PlayerProfiles.h"
#include "MatchResult.h"
#include "RunnerModel.h"
#include "MapwarGame.generated.h"

class ACameraActor;
class ADistrictSky;
class AMapwarRunner;
namespace mapbuilder::editor { class FMapwarBuilder; }
class UProceduralMeshComponent;
class SPinSearchWidget;
class SEditableTextBox;
struct FMapwarCoverageTileJob;

USTRUCT()
struct FMapwarPinTileTextures {
    GENERATED_BODY()
    UPROPERTY() TObjectPtr<UTexture2D> Basemap;
    UPROPERTY() TObjectPtr<UTexture2D> Coverage[4];
    TSharedPtr<FMapwarCoverageTileJob,ESPMode::ThreadSafe> Jobs[pinmap::coverageLayerCount];
    uint8 CheckedLayers = 0;
};

UCLASS()
class AMapwarMode : public AGameModeBase {
    GENERATED_BODY()
  public:
    AMapwarMode();
};

UCLASS()
class AMapwarController : public APlayerController {
    GENERATED_BODY()
  public:
    AMapwarController();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void PlayerTick(float DeltaSeconds) override;
    virtual bool InputKey(const FInputKeyEventArgs& Params) override;
    district::Round Game;
    FMapwarRoom Room;
    FGameUpdater Updater;
    UPROPERTY() TObjectPtr<UFont> RoomFont;
    UPROPERTY() TObjectPtr<UTexture2D> Selector;
    UPROPERTY() TObjectPtr<UTexture2D> DistrictChart;
    UPROPERTY() TObjectPtr<UTexture2D> MinimapBuildingLod;
    UPROPERTY() TObjectPtr<UTexture2D> WeaponIcons;
    UPROPERTY() TArray<TObjectPtr<UTexture2D>> ResultPostcards;
    std::array<TSharedPtr<runner::Model>,playable::characters.size()> MarkerModels;
    std::array<TSharedPtr<runner::Model>,playable::characters.size()> CharacterModels;
    UPROPERTY() TArray<TObjectPtr<UTexture2D>> CharacterTextures;
    UPROPERTY() TArray<TObjectPtr<UTexture2D>> MarkerTextures;
    bool EnsureCharacter(int Index);
    FString LoadError;
    FString DistrictFolder;
    FVector2D MenuPointer{-1, -1};
    menu::MouseSettings MouseSettings;
    menu::DisplaySettings DisplaySettings;
    FMapwarBindings Bindings;
    FPlayerProfiles Profiles;
    TOptional<FMatchResult> MatchResult;
    void CaptureMatchResult(bool DepartingGuest=false);
    bool CollisionView = false;
    pinmap::Picker Pin;
    pinmap::Picker GuestMap;
    pinmap::Service PinService;
    pinmap::CoverageSurvey PinSurvey;
    UPROPERTY() TMap<FString,FMapwarPinTileTextures> PinTiles;

  private:
    struct FCharacterData {
        TSharedPtr<runner::Model> Body, Hands;
    };
    std::array<TFuture<FCharacterData>,playable::characters.size()> CharacterJobs;
    friend class AMapwarHUD;
    friend class mapbuilder::editor::FMapwarBuilder;
    friend class FCheckStartMenu;
    friend class FMeasureRoomFrames;
    friend class FMeasureSoloFrames;
    friend class FMeasureShotConfirmation;
    friend class FCheckWorldPinPair;
    friend class FRecordCharacterHair;
    friend class FRecordFootsteps;
    friend class FRecordMapwarShots;
    friend class FRunMapwarDistrictBenchmark;
    friend class FMapwarPinProgressTest;
    friend class FReviewPinMap;
    friend class FReviewVisualSettings;
    friend class FMapwarRiverTest;
    friend class FMapwarArmoryCapture;
    friend class FReviewWeaponVariants;
    friend class FMapwarLivePair;
    friend class FMapwarGameplayMotionTest;
    friend class FExerciseRifleScope;
    friend class FExerciseWeaponReticles;
    friend class FExerciseProfileMenu;
    friend class FExerciseEquipmentMenu;
    friend class FCheckNightWorkshop;
    friend class FCheckObservatoryTeams;
    friend class FCheckOsakaExpo;
    friend class FCheckApartment;
    friend class FCheckSabotageFactory;
    friend class FReviewScanMarks;
    friend class FReviewCastMap;
    friend class FCheckFountainGarden;
    friend class FMeasureGardenWater;
    friend class FMapwarBatteryTest;
    friend class FMapwarBatteryPair;
    friend class FMapwarSabotagePair;
    friend class FCheckTeamArenaRoom;
    friend class FReviewPlayStates;
    friend class FExerciseInteractionFeedback;
    friend class FExerciseKillStreakAudio;
    friend class FExerciseFeedbackBankAudio;
    friend class FExerciseNoxVoice;
    friend class FMapwarNoxVoiceRoomTest;
    friend class menufeedback::Tracker;
    friend class FWalkMapwarJumpPad;
    friend class FReviewGameUpdaterUI;
    bool UpdateMenuInput(float X,float Y,bool Click);
    menu::LobbyPanel LobbyPanel=menu::LobbyPanel::None;
    district::Mode PendingMode=district::Mode::FreeForAll;
    district::Mode PreferredMapMode=district::Mode::FreeForAll;
    int PendingKills=10;
    TOptional<district::Point> Departure;
    FString CharacterFile,CharacterNotice;
    bool ProfileOpen=false, NewProfile=false;
    bool EquipmentOpen=false;
    int EquipmentSlot=0;
    district::Loadout PendingEquipment{};
    FString EquipmentNotice;
    bool EquipmentInput(float X,float Y,bool Click);
    uint64 IgnoreProfileKeysUntil=0;
    double NextProfileFlush=0;
    TArray<FProfileEntry> ProfileList;
    TSharedPtr<SEditableTextBox> ProfileEntry;
    TSharedPtr<SWidget> ProfileLayer;
    void ApplyProfile();
    void EditProfileName(bool Create);
    void SaveProfileName();
    void EndProfileEdit();
    bool ProfileInput(float X,float Y,bool Click);
    bool LobbyInput(float X,float Y,bool Click);
    int GuestMapRevision = INDEX_NONE;
    void ReadWorldMapInput(float X,float Y,bool Click);
    TSharedPtr<SPinSearchWidget> PinSearch;
    void UpdatePinSearch(bool Visible);
    void PickSearchResult(double Latitude,double Longitude);
    void CloseGuestMap();
    void ChooseCharacter(int Index);
    bool TriggerHeld = false;
    bool ReadTrigger();
    bool BindingMenuInput(float X,float Y,bool Click);
    bool GraphicsMenuInput(float X,float Y,bool Click);
    int WeaponKey() const;
    TOptional<FString> PendingPinDistrict;
    FString DistrictFingerprint;
    int PreparingRoomRevision = 0;
    UPROPERTY() TObjectPtr<ACameraActor> DistrictCamera;
    UPROPERTY() TObjectPtr<AMapwarRunner> LocalBody;
    UPROPERTY() TObjectPtr<AMapwarRunner> HandMarker;
    UPROPERTY() TObjectPtr<class UMaterialInterface> PulseMaterial;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> TrailMesh;
    UPROPERTY() TArray<TObjectPtr<UProceduralMeshComponent>> BatteryProps;
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> ScannerProp;
    void UpdateBatteryProps();
    UPROPERTY() TArray<TObjectPtr<UProceduralMeshComponent>> HealthProps;
    UPROPERTY() TArray<TObjectPtr<UProceduralMeshComponent>> AmmoProps;
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> PickupPaint;
    void UpdatePickupProps();
    bool ChaseView=true;
    int ScopedLife=INDEX_NONE;
    district::Weapon ZoomWeapon=district::Weapon::Rifle;
    bool WantsWeaponZoom() const;
    bool IsWeaponZoomed() const;
    float WeaponLookScale() const;
    double ScopeOpenedAt=0;
    UPROPERTY() TObjectPtr<UTexture2D> ScopeLens;
    bool IsRifleScoped() const;
    float ScopeFocus() const;
    float LastFlash=-1.f;
    UPROPERTY() TObjectPtr<AActor> DistrictActor;
    UPROPERTY() TObjectPtr<ADistrictSky> DistrictSky;
    struct FIndoorChunk { TWeakObjectPtr<UProceduralMeshComponent> Mesh; district::SurfaceUse Use; };
    TArray<FIndoorChunk> IndoorSections;
    bool IndoorSectionsOpen=false;
    void UpdateIndoorSections();
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> BoundaryMesh;
    FVector2D LastBoundaryPosition = FVector2D::ZeroVector;
    UPROPERTY() TArray<TObjectPtr<class USoundBase>> Effects;
    UPROPERTY() TObjectPtr<class USoundAttenuation> RoomAttenuation;
    int LastShotTake[district::maxPlayers];
    struct FMeleeAudio {
        TOptional<district::Point> Surface;
        gameaudio::Effect Confirmation=gameaudio::Silent;
    };
    FMeleeAudio MeleeAudio[district::maxPlayers];
    int NextShotTake(int Seat);
    void PlayHitConfirmation(int LocalId);
    void PlaySwingAudio(const AMapwarRunner& Avatar,int Seat,const district::Point* Source);
    struct FDelayedSound {
        gameaudio::Cue Cue;
        district::Point Position;
        float Delay;
    };
    TArray<FDelayedSound> DelayedSounds;
    void UpdateShotAudio(float Dt);
    struct FSeatAudio {
        int Shots = -1;
        float Flash = 0;
        int Respawns = -1;
        district::Weapon Weapon = district::Weapon::MachineGun;
    };
    FSeatAudio SeatAudio[district::maxPlayers];
    int AudioRound = -1;
    void PlayEffect(gameaudio::Cue Cue, const district::Point* Source = nullptr);
    void PlayDraw(district::Weapon Weapon, const district::Point* Source = nullptr);
    void UpdateRoomAudio(float Dt);
    battlefeedback::Tracker BattleFeedback;
    gameaudio::KillSequence KillFeedback;
    int KillFeedbackRound=INDEX_NONE,KillFeedbackLife=INDEX_NONE;
    menufeedback::Tracker MenuFeedback;
    weaponfeedback::Tracker WeaponFeedback;
    int FeedbackSoloRound=0;
    void UpdateInteractionFeedback(float Dt,district::Screen Before);
    UPROPERTY() TArray<TObjectPtr<class USoundBase>> NoxVoiceBank;
    UPROPERTY() TMap<int,TObjectPtr<class UAudioComponent>> NoxVoiceComponents;
    UPROPERTY() TObjectPtr<class USoundAttenuation> NoxVoiceAttenuation;
    UPROPERTY() TObjectPtr<class USoundAttenuation> NoxWhisperAttenuation;
    noxvoice::Gate NoxVoiceGate;
    void LoadNoxVoice();
    bool TriggerNoxVoice(noxvoice::Cue Cue,int Seat=-1);
    bool PlayNoxVoice(int Line,int Seat,int Life,const district::Point* Position=nullptr);
    void UpdateNoxVoice(float Dt,district::Screen Before,int Round);
    void StopNoxVoice();
    bool NoxVoiceInput(float X,float Y,bool Click);
    bool NoxVoiceOpen=false;
    int NoxVoiceSelection=0;
    FVector2D NoxVoicePointer{-1,-1};
    int NoxVoiceRound=INDEX_NONE,NoxVoiceLife=-1,NoxVoiceHealth=-1;
    bool NoxVoiceAirborne=false;
    double NoxRespawnAt=-1,NoxVoicePendingUntil=0,NoxVoiceNoticeUntil=0;
    int NoxVoicePending=-1,NoxVoiceNotice=0,NoxVoiceLastLine=-1;
    int NoxVoicePendingRequest=0;
    int NoxReloadLife=-1,NoxReloadWeapon=-1;
    double NoxReloadUntil=0;
    std::array<int,district::maxPlayers> NoxVoicePlayingLine{};
    struct FVoiceObserver {bool initialized=false;int life=0;district::Point position{};};
    std::array<FVoiceObserver,district::maxPlayers> NoxVoiceObservers{};
#if WITH_DEV_AUTOMATION_TESTS
    TArray<gameaudio::Effect> PlayedFeedback;
    TArray<float> PlayedFeedbackPitch;
    struct FPlayedNoxVoice {int line,seat;double at;};
    TArray<FPlayedNoxVoice> PlayedNoxVoice;
#endif
    bool BuildScene();
    bool InstallDistrict(const FString& Folder,bool BuilderStage=false);
    TSharedPtr<mapbuilder::editor::FMapwarBuilder> Builder;
    void PublishDistrictSelection();
    void OpenPin();
    void BeginPinDistrict(double Lat,double Lon,const pinmap::SavedMap* Saved=nullptr,bool GenerateFresh=false);
    bool FinishPinDistrict();
    void UpdatePin(const pinmap::Input& Input);
    void StartPinRound();
    void BeginRoomDistrict(bool GenerateFresh);
    void SyncRoomDistrict();
    void RetryRoomDistrict();
    void ResetRoomPin();
    void SwitchInput();
    bool IsLookingBack() const;
    void UpdateCamera();
    void UpdateBoundary();
    void DrawCollisionView(bool ShowBody);
    void UpdateTrails(AMapwarRunner* LocalWeapon);
    bool OnlineInput(float Dt, bool Click, float MX, float MY, bool SettingsInput);
    void UpdatePlayers(float Dt);
    UPROPERTY() TMap<int32, TObjectPtr<AMapwarRunner>> Avatars;
    FVector SmoothedFeet = FVector::ZeroVector;
    FVector RoomCorrection = FVector::ZeroVector;
    float LastEast = 0, LastNorth = 0;
    enum class EFrameRole : uint8 { Solo, Host, Guest };
    struct FFrameHitch {
        double AtSeconds = 0, PeakSeconds = 0, EndSeconds = 0;
        float FrameMs = 0, DtMs = 0, TickMs = 0, OnlineMs = 0, PumpMs = 0, PlayersMs = 0, HudMs = 0;
        float EngineGameMs = 0, RenderMs = 0, RhiMs = 0, SwapMs = 0;
        float GpuMs = 0;
        uint64 Frame = 0;
        int32 SectorX = 0, SectorY = 0, Frames = 0;
        bool Foreground = true;
    };
    struct FFrameWindow {
        double StartedAt = 0;
        int32 Round = 0, Mode = 0, Map = 0, PlayersMax = 0;
        EFrameRole Role = EFrameRole::Solo;
        uint32 Frames = 0, Over33 = 0, Over50 = 0, Over100 = 0, BackgroundFrames = 0;
        uint32 TotalHitchBursts = 0, DroppedHitchDetails = 0;
        double SumFrameMs = 0;
        double SumGpuMs = 0;
        uint32 GpuSamples = 0;
        float MaxFrameMs = 0, MaxDtMs = 0, MaxTickMs = 0, MaxOnlineMs = 0, MaxPumpMs = 0, MaxPlayersMs = 0, MaxHudMs = 0;
        float MaxEngineGameMs = 0, MaxRenderMs = 0, MaxRhiMs = 0, MaxSwapMs = 0;
        std::array<uint32,257> Histogram{}; // One millisecond buckets; the last holds 256 ms and above.
        std::array<FFrameHitch,4> Hitches{};
        FFrameHitch ActiveHitch;
        int32 HitchBursts = 0;
    };
    struct FFrameTelemetry {
        double PreviousStartAt = 0, SessionStartAt = 0;
        FDateTime SessionStartUtc;
        uint64 PreviousFrame = 0;
        int32 PreviousRound = 0, PreviousMode = 0, PreviousMap = 0, PreviousPlayers = 0;
        int32 PreviousSectorX = 0, PreviousSectorY = 0;
        EFrameRole PreviousRole = EFrameRole::Solo;
        bool PreviousActive = false, PreviousForeground = true;
        float LastDtMs = 0, LastTickMs = 0, LastOnlineMs = 0, LastPumpMs = 0, LastPlayersMs = 0, LastHudMs = 0;
        FFrameWindow Window;
    } FrameTelemetry;
    void ObserveFrameStart(double Now);
    void FinishHitchBurst();
    void FlushFrameTelemetry(double Now, bool Synchronous = false);
};

UCLASS()
class AMapwarHUD : public AHUD {
    GENERATED_BODY()
  public:
    virtual void DrawHUD() override;
    void DrawRifleScope(UTexture2D* Lens,float Focus,bool Ready);
    void DrawDamageFeedback(const district::Round& Game,int localId,float viewYaw,bool scoped);
    void DrawCollisionLegend(const AMapwarController& PC,const menu::Canvas& UI,float Scale,float X,float Y);
    void DrawBattleOverlay(AMapwarController* PC,const menu::Canvas& UI);
    void DrawNoxVoice(AMapwarController* PC,const menu::Canvas& UI);
    void DrawBattleAwards(const district::Round& Game,int Local,UFont* Font);
    void DrawKillHeadshotMark(float X,float Y);
    void DrawRoom(AMapwarController* PC, float Scale, float X, float Y, const menu::Canvas& UI);
    void DrawProfile(const AMapwarController& PC,const menu::Canvas& UI);
    void DrawEquipment(const AMapwarController& PC,const menu::Canvas& UI);
    static void DrawMatchResult(const FMatchResult& Result,const menu::Canvas& UI);
  private:
    friend class FExerciseWeaponReticles;
    friend class FReviewScanMarks;
    void DrawGameHUD(AMapwarController* PC);
    void DrawPlayerMarkers(AMapwarController* PC,float Scale);
    // Sabotage antenna: floating item badge, the claim's closing diamonds and periodic enemy marks.
    void DrawScanMarks(AMapwarController* PC,float Scale);
    double ScanStartedAt=-1;
    float ScanSince=-1;
    double FrameSampleStart=0;
    int FramesInSample=0;
    FString FrameRateText;
    void DrawWeaponReticle(const district::Round& Game);
    district::Weapon ReticleWeapon=district::Weapon::Spade;
    int ReticleLife=INDEX_NONE;
    FVector2D ReticlePosition=FVector2D::ZeroVector;
    float ReticleTime=-1, ReticleSpeed=0, Spread=0, GatlingHeat=0, GatlingAngle=0;
};
