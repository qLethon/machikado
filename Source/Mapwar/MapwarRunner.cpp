#include "MapwarRunner.h"
#include "MapwarBodyMesh.h"
#include "CharacterVertices.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "District.h"
#include "ToyArmory.h"
#include "Engine/World.h"
#include "Components/MaterialBillboardComponent.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "SceneInterface.h"

CSV_DECLARE_CATEGORY_EXTERN(MapwarRoom);

namespace {
FVector Direction(runner::Vec V) { return FVector(V.z,-V.x,V.y); }
FQuat Orientation(const runner::Facing& facing) {
    return FRotationMatrix::MakeFromXZ(Direction(facing.forward),Direction(facing.up)).ToQuat();
}
float ThumbAngle(const motion::Rotation& q) {
    return 2.f*FMath::Acos(FMath::Clamp(FMath::Abs(q.w),0.f,1.f));
}
}
AMapwarRunner::AMapwarRunner() {
    Mesh=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("CharacterMesh"));
    SetRootComponent(Mesh);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Body=CreateDefaultSubobject<UMapwarBodyComponent>(TEXT("SkinnedBody"));
    Body->SetupAttachment(Mesh);
    Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Body->PrimaryComponentTick.bStartWithTickEnabled=false;
    Body->SetComponentTickEnabled(false);
    Body->bComponentUseFixedSkelBounds=true;
    SupportHand=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("SpadeSupportHand"));
    SupportHand->SetupAttachment(Mesh);
    SupportHand->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SupportHand->SetVisibility(false);
    Attachment=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("ToyAttachment"));
    Attachment->SetupAttachment(Mesh);
    Attachment->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Rotor=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("ToyRotor"));
    Rotor->SetupAttachment(Attachment);
    Rotor->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Badge=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("PlayerMarker"));
    Badge->SetupAttachment(Mesh);
    Badge->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Badge->SetCastShadow(false);
    Flash=CreateDefaultSubobject<UMaterialBillboardComponent>(TEXT("MuzzleFlash"));
    Flash->SetupAttachment(Mesh);
    Flash->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Flash->SetVisibility(false);
}
void AMapwarRunner::SetModel(TSharedPtr<const runner::Model> Asset,UTexture2D* Texture,UMaterialInterface* PulseMaterial,bool PlainHands) {
    if (Geometry==Asset) return;
    const bool firstModel=!Geometry.IsValid();
    Geometry=Asset;
    ViewHands=Asset->bones.size()>1 && Asset->bones[1].name=="ViewSpade";
    SupportHand->ClearAllMeshSections();SupportHand->SetVisibility(false);
    SupportThumb=Asset->animations.index("Thumb1L");
    ClosedThumbAngle=0;SpadeSupport=0;
    if (SupportThumb>=0 && Asset->animations.clips.count("Spade_Windup")) {
        const auto& windup=Asset->animations.clips.at("Spade_Windup");
        motion::Frame closed;
        Asset->animations.sample(windup,windup.duration,closed);
        ClosedThumbAngle=ThumbAngle(closed.joints[SupportThumb]);
    }
    Playback.reset();
    Steps={};
    TrackingHip=false;CameraBob=0;
    Authored=false;
    GripDelta=FTransform::Identity;
    ReadyGrips.Reset(); ReadyForearms.Reset(); ViewSleeves.Reset();
    ForearmDelta={FQuat::Identity,FQuat::Identity};
    for (int i=0;!Asset->animations.clips.empty() && i<int(district::weapons.size());++i) {
        const auto& clip=Asset->animations.clips.at(std::string(motion::weaponName(static_cast<district::Weapon>(i)))+"_Ready");
        motion::Frame frame;
        Asset->animations.sample(clip,0,frame);
        runner::Vec grip;
        runner::Facing facing;
        std::array<runner::Facing,2> arms;
        runner::poseForRender(*Asset,{},nullptr,&grip,&frame,&facing,nullptr,&arms);
        const FQuat mount=Orientation(facing);
        ReadyGrips.Emplace(mount,Direction(grip)*100.);
        std::array<FQuat,2> rest{mount.Inverse()*Orientation(arms[0]),mount.Inverse()*Orientation(arms[1])};
        if (i==int(district::Weapon::Spade)) {
            // The separate supporting hand mesh was captured at the top of the windup.
            const auto& raised=Asset->animations.clips.at("Spade_Windup");
            Asset->animations.sample(raised,raised.duration,frame);
            runner::poseForRender(*Asset,{},nullptr,&grip,&frame,&facing,nullptr,&arms);
            rest[0]=Orientation(facing).Inverse()*Orientation(arms[0]);
        }
        ReadyForearms.Add(rest);
    }
    Hair={};
    Motion.hair={};
    Positioned=false;
    Mesh->ClearAllMeshSections();
    Positions.Reset(); Normals.Reset();
    ShowingDrape=false;
    ResetBodyHistory=true;
    PreviousPositions.Empty();
    PoseFrame=MAX_uint64;
    TArray<FVector2D> UV;
    TArray<int32> Indices;
    auto* base=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_CharacterPortrait.M_CharacterPortrait"));
    auto* Material=UMaterialInstanceDynamic::Create(base,this);
    Material->SetTextureParameterValue(TEXT("Surface"),Texture);
    if (Asset->studioLighting.empty()) Material->SetScalarParameterValue(TEXT("Roughness"),.72f);
    Mesh->SetMaterial(0,Material);
    if (!ViewHands) {
        auto* skinBase=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_CharacterPortraitSkinned.M_CharacterPortraitSkinned"));
        auto* rig=UMapwarBodyMesh::Get(*Asset,PlainHands,skinBase);
        Body->SetSkinnedAssetAndUpdate(rig);
        auto* skinMaterial=UMaterialInstanceDynamic::Create(skinBase,this);
        skinMaterial->CopyInterpParameters(Material);
        Body->SetMaterial(0,skinMaterial);
        if (!rig->SkirtTriangles.IsEmpty()) {
            Body->SetMaterial(1,skinMaterial);
            Body->ShowMaterialSection(1,1,true,0);
            TArray<FLinearColor> colors;
            for (int index:Asset->skirtVertices) {
                const auto& v=Asset->vertices[index];
                Positions.Add(Direction(v.position)*100.);
                Normals.Add(Direction(v.normal));
                UV.Emplace(v.uv[0],v.uv[1]);
                FLinearColor light=FLinearColor::Black;
                if (!Asset->studioLighting.empty()) {
                    const auto& c=Asset->studioLighting[index];
                    light=FLinearColor(c[0],c[1],c[2]);
                }
                colors.Add(light);
            }
            Mesh->CreateMeshSection_LinearColor(0,Positions,rig->SkirtTriangles,Normals,UV,colors,{},false);
            Mesh->SetMeshSectionVisible(0,false);
        }
    }
    if (ViewHands) {
        Body->SetSkinnedAssetAndUpdate(nullptr);
        for (const auto& v:Asset->vertices) {
            Positions.Add(Direction(v.position)*100.);
            Normals.Add(Direction(v.normal));
            UV.Emplace(v.uv[0],v.uv[1]);
        }
        Indices.Append(Asset->indices.data(),int(Asset->indices.size()));
        // Each rigid view grip uses only its own vertices. Switching toys only
        // toggles visibility, so firing or walking never rebuilds the fingers.
        TArray<int32> remap;
        remap.SetNumUninitialized(Positions.Num());
        for (int32 slot=0;slot<int32(Asset->bones.size())-1;++slot) {
            TArray<FVector> points,normals;
            TArray<FVector2D> tex;
            TArray<int32> faces;
            for (int32 i=0;i<Positions.Num();++i) {
                if (Asset->vertices[i].joints[0]!=unsigned(slot+1)) continue;
                remap[i]=points.Add(Positions[i]);normals.Add(Normals[i]);tex.Add(UV[i]);
            }
            for (int32 i:Indices)
                if (Asset->vertices[i].joints[0]==unsigned(slot+1)) faces.Add(remap[i]);
            TArray<FLinearColor> viewLighting;
            viewLighting.Init(FLinearColor::Black,points.Num());
            const bool support=Asset->bones[slot+1].name=="ViewSpadeSupport";
            auto* component=support ? SupportHand.Get() : Mesh.Get();
            const int section=support ? 0 : slot;
            component->CreateMeshSection_LinearColor(section,points,faces,normals,tex,viewLighting,{},false);
            component->SetMaterial(section,Material);
            component->SetMeshSectionVisible(section,support || slot==Equipped);
            auto& sleeve=ViewSleeves.AddDefaulted_GetRef();
            sleeve.Bind(points,normals,support || slot==int(district::Weapon::Spade),support);
            for (int32 i=0;i<int32(Asset->viewArm.size());++i) {
                const auto& arm=Asset->viewArm[i];
                if (Asset->vertices[i].joints[0]!=unsigned(slot+1) || FMath::Abs(arm[3])<.001f) continue;
                sleeve.Forearm.Add({remap[i],arm[3]>0 ? 0 : 1,Direction({arm[0],arm[1],arm[2]})*100.,FMath::Abs(arm[3])});
            }
        }
    }
    if (firstModel) {
        auto* enamel=toyarmory::paint(this);
        Attachment->SetMaterial(0,enamel);
        Rotor->SetMaterial(0,enamel);
    }
    if (PulseMaterial && !FlashMaterial) {
        FlashMaterial=UMaterialInstanceDynamic::Create(PulseMaterial,this);
        const float Radius=district::PulseBurst::maxDiameter*50.f;
        Flash->AddElement(FlashMaterial,nullptr,false,Radius,Radius,nullptr);
    }
    SetPose(Motion);
    if (Equipped>=0) {
        const auto prior=static_cast<district::Weapon>(Equipped);
        Equipped=-1;
        SetWeapon(prior);
    }
}
void AMapwarRunner::SetFirstPerson() {
    Mesh->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);
    SupportHand->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);
    Attachment->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);
    Rotor->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);
    Flash->SetFirstPersonPrimitiveType(EFirstPersonPrimitiveType::FirstPerson);
}
void AMapwarRunner::SetSpawnProtection(float Remaining) {
    const float age=FMath::Max(0.f,district::spawnProtectionSeconds-Remaining);
    const bool lit=Remaining>0 && FMath::Fmod(age,.5f)<.25f;
    if (lit==ProtectionLit) return;
    ProtectionLit=lit;
    Mesh->SetCustomPrimitiveDataFloat(0,lit ? 1.f : 0.f);
    Body->SetCustomPrimitiveDataFloat(0,lit ? 1.f : 0.f);
    if (ViewHands) SupportHand->SetCustomPrimitiveDataFloat(0,lit ? 1.f : 0.f);
}
void AMapwarRunner::SetFlash(float Remaining) {
    if (!Authored && Equipped==int(district::Weapon::Gatling) && Remaining>0 && !IsHidden()) {
        RotorAngle=FMath::Fmod(RotorAngle+1050.f*GetWorld()->GetDeltaSeconds(),360.f);
        Rotor->SetRelativeRotation(FRotator(0,0,RotorAngle));
    }
    if (!FlashMaterial) return;
    if (Equipped==int(district::Weapon::Spade)) {
        if (!Authored) Attachment->SetRelativeRotation(FRotator(0.f,-22.f*FMath::Sin(PI*FMath::Clamp(Remaining/district::pulseDuration,0.f,1.f)),0.f));
        Flash->SetVisibility(false);
        return;
    }
    Flash->SetVisibility(Armed && Remaining>0);
    if (Remaining<=0) return;
    const auto Burst=district::pulseBurst(Remaining);
    Flash->SetRelativeLocation(Muzzle);
    FlashMaterial->SetScalarParameterValue(TEXT("UVScale"),Burst.maxDiameter/Burst.diameter);
    FlashMaterial->SetScalarParameterValue(TEXT("Brightness"),18000.f*Burst.opacity);
}
void AMapwarRunner::SetLoadout(const district::Loadout& Selection) {
    if (Loadout==Selection) return;
    Loadout=Selection;
    // The animation may still be holstering the previous slot when a selection arrives.
    if (Equipped>=0) SetWeapon(static_cast<district::Weapon>(Equipped));
}
void AMapwarRunner::SetWeapon(district::Weapon EquippedWeapon) {
    const int slot=int(EquippedWeapon);
    if (slot<0 || slot>=int(Loadout.size())) return;
    const auto selected=Loadout[slot];
    const auto variant=district::weaponVariantAvailable(EquippedWeapon,selected) ? selected : district::WeaponVariant::Starter;
    if (Equipped==slot && EquippedVariant==variant) return;
    if (Equipped!=slot) {
        SupportHand->SetVisibility(false);
        if (ViewHands)
            for (int i=0;i<int(Loadout.size());++i) Mesh->SetMeshSectionVisible(i,i==slot);
        Attachment->SetRelativeRotation(FRotator::ZeroRotator);
    }
    Equipped=slot;
    EquippedVariant=variant;
    const auto& prop=toyarmory::get(EquippedWeapon,variant);
    prop.body.apply(Attachment);
    prop.rotor.apply(Rotor);
    TipOffset=prop.tip;
    Muzzle=Attachment->GetRelativeTransform().TransformPosition(TipOffset);
}
void AMapwarRunner::SetBadge(FLinearColor Color) {
    const TArray<FVector> P{{0,0,7},{6,0,0},{0,6,0},{-6,0,0},{0,-6,0},{0,0,-7}};
    const TArray<int32> I{0,2,1,0,3,2,0,4,3,0,1,4,5,1,2,5,2,3,5,3,4,5,4,1};
    Badge->CreateMeshSection_LinearColor(0,P,I,{}, {}, {}, {},false);
    auto* Base=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_District.M_District"));
    auto* Mat=UMaterialInstanceDynamic::Create(Base,this);
    Mat->SetVectorParameterValue(TEXT("Tint"),Color);
    Mat->SetScalarParameterValue(TEXT("DiffuseFill"),2000.f);
    Badge->SetMaterial(0,Mat);
}
void AMapwarRunner::SetActorHiddenInGame(bool bNewHidden) {
    if (bNewHidden!=IsHidden()) { PoseFrame=MAX_uint64;ResetBodyHistory=true; }
    if (bNewHidden && !IsHidden()) Positioned=false;
    Super::SetActorHiddenInGame(bNewHidden);
}
gameaudio::Cue AMapwarRunner::PoseAt(FVector Feet,float Heading,float Crouch,bool Air,float Dt,const motion::Input* Input,bool Skin) {
    const FVector Delta=Feet-GetActorLocation();
    const float Travel=Delta.Size2D();
    if (!Positioned || Delta.SizeSquared()>FMath::Square(125.f)) { PoseFrame=MAX_uint64;ResetBodyHistory=true; }
    const float Speed=Positioned && Travel<125.f && Dt>0 ? FMath::Min(9.f,Travel/(100.f*Dt)) : 0;
    const auto previous=Motion;
    Motion.speed=FMath::FInterpTo(Motion.speed,Speed,Dt,10.f);
    if (Motion.speed<.002f) Motion.speed=0;
    Motion.stride+=Dt*Motion.speed*2.6f;
    Motion.crouch=Crouch;
    Motion.crouchHeight=Crouch>.01f && !Air ? district::bodyHeight(Crouch) : 0.f;
    Motion.airborne=FMath::FInterpTo(Motion.airborne,Air?1.f:0.f,Dt,18.f);
    bool hairChanged=false;
    if (Geometry->hasHair) {
        // The visual root moves down into a crouch even when the soles stay on the street.
        const float up=float(Delta.Z*.01)+district::eyeHeight(Crouch)-district::eyeHeight(previous.crouch);
        const runner::Vec travel{float(-Delta.Y*.01),up,float(Delta.X*.01)};
        const float turn=FMath::FindDeltaAngleDegrees(float(GetActorRotation().Yaw),Heading);
        hairChanged=Hair.advance(travel,FMath::DegreesToRadians(turn),FMath::DegreesToRadians(Heading),
                                 Positioned ? Dt : 0.f,Motion.hair,Geometry->hasWisps,Air);
    }
    const float turn=FMath::FindDeltaAngleDegrees(float(GetActorRotation().Yaw),Heading);
    const bool animate=Input && !Geometry->animations.clips.empty();
    const motion::Frame* frame=nullptr;
    if (animate) {
        auto state=*Input;
        const auto local=FRotator(0,Heading,0).UnrotateVector(Delta).GetSafeNormal2D();
        state.forward=float(local.X); state.right=float(local.Y); state.speed=Speed;
        state.turn=Positioned && Dt>0 ? turn/Dt : 0;
        if (Positioned && Dt>0 && state.vertical==0) state.vertical=float(Delta.Z*.01)/Dt;
        state.crouch=Crouch;state.air=Air;
        frame=&Playback.advance(Geometry->animations,state,Dt);
        SetWeapon(static_cast<district::Weapon>(Playback.equipped));
        if (Armed!=state.armed) {
            // Propagating visibility dirties the rotor's render state even when the flag is unchanged.
            Armed=state.armed;
            Attachment->SetVisibility(Armed,true);
        }
    }
    Authored=animate;
    // Leave the brief knockout at the point of impact, then join the new spawn.
    if (!animate || Playback.body.name.find("Knockout")==std::string::npos || !Skin) SetActorLocationAndRotation(Feet,FRotator(0,Heading,0));
    const bool firstPose=!Positioned;
    Positioned=true;
    if (animate) ApplyPose(Motion,frame,Skin);
    else if (!ViewHands && (firstPose || hairChanged || Motion.speed>0 || previous.speed>0 ||
        Motion.crouch!=previous.crouch || Motion.airborne!=previous.airborne))
        ApplyPose(Motion,nullptr,Skin);
    Badge->SetRelativeLocation(FVector(0,0,100.f*district::bodyHeight(Crouch)+12.f));
    if (!animate) return {};
    if (Dt>0) {
        const float hip=100.f*Geometry->motionScale*frame->root[1];
        const bool track=Playback.isStriding() && !firstPose;
        HipAverage=track && TrackingHip ? FMath::Lerp(HipAverage,hip,1.f-FMath::Exp(-5.f*Dt)) : hip;
        CameraBob=FMath::Lerp(CameraBob,track ? FMath::Clamp(.44f*(hip-HipAverage),-2.5f,2.5f) : 0.f,1.f-FMath::Exp(-32.f*Dt));
        TrackingHip=track;
    }
    if (firstPose || Travel>=125.f || StepLife!=Input->life || Input->flying) Steps={};
    StepLife=Input->life;
    return Dt>0 && !Input->flying ? Steps.track(ShoeHeight,Air,Crouch,Speed) : gameaudio::Cue{};
}
void AMapwarRunner::SetPose(const runner::Pose& Pose) {
    if (ViewHands) return;
    ApplyPose(Pose,nullptr,true);
}
void AMapwarRunner::FViewSleeve::Bind(const TArray<FVector>& Points,const TArray<FVector>& Normals,bool Pencil,bool Left) {
    Rest=Points;Posed=Points;RestNormals=Normals;PosedNormals=Normals;
    Moving.Reset();Weights.Reset();Forearm.Reset();Positioned=false;
    if (!Pencil) return;
    // first_person.py trims each character's sleeve at a different depth.
    // Locate its actual open end and leave the authored fingers around the handle.
    const FVector axis=FRotator(37,-20,-33).UnrotateVector(FVector(-42,Left ? -22 : 22,-32)).GetSafeNormal();
    double far=0;
    for (const FVector& p:Points) far=FMath::Max(far,p.Dot(axis));
    const double cuff=Left ? -2. : 12.;
    End=Wrist=FVector::ZeroVector;
    int32 endCount=0,wristCount=0;
    for (int32 i=0;i<Points.Num();++i) {
        const double depth=Points[i].Dot(axis);
        if (depth>far-4.) { End+=Points[i];++endCount; }
        if (FMath::Abs(depth-cuff)<1.5) { Wrist+=Points[i];++wristCount; }
        if (depth<=cuff) continue;
        Moving.Add(i);
        Weights.Add(FMath::SmoothStep(cuff,cuff+8.,depth));
    }
    if (endCount) End/=endCount;
    Wrist=wristCount ? Wrist/wristCount : axis*cuff;
}
void AMapwarRunner::FViewSleeve::Pose(UProceduralMeshComponent* Component,int Section,const std::array<FQuat,2>& Bend,const FVector* Target) {
    if (Positioned && (!Target || LastTarget.Equals(*Target,.05)) &&
        LastBend[0].Equals(Bend[0],.0005) && LastBend[1].Equals(Bend[1],.0005)) return;
    if (Forearm.IsEmpty() && (!Target || Moving.IsEmpty())) return;
    if (Target) Posed=Rest;
    runner::updateVertices(Forearm.Num(),[&](int32 row) {
        const auto& point=Forearm[row];
        const FQuat& q=Bend[point.Side];
        Posed[point.Index]=Rest[point.Index]+(q.RotateVector(point.Offset)-point.Offset)*point.Weight;
        const auto& n=RestNormals[point.Index];
        PosedNormals[point.Index]=FMath::Lerp(n,q.RotateVector(n),double(point.Weight)).GetSafeNormal();
    });
    if (Target && (End-Wrist).Size()>1.) {
        const FVector arm=End-Wrist,axis=arm.GetSafeNormal();
        const FVector desired=*Target-Wrist;
        const FQuat turn=FQuat::FindBetweenNormals(axis,desired.GetSafeNormal(UE_SMALL_NUMBER,axis));
        const double stretch=desired.Size()/arm.Size()-1.;
        for (int32 j=0;j<Moving.Num();++j) {
            const int32 i=Moving[j];
            const FVector local=Posed[i]-Wrist;
            const FVector bent=turn.RotateVector(local+axis*(local.Dot(axis)*stretch));
            Posed[i]=Wrist+FMath::Lerp(local,bent,double(Weights[j]));
        }
        LastTarget=*Target;
    }
    Component->UpdateMeshSection_LinearColor(Section,Posed,PosedNormals,{}, {}, {});
    LastBend=Bend;Positioned=true;
}
void AMapwarRunner::SetViewProp(const FTransform& CameraMount,const AMapwarRunner& PosedBody) {
    Authored=true;
    const double Scale=CameraMount.GetScale3D().X;
    const float Roll=PosedBody.PropRoll,Support=PosedBody.SpadeSupport;
    if (ViewHands) {
        const bool pencil=Equipped==int(district::Weapon::Spade);
        const bool reaching=pencil && Support>.001f;
        SupportHand->SetVisibility(reaching);
        if (Scale>.01 && !IsHidden() && ViewSleeves.IsValidIndex(Equipped)) {
            const FVector target=CameraMount.InverseTransformPosition(FVector(10,43,-46));
            ViewSleeves[Equipped].Pose(Mesh,Equipped,PosedBody.ForearmDelta,pencil ? &target : nullptr);
            if (reaching) {
                const FVector offset=CameraMount.InverseTransformVector(FVector(-9,-68,-38)*(1.f-Support));
                SupportHand->SetRelativeLocation(offset);
                const FVector left=CameraMount.InverseTransformPosition(FVector(10,-43,-46))-offset;
                ViewSleeves.Last().Pose(SupportHand,0,PosedBody.ForearmDelta,&left);
            }
        }
        SetActorScale3D(FVector(Scale));
        Rotor->SetRelativeRotation(FRotator(0,0,Roll));
        Muzzle=TipOffset;
        return;
    }
    Attachment->SetRelativeScale3D(FVector(Scale));
    Rotor->SetRelativeRotation(FRotator(0,0,Roll));
    Muzzle=Attachment->GetRelativeLocation()+TipOffset*Scale;
}
void AMapwarRunner::ApplyPose(const runner::Pose& Pose,const motion::Frame* Frame,bool Skin) {
    runner::Vec grip{};
    runner::Facing facing;
    std::array<runner::Facing,2> forearms;
    {
        CSV_SCOPED_TIMING_STAT(MapwarRoom,CharacterDeform);
        runner::poseForRender(*Geometry,Pose,Skin ? &RenderPose : nullptr,&grip,Frame,&facing,
                              Frame ? &ShoeHeight : nullptr,Frame && !Skin ? &forearms : nullptr);
    }
    const auto Mount=Direction(grip)*100.;
    Attachment->SetRelativeLocation(Mount);
    if (Frame) {
        // The authored thumb closes from rest using the same weight as the
        // left wrist IK. Read the sampled hand so cuts and blends agree in both views.
        const auto& arms=Playback.arms.name;
        const bool striking=arms=="Spade_Windup" || arms=="Spade_Swoosh" || arms=="Spade_Recover" ||
                            arms=="Spade_Combo" || arms=="Spade_AirSwing" || arms=="Spade_AirUse";
        SpadeSupport=striking && Equipped==int(district::Weapon::Spade) && ClosedThumbAngle>.001f
            ? FMath::Clamp(ThumbAngle(Frame->joints[SupportThumb])/ClosedThumbAngle,0.f,1.f) : 0.f;
        const FQuat rotation=Orientation(facing);
        if (!Skin && ReadyForearms.IsValidIndex(Equipped)) for (int side=0;side<2;++side) {
            const FQuat relative=rotation.Inverse()*Orientation(forearms[side]);
            ForearmDelta[side]=(relative*ReadyForearms[Equipped][side].Inverse()).GetNormalized();
        }
        PropScale=Frame->size;
        PropRoll=FMath::RadiansToDegrees(2.f*FMath::Atan2(Frame->rotor.z,Frame->rotor.w));
        Attachment->SetRelativeRotation(rotation);
        Attachment->SetRelativeScale3D(FVector(PropScale));
        Rotor->SetRelativeRotation(FRotator(0,0,PropRoll));
        Muzzle=Mount+rotation.RotateVector(TipOffset)*PropScale;
        const auto& neutral=ReadyGrips[Equipped];
        GripDelta=FTransform(rotation*neutral.GetRotation().Inverse(),Mount-neutral.GetLocation());
    } else Muzzle=Mount+TipOffset;
    if (!Skin) {
        PoseFrame=MAX_uint64;
        ResetBodyHistory=true;
        return;
    }
    {
        CSV_SCOPED_TIMING_STAT(MapwarRoom,CharacterUpload);
        Body->Apply(RenderPose,ResetBodyHistory);
        ResetBodyHistory=false;
        UpdateDrape();
    }
}
void AMapwarRunner::UpdateDrape() {
    const bool active=!RenderPose.skirt.empty();
    if (active!=ShowingDrape) {
        Body->ShowMaterialSection(1,1,!active,0);
        Mesh->SetMeshSectionVisible(0,active);
        PoseFrame=MAX_uint64;
        ShowingDrape=active;
    }
    if (!active) return;
    auto* Section=Mesh->GetProcMeshSection(0);
    if (!Section) return;
    // The renderer increments this scene counter when it submits the next view family.
    // A pose advanced after a viewport draw belongs to the following draw.
    const auto* Scene=GetWorld()->Scene;
    const uint32 Stamp=Scene ? Scene->GetFrameNumber()+1u : uint32(GFrameCounter);
    if (Stamp!=PoseFrame) {
        HasPreviousPose=PoseFrame!=MAX_uint64;
        // All pose updates within this engine frame share the last displayed positions.
        Swap(PreviousPositions,Positions);
        Positions.SetNumUninitialized(PreviousPositions.Num());
        PreviousPoseTransform=LastPoseTransform;
        PoseFrame=Stamp;
    }
    // The three parts of the frame number are exact even in half-precision UVs.
    const FVector2D FrameHigh((Stamp>>11)&2047u,Stamp>>22);
    runner::updateVertices(Positions.Num(),[&](int32 I) {
        Positions[I]=Direction(RenderPose.skirt[I].position)*100.;
        Normals[I]=Direction(RenderPose.skirt[I].normal);
        // Root motion is supplied by UE. UV1/2 add the previous world-space
        // offset of this vertex due only to deformation.
        const FVector Delta=HasPreviousPose ? PreviousPoseTransform.TransformVector(PreviousPositions[I]-Positions[I]) : FVector::ZeroVector;
        auto& Vertex=Section->ProcVertexBuffer[I];
        Vertex.UV1=FVector2D(Delta.X,Delta.Y);
        Vertex.UV2=FVector2D(Delta.Z,Stamp&2047u);
        Vertex.UV3=FrameHigh;
    });
    LastPoseTransform=Mesh->GetComponentTransform();
    Mesh->UpdateMeshSection_LinearColor(0,Positions,Normals,{}, {}, {});
}
