#include "NoxVoice.h"
#include "MapwarGame.h"
#include "NoxVoiceUI.h"
#include "Components/AudioComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"

namespace {
FVector voicePosition(district::Point position) {return FVector(position.x,-position.y,position.z+.7f)*100.;}
int localSeat(const AMapwarController& pc) {return pc.Room.LocalId>=0 ? pc.Room.LocalId : 0;}
}

void AMapwarController::LoadNoxVoice() {
    if (NoxVoiceBank.Num()==int(noxvoice::bank.size())) return;
    NoxVoiceBank.Reset();
    for (const auto& row:noxvoice::bank) {
        const FString name=TEXT("nox_")+FString(UTF8_TO_TCHAR(row.id));
        const FString path=FString::Printf(TEXT("/Game/Generated/Nox/%s.%s"),*name,*name);
        NoxVoiceBank.Add(LoadObject<USoundBase>(nullptr,*path));
    }
    NoxVoiceAttenuation=NewObject<USoundAttenuation>(this);
    NoxVoiceAttenuation->Attenuation.AttenuationShapeExtents=FVector(120.f);
    NoxVoiceAttenuation->Attenuation.FalloffDistance=1600.f;
    NoxWhisperAttenuation=NewObject<USoundAttenuation>(this);
    NoxWhisperAttenuation->Attenuation.AttenuationShapeExtents=FVector(75.f);
    NoxWhisperAttenuation->Attenuation.FalloffDistance=500.f;
}

void AMapwarController::StopNoxVoice() {
    for (auto& pair:NoxVoiceComponents) if (IsValid(pair.Value)) {pair.Value->Stop();pair.Value->DestroyComponent();}
    NoxVoiceComponents.Reset();NoxVoiceGate.reset();NoxVoicePlayingLine.fill(-1);
    NoxVoicePending=-1;NoxVoicePendingUntil=0;NoxRespawnAt=-1;NoxReloadUntil=0;
}

bool AMapwarController::PlayNoxVoice(int line,int seat,int life,const district::Point* position) {
    if (!noxvoice::valid(line) || seat<0 || seat>=district::maxPlayers) return false;
    const bool local=seat==localSeat(*this);
    if (local ? Room.LocalCharacter()!=2 : Room.Stage!=ERoomStage::Playing || Room.CharacterFor(seat)!=2) return false;
    if (!local) {
        const auto* player=Room.Seats.Find(seat);
        if (!player || player->Respawns>life) return false;
    }
    LoadNoxVoice();
    if (!NoxVoiceBank.IsValidIndex(line) || !NoxVoiceBank[line]) return false;
    const auto cue=noxvoice::bank[line].cue;
    const double now=FPlatformTime::Seconds();
    NoxVoiceGate.life(seat,life);
    const float duration=NoxVoiceBank[line]->GetDuration();
    if (!NoxVoiceGate.ready(seat,cue,now)) return false;
    district::Point source=position ? *position : !local ? Room.Seats[seat].Position : Game.player;
    if (!local && gameaudio::distance(Game.player,source)>(cue==noxvoice::Cue::Quiet ? 6.f : 18.f)) return false;
    if (auto* old=NoxVoiceComponents.FindRef(seat).Get();IsValid(old)) {old->Stop();old->DestroyComponent();}
    UAudioComponent* component=nullptr;
    if (local) component=UGameplayStatics::SpawnSound2D(this,NoxVoiceBank[line],cue==noxvoice::Cue::Quiet ? .88f : 1.15f,1.f,0.f,nullptr,true,false);
    else component=UGameplayStatics::SpawnSoundAtLocation(this,NoxVoiceBank[line],voicePosition(source),FRotator::ZeroRotator,
        .85f,1.f,0.f,cue==noxvoice::Cue::Quiet ? NoxWhisperAttenuation.Get() : NoxVoiceAttenuation.Get(),nullptr,false);
    if (!IsValid(component)) return false;
    if (!NoxVoiceGate.begin(seat,line,now,duration)) {component->Stop();component->DestroyComponent();return false;}
    NoxVoiceComponents.Add(seat,component);NoxVoicePlayingLine[seat]=line;
    if (local) {NoxVoiceLastLine=line;NoxVoiceNotice=2;NoxVoiceNoticeUntil=now+duration;}
#if WITH_DEV_AUTOMATION_TESTS
    if (PlayedNoxVoice.Num()>=256) PlayedNoxVoice.RemoveAt(0);
    PlayedNoxVoice.Add({line,seat,now});
#endif
    return true;
}

