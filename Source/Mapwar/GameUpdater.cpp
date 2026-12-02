#include "GameUpdater.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace {
constexpr TCHAR ReleaseApiUrl[] = TEXT("https://api.github.com/repos/qLethon/machikado/releases/latest");
constexpr TCHAR DownloadUrlPrefix[] = TEXT("https://github.com/qLethon/machikado/releases/download/");
constexpr TCHAR ArchiveAssetName[] = TEXT("Mapwar-Online-Windows.zip");
constexpr TCHAR SidecarAssetName[] = TEXT("Mapwar-Online-Windows.zip.sha256");

FString ResolvePowerShellExe() {
    const FString SystemRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("SystemRoot"));
    if (!SystemRoot.IsEmpty()) {
        const FString Candidate = FPaths::Combine(SystemRoot, TEXT("System32/WindowsPowerShell/v1.0/powershell.exe"));
        if (FPaths::FileExists(Candidate)) return Candidate;
    }
    return TEXT("powershell.exe");
}

bool ShouldSkipAutoCheck() {
    if (GIsAutomationTesting) return true;
    const TCHAR* Cmd = FCommandLine::Get();
    if (FParse::Param(Cmd, TEXT("unattended")) ||
        FParse::Param(Cmd, TEXT("RenderOffscreen")) ||
        FParse::Param(Cmd, TEXT("MapwarNoUpdateCheck"))) {
        return true;
    }
    const FString CmdStr(Cmd);
    return CmdStr.Contains(TEXT("Automation"), ESearchCase::IgnoreCase) ||
           CmdStr.Contains(TEXT("MapwarRoom"), ESearchCase::IgnoreCase);
}
}

bool FGameUpdater::IsHexString(const FString& Text, int32 MinLen, int32 MaxLen, bool bLowercaseOnly) {
    if (Text.Len() < MinLen || Text.Len() > MaxLen) return false;
    for (TCHAR C : Text) {
        const bool bDigit = C >= TEXT('0') && C <= TEXT('9');
        const bool bLower = C >= TEXT('a') && C <= TEXT('f');
        const bool bUpper = !bLowercaseOnly && C >= TEXT('A') && C <= TEXT('F');
        if (!bDigit && !bLower && !bUpper) return false;
    }
    return true;
}

bool FGameUpdater::ParseBuildVersionCommit(const FString& BuildVersionText, FString& OutCommitPrefix, bool& bOutDevBuild) {
    OutCommitPrefix.Reset();
    bOutDevBuild = false;
    FString Trimmed = BuildVersionText;
    Trimmed.TrimStartAndEndInline();
    if (Trimmed.IsEmpty()) return false;
    if (Trimmed.EndsWith(TEXT("-dev"), ESearchCase::IgnoreCase)) {
        bOutDevBuild = true;
        Trimmed.LeftChopInline(4);
    }
    int32 PlusIndex = INDEX_NONE;
    if (!Trimmed.FindChar(TEXT('+'), PlusIndex)) return false;
    const FString Suffix = Trimmed.Mid(PlusIndex + 1);
    if (!IsHexString(Suffix, 7, 40, false)) return false;
    OutCommitPrefix = Suffix.ToLower();
    return true;
}

bool FGameUpdater::ParseReleaseMarkerJson(const FString& JsonText, FString& OutCommit, FString& OutBuiltUtc) {
    OutCommit.Reset();
    OutBuiltUtc.Reset();
    TSharedPtr<FJsonObject> Root;
    const auto Reader = TJsonReaderFactory<>::Create(JsonText);
    if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid()) return false;
    double Schema = 0;
    if (!Root->TryGetNumberField(TEXT("schema"), Schema) || Schema != 1.0) return false;
    FString Commit;
    if (!Root->TryGetStringField(TEXT("commit"), Commit) || !IsHexString(Commit, 40, 40, true)) return false;
    FString BuiltUtc;
    if (!Root->TryGetStringField(TEXT("built_utc"), BuiltUtc) || BuiltUtc.IsEmpty()) return false;
    OutCommit = Commit;
    OutBuiltUtc = BuiltUtc;
    return true;
}

