#include "MenuUI.h"
#include "DisplaySettingsSave.h"
#include "Engine/Engine.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "RHIGlobals.h"
#include "SceneUtils.h"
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

using menu::GraphicsOption;
using menu::GraphicsQuality;
constexpr std::array<const TCHAR*,int(GraphicsOption::Count)> GraphicsKeys{
    TEXT("IndirectLight"),TEXT("Reflections"),TEXT("CloudShadow"),TEXT("AntiAliasing")};
constexpr std::array<const TCHAR*,3> QualityNames{TEXT("Auto"),TEXT("Low"),TEXT("High")};

struct GraphicsVariable {
    GraphicsOption option;
    IConsoleVariable* variable;
    int32 low,high;

    int32 value() const { return variable ? variable->GetInt() : INDEX_NONE; }
    bool overridden() const {
        return !variable || (variable->GetFlags()&ECVF_SetByMask)>ECVF_SetByGameSetting;
    }
    void apply(GraphicsQuality quality,bool lowGpu) const {
        if (!variable) return;
        static const FName tag(TEXT("Mapwar.Graphics"));
        if (quality==GraphicsQuality::Auto) {
            // Reveal the engine's current underlying value when returning to Auto.
            // Scalability or ini values may have changed since the menu was opened.
            variable->Unset(ECVF_SetByGameSetting,tag);
            if (lowGpu && (variable->GetFlags()&ECVF_SetByMask)<ECVF_SetByGameSetting && variable->GetFloat()>low)
                variable->Set(low,ECVF_SetByGameSetting,tag);
        } else if (!overridden()) {
            variable->Set(quality==GraphicsQuality::Low ? low : high,ECVF_SetByGameSetting,tag);
        }
    }
};

const auto& graphicsVariables() {
    auto& console=IConsoleManager::Get();
    static const std::array<GraphicsVariable,5> values{{
        {GraphicsOption::IndirectLight,console.FindConsoleVariable(TEXT("r.Lumen.DiffuseIndirect.Allow")),0,1},
        {GraphicsOption::Reflections,console.FindConsoleVariable(TEXT("r.Lumen.Reflections.Allow")),0,1},
        {GraphicsOption::Reflections,console.FindConsoleVariable(TEXT("r.SSR.Quality")),2,3},
        {GraphicsOption::CloudShadow,console.FindConsoleVariable(TEXT("r.VolumetricCloud.ShadowMap.MaxResolution")),256,512},
        {GraphicsOption::AntiAliasing,console.FindConsoleVariable(TEXT("r.TSR.History.ScreenPercentage")),100,200}
    }};
    return values;
}

GraphicsQuality readQuality(const FString& text) {
    for (int i=0;i<int(QualityNames.size());++i)
        if (text.Equals(QualityNames[i],ESearchCase::IgnoreCase)) return GraphicsQuality(i);
    return GraphicsQuality::Auto;
}

void loadGraphics(menu::DisplaySettings& display) {
    const auto& adapter=GRHIGlobals.GpuInfo;
    const bool forced=FParse::Param(FCommandLine::Get(),TEXT("MapwarLowGpu"));
    display.lowGpu=useLowGpuProfile(adapter.DedicatedVideoMemory,GRHISupportsRayTracing,forced);
    for (int i=0;i<int(GraphicsKeys.size());++i) {
        FString value;
        GConfig->GetString(DisplaySection,GraphicsKeys[i],value,GGameUserSettingsIni);
        display.graphics[i]=readQuality(value);
    }
    for (const auto& control:graphicsVariables()) control.apply(display.graphics[int(control.option)],display.lowGpu);
    const auto& [gi,reflections,ssr,cloud,history]=graphicsVariables();
    UE_LOG(LogMapwarDisplay,Display,TEXT("MAPWAR_GPU_PROFILE adapter=\"%s\" dedicated_mib=%llu rt_supported=%d profile=%s forced=%d lumen_gi_allowed=%d lumen_reflections_allowed=%d ssr_quality=%d cloud_shadow_max=%d tsr_history_pct=%d frame_cap=%.1f vsync=%d"),
        *adapter.AdapterName,adapter.DedicatedVideoMemory/(1024ull*1024),int(GRHISupportsRayTracing),
        display.lowGpu ? TEXT("low") : TEXT("standard"),int(forced),
        gi.value(),reflections.value(),ssr.value(),cloud.value(),history.value(),
        GEngine->GetMaxFPS(),IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"))->GetInt());
}

void applyBlur(bool enabled) {
    // A negative override restores the camera and post-process volume settings.
    static auto* amount=IConsoleManager::Get().FindConsoleVariable(TEXT("r.MotionBlur.Amount"));
    amount->Set(enabled ? -1.f : 0.f,ECVF_SetByGameSetting);
}

template<typename T>
bool saveResult(menu::DisplaySettings& display,const TCHAR* section,const TCHAR* key,T expected,T defaultValue) {
    ++display.feedbackRevision;
    display.saveFailed=!menu::verifyDisplaySave(section,key,expected,defaultValue);
    return true;
}

bool applyFrameLimit(menu::DisplaySettings& display,int limit) {
    auto* settings=GEngine->GetGameUserSettings();
    settings->SetFrameRateLimit(limit);
    GEngine->SetMaxFPS(limit);
    settings->SaveSettings();
    return saveResult(display,*settings->GetClass()->GetPathName(),TEXT("FrameRateLimit"),float(limit),0.f);
}
}

