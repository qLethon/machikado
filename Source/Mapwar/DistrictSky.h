#pragma once

#include "GameFramework/Actor.h"
#include "DistrictSky.generated.h"

class UDirectionalLightComponent;
class UExponentialHeightFogComponent;
class USkyAtmosphereComponent;
class USkyLightComponent;
class UVolumetricCloudComponent;

UCLASS()
class ADistrictSky : public AActor {
    GENERATED_BODY()
public:
    ADistrictSky();
    void SetOutdoor(bool Outdoor);

private:
    UPROPERTY() TObjectPtr<UDirectionalLightComponent> Sun;
    UPROPERTY() TObjectPtr<USkyAtmosphereComponent> Air;
    UPROPERTY() TObjectPtr<USkyLightComponent> Skylight;
    UPROPERTY() TObjectPtr<UVolumetricCloudComponent> Clouds;
    UPROPERTY() TObjectPtr<UExponentialHeightFogComponent> Haze;
};