bool FGameUpdater::ParseGitHubLatestReleaseJson(const FString& JsonText, FReleaseInfo& OutRelease, FString& OutError) {
    OutRelease = FReleaseInfo{};
    OutError.Reset();
    TSharedPtr<FJsonObject> Root;
    const auto Reader = TJsonReaderFactory<>::Create(JsonText);
    if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid()) {
        OutError = TEXT("リリース情報の形式が不正です");
        return false;
    }
    bool bDraft = false, bPrerelease = false;
    Root->TryGetBoolField(TEXT("draft"), bDraft);
    Root->TryGetBoolField(TEXT("prerelease"), bPrerelease);
    if (bDraft || bPrerelease) {
        OutError = TEXT("公開済みリリースが見つかりません");
        return false;
    }
    FString Tag;
    if (!Root->TryGetStringField(TEXT("tag_name"), Tag) || !Tag.StartsWith(TEXT("windows-"), ESearchCase::CaseSensitive)) {
        OutError = TEXT("リリースタグの形式が想定と異なります");
        return false;
    }
    const FString Commit = Tag.Mid(8);
    if (!IsHexString(Commit, 40, 40, true)) {
        OutError = TEXT("リリースのコミットIDが不正です");
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* Assets = nullptr;
    if (!Root->TryGetArrayField(TEXT("assets"), Assets) || !Assets) {
        OutError = TEXT("配布ファイル一覧を取得できませんでした");
        return false;
    }
    int32 ZipMatches = 0;
    FString ZipUrl, ZipDigest;
    int64 ZipSize = 0;
    bool bHasSidecar = false;
    for (const auto& Entry : *Assets) {
        const TSharedPtr<FJsonObject>* Obj = nullptr;
        if (!Entry.IsValid() || !Entry->TryGetObject(Obj) || !Obj || !Obj->IsValid()) continue;
        FString Name, State;
        (*Obj)->TryGetStringField(TEXT("name"), Name);
        (*Obj)->TryGetStringField(TEXT("state"), State);
        if (State != TEXT("uploaded")) continue;
        double SizeDouble = 0;
        (*Obj)->TryGetNumberField(TEXT("size"), SizeDouble);
        const int64 AssetSize = int64(SizeDouble);
        if (Name.Equals(ArchiveAssetName, ESearchCase::CaseSensitive)) {
            ++ZipMatches;
            ZipSize = AssetSize;
            (*Obj)->TryGetStringField(TEXT("browser_download_url"), ZipUrl);
            FString DigestField;
            if ((*Obj)->TryGetStringField(TEXT("digest"), DigestField) &&
                DigestField.StartsWith(TEXT("sha256:"), ESearchCase::IgnoreCase)) {
                const FString Hex = DigestField.Mid(7).ToLower();
                if (IsHexString(Hex, 64, 64, true)) ZipDigest = Hex;
            }
        } else if (Name.Equals(SidecarAssetName, ESearchCase::CaseSensitive) && AssetSize > 0 && AssetSize <= 1024) {
            bHasSidecar = true;
        }
    }
    if (ZipMatches != 1 || ZipSize <= 0 || !ZipUrl.StartsWith(DownloadUrlPrefix, ESearchCase::CaseSensitive)) {
        OutError = TEXT("Windows 版 ZIP が見つかりません");
        return false;
    }
    if (ZipDigest.IsEmpty() && !bHasSidecar) {
        OutError = TEXT("SHA-256 検証情報が含まれていません");
        return false;
    }
    OutRelease.Tag = Tag;
    OutRelease.Commit = Commit;
    Root->TryGetStringField(TEXT("name"), OutRelease.Name);
    FString PublishedAt;
    if (Root->TryGetStringField(TEXT("published_at"), PublishedAt) && PublishedAt.Len() >= 10) {
        OutRelease.PublishedDate = PublishedAt.Left(10);
    }
    OutRelease.DownloadUrl = ZipUrl;
    OutRelease.Sha256 = ZipDigest;
    OutRelease.SizeBytes = ZipSize;
    OutRelease.bHasSha256 = !ZipDigest.IsEmpty() || bHasSidecar;
    return true;
}

