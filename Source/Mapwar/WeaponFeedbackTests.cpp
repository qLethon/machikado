#include "WeaponFeedback.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWeaponInteractionFeedback,"Mapwar.Gameplay.WeaponFeedback",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FWeaponInteractionFeedback::RunTest(const FString&) {
    using namespace district;using weaponfeedback::Event;using weaponfeedback::Tracker;
    const auto has=[](const std::vector<Event>& events,Event wanted){return std::find(events.begin(),events.end(),wanted)!=events.end();};
    Round g;g.screen=Screen::Play;g.weapon=Weapon::Rifle;g.ammo[int(g.weapon)].loaded=0;
    Tracker f;
    TestTrue(TEXT("Attaching to a running state is silent"),f.update(g,1,.01f).empty());
    g.reload(g.weapon);
    TestTrue(TEXT("A real reload starts the mechanism cue"),has(f.update(g,1,.01f),Event::ReloadStart));
    TestTrue(TEXT("Holding the same reload state does not replay it"),f.update(g,1,.01f).empty());
    g.advanceFireCooldown(10);g.fireCooldown=.15f;
    TestFalse(TEXT("Transferred ammo alone does not announce that the gun can fire"),has(f.update(g,1,.01f),Event::ReloadReady));
    g.advanceFireCooldown(.2f);
    TestTrue(TEXT("Ready follows actual reload and fire lock completion"),has(f.update(g,1,.01f),Event::ReloadReady));
    TestTrue(TEXT("Ready is emitted once"),f.update(g,1,.01f).empty());
    g.ammo[int(g.weapon)]={0,0,0};
    TestTrue(TEXT("An explicit dry trigger reports empty"),has(f.update(g,1,.01f,true),Event::Empty));
    TestTrue(TEXT("Repeated clicks inside the debounce do not chatter"),f.update(g,1,.01f,true).empty());
    TestTrue(TEXT("A later dry trigger is acknowledged"),has(f.update(g,1,.3f,true),Event::Empty));
    g.weapon=Weapon::Gatling;g.spinning=false;g.gatling={};f.update(g,1,.01f);
    g.setGatlingTrigger(true);
    TestTrue(TEXT("Actual rotor start has feedback"),has(f.update(g,1,.01f),Event::Spooling));
    g.gatling.overheated=true;g.spinning=false;
    TestTrue(TEXT("Overheat is distinguished from empty ammo"),has(f.update(g,1,.01f),Event::Overheat));
    g.gatling.overheated=false;
    TestTrue(TEXT("Cooling recovery is acknowledged once"),has(f.update(g,1,.01f),Event::Cooled));
    g.weapon=Weapon::MachineGun;g.ammo=spawnAmmo();g.fireCooldown=0;g.spinning=false;f.update(g,1,.01f);
    ++g.shots;g.fireCooldown=.1f;f.update(g,1,.01f);g.fireCooldown=0;
    TestTrue(TEXT("Automatic cycles do not emit an extra ready cue every shot"),f.update(g,1,.01f).empty());
    g.weapon=Weapon::Spade;g.airborne=false;f.update(g,1,.01f);g.jump();
    TestTrue(TEXT("A successful grounded jump is acknowledged"),has(f.update(g,1,.01f,false,false,true),Event::Jump));
    g.jump();TestTrue(TEXT("The actual air jump is separate"),has(f.update(g,1,.01f,false,false,true),Event::AirJump));
    TestFalse(TEXT("Rejected third jumps have no success cue"),has(f.update(g,1,.01f,false,false,true),Event::AirJump));
    g.padMotion={4,2,1};TestTrue(TEXT("A pad launch has its own cue"),has(f.update(g,1,.01f),Event::JumpPad));
    g.screen=Screen::Pause;f.update(g,1,.01f);g.screen=Screen::Play;
    TestTrue(TEXT("Resuming a paused state does not replay events"),f.update(g,1,.01f).empty());
    g.weapon=Weapon::Gatling;g.gatling.overheated=false;f.update(g,1,.01f);
    g.gatling.overheated=true;
    TestTrue(TEXT("A pre-death heat warning is present"),has(f.update(g,1,.01f),Event::Overheat));
    g.gatling.overheated=false;
    g.respawns++;TestTrue(TEXT("Respawn resets weapon history without dry/reload cues"),f.update(g,1,.01f,true,true,true).empty());
    int stale=0;menu::Canvas ui{[&](menu::Rect,menu::Ink){++stale;},[](float,float,float,const char*,menu::Ink){},-1,-1};
    f.draw(ui);TestEqual(TEXT("Respawn cannot retain a previous-life weapon warning"),stale,0);
    g.gatling.overheated=true;f.update(g,1,.01f);
    g.weapon=Weapon::Rifle;g.ammo[int(g.weapon)]={0,0,0};f.update(g,1,.01f);
    stale=0;f.draw(ui);TestEqual(TEXT("Switching away clears the previous gun's heat warning"),stale,0);
    TestTrue(TEXT("A cooling holstered gatling cannot suppress another gun's dry click"),has(f.update(g,1,.3f,true),Event::Empty));
    g.weapon=Weapon::Shotgun;g.ammo=spawnAmmo();g.ammo[int(g.weapon)].loaded=0;g.fireCooldown=0;
    f.update(g,1,.01f);g.reload(g.weapon);f.update(g,1,.01f);g.advanceFireCooldown(10);
    ++g.shots;g.startShot(g.weapon);f.update(g,1,.01f);g.advanceFireCooldown(10);
    const auto ready=f.update(g,1,.01f);
    TestTrue(TEXT("Firing immediately after reload cannot produce two late completion sounds"),ready.size()==1 && ready.front()==Event::Ready);
    g.weapon=Weapon::Gatling;g.gatling.overheated=false;g.airborne=false;g.usedAirJump=false;g.padMotion={};
    f.update(g,1,.01f);g.gatling.overheated=true;f.update(g,1,.01f);g.jump();f.update(g,1,.01f,false,false,true);
    bool heatVisible=false;ui.text=[&](float,float,float,const char* text,menu::Ink) {heatVisible|=std::string(text)=="過熱・冷却中";};
    f.draw(ui);TestTrue(TEXT("Jump audio cannot hide an ongoing weapon warning"),heatVisible);
    TestTrue(TEXT("A new round establishes a fresh baseline"),f.update(g,2,.01f).empty());
    return true;
}
#endif
