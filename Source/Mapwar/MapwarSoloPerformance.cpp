#include "MapwarGame.h"
#include "ProfilingDebugging/CsvProfiler.h"

#if WITH_DEV_AUTOMATION_TESTS && CSV_PROFILER
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

// Record wall-clock frames without profiler instrumentation first. Then repeat
// the same two camera turns with GPU pass timings enabled for attribution.
class FMeasureSoloFrames final : public IAutomationLatentCommand {
    AMapwarController& pc;
    FAutomationTestBase& test;
    FString directory;
    int pass=0;
    double start=0,previous=0;
    bool recording=false;
    TArray<double> frames;
    TSharedFuture<FString> written;
    IConsoleVariable* gpuStats=IConsoleManager::Get().FindConsoleVariable(TEXT("r.GPUCsvStatsEnabled"));
    int priorStats=gpuStats->GetInt();
    float priorLimit=GEngine->GetMaxFPS();
    bool priorChase;
public:
    FMeasureSoloFrames(AMapwarController& controller,FAutomationTestBase& checks,FString output)
        : pc(controller),test(checks),directory(MoveTemp(output)),priorChase(controller.ChaseView) {}
    bool Update() override {
        if (pass==2) {
            if (!written.IsReady()) return false;
            gpuStats->SetWithCurrentPriority(priorStats);
            GEngine->SetMaxFPS(priorLimit);
            pc.ChaseView=priorChase;
            pc.Game.screen=district::Screen::Start;
            pc.SwitchInput();
            return true;
        }
        const double now=FPlatformTime::Seconds();
        if (!start) {
            if (!pass) {
                const bool scan=FParse::Param(FCommandLine::Get(),TEXT("MapwarSoloScanRoom"));
                if (scan && !pc.InstallDistrict(FPaths::ProjectContentDir()/TEXT("District/ScanRoom"))) {
                    test.AddError(TEXT("Failed to load the packaged scan room"));
                    return true;
                }
                const district::Point spawn=scan ? pc.Game.mapStart : district::Point{39,-35,0};
                pc.Game.mode=district::Mode::Explore;
                pc.Game.start(spawn.x,spawn.y);
                pc.ChaseView=!FParse::Param(FCommandLine::Get(),TEXT("MapwarSoloFirstPerson"));
                pc.Game.pitch=0;
                pc.SwitchInput();
                GEngine->SetMaxFPS(0);
                const auto size=GEngine->GameViewport->Viewport->GetSizeXY();
                test.AddInfo(FString::Printf(TEXT("SOLOPERF %s %s %dx%d cap %.0f vsync %d"),
                    scan ? TEXT("scan room") : TEXT("street"),pc.ChaseView ? TEXT("third person") : TEXT("first person"),
                    size.X,size.Y,GEngine->GetMaxFPS(),
                    IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"))->GetInt()));
            }
            gpuStats->SetWithCurrentPriority(pass);
            start=now;
        }
        constexpr double orbit=4.;
        const double elapsed=now-start;
        pc.Game.yaw=FMath::UnwindRadians(float(district::pi*(.5+2.*elapsed/orbit)));
        if (elapsed<orbit*2) return false;
        if (!recording) {
            if (pass) FCsvProfiler::Get()->BeginCapture(-1,directory,TEXT("solo-gpu.csv"));
            recording=true;
        } else if (!pass) {
            frames.Add((now-previous)*1000.);
        }
        previous=now;
        if (elapsed<orbit*4) return false;
        if (pass) {
            written=FCsvProfiler::Get()->EndCapture();
        } else {
            frames.Sort();
            double total=0;
            for (double ms:frames) total+=ms;
            const int n=frames.Num();
            if (!test.TestTrue(TEXT("Captured solo gameplay frames"),n>0)) {
                gpuStats->SetWithCurrentPriority(priorStats);
                GEngine->SetMaxFPS(priorLimit);
                pc.ChaseView=priorChase;
                pc.Game.screen=district::Screen::Start; pc.SwitchInput(); return true;
            }
            test.AddInfo(FString::Printf(TEXT("SOLOPERF uninstrumented %d frames, %.1f FPS, mean %.2f ms, p99 %.2f ms"),
                n,1000.*n/total,total/n,frames[FMath::CeilToInt(.99*n)-1]));
        }
        ++pass; start=0; recording=false;
        return false;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarSoloPerformance,"Mapwar.Live.SoloPerformance",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarSoloPerformance::RunTest(const FString&) {
    FString report;
    if (!FParse::Value(FCommandLine::Get(),TEXT("ReportExportPath="),report)) {
        AddError(TEXT("Run through Play-UE.cmd -Test -Suite Mapwar.Live.SoloPerformance"));
        return false;
    }
    auto* pc=Cast<AMapwarController>(GEngine->GameViewport->GetWorld()->GetFirstPlayerController());
    if (!TestNotNull(TEXT("Solo player"),pc)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FMeasureSoloFrames(*pc,*this,FPaths::GetPath(report)));
    return true;
}
#endif
