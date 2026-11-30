#include "MenuUI.h"
#include "DisplaySettingsSave.h"
#include "DynamicRHI.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/IConsoleManager.h"
#include "UnrealClient.h"

namespace {
FViewport* gameViewport() {
    return GEngine->GameViewport ? GEngine->GameViewport->Viewport : nullptr;
}

IConsoleVariable* vsyncVariable() {
    static auto* value=IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"));
    return value;
}
}

FIntPoint menu::DisplaySettings::displayResolution() const {
    const auto* viewport=gameViewport();
    return viewport ? viewport->GetSizeXY() : GEngine->GetGameUserSettings()->GetScreenResolution();
}

bool menu::DisplaySettings::desktopResolution() const {
    const auto* viewport=gameViewport();
    return viewport && viewport->GetWindowMode()==EWindowMode::WindowedFullscreen;
}

void menu::DisplaySettings::refreshResolutions() {
    resolutionChoices.Reset();
    const auto* settings=GEngine->GetGameUserSettings();
    const auto& monitors=FSlateApplication::Get().GetCachedDisplayMetricsByRef().MonitorInfo;
    const int index=settings->GetClosestMonitorIndex();
    const FMonitorInfo* monitor=monitors.IsValidIndex(index) ? &monitors[index] :
        monitors.FindByPredicate([](const FMonitorInfo& item){ return item.bIsPrimary; });
    FScreenResolutionArray modes;
    if (monitor) RHIGetAvailableResolutionsForDisplay(modes,true,monitor->NativeHandle);
    else RHIGetAvailableResolutions(modes,true);

    for (const auto& mode:modes) {
        if (mode.Height>=720 && mode.Width>0)
            resolutionChoices.AddUnique(FIntPoint(mode.Width,mode.Height));
    }
    // Some remote displays and laptop panels expose only the desktop mode.
    // Windowed sizes remain usable without requesting an unsupported display mode.
    windowedResolutionFallback=resolutionChoices.Num()<2;
    if (windowedResolutionFallback) {
        const FIntPoint desktop=settings->GetDesktopResolution();
        for (FIntPoint size : {FIntPoint(960,540),FIntPoint(1280,720),FIntPoint(1600,900),FIntPoint(1920,1080)})
            if (size.X<desktop.X && size.Y<desktop.Y) resolutionChoices.AddUnique(size);
    }
    const auto current=displayResolution();
    if (current.X>0 && current.Y>0 && !desktopResolution()) resolutionChoices.AddUnique(current);
    resolutionChoices.Sort([](const FIntPoint& a,const FIntPoint& b) {
        return a.X!=b.X ? a.X<b.X : a.Y<b.Y;
    });
    // A borderless desktop is also available when the RHI cannot enumerate display modes.
    resolutionChoices.Add(FIntPoint::ZeroValue);
}

bool menu::DisplaySettings::stepResolution(int direction) {
    if (!direction) return false;
    if (resolutionChoices.IsEmpty()) refreshResolutions();
    const FIntPoint previous=displayResolution();
    auto* viewport=gameViewport();
    if (!viewport || resolutionChoices.Num()<2) return true;
    const auto oldMode=viewport->GetWindowMode();
    const int current=resolutionChoices.IndexOfByKey(desktopResolution() ? FIntPoint::ZeroValue : previous);
    const int count=resolutionChoices.Num();
    const int next=(FMath::Max(0,current)+(direction>0 ? 1 : -1)+count)%count;
    auto* settings=GEngine->GetGameUserSettings();
    const bool desktop=resolutionChoices[next]==FIntPoint::ZeroValue;
    const FIntPoint target=desktop ? settings->GetDesktopResolution() : resolutionChoices[next];
    const auto mode=desktop ? EWindowMode::WindowedFullscreen :
                    (windowedResolutionFallback || oldMode==EWindowMode::Windowed) ? EWindowMode::Windowed : EWindowMode::Fullscreen;
    ++feedbackRevision;
    saveFailed=true;
    if (target.X<=0 || target.Y<=0) return true;
    settings->SetScreenResolution(target);
    settings->SetFullscreenMode(mode);
    settings->ApplyResolutionSettings(false);
    const FIntPoint applied=displayResolution();
    if (viewport->GetWindowMode()!=mode || (!desktop && applied!=target) || applied.X<=0 || applied.Y<=0) {
        settings->SetScreenResolution(previous);
        settings->SetFullscreenMode(oldMode);
        settings->ApplyResolutionSettings(false);
        return true;
    }
    settings->SetScreenResolution(applied);
    settings->ConfirmVideoMode();
    settings->SaveSettings();
    const FString section=settings->GetClass()->GetPathName();
    const DisplaySettingsFile saved;
    saveFailed=!(saved.matches(*section,TEXT("ResolutionSizeX"),applied.X,0) &&
                 saved.matches(*section,TEXT("ResolutionSizeY"),applied.Y,0) &&
                 saved.matches(*section,TEXT("FullscreenMode"),int(mode),int(UGameUserSettings::GetDefaultWindowMode())));
    return true;
}

bool menu::DisplaySettings::vsyncEnabled() const {
    return vsyncVariable()->GetInt()!=0;
}

bool menu::DisplaySettings::setVsync(bool enabled) {
    if (vsyncEnabled()==enabled && !saveFailed) return true;
    ++feedbackRevision;
    auto* value=vsyncVariable();
    if ((value->GetFlags()&ECVF_SetByMask)>ECVF_SetByGameSetting && vsyncEnabled()!=enabled) {
        saveFailed=true;
        return true;
    }
    // Applying every scalability setting here would also reset unrelated live controls.
    if (vsyncEnabled()!=enabled) value->Set(int(enabled),ECVF_SetByGameSetting);
    auto* settings=GEngine->GetGameUserSettings();
    settings->SetVSyncEnabled(enabled);
    settings->SaveSettings();
    saveFailed=!verifyDisplaySave(*settings->GetClass()->GetPathName(),TEXT("bUseVSync"),enabled,false);
    return true;
}
