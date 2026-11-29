#pragma once

class AActor;
class UMaterialInterface;
class UTexture2D;
namespace district { struct Mesh; struct Round; }

void AddCityBackdrop(AActor& District,const district::Round& Map,const district::Mesh& Geometry,
                     UMaterialInterface* GroundMaterial,UTexture2D* Street);
