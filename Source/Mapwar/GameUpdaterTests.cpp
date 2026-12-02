#include "MapwarGame.h"
#include "GameUpdater.h"
#include "MenuFeedback.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameUpdaterUnitTest, "Mapwar.Gameplay.GameUpdater",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGameUpdaterUnitTest::RunTest(const FString&) {
    // 1. Build-version & release manifest parsing.
    FString Prefix;
    bool bDev = false;
    TestTrue(TEXT("Parses release build-version commit prefix"),
        FGameUpdater::ParseBuildVersionCommit(TEXT("v2026.12.01+e1384a61"), Prefix, bDev) &&
        Prefix == TEXT("e1384a61") && !bDev);
    TestTrue(TEXT("Parses dev build-version commit prefix"),
        FGameUpdater::ParseBuildVersionCommit(TEXT("v2026.12.01+C8379A0D-dev"), Prefix, bDev) &&
        Prefix == TEXT("c8379a0d") && bDev);
    TestFalse(TEXT("Rejects malformed build-version string"),
        FGameUpdater::ParseBuildVersionCommit(TEXT("dev-local"), Prefix, bDev));

    const FString FullA = FString::ChrN(40, TEXT('a'));
    const FString FullB = FString::ChrN(40, TEXT('b'));
    const FString MarkerJson = FString::Printf(
        TEXT("{\"schema\":1,\"commit\":\"%s\",\"built_utc\":\"2026-12-01T13:24:01Z\",\"files\":[\"Mapwar.exe\"]}"), *FullA);
    FString MarkerCommit, MarkerBuilt;
    TestTrue(TEXT("Parses valid machikado-release.json"),
        FGameUpdater::ParseReleaseMarkerJson(MarkerJson, MarkerCommit, MarkerBuilt) &&
        MarkerCommit == FullA && !MarkerBuilt.IsEmpty());
    TestFalse(TEXT("Rejects invalid schema in release marker"),
        FGameUpdater::ParseReleaseMarkerJson(TEXT("{\"schema\":2,\"commit\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"built_utc\":\"2026-12-01T00:00:00Z\"}"), MarkerCommit, MarkerBuilt));

    // 2. GitHub Releases API response validation.
    const FString ShaHex = FString::ChrN(64, TEXT('4'));
    const FString ValidReleaseJson = FString::Printf(
        TEXT("{\"draft\":false,\"prerelease\":false,\"tag_name\":\"windows-%s\",\"name\":\"街角トリガー Windows · bbbbbbbb\",\"published_at\":\"2026-12-01T13:28:38Z\",\"assets\":[{\"name\":\"Mapwar-Online-Windows.zip\",\"state\":\"uploaded\",\"size\":1822069425,\"digest\":\"sha256:%s\",\"browser_download_url\":\"https://github.com/qLethon/machikado/releases/download/windows-%s/Mapwar-Online-Windows.zip\"}]}"),
        *FullB, *ShaHex, *FullB);
    FGameUpdater::FReleaseInfo Info;
    FString Error;
    TestTrue(TEXT("Accepts valid GitHub latest release with asset digest"),
        FGameUpdater::ParseGitHubLatestReleaseJson(ValidReleaseJson, Info, Error) &&
        Info.Commit == FullB && Info.SizeBytes == 1822069425LL && Info.Sha256 == ShaHex && Info.bHasSha256 &&
        Info.PublishedDate == TEXT("2026-12-01"));

    const FString SidecarOnlyJson = FString::Printf(
        TEXT("{\"draft\":false,\"prerelease\":false,\"tag_name\":\"windows-%s\",\"published_at\":\"2026-12-01T13:28:38Z\",\"assets\":[{\"name\":\"Mapwar-Online-Windows.zip\",\"state\":\"uploaded\",\"size\":1024,\"browser_download_url\":\"https://github.com/qLethon/machikado/releases/download/windows-%s/Mapwar-Online-Windows.zip\"},{\"name\":\"Mapwar-Online-Windows.zip.sha256\",\"state\":\"uploaded\",\"size\":92}]}"),
        *FullB, *FullB);
    TestTrue(TEXT("Accepts release with uploaded .sha256 sidecar"),
        FGameUpdater::ParseGitHubLatestReleaseJson(SidecarOnlyJson, Info, Error) && Info.bHasSha256 && Info.Sha256.IsEmpty());

    const FString DraftJson = FString::Printf(
        TEXT("{\"draft\":true,\"prerelease\":false,\"tag_name\":\"windows-%s\",\"assets\":[{\"name\":\"Mapwar-Online-Windows.zip\",\"state\":\"uploaded\",\"size\":100,\"digest\":\"sha256:%s\",\"browser_download_url\":\"https://github.com/qLethon/machikado/releases/download/windows-%s/Mapwar-Online-Windows.zip\"}]}"),
        *FullB, *ShaHex, *FullB);
    TestFalse(TEXT("Rejects draft release"),
        FGameUpdater::ParseGitHubLatestReleaseJson(DraftJson, Info, Error));

    const FString UntrustedUrlJson = FString::Printf(
        TEXT("{\"draft\":false,\"prerelease\":false,\"tag_name\":\"windows-%s\",\"assets\":[{\"name\":\"Mapwar-Online-Windows.zip\",\"state\":\"uploaded\",\"size\":100,\"digest\":\"sha256:%s\",\"browser_download_url\":\"https://example.com/Mapwar-Online-Windows.zip\"}]}"),
        *FullB, *ShaHex);
    TestFalse(TEXT("Rejects non-repository download URL"),
        FGameUpdater::ParseGitHubLatestReleaseJson(UntrustedUrlJson, Info, Error));

    const FString MissingChecksumJson = FString::Printf(
        TEXT("{\"draft\":false,\"prerelease\":false,\"tag_name\":\"windows-%s\",\"assets\":[{\"name\":\"Mapwar-Online-Windows.zip\",\"state\":\"uploaded\",\"size\":100,\"browser_download_url\":\"https://github.com/qLethon/machikado/releases/download/windows-%s/Mapwar-Online-Windows.zip\"}]}"),
        *FullB, *FullB);
    TestFalse(TEXT("Rejects release without SHA-256 digest or sidecar"),
        FGameUpdater::ParseGitHubLatestReleaseJson(MissingChecksumJson, Info, Error));

    // 3. Commit comparison.
    TestTrue(TEXT("Matches exact 40-char installed commit"),
        FGameUpdater::IsCommitUpToDate(FullA, TEXT("bbbbbbbb"), FullA));
    TestFalse(TEXT("Detects newer commit against installed manifest"),
        FGameUpdater::IsCommitUpToDate(FullA, TEXT("bbbbbbbb"), FullB));
    TestTrue(TEXT("Matches 8-char build-version prefix when manifest absent"),
        FGameUpdater::IsCommitUpToDate(FString(), TEXT("bbbbbbbb"), FullB));
    TestFalse(TEXT("Detects mismatch on 8-char build-version prefix"),
        FGameUpdater::IsCommitUpToDate(FString(), TEXT("aaaaaaaa"), FullB));

    // 4. Progress status JSON parsing & error localization.
    FGameUpdater::FProgressSnapshot Progress;
    TestTrue(TEXT("Parses staging progress status JSON"),
        FGameUpdater::ParseProgressStatusJson(
            TEXT("{\"phase\":\"downloading\",\"percent\":42,\"downloaded\":765432100,\"total\":1822069425,\"commit\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\"}"),
            Progress) &&
        Progress.Phase == TEXT("downloading") && Progress.Percent == 42 && Progress.DownloadedBytes == 765432100LL);
    TestTrue(TEXT("Localizes SHA-256 verification error"),
        FGameUpdater::LocalizeUpdaterError(TEXT("The Windows ZIP did not pass SHA-256 verification.")).Contains(TEXT("SHA-256")));

    // 5. Nonverbal UI verification across all update states (without relying on text or color).
    using menu::Glyph;
    using menu::Rect;
    using menu::UpdateState;
    struct Mark { Rect rect; Glyph glyph; };
    std::vector<Mark> marks;
    menu::Canvas ui{
        [](Rect, menu::Ink){},
        [](float, float, float, const char*, menu::Ink){},
        -1, -1,
        [](Rect, int, menu::Ink){},
        [&](Rect r, Glyph g, menu::Ink){ marks.push_back({r, g}); },
        [](Rect, int, int){}
    };
    const auto inside = [](Rect control, Rect art) {
        return art.w > 0 && art.h > 0 && control.contains(art.x, art.y) &&
               art.x + art.w <= control.x + control.w && art.y + art.h <= control.y + control.h;
    };
    const auto hasGlyph = [&](Rect control, Glyph g) {
        return std::any_of(marks.begin(), marks.end(), [&](const Mark& m) {
            return m.glyph == g && inside(control, m.rect);
        });
    };

    menu::UpdateView view;
    view.currentLabel = "v2026.12.01+c8379a0d";
    view.latestLabel = "e1384a61";
    view.canApply = true;
    view.hasSha256 = true;
    view.totalBytes = 1822069425LL;

    view.state = UpdateState::Available;
    marks.clear();
    ui.startMenu("", view.currentLabel.c_str(), "Player", 1, 0.f, 0, 0, &view);
    TestTrue(TEXT("Title update trigger displays Download glyph inside its clickable rect when update is available"),
        hasGlyph(menu::updateStart, Glyph::Download));

    marks.clear();
    ui.updateModal(view);
    TestTrue(TEXT("Available update modal distinguishes apply (Download), recheck (Retry) and back (Back) by shape"),
        hasGlyph(menu::updatePrimary, Glyph::Download) &&
        hasGlyph(menu::updateSecondary, Glyph::Retry) &&
        hasGlyph(menu::updateClose, Glyph::Back));

    view.state = UpdateState::UpToDate;
    marks.clear();
    ui.startMenu("", view.currentLabel.c_str(), "Player", 1, 0.f, 0, 0, &view);
    TestTrue(TEXT("Up-to-date title trigger displays Check glyph inside its rect"),
        hasGlyph(menu::updateStart, Glyph::Check));

    view.state = UpdateState::Checking;
    marks.clear();
    ui.startMenu("", view.currentLabel.c_str(), "Player", 1, 0.f, 0, 0, &view);
    TestTrue(TEXT("Checking title trigger displays Waiting glyph inside its rect"),
        hasGlyph(menu::updateStart, Glyph::Waiting));

    view.state = UpdateState::Verifying;
    marks.clear();
    ui.startMenu("", view.currentLabel.c_str(), "Player", 1, 0.f, 0, 0, &view);
    TestTrue(TEXT("Verifying title trigger displays Shield glyph inside its rect"),
        hasGlyph(menu::updateStart, Glyph::Shield));

    marks.clear();
    ui.updateModal(view);
    TestTrue(TEXT("Active update modal exposes Cancel (Close) in secondary button"),
        hasGlyph(menu::updateSecondary, Glyph::Close));

    view.state = UpdateState::Failed;
    marks.clear();
    ui.startMenu("", view.currentLabel.c_str(), "Player", 1, 0.f, 0, 0, &view);
    TestTrue(TEXT("Failed title trigger displays Warning glyph inside its rect"),
        hasGlyph(menu::updateStart, Glyph::Warning));

    marks.clear();
    ui.updateModal(view);
    TestTrue(TEXT("Failed update modal exposes Retry primary and Back secondary glyphs"),
        hasGlyph(menu::updatePrimary, Glyph::Retry) && hasGlyph(menu::updateSecondary, Glyph::Back));

    // 6. MenuFeedback audio/toast transitions (no spam on silent auto-checks).
    menufeedback::Tracker tracker;
    menufeedback::Snapshot snap;
    tracker.update(snap, 0.1f);
    snap.updateRevision = 1;
    snap.updateState = UpdateState::UpToDate;
    snap.updateManual = false;
    TestEqual(TEXT("Silent startup up-to-date check plays no sound"),
        int(tracker.update(snap, 0.1f)), int(gameaudio::Silent));

    snap.updateRevision = 2;
    snap.updateState = UpdateState::Failed;
    snap.updateManual = false;
    snap.updateModal = false;
    TestEqual(TEXT("Silent startup offline failure does not buzz or spam"),
        int(tracker.update(snap, 0.1f)), int(gameaudio::Silent));

    snap.updateRevision = 3;
    snap.updateState = UpdateState::Available;
    snap.updateManual = false;
    TestEqual(TEXT("Discovering a new release triggers completion feedback"),
        int(tracker.update(snap, 0.1f)), int(gameaudio::TaskComplete));

    snap.updateModal = true;
    TestEqual(TEXT("Opening update modal triggers select sound"),
        int(tracker.update(snap, 0.1f)), int(gameaudio::UiSelect));

    snap.updateRevision = 4;
    snap.updateState = UpdateState::UpToDate;
    snap.updateManual = true;
    TestEqual(TEXT("Manual up-to-date check triggers confirm sound"),
        int(tracker.update(snap, 0.2f)), int(gameaudio::UiConfirm));

    snap.updateRevision = 5;
    snap.updateState = UpdateState::Failed;
    snap.updateManual = true;
    TestEqual(TEXT("Manual check failure triggers reject sound"),
        int(tracker.update(snap, 0.2f)), int(gameaudio::UiReject));

    return true;
}

