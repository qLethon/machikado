#include "BuilderController.h"
#include "BuilderFeedback.h"
#include "MapBuilder.h"
#include "MapwarRunner.h"
#include "MenuUI.h"
#include "PlayableCharacters.h"
#include "VisualUI.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "CanvasItem.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/Canvas.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "ImageUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Sound/SoundBase.h"

IMPLEMENT_PRIMARY_GAME_MODULE(FDefaultGameModuleImpl,BuilderEditor,"MapwarBuilder");
// The shared character renderer uses this profiling label. No room code is linked.
CSV_DEFINE_CATEGORY(MapwarRoom,false);

namespace {
FString data(const TCHAR* file) { return FPaths::ProjectContentDir()/TEXT("District")/file; }
FVector world(district::Point p) { return {100.*p.x,-100.*p.y,100.*p.z}; }
float scaleFor(float w,float h) { return FMath::Min(w/1280.f,h/720.f); }
FLinearColor color(menu::Ink ink) {
    using menu::Ink;
    switch (ink) {
    case Ink::Background: return {.014f,.027f,.033f,1};
    case Ink::Panel: return {.033f,.070f,.082f,1};
    case Ink::Mint: return {.30f,.95f,.72f,1};
    case Ink::Seafoam: return {.20f,.65f,.44f,1};
    case Ink::Orange: return {1.f,.42f,.16f,1};
    case Ink::Glass: return {.02f,.035f,.043f,.85f};
    case Ink::Grid: case Ink::Rule: return {.12f,.22f,.24f,1};
    case Ink::Muted: return {.42f,.54f,.56f,1};
    case Ink::RedTeam: return {1.f,.20f,.28f,1};
    case Ink::BlueTeam: return {.2f,.60f,1.f,1};
    default: return {.87f,.92f,.91f,1};
    }
}
}

ABuilderMode::ABuilderMode() {
    PlayerControllerClass=ABuilderController::StaticClass();
    HUDClass=ABuilderHUD::StaticClass();
    DefaultPawnClass=nullptr;
}
ABuilderController::ABuilderController() { bAutoManageActiveCameraTarget=false; }

bool ABuilderController::LoadCharacter() {
    const FString local=FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
    FString active,selected;
    if (!local.IsEmpty()) {
        const FString config=local/TEXT("Mapwar"), profiles=config/TEXT("Profiles");
        FFileHelper::LoadFileToString(active,*(profiles/TEXT("Active.txt")));
        active.TrimStartAndEndInline();
        const bool profileId=!active.IsEmpty() && active.Len()<=64 &&
            std::all_of(*active,*active+active.Len(),[](TCHAR c){return FChar::IsAlnum(c) || c=='-' || c=='_';});
        const FString dir=profileId ? profiles/active : config;
        FFileHelper::LoadFileToString(selected,*(dir/TEXT("Character.txt")));
        selected.TrimStartAndEndInline();
        Bindings.Load(dir/TEXT("KeyBindings.ini"));
        if (GConfig && FPaths::FileExists(dir/TEXT("settings.ini"))) {
            FConfigFile settings;
            settings.Read(dir/TEXT("settings.ini"));
            int32 sensitivity=100;
            if (settings.GetInt(TEXT("Input"),TEXT("MouseSensitivityPercent"),sensitivity) && sensitivity>=25 && sensitivity<=300)
                LookScale*=sensitivity/100.f;
        }
    }
    for (int i=0;i<int(playable::characters.size());++i)
        if (selected==UTF8_TO_TCHAR(playable::characters[i].id)) SelectedCharacter=i;
    const auto& actor=playable::characters[SelectedCharacter];
    const FString id=UTF8_TO_TCHAR(actor.id), folder=data(TEXT("FPS"));
    TArray<uint8> bytes;
    auto model=MakeShared<runner::Model>();
    if (!FFileHelper::LoadFileToArray(bytes,*(folder/UTF8_TO_TCHAR(actor.model))) ||
        !model->load(bytes.GetData(),bytes.Num()) || !model->fitStandingHeight(district::standingHeight) ||
        !FFileHelper::LoadFileToArray(bytes,*(folder/(TEXT("motion-")+id+TEXT(".bin")))) ||
        !model->animations.load(bytes.GetData(),bytes.Num())) return false;
    if (!local.IsEmpty() && FFileHelper::LoadFileToArray(bytes,*(local/TEXT("Mapwar/MotionStudio")/(id+TEXT(".mws")))))
        model->animations.applySelection(bytes.GetData(),bytes.Num());
    for (auto& bone:model->bones) bone.animationIndex=model->animations.index(bone.name);
    auto* texture=FImageUtils::ImportBufferAsTexture2D(TArrayView64<const uint8>(model->texture.data(),model->texture.size()));
    if (!texture) return false;
    LocalBody=GetWorld()->SpawnActor<AMapwarRunner>();
    auto* flash=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_PulseFlash.M_PulseFlash"));
    LocalBody->SetModel(model,texture,flash,SelectedCharacter!=0);
    LocalBody->SetActorHiddenInGame(true);
    return true;
}

