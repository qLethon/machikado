#include "MapwarGame.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Algo/Count.h"
#include "Audio.h"
#include "AudioDevice.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopedCVar.h"
#include "UnrealClient.h"

// Exercise the real interaction rules, controller dispatch, cooked sounds and master mix together.
// Run through Play-UE.cmd -Test -Suite Mapwar.Visual.InteractionFeedback with the runner's isolated profile.
class FExerciseInteractionFeedback final : public IAutomationLatentCommand {
    AMapwarController& pc;
    FAutomationTestBase& test;
    district::Round original;
    FString originalFolder;
    int step=0;
    double next=0;
    bool recording=false,sabotage=false;
    FScopedCVar<int32> keepMix{TEXT("au.NeverDisableSubmixes"),1};
    FScopedCVar<int32> recordUnfocused{TEXT("au.DisableAppVolume"),1};
    district::Point dropped{};
    void stand(district::Runner& who,district::Point p) {
        p.z+=district::eyeHeight(0);who.player=p;who.airborne=false;who.verticalSpeed=0;
    }
    district::Participants participants() {district::Participants p{};p[0]=&pc.Game;p[1]=&pc.Game.bots[0];return p;}
    void photo(const TCHAR* name) {FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/name,true,false);}
    void saveRecording(FAudioDevice& device,const TCHAR* filename) {
        float channels=0,rate=0;const auto& mix=device.StopRecording(nullptr,channels,rate);recording=false;
        TArray<int16> pcm;pcm.Reserve(mix.Num());double energy=0;float peak=0;int clipped=0;
        for (float sample:mix) {
            energy+=sample*sample;peak=FMath::Max(peak,FMath::Abs(sample));clipped+=FMath::Abs(sample)>=.999f;
            pcm.Add(static_cast<int16>(FMath::RoundToInt(32767.f*FMath::Clamp(sample,-1.f,1.f))));
        }
        test.TestTrue(TEXT("Actual game master mix contains audible feedback"),rate>0 && channels>0 && energy>1 && peak>.01f);
        test.TestTrue(TEXT("Feedback audition master does not clip"),clipped==0 && peak<=1.f);
        TArray<uint8> wav;SerializeWaveFile(wav,reinterpret_cast<const uint8*>(pcm.GetData()),pcm.Num()*sizeof(int16),int(channels),int(rate));
        const auto folder=FPaths::ProjectSavedDir()/TEXT("Audio");IFileManager::Get().MakeDirectory(*folder,true);
        test.TestTrue(TEXT("The real in-game feedback recording is saved"),FFileHelper::SaveArrayToFile(wav,*(folder/filename)));
    }
    bool reviewSabotage(FAudioDevice& device) {
        using namespace district;
        auto& g=pc.Game;
        const auto seats=participants();
        // Leave space between the scanner, round and result cues in the recorded master.
        next=FPlatformTime::Seconds()+.95;
        switch (step) {
        case 0: {
            pc.MouseSettings.close();pc.Bindings.Close();pc.ProfileOpen=pc.EquipmentOpen=false;g.screen=Screen::Map;
            pc.LobbyInput(menu::changeRules.x+10,menu::changeRules.y+10,true);
            const auto button=menu::modeButton(Mode::Sabotage);
            pc.LobbyInput(button.x+10,button.y+10,true);pc.LobbyInput(menu::applyRules.x+10,menu::applyRules.y+10,true);
            if (!test.TestTrue(TEXT("The review enters the playable factory"),g.mapKind==MapKind::Factory && g.mode==Mode::Sabotage)) return true;
            pc.BattleFeedback.reset();pc.WeaponFeedback.reset();pc.MenuFeedback={};pc.MatchResult.Reset();
            pc.UpdateInteractionFeedback(0,Screen::Map);pc.PlayedFeedback.Reset();pc.PlayedFeedbackPitch.Reset();
            device.StartRecording(nullptr,15.f);recording=true;
            break;
        }
        case 1:
            g.start(0,0);g.nextBotShot.fill(1000);pc.SwitchInput();pc.UpdateInteractionFeedback(0,Screen::Map);
            break;
        case 2:
            g.seconds=SabotageMatch::scannerSeconds;
            g.updateSabotage(0,seats);pc.UpdateInteractionFeedback(.016f,Screen::Play);
            break;
        case 3:case 6: {
            const int owner=step==3 ? 0 : 1;
            stand(*seats[owner],g.scannerSpot());g.seconds=SabotageMatch::scannerSeconds;
            g.updateSabotage(0,seats);pc.UpdateInteractionFeedback(.016f,Screen::Play);
            break;
        }
        case 4:case 11:
            if (step==11) g.sabotage.wins[0]=SabotageMatch::target-1;
            g.hurt(g,seats[1],maxHealth,seats,Weapon::Rifle,seats[1]->player);
            g.updateSabotage(.016f,seats);pc.UpdateInteractionFeedback(.016f,Screen::Play);
            break;
        case 5:case 8:case 10:
            g.updateSabotage(SabotageMatch::intermissionSeconds,seats);g.nextBotShot.fill(1000);
            pc.UpdateInteractionFeedback(.016f,Screen::Play);
            break;
        case 7:
            g.hurt(*seats[1],&g,maxHealth,seats,Weapon::Rifle,g.player);
            g.updateSabotage(.016f,seats);pc.UpdateInteractionFeedback(.016f,Screen::Play);
            break;
        case 9:
            g.updateSabotage(g.seconds,seats);pc.UpdateInteractionFeedback(.016f,Screen::Play);
            break;
        case 12: {
            saveRecording(device,TEXT("SabotageAudio.wav"));
            const auto count=[&](gameaudio::Effect e){return Algo::Count(pc.PlayedFeedback,e);};
            test.TestTrue(TEXT("The scanner appears once and the two sides have distinct confirmed pickup sounds"),
                count(gameaudio::Ready)==1 && count(gameaudio::BatteryTake)==1 && count(gameaudio::BatteryStolen)==1);
            test.TestTrue(TEXT("Solo controller played distinct round win, loss, draw and match victory sounds once"),
                count(gameaudio::BatteryScore)==1 && count(gameaudio::EnemyScore)==1 &&
                count(gameaudio::Draw)==1 && count(gameaudio::Victory)==1);
            test.TestTrue(TEXT("Each of four rounds has one start and the eliminated player hears no in-round respawn"),
                count(gameaudio::MatchStart)==4 && count(gameaudio::Death)==1 && count(gameaudio::Respawn)==0);
            pc.MatchResult.Reset();pc.InstallDistrict(originalFolder);g=original;
            pc.BattleFeedback.reset();pc.WeaponFeedback.reset();pc.MenuFeedback={};
            pc.SwitchInput();pc.UpdateCamera();return true;
        }
        }
        ++step;
        return false;
    }
