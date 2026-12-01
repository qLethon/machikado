#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Audio.h"
#include "AudioDevice.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopedCVar.h"

namespace feedbackbank_audio_tests {
using namespace gameaudio;
static_assert(JumpPad-UiSelect+1==33);
constexpr double soloGap=1.05,groupSeconds=2.1;
constexpr Effect maskedCues[]={Silent,KillConfirm,BatteryStolen,ReloadStart,UiSelect};

// Match the base gains at which the player hears each action (no streak pitch shift).
float actionGain(Effect e) {
    switch (e) {
    case UiSelect: return .35f;
    case UiConfirm: case UiBack: case UiReject: case Connected: case Disconnected:
    case Ready: case SearchFound: case TaskComplete: return .65f;
    case ReloadStart: return .75f;
    case ReloadReady: case EmptyTrigger: case SpinUp: case Overheat: case WeaponReady:
    case AirJump: case JumpPad: return .6f;
    case Jump: return .5f;
    case KillConfirm: return .95f;
    default: return .85f;
    }
}

struct Marker {
    Cue cue;
    double due;
    int group;
    double played=0;
};
}

class FExerciseFeedbackBankAudio final : public IAutomationLatentCommand {
    using Effect=gameaudio::Effect;
    using Marker=feedbackbank_audio_tests::Marker;
    AMapwarController& pc;
    FAutomationTestBase& test;
    FScopedCVar<int32> keepMix{TEXT("au.NeverDisableSubmixes"),1};
    FScopedCVar<int32> allowOffscreen{TEXT("au.DisableAppVolume"),1};
    const district::Screen originalScreen;
    const TArray<Effect> originalHistory;
    const TArray<float> originalPitches;
    const double timeout=FPlatformTime::Seconds()+150;
    const FString folder=FPaths::ProjectSavedDir()/TEXT("Audio");
    FString csv=TEXT("file,group,role,asset,gain,pitch,dispatch_s,window_end_s,onset_s,offset_s,peak_dbfs,rms_dbfs\n");
    TArray<Marker> marks;
    int pass=0,played=0;
    double origin=0,shift=0,endTime=0,warmup=0;
    bool recording=false,prepared=false;

    void begin(FAudioDevice& device) {
        using namespace gameaudio;
        using namespace feedbackbank_audio_tests;
        marks.Reset();played=0;shift=0;
        if (pass==0) {
            for (int i=UiSelect;i<=JumpPad;++i) {
                const auto e=static_cast<Effect>(i);
                marks.Add({{e,actionGain(e)},.65+(i-UiSelect)*soloGap,-1});
            }
            endTime=marks.Last().due+soloGap+.25;
        } else {
            for (int group=0;group<UE_ARRAY_COUNT(maskedCues);++group) {
                const double start=.5+group*groupSeconds;
                for (int i=0;i<14;++i) {
                    const double time=start+.15+i*.11;
                    marks.Add({{shot(district::Weapon::MachineGun,i%takesPerWeapon)},time,group});
                    if (i==7 && maskedCues[group]!=Silent) {
                        const auto e=maskedCues[group];
                        marks.Add({{e,actionGain(e)},time,group});
                    }
                }
            }
            endTime=.5+UE_ARRAY_COUNT(maskedCues)*groupSeconds;
        }
        device.StartRecording(nullptr,float(endTime+3.));
        origin=device.GetAudioTime();recording=true;
    }