bool FGameUpdater::IsCommitUpToDate(const FString& InstalledFullCommit, const FString& BuildCommitPrefix, const FString& LatestCommit) {
    if (!IsHexString(LatestCommit, 40, 40, false)) return false;
    if (IsHexString(InstalledFullCommit, 40, 40, false)) {
        return InstalledFullCommit.Equals(LatestCommit, ESearchCase::IgnoreCase);
    }
    if (IsHexString(BuildCommitPrefix, 7, 40, false)) {
        return LatestCommit.StartsWith(BuildCommitPrefix, ESearchCase::IgnoreCase);
    }
    return false;
}

bool FGameUpdater::ParseProgressStatusJson(const FString& JsonText, FProgressSnapshot& OutProgress) {
    OutProgress = FProgressSnapshot{};
    TSharedPtr<FJsonObject> Root;
    const auto Reader = TJsonReaderFactory<>::Create(JsonText);
    if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid()) return false;
    if (!Root->TryGetStringField(TEXT("phase"), OutProgress.Phase) || OutProgress.Phase.IsEmpty()) return false;
    double Num = 0;
    if (Root->TryGetNumberField(TEXT("percent"), Num)) OutProgress.Percent = FMath::Clamp(int32(Num), 0, 100);
    if (Root->TryGetNumberField(TEXT("downloaded"), Num)) OutProgress.DownloadedBytes = FMath::Max<int64>(0, int64(Num));
    if (Root->TryGetNumberField(TEXT("total"), Num)) OutProgress.TotalBytes = FMath::Max<int64>(0, int64(Num));
    Root->TryGetStringField(TEXT("commit"), OutProgress.Commit);
    Root->TryGetStringField(TEXT("tag"), OutProgress.Tag);
    Root->TryGetStringField(TEXT("message"), OutProgress.Message);
    return true;
}

FString FGameUpdater::QuoteArg(const FString& Value) {
    FString Escaped = Value;
    Escaped.ReplaceInline(TEXT("\""), TEXT("\\\""));
    return FString::Printf(TEXT("\"%s\""), *Escaped);
}

FString FGameUpdater::FormatScriptArguments(const FString& ScriptPath, const FString& ModeArgs) {
    return FString::Printf(TEXT("-NoProfile -ExecutionPolicy Bypass -File %s %s"), *QuoteArg(ScriptPath), *ModeArgs);
}

FString FGameUpdater::LocalizeUpdaterError(const FString& RawError) {
    if (RawError.IsEmpty()) return TEXT("更新の適用に失敗しました");
    if (RawError.Contains(TEXT("SHA-256"), ESearchCase::IgnoreCase) ||
        RawError.Contains(TEXT("checksum"), ESearchCase::IgnoreCase)) {
        return TEXT("SHA-256 検証に失敗しました");
    }
    if (RawError.Contains(TEXT("offline"), ESearchCase::IgnoreCase) ||
        RawError.Contains(TEXT("Could not download"), ESearchCase::IgnoreCase)) {
        return TEXT("ダウンロードに失敗しました。通信環境を確認してください");
    }
    if (RawError.Contains(TEXT("advertised commit"), ESearchCase::IgnoreCase) ||
        RawError.Contains(TEXT("changed on GitHub"), ESearchCase::IgnoreCase)) {
        return TEXT("新しいリリースが公開されました。再確認してください");
    }
    if (RawError.Contains(TEXT("Another launcher"), ESearchCase::IgnoreCase)) {
        return TEXT("別の更新処理が進行中です");
    }
    if (RawError.Contains(TEXT("Invalid release path"), ESearchCase::IgnoreCase)) {
        return TEXT("配布アーカイブの検証に失敗しました");
    }
    return TEXT("更新処理でエラーが発生しました");
}

FString FGameUpdater::ResolveInstallRoot() {
    FString Base = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPlatformProcess::BaseDir(), TEXT("../../..")));
    FPaths::NormalizeDirectoryName(Base);
    return Base;
}

