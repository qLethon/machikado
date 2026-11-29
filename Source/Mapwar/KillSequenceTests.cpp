#include "GameAudio.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FKillSequenceTest,"Mapwar.Gameplay.KillSequence",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FKillSequenceTest::RunTest(const FString&) {
    using namespace gameaudio;
    TestEqual(TEXT("The first confirmed life kill uses the full-bodied base sound"),killPitch(1),1.f);
    for (int streak=2;streak<=8;++streak)
        TestTrue(TEXT("Every step through the eighth kill raises pitch"),killPitch(streak)>killPitch(streak-1));
    TestEqual(TEXT("The eighth kill reaches a single octave"),killPitch(8),2.f);
    TestEqual(TEXT("A very long streak remains in a comfortable audible register"),killPitch(10000),2.f);
    TestEqual(TEXT("A late projectile from a previous life uses base pitch"),killPitch(0),1.f);
    KillSequence queue;
    queue.push(1);queue.push(2);queue.push(3);
    auto sound=queue.update(0);
    TestTrue(TEXT("The first simultaneous kill sounds immediately"),sound && sound->effect==KillConfirm && sound->pitch==killPitch(1));
    TestFalse(TEXT("The following cue cannot mask it in the same instant"),queue.update(.07f).has_value());
    sound=queue.update(.06f);
    TestTrue(TEXT("The second confirmed kill follows at its higher pitch"),sound && sound->pitch==killPitch(2));
    sound=queue.update(.13f);
    TestTrue(TEXT("The third keeps the authoritative event order"),sound && sound->pitch==killPitch(3));
    TestFalse(TEXT("A stationary state cannot repeat a kill cue"),queue.update(2).has_value());
    queue.push(8);queue.reset();queue.push(1);sound=queue.update(0);
    TestTrue(TEXT("Death or a new round discards old queued streak sounds"),sound && sound->pitch==1.f);
    TestFalse(TEXT("Cleared high-pitch cues do not leak into the next life"),queue.update(1).has_value());
    return true;
}
#endif