void menu::DisplaySettings::load() {
    loadGraphics(*this);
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

bool menu::DisplaySettings::graphicsOverridden(GraphicsOption option) const {
    for (const auto& control:graphicsVariables())
        if (control.option==option && control.overridden()) return true;
    return false;
}

FString menu::DisplaySettings::graphicsValue(GraphicsOption option) const {
    const auto& [gi,reflections,ssr,cloud,history]=graphicsVariables();
    auto& console=IConsoleManager::Get();
    static const auto* giMethod=console.FindConsoleVariable(TEXT("r.DynamicGlobalIlluminationMethod"));
    static const auto* reflectionMethod=console.FindConsoleVariable(TEXT("r.ReflectionMethod"));
    static const auto* lumen=console.FindConsoleVariable(TEXT("r.Lumen.Supported"));
    static const auto* hardwareLumen=console.FindConsoleVariable(TEXT("r.Lumen.HardwareRayTracing"));
    static const auto* ssgi=console.FindConsoleVariable(TEXT("r.SSGI.Quality"));
    static const auto* clouds=console.FindConsoleVariable(TEXT("r.VolumetricCloud"));
    static const auto* shadows=console.FindConsoleVariable(TEXT("r.VolumetricCloud.ShadowMap"));
    const bool lumenGI=lumen->GetBool() && giMethod->GetInt()==EDynamicGlobalIlluminationMethod::Lumen && gi.value()>0;
    switch (option) {
    case GraphicsOption::IndirectLight:
        if (lumenGI) return TEXT("Lumen");
        if (giMethod->GetInt()==EDynamicGlobalIlluminationMethod::ScreenSpace && ssgi->GetInt()>0) return TEXT("画面内");
        if (giMethod->GetInt()==EDynamicGlobalIlluminationMethod::Plugin) return TEXT("プラグイン");
        break;
    case GraphicsOption::Reflections:
        if (reflectionMethod->GetInt()==EReflectionMethod::None) break;
        if (reflectionMethod->GetInt()==EReflectionMethod::Lumen && lumen->GetBool() && reflections.value()>0 &&
            (lumenGI || (GRHISupportsRayTracingShaders && hardwareLumen->GetBool()))) return TEXT("Lumen");
        if (ssr.value()>0) return TEXT("画面内");
        break;
    case GraphicsOption::CloudShadow:
        // The outdoor sun uses UE's 512 px cloud shadow map at its default light scale of 1.
        if (clouds->GetBool() && shadows->GetBool() && cloud.value()>0)
            return FString::Printf(TEXT("%d px"),FMath::Min(512,cloud.value()));
        break;
    case GraphicsOption::AntiAliasing:
        switch (GetDefaultAntiAliasingMethod(GMaxRHIFeatureLevel)) {
        case AAM_TSR: return FString::Printf(TEXT("%d%%"),FMath::Clamp(history.value(),100,200));
        case AAM_FXAA: return TEXT("FXAA");
        case AAM_TemporalAA: return TEXT("TAA");
        case AAM_MSAA: return TEXT("MSAA");
        case AAM_SMAA: return TEXT("SMAA");
        default: break;
        }
        break;
    default: break;
    }
    return TEXT("オフ");
}

bool menu::DisplaySettings::stepFrameLimit(int direction) {
    if (!direction) return false;
    const float current=frameLimit();
    if (direction>0) {
        for (int limit:frameLimits)
            if (limit>current || !limit) return applyFrameLimit(*this,limit);
    } else {
        for (auto it=frameLimits.rbegin();it!=frameLimits.rend();++it)
            if (*it>0 && (current==0 || *it<current)) return applyFrameLimit(*this,*it);
    }
    return applyFrameLimit(*this,0);
}

bool menu::DisplaySettings::setGraphics(GraphicsOption option,GraphicsQuality quality) {
    const auto index=int(option),value=int(quality);
    if (index<0 || index>=int(GraphicsKeys.size()) || value<0 || value>=int(QualityNames.size()) || graphicsOverridden(option))
        return false;
    if (graphics[index]==quality && !saveFailed) return true;
    graphics[index]=quality;
    for (const auto& control:graphicsVariables())
        if (control.option==option) control.apply(quality,lowGpu);
    GConfig->SetString(DisplaySection,GraphicsKeys[index],QualityNames[value],GGameUserSettingsIni);
    return saveResult(*this,DisplaySection,GraphicsKeys[index],FString(QualityNames[value]),FString(QualityNames[0]));
}

bool menu::DisplaySettings::input(float x,float y,bool click,bool toggleBlur,bool nextLimit,bool toggleFps) {
    if (toggleFps || (click && fpsToggle.contains(x,y))) {
        showFps=!showFps;
        GConfig->SetBool(DisplaySection,FpsKey,showFps,GGameUserSettingsIni);
        return saveResult(*this,DisplaySection,FpsKey,showFps,true);
    }
    if (toggleBlur || (click && blurToggle.contains(x,y))) {
        motionBlur=!motionBlur;
        applyBlur(motionBlur);
        GConfig->SetBool(DisplaySection,BlurKey,motionBlur,GGameUserSettingsIni);
        return saveResult(*this,DisplaySection,BlurKey,motionBlur,true);
    }
    if (click)
        for (int i=0;i<int(frameLimits.size());++i)
            if (frameLimitButton(i).contains(x,y)) return applyFrameLimit(*this,frameLimits[i]);
    return nextLimit && stepFrameLimit(1);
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
    auto* variable=console.RegisterConsoleVariable(name,512,TEXT("GPU compatibility automation"),ECVF_Default);
    const GraphicsVariable control{GraphicsOption::CloudShadow,variable,256,512};
    control.apply(GraphicsQuality::Auto,false);
    TestEqual(TEXT("Standard Auto keeps the original value"),variable->GetInt(),512);
    control.apply(GraphicsQuality::Auto,true);
    TestEqual(TEXT("Low GPU Auto caps the engine default"),variable->GetInt(),256);
    control.apply(GraphicsQuality::High,true);
    TestEqual(TEXT("Player can increase one effect on a low GPU"),variable->GetInt(),512);
    control.apply(GraphicsQuality::Auto,true);
    TestEqual(TEXT("Returning to Auto reapplies the low GPU cap"),variable->GetInt(),256);
    control.apply(GraphicsQuality::Auto,false);
    TestEqual(TEXT("Returning to standard Auto releases the game override"),uint32(variable->GetFlags()&ECVF_SetByMask),uint32(ECVF_SetByConstructor));
    variable->Set(128,ECVF_SetByScalability);
    control.apply(GraphicsQuality::Low,false);
    TestEqual(TEXT("Manual value replaces a scalability default"),variable->GetInt(),256);
    control.apply(GraphicsQuality::Auto,true);
    TestEqual(TEXT("Auto restores a lower scalability default intact"),variable->GetInt(),128);
    variable->Set(1024,ECVF_SetBySystemSettingsIni);
    TestTrue(TEXT("Explicit system ini setting locks its effect"),control.overridden());
    control.apply(GraphicsQuality::Low,true);
    TestEqual(TEXT("Manual low respects the explicit ini override"),variable->GetInt(),1024);
    variable->Set(64,ECVF_SetByCommandline);
    control.apply(GraphicsQuality::Auto,true);
    TestEqual(TEXT("Automatic settings respect command-line overrides"),variable->GetInt(),64);
    TestTrue(TEXT("Old or malformed preferences select Auto"),
        readQuality(FString{})==GraphicsQuality::Auto && readQuality(TEXT("unknown"))==GraphicsQuality::Auto);
    console.UnregisterConsoleObject(variable,false);
    return true;
}
#endif
