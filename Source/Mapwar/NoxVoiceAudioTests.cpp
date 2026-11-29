#include "MapwarGame.h"
#include "NoxVoiceUI.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Audio.h"
#include "AudioDevice.h"
#include "Components/AudioComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopedCVar.h"
#include "Sound/SoundWave.h"
#include "UnrealClient.h"

class FExerciseNoxVoice final : public IAutomationLatentCommand {
    AMapwarController& pc;
    FAutomationTestBase& test;
    district::Round original;
    int originalCharacter;
    bool bank,prepared=false,recording=false;
    int step=0,line=0,group=0,shot=0;
    double next=0,origin=0,nextShot=0,groupStart=0;
    bool called=false;
    struct Mark {int line;double at;FString kind;};
    TArray<Mark> marks;
    FScopedCVar<int32> keepMix{TEXT("au.NeverDisableSubmixes"),1};
    FScopedCVar<int32> keepUnfocused{TEXT("au.DisableAppVolume"),1};
    int local() const {return pc.Room.LocalId>=0 ? pc.Room.LocalId : 0;}
    void tap(FKey key) {
        for (auto event:{IE_Pressed,IE_Released}) pc.InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,
            FInputDeviceId::CreateFromInternalId(0),key,event,FPlatformTime::Cycles64()));
    }
    void photo(const TCHAR* name) {
        const bool noText=FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"));
        FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/
            (FString(name)+(noText ? TEXT("-NoText.png") : TEXT(".png"))),true,false);
    }
    bool heard(noxvoice::Cue cue) const {
        return pc.PlayedNoxVoice.ContainsByPredicate([cue](const auto& p){return noxvoice::valid(p.line) && noxvoice::bank[p.line].cue==cue;});
    }
    void initialize() {
        pc.MouseSettings.close();pc.EquipmentOpen=pc.ProfileOpen=false;pc.Bindings.Close();
        pc.ChooseCharacter(2);
        auto& g=pc.Game;
        g.screen=district::Screen::Map;g.mode=bank ? district::Mode::Explore : district::Mode::FreeForAll;g.killLimit=30;
        g.start(g.mapStart.x,g.mapStart.y);g.nextBotShot={10000,10000};
        g.equip(district::Weapon::MachineGun);g.drawRemaining=0;
        pc.BattleFeedback.reset();pc.WeaponFeedback.reset();pc.MenuFeedback={};pc.KillFeedback.reset();
        pc.UpdateInteractionFeedback(0,district::Screen::Map);
        pc.StopNoxVoice();pc.PlayedNoxVoice.Reset();pc.UpdatePlayers(0);pc.UpdateCamera();pc.SwitchInput();
        pc.LoadNoxVoice();
        test.TestEqual(TEXT("All 53 generated Nox sounds are present in the cooked game"),pc.NoxVoiceBank.Num(),int(noxvoice::bank.size()));
        for (int i=0;i<pc.NoxVoiceBank.Num();++i) {
            auto* wave=Cast<USoundWave>(pc.NoxVoiceBank[i]);
            test.TestNotNull(UTF8_TO_TCHAR(noxvoice::bank[i].id),wave);
            if (wave) {
                test.TestTrue(TEXT("The voice is cooked as lossless PCM"),wave->GetSoundAssetCompressionType()==ESoundAssetCompressionType::PCM);
                test.TestTrue(TEXT("The short voice is inline rather than demand-streamed"),wave->GetLoadingBehavior()==ESoundWaveLoadingBehavior::ForceInline);
                test.TestTrue(TEXT("Cooked duration matches the selected generated take"),FMath::Abs(wave->GetDuration()-noxvoice::bank[i].seconds)<.025f);
            }
        }
    }
    bool save(FAudioDevice& device,const TCHAR* filename) {
        const double elapsed=device.GetAudioTime()-origin;
        float channels=0,rate=0;const auto& mix=device.StopRecording(nullptr,channels,rate);recording=false;
        if (!test.TestTrue(TEXT("The real stereo game mixer captured PCM"),channels==2 && rate>0 && !mix.IsEmpty())) return false;
        TArray<int16> pcm;pcm.Reserve(mix.Num());int clipped=0;
        for (float sample:mix) {clipped+=FMath::Abs(sample)>=.999f;pcm.Add(int16(FMath::RoundToInt(32767.f*FMath::Clamp(sample,-1.f,1.f))));}
        test.TestEqual(TEXT("No samples clip in the game voice recording"),clipped,0);
        TArray<uint8> wav;SerializeWaveFile(wav,reinterpret_cast<const uint8*>(pcm.GetData()),pcm.Num()*2,2,int(rate));
        const FString folder=FPaths::ProjectSavedDir()/TEXT("Audio");IFileManager::Get().MakeDirectory(*folder,true);
        test.TestTrue(TEXT("Saved the real game voice recording"),FFileHelper::SaveArrayToFile(wav,*(folder/filename)));
        const double correction=mix.Num()/double(rate*2)-elapsed;
        FString csv=TEXT("file,kind,line,text,start,seconds\n");
        for (const auto& mark:marks) {
            const char* id=noxvoice::valid(mark.line) ? noxvoice::bank[mark.line].id : "machinegun";
            const char* text=noxvoice::valid(mark.line) ? noxvoice::bank[mark.line].text : "";
            const float duration=noxvoice::valid(mark.line) ? noxvoice::bank[mark.line].seconds : 0;
            csv+=FString::Printf(TEXT("%s,%s,%s,%s,%.6f,%.6f\n"),filename,*mark.kind,UTF8_TO_TCHAR(id),UTF8_TO_TCHAR(text),
                FMath::Max(0.,mark.at+correction),duration);
        }
        FFileHelper::SaveStringToFile(csv,*(folder/(FString(filename)+TEXT(".csv"))),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        return true;
    }
public:
    FExerciseNoxVoice(AMapwarController& controller,FAutomationTestBase& report,bool audition)
        :pc(controller),test(report),original(controller.Game),originalCharacter(controller.Room.LocalCharacter()),bank(audition) {}
    ~FExerciseNoxVoice() override {
        if (recording) if (auto device=pc.GetWorld()->GetAudioDevice();device.IsValid()) {float c=0,r=0;device->StopRecording(nullptr,c,r);}
        pc.StopNoxVoice();pc.NoxVoiceOpen=false;pc.Game=original;pc.ChooseCharacter(originalCharacter);
        pc.StopNoxVoice();pc.BattleFeedback.reset();pc.WeaponFeedback.reset();pc.NoxVoiceRound=INDEX_NONE;
        pc.SwitchInput();pc.UpdatePlayers(0);pc.UpdateCamera();
    }
    bool Update() override {
        auto audio=pc.GetWorld()->GetAudioDevice();
        if (!audio.IsValid()) {test.AddError(TEXT("Nox voice review needs a running audio mixer"));return true;}
        const double now=audio->GetAudioTime();
        if (!prepared) {initialize();prepared=true;next=now+.8;return false;}
        if (now<next || FScreenshotRequest::IsScreenshotRequested()) return false;
        if (!recording) {audio->StartRecording(nullptr,150.f);origin=now;recording=true;}
        const double elapsed=now-origin;
        if (bank) {
            if (line<int(noxvoice::bank.size())) {
                pc.NoxVoiceGate.reset();
                if (!test.TestTrue(TEXT("The real controller starts the selected cooked voice"),pc.PlayNoxVoice(line,local(),pc.Game.respawns))) return true;
                marks.Add({line,elapsed,TEXT("isolated")});
                test.TestTrue(TEXT("Actual component and dispatch history agree on the take"),
                    pc.NoxVoiceComponents.FindRef(local()) && pc.NoxVoiceComponents.FindRef(local())->IsPlaying() &&
                    pc.PlayedNoxVoice.Last().line==line);
                next=now+noxvoice::bank[line].seconds+.3;++line;return false;
            }
            if (group==3) {save(*audio.GetAudioDevice(),TEXT("NoxVoiceBank.wav"));return true;}
            if (!groupStart) {groupStart=now;nextShot=now+.2;shot=0;called=false;pc.NoxVoiceGate.reset();}
            if (!called && now>=groupStart+.45) {
                called=true;
                if (group>0) {
                    const int selected=group==1 ? 3 : 0;
                    const auto r=noxvoice::calloutRect(selected);
                    pc.NoxVoiceOpen=true;
                    test.TestTrue(TEXT("The same callout click handler confirms the voice"),pc.NoxVoiceInput(r.x+r.w*.5f,r.y+r.h*.5f,true));
                    test.TestFalse(TEXT("A confirmed callout closes its picker"),pc.NoxVoiceOpen);
                    if (!pc.PlayedNoxVoice.IsEmpty()) marks.Add({pc.PlayedNoxVoice.Last().line,elapsed,group==1 ? TEXT("MG_help") : TEXT("MG_quiet")});
                }
            }
            if (shot<18 && now>=nextShot) {
                auto& g=pc.Game;g.drawRemaining=0;g.fireCooldown=0;g.protection=0;
                g.ammo[int(g.weapon)].loaded=g.ammoSpec(g.weapon).capacity;
                const int before=g.shots;g.shoot();
                test.TestTrue(TEXT("The gunfire under the voice is an actual shot"),g.shots>before);
                pc.UpdateShotAudio(0);marks.Add({-1,elapsed,FString::Printf(TEXT("MG_%d"),group)});
                ++shot;nextShot=now+.11;
            }
            const double length=group==0 ? 3. : group==1 ? 3.5 : 5.;
            if (now>=groupStart+length) {++group;groupStart=0;}
            next=now+.01;return false;
        }
        auto& g=pc.Game;
        switch (step++) {
        case 0:
            pc.StopNoxVoice();pc.PlayedNoxVoice.Reset();
            g.ammo[int(g.weapon)].loaded=3;g.ammo[int(g.weapon)].reserve=60;
            pc.WeaponFeedback.reset();pc.UpdateInteractionFeedback(0,district::Screen::Play);
            g.reload(g.weapon);test.TestTrue(TEXT("The real weapon began a reload"),g.ammo[int(g.weapon)].reloading>0);
            next=now+.25;break;
        case 1: {
            test.TestTrue(TEXT("Actual reload start dispatches the Nox reload cue"),heard(noxvoice::Cue::Reload));
            const int count=pc.PlayedNoxVoice.Num();pc.UpdateInteractionFeedback(0,district::Screen::Play);
            test.TestEqual(TEXT("A continuing reload does not speak twice"),pc.PlayedNoxVoice.Num(),count);
            photo(TEXT("Nox-Reload"));next=now+3.4;break;
        }
        case 2:
            test.TestTrue(TEXT("Actual ammo transfer dispatches completion"),heard(noxvoice::Cue::ReloadDone));
            next=now+1.6;break;
        case 3:
            g.protection=0;g.hurt(g.bots[0],&g,250,g.soloPlayers(),district::Weapon::MachineGun,g.player);
            next=now+.25;break;
        case 4:
            test.TestTrue(TEXT("Real incoming damage dispatches a short reaction"),heard(noxvoice::Cue::Hurt));
            photo(TEXT("Nox-Hurt"));next=now+1.;break;
        case 5:
            g.protection=0;g.hurt(g.bots[0],&g,district::maxHealth,g.soloPlayers(),district::Weapon::Rifle,g.player);
            next=now+1.6;break;
        case 6:
            test.TestTrue(TEXT("A real death dispatches a Nox death reaction"),heard(noxvoice::Cue::Death));
            test.TestTrue(TEXT("Immediate FFA respawn receives its own later voice"),heard(noxvoice::Cue::Respawn));
            photo(TEXT("Nox-Respawn"));next=now+3.;break;
        case 7:
            tap(pc.Bindings.Key(EPlayAction::Voice));next=now+.2;break;
        case 8:
            test.TestTrue(TEXT("The reboundable voice key opens the actual picker"),pc.NoxVoiceOpen);
            pc.NoxVoiceSelection=0;photo(TEXT("Nox-Callouts"));next=now+.2;break;
        case 9: {
            const auto tile=noxvoice::calloutRect(0);
            pc.NoxVoiceInput(tile.x+tile.w*.5f,tile.y+tile.h*.5f,true);
            test.TestFalse(TEXT("The selected quiet callout uses its actual click area"),pc.NoxVoiceOpen);
            test.TestTrue(TEXT("The user-selected reference voice is dispatched"),heard(noxvoice::Cue::Quiet));
            next=now+.2;break;
        }
        case 10:
            photo(TEXT("Nox-Quiet"));tap(pc.Bindings.Key(EPlayAction::Voice));next=now+.2;break;
        case 11: {
            test.TestTrue(TEXT("The picker can open while a sentence is playing"),pc.NoxVoiceOpen);
            const auto tile=noxvoice::calloutRect(3);
            const int count=pc.PlayedNoxVoice.Num();
            pc.NoxVoiceInput(tile.x+2,tile.y+2,true);
            test.TestTrue(TEXT("Busy feedback is based on actual playback, without another voice"),
                pc.NoxVoiceNotice==3 && pc.NoxVoiceOpen && pc.PlayedNoxVoice.Num()==count);
            photo(TEXT("Nox-Busy"));next=now+.2;break;
        }
        case 12:
            pc.NoxVoiceInput(noxvoice::closeVoice.x+5,noxvoice::closeVoice.y+5,true);
            test.TestFalse(TEXT("The close icon's click area returns to play"),pc.NoxVoiceOpen);
            next=now+4.;break;
        case 13: {
            pc.ChooseCharacter(0);pc.StopNoxVoice();
            const int count=pc.PlayedNoxVoice.Num();
            test.TestFalse(TEXT("The runner cannot speak in Nox's voice"),pc.TriggerNoxVoice(noxvoice::Cue::Help));
            test.TestEqual(TEXT("Changing character cannot dispatch another Nox take"),pc.PlayedNoxVoice.Num(),count);
            pc.ChooseCharacter(2);pc.StopNoxVoice();photo(TEXT("Nox-Return"));next=now+.3;break;
        }
        default:
            save(*audio.GetAudioDevice(),TEXT("NoxVoiceGameplay.wav"));return true;
        }
        return false;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarNoxVoiceAudioTest,"Mapwar.Audio.NoxVoice",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarNoxVoiceAudioTest::RunTest(const FString&) {
    for (const auto& context:GEngine->GetWorldContexts()) if (context.WorldType==EWorldType::Game && context.World())
        if (auto* pc=Cast<AMapwarController>(context.World()->GetFirstPlayerController());pc && pc->Room.Stage==ERoomStage::Offline) {
            ADD_LATENT_AUTOMATION_COMMAND(FExerciseNoxVoice(*pc,*this,true));return true;
        }
    AddError(TEXT("An offline game world is required"));return false;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarNoxVoiceVisualTest,"Mapwar.Visual.NoxVoice",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarNoxVoiceVisualTest::RunTest(const FString&) {
    for (const auto& context:GEngine->GetWorldContexts()) if (context.WorldType==EWorldType::Game && context.World())
        if (auto* pc=Cast<AMapwarController>(context.World()->GetFirstPlayerController());pc && pc->Room.Stage==ERoomStage::Offline) {
            ADD_LATENT_AUTOMATION_COMMAND(FExerciseNoxVoice(*pc,*this,false));return true;
        }
    AddError(TEXT("An offline game world is required"));return false;
}
#endif
