#include "MapwarGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MapwarRunner.h"
#include "ToyArmory.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "UnrealClient.h"

namespace {
using district::Weapon;
using district::WeaponVariant;
enum class ReviewView { Cards,FirstPerson,ThirdPerson,ReturnToSlot };
struct ReviewShot { Weapon slot; WeaponVariant variant; ReviewView view; };
constexpr const TCHAR* slotNames[]={TEXT("Pencil"),TEXT("MachineGun"),TEXT("Shotgun"),TEXT("Rifle"),TEXT("Gatling"),TEXT("Bazooka"),TEXT("Grenade")};
constexpr const TCHAR* variantNames[]={TEXT("Starter"),TEXT("Quick"),TEXT("Custom"),TEXT("Heavy")};

bool showsPart(UProceduralMeshComponent* component,const toyarmory::Part& expected) {
    if (!component) return false;
    const auto* section=component->GetProcMeshSection(0);
    if (!section) return expected.indices.IsEmpty();
    if (section->ProcVertexBuffer.Num()!=expected.positions.Num() || section->ProcIndexBuffer.Num()!=expected.indices.Num()) return false;
    for (int i=0;i<expected.indices.Num();++i)
        if (section->ProcIndexBuffer[i]!=uint32(expected.indices[i])) return false;
    for (int i=0;i<expected.positions.Num();++i)
        if (!section->ProcVertexBuffer[i].Position.Equals(expected.positions[i],.002)) return false;
    return true;
}
}

class FReviewWeaponVariants final : public IAutomationLatentCommand {
    AMapwarController& pc;
    FAutomationTestBase& test;
    const district::Round original;
    const bool originalChase;
    const int originalEquipmentSlot;
    const district::Loadout originalPending;
    TArray<ReviewShot> shots;
    int index=0;
    enum class Phase { Select,Settle,Write } phase=Phase::Select;
    double changed=0;
    uint64 selectedFrame=0;
    district::Point eye{};
    float yaw=0;
    FString path;

