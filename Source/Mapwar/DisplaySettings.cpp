#include "MenuUI.h"
#include "Engine/Engine.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "Misc/ConfigCacheIni.h"

namespace {
constexpr TCHAR DisplaySection[]=TEXT("Mapwar.Display");
constexpr TCHAR BlurKey[]=TEXT("MotionBlur");
constexpr TCHAR FpsKey[]=TEXT("ShowFPS");

void applyBlur(bool enabled) {
    // A negative override restores the camera and post-process volume settings.
    static auto* amount=IConsoleManager::Get().FindConsoleVariable(TEXT("r.MotionBlur.Amount"));
    amount->Set(enabled ? -1.f : 0.f,ECVF_SetByGameSetting);
}
}

void menu::DisplaySettings::load() {
    saveFailed=false;
    motionBlur=true;
    GConfig->GetBool(DisplaySection,BlurKey,motionBlur,GGameUserSettingsIni);
    showFps=true;
    GConfig->GetBool(DisplaySection,FpsKey,showFps,GGameUserSettingsIni);
    applyBlur(motionBlur);
}

float menu::DisplaySettings::frameLimit() const {
    return GEngine->GetGameUserSettings()->GetFrameRateLimit();
}

bool menu::DisplaySettings::input(float x,float y,bool click,bool toggleBlur,bool nextLimit,bool toggleFps) {
    const auto saveResult=[&](const TCHAR* section,const TCHAR* key,auto expected,auto defaultValue) {
        ++feedbackRevision;
        saveFailed=GConfig->AreFileOperationsDisabled() || !GConfig->Flush(false,GGameUserSettingsIni);
        if (!saveFailed) {
            // Flush can return true without writing for a NoSave branch. Verify the
            // effective value, respecting settings inherited from the base ini.
            FConfigFile disk;
            if (IFileManager::Get().FileExists(*GGameUserSettingsIni)) {
                disk.Read(GGameUserSettingsIni);
                if (disk.IsEmpty()) {saveFailed=true;return true;}
            }
            auto actual=defaultValue;
            if (!disk.GetValue(section,key,actual)) {
                if (const auto* branch=GConfig->FindBranch(*GGameUserSettingsIni,GGameUserSettingsIni))
                    branch->FinalCombinedLayers.GetValue(section,key,actual);
            }
            saveFailed=actual!=expected;
        }
        return true;
    };
    if (toggleFps || (click && fpsToggle.contains(x,y))) {
        showFps=!showFps;
        GConfig->SetBool(DisplaySection,FpsKey,showFps,GGameUserSettingsIni);
        return saveResult(DisplaySection,FpsKey,showFps,true);
    }
    if (toggleBlur || (click && blurToggle.contains(x,y))) {
        motionBlur=!motionBlur;
        applyBlur(motionBlur);
        GConfig->SetBool(DisplaySection,BlurKey,motionBlur,GGameUserSettingsIni);
        return saveResult(DisplaySection,BlurKey,motionBlur,true);
    }
    if (!click && !nextLimit) return false;
    const float current=frameLimit();
    for (int i=0;i<int(frameLimits.size());++i) {
        const int limit=frameLimits[i];
        if (!(click && frameLimitButton(i).contains(x,y)) && !(nextLimit && (limit>current || limit==0))) continue;
        auto* settings=GEngine->GetGameUserSettings();
        settings->SetFrameRateLimit(limit);
        GEngine->SetMaxFPS(limit);
        settings->SaveSettings();
        return saveResult(*settings->GetClass()->GetPathName(),TEXT("FrameRateLimit"),float(limit),0.f);
    }
    return false;
}