    bool finish(FAudioDevice& device,double elapsed) {
        using namespace gameaudio;
        using namespace feedbackbank_audio_tests;
        float channels=0,rate=0;
        const auto& mix=device.StopRecording(nullptr,channels,rate);
        recording=false;
        if (!test.TestTrue(TEXT("A stereo master recording was captured"),channels==2 && rate>0 && mix.Num()>=2)) return false;
        const int frames=mix.Num()/2;
        const double duration=frames/double(rate);
        const FString file=pass==0 ? TEXT("FeedbackBank.wav") : TEXT("FeedbackBank-MG.wav");
        test.TestTrue(file+TEXT(" covers the complete audio-clock schedule"),FMath::Abs(duration-elapsed)<.2);
        int clipped=0;
        TArray<int16> pcm;pcm.Reserve(mix.Num());
        for (float sample:mix) {
            clipped+=FMath::Abs(sample)>=.999f;
            pcm.Add(int16(FMath::RoundToInt(32767.f*FMath::Clamp(sample,-1.f,1.f))));
        }
        TArray<uint8> wav;
        SerializeWaveFile(wav,reinterpret_cast<const uint8*>(pcm.GetData()),pcm.Num()*sizeof(int16),2,int(rate));
        IFileManager::Get().MakeDirectory(*folder,true);
        test.TestTrue(file+TEXT(" written"),FFileHelper::SaveArrayToFile(wav,*(folder/file)));
        test.TestEqual(file+TEXT(" contains no clipped samples"),clipped,0);

        // StopRecording fences the mixer; align dispatch times with the file's last captured frame.
        // Onsets in the isolated file below are measured directly from its samples.
        const auto stamp=[&](double playedAt){return FMath::Clamp(playedAt+duration-elapsed,0.,duration);};
        if (pass==1) {
            for (int group=0;group<UE_ARRAY_COUNT(maskedCues);++group) {
                const int start=marks.IndexOfByPredicate([group](const Marker& m){return m.group==group;});
                const int next=marks.IndexOfByPredicate([group](const Marker& m){return m.group==group+1;});
                const double from=stamp(marks[start].played),to=next==INDEX_NONE ? duration : stamp(marks[next].played)-.08;
                const int first=FMath::Clamp(int(from*rate),0,frames),last=FMath::Clamp(int(to*rate),first,frames);
                float peak=0;double power=0;
                for (int i=2*first;i<2*last;++i) {
                    peak=FMath::Max(peak,FMath::Abs(mix[i]));power+=double(mix[i])*mix[i];
                }
                const double meanPower=power/std::max(1,2*(last-first));
                const FString label=group==0 ? TEXT("MG_only") : UTF8_TO_TCHAR(assetName(maskedCues[group]).c_str());
                test.TestTrue(label+TEXT(" gunfire excerpt has audible master output"),peak>.01f && meanPower>1.e-6);
                csv+=FString::Printf(TEXT("%s,%s,mix,master,,,%.5f,%.5f,,,%.2f,%.2f\n"),*file,*label,from,to,
                    20.*std::log10(std::max(1.e-10,double(peak))),10.*std::log10(std::max(1.e-12,meanPower)));
            }
        }
        for (int i=0;i<marks.Num();++i) {
            const auto& m=marks[i];
            const double at=stamp(m.played);
            const FString asset=UTF8_TO_TCHAR(assetName(m.cue.effect).c_str());
            const FString group=pass==0 ? TEXT("isolated") : m.group==0 ? TEXT("MG_only") :
                UTF8_TO_TCHAR(assetName(maskedCues[m.group]).c_str());
            const bool feedback=m.cue.effect>=FirstFeedback;
            csv+=FString::Printf(TEXT("%s,%s,%s,%s,%.3f,%.4f,%.5f,"),
                *file,*group,feedback ? TEXT("cue") : TEXT("shot"),*asset,m.cue.gain,m.cue.pitch,at);
            if (pass!=0) {csv+=TEXT(",,,,\n");continue;}
            const double end=i+1<marks.Num() ? stamp(marks[i+1].played)-.08 : duration-.08;
            const int first=FMath::Clamp(int((at-.035)*rate),0,frames),last=FMath::Clamp(int(end*rate),first,frames);
            int firstAudible=-1,lastAudible=-1;
            float peak=0;double energy=0;
            for (int f=first;f<last;++f) {
                const float left=mix[2*f],right=mix[2*f+1],amp=FMath::Max(FMath::Abs(left),FMath::Abs(right));
                peak=FMath::Max(peak,amp);energy+=.5*(left*left+right*right);
                if (amp>=.001f) {if (firstAudible<0) firstAudible=f;lastAudible=f;}
            }
            const double onset=firstAudible<0 ? -1 : firstAudible/double(rate);
            const double offset=lastAudible<0 ? -1 : lastAudible/double(rate);
            test.TestTrue(asset+TEXT(" is audible in its own isolated window"),firstAudible>=0 && peak>.002f);
            test.TestTrue(asset+TEXT(" leaves a quiet gap before the next cue"),lastAudible<last-int(rate*.02f));
            csv+=FString::Printf(TEXT("%.5f,%.5f,%.5f,%.2f,%.2f\n"),end,onset,offset,
                20.*std::log10(std::max(1.e-10,double(peak))),10.*std::log10(std::max(1.e-12,energy/std::max(1,last-first))));
        }
        return true;
    }
public:
    FExerciseFeedbackBankAudio(AMapwarController& controller,FAutomationTestBase& checks)
        :pc(controller),test(checks),originalScreen(pc.Game.screen),originalHistory(pc.PlayedFeedback),originalPitches(pc.PlayedFeedbackPitch) {}
    ~FExerciseFeedbackBankAudio() override {
        if (recording) if (auto device=pc.GetWorld()->GetAudioDevice();device.IsValid()) {
            float channels=0,rate=0;device->StopRecording(nullptr,channels,rate);
        }
        pc.Game.screen=originalScreen;pc.PlayedFeedback=originalHistory;pc.PlayedFeedbackPitch=originalPitches;
    }
    bool Update() override {
        auto device=pc.GetWorld()->GetAudioDevice();
        if (!device.IsValid() || FPlatformTime::Seconds()>timeout) {
            test.AddError(TEXT("The feedback audition needs an advancing game audio mixer"));return true;
        }
        if (!prepared) {
            prepared=true;
            if (pc.Game.screen==district::Screen::Play) pc.Game.screen=district::Screen::Pause;
            warmup=device->GetAudioTime()+.6;
            return false;
        }
        if (device->GetAudioTime()<warmup) return false;
        if (!recording) {begin(*device);return false;}
        const double elapsed=device->GetAudioTime()-origin;
        if (played<marks.Num()) {
            const double due=marks[played].due;
            if (elapsed<due+shift) return false;
            // A viewport hitch may delay one action. Preserve spacing rather than stacking later shots.
            if (elapsed-due-shift>.055) shift=elapsed-due;
            do {
                auto& mark=marks[played++];
                mark.played=elapsed;
                test.TestTrue(TEXT("The audition uses a loaded cooked sound"),pc.Effects.IsValidIndex(mark.cue.effect) && pc.Effects[mark.cue.effect]!=nullptr);
                pc.PlayEffect(mark.cue);
                if (mark.cue.effect>=gameaudio::FirstFeedback) {
                    test.TestTrue(TEXT("The controller dispatched the requested logical cue"),!pc.PlayedFeedback.IsEmpty() &&
                        pc.PlayedFeedback.Last()==mark.cue.effect && !pc.PlayedFeedbackPitch.IsEmpty() && pc.PlayedFeedbackPitch.Last()==mark.cue.pitch);
                }
            } while (played<marks.Num() && marks[played].due==due);
            return false;
        }
        if (elapsed<endTime+shift) return false;
        if (!finish(*device,elapsed)) return true;
        if (++pass<2) return false;
        test.TestTrue(TEXT("Saved cue and shot positions in the stereo recordings"),
            FFileHelper::SaveStringToFile(csv,*(folder/TEXT("FeedbackBank.csv")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
        return true;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarFeedbackBankAudio,"Mapwar.Audio.FeedbackBank",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarFeedbackBankAudio::RunTest(const FString&) {
    for (const auto& world:GEngine->GetWorldContexts()) if (world.WorldType==EWorldType::Game && world.World()) {
        if (auto* pc=Cast<AMapwarController>(world.World()->GetFirstPlayerController());pc && pc->Room.Stage==ERoomStage::Offline) {
            ADD_LATENT_AUTOMATION_COMMAND(FExerciseFeedbackBankAudio(*pc,*this));return true;
        }
    }
    AddError(TEXT("An offline game world is required for the feedback bank audition"));return false;
}
#endif