void ABuilderController::BeginPlay() {
    Super::BeginPlay();
    if (!IsLocalController()) return;
    DistrictCamera=GetWorld()->SpawnActor<ACameraActor>();
    DistrictCamera->GetCameraComponent()->SetFieldOfView(90.f);
    auto& post=DistrictCamera->GetCameraComponent()->PostProcessSettings;
    post.bOverride_AutoExposureMinBrightness=post.bOverride_AutoExposureMaxBrightness=true;
    post.AutoExposureMinBrightness=11.5f; post.AutoExposureMaxBrightness=13.5f;
    SetViewTarget(DistrictCamera);
    RoomFont=NewObject<UFont>(this);
    RoomFont->FontCacheType=EFontCacheType::Runtime;
    RoomFont->LegacyFontSize=16;
    auto& font=RoomFont->GetMutableInternalCompositeFont();
    font.DefaultTypeface.Fonts.Emplace(FName(TEXT("Regular")),FPaths::ConvertRelativePathToFull(data(TEXT("room-font.ttf"))),
        EFontHinting::Default,EFontLoadingPolicy::LazyLoad);
    font.FallbackTypeface.Typeface.Fonts.Emplace(FName(TEXT("Regular")),FPaths::EngineContentDir()/TEXT("Slate/Fonts/DroidSansFallback.ttf"),
        EFontHinting::Default,EFontLoadingPolicy::LazyLoad);
    WeaponIcons=FImageUtils::ImportFileAsTexture2D(data(TEXT("weapon-icons.png")));
    if (!LoadCharacter()) LoadError=TEXT("試走キャラクターの素材を読み込めません。");
    auto* light=GetWorld()->SpawnActor<ADirectionalLight>(FVector::ZeroVector,FRotator(-50,-25,0));
    light->GetLightComponent()->SetIntensity(10000.f);
    Builder=MakeShared<mapbuilder::editor::FMapwarBuilder>();
    Builder->Open(*this);
    SwitchInput();
}