FString FGameUpdater::ResolveUpdaterScript(const FString& InInstallRoot) {
    TArray<FString> Candidates;
    if (!InInstallRoot.IsEmpty()) {
        Candidates.Add(FPaths::Combine(InInstallRoot, TEXT("Tools/Update/run_windows.ps1")));
    }
    const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    if (!ProjectDir.IsEmpty()) {
        Candidates.Add(FPaths::Combine(ProjectDir, TEXT("Tools/Update/run_windows.ps1")));
    }
    const FString LocalAppData = FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
    if (!LocalAppData.IsEmpty()) {
        Candidates.Add(FPaths::Combine(LocalAppData, TEXT("MachikadoLauncher/Windows/Tools/Update/run_windows.ps1")));
    }
    for (const FString& Candidate : Candidates) {
        if (FPaths::FileExists(Candidate)) return FPaths::ConvertRelativePathToFull(Candidate);
    }
    return {};
}

void FGameUpdater::Initialize() {
    InstallRoot = ResolveInstallRoot();
    UpdaterScriptPath = ResolveUpdaterScript(InstallRoot);

    FString VersionText;
    const FString BuildVersionPath = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("District/build-version.txt"));
    if (FFileHelper::LoadFileToString(VersionText, *BuildVersionPath)) {
        VersionText.TrimStartAndEndInline();
        CurrentVersionLabel = VersionText;
        ParseBuildVersionCommit(VersionText, BuildCommitPrefix, bDevBuild);
    }

    FString MarkerText;
    const FString MarkerPath = FPaths::Combine(InstallRoot, TEXT("machikado-release.json"));
    FString BuiltUtc;
    if (FFileHelper::LoadFileToString(MarkerText, *MarkerPath) &&
        ParseReleaseMarkerJson(MarkerText, InstalledFullCommit, BuiltUtc)) {
        bHasReleaseManifest = true;
    }
}

void FGameUpdater::Shutdown() {
    if (AliveToken.IsValid()) *AliveToken = false;
    if (ActiveRequest.IsValid()) {
        ActiveRequest->OnProcessRequestComplete().Unbind();
        ActiveRequest->CancelRequest();
        ActiveRequest.Reset();
    }
    if (State != menu::UpdateState::Restarting) {
        CleanupStagingProcess(true);
    } else if (StagingProc.IsValid()) {
        FPlatformProcess::CloseProc(StagingProc);
        StagingProc.Reset();
    }
}

void FGameUpdater::MaybeAutoCheck() {
    if (bAutoChecked || ShouldSkipAutoCheck()) return;
    bAutoChecked = true;
    CheckForUpdates(false);
}

bool FGameUpdater::IsBusy() const {
    return State == menu::UpdateState::Downloading ||
           State == menu::UpdateState::Verifying ||
           State == menu::UpdateState::Extracting ||
           State == menu::UpdateState::Restarting;
}

bool FGameUpdater::CanApply() const {
    return !UpdaterScriptPath.IsEmpty() && FPaths::FileExists(UpdaterScriptPath) &&
           LatestRelease.IsSet() && IsHexString(LatestRelease->Commit, 40, 40, true);
}

void FGameUpdater::Transition(menu::UpdateState NewState, const FString& NewMessage, bool bManual) {
    State = NewState;
    StatusMessage = NewMessage;
    bLastEventManual = bManual;
    ++Revision;
}

