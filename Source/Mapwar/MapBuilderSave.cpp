#include "MapBuilderSave.h"
#include "PlayerProfiles.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace mapbuilder {
namespace {
constexpr int schemaVersion=1;
constexpr int maxBytes=8*1024*1024;
const TCHAR* const symmetries[]={TEXT("off"),TEXT("x"),TEXT("y"),TEXT("point")};
const TCHAR* const kinds[]={TEXT("prop"),TEXT("red"),TEXT("blue"),TEXT("pad")};
using JsonValues=TArray<TSharedPtr<FJsonValue>>;

template<class Enum,size_t N>
bool readToken(const FJsonObject& obj,const TCHAR* field,const TCHAR* const (&tokens)[N],Enum& result) {
    FString value;
    if (!obj.TryGetStringField(field,value)) return false;
    for (size_t i=0;i<N;++i) if (value==tokens[i]) { result=Enum(i); return true; }
    return false;
}
bool readFloat(const FJsonObject& obj,const TCHAR* field,float& result) {
    double value;
    if (!obj.TryGetNumberField(field,value) || !std::isfinite(value) || std::abs(value)>2048) return false;
    result=float(value); return true;
}
bool readId(const FJsonObject& obj,const TCHAR* field,Id& result) {
    double value;
    if (!obj.TryGetNumberField(field,value) || !std::isfinite(value) ||
        value<0 || value>1000000000 || value!=std::floor(value)) return false;
    result=Id(value); return true;
}
JsonValues vectorValue(Point p) {
    return {MakeShared<FJsonValueNumber>(p.x),MakeShared<FJsonValueNumber>(p.y),MakeShared<FJsonValueNumber>(p.z)};
}
bool readPoint(const FJsonObject& obj,const TCHAR* key,Point& result) {
    const JsonValues* value=nullptr;
    if (!obj.TryGetArrayField(key,value) || value->Num()!=3) return false;
    double xyz[3];
    for (int i=0;i<3;++i)
        if (!(*value)[i]->TryGetNumber(xyz[i]) || !std::isfinite(xyz[i]) || std::abs(xyz[i])>2048) return false;
    result={float(xyz[0]),float(xyz[1]),float(xyz[2])};
    return true;
}
FString filePath(const FString& name) {
    return FPaths::ProjectSavedDir()/TEXT("MapBuilder")/(name+TEXT(".json"));
}
}

