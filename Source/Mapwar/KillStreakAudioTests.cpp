#include "MapwarGame.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Audio.h"
#include "AudioDevice.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopedCVar.h"
#include "UnrealClient.h"

class FExerciseKillStreakAudio final : public IAutomationLatentCommand {
    AMapwarController& pc;
    FAutomationTestBase& test;
    district::Round original;
    FString originalFolder;
    int originalRound,step=0;
    double next=0;
    bool started=false,recording=false;
    FScopedCVar<int32> keepMix{TEXT("au.NeverDisableSubmixes"),1};
    FScopedCVar<int32> recordUnfocused{TEXT("au.DisableAppVolume"),1};

    void clearHistory() {
        pc.PlayedFeedback.Reset();
        pc.PlayedFeedbackPitch.Reset();
    }
    void resetTrackers() {
        pc.BattleFeedback.reset();
        pc.WeaponFeedback.reset();
        pc.MenuFeedback={};
        pc.KillFeedback.reset();
        pc.KillFeedbackRound=pc.KillFeedbackLife=INDEX_NONE;
    }
    bool eliminate(district::Runner& shooter,district::Runner& victim) {
        victim.protection=0;
        return pc.Game.hurt(shooter,&victim,district::maxHealth,pc.Game.soloPlayers(),district::Weapon::Rifle,victim.player);
    }
    void killBot(int index,int expected) {
        auto& game=pc.Game;
        test.TestTrue(TEXT("The simulated rifle causes an actual elimination"),eliminate(game,game.bots[index]));
        test.TestEqual(TEXT("Actual consecutive eliminations in this life"),game.lifeKills,expected);
    }
    void checkPlayback() {
        test.TestEqual(TEXT("Every played feedback effect has exactly one runtime pitch"),
            pc.PlayedFeedback.Num(),pc.PlayedFeedbackPitch.Num());
        TArray<float> pitches;
        const int count=FMath::Min(pc.PlayedFeedback.Num(),pc.PlayedFeedbackPitch.Num());
        for (int i=0;i<count;++i) if (pc.PlayedFeedback[i]==gameaudio::KillConfirm) pitches.Add(pc.PlayedFeedbackPitch[i]);
        constexpr int semitones[]={0,2,4,5,7,9,11,12,0,2,4};
        test.TestEqual(TEXT("Eight consecutive kills, a post-respawn kill and two simultaneous kills all play once"),
            pitches.Num(),int(UE_ARRAY_COUNT(semitones)));
        for (int i=0;i<FMath::Min(pitches.Num(),int(UE_ARRAY_COUNT(semitones)));++i) {
            const float expected=FMath::Pow(2.f,semitones[i]/12.f);
            test.TestTrue(FString::Printf(TEXT("Played kill #%d has the expected pitch %.5f (actual %.5f)"),i+1,expected,pitches[i]),
                FMath::IsNearlyEqual(expected,pitches[i],.0001f));
        }
    }
    void saveMaster(FAudioDevice& device) {
        float channels=0,rate=0;
        const auto& mix=device.StopRecording(nullptr,channels,rate);
        recording=false;
        if (!test.TestTrue(TEXT("The real game master mixer returned PCM frames"),channels>=1 && rate>0 && !mix.IsEmpty())) return;
        TArray<int16> pcm;pcm.Reserve(mix.Num());
        int clipped=0;
        double energy=0;
        float peak=0;
        for (float sample:mix) {
            peak=FMath::Max(peak,FMath::Abs(sample));
            energy+=double(sample)*sample;
            clipped+=FMath::Abs(sample)>=.999f;
            pcm.Add(int16(FMath::RoundToInt(32767.f*FMath::Clamp(sample,-1.f,1.f))));
        }
        test.TestTrue(TEXT("Master recording contains an audible signal"),peak>.01f && energy>1);
        test.TestEqual(TEXT("No samples in the streak audition clip"),clipped,0);
        TArray<uint8> wav;
        SerializeWaveFile(wav,reinterpret_cast<const uint8*>(pcm.GetData()),pcm.Num()*sizeof(int16),int(channels),int(rate));
        const FString folder=FPaths::ProjectSavedDir()/TEXT("Audio");
        test.TestTrue(TEXT("The complete master recording is saved as KillStreak.wav"),
            IFileManager::Get().MakeDirectory(*folder,true) && FFileHelper::SaveArrayToFile(wav,*(folder/TEXT("KillStreak.wav"))));
        test.AddInfo(FString::Printf(TEXT("Master %.2fs, %d Hz, %d channels, peak %.4f, clipped %d"),
            mix.Num()/double(rate*channels),int(rate),int(channels),peak,clipped));
    }
public:
    FExerciseKillStreakAudio(AMapwarController& controller,FAutomationTestBase& report)
        :pc(controller),test(report),original(controller.Game),originalFolder(controller.DistrictFolder),originalRound(controller.FeedbackSoloRound) {}
    bool Update() override {
        const double now=FPlatformTime::Seconds();
        if (now<next || FScreenshotRequest::IsScreenshotRequested()) return false;
        auto& game=pc.Game;
        auto device=pc.GetWorld()->GetAudioDevice();
        if (!device.IsValid()) {test.AddError(TEXT("The kill streak audition requires a real mixer device"));return true;}
        next=now+.5;
        if (step>=2 && step<=9) {
            const int streak=step-1;
            killBot((streak-1)%2,streak);
            pc.UpdateInteractionFeedback(0,district::Screen::Play);
            if (streak==8) next=now+.18;
            ++step;
            return false;
        }
        switch (step++) {
        case 0:
            started=true;
            resetTrackers();clearHistory();
            game.screen=district::Screen::Map;
            game.mode=district::Mode::FreeForAll;game.killLimit=30;
            pc.UpdateInteractionFeedback(0,district::Screen::Map);
            game.start(0,0);game.nextBotShot={10000,10000};
            pc.SwitchInput();pc.UpdateCamera();
            pc.UpdateInteractionFeedback(0,district::Screen::Map);
            next=now+.8; // Allow the match-start cue to finish before recording.
            break;
        case 1:
            clearHistory();device->StartRecording(nullptr,12.f);recording=true;
            next=now+.25;
            break;
        case 10:
            FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/TEXT("KillStreak-8.png"),true,false);
            break;
        case 11: {
            const int life=game.respawns;
            test.TestTrue(TEXT("A bot really eliminates and respawns the local player"),eliminate(game.bots[0],game));
            test.TestTrue(TEXT("Death resets the personal streak"),game.respawns==life+1 && game.lifeKills==0);
            pc.UpdateInteractionFeedback(0,district::Screen::Play);
            break;
        }
        case 12:
            killBot(0,1);
            pc.UpdateInteractionFeedback(0,district::Screen::Play);
            break;
        case 13:
            // Both hits enter the same game frame and pass through one controller dispatch.
            killBot(0,2);killBot(1,3);
            pc.UpdateInteractionFeedback(0,district::Screen::Play);
            break;
        case 14:
            FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/TEXT("KillStreak-3.png"),true,false);
            break;
        default:
            checkPlayback();saveMaster(*device.GetAudioDevice());
            return true;
        }
        return false;
    }
    ~FExerciseKillStreakAudio() override {
        if (!started || !IsValid(&pc) || !pc.GetWorld()) return;
        if (recording) if (auto device=pc.GetWorld()->GetAudioDevice();device.IsValid()) {
            float c=0,r=0;device->StopRecording(nullptr,c,r);
        }
        if (pc.DistrictFolder!=originalFolder) pc.InstallDistrict(originalFolder);
        pc.Game=original;pc.FeedbackSoloRound=originalRound;
        resetTrackers();clearHistory();pc.SwitchInput();pc.UpdateCamera();
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarKillStreakAudio,"Mapwar.Audio.KillStreak",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarKillStreakAudio::RunTest(const FString&) {
    FString isolated;
    if (!FParse::Value(FCommandLine::Get(),TEXT("UserDir="),isolated) || isolated.IsEmpty()) {
        AddError(TEXT("The kill streak audition requires an isolated user directory"));return false;
    }
    for (const auto& context:GEngine->GetWorldContexts()) if (context.WorldType==EWorldType::Game && context.World())
        if (auto* pc=Cast<AMapwarController>(context.World()->GetFirstPlayerController())) {
            if (pc->Room.Stage!=ERoomStage::Offline) {AddError(TEXT("The streak audition needs a solo session"));return false;}
            ADD_LATENT_AUTOMATION_COMMAND(FExerciseKillStreakAudio(*pc,*this));return true;
        }
    return false;
}
#endif
