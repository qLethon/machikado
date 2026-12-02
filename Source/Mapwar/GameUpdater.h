#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IHttpRequest.h"
#include "MenuUI.h"

class FGameUpdater {
public:
    struct FReleaseInfo {
        FString Tag;
        FString Commit;
        FString Name;
        FString PublishedDate;
        FString DownloadUrl;
        FString Sha256;
        int64 SizeBytes = 0;
        bool bHasSha256 = false;
    };

    struct FProgressSnapshot {
        FString Phase;
        int32 Percent = 0;
        int64 DownloadedBytes = 0;
        int64 TotalBytes = 0;
        FString Commit;
        FString Tag;
        FString Message;
    };

    void Initialize();
    void Shutdown();
    void MaybeAutoCheck();
    void CheckForUpdates(bool bManual);
    bool StartUpdate();
    void CancelUpdate();
    void OpenModal();
    void CloseModal();
    void Tick(float DeltaSeconds, bool& bOutRequestQuit);

    bool IsModalOpen() const { return bModalOpen; }
    bool IsBusy() const;
    bool CanApply() const;
    menu::UpdateState GetState() const { return State; }
    uint32 GetRevision() const { return Revision; }
    bool WasManualEvent() const { return bLastEventManual; }
    menu::UpdateView BuildView() const;

    // Pure helpers exposed for unit testing.
    static bool IsHexString(const FString& Text, int32 MinLen, int32 MaxLen, bool bLowercaseOnly = false);
    static bool ParseBuildVersionCommit(const FString& BuildVersionText, FString& OutCommitPrefix, bool& bOutDevBuild);
    static bool ParseReleaseMarkerJson(const FString& JsonText, FString& OutCommit, FString& OutBuiltUtc);
    static bool ParseGitHubLatestReleaseJson(const FString& JsonText, FReleaseInfo& OutRelease, FString& OutError);
    static bool IsCommitUpToDate(const FString& InstalledFullCommit, const FString& BuildCommitPrefix, const FString& LatestCommit);
    static bool ParseProgressStatusJson(const FString& JsonText, FProgressSnapshot& OutProgress);
    static FString FormatScriptArguments(const FString& ScriptPath, const FString& ModeArgs);
    static FString LocalizeUpdaterError(const FString& RawError);

#if WITH_DEV_AUTOMATION_TESTS
    void SetTestState(const menu::UpdateView& MockView);
    void ClearTestState();
#endif

private:
    void Transition(menu::UpdateState NewState, const FString& NewMessage = FString(), bool bManual = false);
    void PollStagingStatus(bool& bOutRequestQuit);
    bool LaunchApplyAndRestart();
    void CleanupStagingProcess(bool bSignalCancel);
    static FString ResolveInstallRoot();
    static FString ResolveUpdaterScript(const FString& InstallRoot);
    static FString QuoteArg(const FString& Value);

    TSharedPtr<bool, ESPMode::ThreadSafe> AliveToken = MakeShared<bool, ESPMode::ThreadSafe>(true);
    FHttpRequestPtr ActiveRequest;
    FProcHandle StagingProc;
    FString StatusFilePath;
    FString CancelFilePath;
    double NextPollTime = 0.0;
    bool bAutoChecked = false;
    bool bModalOpen = false;
    bool bHasReleaseManifest = false;
    bool bDevBuild = false;
    bool bLastEventManual = false;
    menu::UpdateState State = menu::UpdateState::Idle;
    uint32 Revision = 0;

    FString InstallRoot;
    FString UpdaterScriptPath;
    FString CurrentVersionLabel;
    FString InstalledFullCommit;
    FString BuildCommitPrefix;
    FString StatusMessage;

    TOptional<FReleaseInfo> LatestRelease;
    int32 ProgressPercent = 0;
    int64 DownloadedBytes = 0;
    int64 TotalBytes = 0;

#if WITH_DEV_AUTOMATION_TESTS
    TOptional<menu::UpdateView> TestOverride;
#endif
};
