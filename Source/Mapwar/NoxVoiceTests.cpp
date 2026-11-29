#include "MapwarGame.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarNoxVoicePolicyTest,"Mapwar.Gameplay.NoxVoicePolicy",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarNoxVoicePolicyTest::RunTest(const FString&) {
    using namespace noxvoice;
    Gate gate;gate.life(0,0);
    TestEqual(TEXT("The approved polite script has 53 generated takes"),int(bank.size()),53);
    const int reload=gate.choose(0,Cue::Reload),kill=gate.choose(0,Cue::Kill),death=gate.choose(0,Cue::Death),win=gate.choose(0,Cue::Win);
    TestTrue(TEXT("Every registered line has generated PCM duration"),std::all_of(bank.begin(),bank.end(),[](const auto& r){return r.seconds>.05f && r.seconds<8;}));
    TestTrue(TEXT("A real reload may start one voice"),gate.begin(0,reload,10,2));
    TestFalse(TEXT("Frame repetition does not replay a reload"),gate.begin(0,reload,10.01,2));
    TestFalse(TEXT("A kill cannot talk over the current sentence"),gate.begin(0,kill,10.2,1));
    TestTrue(TEXT("Death interrupts a lower-priority sentence"),gate.begin(0,death,10.3,.7f));
    TestTrue(TEXT("The result interrupts the ended life"),gate.begin(0,win,10.4,2));
    TestFalse(TEXT("A late death cannot cut off the confirmed match result"),gate.begin(0,death,10.45,.7f));
    TestFalse(TEXT("Jump spam cannot interrupt a result"),gate.ready(0,Cue::Jump,10.5));
    gate.life(0,1);
    TestTrue(TEXT("The next life can speak without inherited reload cooldowns"),gate.ready(0,Cue::Reload,10.6));
    TestTrue(TEXT("Death variations survive a life reset rather than always choosing the first take"),gate.choose(0,Cue::Death)!=death);
    const int first=gate.choose(0,Cue::Kill);
    TestTrue(TEXT("A confirmed kill uses an available take"),gate.begin(0,first,11,.8f));
    TestFalse(TEXT("Rapid streak kills cannot repeat the same sentence"),gate.ready(0,Cue::Kill,13));
    TestTrue(TEXT("A later kill becomes available"),gate.ready(0,Cue::Kill,20));
    TestTrue(TEXT("Later accepted kills vary their take"),gate.choose(0,Cue::Kill)!=first);
    TestTrue(TEXT("A different Nox has an independent voice gate"),gate.ready(1,Cue::Kill,11));
    TestFalse(TEXT("No invalid seat can start audio"),gate.begin(-1,0,30,1));
    TestFalse(TEXT("No invalid asset index can start audio"),gate.begin(0,int(bank.size()),30,1));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarNoxVoiceRoomTest,"Mapwar.Gameplay.NoxVoiceRoom",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarNoxVoiceRoomTest::RunTest(const FString&) {
    using namespace noxvoice;
    district::Round world,local;
    world.screen=local.screen=district::Screen::Play;
    world.health=local.health=district::maxHealth;
    world.respawns=local.respawns=0;
    FMapwarRoom host,guest;
    host.Master=true;host.LocalId=0;guest.LocalId=1;
    host.Stage=guest.Stage=ERoomStage::Playing;host.RoundId=guest.RoundId=17;
    host.SelectedCharacter=0;guest.SelectedCharacter=2;
    host.SeatCharacters[1]=2;guest.SeatCharacters[1]=2;
    host.Runners.Add(0);host.Runners.Add(1);host.Runners[1].Sim.health=district::maxHealth;
    guest.Seats.Add(0);guest.Seats.Add(1);
    void *hostRead=nullptr,*hostWrite=nullptr,*guestRead=nullptr,*guestWrite=nullptr;
    if (!TestTrue(TEXT("Voice uses the normal, non-datagram peer stream"),
        FPlatformProcess::CreatePipe(hostRead,hostWrite) && FPlatformProcess::CreatePipe(guestRead,guestWrite))) return false;
    host.WritePipe=hostWrite;guest.WritePipe=guestWrite;
    auto read=[](void* pipe){TArray<FString> rows;FPlatformProcess::ReadPipe(pipe).ParseIntoArrayLines(rows);return rows;};
    auto toHost=[&](const TArray<FString>& rows) {
        for (auto row:rows) if (row.RemoveFromStart(TEXT("SEND 0 "))) host.Line(TEXT("DATA 1 ")+row,world);
    };
    auto toGuest=[&](const TArray<FString>& rows) {
        for (auto row:rows) if (row.RemoveFromStart(TEXT("SEND 1 "))) guest.Line(TEXT("DATA 0 ")+row,local);
    };
    Gate chooser;const int quiet=chooser.choose(1,Cue::Quiet);
    TestTrue(TEXT("The Nox guest can request the selected quiet line"),guest.RequestVoice(local,quiet));
    const auto request=read(guestRead);toHost(request);
    const auto confirmed=read(hostRead);toGuest(confirmed);
    const auto hostVoice=host.TakeVoices(),guestVoice=guest.TakeVoices();
    TestTrue(TEXT("Both listeners receive one host-confirmed asset ID for the actual Nox guest"),
        hostVoice.Num()==1 && guestVoice.Num()==1 && hostVoice[0].seat==1 && guestVoice[0].seat==1 &&
        hostVoice[0].line==quiet && guestVoice[0].line==quiet && hostVoice[0].serial==guestVoice[0].serial);
    toHost(request);toGuest(confirmed);
    TestTrue(TEXT("Request retries and message replays cannot start a second voice"),host.TakeVoices().IsEmpty() && guest.TakeVoices().IsEmpty());
    TestTrue(TEXT("Duplicate requests do not report a spurious failure after success"),read(hostRead).IsEmpty());
    guest.RequestVoice(local,quiet);toHost(read(guestRead));toGuest(read(hostRead));
    const auto rejected=guest.TakeVoices();
    TestTrue(TEXT("Host rate limiting returns a rejection, not a success broadcast"),host.TakeVoices().IsEmpty() && rejected.Num()==1 && rejected[0].line==-1);
    host.VoiceNextAt[1]=0;host.Runners[1].Sim.respawns=1;
    guest.RequestVoice(local,quiet);toHost(read(guestRead));
    TestTrue(TEXT("A message from the previous life cannot speak after respawn"),host.TakeVoices().IsEmpty());
    read(hostRead);
    local.respawns=1;guest.RequestVoice(local,quiet);toHost(read(guestRead));
    TestEqual(TEXT("A fresh request in the new life is accepted"),host.TakeVoices().Num(),1);
    read(hostRead);
    host.VoiceNextAt[1]=0;host.Runners[1].Sim.health=0;
    guest.RequestVoice(local,quiet);toHost(read(guestRead));
    TestTrue(TEXT("A dead player cannot issue a callout"),host.TakeVoices().IsEmpty());read(hostRead);
    host.Runners[1].Sim.health=district::maxHealth;host.SeatCharacters[1]=0;
    guest.RequestVoice(local,quiet);toHost(read(guestRead));
    TestTrue(TEXT("Another character cannot use Nox's voice bank"),host.TakeVoices().IsEmpty());read(hostRead);
    guest.Line(FString::Printf(TEXT("DATA 2 VOICE 17 100 1 10 1 %d"),quiet),local);
    guest.Line(FString::Printf(TEXT("DATA 0 VOICE 16 100 1 10 1 %d"),quiet),local);
    guest.Line(TEXT("DATA 0 VOICE 17 100 1 10 1 999"),local);
    TestTrue(TEXT("Forged host, stale round and out-of-range line are ignored"),guest.TakeVoices().IsEmpty());
    host.WritePipe=guest.WritePipe=nullptr;
    FPlatformProcess::ClosePipe(hostRead,hostWrite);FPlatformProcess::ClosePipe(guestRead,guestWrite);
    return true;
}
#endif
