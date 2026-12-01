#include "MapwarGame.h"

void AMapwarController::UpdateInteractionFeedback(float dt,district::Screen before) {
    using district::Screen;
    if ((before==Screen::Map || before==Screen::Result || before==Screen::Start) && Game.screen==Screen::Play) ++FeedbackSoloRound;
    const bool online=Room.Stage==ERoomStage::Playing || Room.Stage==ERoomStage::Results;
    const int round=online ? Room.Generation()+1 : -1-FeedbackSoloRound;
    const int local=online ? FMath::Max(0,Room.LocalId) : 0;
    UpdateNoxVoice(dt,before,round);
    if (KillFeedbackRound!=round || KillFeedbackLife!=Game.respawns || !Game.battle() ||
        Game.screen==Screen::Map || Game.screen==Screen::Start) KillFeedback.reset();
    KillFeedbackRound=round;KillFeedbackLife=Game.respawns;
    if (Game.screen==Screen::Result && !MatchResult) CaptureMatchResult();
    bool major=false;
    for (const auto& event:BattleFeedback.update(Game,local,round,dt,MatchResult ? &*MatchResult : nullptr)) {
        using battlefeedback::Kind;
        using V=noxvoice::Cue;
        switch (event.kind) {
        case Kind::BatteryTake:TriggerNoxVoice(event.actor==local ? V::Take : V::TeamTake);break;
        case Kind::BatteryStolen:TriggerNoxVoice(V::Stolen);break;
        case Kind::BatteryDrop:TriggerNoxVoice(V::Drop);break;
        case Kind::BatteryReturn:if (Game.mode==district::Mode::CaptureBattery && event.team==Game.battery.teams[local]) TriggerNoxVoice(V::Return);break;
        case Kind::BatteryScore:TriggerNoxVoice(V::Score);break;
        case Kind::EnemyScore:TriggerNoxVoice(V::EnemyScore);break;
        case Kind::HealthPickup:TriggerNoxVoice(V::Health);break;
        case Kind::AmmoPickup:TriggerNoxVoice(V::Ammo);break;
        case Kind::Kill:TriggerNoxVoice(event.streak>=3 && event.streak%3==0 ? V::Streak : V::Kill);break;
        case Kind::Death:TriggerNoxVoice(V::Death);break;
        case Kind::Respawn:NoxRespawnAt=-1;TriggerNoxVoice(V::Respawn);break;
        case Kind::MatchStart:case Kind::RoundStart:TriggerNoxVoice(V::Start);break;
        case Kind::RoundWon:case Kind::RoundLost:case Kind::RoundDrawn:
        case Kind::ScannerAvailable:case Kind::ScannerTaken:case Kind::ScannerLost:break;
        case Kind::Victory:TriggerNoxVoice(district::teamMode(Game.mode) ? V::TeamWin : V::Win);break;
        case Kind::Defeat:TriggerNoxVoice(V::Lose);break;
        case Kind::Draw:TriggerNoxVoice(V::Draw);break;
        }
        gameaudio::Effect sound=gameaudio::Silent;
        switch (event.kind) {
        case Kind::BatteryTake:sound=gameaudio::BatteryTake;break;
        case Kind::BatteryStolen:sound=gameaudio::BatteryStolen;break;
        case Kind::BatteryDrop:sound=gameaudio::BatteryDrop;break;
        case Kind::BatteryReturn:sound=gameaudio::BatteryReturn;break;
        case Kind::BatteryScore:sound=gameaudio::BatteryScore;break;
        case Kind::EnemyScore:sound=gameaudio::EnemyScore;break;
        case Kind::HealthPickup:sound=gameaudio::HealthPickup;break;
        case Kind::AmmoPickup:sound=gameaudio::AmmoPickup;break;
        case Kind::Kill:KillFeedback.push(event.streak);major=true;break;
        case Kind::Death:sound=gameaudio::Death;break;
        case Kind::Respawn:sound=gameaudio::Respawn;break;
        case Kind::MatchStart:case Kind::RoundStart:sound=gameaudio::MatchStart;break;
        case Kind::RoundWon:sound=gameaudio::BatteryScore;break;
        case Kind::RoundLost:sound=gameaudio::EnemyScore;break;
        case Kind::RoundDrawn:sound=gameaudio::Draw;break;
        case Kind::ScannerAvailable:sound=gameaudio::Ready;break;
        case Kind::ScannerTaken:sound=gameaudio::BatteryTake;break;
        case Kind::ScannerLost:sound=gameaudio::BatteryStolen;break;
        case Kind::Victory:sound=gameaudio::Victory;break;
        case Kind::Defeat:sound=gameaudio::Defeat;break;
        case Kind::Draw:sound=gameaudio::Draw;break;
        }
        if (sound!=gameaudio::Silent) {PlayEffect({sound,.85f});major=true;}
    }
    if (const auto kill=KillFeedback.update(dt)) PlayEffect(*kill);
    const bool input=before==Screen::Play && !MouseSettings.opened && !Room.MenuOpen;
    for (const auto event:WeaponFeedback.update(Game,round,dt,
        input && !Builder && Bindings.Pressed(*this,EPlayAction::Fire),input && !Builder && Bindings.Pressed(*this,EPlayAction::Reload),
        input && Bindings.Pressed(*this,EPlayAction::Jump))) {
        using weaponfeedback::Event;
        using V=noxvoice::Cue;
        switch (event) {
        case Event::ReloadStart:TriggerNoxVoice(V::Reload);break;
        case Event::ReloadReady:
            if (!TriggerNoxVoice(V::ReloadDone) && noxvoice::valid(NoxVoicePlayingLine[local]) &&
                noxvoice::bank[NoxVoicePlayingLine[local]].cue==V::Reload) {
                NoxReloadLife=Game.respawns;NoxReloadWeapon=int(Game.weapon);NoxReloadUntil=FPlatformTime::Seconds()+3;
            }
            break;
        case Event::Empty:TriggerNoxVoice(V::Empty);break;
        case Event::Overheat:TriggerNoxVoice(V::Overheat);break;
        case Event::Cooled:TriggerNoxVoice(V::Cooled);break;
        case Event::Jump:case Event::AirJump:case Event::JumpPad:TriggerNoxVoice(V::Jump);break;
        default:break;
        }
        gameaudio::Effect sound=gameaudio::Silent;float gain=.6f;
        switch (event) {
        case Event::ReloadStart:sound=gameaudio::ReloadStart;gain=.75f;break;
        case Event::ReloadReady:sound=gameaudio::ReloadReady;break;
        case Event::Empty:sound=gameaudio::EmptyTrigger;break;
        case Event::Full:sound=gameaudio::UiSelect;gain=.3f;break;
        case Event::Spooling:sound=gameaudio::SpinUp;break;
        case Event::Overheat:sound=gameaudio::Overheat;break;
        case Event::Cooled:sound=gameaudio::WeaponReady;break;
        case Event::Ready:sound=gameaudio::WeaponReady;gain=.25f;break;
        case Event::Jump:sound=gameaudio::Jump;gain=.5f;break;
        case Event::AirJump:sound=gameaudio::AirJump;break;
        case Event::JumpPad:sound=gameaudio::JumpPad;break;
        case Event::Flight:case Event::Walking:sound=gameaudio::UiConfirm;gain=.4f;break;
        }
        if (sound!=gameaudio::Silent) PlayEffect({sound,gain});
    }
    const auto menu=MenuFeedback.observe(*this,dt);
    if (menu==gameaudio::Ready) TriggerNoxVoice(noxvoice::Cue::Ready);
    if (menu!=gameaudio::Silent && !(major && menu==gameaudio::UiSelect))
        PlayEffect({menu,menu==gameaudio::UiSelect ? .35f : .65f});
}