void FGameUpdater::CheckForUpdates(bool bManual) {
    if (State == menu::UpdateState::Checking || IsBusy()) return;
    if (ActiveRequest.IsValid()) {
        ActiveRequest->OnProcessRequestComplete().Unbind();
        ActiveRequest->CancelRequest();
        ActiveRequest.Reset();
    }
    Transition(menu::UpdateState::Checking, FString(), bManual);

    const auto Request = FHttpModule::Get().CreateRequest();
    ActiveRequest = Request;
    Request->SetVerb(TEXT("GET"));
    Request->SetURL(ReleaseApiUrl);
    Request->SetHeader(TEXT("Accept"), TEXT("application/vnd.github+json"));
    Request->SetHeader(TEXT("User-Agent"), TEXT("Machikado-Windows"));
    Request->SetTimeout(8.0f);
    Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);

    TWeakPtr<bool, ESPMode::ThreadSafe> WeakAlive = AliveToken;
    Request->OnProcessRequestComplete().BindLambda(
        [this, WeakAlive, bManual](FHttpRequestPtr Sent, FHttpResponsePtr Response, bool bSucceeded) {
            const auto Guard = WeakAlive.Pin();
            if (!Guard.IsValid() || !(*Guard) || Sent != ActiveRequest) return;
            ActiveRequest.Reset();

            if (!bSucceeded || !Response.IsValid()) {
                Transition(menu::UpdateState::Failed, TEXT("GitHub に接続できませんでした"), bManual);
                return;
            }
            const int32 Code = Response->GetResponseCode();
            if (Code != 200) {
                FString ErrorMsg = Code == 403
                    ? TEXT("GitHub の接続制限に達しました。時間をおいて再試行してください")
                    : Code == 404
                    ? TEXT("公開中の Windows リリースが見つかりませんでした")
                    : FString::Printf(TEXT("更新確認に失敗しました (HTTP %d)"), Code);
                Transition(menu::UpdateState::Failed, ErrorMsg, bManual);
                return;
            }

            FReleaseInfo Parsed;
            FString ParseError;
            if (!ParseGitHubLatestReleaseJson(Response->GetContentAsString(), Parsed, ParseError)) {
                Transition(menu::UpdateState::Failed, ParseError, bManual);
                return;
            }
            LatestRelease = Parsed;
            TotalBytes = Parsed.SizeBytes;
            DownloadedBytes = 0;
            ProgressPercent = 0;

            if (IsCommitUpToDate(InstalledFullCommit, BuildCommitPrefix, Parsed.Commit)) {
                Transition(menu::UpdateState::UpToDate, FString(), bManual);
            } else {
                const FString Note = CanApply()
                    ? TEXT("更新ファイルを検証したあと自動で再起動します")
                    : TEXT("アップデーターが見つかりません。Play-UE.cmd から起動してください");
                Transition(menu::UpdateState::Available, Note, bManual);
            }
        });

    if (!Request->ProcessRequest()) {
        Request->OnProcessRequestComplete().Unbind();
        ActiveRequest.Reset();
        Transition(menu::UpdateState::Failed, TEXT("更新確認リクエストを開始できませんでした"), bManual);
    }
}

bool FGameUpdater::StartUpdate() {
    if (IsBusy() || State == menu::UpdateState::Checking) return false;
    if (!LatestRelease.IsSet()) {
        CheckForUpdates(true);
        return true;
    }
    if (!CanApply()) {
        Transition(menu::UpdateState::Failed, TEXT("アップデーターが見つかりませんでした"), true);
        return false;
    }
    CleanupStagingProcess(false);

    const FString WorkDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Update")));
    IFileManager::Get().MakeDirectory(*WorkDir, true);
    const FString Token = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    StatusFilePath = FPaths::Combine(WorkDir, FString::Printf(TEXT("status-%s.json"), *Token));
    CancelFilePath = FPaths::Combine(WorkDir, FString::Printf(TEXT("cancel-%s.flag"), *Token));
    IFileManager::Get().Delete(*StatusFilePath, false, true, true);
    IFileManager::Get().Delete(*CancelFilePath, false, true, true);

    const FString ModeArgs = FString::Printf(
        TEXT("-StageOnly -StatusFile %s -CancelFile %s -ExpectedCommit %s"),
        *QuoteArg(StatusFilePath), *QuoteArg(CancelFilePath), *QuoteArg(LatestRelease->Commit));
    const FString FullArgs = FormatScriptArguments(UpdaterScriptPath, ModeArgs);
    const FString PowerShell = ResolvePowerShellExe();

    StagingProc = FPlatformProcess::CreateProc(*PowerShell, *FullArgs, false, true, true, nullptr, 0, nullptr, nullptr);
    if (!StagingProc.IsValid()) {
        Transition(menu::UpdateState::Failed, TEXT("更新プログラムを起動できませんでした"), true);
        return false;
    }
    ProgressPercent = 0;
    DownloadedBytes = 0;
    TotalBytes = LatestRelease->SizeBytes;
    NextPollTime = FPlatformTime::Seconds() + 0.15;
    Transition(menu::UpdateState::Downloading, FString(), true);
    return true;
}

