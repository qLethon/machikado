#include "MapwarRoom.h"

namespace {
bool integer(const FString& text,int& value,int maximum=MAX_int32) {
    return LexTryParseString(value,*text) && value>=0 && value<=maximum;
}
}

bool FMapwarRoom::AcceptVoice(const district::Round& game,int peer,int request,int life,int line) {
    if (!Master || Stage!=ERoomStage::Playing || peer<0 || peer>=district::maxPlayers ||
        !noxvoice::valid(line) || !noxvoice::relay(noxvoice::bank[line].cue) ||
        CharacterFor(peer)!=2 || request<=VoiceLastRequest[peer]) return false;
    VoiceLastRequest[peer]=request;
    const auto* member=Runners.Find(peer);
    const auto* player=peer==LocalId ? static_cast<const district::Runner*>(&game) : member ? &member->Sim : nullptr;
    const double now=FPlatformTime::Seconds();
    if (!player || player->health<=0 || player->waitingToRespawn() || life!=player->respawns || now<VoiceNextAt[peer]) return false;
    const auto cue=noxvoice::bank[line].cue;
    VoiceNextAt[peer]=now+(noxvoice::manual(cue) ? 3.5 : .55);
    const int serial=++NextVoiceEvent;
    const FString message=FString::Printf(TEXT("VOICE %d %d %d %d %d %d"),RoundId,serial,peer,request,life,line);
    VoiceEvents.Add({peer,line,life,request,serial});
    for (const auto& memberPair:Runners) if (memberPair.Key!=LocalId) Send(memberPair.Key,message);
    return true;
}

bool FMapwarRoom::RequestVoice(const district::Round& game,int line) {
    if (Stage!=ERoomStage::Playing || LocalId<0 || LocalId>=district::maxPlayers || LocalCharacter()!=2 ||
        !noxvoice::valid(line) || !noxvoice::relay(noxvoice::bank[line].cue) || game.health<=0 || game.waitingToRespawn()) return false;
    const int request=++NextVoiceRequest;
    if (Master) return AcceptVoice(game,LocalId,request,game.respawns,line);
    Send(0,FString::Printf(TEXT("VOICE_REQUEST %d %d %d %d"),RoundId,request,game.respawns,line));
    return true;
}

bool FMapwarRoom::ReadVoiceMessage(int peer,const TArray<FString>& words,const district::Round& game) {
    if (words.IsEmpty()) return false;
    if (words[0]==TEXT("VOICE_REQUEST")) {
        if (!Master || peer<=0 || words.Num()!=5 || Stage!=ERoomStage::Playing || !Runners.Contains(peer)) return true;
        int round,request,life,line;
        if (!integer(words[1],round) || !integer(words[2],request) || request<=0 || !integer(words[3],life) ||
            !integer(words[4],line,int(noxvoice::bank.size())-1) || round!=RoundId) return true;
        if (request<=VoiceLastRequest[peer]) return true;
        if (!AcceptVoice(game,peer,request,life,line)) Send(peer,FString::Printf(TEXT("VOICE_DENIED %d %d"),RoundId,request));
        return true;
    }
    if (words[0]==TEXT("VOICE")) {
        if (Master || peer!=0 || words.Num()!=7 || Stage!=ERoomStage::Playing) return true;
        int round,serial,seat,request,life,line;
        if (!integer(words[1],round) || round!=RoundId || !integer(words[2],serial) || !integer(words[3],seat,district::maxPlayers-1) ||
            !integer(words[4],request) || !integer(words[5],life) || !integer(words[6],line,int(noxvoice::bank.size())-1) ||
            !noxvoice::relay(noxvoice::bank[line].cue) || CharacterFor(seat)!=2 || !Seats.Contains(seat) || serial<=VoiceLastEvent[seat]) return true;
        VoiceLastEvent[seat]=serial;
        if (VoiceEvents.Num()>=64) VoiceEvents.RemoveAt(0);
        VoiceEvents.Add({seat,line,life,request,serial});
        return true;
    }
    if (words[0]==TEXT("VOICE_DENIED")) {
        int round,request;
        if (!Master && peer==0 && words.Num()==3 && Stage==ERoomStage::Playing && integer(words[1],round) && round==RoundId && integer(words[2],request))
            VoiceEvents.Add({LocalId,-1,game.respawns,request,0});
        return true;
    }
    return false;
}
