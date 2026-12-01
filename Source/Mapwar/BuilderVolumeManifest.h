#pragma once
#include "BuilderVolumes.h"
#include "Dom/JsonObject.h"

inline bool ReadBuilderVolumes(const FJsonObject& json,std::vector<district::BuilderVolume>& out) {
    if (!json.HasField(TEXT("builder_volumes"))) return true;
    const TArray<TSharedPtr<FJsonValue>>* entries=nullptr;
    if (!json.TryGetArrayField(TEXT("builder_volumes"),entries) || entries->Num()>4096) return false;
    for (const auto& entry:*entries) {
        const TSharedPtr<FJsonObject>* obj=nullptr;
        if (!entry || !entry->TryGetObject(obj) || !obj->IsValid()) return false;
        auto read=[&](const TCHAR* key,district::Point& p) {
            const TArray<TSharedPtr<FJsonValue>>* xs=nullptr;
            if (!(*obj)->TryGetArrayField(key,xs) || xs->Num()!=3) return false;
            double a[3];
            for (int i=0;i<3;++i)
                if (!(*xs)[i] || !(*xs)[i]->TryGetNumber(a[i]) ||
                    std::abs(a[i])>std::numeric_limits<float>::max() || !std::isfinite(a[i])) return false;
            p={float(a[0]),float(a[1]),float(a[2])};
            return true;
        };
        district::BuilderVolume v;
        FString kind;
        double yaw;
        if (!(*obj)->TryGetStringField(TEXT("kind"),kind) ||
            !(*obj)->TryGetNumberField(TEXT("yaw_rad"),yaw) || !(std::abs(yaw)<=3.142) ||
            !read(TEXT("position"),v.pos) || !read(TEXT("size"),v.size)) return false;
        v.kind=district::volumeKind(TCHAR_TO_UTF8(*kind));
        v.yaw=float(yaw);
        if (!district::validVolume(v)) return false;
        out.push_back(v);
    }
    return true;
}