bool AMapwarController::TriggerNoxVoice(noxvoice::Cue cue,int seat) {
    const int local=localSeat(*this);
    if (seat<0) seat=local;
    if (seat!=local || Room.LocalCharacter()!=2) return false;
    if (cue!=noxvoice::Cue::Death && !noxvoice::result(cue) && Game.screen==district::Screen::Play &&
        (Game.health<=0 || Game.waitingToRespawn())) return false;
    const double now=FPlatformTime::Seconds();
    NoxVoiceGate.life(seat,Game.respawns);
    if (!NoxVoiceGate.ready(seat,cue,now)) return false;
    const int line=NoxVoiceGate.choose(seat,cue);
    if (!noxvoice::valid(line)) return false;
    if (Room.Stage==ERoomStage::Playing && noxvoice::relay(cue)) {
        if (NoxVoicePending>=0 || !Room.RequestVoice(Game,line)) return false;
        NoxVoicePending=line;NoxVoicePendingRequest=Room.VoiceRequestSerial();NoxVoicePendingUntil=now+2;
        if (noxvoice::manual(cue)) {NoxVoiceNotice=1;NoxVoiceNoticeUntil=now+2;}
        return true;
    }
    if (cue==noxvoice::Cue::Death) {
        NoxVoicePending=-1;
        NoxRespawnAt=Game.mode==district::Mode::Sabotage ? -1 : now+noxvoice::bank[line].seconds+.5;
    }
    return PlayNoxVoice(line,seat,Game.respawns);
}

void AMapwarController::UpdateNoxVoice(float dt,district::Screen before,int round) {
    using noxvoice::Cue;
    const double now=FPlatformTime::Seconds();
    const int local=localSeat(*this);
    const bool newRound=NoxVoiceRound!=round;
    if (newRound || ((Game.screen==district::Screen::Map || Game.screen==district::Screen::Start) &&
        (before==district::Screen::Play || before==district::Screen::Pause || before==district::Screen::Result))) {
        StopNoxVoice();NoxVoiceObservers={};NoxVoiceRound=round;
        NoxVoiceLife=Game.respawns;NoxVoiceHealth=Game.health;NoxVoiceAirborne=Game.airborne;
    }
    if (Game.screen!=district::Screen::Play || Room.LocalCharacter()!=2 || Game.waitingToRespawn()) {
        if (NoxVoiceOpen) {NoxVoiceOpen=false;SwitchInput();}
    }
    for (auto it=NoxVoiceComponents.CreateIterator();it;++it) {
        const int seat=it.Key();auto* component=it.Value().Get();
        const bool allowed=seat==local ? Room.LocalCharacter()==2 : Room.Stage==ERoomStage::Playing && Room.Seats.Contains(seat) && Room.CharacterFor(seat)==2;
        if (!IsValid(component) || !component->IsPlaying() || !allowed) {
            if (IsValid(component)) {component->Stop();component->DestroyComponent();}
            if (seat==local && NoxVoiceNotice==2) {NoxVoiceNotice=4;NoxVoiceNoticeUntil=now+.7;}
            it.RemoveCurrent();
        } else if (seat!=local && noxvoice::valid(NoxVoicePlayingLine[seat]) && noxvoice::bank[NoxVoicePlayingLine[seat]].cue!=Cue::Death)
            component->SetWorldLocation(voicePosition(Room.Seats[seat].Position));
    }
    if (NoxVoicePending>=0 && now>NoxVoicePendingUntil) {
        NoxVoicePending=-1;NoxVoiceNotice=3;NoxVoiceNoticeUntil=now+1;
    }
    for (const auto& voice:Room.TakeVoices()) {
        if (voice.seat==local && voice.request==NoxVoicePendingRequest) {
            NoxVoicePending=-1;
            if (voice.line<0) {NoxVoiceNotice=3;NoxVoiceNoticeUntil=now+1;continue;}
        }
        if (voice.line>=0 && !PlayNoxVoice(voice.line,voice.seat,voice.life) && voice.seat==local) {
            NoxVoiceNotice=3;NoxVoiceNoticeUntil=now+1;
        }
    }
    // A short weapon reload may complete before its spoken announcement ends.
    // Preserve that confirmed completion, while rejecting cancelled/old-life work.
    if (NoxReloadUntil>0) {
        const auto& magazine=Game.ammo[int(Game.weapon)];
        if (now>NoxReloadUntil || Game.respawns!=NoxReloadLife || int(Game.weapon)!=NoxReloadWeapon ||
            Game.screen!=district::Screen::Play || Game.health<=0 || Game.waitingToRespawn() || magazine.reloading>0 || magazine.loaded<=0)
            NoxReloadUntil=0;
        else if (TriggerNoxVoice(Cue::ReloadDone)) NoxReloadUntil=0;
    }
    // Remote deaths are observed from a new authoritative life, at the previous position.
    // This also avoids announcing a newly respawned enemy's position over the network.
    for (int seat=0;seat<district::maxPlayers;++seat) if (seat!=local) {
        auto& old=NoxVoiceObservers[seat];
        const auto* player=Room.Stage==ERoomStage::Playing ? Room.Seats.Find(seat) : nullptr;
        if (!player) {old={};continue;}
        if (old.initialized && old.life<player->Respawns && Room.CharacterFor(seat)==2) {
            NoxVoiceGate.life(seat,player->Respawns);
            const int line=NoxVoiceGate.choose(seat,Cue::Death);
            PlayNoxVoice(line,seat,player->Respawns,&old.position);
        }
        old={true,player->Respawns,player->Position};
    }
    if (!newRound && Game.screen==district::Screen::Play && !Game.waitingToRespawn() && Game.health>0) {
        if (NoxVoiceLife==Game.respawns && NoxVoiceHealth>Game.health) {
            const int lost=NoxVoiceHealth-Game.health;
            if (NoxVoiceHealth>district::maxHealth/4 && Game.health<=district::maxHealth/4) TriggerNoxVoice(Cue::LowHealth);
            else TriggerNoxVoice(lost>=district::maxHealth/5 ? Cue::HeavyHurt : Cue::Hurt);
        }
        if (NoxVoiceLife==Game.respawns && NoxVoiceAirborne && !Game.airborne && !Game.flying) TriggerNoxVoice(Cue::Land);
        if (NoxRespawnAt>=0 && now>=NoxRespawnAt) {NoxRespawnAt=-1;TriggerNoxVoice(Cue::Respawn);}
    }
    NoxVoiceLife=Game.respawns;NoxVoiceHealth=Game.health;NoxVoiceAirborne=Game.airborne;
}

