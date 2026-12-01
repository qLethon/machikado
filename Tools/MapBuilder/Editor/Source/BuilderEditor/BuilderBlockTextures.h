#pragma once

#include "CoreMinimal.h"
#include <string>

namespace mapbuilder {
FString blockLibraryPath();
FString blockTexturePath(const std::string& id);
bool importBlockTexture(const FString& source,std::string& id);
bool pickBlockTexture(FString& filename);
}
