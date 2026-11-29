#pragma once
#include "CoreMinimal.h"
class UProceduralMeshComponent;
namespace district { struct Round; }
namespace launchervfx {
void draw(UProceduralMeshComponent* mesh,FVector eye,const district::Round& game,int localId);
}