void ABuilderController::EndPlay(EEndPlayReason::Type reason) {
    if (Builder) { Builder->Close(*this); Builder.Reset(); }
    Super::EndPlay(reason);
}
void ABuilderController::SwitchInput() {
    bShowMouseCursor=!Builder || Builder->ShowsCursor();
    if (bShowMouseCursor) {
        FInputModeGameAndUI mode;
        mode.SetHideCursorDuringCapture(false);
        mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
        SetInputMode(mode);
    } else {
        FInputModeGameOnly mode;
        mode.SetConsumeCaptureMouseDown(false);
        SetInputMode(mode);
    }
}
void ABuilderController::PlayerTick(float dt) {
    Super::PlayerTick(dt);
    if (!Builder || Closing) return;
    int32 w=0,h=0;
    GetViewportSize(w,h);
    const float s=scaleFor(w,h);
    if (s<=0) return;
    float x=-1,y=-1;
    if (GetMousePosition(x,y)) { x=(x-(w-1280*s)/2)/s; y=(y-(h-720*s)/2)/s; }
    MenuPointer={x,y};
    Builder->Tick(*this,dt,x,y,WasInputKeyJustPressed(EKeys::LeftMouseButton));
    if (Builder->IsClosed()) {
        Closing=true;
        UKismetSystemLibrary::QuitGame(this,this,EQuitPreference::Quit,false);
    }
}
void ABuilderController::UpdateWalkWeapon() {
    static_assert(int(EPlayAction::Weapon7)-int(EPlayAction::Weapon1)+1==district::weapons.size());
    int slot=INDEX_NONE;
    for (int i=0;i<int(district::weapons.size());++i)
        if (Bindings.Pressed(*this,FMapwarBindings::Weapon(i))) { slot=i; break; }
    if (slot==INDEX_NONE && Game.previousWeapon && Bindings.Pressed(*this,EPlayAction::PreviousWeapon))
        slot=int(*Game.previousWeapon);
    if (slot==INDEX_NONE) return;
    const auto before=Game.weapon;
    Game.equip(static_cast<district::Weapon>(slot));
    if (Game.weapon!=before) PlayPreviewSound(gameaudio::draw(Game.weapon),1.f);
}
void ABuilderController::StopWalkCombat() {
    WalkTrigger=WalkHeavy=false;
    WalkFlash=0.f;
    Game.setGatlingTrigger(false);
    Game.trails.clear(); Game.projectiles.clear(); Game.blasts.clear(); Game.rocketSmoke.clear();
    if (LocalBody) LocalBody->SetFlash(0.f);
}
void ABuilderController::UpdateWalk(float dt,bool acceptCombatInput) {
    using Action=EPlayAction;
    using gameaudio::Effect;
    if (acceptCombatInput) UpdateWalkWeapon();
    const bool pressFire=acceptCombatInput && Bindings.Pressed(*this,Action::Fire);
    WalkTrigger=pressFire || (acceptCombatInput && WalkTrigger && Bindings.Down(*this,Action::Fire));
    WalkHeavy=acceptCombatInput && Game.weapon==district::Weapon::Spade &&
        (Bindings.Pressed(*this,Action::Zoom) || Bindings.Down(*this,Action::Zoom));
    const bool padJump=Game.airborne && (Game.padMotion.vx!=0.f || Game.padMotion.vy!=0.f);
    const int life=Game.respawns;
    const auto weapon=Game.weapon;
    auto& ammo=Game.ammo[int(weapon)];
    const bool reloading=ammo.reloading>0.f, hot=Game.gatling.overheated;
    const bool spinning=Game.spinning;
    WalkFlash=FMath::Max(0.f,WalkFlash-dt);
    Game.setGatlingTrigger(WalkTrigger);
    Game.update(dt,Bindings.Down(*this,Action::Forward)-Bindings.Down(*this,Action::Back),
        Bindings.Down(*this,Action::Right)-Bindings.Down(*this,Action::Left),
        Bindings.Down(*this,Action::Sprint),Bindings.Pressed(*this,Action::Jump),Bindings.Down(*this,Action::Crouch));
    for (auto& blast:Game.blasts) if (blast.audioPending) {
        PlayPreviewSound(blast.weapon==district::Weapon::Bazooka ? Effect::RocketBlast : Effect::GrenadeBlast,.8f);
        blast.audioPending=false;
    }
    if (Game.screen!=district::Screen::Play || Game.respawns!=life) return;
    if (!padJump && Game.airborne && (Game.padMotion.vx!=0.f || Game.padMotion.vy!=0.f))
        PlayPreviewSound(Effect::JumpPad,.8f);
    if (reloading && ammo.reloading<=0.f) PlayPreviewSound(Effect::ReloadReady,.7f);
    if (acceptCombatInput && Bindings.Pressed(*this,Action::Reload)) {
        const bool wasReloading=ammo.reloading>0.f;
        Game.reload(weapon);
        if (!wasReloading && ammo.reloading>0.f) PlayPreviewSound(Effect::ReloadStart,.7f);
    }
    if (!hot && Game.gatling.overheated) PlayPreviewSound(Effect::Overheat,.75f);
    if (!spinning && Game.spinning) PlayPreviewSound(Effect::SpinUp,.65f);
    if (pressFire && weapon!=district::Weapon::Spade && ammo.loaded==0 && ammo.reloading<=0.f)
        PlayPreviewSound(Effect::EmptyTrigger,.65f);
    if (WalkTrigger || WalkHeavy) {
        const int before=Game.shots;
        Game.shoot(WalkHeavy);
        if (Game.shots!=before && weapon!=district::Weapon::Spade) {
            WalkFlash=.095f;
            PlayPreviewSound(gameaudio::shot(weapon,before%gameaudio::takesPerWeapon),.85f);
        }
    }
}
void ABuilderController::UpdateCamera(float dt) {
    const auto direction=Game.aim();
    const auto follow=district::chaseEye(Game,Game.yaw,direction);
    const auto eye=world(follow), target=world(district::along(Game.player,direction,25.f));
    DistrictCamera->SetActorLocationAndRotation(eye,(target-eye).Rotation());
    if (!LocalBody) return;
    LocalBody->SetActorHiddenInGame(FVector::DistSquared(eye,world(Game.player))<=42.f*42.f);
    LocalBody->SetLoadout(Game.loadout);
    LocalBody->SetSpawnProtection(Game.protection);
    motion::Input state;
    state.weapon=Game.weapon;
    state.sprint=Bindings.Down(*this,EPlayAction::Sprint);
    state.pitch=Game.pitch; state.vertical=Game.verticalSpeed;
    state.secondJump=Game.usedAirJump; state.spinning=Game.spinning;
    state.health=Game.health; state.life=Game.respawns;
    state.trigger=WalkTrigger || WalkHeavy; state.heavySwing=WalkHeavy; state.shots=Game.shots;
    const FVector feet=world(Game.player)-FVector(0,0,100.f*district::eyeHeight(Game.crouch));
    const auto cue=LocalBody->PoseAt(feet,-FMath::RadiansToDegrees(Game.yaw),Game.crouch,Game.airborne,dt,&state);
    PlayPreviewSound(cue.effect,cue.gain,cue.pitch);
    LocalBody->SetFlash(WalkFlash);
    const auto& animation=LocalBody->Animation();
    if (animation.swingSound) PlayPreviewSound(gameaudio::swing(animation.heavySound,Game.shots%gameaudio::takesPerWeapon),.85f);
    const auto muzzle=LocalBody->MuzzleWorld();
    const district::Point point{float(muzzle.X*.01),float(-muzzle.Y*.01),float(muzzle.Z*.01)};
    for (auto& trail:Game.trails) if (trail.muzzleOwner==0) trail.bindMuzzle(point);
}
void ABuilderController::PlayPreviewSound(gameaudio::Effect effect,float gain,float pitch) {
    if (effect<0 || effect>=gameaudio::Silent) return;
    const auto asset=gameaudio::assetName(effect);
    const FString name=UTF8_TO_TCHAR(asset.c_str());
    auto* sound=LoadObject<USoundBase>(nullptr,*FString::Printf(TEXT("/Game/Generated/%s.%s"),*name,*name));
    if (sound) UGameplayStatics::PlaySound2D(this,sound,gain,pitch);
}
void ABuilderController::Report(int event) {
    Notice=event;
    NoticeUntil=FPlatformTime::Seconds()+1.25;
}
void ABuilderHUD::DrawHUD() {
    Super::DrawHUD();
    const auto* pc=Cast<ABuilderController>(PlayerOwner);
    if (!Canvas || !pc || !pc->Builder) return;
    const float w=Canvas->SizeX,h=Canvas->SizeY,s=scaleFor(w,h);
    if (s<=0) return;
    const float x=(w-1280*s)/2,y=(h-720*s)/2;
    const bool noText=FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"));
    menu::Canvas ui{
        [&](menu::Rect r,menu::Ink ink){ DrawRect(color(ink),x+r.x*s,y+r.y*s,r.w*s,r.h*s); },
        [&](float l,float t,float size,const char* str,menu::Ink ink) {
            if (noText || !pc->RoomFont) return;
            auto info=pc->RoomFont->GetLegacySlateFontInfo();
            info.Size=FMath::Max(1.f,size*s*.75f);
            FCanvasTextItem item(FVector2D(x+l*s,y+t*s),FText::FromString(UTF8_TO_TCHAR(str)),info,color(ink));
            Canvas->DrawItem(item);
        },float(pc->MenuPointer.X),float(pc->MenuPointer.Y)
    };
    ui.icon=[&](menu::Rect r,int slot,menu::Ink ink){
        if (pc->WeaponIcons) DrawTexture(pc->WeaponIcons,x+r.x*s,y+r.y*s,r.w*s,r.h*s,
            slot/8.f,0,1.f/8.f,1,color(ink),BLEND_Translucent);
    };
    ui.glyph=[&](menu::Rect r,menu::Glyph glyph,menu::Ink ink){visualui::glyph(Canvas,r,glyph,color(ink),s,x,y);};
    ui.seconds=FPlatformTime::Seconds();
    pc->Builder->Draw(*this,*pc,ui,s,x,y);
    if (!pc->LoadError.IsEmpty()) {
        ui.box({370,650,550,34},menu::Ink::Background);
        ui.symbol({374,654,26,26},menu::Glyph::Warning,menu::Ink::Orange);
        ui.text(407,656,16,TCHAR_TO_UTF8(*pc->LoadError),menu::Ink::Paper);
    } else if (ui.seconds<pc->NoticeUntil) {
        using Event=menufeedback::Event;
        const auto event=Event(pc->Notice);
        if (event==Event::Saved || event==Event::Applied || event==Event::Rejected) {
            const auto ink=event==Event::Rejected ? menu::Ink::Orange : menu::Ink::Mint;
            const auto glyph=event==Event::Rejected ? menu::Glyph::Warning : menu::Glyph::Check;
            ui.box({462,695,355,25},menu::Ink::Background);
            ui.symbol({470,698,19,19},glyph,ink);
            ui.text(497,699,15,event==Event::Saved ? "ファイルを書き込みました" :
                event==Event::Applied ? "反映しました" : "操作を完了できません",menu::Ink::Paper);
        }
    }
}
