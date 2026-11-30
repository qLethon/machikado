#pragma once

#include "HAL/FileManager.h"
#include "Misc/ConfigCacheIni.h"

namespace menu {
// Flush can succeed on a NoSave branch. Compare the written value with the
// base ini as a fallback for keys that UE omits when they equal the default.
class DisplaySettingsFile {
    FConfigFile disk;
    const FConfigBranch* branch=nullptr;
    bool readable;

public:
    DisplaySettingsFile() : readable(!GConfig->AreFileOperationsDisabled() && GConfig->Flush(false,GGameUserSettingsIni)) {
        // Known ini names are cache keys in UE5.8. IniPath resolves the actual
        // generated file including command-line and per-user directory overrides.
        branch=GConfig->FindBranch(*GGameUserSettingsIni,GGameUserSettingsIni);
        readable=readable && branch && !branch->IniPath.IsEmpty();
        if (readable && IFileManager::Get().FileExists(*branch->IniPath)) {
            disk.Read(branch->IniPath);
            readable=!disk.IsEmpty();
        }
    }

    template<class T>
    bool matches(const TCHAR* section,const TCHAR* key,T expected,T defaultValue) const {
        if (!readable) return false;
        T actual=defaultValue;
        if (!disk.GetValue(section,key,actual)) branch->FinalCombinedLayers.GetValue(section,key,actual);
        return actual==expected;
    }
};

template<class T>
bool verifyDisplaySave(const TCHAR* section,const TCHAR* key,T expected,T defaultValue) {
    return DisplaySettingsFile().matches(section,key,expected,defaultValue);
}
}
