#include "MenuUI.h"
#include "Engine/Engine.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "RHIGlobals.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogMapwarDisplay,Log,All);

namespace {
constexpr TCHAR DisplaySection[]=TEXT("Mapwar.Display");
constexpr TCHAR BlurKey[]=TEXT("MotionBlur");
constexpr TCHAR FpsKey[]=TEXT("ShowFPS");

bool useLowGpuProfile(uint64 dedicatedBytes,bool supportsRayTracing,bool forced) {
    constexpr uint64 fourGiB=4ull*1024*1024*1024;
    return forced || (!supportsRayTracing && dedicatedBytes>0 && dedicatedBytes<=fourGiB);
}

int32 gpuSetting(const TCHAR* name,int32 ceiling,bool limit) {
    auto* variable=IConsoleManager::Get().FindConsoleVariable(name);
    if (!variable) return INDEX_NONE;
    // Only replace engine/scalability defaults. User ini files and command-line
    // overrides keep their normal priority, and lower settings stay lower.
    if (limit && variable->GetFloat()>ceiling && (variable->GetFlags()&ECVF_SetByMask)<ECVF_SetByGameSetting)
        variable->Set(ceiling,ECVF_SetByGameSetting);
    return variable->GetInt();
}

void applyGpuProfile() {
    const auto& adapter=GRHIGlobals.GpuInfo;
    const bool forced=FParse::Param(FCommandLine::Get(),TEXT("MapwarLowGpu"));
    const bool lowGpu=useLowGpuProfile(adapter.DedicatedVideoMemory,GRHISupportsRayTracing,forced);
    const int gi=gpuSetting(TEXT("r.Lumen.DiffuseIndirect.Allow"),0,lowGpu);
    const int reflections=gpuSetting(TEXT("r.Lumen.Reflections.Allow"),0,lowGpu);
    // UE falls back to screen-space reflections when Lumen reflections are disabled.
    const int ssr=gpuSetting(TEXT("r.SSR.Quality"),2,lowGpu);
    const int cloudShadow=gpuSetting(TEXT("r.VolumetricCloud.ShadowMap.MaxResolution"),256,lowGpu);
    const int tsrHistory=gpuSetting(TEXT("r.TSR.History.ScreenPercentage"),100,lowGpu);
    UE_LOG(LogMapwarDisplay,Display,TEXT("MAPWAR_GPU_PROFILE adapter=\"%s\" dedicated_mib=%llu rt_supported=%d profile=%s forced=%d lumen_gi_allowed=%d lumen_reflections_allowed=%d ssr_quality=%d cloud_shadow_max=%d tsr_history_pct=%d frame_cap=%.1f vsync=%d"),
        *adapter.AdapterName,adapter.DedicatedVideoMemory/(1024ull*1024),int(GRHISupportsRayTracing),
        lowGpu ? TEXT("low") : TEXT("standard"),int(forced),gi,reflections,ssr,cloudShadow,tsrHistory,
        GEngine->GetMaxFPS(),IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"))->GetInt());
}

void applyBlur(bool enabled) {
    // A negative override restores the camera and post-process volume settings.
    static auto* amount=IConsoleManager::Get().FindConsoleVariable(TEXT("r.MotionBlur.Amount"));
    amount->Set(enabled ? -1.f : 0.f,ECVF_SetByGameSetting);
}
}

void menu::DisplaySettings::load() {
    applyGpuProfile();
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

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarLowGpuProfile,"Mapwar.Gameplay.GpuCompatibility",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarLowGpuProfile::RunTest(const FString&) {
    constexpr uint64 gib=1024ull*1024*1024;
    TestTrue(TEXT("4 GiB non-DXR adapter selects the low GPU profile"),useLowGpuProfile(4*gib,false,false));
    TestFalse(TEXT("Unknown VRAM keeps defaults"),useLowGpuProfile(0,false,false));
    TestFalse(TEXT("A larger non-DXR adapter keeps defaults"),useLowGpuProfile(6*gib,false,false));
    TestFalse(TEXT("DXR-capable adapter keeps defaults"),useLowGpuProfile(4*gib,true,false));
    TestTrue(TEXT("Benchmark can select the low profile on a different adapter"),useLowGpuProfile(16*gib,true,true));

    auto& console=IConsoleManager::Get();
    const TCHAR* name=TEXT("Mapwar.Test.GpuCompatibility");
    auto* variable=console.RegisterConsoleVariable(name,3,TEXT("GPU compatibility automation"),ECVF_Default);
    TestEqual(TEXT("Standard profile keeps the original value"),gpuSetting(name,2,false),3);
    TestEqual(TEXT("Low profile caps the engine default"),gpuSetting(name,2,true),2);
    variable->Set(0,ECVF_SetBySystemSettingsIni);
    TestEqual(TEXT("Lower manual value is kept"),gpuSetting(name,2,true),0);
    variable->Set(3,ECVF_SetByCommandline);
    TestEqual(TEXT("Explicit command-line override wins"),gpuSetting(name,2,true),3);
    console.UnregisterConsoleObject(variable,false);
    return true;
}
#endif
