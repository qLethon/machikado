#include "MenuUI.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#if defined(PLATFORM_WINDOWS)
#include "Windows/WindowsHWrapper.h"
#else
#define NOMINMAX
#include <windows.h>
#endif

namespace {
bool saveInputOption(const std::filesystem::path& file,const wchar_t* key,int value) {
    if (file.empty()) return false;
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(),error);
    return !error && WritePrivateProfileStringW(L"Input",key,std::to_wstring(value).c_str(),file.c_str());
}
}

void menu::MouseSettings::load(const FString& path) {
    filename=path;
    saveFailed=false;
    const std::filesystem::path file(*path);
    const unsigned value = file.empty() ? standard :
        GetPrivateProfileIntW(L"Input",L"MouseSensitivityPercent",standard,file.c_str());
    percent = value >= minimum && value <= maximum ? int(value) : standard;
    holdRifleScope = !file.empty() && GetPrivateProfileIntW(L"Input",L"HoldRifleScope",0,file.c_str())==1;
}

bool menu::MouseSettings::input(Rect opener, float x, float y, bool click, bool down, bool openKey,
                                bool backKey, bool resetKey, int direction, bool toggleScopeKey, bool holdScopeKey) {
    if (!opened) {
        opened = openKey || (click && opener.contains(x,y));
        return opened;
    }
    if (backKey || (click && closeSettings.contains(x,y))) {
        close();
        return true;
    }
    if (click) dragging = sensitivityTrack.contains(x,y);
    const bool toggle=toggleScopeKey || (click && rifleToggle.contains(x,y));
    const bool hold=holdScopeKey || (click && rifleHold.contains(x,y));
    if (toggle || hold) {
        holdRifleScope=hold;
        saveFailed=!saveInputOption(*filename,L"HoldRifleScope",int(hold));
        return true;
    }
    int next = percent;
    if (resetKey || (click && resetSensitivity.contains(x,y)))
        next = standard;
    else if (dragging && (down || click)) {
        const float fraction = std::clamp((x-sensitivityTrack.x)/sensitivityTrack.w,0.f,1.f);
        next = minimum + int(std::round(fraction * (maximum-minimum)));
    } else {
        if (click && slower.contains(x,y)) --direction;
        if (click && faster.contains(x,y)) ++direction;
        next = std::clamp(percent + direction,minimum,maximum);
    }
    if (!down) dragging = false;
    if (next != percent) {
        percent = next;
        saveFailed = !saveInputOption(*filename,L"MouseSensitivityPercent",percent);
    }
    return true;
}