void FGameUpdater::CancelUpdate() {
    if (State != menu::UpdateState::Downloading &&
        State != menu::UpdateState::Verifying &&
        State != menu::UpdateState::Extracting) {
        return;
    }
    if (!CancelFilePath.IsEmpty()) {
        FFileHelper::SaveStringToFile(TEXT("cancel"), *CancelFilePath);
    }
    if (LatestRelease.IsSet()) {
        Transition(menu::UpdateState::Available, TEXT("更新を中止しました"), true);
    } else {
        Transition(menu::UpdateState::Idle, FString(), true);
    }
    CleanupStagingProcess(true);
}

void FGameUpdater::OpenModal() {
    bModalOpen = true;
#if WITH_DEV_AUTOMATION_TESTS
    if (TestOverride.IsSet()) {
        TestOverride->modalOpen = true;
        return;
    }
#endif
    if (State == menu::UpdateState::Idle || State == menu::UpdateState::Failed) {
        CheckForUpdates(true);
    }
}

void FGameUpdater::CloseModal() {
    if (State == menu::UpdateState::Restarting) return;
    bModalOpen = false;
#if WITH_DEV_AUTOMATION_TESTS
    if (TestOverride.IsSet()) TestOverride->modalOpen = false;
#endif
}

void FGameUpdater::CleanupStagingProcess(bool bSignalCancel) {
    if (bSignalCancel && !CancelFilePath.IsEmpty()) {
        FFileHelper::SaveStringToFile(TEXT("cancel"), *CancelFilePath);
    }
    if (StagingProc.IsValid()) {
        FPlatformProcess::CloseProc(StagingProc);
        StagingProc.Reset();
    }
}

bool FGameUpdater::LaunchApplyAndRestart() {
    if (UpdaterScriptPath.IsEmpty() || !FPaths::FileExists(UpdaterScriptPath)) return false;
    const uint32 CurrentPid = FPlatformProcess::GetCurrentProcessId();
    FString ModeArgs = FString::Printf(
        TEXT("-ApplyStaged -WaitForPid %u -Restart -StatusFile %s"),
        CurrentPid, *QuoteArg(StatusFilePath));
    if (bHasReleaseManifest && !InstallRoot.IsEmpty()) {
        ModeArgs += FString::Printf(TEXT(" -SeedFolder %s"), *QuoteArg(InstallRoot));
    }
    const FString FullArgs = FormatScriptArguments(UpdaterScriptPath, ModeArgs);
    const FString PowerShell = ResolvePowerShellExe();
    FProcHandle ApplyProc = FPlatformProcess::CreateProc(*PowerShell, *FullArgs, true, true, true, nullptr, 0, nullptr, nullptr);
    if (!ApplyProc.IsValid()) return false;
    FPlatformProcess::CloseProc(ApplyProc);
    return true;
}

