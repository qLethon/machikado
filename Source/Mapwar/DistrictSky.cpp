#include "DistrictSky.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

ADistrictSky::ADistrictSky() {
    Air=CreateDefaultSubobject<USkyAtmosphereComponent>(TEXT("Atmosphere"));
    Air->SetMobility(EComponentMobility::Movable);
    SetRootComponent(Air);
    Sun=CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("Sun"));
    Sun->SetupAttachment(Air);
    Sun->SetMobility(EComponentMobility::Movable);
    Sun->SetAtmosphereSunLight(true);
    Sun->SetDynamicShadowCascades(4);
    Sun->bCastCloudShadows=true;
    Sun->CloudShadowExtent=12.f;
    Sun->CloudShadowOnSurfaceStrength=.35f;
    Skylight=CreateDefaultSubobject<USkyLightComponent>(TEXT("Skylight"));
    Skylight->SetupAttachment(Air);
    Skylight->SetMobility(EComponentMobility::Movable);
    Skylight->SetRealTimeCaptureEnabled(true);

    Clouds=CreateDefaultSubobject<UVolumetricCloudComponent>(TEXT("SummerClouds"));
    Clouds->SetMobility(EComponentMobility::Movable);
    Clouds->SetupAttachment(Air);
    Clouds->SetLayerBottomAltitude(1.5f);
    Clouds->SetLayerHeight(5.2f);
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Material(
        TEXT("/Game/Generated/MI_SummerClouds.MI_SummerClouds"));
    Clouds->SetMaterial(Material.Object);

    Haze=CreateDefaultSubobject<UExponentialHeightFogComponent>(TEXT("SummerHaze"));
    Haze->SetMobility(EComponentMobility::Movable);
    Haze->SetupAttachment(Air);
    Haze->SetFogDensity(.0028f);
    Haze->SetFogHeightFalloff(.22f);
    Haze->SetStartDistance(10000.f);
    Haze->SetFogMaxOpacity(.98f);
    Haze->SetFogInscatteringColor(FLinearColor(2600,3650,4700));
}

void ADistrictSky::SetOutdoor(bool Outdoor) {
    // World +X is east and +Y is south. The afternoon sun shines from the southwest.
    Sun->SetRelativeRotation(Outdoor ? FRotator(-52,-43,0) : FRotator(-37,32,0));
    Sun->SetIntensity(Outdoor ? 80000.f : 48000.f);
    Sun->SetLightColor(Outdoor ? FLinearColor(1,.975f,.935f) : FLinearColor(1,.95f,.87f));
    Sun->SetLightSourceAngle(Outdoor ? .6f : 1.4f);
    // Trace the last few centimetres under kerbs and around foundations that
    // fall inside a daylight shadow-map texel. Use the same scale at any FOV.
    Sun->ContactShadowLengthInWS=true;
    Sun->ContactShadowLength=Outdoor ? 35.f : 0.f;
    Sun->ContactShadowCastingIntensity=.78f;
    Sun->SetShadowBias(Outdoor ? .36f : .5f);
    Sun->SetCascadeDistributionExponent(Outdoor ? 3.4f : 3.f);
    Sun->SetDynamicShadowDistanceMovableLight(Outdoor ? 52000.f : 36000.f);
    Sun->MarkRenderStateDirty();
    Skylight->SetIntensity(Outdoor ? 1.f : 1.4f);
    Air->SetMieScatteringScale(Outdoor ? .0053f : .003996f);
    Air->SetSkyLuminanceFactor(Outdoor ? FLinearColor(1.f,1.36f,1.60f) : FLinearColor::White);
    Clouds->SetVisibility(Outdoor);
    Haze->SetVisibility(Outdoor);
}