bool AMapwarController::NoxVoiceInput(float x,float y,bool click) {
    if (Room.LocalCharacter()!=2 || Game.screen!=district::Screen::Play || Game.health<=0 || Game.waitingToRespawn() || MouseSettings.opened || Room.MenuOpen) return false;
    if (Bindings.Pressed(*this,EPlayAction::Voice) || (!NoxVoiceOpen && click && noxvoice::voiceHint.contains(x,y))) {
        NoxVoiceOpen=!NoxVoiceOpen;NoxVoicePointer={x,y};SwitchInput();return true;
    }
    if (!NoxVoiceOpen) return false;
    if (WasInputKeyJustPressed(EKeys::Escape) || (click && noxvoice::closeVoice.contains(x,y))) {
        NoxVoiceOpen=false;SwitchInput();return true;
    }
    const int hit=noxvoice::calloutAt(x,y);
    if (FVector2D::Distance(NoxVoicePointer,FVector2D(x,y))>1 && hit>=0) NoxVoiceSelection=hit;
    NoxVoicePointer={x,y};
    const int horizontal=int(WasInputKeyJustPressed(EKeys::Right))-int(WasInputKeyJustPressed(EKeys::Left));
    const int vertical=int(WasInputKeyJustPressed(EKeys::Down))-int(WasInputKeyJustPressed(EKeys::Up));
    NoxVoiceSelection=FMath::Clamp(NoxVoiceSelection+horizontal+4*vertical,0,int(noxvoice::callouts.size())-1);
    if ((click && hit>=0) || WasInputKeyJustPressed(EKeys::Enter)) {
        if (hit>=0 && click) NoxVoiceSelection=hit;
        if (TriggerNoxVoice(noxvoice::callouts[NoxVoiceSelection].cue)) {NoxVoiceOpen=false;SwitchInput();}
        else {NoxVoiceNotice=3;NoxVoiceNoticeUntil=FPlatformTime::Seconds()+1;}
    }
    return true;
}
