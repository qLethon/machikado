#include "MapwarGame.h"
#include "GameHudVisual.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

class FExerciseWeaponReticles final : public IAutomationLatentCommand {
    AMapwarController& pc;
    AMapwarHUD& hud;
    FAutomationTestBase& test;
    district::Round original;
    bool originalChase;
    int step=0,slot=0;
    float hot=0;
    double next=0;

    void key(EPlayAction action,EInputEvent event) {
        pc.InputKey(FInputKeyEventArgs(GEngine->GameViewport->Viewport,FInputDeviceId::CreateFromInternalId(0),
                    pc.Bindings.Key(action),event,FPlatformTime::Cycles64()));
    }
    void equip(int index) {
        key(pc.Bindings.Weapon(index),IE_Pressed);
        key(pc.Bindings.Weapon(index),IE_Released);
    }
    void capture(const FString& name) {
        FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/(TEXT("Reticle-")+name+TEXT(".png")),true,false);
    }
    void placeOpponent(float distance) {
        auto& game=pc.Game;
        auto& rival=game.bots[0];
        for (int i=0;i<32;++i) {
            const float yaw=i*district::pi/16.f;
            auto point=district::along(game.player,district::viewDirection(yaw,0),distance);
            const float ground=game.floorZ(point.x,point.y);
            point.z=ground+district::eyeHeight(0);
            if (!game.clear(game.player,point) || !game.bodyFits(point.x,point.y,ground,district::bodyHeight(0))) continue;
            rival.player=point;
            rival.protection=0;
            rival.face(game.player);
            game.face(district::along(point,{0,0,-1},.38f));
            pc.UpdatePlayers(0);
            pc.UpdateCamera();
            return;
        }
        test.AddError(TEXT("No visible opponent position for the combat feedback capture"));
    }