void FGameUpdater::PollStagingStatus(bool& bOutRequestQuit) {
    if (!StagingProc.IsValid()) return;

    FString JsonText;
    FProgressSnapshot Snapshot;
    const bool bHasSnapshot = !StatusFilePath.IsEmpty() &&
        FFileHelper::LoadFileToString(JsonText, *StatusFilePath) &&
        ParseProgressStatusJson(JsonText, Snapshot);

    if (bHasSnapshot) {
        if (Snapshot.TotalBytes > 0) TotalBytes = Snapshot.TotalBytes;
        DownloadedBytes = Snapshot.DownloadedBytes;
        ProgressPercent = Snapshot.Percent;

        if (Snapshot.Phase == TEXT("downloading") && State != menu::UpdateState::Downloading) {
            State = menu::UpdateState::Downloading;
        } else if (Snapshot.Phase == TEXT("verifying") && State != menu::UpdateState::Verifying) {
            State = menu::UpdateState::Verifying;
        } else if (Snapshot.Phase == TEXT("extracting") && State != menu::UpdateState::Extracting) {
            State = menu::UpdateState::Extracting;
        } else if (Snapshot.Phase == TEXT("staged")) {
            CleanupStagingProcess(false);
            if (LaunchApplyAndRestart()) {
                ProgressPercent = 100;
                Transition(menu::UpdateState::Restarting, FString(), true);
                bOutRequestQuit = true;
            } else {
                Transition(menu::UpdateState::Failed, TEXT("再起動用アップデーターを起動できませんでした"), true);
            }
            return;
        } else if (Snapshot.Phase == TEXT("cancelled")) {
            CleanupStagingProcess(false);
            Transition(LatestRelease.IsSet() ? menu::UpdateState::Available : menu::UpdateState::Idle,
                TEXT("更新を中止しました"), true);
            return;
        } else if (Snapshot.Phase == TEXT("failed")) {
            CleanupStagingProcess(false);
            Transition(menu::UpdateState::Failed, LocalizeUpdaterError(Snapshot.Message), true);
            return;
        }
    }

    if (!FPlatformProcess::IsProcRunning(StagingProc)) {
        int32 ExitCode = -1;
        FPlatformProcess::GetProcReturnCode(StagingProc, &ExitCode);
        CleanupStagingProcess(false);
        if (ExitCode == 0 && bHasSnapshot && Snapshot.Phase == TEXT("staged")) {
            if (LaunchApplyAndRestart()) {
                ProgressPercent = 100;
                Transition(menu::UpdateState::Restarting, FString(), true);
                bOutRequestQuit = true;
                return;
            }
        }
        const FString Err = bHasSnapshot && !Snapshot.Message.IsEmpty()
            ? LocalizeUpdaterError(Snapshot.Message)
            : TEXT("更新の準備が中断されました");
        Transition(menu::UpdateState::Failed, Err, true);
    }
}

void FGameUpdater::Tick(float DeltaSeconds, bool& bOutRequestQuit) {
    bOutRequestQuit = false;
    if (!StagingProc.IsValid()) return;
    const double Now = FPlatformTime::Seconds();
    if (Now < NextPollTime) return;
    NextPollTime = Now + 0.2;
    PollStagingStatus(bOutRequestQuit);
}

menu::UpdateView FGameUpdater::BuildView() const {
#if WITH_DEV_AUTOMATION_TESTS
    if (TestOverride.IsSet()) return TestOverride.GetValue();
#endif
    menu::UpdateView Out;
    Out.state = State;
    Out.modalOpen = bModalOpen;
    Out.canApply = CanApply();
    Out.progressPercent = ProgressPercent;
    Out.downloadedBytes = DownloadedBytes;
    Out.totalBytes = TotalBytes;
    if (!CurrentVersionLabel.IsEmpty()) {
        Out.currentLabel = TCHAR_TO_UTF8(*CurrentVersionLabel);
    } else if (!InstalledFullCommit.IsEmpty()) {
        Out.currentLabel = TCHAR_TO_UTF8(*InstalledFullCommit.Left(8));
    }
    if (LatestRelease.IsSet()) {
        Out.hasSha256 = LatestRelease->bHasSha256;
        const FString ShortCommit = LatestRelease->Commit.Left(8);
        Out.latestLabel = TCHAR_TO_UTF8(*ShortCommit);
        if (!LatestRelease->PublishedDate.IsEmpty()) {
            Out.latestPublished = TCHAR_TO_UTF8(*LatestRelease->PublishedDate);
        }
        if (Out.totalBytes <= 0) Out.totalBytes = LatestRelease->SizeBytes;
    }
    if (!StatusMessage.IsEmpty()) {
        Out.message = TCHAR_TO_UTF8(*StatusMessage);
    }
    return Out;
}

#if WITH_DEV_AUTOMATION_TESTS
void FGameUpdater::SetTestState(const menu::UpdateView& MockView) {
    TestOverride = MockView;
    State = MockView.state;
    bModalOpen = MockView.modalOpen;
    ++Revision;
}

void FGameUpdater::ClearTestState() {
    TestOverride.Reset();
    bModalOpen = false;
    State = menu::UpdateState::Idle;
    ++Revision;
}
#endif