public:
    FExerciseInteractionFeedback(AMapwarController& controller,FAutomationTestBase& report,bool reviewRounds=false):pc(controller),test(report),
        original(controller.Game),originalFolder(controller.DistrictFolder),sabotage(reviewRounds) {}
    bool Update() override {
        if (FPlatformTime::Seconds()<next || FScreenshotRequest::IsScreenshotRequested()) return false;
        next=FPlatformTime::Seconds()+.42;
        auto& g=pc.Game;auto device=pc.GetWorld()->GetAudioDevice();
        if (!device.IsValid()) {test.AddError(TEXT("A game audio device is required for feedback review"));return true;}
        if (sabotage) return reviewSabotage(*device.GetAudioDevice());
        const auto red=district::BatteryMatch::bases[0],blue=district::BatteryMatch::bases[1];
        switch (step++) {
        case 0: {
            pc.MouseSettings.close();pc.Bindings.Close();pc.ProfileOpen=pc.EquipmentOpen=false;
            g.screen=district::Screen::Map;
            pc.LobbyInput(menu::changeRules.x+10,menu::changeRules.y+10,true);
            const auto button=menu::modeButton(district::Mode::CaptureBattery);
            pc.LobbyInput(button.x+10,button.y+10,true);
            pc.LobbyInput(menu::applyRules.x+10,menu::applyRules.y+10,true);
            if (!test.TestTrue(TEXT("Feedback review uses the playable CTB apartment"),g.mapKind==district::MapKind::Apartment)) return true;
            pc.BattleFeedback.reset();pc.WeaponFeedback.reset();pc.MenuFeedback={};
            pc.UpdateInteractionFeedback(0,district::Screen::Map);
            pc.PlayedFeedback.Reset();pc.PlayedFeedbackPitch.Reset();device->StartRecording(nullptr,15.f);recording=true;
            g.start(0,0);g.nextBotShot={1000,1000};pc.SwitchInput();
            pc.UpdateInteractionFeedback(0,district::Screen::Map);
            break;
        }
        case 1:
            stand(g,blue);stand(g.bots[0],{-35,25,0});g.updateBatteries(.01f,participants());
            test.TestTrue(TEXT("Player actually takes the opposing battery"),g.battery.cells[1].carrier==0);break;
        case 2:photo(TEXT("Feedback-BatteryTake.png"));break;
        case 3:
            g.dropBattery(0,g);dropped=g.battery.cells[1].drop;stand(g,{-35,25,0});break;
        case 4:
            stand(g.bots[0],red);g.updateBatteries(.01f,participants());
            test.TestTrue(TEXT("Enemy actually steals our battery"),g.battery.cells[0].carrier==1);break;
        case 5:photo(TEXT("Feedback-BatteryStolen.png"));break;
        case 6:
            g.dropBattery(1,g.bots[0]);stand(g,g.battery.cells[0].drop);stand(g.bots[0],{-35,25,0});g.updateBatteries(.01f,participants());
            test.TestTrue(TEXT("Touching our dropped battery returns it"),g.battery.cells[0].place==district::BatteryPlace::Home);break;
        case 7:photo(TEXT("Feedback-BatteryReturn.png"));break;
        case 8:
            stand(g,dropped);g.updateBatteries(.01f,participants());break;
        case 9:
            stand(g,red);g.updateBatteries(.01f,participants());
            test.TestEqual(TEXT("Returning the carried battery adds a real point"),g.battery.captures[0],1);break;
        case 10:photo(TEXT("Feedback-BatteryScore.png"));break;
        case 11:
            stand(g,{-35,25,0});stand(g.bots[0],red);g.updateBatteries(.01f,participants());
            stand(g.bots[0],blue);g.updateBatteries(.01f,participants());
            test.TestEqual(TEXT("Enemy score follows the same real capture rule"),g.battery.captures[1],1);
            next=FPlatformTime::Seconds()+2.15;break;
        case 12: {
            stand(g,red);g.health=1200;g.protection=0;
            g.pickups.emplace(100,district::Pickup{district::PickupKind::Health,red});
            g.collectPickups(participants());
            test.TestEqual(TEXT("The collected health item changes actual health"),g.health,district::maxHealth);break;
        }
        case 13:photo(TEXT("Feedback-HealthPickup.png"));break;
        case 14:
            stand(g,red);g.ammo[1]={1,0,0};g.pickups.emplace(101,district::Pickup{district::PickupKind::Ammo,red});
            g.collectPickups(participants());test.TestEqual(TEXT("The collected ammo item restores the magazine"),g.ammo[1].loaded,g.ammoSpec(district::Weapon::MachineGun).capacity);break;
        case 15:
            g.ammo[1].loaded=2;g.weapon=district::Weapon::MachineGun;g.reload(g.weapon);break;
        case 16:photo(TEXT("Feedback-ReloadStart.png"));break;
        case 17:g.advanceFireCooldown(10);break;
        case 18:photo(TEXT("Feedback-ReloadReady.png"));break;
        case 19: {
            saveRecording(*device.GetAudioDevice(),TEXT("InteractionFeedback.wav"));
            for (auto effect:{gameaudio::MatchStart,gameaudio::BatteryTake,gameaudio::BatteryStolen,gameaudio::BatteryDrop,
                gameaudio::BatteryReturn,gameaudio::BatteryScore,gameaudio::EnemyScore,gameaudio::HealthPickup,
                gameaudio::AmmoPickup,gameaudio::ReloadStart,gameaudio::ReloadReady})
                test.TestTrue(FString::Printf(TEXT("Actual controller played %s"),UTF8_TO_TCHAR(gameaudio::assetName(effect).c_str())),pc.PlayedFeedback.Contains(effect));
            pc.InstallDistrict(originalFolder);g=original;pc.BattleFeedback.reset();pc.WeaponFeedback.reset();pc.MenuFeedback={};
            pc.SwitchInput();pc.UpdateCamera();return true;
        }
        }
        return false;
    }
    ~FExerciseInteractionFeedback() override {
        if (recording) if (auto device=pc.GetWorld()->GetAudioDevice();device.IsValid()) {float c=0,r=0;device->StopRecording(nullptr,c,r);}
    }
};
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInteractionFeedbackReview,"Mapwar.Visual.InteractionFeedback",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FInteractionFeedbackReview::RunTest(const FString&) {
    for (const auto& ctx:GEngine->GetWorldContexts()) if (ctx.WorldType==EWorldType::Game && ctx.World())
        if (auto* pc=Cast<AMapwarController>(ctx.World()->GetFirstPlayerController())) {
            ADD_LATENT_AUTOMATION_COMMAND(FExerciseInteractionFeedback(*pc,*this));return true;
        }
    return false;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSabotageAudioReview,"Mapwar.Visual.SabotageAudio",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FSabotageAudioReview::RunTest(const FString&) {
    for (const auto& ctx:GEngine->GetWorldContexts()) if (ctx.WorldType==EWorldType::Game && ctx.World())
        if (auto* pc=Cast<AMapwarController>(ctx.World()->GetFirstPlayerController())) {
            ADD_LATENT_AUTOMATION_COMMAND(FExerciseInteractionFeedback(*pc,*this,true));return true;
        }
    return false;
}
#endif
