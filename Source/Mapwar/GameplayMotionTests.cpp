#include "CharacterMotion.h"
#if WITH_DEV_AUTOMATION_TESTS
#include <set>
#include "MapwarGame.h"
#include "MapwarRunner.h"
#include "MapwarBodyMesh.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "ProceduralMeshComponent.h"

namespace {
std::set<std::string> exerciseControls(const motion::Bank& bank) {
    std::set<std::string> seen;
    motion::Player p;
    motion::Input i;
    auto tick=[&](int frames=1) {
        while (frames-->0) {
            p.advance(bank,i,1.f/60);
            seen.insert(p.body.name);
            seen.insert(p.arms.name);
        }
    };
    auto rest=[&]() { i.speed=i.forward=i.right=i.vertical=i.crouch=0;i.sprint=i.trigger=i.air=false;tick(62); };
    for (int slot=0;slot<7;++slot) {
        i={};i.weapon=static_cast<district::Weapon>(slot);p.reset();
        tick(62);
        i.pitch= .5f;tick();i.pitch=-.5f;tick();i.pitch=0;
        for (int gait=0;gait<3;++gait) {
            i.crouch=float(gait==2);i.sprint=gait==1;i.speed=i.sprint?8.f:3.f;
            for (int d=0;d<8;++d) {
                i.forward=std::cos(d*.78539816f);i.right=std::sin(d*.78539816f);
                tick(38);
                ++i.shots;i.trigger=true;tick(4);i.trigger=false;tick(52);
            }
        }
        rest();
        for (int position=0;position<7;++position) {
            rest();
            i.speed=position==1 || position==2 || position==3 || position==5 ? 3.f : 0.f;
            i.forward=position==1 || position==5;
            i.right=position==2 ? -1.f : position==3 ? 1.f : 0.f;
            i.crouch=float(position==4 || position==5);i.air=position==6;
            i.vertical=i.air?3.f:0.f;
            tick(40);
            i.heavySwing=true;
            ++i.shots;i.trigger=true;tick(i.weapon==district::Weapon::Spade ? 58 : 28);
            ++i.shots;tick(28);i.trigger=false;tick(42);
        }
        rest();
        i.weapon=static_cast<district::Weapon>((slot+1)%7);tick(70);
        i.weapon=static_cast<district::Weapon>(slot);tick(70);
    }
    i={};i.weapon=district::Weapon::Spade;p.reset();tick(60);
    i.air=true;i.vertical=4;tick(28);i.secondJump=true;tick(50);
    i.weapon=district::Weapon::Rifle;tick(60);i.weapon=district::Weapon::Spade;tick(60);
    rest();i.weapon=district::Weapon::Rifle;tick(60);i.zoom=true;tick(60);++i.shots;tick(30);i.zoom=false;tick(34);
    i.weapon=district::Weapon::Gatling;tick(60);i.spinning=i.trigger=true;tick(10);
    i.spinning=i.trigger=false;tick(35);i.spinning=i.trigger=true;tick(40);++i.shots;tick(8);
    i.spinning=i.trigger=false;tick(50);
    for (int side=0;side<4;++side) {i.hitSide=side;i.health-=100;tick(30);}
    ++i.life;tick(110);
    i.armed=false;tick(60);i.pitch=.5f;tick();i.pitch=-.6f;tick();i.pitch=0;tick(55);
    i.turn=-90;tick();i.turn=90;tick();i.turn=0;tick();
    i.air=true;i.vertical=4;tick(25);i.vertical=0;tick(12);i.vertical=-3;tick(22);i.air=false;tick(40);
    i.forward=1;i.speed=4;tick(55);i.sprint=true;i.speed=8;tick(45);
    i.sprint=false;tick(40);i.air=true;tick(45);i.air=false;tick(40);
    i.forward=-1;i.turn=-30;tick(40);i.forward=1;i.turn=30;tick(40);i.turn=0;
    rest();i.forward=1;i.speed=8;i.sprint=true;tick(50);rest();
    i.armed=true;i.speed=6;i.forward=1;tick(50); // Unboosted horizontal momentum after a blast.
    // Visit every armed takeoff, flight phase and landing, including eight
    // directions of travel. Sustain the trigger between airborne shots.
    for (int slot=0;slot<7;++slot) {
        i={};i.weapon=static_cast<district::Weapon>(slot);p.reset();tick(62);
        i.flying=true;tick(3);i.flying=false;
        for (int d=-1;d<8;++d) {
            rest();
            i.speed=d<0 ? 0.f : 4.f;
            i.forward=d<0 ? 0.f : std::cos(d*.78539816f);
            i.right=d<0 ? 0.f : std::sin(d*.78539816f);
            i.air=true;i.vertical=4;tick(20);i.trigger=true;tick(3);i.trigger=false;
            i.vertical=0;tick(10);i.vertical=-4;tick(15);i.air=false;tick(22);
        }
        rest();i.speed=6;i.forward=1;tick(40); // Forward momentum without a sprint input.
        rest();i.turn=-80;tick();i.turn=80;tick();i.turn=0;
        i.forward=1;i.speed=7;i.sprint=true;tick(35);rest();
        i.speed=4;i.forward=1;tick(28);i.sprint=true;tick(36);i.sprint=false;tick(33);
        i.forward=-1;i.turn=-40;tick(34);i.forward=1;i.turn=40;tick(34);
        for (int side=0;side<4;++side) {i.hitSide=side;i.health-=10;tick(30);}
        ++i.life;tick(95);
    }
    i={};i.armed=false;p.reset();tick(70);
    for (int side=0;side<4;++side) {i.hitSide=side;i.health-=10;tick(30);}
    ++i.life;tick(96);
    i.flying=true;tick(2);
    seen.erase("");return seen;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarGameplayMotionTest,"Mapwar.Gameplay.CharacterMotions",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarGameplayMotionTest::RunTest(const FString&) {
    AMapwarController* pc=nullptr;
    for (const auto& context:GEngine->GetWorldContexts())
        if (context.WorldType==EWorldType::Game && context.World())
            pc=Cast<AMapwarController>(context.World()->GetFirstPlayerController());
    if (!TestTrue(TEXT("Game and playable rigs loaded"),pc && pc->LoadError.IsEmpty())) return false;
    for (int rig=0;rig<int(playable::characters.size());++rig) {
        if (!pc->EnsureCharacter(rig)) return false;
        auto model=pc->CharacterModels[rig];
        if (!TestTrue(TEXT("Runtime motion bank"),model.IsValid() && model->animations.clips.size()==927)) return false;
        const auto& bank=model->animations;
        for (const char* digit:{"Thumb","Index","Middle","Ring","Little"}) for (char side:{'L','R'}) {
            const std::string name=std::string(digit)+"3"+side;
            auto joint=std::find_if(model->bones.begin(),model->bones.end(),[&](const auto& b){return b.name==name;});
            TestTrue(TEXT("Distal finger joint is driven by the gameplay bank"),joint!=model->bones.end() && joint->animationIndex==bank.index(name) && joint->animationIndex>=0);
        }
        motion::Player gaitPlayer;
        motion::Input gaitInput;gaitInput.speed=3.f;gaitInput.forward=1.f;
        for (int i=0;i<83;++i) gaitPlayer.advance(bank,gaitInput,1.f/60);
        const float phase=std::fmod(gaitPlayer.body.time,bank.clips.at(gaitPlayer.body.name).duration)/bank.clips.at(gaitPlayer.body.name).duration;
        gaitInput.right=gaitInput.forward=.7f;
        gaitPlayer.advance(bank,gaitInput,0.f);
        TestTrue(TEXT("Steering keeps the current step"),FMath::IsNearlyEqual(phase,gaitPlayer.body.time/bank.clips.at(gaitPlayer.body.name).duration,.0001f));
        motion::Player melee;
        motion::Input held;held.weapon=district::Weapon::Spade;held.heavySwing=true;
        for (int n=0;n<60;++n) melee.advance(bank,held,1.f/60);
        held.shots++;held.trigger=true;melee.advance(bank,held,0);
        const float cycle=district::heavySwingInterval;
        for (int step=0;step<4;++step) melee.advance(bank,held,cycle*.115f);
        TestTrue(TEXT("The complete anticipation fits before the stroke"),melee.arms.name=="Spade_Windup" &&
            melee.arms.time>bank.clips.at(melee.arms.name).duration*.90f);
        melee.advance(bank,held,cycle*.12f);
        TestTrue(TEXT("A render frame can cross into the stroke without losing time"),
            melee.arms.name=="Spade_Swoosh" && melee.arms.time>.05f);
        for (int n=0;n<35;++n) melee.advance(bank,held,1.f/60);
        TestTrue(TEXT("The spade is back in its carry by the next use"),melee.arms.name=="Spade_Ready");
        held.air=true;held.pitch=.45f;
        for (int n=0;n<20;++n) melee.advance(bank,held,1.f/60);
        TestTrue(TEXT("Holding the button in flight creates no extra swing"),melee.arms.name.empty());
        for (const bool heavy:{false,true}) for (const float dt:{1.f/144,1.f/30,.12f}) {
            motion::Player player;
            motion::Input input;
            input.weapon=district::Weapon::Spade;
            input.heavySwing=heavy;
            player.advance(bank,input,dt);
            ++input.shots;
            input.trigger=true;
            player.advance(bank,input,0);
            TestFalse(TEXT("Pressing melee starts anticipation silently"),player.swingSound);
            float sound=-1.f,contact=-1.f;
            int sounds=0,contacts=0;
            for (int frame=1;frame*dt<1.4f;++frame) {
                player.advance(bank,input,dt);
                if (player.swingSound) {++sounds;sound=frame*dt;}
                if (player.swingContact) {++contacts;contact=frame*dt;}
            }
            TestTrue(TEXT("Holding one stroke produces one swish and one contact"),
                sounds==1 && contacts==1 && sound<=contact && player.heavySound==heavy);
            const float expected=(heavy ? district::heavySwingInterval*.64f : district::weapons[0].interval*.43f)-.075f;
            TestTrue(TEXT("Swish envelope and contact meet on the stroke"),contact>=expected-.001f &&
                contact<expected+dt+.001f && FMath::Abs(sound+(heavy ? .086f : .044f)-expected)<=dt+.001f);
            ++input.shots;
            player.advance(bank,input,0);
            input.weapon=district::Weapon::Rifle;
            for (int frame=0;frame*dt<1.f;++frame) {
                player.advance(bank,input,dt);
                if (player.swingSound || player.swingContact) { AddError(TEXT("Cancelled melee played a late cue")); break; }
            }
        }
        const auto seen=exerciseControls(model->animations);
        for (const auto& pair:model->animations.clips)
            if (!seen.count(pair.first)) AddError(FString::Printf(TEXT("%s has no exercised binding for %s"),
                UTF8_TO_TCHAR(playable::characters[rig].name),UTF8_TO_TCHAR(pair.first.c_str())));
        for (int slot=0;slot<7;++slot) {
            motion::Player jumping;motion::Input input;input.weapon=static_cast<district::Weapon>(slot);
            const auto prefix=std::string(motion::weaponName(input.weapon))+"_";
            auto frames=[&](int count) {while (count-->0) jumping.advance(model->animations,input,1.f/60);};
            frames(70);input.right=1;input.speed=4;input.vertical=5;input.air=true;frames(14);
            TestTrue(TEXT("Airborne pose carries the equipped prop"),jumping.body.name==prefix+"JumpRiseR" && jumping.arms.name.empty());
            const float riseClock=jumping.body.time;
            input.right=-1;frames(1);
            TestTrue(TEXT("In-air steering retains phase progress"),jumping.body.name==prefix+"JumpRiseL" && jumping.body.time>riseClock);
            input.right=1;input.shots++;input.trigger=true;frames(1);
            TestTrue(TEXT("A shot in the air keeps the directional legs"),jumping.body.name==prefix+"JumpRiseR" && !jumping.arms.name.empty());
            input.air=false;input.trigger=false;frames(1);
            TestTrue(TEXT("Moving landing retains weapon and direction"),jumping.body.name==prefix+"LandR");
        }
        auto* actor=pc->GetWorld()->SpawnActor<AMapwarRunner>();
        actor->SetModel(model,pc->CharacterTextures[rig],pc->PulseMaterial,rig!=0);
        auto* mesh=actor->BodyComponent();
        const auto* rigMesh=CastChecked<UMapwarBodyMesh>(mesh->GetSkinnedAsset());
        runner::Pose referencePose;
        referencePose.crouch=.45f;referencePose.speed=4.f;referencePose.stride=.8f;
        referencePose.hair[2].turn=.35f;
        actor->SetPose(referencePose);
        std::vector<runner::Sample> reference;
        runner::deform(*model,referencePose,reference);
        const auto gpuPositions=mesh->SamplePositions();
        double maxDifference=0.;
        for (int i=0;i<gpuPositions.Num();++i) {
            if (rigMesh->SourceToRender[i]==INDEX_NONE) continue;
            const auto p=reference[i].position;
            maxDifference=FMath::Max(maxDifference,FVector::Distance(gpuPositions[i],FVector(p.z,-p.x,p.y)*100.));
        }
        TestTrue(FString::Printf(TEXT("GPU bind weights and pose match the reference mesh (max %.4f cm)"),maxDifference),maxDifference<.03);
        motion::Input state;state.weapon=district::Weapon::Shotgun;
        const FVector feet(200,200,0);
        for (int n=0;n<65;++n) actor->PoseAt(feet,0,0,false,1.f/60,&state,false);
        actor->PoseAt(feet,0,0,false,1.f/60,&state);
        const auto rest=mesh->SamplePositions();
        const auto mount=actor->MuzzleWorld();
        state.shots++;state.trigger=true;
        for (int n=0;n<8;++n) actor->PoseAt(feet,0,0,false,1.f/60,&state);
        TestTrue(TEXT("Actual shot starts shotgun pulse"),actor->Animation().arms.name=="Shotgun_Pulse");
        TestTrue(TEXT("Muzzle follows animated prop"),FVector::Dist(mount,actor->MuzzleWorld())>.25);
        const auto& posed=mesh->SamplePositions();
        int changed=0;
        for(int k=0;k<rest.Num();++k) if (FVector::DistSquared(rest[k],posed[k])>.04) ++changed;
        TestTrue(TEXT("Shot reaches the rendered character mesh"),changed>rest.Num()/20);
        state.trigger=false;
        for (int n=0;n<65;++n) actor->PoseAt(feet,0,1,false,1.f/60,&state,false);
        actor->PoseAt(feet,0,1,false,1.f/60,&state);
        float sole=1000.f,crown=-1000.f;
        for (const auto& v:mesh->SamplePositions()) {
            sole=FMath::Min(sole,float(v.Z));crown=FMath::Max(crown,float(v.Z));
        }
        TestTrue(TEXT("Crouching plants the feet and fits the gameplay clearance"),
                 FMath::Abs(sole)<1.f && FMath::Abs(crown-100*district::crouchedHeight)<2.f);
        // Compare the actual thigh geometry in the standing and crouched meshes.
        // Translating the camera or the entire body alone cannot change this vector.
        const auto lowMesh=mesh->SamplePositions();
        if (!model->skirt.empty()) {
            // Compare the compact clothing path with the full reference on the same performed pose.
            runner::Pose crouch;crouch.crouch=1.f;crouch.crouchHeight=district::crouchedHeight;
            motion::Frame clip;
            model->animations.sample(model->animations.clips.at("Shotgun_Ready"),0,clip);
            runner::RenderPose palette;
            runner::deform(*model,crouch,reference,nullptr,&clip);
            runner::poseForRender(*model,crouch,&palette,nullptr,&clip,nullptr);
            bool exact=palette.bones.size()==model->bones.size() && palette.skirt.size()==model->skirtVertices.size();
            for (size_t i=0;exact && i<palette.skirt.size();++i)
                exact=FMemory::Memcmp(&reference[model->skirtVertices[i]],&palette.skirt[i],sizeof(runner::Sample))==0;
            auto* cloth=CastChecked<UProceduralMeshComponent>(actor->GetRootComponent());
            TestTrue(TEXT("Crouching draws only the corrected clothing section with its reference positions and normals"),
                exact && !mesh->IsMaterialSectionShown(1,0) && cloth->IsMeshSectionVisible(0) &&
                cloth->GetProcMeshSection(0)->ProcVertexBuffer.Num()==int(palette.skirt.size()));
        }
        int landmark[3]={INDEX_NONE,INDEX_NONE,INDEX_NONE};
        const char* joints[]={"ThighL","ShinL","FootL"};
        for (int j=0;j<3;++j) {
            float closest=MAX_flt;
            for (int v=0;v<rest.Num();++v) {
                const auto& vertex=model->vertices[v];
                const auto& bone=model->bones[vertex.joints[0]];
                if (bone.name!=joints[j]) continue;
                const auto p=vertex.position,b=bone.pivot;
                const float d=FMath::Square(p.x-b.x)+FMath::Square(p.y-b.y)+FMath::Square(p.z-b.z);
                if (d<closest) {closest=d;landmark[j]=v;}
            }
        }
        if (TestTrue(TEXT("Hip, knee and ankle have skinned landmarks"),landmark[0]>=0 && landmark[1]>=0 && landmark[2]>=0)) {
            const auto kneeAngle=[&](const auto& meshVertices) {
                const auto upper=(meshVertices[landmark[0]]-meshVertices[landmark[1]]).GetSafeNormal();
                const auto lower=(meshVertices[landmark[2]]-meshVertices[landmark[1]]).GetSafeNormal();
                return FMath::RadiansToDegrees(FMath::Acos(FVector::DotProduct(upper,lower)));
            };
            const double fold=kneeAngle(rest)-kneeAngle(lowMesh);
            const double drop=rest[landmark[0]].Z-lowMesh[landmark[0]].Z;
            TestTrue(FString::Printf(TEXT("Crouch lowers the hip %.1f cm and bends the knee %.1f degrees"),drop,fold),
                     drop>25. && fold>35.);
        }
        state={};state.weapon=district::Weapon::Spade;
        for (int n=0;n<64;++n) actor->PoseAt(feet,0,0,false,1.f/60,&state,false);
        TestTrue(TEXT("The support hand is free during the carry"),actor->SpadeSupport<.001f);
        ++state.shots;state.trigger=true;
        for (int n=0;n<31;++n) {
            actor->PoseAt(feet,0,0,false,1.f/60,&state,false);
            TestTrue(TEXT("The support hand stays free for the light swing"),actor->SpadeSupport<.001f);
        }
        state.trigger=false;actor->PoseAt(feet,0,0,false,1.f/60,&state,false);
        ++state.shots;state.trigger=state.heavySwing=true;
        for (int n=0;n<24;++n) actor->PoseAt(feet,0,0,false,1.f/60,&state,false);
        TestTrue(TEXT("Both hands close on the sampled spade stroke"),actor->SpadeSupport>.995f);
        for (int n=0;n<40;++n) actor->PoseAt(feet,0,0,false,1.f/60,&state,false);
        TestTrue(TEXT("The support hand releases after the stroke"),actor->SpadeSupport<.001f);
        state={};state.weapon=district::Weapon::Spade;state.sprint=true;
        for (float hz:{30.f,60.f,120.f}) {
            const float dt=1.f/hz;
            FVector position=feet;
            for (int n=0;n<int(hz);++n) actor->PoseAt(position,0,0,false,dt,&state,false);
            int contacts=0,previousSide=-1;
            bool aligned=true;
            for (int n=0;n<int(3*hz);++n) {
                position.X+=800.f*dt;
                auto cue=actor->PoseAt(position,0,0,false,dt,&state,false);
                if (n<int(hz) || cue.effect==gameaudio::Silent) continue;
                const auto& h=actor->SoleHeights();
                const int side=h[0]<h[1] ? 0 : 1;
                aligned&=h[side]<=.0091f && side!=previousSide;
                previousSide=side;++contacts;
            }
            TestTrue(TEXT("Running sounds alternate on the displayed soles at 30, 60 and 120 Hz"),aligned && contacts>=7 && contacts<=9);
            TestEqual(TEXT("Stopping silences steps"),actor->PoseAt(position,0,0,false,dt,&state,false).effect,gameaudio::Silent);
        }
        auto* view=pc->GetWorld()->SpawnActor<AMapwarRunner>();
        view->SetModel(pc->MarkerModels[rig],pc->MarkerTextures[rig],pc->PulseMaterial);
        auto* hands=CastChecked<UProceduralMeshComponent>(view->GetRootComponent());
        for (int slot=0;slot<7;++slot) {
            view->SetWeapon(static_cast<district::Weapon>(slot));
            for (int s=0;s<7;++s) TestTrue(TEXT("Only the selected toy grip is visible"),
                hands->GetProcMeshSection(s) && hands->IsMeshSectionVisible(s)==(s==slot));
        }
        for (int slot=1;slot<7;++slot) {
            state={};state.weapon=static_cast<district::Weapon>(slot);
            auto sample=[&](float pitch) {
                state.pitch=pitch;
                for (int n=0;n<65;++n) actor->PoseAt(feet,0,0,false,1.f/60,&state,false);
                view->SetWeapon(state.weapon);
                view->SetViewProp(FTransform::Identity,*actor);
                return hands->GetProcMeshSection(slot);
            };
            const auto before=sample(0.f)->ProcVertexBuffer;
            const auto* aimed=sample(.7f);
            const auto& marker=*pc->MarkerModels[rig];
            bool moved=false,pinned=true;
            int index=0;
            for (size_t vertex=0;vertex<marker.viewArm.size();++vertex) {
                if (marker.vertices[vertex].joints[0]!=unsigned(slot+1)) continue;
                const double delta=FVector::Dist(before[index].Position,aimed->ProcVertexBuffer[index].Position);
                if (FMath::Abs(marker.viewArm[vertex][3])<.001f) pinned&=delta<.001;
                else moved|=delta>.05;
                ++index;
            }
            TestTrue(TEXT("Generated forearms follow the aim while rigid view grips stay on the toy"),
                moved && pinned && index==before.Num());
        }
        if (rig==0) {
            auto* attachment=CastChecked<UProceduralMeshComponent>(actor->GetDefaultSubobjectByName(TEXT("ToyAttachment")));
            auto* rotor=CastChecked<UProceduralMeshComponent>(actor->GetDefaultSubobjectByName(TEXT("ToyRotor")));
            state={};
            state.armed=false;
            state.weapon=district::Weapon::Gatling;
            actor->PoseAt(feet,0,0,false,1.f/60,&state,false);
            const auto* barrel=rotor->GetProcMeshSection(0);
            TestTrue(TEXT("Switching to the gatling while unarmed hides both the weapon and its loaded rotor"),
                barrel && !barrel->ProcVertexBuffer.IsEmpty() && !attachment->GetVisibleFlag() && !rotor->GetVisibleFlag());
            state.armed=true;
            actor->PoseAt(feet,0,0,false,1.f/60,&state,false);
            TestTrue(TEXT("Drawing the weapon reveals both components"),attachment->GetVisibleFlag() && rotor->GetVisibleFlag());
            pc->GetWorld()->SendAllEndOfFrameUpdates();
            actor->PoseAt(feet,0,0,false,1.f/60,&state,false);
            TestFalse(TEXT("A pose with unchanged visibility keeps the rotor render state"),rotor->IsRenderStateDirty());
        }
        view->Destroy();
        actor->Destroy();
    }
    // Replay the same ordered snapshot and pose messages consumed by a connected guest.
    FMapwarRoom viewer;
    viewer.Stage=ERoomStage::Playing;viewer.LocalId=1;
    viewer.Seats.Add(0);viewer.Seats.Add(1);
    district::Round replica;
    viewer.Line(TEXT("DATA 0 POSE 0 0 0 19 124 1 0 104 80"),replica);
    TestTrue(TEXT("Remote weapon, zoom, sprint and pitch reach the observing seat"),
             viewer.Seats[0].PoseBits==19 && FMath::IsNearlyEqual(viewer.Seats[0].AimPitch,FMath::DegreesToRadians(34.f)));
    TestTrue(TEXT("The local guest sees its jump phase and hit side"),
             replica.usedAirJump && replica.airborne && replica.hitSide==1);
    viewer.Line(TEXT("DATA 0 POSE 0 0 0 0 90 1 1 0 90"),replica);
    TestEqual(TEXT("A stale life cannot partly replace a pose packet"),viewer.Seats[0].PoseBits,19);
    auto original=pc->Game;
    const bool originalChase=pc->ChaseView;
    pc->Game.mode=district::Mode::FreeForAll;
    pc->Game.start(pc->Game.mapStart.x,pc->Game.mapStart.y);
    pc->ChaseView=false;pc->UpdateCamera();
    pc->Game.equip(district::Weapon::Bazooka);pc->UpdateCamera();
    pc->Game.advanceFireCooldown(district::weapons[int(district::Weapon::Bazooka)].drawSeconds()+.01f);
    const int shots=pc->Game.shots;
    pc->Game.shoot();pc->UpdateCamera();
    TestEqual(TEXT("Weapon simulation emitted the shot"),pc->Game.shots,shots+1);
    TestTrue(TEXT("Local first person uses the active character and visible weapon"),
        pc->LocalBody->Animation().arms.name=="Bazooka_Pulse" &&
        pc->HandMarker->VisibleSlot()==int(district::Weapon::Bazooka) && !pc->HandMarker->IsHidden());
    pc->ChaseView=originalChase;pc->Game=MoveTemp(original);pc->UpdateCamera();
    return true;
}
#endif