public:
    FExerciseWeaponReticles(AMapwarController& controller,AMapwarHUD& display,FAutomationTestBase& checks)
        :pc(controller),hud(display),test(checks),original(controller.Game),originalChase(controller.ChaseView) {}
    bool Update() override {
        if (FPlatformTime::Seconds()<next || FScreenshotRequest::IsScreenshotRequested()) return false;
        next=FPlatformTime::Seconds()+.45;
        auto& game=pc.Game;
        switch (step++) {
        case 0:
            game.mode=district::Mode::FreeForAll;
            game.start(game.mapStart.x,game.mapStart.y);
            game.nextBotShot={10000,10000};
            game.pitch=1.05f;
            pc.ChaseView=true;
            pc.SwitchInput();
            equip(0);
            break;
        case 1:
            test.TestTrue(TEXT("The HUD selected the sight for the equipped slot"),
                int(game.weapon)==slot && hud.ReticleWeapon==game.weapon && hud.ReticleLife==game.respawns);
            capture(FString::FromInt(slot+1));
            break;
        case 2:
            if (++slot<int(district::weapons.size())) { equip(slot);step=1; }
            else equip(int(district::Weapon::MachineGun));
            break;
        case 3:
            key(EPlayAction::Fire,IE_Pressed);
            next+=.7;
            break;
        case 4:
            test.TestTrue(TEXT("Sustained machine gun fire opens the sight"),game.shots>0 && hud.Spread>.65f);
            capture(TEXT("2-Burst"));
            break;
        case 5:
            key(EPlayAction::Fire,IE_Released);
            next+=.4;
            break;
        case 6:
            test.TestTrue(TEXT("Standing still closes the sight after firing"),hud.Spread<.08f);
            equip(int(district::Weapon::Gatling));
            break;
        case 7:
            key(EPlayAction::Fire,IE_Pressed);
            next+=2.0;
            break;
        case 8:
            hot=hud.GatlingHeat;
            test.TestTrue(TEXT("Spinning and firing turns the scales and fills the red ring"),
                          game.spinning && hot>.06f && hud.GatlingAngle>0);
            capture(TEXT("5-Firing"));
            break;
        case 9:
            key(EPlayAction::Fire,IE_Released);
            next+=.6;
            break;
        case 10:
            test.TestTrue(TEXT("The red ring recedes after releasing fire"),hud.GatlingHeat<hot);
            equip(int(district::Weapon::Spade));
            break;
        case 11:
            test.TestTrue(TEXT("Changing slot clears the rotary gauge"),hud.GatlingHeat==0 && hud.GatlingAngle==0);
            placeOpponent(1.7f);
            test.TestTrue(TEXT("Melee connects at the visible opponent"),game.shoot());
            pc.UpdateCamera();
            capture(TEXT("1-Hit"));
            break;
        case 12:
            equip(int(district::Weapon::Rifle));
            placeOpponent(8.f);
            break;
        case 13:
            key(EPlayAction::Zoom,IE_Pressed);
            key(EPlayAction::Zoom,IE_Released);
            break;
        case 14:
            placeOpponent(8.f);
            test.TestTrue(TEXT("Scoped rifle confirms a visible hit"),pc.IsRifleScoped() && game.shoot());
            pc.UpdateCamera();
            capture(TEXT("Scoped-Hit"));
            break;
        case 15: {
            // Reproduce the middle of an empty rifle reload even on a slow screenshot readback.
            game.health=district::maxHealth/5;
            game.protection=0;
            auto& mag=game.ammo[int(district::Weapon::Rifle)];
            mag.loaded=0;mag.reserve=4;
            mag.reloading=game.ammoSpec(game.weapon).reloadSeconds*.65f;
            game.fireCooldown=game.weaponStats().interval*.72f;
            pc.UpdateCamera();
            test.TestTrue(TEXT("Reloading removes the rifle scope and shows the reload gauge"),
                !pc.IsRifleScoped() && gamehud::shotStatus(game).phase==gamehud::ShotPhase::Reloading);
            capture(TEXT("4-Reload"));
            break;
        }
        case 16:
            equip(int(district::Weapon::Gatling));
            break;
        case 17:
            game.gatling.overheated=true;
            game.gatling.heat=game.weaponBehavior(game.weapon).heat.limit*.72f;
            test.TestTrue(TEXT("An overheated belt has a cooling gauge while rounds remain"),
                gamehud::shotStatus(game).phase==gamehud::ShotPhase::Cooling);
            capture(TEXT("5-Cooling"));
            break;
        default:
            pc.Game=MoveTemp(original);pc.ChaseView=originalChase;
            pc.SwitchInput();pc.UpdateCamera();
            return true;
        }
        return false;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarShotStatusTest,"Mapwar.Gameplay.WeaponHudStates",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarShotStatusTest::RunTest(const FString&) {
    using Phase=gamehud::ShotPhase;
    using district::Weapon;
    district::Runner runner;
    runner.equip(Weapon::Rifle);
    TestTrue(TEXT("The draw gauge starts empty"),gamehud::shotStatus(runner).phase==Phase::Drawing &&
        gamehud::shotStatus(runner).progress<.001f);
    runner.advanceFireCooldown(runner.weaponStats().drawSeconds()+.001f);
    TestTrue(TEXT("A drawn and loaded rifle is ready"),gamehud::shotStatus(runner).phase==Phase::Ready);
    runner.startShot(Weapon::Rifle);
    runner.advanceFireCooldown(runner.ammoSpec(Weapon::Rifle).reloadSeconds*.5f);
    auto status=gamehud::shotStatus(runner);
    TestTrue(TEXT("The rifle's half-finished reload is represented by half the gauge"),
        status.phase==Phase::Reloading && FMath::IsNearlyEqual(status.progress,.5f));
    runner.advanceFireCooldown(runner.ammoSpec(Weapon::Rifle).reloadSeconds*.5f+.001f);
    TestTrue(TEXT("An inserted round still shows recovery before the rifle can fire"),
        gamehud::shotStatus(runner).phase==Phase::Cycling && runner.timeToNextShot()>0);
    runner.advanceFireCooldown(runner.timeToNextShot()+.001f);
    TestTrue(TEXT("The ready mark appears when the chamber can fire"),gamehud::shotStatus(runner).phase==Phase::Ready && runner.readyToFire());
    runner.equip(Weapon::Gatling);
    runner.advanceFireCooldown(runner.weaponStats().drawSeconds()+.001f);
    TestTrue(TEXT("A cold barrel is distinct from a ready barrel"),gamehud::shotStatus(runner).phase==Phase::Cold);
    runner.setGatlingTrigger(true);
    runner.advanceFireCooldown(runner.weaponBehavior(Weapon::Gatling).heat.warmupSeconds*.5f);
    status=gamehud::shotStatus(runner);
    TestTrue(TEXT("The actual drum warmup timer drives its progress"),status.phase==Phase::Spooling &&
        FMath::IsNearlyEqual(status.progress,.5f));
    runner.gatling.overheated=true;
    runner.gatling.heat=runner.weaponBehavior(Weapon::Gatling).heat.limit*.25f;
    status=gamehud::shotStatus(runner);
    TestTrue(TEXT("The cooling arc advances as heat drains"),status.phase==Phase::Cooling && FMath::IsNearlyEqual(status.progress,.75f));
    runner.ammo[int(Weapon::Gatling)]={};
    TestTrue(TEXT("An exhausted belt stays empty even during heat recovery"),gamehud::shotStatus(runner).phase==Phase::Empty);

    // With text suppressed, the combat HUD must still draw input, vitality, ammo and loadout.
    district::Round game;
    FMapwarBindings keys;
    std::vector<menu::Glyph> symbols;
    std::array<bool,district::weapons.size()> slots{};
    menu::Canvas ui{
        [](menu::Rect,menu::Ink){},[](float,float,float,const char*,menu::Ink){},0,0,
        [&](menu::Rect,int slot,menu::Ink){slots[slot]=true;},
        [&](menu::Rect,menu::Glyph glyph,menu::Ink){symbols.push_back(glyph);},
        [&](menu::Rect,int slot,int){slots[slot]=true;}
    };
    gamehud::draw(ui,game,keys,0);
    const auto saw=[&](menu::Glyph glyph){return std::find(symbols.begin(),symbols.end(),glyph)!=symbols.end();};
    TestTrue(TEXT("Controls, vitality, loaded ammo and all slots remain identifiable without words"),
        saw(menu::Glyph::Move) && saw(menu::Glyph::Mouse) && saw(menu::Glyph::Reload) && saw(menu::Glyph::Health) &&
        saw(menu::Glyph::Ammo) && std::all_of(slots.begin(),slots.end(),[](bool present){return present;}));
    symbols.clear();
    game.elapsed=20;
    game.equip(Weapon::Rifle);
    game.drawRemaining=0;
    game.startShot(Weapon::Rifle);
    game.protection=.5f;
    gamehud::draw(ui,game,keys,0);
    TestTrue(TEXT("Reload and spawn protection have distinct icons after hints expire"),
        saw(menu::Glyph::Reload) && saw(menu::Glyph::Shield) && !saw(menu::Glyph::Move));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarWeaponReticlesTest,"Mapwar.Gameplay.WeaponReticles",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarWeaponReticlesTest::RunTest(const FString&) {
    for (const auto& context:GEngine->GetWorldContexts()) {
        if (context.WorldType!=EWorldType::Game || !context.World()) continue;
        auto* pc=Cast<AMapwarController>(context.World()->GetFirstPlayerController());
        if (pc && pc->LoadError.IsEmpty()) {
            if (auto* hud=Cast<AMapwarHUD>(pc->GetHUD())) {
                ADD_LATENT_AUTOMATION_COMMAND(FExerciseWeaponReticles(*pc,*hud,*this));
                return true;
            }
        }
    }
    AddError(TEXT("The playable district and its HUD must be loaded"));
    return false;
}
#endif
