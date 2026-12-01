#pragma once

#include "CoreMinimal.h"

namespace district { struct Mesh; }
bool ReadMapwarDistrictMesh(const TArray<uint8>& bytes,district::Mesh& geometry);