    void click(menu::Rect button) {
        pc.EquipmentInput(button.x+button.w*.5f,button.y+button.h*.5f,true);
    }
    void restore() {
        pc.Game=original;
        pc.EquipmentOpen=false;
        pc.EquipmentSlot=originalEquipmentSlot;
        pc.PendingEquipment=originalPending;
        pc.ChaseView=originalChase;
        pc.SwitchInput();
        pc.UpdatePlayers(0);
        pc.UpdateCamera();
    }
    void select(const ReviewShot& shot) {
        auto& game=pc.Game;
        if (shot.view==ReviewView::Cards) {
            if (!pc.EquipmentOpen) click(menu::equipmentStart);
            click(menu::equipmentCategory(int(shot.slot)));
            int row=0,count=0;
            for (int v=0;v<4;++v) if (district::weaponVariantAvailable(shot.slot,WeaponVariant(v))) {
                if (v==int(shot.variant)) row=count;
                ++count;
            }
            click(menu::equipmentChoice(row,count));
            test.TestTrue(TEXT("The equipment card selector displays the requested slot and draft model"),
                pc.EquipmentOpen && pc.EquipmentSlot==int(shot.slot) && pc.PendingEquipment[int(shot.slot)]==shot.variant);
        } else {
            if (pc.EquipmentOpen) {
                click(menu::equipmentBack);
                game.mode=district::Mode::Explore;
                game.start(game.mapStart.x,game.mapStart.y);
                game.elapsed=30;
                game.protection=0;
                eye=game.player;
                for (int step=0;step<36;++step) {
                    const float candidate=step*district::pi/18;
                    const auto direction=district::viewDirection(candidate,0);
                    if (game.clear(eye,district::along(eye,direction,-5)) && game.clear(eye,district::along(eye,direction,15))) {
                        yaw=candidate;
                        break;
                    }
                }
                pc.SwitchInput();
            }
            if (shot.view!=ReviewView::ReturnToSlot) {
                auto selected=game.loadout;
                selected[int(shot.slot)]=shot.variant;
                game.setLoadout(selected);
            }
            game.equip(shot.slot);
            game.player=eye;game.yaw=yaw;game.pitch=-.06f;
            pc.ChaseView=shot.view==ReviewView::ThirdPerson;
        }
        changed=FPlatformTime::Seconds();
        selectedFrame=GFrameCounter;
        phase=Phase::Settle;
    }
    bool actorsReady(const ReviewShot& shot) const {
        const bool chase=shot.view==ReviewView::ThirdPerson;
        return pc.Game.drawRemaining<=0 && pc.LocalBody->VisibleSlot()==int(shot.slot)
            && pc.HandMarker->VisibleSlot()==int(shot.slot) && pc.LocalBody->VisibleVariant()==shot.variant
            && pc.HandMarker->VisibleVariant()==shot.variant && pc.LocalBody->IsHidden()!=chase && pc.HandMarker->IsHidden()==chase;
    }
    void checkGeometry(const ReviewShot& shot) {
        const auto& prop=toyarmory::get(shot.slot,shot.variant);
        for (auto* actor:{pc.LocalBody.Get(),pc.HandMarker.Get()}) {
            auto* body=Cast<UProceduralMeshComponent>(actor->GetDefaultSubobjectByName(TEXT("ToyAttachment")));
            auto* rotor=Cast<UProceduralMeshComponent>(actor->GetDefaultSubobjectByName(TEXT("ToyRotor")));
            test.TestTrue(TEXT("The actor carries the selected model's vertices, triangles and rotor"),
                showsPart(body,prop.body) && showsPart(rotor,prop.rotor));
            if (body && !actor->IsHidden()) {
                const auto pulse=body->GetComponentTransform().TransformPosition(prop.tip);
                test.TestTrue(TEXT("The visible actor's flash origin follows this model's Pulse socket"),
                    pulse.Equals(actor->MuzzleWorld(),.1));
            }
        }
    }
public:
    FReviewWeaponVariants(AMapwarController& controller,FAutomationTestBase& checks)
        :pc(controller),test(checks),original(controller.Game),originalChase(controller.ChaseView),
         originalEquipmentSlot(controller.EquipmentSlot),originalPending(controller.PendingEquipment) {
        for (int i=1;i<int(district::weapons.size());++i) shots.Add({Weapon(i),WeaponVariant::Custom,ReviewView::Cards});
        for (int i=0;i<int(district::weapons.size());++i) {
            WeaponVariant last=WeaponVariant::Starter;
            for (int v=0;v<4;++v) if (district::weaponVariantAvailable(Weapon(i),WeaponVariant(v))) {
                last=WeaponVariant(v);
                shots.Add({Weapon(i),last,ReviewView::FirstPerson});
            }
            if (i) shots.Add({Weapon(i),last,ReviewView::ThirdPerson});
        }
        shots.Add({Weapon::MachineGun,WeaponVariant::Heavy,ReviewView::ReturnToSlot});
    }
    bool Update() override {
        const auto& shot=shots[index];
        if (phase==Phase::Select) {
            select(shot);
            return false;
        }
        const double now=FPlatformTime::Seconds();
        if (phase==Phase::Settle) {
            if (GFrameCounter-selectedFrame<3 || now-changed<.35) return false;
            if (shot.view!=ReviewView::Cards) {
                if (!actorsReady(shot)) {
                    if (now-changed<4.) return false;
                    test.AddError(FString::Printf(TEXT("Actor binding failed to settle for %s / %s"),slotNames[int(shot.slot)],variantNames[int(shot.variant)]));
                    restore();return true;
                }
                checkGeometry(shot);
            }
            if (shot.view==ReviewView::ReturnToSlot) {
                test.TestTrue(TEXT("Switching back restores the previously equipped shop model"),pc.Game.loadout[int(shot.slot)]==shot.variant);
                restore();return true;
            }
            const auto prefix=shot.view==ReviewView::Cards ? TEXT("Cards") :
                shot.view==ReviewView::FirstPerson ? TEXT("First") : TEXT("Third");
            path=FPaths::ScreenShotDir()/FString::Printf(TEXT("Variant-%s-%s-%s.png"),prefix,slotNames[int(shot.slot)],variantNames[int(shot.variant)]);
            FScreenshotRequest::RequestScreenshot(path,true,false);
            phase=Phase::Write;changed=now;
            return false;
        }
        if (FScreenshotRequest::IsScreenshotRequested() || IFileManager::Get().FileSize(*path)<=0) {
            if (now-changed<5.) return false;
            test.AddError(TEXT("Missing staged weapon capture ")+path);
            restore();return true;
        }
        ++index;
        phase=Phase::Select;
        return false;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWeaponVariantCapture,"Mapwar.Visual.WeaponVariants",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FWeaponVariantCapture::RunTest(const FString&) {
    for (const auto& context:GEngine->GetWorldContexts()) {
        if (context.WorldType!=EWorldType::Game || !context.World()) continue;
        auto* pc=Cast<AMapwarController>(context.World()->GetFirstPlayerController());
        if (pc && pc->Game.screen==district::Screen::Start && pc->Room.Stage==ERoomStage::Offline
            && !pc->Game.nav.empty() && pc->LoadError.IsEmpty()) {
            ADD_LATENT_AUTOMATION_COMMAND(FReviewWeaponVariants(*pc,*this));
            return true;
        }
    }
    AddError(TEXT("The staged game must open at the offline title screen with its district loaded"));
    return false;
}
#endif