class FReviewGameUpdaterUI final : public IAutomationLatentCommand {
    AMapwarController& PC;
    FAutomationTestBase& Test;
    int Step = 0;
    bool bPosed = false;
    double Next = 0;
    FString ShotPath;

    void PoseView(menu::UpdateState State, bool bModal, int Percent = 0, int64 Downloaded = 0, const char* Msg = "") {
        menu::UpdateView V;
        V.state = State;
        V.modalOpen = bModal;
        V.canApply = true;
        V.hasSha256 = true;
        V.progressPercent = Percent;
        V.downloadedBytes = Downloaded;
        V.totalBytes = 1822069425LL;
        V.currentLabel = "v2026.12.01+c8379a0d";
        V.latestLabel = "e1384a61";
        V.latestPublished = "2026-12-01";
        V.message = Msg;
        PC.Updater.SetTestState(V);
    }

    void Restore() {
        PC.Updater.ClearTestState();
        PC.MouseSettings.close();
        PC.Game.screen = district::Screen::Start;
        PC.SwitchInput();
    }

public:
    FReviewGameUpdaterUI(AMapwarController& Controller, FAutomationTestBase& Checks)
        : PC(Controller), Test(Checks) {}

    bool Update() override {
        static const TCHAR* const Shots[] = {
            TEXT("Updater-Title-Available"),
            TEXT("Updater-Modal-Available"),
            TEXT("Updater-Modal-Downloading"),
            TEXT("Updater-Modal-Verifying"),
            TEXT("Updater-Modal-Failed"),
            TEXT("Updater-Settings-Available")
        };
        const double Now = FPlatformTime::Seconds();
        if (!bPosed) {
            PC.Game.screen = district::Screen::Start;
            PC.ProfileOpen = false;
            PC.EquipmentOpen = false;
            PC.MouseSettings.close();
            switch (Step) {
            case 0:
                PoseView(menu::UpdateState::Available, false, 0, 0, "更新ファイルを検証したあと自動で再起動します");
                // Verify click hit-test on title update trigger opens the modal cleanly.
                Test.TestTrue(TEXT("Clicking title update trigger opens the update modal"),
                    PC.UpdateMenuInput(menu::updateStart.x + 12.f, menu::updateStart.y + 12.f, true) &&
                    PC.Updater.IsModalOpen());
                // Close back to capture the Title bar with the available badge.
                Test.TestTrue(TEXT("Clicking modal close returns to title"),
                    PC.UpdateMenuInput(menu::updateClose.x + 12.f, menu::updateClose.y + 12.f, true) &&
                    !PC.Updater.IsModalOpen());
                PoseView(menu::UpdateState::Available, false, 0, 0, "更新ファイルを検証したあと自動で再起動します");
                break;
            case 1:
                PoseView(menu::UpdateState::Available, true, 0, 0, "更新ファイルを検証したあと自動で再起動します");
                break;
            case 2:
                PoseView(menu::UpdateState::Downloading, true, 42, 765432100LL, "");
                break;
            case 3:
                PoseView(menu::UpdateState::Verifying, true, 100, 1822069425LL, "");
                break;
            case 4:
                PoseView(menu::UpdateState::Failed, true, 0, 0, "SHA-256 検証に失敗しました");
                break;
            case 5:
                PC.MouseSettings.opened = true;
                PoseView(menu::UpdateState::Available, false, 0, 0, "");
                break;
            }
            bPosed = true;
            Next = Now + 0.30;
            return false;
        }
        if (Now < Next) return false;
        if (ShotPath.IsEmpty()) {
            const bool bNoText = FParse::Param(FCommandLine::Get(), TEXT("MapwarVisualNoText"));
            ShotPath = FPaths::ScreenShotDir() / (FString(Shots[Step]) + (bNoText ? TEXT("NoText.png") : TEXT(".png")));
            FScreenshotRequest::RequestScreenshot(ShotPath, true, false);
            Next = Now + 0.1;
            return false;
        }
        if (FScreenshotRequest::IsScreenshotRequested()) {
            if (Now - Next < 5.0) return false;
            Test.AddError(TEXT("Updater UI screenshot timed out: ") + ShotPath);
            Restore();
            return true;
        }
        Test.TestTrue(ShotPath, IFileManager::Get().FileSize(*ShotPath) > 0);
        ShotPath.Reset();
        bPosed = false;
        if (++Step < UE_ARRAY_COUNT(Shots)) return false;
        Restore();
        return true;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameUpdaterVisualTest, "Mapwar.Visual.GameUpdater",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGameUpdaterVisualTest::RunTest(const FString&) {
    UWorld* World = nullptr;
    for (const FWorldContext& Context : GEngine->GetWorldContexts()) {
        if (Context.WorldType == EWorldType::Game || Context.WorldType == EWorldType::PIE) {
            World = Context.World();
            break;
        }
    }
    auto* PC = World ? Cast<AMapwarController>(World->GetFirstPlayerController()) : nullptr;
    if (!TestNotNull(TEXT("Updater visual test requires a live Mapwar controller"), PC)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FReviewGameUpdaterUI(*PC, *this));
    return true;
}
#endif
