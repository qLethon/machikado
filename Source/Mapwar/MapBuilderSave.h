#pragma once

#include "CoreMinimal.h"
#include "MapBuilderModel.h"

namespace mapbuilder {
bool serialize(const Document& doc,FString& json);
bool deserialize(const FString& json,Document& doc);
bool validSaveName(const FString& name);
bool writeSave(const FString& name,const Document& doc);
bool readSave(const FString& name,Document& doc);

}
