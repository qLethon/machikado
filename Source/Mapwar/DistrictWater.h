#pragma once

#include "CoreMinimal.h"

class AActor;
namespace district { struct Round; }

// Attach a visual surface to the newly built district, before replacing the active map.
bool InstallDistrictWater(AActor& District,const FString& Folder,const district::Round& Map,bool HasWaterChart);