bool serialize(const Document& doc,FString& json) {
    if (!validDocument(doc)) return false;
    auto root=MakeShared<FJsonObject>();
    root->SetNumberField(TEXT("version"),schemaVersion);
    root->SetStringField(TEXT("stage"),UTF8_TO_TCHAR(doc.stage.c_str()));
    root->SetStringField(TEXT("symmetry"),symmetries[int(doc.symmetry)]);
    JsonValues items;
    for (const auto& [id,item]:doc.items) {
        auto obj=MakeShared<FJsonObject>();
        obj->SetNumberField(TEXT("id"),id);
        obj->SetStringField(TEXT("kind"),kinds[int(item.kind)]);
        obj->SetArrayField(TEXT("position"),vectorValue(item.pos));
        obj->SetNumberField(TEXT("yaw_rad"),item.yaw);
        obj->SetNumberField(TEXT("surface_z"),item.surfaceZ);
        obj->SetNumberField(TEXT("mate"),item.mate);
        obj->SetStringField(TEXT("pair_mode"),symmetries[int(item.pairMode)]);
        if (item.kind==Kind::Prop) {
            obj->SetStringField(TEXT("prop"),UTF8_TO_TCHAR(item.prop.c_str()));
            obj->SetBoolField(TEXT("reflected"),item.reflected);
        }
        if (item.kind==Kind::Pad) obj->SetArrayField(TEXT("landing"),vectorValue(item.landing));
        items.Add(MakeShared<FJsonValueObject>(obj));
    }
    root->SetArrayField(TEXT("items"),items);
    json.Reset();
    auto writer=TJsonWriterFactory<>::Create(&json);
    return FJsonSerializer::Serialize(root,*writer,true);
}
bool deserialize(const FString& json,Document& doc) {
    TSharedPtr<FJsonObject> root;
    if (json.Len()>maxBytes || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(json),root) || !root) return false;
    double version=0;
    FString stage;
    Document loaded;
    const JsonValues* items=nullptr;
    if (!root->TryGetNumberField(TEXT("version"),version) || version!=schemaVersion ||
        !root->TryGetStringField(TEXT("stage"),stage) || !readToken(*root,TEXT("symmetry"),symmetries,loaded.symmetry) ||
        !root->TryGetArrayField(TEXT("items"),items) || items->Num()>4096) return false;
    loaded.stage=TCHAR_TO_UTF8(*stage);
    for (const auto& value:*items) {
        const TSharedPtr<FJsonObject>* obj=nullptr;
        Item item;
        if (!value->TryGetObject(obj) || !obj->IsValid()) return false;
        const auto& data=*obj->Get();
        if (!readId(data,TEXT("id"),item.id) || !readId(data,TEXT("mate"),item.mate) ||
            !readToken(data,TEXT("kind"),kinds,item.kind) || !readToken(data,TEXT("pair_mode"),symmetries,item.pairMode) ||
            !readPoint(data,TEXT("position"),item.pos) || !readFloat(data,TEXT("yaw_rad"),item.yaw) ||
            !readFloat(data,TEXT("surface_z"),item.surfaceZ)) return false;
        if (item.kind==Kind::Prop) {
            FString prop;
            if (!data.TryGetStringField(TEXT("prop"),prop) || !data.TryGetBoolField(TEXT("reflected"),item.reflected)) return false;
            item.prop=TCHAR_TO_UTF8(*prop);
        }
        if (item.kind==Kind::Pad && !readPoint(data,TEXT("landing"),item.landing)) return false;
        const Id id=item.id;
        if (!loaded.items.emplace(id,std::move(item)).second) return false;
    }
    if (!validDocument(loaded)) return false;
    doc=std::move(loaded); return true;
}
bool validSaveName(const FString& name) {
    if (name.IsEmpty() || name.Len()>48 || name.TrimStartAndEnd()!=name || name.EndsWith(TEXT("."))) return false;
    for (const TCHAR c:name)
        if (c<32 || c==127 || FCString::Strchr(TEXT("<>:\"/\\|?*"),c)) return false;
    FString base;
    if (!name.Split(TEXT("."),&base,nullptr)) base=name;
    base.TrimEndInline();
    base.ToUpperInline();
    if (base==TEXT("CON") || base==TEXT("PRN") || base==TEXT("AUX") || base==TEXT("NUL") ||
        base==TEXT("CONIN$") || base==TEXT("CONOUT$")) return false;
    const FString suffix=base.RightChop(3);
    return !(base.Len()==4 && (base.StartsWith(TEXT("COM")) || base.StartsWith(TEXT("LPT"))) &&
        FCString::Strchr(TEXT("123456789¹²³"),suffix[0]));
}
bool writeSave(const FString& name,const Document& doc) {
    FString json;
    if (!validSaveName(name) || !serialize(doc,json)) return false;
    auto& files=IFileManager::Get();
    const FString path=filePath(name),temp=path+TEXT(".")+FGuid::NewGuid().ToString()+TEXT(".tmp");
    if (files.MakeDirectory(*FPaths::GetPath(path),true) &&
        FFileHelper::SaveStringToFile(json,*temp,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
        ReplacePlayerFile(path,temp)) return true;
    files.Delete(*temp,false);
    return false;
}
bool readSave(const FString& name,Document& doc) {
    if (!validSaveName(name)) return false;
    const FString path=filePath(name);
    const int64 size=IFileManager::Get().FileSize(*path);
    FString json;
    return size>0 && size<=maxBytes && FFileHelper::LoadFileToString(json,*path) && deserialize(json,doc);
}
}
