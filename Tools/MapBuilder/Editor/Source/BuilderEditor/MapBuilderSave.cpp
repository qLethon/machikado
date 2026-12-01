#include "MapBuilderSave.h"
#include "BuilderBlockTextures.h"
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
const TCHAR* const kinds[]={TEXT("prop"),TEXT("red"),TEXT("blue"),TEXT("pad"),TEXT("antenna")};
using JsonValues=TArray<TSharedPtr<FJsonValue>>;

template<class Enum,size_t N>
bool readToken(const FJsonObject& obj,const TCHAR* field,const TCHAR* const (&tokens)[N],Enum& result) {
    FString value;
    if (!obj.TryGetStringField(field,value)) return false;
    for (size_t i=0;i<N;++i) if (value==tokens[i]) { result=Enum(i); return true; }
    return false;
}
bool readFloat(const FJsonObject& obj,const TCHAR* field,float& result,float limit=2048.f) {
    double value;
    if (!obj.TryGetNumberField(field,value) || !std::isfinite(value) || std::abs(value)>limit) return false;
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

static bool serializeDocument(const Document& doc,FString& json,bool exporting) {
    if (!validDocument(doc)) return false;
    auto root=MakeShared<FJsonObject>();
    root->SetNumberField(TEXT("version"),schemaVersion);
    root->SetStringField(TEXT("stage"),UTF8_TO_TCHAR(doc.stage.c_str()));
    root->SetStringField(TEXT("symmetry"),symmetries[int(doc.symmetry)]);
    if (doc.symmetryOrigin) root->SetArrayField(TEXT("symmetry_origin"),vectorValue(*doc.symmetryOrigin));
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
        if (item.mate) obj->SetArrayField(TEXT("pair_origin"),vectorValue(item.pairOrigin));
        if (item.kind==Kind::Prop) {
            obj->SetStringField(TEXT("prop"),UTF8_TO_TCHAR(item.prop.c_str()));
            obj->SetBoolField(TEXT("reflected"),item.reflected);
            if (item.scale!=1.f) obj->SetNumberField(TEXT("scale"),item.scale);
            if (isBlock(item)) {
                obj->SetArrayField(TEXT("box_size"),vectorValue(item.boxSize));
                obj->SetStringField(TEXT("texture"),UTF8_TO_TCHAR(item.texture.c_str()));
                if (item.hollow) obj->SetBoolField(TEXT("hollow"),true);
            }
        }
        if (item.kind==Kind::Pad) obj->SetArrayField(TEXT("landing"),vectorValue(item.landing));
        items.Add(MakeShared<FJsonValueObject>(obj));
    }
    root->SetArrayField(TEXT("items"),items);
    if (!doc.tunnels.empty()) {
        JsonValues paths;
        for (const auto& [id,t]:doc.tunnels) {
            auto obj=MakeShared<FJsonObject>();
            obj->SetNumberField(TEXT("id"),id);
            obj->SetStringField(TEXT("texture"),UTF8_TO_TCHAR(t.texture.c_str()));
            obj->SetStringField(TEXT("floor_texture"),UTF8_TO_TCHAR(t.floorTexture.c_str()));
            obj->SetStringField(TEXT("ceiling_texture"),UTF8_TO_TCHAR(t.ceilingTexture.c_str()));
            obj->SetNumberField(TEXT("width"),t.width);
            obj->SetNumberField(TEXT("height"),t.height);
            if (t.portals[0]) obj->SetArrayField(TEXT("entry_normal"),vectorValue(*t.portals[0]));
            if (t.portals[1]) obj->SetArrayField(TEXT("exit_normal"),vectorValue(*t.portals[1]));
            obj->SetBoolField(TEXT("rounded"),t.rounded);
            JsonValues points;
            for (auto p:t.path) points.Add(MakeShared<FJsonValueArray>(vectorValue(p)));
            obj->SetArrayField(TEXT("path"),points);
            paths.Add(MakeShared<FJsonValueObject>(obj));
        }
        root->SetArrayField(TEXT("tunnels"),paths);
        if (exporting) {
            const auto geometry=makeDocumentTunnels(doc);
            auto geo=MakeShared<FJsonObject>();
            auto values=[](std::initializer_list<float> list) {
                JsonValues nums; for (const auto f:list) nums.Add(MakeShared<FJsonValueNumber>(f)); return nums;
            };
            JsonValues cuts,liners;
            for (const auto& c:geometry.cuts) {
                auto obj=MakeShared<FJsonObject>();
                obj->SetArrayField(TEXT("bounds"),values({c.low.x,c.low.y,c.low.z,c.high.x,c.high.y,c.high.z}));
                JsonValues planes;
                for (auto p:c.planes)
                    planes.Add(MakeShared<FJsonValueArray>(values({p.normal.x,p.normal.y,p.normal.z,p.offset})));
                obj->SetArrayField(TEXT("planes"),planes);
                cuts.Add(MakeShared<FJsonValueObject>(obj));
            }
            for (const auto& l:geometry.liners) {
                auto obj=MakeShared<FJsonObject>();
                obj->SetStringField(TEXT("texture"),UTF8_TO_TCHAR(l.texture.c_str()));
                JsonValues vertices;
                for (auto v:l.vertices)
                    vertices.Add(MakeShared<FJsonValueArray>(values({v.x,v.y,v.z,v.u,v.v,v.nx,v.ny,v.nz})));
                obj->SetArrayField(TEXT("vertices"),vertices);
                liners.Add(MakeShared<FJsonValueObject>(obj));
            }
            geo->SetArrayField(TEXT("cuts"),cuts);
            geo->SetArrayField(TEXT("liners"),liners);
            root->SetObjectField(TEXT("tunnel_geometry"),geo);
        }
    }
    json.Reset();
    auto writer=TJsonWriterFactory<>::Create(&json);
    return FJsonSerializer::Serialize(root,*writer,true);
}
bool serialize(const Document& doc,FString& json) { return serializeDocument(doc,json,false); }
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
    if (root->HasField(TEXT("symmetry_origin")) &&
        !readPoint(*root,TEXT("symmetry_origin"),loaded.symmetryOrigin.emplace())) return false;
    for (const auto& value:*items) {
        const TSharedPtr<FJsonObject>* obj=nullptr;
        Item item;
        if (!value->TryGetObject(obj) || !obj->IsValid()) return false;
        const auto& data=*obj->Get();
        if (!readId(data,TEXT("id"),item.id) || !readId(data,TEXT("mate"),item.mate) ||
            !readToken(data,TEXT("kind"),kinds,item.kind) || !readToken(data,TEXT("pair_mode"),symmetries,item.pairMode) ||
            !readPoint(data,TEXT("position"),item.pos) || !readFloat(data,TEXT("yaw_rad"),item.yaw) ||
            !readFloat(data,TEXT("surface_z"),item.surfaceZ) ||
            (data.HasField(TEXT("pair_origin")) && !readPoint(data,TEXT("pair_origin"),item.pairOrigin))) return false;
        if (item.kind==Kind::Prop) {
            FString prop;
            if (!data.TryGetStringField(TEXT("prop"),prop) || !data.TryGetBoolField(TEXT("reflected"),item.reflected)) return false;
            item.prop=TCHAR_TO_UTF8(*prop);
            if (data.HasField(TEXT("scale")) && !readFloat(data,TEXT("scale"),item.scale,district::maxVolumeScale)) return false;
            if (isBlock(item)) {
                FString texture;
                if (!readPoint(data,TEXT("box_size"),item.boxSize) || !data.TryGetStringField(TEXT("texture"),texture)) return false;
                item.texture=TCHAR_TO_UTF8(*texture);
                if (data.HasField(TEXT("hollow")) && !data.TryGetBoolField(TEXT("hollow"),item.hollow)) return false;
            }
        }
        if (item.kind==Kind::Pad && !readPoint(data,TEXT("landing"),item.landing)) return false;
        const Id id=item.id;
        if (!loaded.items.emplace(id,std::move(item)).second) return false;
    }
    if (root->HasField(TEXT("tunnels"))) {
        const JsonValues* paths=nullptr;
        if (!root->TryGetArrayField(TEXT("tunnels"),paths) || paths->Num()>24) return false;
        for (const auto& value:*paths) {
            const TSharedPtr<FJsonObject>* obj=nullptr;
            const JsonValues* points=nullptr;
            FString texture;
            Tunnel t;
            if (!value->TryGetObject(obj) || !obj->IsValid() || !readId(**obj,TEXT("id"),t.id) ||
                !(*obj)->TryGetBoolField(TEXT("rounded"),t.rounded) ||
                !(*obj)->TryGetStringField(TEXT("texture"),texture) ||
                !(*obj)->TryGetArrayField(TEXT("path"),points) || points->Num()>18) return false;
            t.texture=TCHAR_TO_UTF8(*texture);
            for (const auto& [key,target]:{std::pair{TEXT("floor_texture"),&t.floorTexture},
                    std::pair{TEXT("ceiling_texture"),&t.ceilingTexture}}) {
                if (!(*obj)->HasField(key)) continue;
                if (!(*obj)->TryGetStringField(key,texture)) return false;
                *target=TCHAR_TO_UTF8(*texture);
            }
            if ((*obj)->HasField(TEXT("width")) && !readFloat(**obj,TEXT("width"),t.width)) return false;
            if ((*obj)->HasField(TEXT("height")) && !readFloat(**obj,TEXT("height"),t.height)) return false;
            const TCHAR* portalKeys[]={TEXT("entry_normal"),TEXT("exit_normal")};
            for (size_t i=0;i<2;++i) if ((*obj)->HasField(portalKeys[i]) &&
                !readPoint(**obj,portalKeys[i],t.portals[i].emplace())) return false;
            for (const auto& point:*points) {
                const JsonValues* coords=nullptr;
                double xyz[3];
                if (!point->TryGetArray(coords) || coords->Num()!=3) return false;
                for (int i=0;i<3;++i) if (!(*coords)[i]->TryGetNumber(xyz[i]) ||
                    !std::isfinite(xyz[i]) || std::abs(xyz[i])>2048) return false;
                t.path.push_back({float(xyz[0]),float(xyz[1]),float(xyz[2])});
            }
            if (!loaded.tunnels.emplace(t.id,std::move(t)).second) return false;
        }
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
static bool writeDocument(const FString& path,const Document& doc,bool exporting=false) {
    FString json;
    if (!serializeDocument(doc,json,exporting) || json.Len()>maxBytes) return false;
    auto& files=IFileManager::Get();
    const FString temp=path+TEXT(".")+FGuid::NewGuid().ToString()+TEXT(".tmp");
    if (files.MakeDirectory(*FPaths::GetPath(path),true) &&
        FFileHelper::SaveStringToFile(json,*temp,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
        ReplacePlayerFile(path,temp)) return true;
    files.Delete(*temp,false);
    return false;
}
static bool readDocument(const FString& path,Document& doc) {
    const int64 size=IFileManager::Get().FileSize(*path);
    FString json;
    return size>0 && size<=maxBytes && FFileHelper::LoadFileToString(json,*path) && deserialize(json,doc);
}
bool writeSave(const FString& name,const Document& doc) {
    return validSaveName(name) && writeDocument(filePath(name),doc);
}
bool readSave(const FString& name,Document& doc) {
    return validSaveName(name) && readDocument(filePath(name),doc);
}
FString exportPath(const FString& name) {
    return FPaths::ProjectSavedDir()/TEXT("MapBuilder/Exports")/(name+TEXT(".mapwar.json"));
}
bool writeExport(const FString& name,const Document& doc) {
    if (!validSaveName(name) || !validDocument(doc)) return false;
    const FString path=exportPath(name);
    const FString textures=FPaths::GetPath(path)/TEXT("Textures");
    auto& files=IFileManager::Get();
    TSet<FString> copied;
    auto copyTexture=[&](const std::string& texture) {
        if (!customBlockTexture(texture)) return true;
        const FString filename=FString(UTF8_TO_TCHAR(texture.c_str()))+TEXT(".jpg");
        if (copied.Contains(filename)) return true;
        if (!files.MakeDirectory(*textures,true) ||
            files.Copy(*(textures/filename),*blockTexturePath(texture))!=COPY_OK) return false;
        copied.Add(filename);
        return true;
    };
    for (const auto& [id,item]:doc.items) if (isBlock(item) && !copyTexture(item.texture)) return false;
    for (const auto& [id,t]:doc.tunnels)
        if (!copyTexture(t.texture) || !copyTexture(t.floorTexture) || !copyTexture(t.ceilingTexture)) return false;
    return writeDocument(path,doc,true);
}
bool readExport(const FString& path,Document& doc) {
    return path.EndsWith(TEXT(".mapwar.json")) && readDocument(path,doc);
}
}
