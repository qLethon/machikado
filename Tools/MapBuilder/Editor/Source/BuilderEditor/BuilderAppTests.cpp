#include "BuilderController.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BuilderBlockTextures.h"
#include "MapBuilder.h"
#include "MapBuilderLayout.h"
#include "MapBuilderSave.h"
#include "MapwarRunner.h"
#include "Camera/CameraActor.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerInput.h"
#include "HAL/FileManager.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"
#include "Sound/SoundBase.h"
#include "UnrealClient.h"
#include "Widgets/Input/SEditableTextBox.h"

namespace {
ABuilderController* gameController() {
    for (const auto& context:GEngine->GetWorldContexts())
        if (auto* world=context.World(); world && context.WorldType==EWorldType::Game)
            if (auto* pc=Cast<ABuilderController>(world->GetFirstPlayerController())) return pc;
    return nullptr;
}
mapbuilder::Document fixture() {
    using namespace mapbuilder;
    Item notebook; notebook.id=1; notebook.prop="binder_notebook"; notebook.pos={12,0,45}; notebook.surfaceZ=45;
    notebook.yaw=.32f;
    Item spawn; spawn.id=2; spawn.kind=Kind::Red; spawn.pos={0,-14,45}; spawn.surfaceZ=45;
    Item pad; pad.id=3; pad.kind=Kind::Pad; pad.pos={7,-14,45}; pad.surfaceZ=45; pad.landing={14,-14,45};
    return {"workbench-day",Symmetry::Off,{{1,notebook},{2,spawn},{3,pad}}};
}
void capture(const TCHAR* name) {
    FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir()/name,true,false);
}
}

class FExerciseBuilderApp : public IAutomationLatentCommand {
    ABuilderController& PC;
    FAutomationTestBase& Test;
    int Phase=0;
    int Character=0;
    int RailEdits=0;
    mapbuilder::Id RailAnchor=0;
    double Due=0;
    FVector EditEye{};
    void Tap(const FKey& key,float x=640,float y=400) {
        auto& input=*PC.PlayerInput;
        input.InputKey(FInputKeyEventArgs::CreateSimulated(key,IE_Pressed,1.f));
        input.ProcessInputStack({},0.f,false);
        PC.Builder->Tick(PC,0.f,x,y,false);
        input.InputKey(FInputKeyEventArgs::CreateSimulated(key,IE_Released,0.f));
        input.ProcessInputStack({},0.f,false);
    }
    void CtrlTap(const FKey& key) {
        auto& input=*PC.PlayerInput;
        input.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftControl,IE_Pressed,1.f));
        Tap(key);
        input.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftControl,IE_Released,0.f));
        input.ProcessInputStack({},0.f,false);
    }
    FVector2D MiddleDrag(float dx,float dy,bool shift=false) {
        auto& input=*PC.PlayerInput;
        auto send=[&](const FKey& key,EInputEvent event,float amount,int samples=-1) {
            input.InputKey(FInputKeyEventArgs::CreateSimulated(key,event,amount,samples));
        };
        send(EKeys::MiddleMouseButton,IE_Pressed,1.f);
        if (shift) send(EKeys::LeftShift,IE_Pressed,1.f);
        send(EKeys::MouseX,IE_Axis,dx,1);
        send(EKeys::MouseY,IE_Axis,dy,1);
        input.ProcessInputStack({},0.f,false);
        // Unreal may scale the raw event before exposing the mouse delta.
        FVector2D delta;
        PC.GetInputMouseDelta(delta.X,delta.Y);
        PC.Builder->Tick(PC,0.f,640,400,false);
        send(EKeys::MiddleMouseButton,IE_Released,0.f);
        if (shift) send(EKeys::LeftShift,IE_Released,0.f);
        input.ProcessInputStack({},0.f,false);
        return delta;
    }
public:
    FExerciseBuilderApp(ABuilderController& pc,FAutomationTestBase& test) : PC(pc),Test(test) {}
    bool Update() override {
        if (FPlatformTime::Seconds()<Due) return false;
        if (!Test.TestTrue(TEXT("The dedicated application starts in the builder, not the game title"),
            PC.Builder && FStringView(FApp::GetProjectName())==TEXT("MapwarBuilder") && !FModuleManager::Get().IsModuleLoaded(TEXT("Mapwar")))) return true;
        auto& builder=*PC.Builder;
        if (Phase==0) {
            if (!Test.TestEqual(TEXT("The dedicated application's cooked catalog contains 20 stages"),builder.Stages.Num(),20)) return true;
            Test.TestFalse(TEXT("A Back key cannot close the app from its root catalog"),builderui::catalogBackAction(false,true,false));
            Test.TestTrue(TEXT("Back from saved maps returns to the stage catalog"),builderui::catalogBackAction(true,true,false));
            Test.TestTrue(TEXT("The explicit exit action is available from the root"),builderui::catalogBackAction(false,false,true));
            for (const auto& large:std::array<std::pair<const TCHAR*,district::Point>,3>{{
                {TEXT("assembly-table"),{88,50,45}}, {TEXT("gym-mat"),{98,73,.75f}}, {TEXT("depot-plaza"),{108,78,0}}
            }}) {
                const int index=builder.Stages.IndexOfByPredicate([&](const auto& entry) {return entry.id==large.first;});
                if (!Test.TestTrue(TEXT("Each large preset loads from the packaged catalog"),
                    builder.Start(PC,index,{TCHAR_TO_UTF8(large.first),mapbuilder::Symmetry::Off,{}},FString()))) return true;
                const auto p=large.second;
                for (const float side:{-1.f,1.f}) {
                    const auto hit=mapbuilder::cast(PC.Game,{side*p.x,p.y,p.z+3},{side*p.x,p.y,p.z-2},0,0,&PC.StagePick,false);
                    Test.TestTrue(TEXT("The mirrored far corners have real buildable floor, not a decorative surface"),
                        hit && std::abs(hit->pos.z-p.z)<.002f && mapbuilder::permitted(*hit,builder.Stages[index].build));
                }
                Test.TestTrue(TEXT("Large presets have no built-in launch pads"),PC.Game.jumpPads.empty());
                builder.Tick(PC,.01f,builderui::mode.x+4,builderui::mode.y+4,true);
                const auto before=PC.Game.player;
                for (int step=0;step<30;++step) PC.Game.update(1.f/120,1,0,false);
                Test.TestTrue(TEXT("The walk mode moves over the new preset's real floor"),
                    !builder.Cursor && PC.Game.player.x>before.x+.3f && std::abs(PC.Game.player.z-before.z)<.1f);
                builder.EndSession(PC);
            }
            capture(TEXT("Builder-Catalog.png"));
        } else if (Phase==1) {
            const auto stage=builder.Stages.IndexOfByPredicate([](const auto& s){return s.id==TEXT("workbench-day");});
            if (!Test.TestTrue(TEXT("Can start editing a packaged stage and load its prop"),
                builder.Start(PC,stage,fixture(),FString()))) return true;
            int retired=0;
            for (const auto& prop:builder.Props) retired+=int(prop.catalogHidden);
            Test.TestTrue(TEXT("Legacy sets are kept for saves, but excluded from new placement"),
                retired>0 && builder.Palette.Num()==builder.Props.Num()-retired &&
                builder.FindProp("binder_notebook") && builder.FindProp("binder_notebook")->catalogHidden);
            const auto* pen=builder.FindProp("stationery_supplies-pen-red");
            Test.TestTrue(TEXT("A loose pen is a separate prop in the palette"),
                pen && !pen->catalogHidden && builder.Palette.Contains(builder.PropIndex.FindRef(pen->id)));
            bool ordered=true;
            for (int i=1;i<builder.Palette.Num();++i) {
                const auto& a=builder.Props[builder.Palette[i-1]];
                const auto& b=builder.Props[builder.Palette[i]];
                const float da=FMath::Max3(a.size.x,a.size.y,a.size.z), db=FMath::Max3(b.size.x,b.size.y,b.size.z);
                ordered &= da<db || (da==db && a.id.Compare(b.id,ESearchCase::CaseSensitive)<0);
            }
            Test.TestTrue(TEXT("All pages are ordered by longest side and then ID"),ordered);
            auto* laptop=builder.FindProp("kenney-furniture-kit-laptop");
            Test.TestTrue(TEXT("A new desk accessory can load its packaged geometry"),
                laptop && builder.PrepareProp(*laptop) && laptop->geometry && !laptop->geometry->sections.IsEmpty());
            const auto all=builder.Palette;
            builder.Tick(PC,0,builderui::tab(2).x+4,builderui::tab(2).y+4,true);
            auto cover=all;
            cover.RemoveAll([&](int i){return builder.Props[i].role!=1;});
            Test.TestTrue(TEXT("Role tabs filter without changing size order"),!cover.IsEmpty() && builder.Palette==cover);
            builder.Tick(PC,0,builderui::tab(0).x+4,builderui::tab(0).y+4,true);
            Test.TestTrue(TEXT("All restores the full catalog"),builder.Palette==all && builder.PalettePage==0);
            builder.Selected=1;
            builder.Tick(PC,0,builderui::duplicate.x+4,builderui::duplicate.y+4,true);
            Test.TestTrue(TEXT("Duplicate begins a preview without changing the original or history"),
                builder.Active==decltype(builder.Active)::Prop && builder.Selected==1 &&
                builder.Map.doc.items.size()==3 && !builder.Map.canUndo() && builder.Yaw==.32f);
            builder.CommitAt(PC); // no valid surface: reject without adding a copy.
            Test.TestTrue(TEXT("Invalid placement leaves the document unchanged"),builder.Map.doc.items.size()==3);
            builder.CancelTool(PC);
            Test.TestTrue(TEXT("Cancel returns to the original selection without committing"),
                builder.Active==decltype(builder.Active)::Pick && builder.Selected==1 && !builder.Map.canUndo());
            builder.BeginDuplicate(PC);
            builder.PreviewAt(PC,mapbuilder::editor::FMapwarBuilder::WorldRay{{0,14,140},{0,14,40}});
            builder.CommitAt(PC);
            Test.TestTrue(TEXT("A valid duplicate has a fresh ID and can be undone"),
                builder.Map.doc.items.size()==4 && builder.Map.doc.items.contains(4) &&
                builder.Map.doc.items.at(4).prop=="binder_notebook" && builder.Map.canUndo());
            builder.ResetTool();
            builder.ApplyEdit(PC,builder.Map.undo(),false);
            builder.Selected=0;
            const int32* box=builder.PropIndex.Find(TEXT("kenney-furniture-kit-cardboardboxclosed"));
            const int32* car=builder.PropIndex.Find(TEXT("kenney-toy-car-kit-vehicle-speedster"));
            if (!Test.TestTrue(TEXT("The packaged catalog includes a box and toy car"),box && car)) return true;
            using Ray=mapbuilder::editor::FMapwarBuilder::WorldRay;
            builder.ChooseProp(PC,*box);
            builder.PreviewAt(PC,Ray{{0,14,80},{0,14,40}});
            const auto boxId=builder.Map.nextId;
            builder.CommitAt(PC);
            if (!Test.TestTrue(TEXT("The new box can be placed on the desk"),builder.Map.doc.items.contains(boxId))) return true;
            builder.ChooseProp(PC,*car);
            const Ray top{{.5f,14.5f,80},{.5f,14.5f,40}};
            const auto support=mapbuilder::cast(PC.Game,top.from,top.to,0,0,&PC.StagePick);
            builder.PreviewAt(PC,top);
            const auto carId=builder.Map.nextId;
            builder.CommitAt(PC);
            Test.TestTrue(TEXT("The toy car stacks on the actual upward-facing box mesh"),
                support && support->owner==boxId && builder.Map.doc.items.contains(carId) &&
                FMath::IsNearlyEqual(builder.Map.doc.items.at(carId).pos.z,support->pos.z,.001f) &&
                support->pos.z>builder.Map.doc.items.at(boxId).pos.z+.1f);
            builder.ResetTool();
            if (builder.Map.doc.items.contains(carId)) builder.ApplyEdit(PC,builder.Map.undo(),false);
            builder.ApplyEdit(PC,builder.Map.undo(),false);
            const auto* candy=builder.FindProp("kenney-food-kit-candy-bar");
            const auto* brick=builder.FindProp("kenney-brick-kit-bevel-hq-brick-1x1");
            if (!Test.TestTrue(TEXT("The shipped catalog contains tabletop food and tiny bricks"),candy && brick)) return true;
            builder.ChooseProp(PC,builder.PropIndex.FindRef(brick->id));
            const Ray rug{{0,30,8},{0,30,-4}};
            const auto floorHit=mapbuilder::cast(PC.Game,rug.from,rug.to,0,0,&PC.StagePick);
            builder.PreviewAt(PC,rug);
            Test.TestTrue(TEXT("A small prop can be placed directly on the actual rug outside the authored build zones"),
                floorHit && !mapbuilder::permitted(*floorHit,builder.Stages[stage].build) &&
                builder.Ghost.valid && builder.Ghost.item.IsSet() && std::abs(builder.Ghost.item->pos.z-.6f)<.01f);
            if (floorHit) {
                Test.TestFalse(TEXT("The rug is still unsafe for a spawn or jump-pad landing"),builder.IsSupported(PC,*floorHit,false));
                Test.TestFalse(TEXT("Vertical or downward faces cannot take upright props"),
                    builder.IsSupported(PC,{floorHit->pos,{1,0,0},0,0},true) ||
                    builder.IsSupported(PC,{floorHit->pos,{0,0,-1},0,0},true));
            }
            const float extent=PC.Game.worldExtent();
            mapbuilder::Item edgeProp;
            edgeProp.prop=TCHAR_TO_UTF8(*brick->id);
            edgeProp.pos={extent-.02f,0,0};
            Test.TestTrue(TEXT("A prop can overhang from an anchor inside the stage"),builder.FitsWorld(extent,edgeProp));
            edgeProp.pos.x=extent+.02f;
            Test.TestFalse(TEXT("Props cannot anchor outside the stage bounds"),builder.FitsWorld(extent,edgeProp));
            builder.ResetTool();
            const auto* narrow=builder.FindProp("kenney-toy-car-kit-track-narrow-straight");
            const auto* wide=builder.FindProp("kenney-toy-car-kit-track-wide-straight");
            const auto* ramp=builder.FindProp("kenney-toy-car-kit-track-narrow-corner-large-ramp");
            if (!Test.TestTrue(TEXT("The cooked kit contains narrow, wide and ramp connectors"),
                narrow && wide && ramp && narrow->rail.Num()==2 && wide->rail.Num()==2 && ramp->rail.Num()==2)) return true;
            mapbuilder::Item anchor;
            anchor.id=builder.Map.nextId++;
            anchor.prop="kenney-toy-car-kit-track-narrow-corner-large-ramp";
            anchor.pos={-10.f,12.f,45.f}; anchor.surfaceZ=45.f; anchor.yaw=.27f;
            if (!Test.TestTrue(TEXT("The ramp mesh can load"),builder.PrepareProp(*builder.FindProp(anchor.prop)))) return true;
            builder.ApplyEdit(PC,builder.Map.commit({{{{},anchor}},builder.Map.doc.symmetry,builder.Map.doc.symmetry}),true);
            RailAnchor=anchor.id;
            ++RailEdits;
            const auto& elevated=ramp->rail[ramp->rail[0].pos.z>ramp->rail[1].pos.z ? 0 : 1];
            const auto joint=mapbuilder::worldRailSocket(anchor,elevated);
            const Ray aim{{joint.pos.x+.15f,joint.pos.y,joint.pos.z+14.f},{joint.pos.x+.15f,joint.pos.y,41.f}};
            builder.ChooseProp(PC,builder.PropIndex.FindRef(wide->id));
            builder.PreviewAt(PC,aim);
            Test.TestFalse(TEXT("A different width does not snap"),builder.Ghost.railJoint.IsSet());
            builder.ChooseProp(PC,builder.PropIndex.FindRef(narrow->id));
            builder.PreviewAt(PC,Ray{{joint.pos.x+3.f,joint.pos.y,65.f},{joint.pos.x+3.f,joint.pos.y,41.f}});
            Test.TestFalse(TEXT("A distant connector does not pull the preview away"),builder.Ghost.railJoint.IsSet());
            PC.PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftAlt,IE_Pressed,1.f));
            PC.PlayerInput->ProcessInputStack({},0.f,false);
            builder.PreviewAt(PC,aim);
            Test.TestFalse(TEXT("Alt temporarily preserves free placement"),builder.Ghost.railJoint.IsSet());
            PC.PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftAlt,IE_Released,0.f));
            PC.PlayerInput->ProcessInputStack({},0.f,false);
            builder.PreviewAt(PC,aim);
            Test.TestTrue(TEXT("A nearby equal-width rail snaps to the elevated end"),
                builder.Ghost.railJoint.IsSet() && builder.Ghost.valid && builder.Ghost.item.IsSet() &&
                builder.Ghost.item->pos.z>anchor.pos.z+1.f);
            if (builder.Ghost.railJoint.IsSet() && builder.Ghost.valid) {
                bool aligned=false;
                for (const auto& socket:narrow->rail)
                    aligned|=mapbuilder::railJoined(joint,mapbuilder::worldRailSocket(*builder.Ghost.item,socket));
                Test.TestTrue(TEXT("Connector centers and opposing directions coincide"),aligned);
                const auto joinedId=builder.Map.nextId;
                builder.CommitAt(PC);
                Test.TestTrue(TEXT("Click commits the snapped pose as its own item"),builder.Map.doc.items.contains(joinedId));
                RailEdits+=int(builder.Map.doc.items.contains(joinedId));
                builder.PreviewAt(PC,aim);
                Test.TestFalse(TEXT("A joined connector does not accept a third rail"),builder.Ghost.railJoint.IsSet());
            }
            builder.ResetTool();
            Character=PC.SelectedCharacter;
            EditEye=PC.DistrictCamera->GetActorLocation();
            Test.TestTrue(TEXT("The orbit camera frames the full deck and hides the player model"),
                EditEye.Z>PC.Game.player.z*100+1000 && PC.LocalBody->IsHidden());
            Test.TestTrue(TEXT("Room panels are visually hidden only in edit mode"),
                !PC.BuilderEnclosure.IsEmpty() && !PC.BuilderEnclosure[0]->IsVisible());
            const auto hit=mapbuilder::cast(PC.Game,{0,14,140},{0,14,40},0,0,&PC.StagePick);
            Test.TestTrue(TEXT("Placement ray finds the deck from outside the cutaway roof"),hit && std::abs(hit->pos.z-45)<.01f);
            Test.TestFalse(TEXT("Cutaway did not remove the roof from gameplay collision"),
                PC.Game.collision.clearSegment({0,14,140},{0,14,100},true));
        } else if (Phase==2) {
            builder.Selected=RailAnchor;
            builder.FrameOrbit();
            builder.UpdateOrbit(PC);
            capture(TEXT("Builder-Rails.png"));
        } else if (Phase==3) {
            for (int n=0;n<RailEdits;++n) builder.ApplyEdit(PC,builder.Map.undo(),false);
            builder.FrameOrbit();
            builder.UpdateOrbit(PC);
            const auto initial=builder.Orbit;
            const auto orbitDelta=MiddleDrag(12.f,8.f);
            auto expected=initial;
            int32 viewWidth,viewHeight; PC.GetViewportSize(viewWidth,viewHeight);
            const float factor=720.f/FMath::Max(240,viewHeight);
            expected.orbit(float(orbitDelta.X)*factor,float(-orbitDelta.Y)*factor);
            Test.TestTrue(TEXT("Middle drag inverts vertical orbit without inverting horizontal orbit"),
                orbitDelta.X>0 && orbitDelta.Y>0 && FMath::IsNearlyEqual(builder.Orbit.elevation,expected.elevation,.0001f) &&
                FMath::IsNearlyEqual(builder.Orbit.yaw,expected.yaw,.0001f));
            builder.Orbit=initial;
            const auto panDelta=MiddleDrag(12.f,8.f,true);
            expected=initial;
            expected.pan(float(panDelta.X),float(panDelta.Y));
            Test.TestTrue(TEXT("Shift-middle drag translates the pivot without changing orientation or elevation"),
                panDelta.X>0 && panDelta.Y>0 && builder.Orbit.yaw==initial.yaw && builder.Orbit.pivot.z==initial.pivot.z &&
                std::hypot(builder.Orbit.pivot.x-initial.pivot.x,builder.Orbit.pivot.y-initial.pivot.y)>.01f);
            auto fly=[&](FKey key) {
                auto& input=*PC.PlayerInput;
                input.InputKey(FInputKeyEventArgs::CreateSimulated(key,IE_Pressed,1.f));
                input.ProcessInputStack({},0.f,false);
                builder.Tick(PC,.05f,640,400,false);
                input.InputKey(FInputKeyEventArgs::CreateSimulated(key,IE_Released,0.f));
                input.ProcessInputStack({},0.f,false);
            };
            builder.Orbit=initial;
            fly(EKeys::W);
            Test.TestTrue(TEXT("W flies forward parallel to the ground"),builder.Orbit.pivot.z==initial.pivot.z &&
                district::dot(district::difference(builder.Orbit.pivot,initial.pivot),
                    {-std::cos(initial.yaw),-std::sin(initial.yaw),0})>.01f);
            fly(EKeys::SpaceBar);
            Test.TestTrue(TEXT("Space lifts the orbit camera"),builder.Orbit.pivot.z>initial.pivot.z);
            fly(EKeys::LeftShift);
            Test.TestTrue(TEXT("Shift lowers the orbit camera"),FMath::IsNearlyEqual(builder.Orbit.pivot.z,initial.pivot.z,.0001f));
            builder.Orbit=initial;
            const float distance=builder.Orbit.distance;
            Tap(EKeys::MouseScrollUp);
            Test.TestTrue(TEXT("Wheel up zooms in in the editor viewport"),builder.Orbit.distance<distance);
            Tap(EKeys::MouseScrollDown);
            Test.TestTrue(TEXT("Wheel down zooms back out"),FMath::IsNearlyEqual(builder.Orbit.distance,distance,.001f));
            Tap(EKeys::MouseScrollDown,100,300);
            Test.TestTrue(TEXT("Wheel down advances the palette without zooming"),
                builder.PalettePage==1 && FMath::IsNearlyEqual(builder.Orbit.distance,distance,.001f));
            Tap(EKeys::MouseScrollUp,100,300);
            Test.TestEqual(TEXT("Wheel up goes back one palette page"),builder.PalettePage,0);
            capture(TEXT("Builder-Orbit.png"));
        }
        else if (Phase==4) {
            builder.Selected=1;
            const auto anchor=builder.SelectedItem()->pos;
            const float distance=builder.Orbit.distance;
            CtrlTap(EKeys::MouseScrollUp);
            Test.TestTrue(TEXT("Ctrl+wheel scales the placed item, not the camera"),
                FMath::IsNearlyEqual(builder.SelectedItem()->scale,1.1f) && builder.Orbit.distance==distance &&
                district::dot(district::difference(builder.SelectedItem()->pos,anchor),
                    district::difference(builder.SelectedItem()->pos,anchor))<.000001f);
            if (const auto* render=builder.Rendered.Find(1);render && render->mesh.IsValid())
                Test.TestTrue(TEXT("Rendered model uses the resized transform"),FMath::IsNearlyEqual(render->mesh->GetRelativeScale3D().Z,1.1,.0001));
            else Test.AddError(TEXT("The resized model has no render component"));
            FString encoded;
            mapbuilder::Document decoded;
            Test.TestTrue(TEXT("Uniform scale survives the edit/export format"),
                mapbuilder::serialize(builder.Map.doc,encoded) && mapbuilder::deserialize(encoded,decoded) &&
                FMath::IsNearlyEqual(decoded.items.at(1).scale,1.1f));
            CtrlTap(EKeys::Z);
            Test.TestTrue(TEXT("Scaling an existing part can be undone"),FMath::IsNearlyEqual(builder.SelectedItem()->scale,1.f));
            const float startYaw=builder.SelectedItem()->yaw;
            Tap(EKeys::Q);
            Test.TestTrue(TEXT("Q turns the selected prop by the left-rotation step"),
                FMath::IsNearlyEqual(builder.SelectedItem()->yaw,startYaw-district::pi/12,.0001f));
            Tap(EKeys::E);
            Test.TestTrue(TEXT("E applies the opposite selected-prop rotation"),
                FMath::IsNearlyEqual(builder.SelectedItem()->yaw,startYaw,.0001f));
            builder.Tick(PC,0,builderui::duplicate.x+4,builderui::duplicate.y+4,true);
            CtrlTap(EKeys::MouseScrollDown);
            Test.TestTrue(TEXT("Ctrl+wheel changes the preview's size only"),
                FMath::IsNearlyEqual(builder.SizeScale,1.f/1.1f) && FMath::IsNearlyEqual(builder.SelectedItem()->scale,1.f));
            Tap(EKeys::E);
            Test.TestTrue(TEXT("E turns the placement preview without changing the original"),
                FMath::IsNearlyEqual(builder.Yaw,startYaw+district::pi/12,.0001f) &&
                FMath::IsNearlyEqual(builder.SelectedItem()->yaw,startYaw,.0001f));
        } else if (Phase==5) capture(TEXT("Builder-Duplicate.png"));
        else if (Phase==6) {
            builder.CancelTool(PC);
            const auto prior=builder.Map.doc.items.at(2);
            auto moved=prior;
            moved.pos.x=2.f;
            builder.ApplyEdit(PC,builder.Map.commit({{{prior,moved}},builder.Map.doc.symmetry,builder.Map.doc.symmetry}),true);
            builder.Tick(PC,.01f,builderui::mode.x+4,builderui::mode.y+4,true);
            Test.TestTrue(TEXT("Walking starts at the newly moved spawn marker"),
                FMath::IsNearlyEqual(PC.Game.player.x,moved.pos.x,.01f) &&
                FMath::IsNearlyEqual(PC.Game.player.y,moved.pos.y,.01f));
            const auto follow=district::chaseEye(PC.Game,PC.Game.yaw,PC.Game.aim());
            Test.TestTrue(TEXT("Walking uses the game's chase camera, selected character, and solid room"),
                !builder.Cursor && !PC.LocalBody->IsHidden() && PC.SelectedCharacter==Character &&
                !PC.BuilderEnclosure.IsEmpty() && PC.BuilderEnclosure[0]->IsVisible() &&
                PC.DistrictCamera->GetActorLocation().Equals({100.*follow.x,-100.*follow.y,100.*follow.z},.01));
            const float before=PC.Game.player.x;
            for (int i=0;i<30;++i) PC.Game.update(1.f/120,1,0,false);
            Test.TestTrue(TEXT("The same runner advances at the game's walking pace"),PC.Game.player.x>before+.5f);
            const auto& pad=builder.Map.doc.items.at(3);
            PC.Game.player={pad.pos.x-mapbuilder::padRadius-.2f,pad.pos.y,pad.pos.z+district::eyeHeight(0)};
            bool launched=false;
            for (int i=0;i<500;++i) {
                PC.Game.update(1.f/120,launched ? 0.f : 1.f,0,false);
                launched |= PC.Game.airborne && PC.Game.padMotion.vx>0;
                if (launched && !PC.Game.airborne) break;
            }
            Test.TestTrue(TEXT("Walking onto the authored pad launches and lands near its target"),
                launched && !PC.Game.airborne && std::hypot(PC.Game.player.x-pad.landing.x,PC.Game.player.y-pad.landing.y)<.25f);
            mapbuilder::Item platform;
            platform.id=builder.Map.nextId++;
            platform.prop="kenney-brick-kit-bevel-hq-brick-2x2";
            platform.pos={0,12,45}; platform.surfaceZ=45;
            auto* platformProp=builder.FindProp(platform.prop);
            if (!Test.TestTrue(TEXT("The medium stepping block loads"),platformProp && builder.PrepareProp(*platformProp))) return true;
            builder.ApplyEdit(PC,builder.Map.commit({{{{},platform}},builder.Map.doc.symmetry,builder.Map.doc.symmetry}),true);
            const auto priorWeapon=PC.Game.weapon;
            PC.Game.weapon=district::Weapon::Spade;
            auto landOnBlock=[&](bool doubleJump) {
                auto& game=PC.Game;
                game.player={-2.4f,12,45+district::eyeHeight(0)};
                game.yaw=0; game.airborne=game.usedAirJump=false; game.verticalSpeed=0;
                bool jumpedAgain=false;
                for (int tick=0;tick<240;++tick) {
                    const bool second=doubleJump && !jumpedAgain && game.airborne && game.verticalSpeed<=0;
                    game.update(1.f/120,game.player.x<-.25f ? 1.f : 0.f,0,false,tick==0 || second);
                    jumpedAgain |= second;
                    if (tick>8 && !game.airborne) break;
                }
                return !game.airborne && std::abs(game.player.x)<platformProp->size.x*.5f &&
                    game.player.z-district::eyeHeight(0)>46.2f;
            };
            Test.TestFalse(TEXT("A single jump does not reach the raised block"),landOnBlock(false));
            Test.TestTrue(TEXT("A real Spade double jump lands on the new medium block"),landOnBlock(true));
            PC.Game.weapon=priorWeapon;
            builder.ApplyEdit(PC,builder.Map.undo(),false);
            builder.TrySpawn(PC);
        } else if (Phase==7) {
            const auto originalBindings=PC.Bindings;
            ON_SCOPE_EXIT { PC.Bindings=originalBindings; };
            PC.Bindings=FMapwarBindings();
            TArray<UProceduralMeshComponent*> meshes;
            PC.LocalBody->GetComponents(meshes);
            auto** hand=meshes.FindByPredicate([](auto* mesh){return mesh->GetFName()==TEXT("ToyAttachment");});
            for (int slot=0;slot<int(district::weapons.size());++slot) {
                const auto weapon=static_cast<district::Weapon>(slot);
                Tap(PC.Bindings.Key(FMapwarBindings::Weapon(slot)));
                for (int i=0;i<30;++i) PC.UpdateCamera(.04f);
                const auto* section=hand ? (*hand)->GetProcMeshSection(0) : nullptr;
                Test.TestTrue(FString::Printf(TEXT("Slot %d equips a visible hand-held model"),slot+1),
                    PC.Game.weapon==weapon && PC.LocalBody->VisibleSlot()==slot && section &&
                    !section->ProcIndexBuffer.IsEmpty() && (*hand)->IsVisible() && !PC.LocalBody->IsHidden());
                const auto file=gameaudio::assetName(gameaudio::draw(weapon));
                const FString name=UTF8_TO_TCHAR(file.c_str());
                Test.TestNotNull(FString::Printf(TEXT("Slot %d has a packaged equip sound"),slot+1),
                    LoadObject<USoundBase>(nullptr,*FString::Printf(TEXT("/Game/Generated/%s.%s"),*name,*name)));
            }
            Test.TestNotNull(TEXT("Walking HUD uses the packaged weapon icon atlas"),PC.WeaponIcons.Get());
            Test.TestTrue(TEXT("Tests can assign an in-memory key for previous weapon"),
                PC.Bindings.Assign(EPlayAction::PreviousWeapon,EKeys::K));
            Tap(EKeys::K);
            Test.TestTrue(TEXT("The configured previous-weapon key returns to the prior slot"),
                PC.Game.weapon==district::Weapon::Bazooka);
            auto fire=[&](district::Weapon weapon) {
                Tap(PC.Bindings.Key(FMapwarBindings::Weapon(int(weapon))));
                for (int tick=0;tick<180;++tick) PC.Game.update(1.f/120,0,0,false);
                const auto ammo=PC.Game.ammo[int(weapon)].loaded;
                const int before=PC.Game.shots;
                Tap(PC.Bindings.Key(EPlayAction::Fire));
                Test.TestTrue(TEXT("The walk fire binding uses shared ammo and shot rules"),
                    PC.Game.shots==before+1 && PC.Game.ammo[int(weapon)].loaded==ammo-1);
            };
            fire(district::Weapon::MachineGun);
            Test.TestTrue(TEXT("Hitscan fire produces a visible trail"),!PC.Game.trails.empty());
            Tap(PC.Bindings.Key(EPlayAction::Reload));
            Test.TestTrue(TEXT("The walk reload binding starts a shared reload"),
                PC.Game.ammo[int(district::Weapon::MachineGun)].reloading>0);
            fire(district::Weapon::Bazooka);
            Test.TestTrue(TEXT("Launcher fire spawns a simulated projectile"),
                !PC.Game.projectiles.empty() && PC.Game.projectiles.back().weapon==district::Weapon::Bazooka);
        }
        else if (Phase==8) capture(TEXT("Builder-TPS.png"));
        else if (Phase==9) {
            // Return exactly to the camera bookmark without moving the runner.
            builder.Cursor=true;
            builder.UpdateOrbit(PC);
            Tap(EKeys::One);
            const int shots=PC.Game.shots;
            Tap(PC.Bindings.Key(EPlayAction::Fire));
            Test.TestTrue(TEXT("Weapon shortcuts do not switch equipment in orbit mode"),
                PC.Game.weapon==district::Weapon::Bazooka && PC.Game.shots==shots);
            Test.TestTrue(TEXT("Returning from the walk leaves the orbit unchanged"),
                PC.DistrictCamera->GetActorLocation().Equals(EditEye,.01));
            builder.Tick(PC,0,builderui::exit.x+4,builderui::exit.y+4,true);
            Test.TestTrue(TEXT("An edited session asks before leaving"),builder.Modal==decltype(builder.Modal)::Leave);
            builder.Tick(PC,0,builderui::accept.x+4,builderui::accept.y+4,true);
            Test.TestTrue(TEXT("Return opens only the builder catalog, with the trial world released"),
                PC.Builder && !builder.IsClosed() && PC.DistrictActor==nullptr &&
                builder.Screen==mapbuilder::editor::FMapwarBuilder::Page::Stages);
            for (const TCHAR* name:{TEXT("model-town"),TEXT("octagon-town")}) {
                const int stage=builder.Stages.IndexOfByPredicate([&](const auto& s){return s.id==name;});
                if (!Test.TestTrue(TEXT("Can open both packaged diorama towns"),
                    builder.Start(PC,stage,{TCHAR_TO_UTF8(name),mapbuilder::Symmetry::Off,{}},FString()))) return true;
                builder.ChooseProp(PC,builder.PropIndex.FindRef(TEXT("kenney-food-kit-can-small")));
                using Ray=mapbuilder::editor::FMapwarBuilder::WorldRay;
                const Ray road{{0,12,70},{0,12,25}};
                const auto roadHit=mapbuilder::cast(PC.Game,road.from,road.to,0,0,&PC.StagePick);
                builder.PreviewAt(PC,road);
                Test.TestTrue(TEXT("Decals on both town roads are otherwise real upward surfaces outside the old height whitelist"),
                    roadHit && std::abs(roadHit->pos.z-37.52f)<.004f &&
                    !mapbuilder::permitted(*roadHit,builder.Stages[stage].build));
                Test.TestTrue(TEXT("A can may be placed flush with a real diorama road"),
                    builder.Ghost.valid && builder.Ghost.item.IsSet() && std::abs(builder.Ghost.item->pos.z-37.52f)<.004f);
                const auto placed=builder.Map.nextId;
                builder.CommitAt(PC);
                if (!Test.TestTrue(TEXT("Click commits an object to the road"),builder.Map.doc.items.contains(placed))) return true;
                using mapbuilder::Symmetry;
                const auto onX=builder.Map.nextId;
                builder.ChangeSymmetry(PC,Symmetry::X);
                builder.PreviewAt(PC,Ray{{0,18,70},{0,18,25}});
                builder.CommitAt(PC);
                Test.TestTrue(TEXT("The north-south road centreline accepts one prop when it lies on the reflection axis"),
                    builder.Map.doc.items.contains(onX) && !builder.Map.doc.items.at(onX).mate &&
                    !builder.Map.doc.items.contains(onX+1));
                builder.ChangeSymmetry(PC,Symmetry::Y);
                const auto onY=builder.Map.nextId;
                builder.PreviewAt(PC,Ray{{18,0,70},{18,0,25}});
                builder.CommitAt(PC);
                Test.TestTrue(TEXT("The east-west road centreline accepts one prop under Y symmetry"),
                    builder.Map.doc.items.contains(onY) && !builder.Map.doc.items.at(onY).mate);
                builder.ChangeSymmetry(PC,Symmetry::Point);
                const auto intersection=builder.Map.nextId;
                builder.PreviewAt(PC,Ray{{0,0,70},{0,0,25}});
                builder.CommitAt(PC);
                Test.TestTrue(TEXT("The road intersection accepts one prop at the point-symmetry centre"),
                    builder.Map.doc.items.contains(intersection) && !builder.Map.doc.items.at(intersection).mate);
                // Moving the pivot off-centre puts the counterpart on bare plaza, 0.02m below the asphalt decal.
                auto click=[&](builderui::Rect r){ builder.Tick(PC,0,r.x+4,r.y+4,true); };
                click(builderui::symmetryOrigin);
                builder.PreviewAt(PC,Ray{{5,20,70},{5,20,25}});
                builder.CommitAt(PC);
                const auto paired=builder.Map.nextId;
                builder.PreviewAt(PC,Ray{{0,22,70},{0,22,25}});
                builder.CommitAt(PC);
                Test.TestTrue(TEXT("Road and bare plaza are both valid supports for a pair around a moved origin"),
                    builder.Map.doc.items.contains(paired) && builder.Map.doc.items.contains(paired+1));
                Test.TestTrue(TEXT("A counterpart can also go from plaza height to the asphalt overlay"),
                    builder.FindContact(PC,{0,28,37.50f},0,0,true));
                Test.TestFalse(TEXT("The asphalt exception does not permit a prop floating above the deck"),
                    builder.FindContact(PC,{0,28,37.55f},0,0,true));
                builder.ChangeSymmetry(PC,Symmetry::Off);
                builder.SelectTool(PC,decltype(builder.Active)::Red);
                builder.PreviewAt(PC,Ray{{-18,0,70},{-18,0,25}});
                Test.TestTrue(TEXT("The road overlay above a safe floor also accepts a spawn marker"),builder.Ghost.valid);
                builder.SelectTool(PC,decltype(builder.Active)::Pad);
                builder.PreviewAt(PC,Ray{{-20,0,70},{-20,0,25}});
                builder.CommitAt(PC);
                const auto pad=builder.Map.nextId;
                builder.PreviewAt(PC,Ray{{0,-16,70},{0,-16,25}});
                builder.CommitAt(PC);
                Test.TestTrue(TEXT("A jump pad may be placed from one road to another"),
                    builder.Map.doc.items.contains(pad) && builder.Map.doc.items.at(pad).kind==mapbuilder::Kind::Pad);
                if (FStringView(name)==TEXT("model-town")) builder.EndSession(PC);
                else {
                    builder.ResetTool();
                    // Later exercises use an initially unset origin.
                    const auto next=builder.Map.nextId;
                    auto whole=builder.Map.doc; whole.symmetryOrigin.reset();
                    builder.Map.reset(std::move(whole)); builder.Map.nextId=next;
                    builder.Selected=placed;
                    builder.FrameOrbit();
                    builder.UpdateOrbit(PC);
                }
            }
        } else if (Phase==10) capture(TEXT("Builder-Diorama-Road.png"));
        else if (Phase==11) {
            builder.Tick(PC,0,builderui::terrain.x+5,builderui::terrain.y+5,true);
            if (!Test.TestTrue(TEXT("Terrain button opens three independent dimension fields"),
                builder.Modal==decltype(builder.Modal)::Block && builder.BlockFields[0] &&
                builder.BlockFields[1] && builder.BlockFields[2] && builder.BlockCategories.Num()==6)) return true;
            builder.BlockFields[0]->SetText(FText::FromString(TEXT("0")));
            builder.Tick(PC,0,builderui::blockAccept.x+5,builderui::blockAccept.y+5,true);
            Test.TestTrue(TEXT("Invalid dimensions keep the dialog open without adding a block"),
                builder.Modal==decltype(builder.Modal)::Block && builder.Notice==decltype(builder.Notice)::BlockSize);
            builder.BlockFields[0]->SetText(FText::FromString(TEXT("8")));
            builder.BlockFields[1]->SetText(FText::FromString(TEXT("3")));
            builder.BlockFields[2]->SetText(FText::FromString(TEXT("1.4")));
            builder.Tick(PC,0,builderui::blockTab(2).x+5,builderui::blockTab(2).y+5,true);
            builder.Tick(PC,0,builderui::blockTile(1).x+5,builderui::blockTile(1).y+5,true);
            Test.TestTrue(TEXT("A wood swatch selects its actual texture"),builder.BlockDialogTexture=="wood-oak");
            capture(TEXT("Builder-Terrain-Materials.png"));
        } else if (Phase==12) {
            builder.Tick(PC,0,builderui::blockAccept.x+5,builderui::blockAccept.y+5,true);
            using Ray=mapbuilder::editor::FMapwarBuilder::WorldRay;
            builder.PreviewAt(PC,Ray{{12,10,70},{12,10,25}});
            const auto blockId=builder.Map.nextId;
            builder.CommitAt(PC);
            if (!Test.TestTrue(TEXT("A non-cubic terrain block can be placed"),builder.Map.doc.items.contains(blockId))) return true;
            const auto& block=builder.Map.doc.items.at(blockId);
            Test.TestTrue(TEXT("Box dimensions and material are independent properties"),
                block.boxSize.x==8 && block.boxSize.y==3 && block.boxSize.z==1.4f && block.texture=="wood-oak");
            const auto top=mapbuilder::cast(PC.Game,{12,10,70},{12,10,25},0,0,&PC.StagePick);
            Test.TestTrue(TEXT("The physical block top matches the edited height"),
                top && top->owner==blockId && std::abs(top->pos.z-block.pos.z-1.4f)<.001f);
            std::string image;
            const bool imported=mapbuilder::importBlockTexture(mapbuilder::blockTexturePath("wall-brick-red"),image);
            Test.TestTrue(TEXT("Import stores a valid JPEG locally under a content identifier"),
                imported && mapbuilder::customBlockTexture(image) && FPaths::FileExists(mapbuilder::blockTexturePath(image)));
            Test.TestFalse(TEXT("Non-image files are rejected"),mapbuilder::importBlockTexture(mapbuilder::blockLibraryPath()/TEXT("block.mesh"),image));
            std::string png;
            const bool pngImported=mapbuilder::importBlockTexture(
                FPaths::ProjectContentDir()/TEXT("District/Stages/workbench-day/selector.png"),png);
            Test.TestTrue(TEXT("A rectangular PNG is also accepted as a custom texture"),
                pngImported && mapbuilder::customBlockTexture(png) && png!=image);
            builder.ResetTool();
            builder.Selected=blockId;
            if (pngImported && builder.SetBlockProperties(PC,{8,3,1.4f},png,decltype(builder.BlockDialogMode)::Selected)) {
                double maxU=0,maxV=0;
                const auto* materialImage=builder.BlockImage(png);
                const auto* render=builder.Rendered.Find(blockId);
                const auto* section=render && render->mesh.IsValid() ? render->mesh->GetProcMeshSection(0) : nullptr;
                if (section) for (const auto& vertex:section->ProcVertexBuffer) if (vertex.Normal.Z>.5) {
                    maxU=FMath::Max(maxU,vertex.UV0.X+vertex.UV1.X/1024.);
                    maxV=FMath::Max(maxV,vertex.UV0.Y+vertex.UV1.Y/1024.);
                }
                Test.TestTrue(TEXT("The wide PNG repeats without losing its aspect ratio on a rectangular face"),
                    materialImage && materialImage->GetSizeX()>materialImage->GetSizeY() &&
                    FMath::IsNearlyEqual(maxU,4.*materialImage->GetSizeY()/materialImage->GetSizeX(),.001) &&
                    FMath::IsNearlyEqual(maxV,1.5,.001));
            }
            if (imported) {
                Test.TestTrue(TEXT("Texture and dimensions can be replaced on a placed block"),
                    builder.SetBlockProperties(PC,{6,3,2},image,decltype(builder.BlockDialogMode)::Selected));
                const FString name=TEXT("TerrainFixture");
                Test.TestTrue(TEXT("Export copies the referenced custom image"),
                    mapbuilder::writeExport(name,builder.Map.doc) &&
                    FPaths::FileExists(FPaths::GetPath(mapbuilder::exportPath(name))/TEXT("Textures")/
                        (FString(UTF8_TO_TCHAR(image.c_str()))+TEXT(".jpg"))));
                mapbuilder::Document reloaded;
                Test.TestTrue(TEXT("Export round trips the terrain block properties"),
                    mapbuilder::readExport(mapbuilder::exportPath(name),reloaded) &&
                    mapbuilder::sameItem(builder.Map.doc.items.at(blockId),reloaded.items.at(blockId)));
            }
            builder.FrameOrbit();
            builder.UpdateOrbit(PC);
        } else if (Phase==13) capture(TEXT("Builder-Terrain-Block.png"));
        else if (Phase==14) {
            using Ray=mapbuilder::editor::FMapwarBuilder::WorldRay;
            using mapbuilder::Symmetry;
            builder.Tick(PC,0,builderui::tab(4).x+4,builderui::tab(4).y+4,true);
            Test.TestTrue(TEXT("The dedicated containers tab has 54 items including twelve thin panels"),
                builder.Role==3 && builder.Palette.Num()==54);
            for (int i=0;i<FMath::Min(builderui::paletteCount,builder.Palette.Num());++i)
                Test.TestTrue(TEXT("The first page of desk items has packaged previews"),
                    builder.Props[builder.Palette[i]].thumb.IsValid());
            const auto* box=builder.FindProp("desk-kit-cookie-small");
            if (!Test.TestTrue(TEXT("The small cookie box is in the catalog"),box!=nullptr)) return true;
            builder.ChooseProp(PC,builder.PropIndex.FindRef(box->id));
            builder.Rotate(PC,.3f);
            const auto held=builder.PaletteAsset;
            CtrlTap(EKeys::MouseScrollUp);
            auto click=[&](builderui::Rect r){ builder.Tick(PC,0,r.x+4,r.y+4,true); };
            click(builderui::symmetry(1));
            click(builderui::symmetryOrigin);
            builder.PreviewAt(PC,Ray{{12,-10,70},{12,-10,25}});
            builder.CommitAt(PC);
            Test.TestTrue(TEXT("Clicking a surface sets an off-centre symmetry origin without dropping the held item"),
                builder.Map.doc.symmetryOrigin && builder.Map.doc.symmetryOrigin->x==12 &&
                builder.Map.doc.symmetryOrigin->y==-10 && builder.PaletteAsset==held);
            const auto first=builder.Map.nextId;
            builder.PreviewAt(PC,Ray{{10,-10,70},{10,-10,25}});
            Test.TestTrue(TEXT("Ctrl+wheel scales the held box and its reflected preview equally"),
                builder.Ghost.valid && builder.Ghost.item && builder.Ghost.mate && builder.Ghost.mate->pos.x==14 &&
                    FMath::IsNearlyEqual(builder.Ghost.item->scale,1.1f) &&
                    builder.Ghost.mate->scale==builder.Ghost.item->scale);
            builder.CommitAt(PC);
            if (!Test.TestTrue(TEXT("The mirrored pair was committed"),builder.Map.doc.items.contains(first))) return true;
            CtrlTap(EKeys::Z);
            Test.TestTrue(TEXT("Undo removes both objects and preserves the held asset, rotation and scale"),
                !builder.Map.doc.items.contains(first) && !builder.Map.doc.items.contains(first+1) &&
                builder.PaletteAsset==held && builder.Yaw==.3f && FMath::IsNearlyEqual(builder.SizeScale,1.1f));
            CtrlTap(EKeys::Y);
            click(builderui::symmetryOrigin);
            builder.PreviewAt(PC,Ray{{16,-10,70},{16,-10,25}});
            builder.CommitAt(PC);
            Test.TestTrue(TEXT("A previously authored pair keeps its original reflection centre"),
                builder.Map.doc.items.contains(first+1) && builder.Map.doc.items.at(first+1).pos.x==14 &&
                mapbuilder::mirrorItem(builder.Map.doc.items.at(first),Symmetry::X).pos.x==14);
            click(builderui::undo);
            Test.TestTrue(TEXT("Undo restores the previous symmetry centre"),builder.Map.doc.symmetryOrigin &&
                builder.Map.doc.symmetryOrigin->x==12 && builder.PaletteAsset==held);
            click(builderui::symmetry(3));
            builder.PreviewAt(PC,Ray{{10,-12,70},{10,-12,25}});
            Test.TestTrue(TEXT("Point symmetry reflects both coordinates and keeps elevation"),
                builder.Ghost.item && builder.Ghost.mate && builder.Ghost.mate->pos.x==14 &&
                builder.Ghost.mate->pos.y==-8 && builder.Ghost.mate->pos.z==builder.Ghost.item->pos.z);
            const auto y=mapbuilder::mirror({10,-12,42},Symmetry::Y,{12,-10,39});
            Test.TestTrue(TEXT("Y reflection changes only the Y coordinate"),y.x==10 && y.y==-8 && y.z==42);
            FString json;
            mapbuilder::Document copy;
            Test.TestTrue(TEXT("The current origin and the pair's origin survive saving"),
                mapbuilder::serialize(builder.Map.doc,json) && mapbuilder::deserialize(json,copy) &&
                copy.symmetryOrigin && copy.symmetryOrigin->x==12 && copy.items.contains(first) &&
                mapbuilder::sameItem(copy.items.at(first),builder.Map.doc.items.at(first)));
            click(builderui::symmetry(0));
            const auto* cup=builder.FindProp("desk-kit-coffee-medium");
            if (!Test.TestTrue(TEXT("The medium lidded coffee cup is in the catalog"),cup!=nullptr)) return true;
            builder.ChooseProp(PC,builder.PropIndex.FindRef(cup->id));
            builder.PreviewAt(PC,Ray{{10,-10,70},{10,-10,25}});
            const auto cupId=builder.Map.nextId;
            builder.CommitAt(PC);
            if (!Test.TestTrue(TEXT("A lidded cup can be stacked on an authored cookie box"),
                builder.Map.doc.items.contains(cupId))) return true;
            const auto stacked=builder.Map.doc.items.at(cupId);
            builder.ResetTool();
            builder.Selected=cupId;
            CtrlTap(EKeys::MouseScrollDown);
            const auto& shrunk=builder.Map.doc.items.at(cupId);
            const auto dims=mapbuilder::localScale(shrunk);
            Test.TestTrue(TEXT("Ctrl+wheel shrinks the placed cup equally on every axis without moving its base"),
                FMath::IsNearlyEqual(dims.x,1.f/1.1f) && dims.x==dims.y && dims.x==dims.z &&
                shrunk.pos.x==stacked.pos.x && shrunk.pos.y==stacked.pos.y && shrunk.pos.z==stacked.pos.z);
            const auto lid=mapbuilder::cast(PC.Game,{10,-10,70},{10,-10,25},0,0,&PC.StagePick);
            Test.TestTrue(TEXT("The cup's lid collision follows the scaled height"),
                lid && lid->owner==cupId && std::abs(lid->pos.z-shrunk.pos.z-cup->size.z/1.1f)<.001f);
            click(builderui::symmetry(3));
            builder.Orbit.frame({12,-10,38.8f},12.f);
            builder.UpdateOrbit(PC);
        } else if (Phase==15) capture(TEXT("Builder-Symmetry-Containers.png"));
        else if (Phase==16) {
            using Ray=mapbuilder::editor::FMapwarBuilder::WorldRay;
            auto click=[&](builderui::Rect r){ builder.Tick(PC,0,r.x+4,r.y+4,true); };
            click(builderui::symmetry(0));
            const auto first=builder.Map.nextId;
            for (int i=0;i<3;++i) {
                click(builderui::volumeTool(i));
                const float y=20+i*5.f;
                builder.PreviewAt(PC,Ray{{22,y,70},{22,y,25}});
                builder.CommitAt(PC);
                if (!Test.TestTrue(TEXT("A gameplay volume can be placed without a render mesh"),
                    builder.Map.doc.items.contains(first+i) && !builder.Rendered.Contains(first+i))) return true;
            }
            auto& game=PC.Game;
            for (const float y:{20.f,25.f}) {
                const mapbuilder::Point from{18,y,37.5f},to{27,y,37.5f};
                const auto moved=game.collision.moveHorizontal(from,district::standingHeight,district::hitRadius,9,0,true);
                Test.TestTrue(TEXT("A player cannot walk through the invisible box or cylinder"),moved.x<21);
                Test.TestTrue(TEXT("The same volume does not block a bullet"),game.clear({from.x,y,38.5f},{to.x,y,38.5f}));
                district::ToyProjectile shot{};
                shot.position={from.x,y,38.5f};
                district::Point normal,plane;
                float fraction=0;
                const auto hit=game.castGrenade(shot,{9,0,0},.01f,{},normal,plane,fraction);
                Test.TestTrue(TEXT("The grenade hull passes both shapes without a bounce"),!hit.surface && fraction==1.f);
            }
            click(builderui::volumeVisibility);
            builder.SelectTool(PC,decltype(builder.Active)::Pick);
            builder.PreviewAt(PC,Ray{{22,20,70},{22,20,25}});
            Test.TestTrue(TEXT("Hiding gameplay volumes leaves their physics active and makes them unpickable"),
                !builder.ShowVolumes && builder.Ghost.hovered!=first && game.collision.builderVolumes.contains(first));
            click(builderui::volumeVisibility);
            Test.TestTrue(TEXT("Gameplay volumes can be shown again"),builder.ShowVolumes);
            district::Runner testRunner;
            const auto hazard=mapbuilder::itemVolume(builder.Map.doc.items.at(first+2));
            testRunner.player={hazard.pos.x,hazard.pos.y,hazard.pos.z+district::eyeHeight(0)};
            testRunner.health=100;
            testRunner.protection=1.f;
            district::Participants runners{};
            runners[0]=&testRunner;
            game.touchHazards(runners);
            Test.TestTrue(TEXT("A fall box records an elimination and respawn on contact under spawn protection"),
                testRunner.respawns==1 && !game.eliminations.empty() && game.eliminations.back().hazard);
            builder.ResetTool();
            builder.Selected=first;
            builder.Resize(PC,75);
            const auto scale=builder.Map.doc.items.at(first).scale;
            FString json;
            mapbuilder::Document copy;
            Test.TestTrue(TEXT("Volume scale exceeds the ordinary limit and survives saved-map serialization"),
                scale>1000.f && mapbuilder::serialize(builder.Map.doc,json) && mapbuilder::deserialize(json,copy) &&
                copy.items.at(first).scale==scale);
            CtrlTap(EKeys::Z);
            Test.TestEqual(TEXT("Undo restores the volume's original size"),builder.Map.doc.items.at(first).scale,1.f);
            builder.ResetTool();
            builder.Selected=0;
            builder.Orbit.frame({22,25,38.5f},15.f);
            builder.UpdateOrbit(PC);
        } else if (Phase==17) capture(TEXT("Builder-Gameplay-Volumes.png"));
        else if (Phase==18) {
            using Ray=mapbuilder::editor::FMapwarBuilder::WorldRay;
            using mapbuilder::Tunnel;
            builder.EndSession(PC);
            const int stage=builder.Stages.IndexOfByPredicate([](const auto& s){return s.id==TEXT("workbench-day");});
            if (!Test.TestTrue(TEXT("Can open the workbench for the tunnel test"),
                builder.Start(PC,stage,{"workbench-day",mapbuilder::Symmetry::Off,{}},FString()))) return true;
            auto click=[&](builderui::Rect r){ builder.Tick(PC,0,r.x+4,r.y+4,true); };
            click(builderui::terrain);
            click(builderui::blockHollow);
            builder.BlockFields[0]->SetText(FText::FromString(TEXT("8")));
            builder.BlockFields[1]->SetText(FText::FromString(TEXT("6")));
            builder.BlockFields[2]->SetText(FText::FromString(TEXT("5")));
            click(builderui::blockAccept);
            builder.AirZ=52.f;
            builder.PreviewAt(PC,Ray{{8,-10,80},{8,-10,40}});
            const auto room=builder.Map.nextId;
            builder.CommitAt(PC);
            if (!Test.TestTrue(TEXT("The hollow box can be placed in the air"),
                builder.Map.doc.items.contains(room) && builder.Map.doc.items.at(room).hollow &&
                builder.Map.doc.items.at(room).pos.z==52.f)) return true;
            Test.TestTrue(TEXT("The hollow box has a usable inner floor"),
                FMath::IsNearlyEqual(mapbuilder::cast(PC.Game,{8,-10,54.5f},{8,-10,51.f},0,0,&PC.StagePick)
                    .value_or(mapbuilder::Hit{}).pos.z,52.25f,.001f));
            Test.TestFalse(TEXT("The room is closed until a tunnel is built"),
                PC.Game.collision.clearSegment({3,-10,54.5f},{7,-10,54.5f},true));
            click(builderui::tunnelTool);
            builder.DraftTunnel.width=3.1f; // This junction fixture targets the legacy liner coordinates.
            const auto main=builder.Map.nextId;
            builder.TunnelGhost=mapbuilder::Point{-1,-10,54.5f}; builder.CommitTunnelPoint(PC,false,false);
            builder.TunnelGhost=mapbuilder::Point{8,-10,54.5f}; builder.CommitTunnelPoint(PC,false,false);
            Test.TestTrue(TEXT("Entering two points creates a duct and opens the room wall"),
                builder.Map.doc.tunnels.contains(main) && PC.Game.collision.clearSegment({3,-10,54.5f},{7,-10,54.5f},true));
            const auto through=PC.Game.collision.moveHorizontal({3,-10,53.21f},district::standingHeight,district::hitRadius,4,0,true);
            Test.TestTrue(TEXT("The full standing player capsule can walk through the opening"),through.x>6.95f);
            const auto branch=builder.Map.nextId;
            if (!Test.TestTrue(TEXT("A branch can attach to the existing duct side"),
                builder.CommitTunnel(PC,Tunnel{branch,{{1,-4,54.5f},{1,-8.45f,54.5f}},"wall-tile-blue",false}))) return true;
            Test.TestTrue(TEXT("At the junction the existing liner is cut as well"),
                PC.Game.collision.clearSegment({1,-7,54.5f},{1,-9.5f,54.5f},true));
            builder.SelectedNode=0;
            builder.ApplyAxisDestination(PC,{1,-3,54.5f});
            Test.TestTrue(TEXT("A placed route endpoint can be moved and the junction stays open"),
                builder.Map.doc.tunnels.at(branch).path.front().y==-3 &&
                PC.Game.collision.clearSegment({1,-7,54.5f},{1,-9.5f,54.5f},true));
            const auto shaft=builder.Map.nextId;
            auto blockedFloor=[&](){return mapbuilder::cast(PC.Game,{-12,-8,49},{-12,-8,43},0,0,&PC.StagePick).has_value();};
            Test.TestTrue(TEXT("A vertical tunnel cuts the baked floor and its collision"),
                builder.CommitTunnel(PC,Tunnel{shaft,{{-12,-8,50},{-12,-8,42}},"wood-oak",false}) &&
                !blockedFloor());
            for (const float dir:{-1.f,1.f}) {
                const district::Point origin{-12,-8,45.f-dir*2.f};
                const auto shot=PC.Game.cast(0,origin,{0,0,dir},4,{});
                Test.TestTrue(TEXT("A shot passes through the shaft in both directions despite the original nav deck"),
                    !shot.surface && std::abs(shot.end.z-(45+dir*2))<.005f);
            }
            const auto deskHit=PC.Game.cast(0,{-9,-8,48},{0,0,-1},5,{});
            Test.TestTrue(TEXT("A shot beside the shaft still hits the intact tabletop"),
                deskHit.surface && std::abs(deskHit.end.z-45)<.01f);
            auto grenade=district::launchToy(91,0,district::Weapon::Grenade,{-12,-8,42.8f},{0,0,1},
                PC.Game.loadout[int(district::Weapon::Grenade)]);
            district::Point normal{},plane{};
            float fraction=1;
            const auto grenadeHit=PC.Game.castGrenade(grenade,{0,0,4},.05f,{},normal,plane,fraction);
            Test.TestFalse(TEXT("Grenade sweep also passes through the carved desk"),grenadeHit.surface);
            CtrlTap(EKeys::Z);
            Test.TestTrue(TEXT("Undo restores the original floor across the shaft"),blockedFloor());
            CtrlTap(EKeys::Y);
            Test.TestTrue(TEXT("Redo cuts the floor again"),builder.Map.doc.tunnels.contains(shaft));
            builder.ChangeSymmetry(PC,mapbuilder::Symmetry::X);
            builder.DraftTunnel.path.clear();
            builder.TunnelGhost=mapbuilder::Point{-5,9,54}; builder.CommitTunnelPoint(PC,false,false);
            const auto symmetric=builder.Map.doc.tunnels.rbegin()->second;
            Test.TestTrue(TEXT("The first mark in symmetry mode automatically places the opposite portal"),
                symmetric.path.size()==2 && symmetric.path[0].x==-5 && symmetric.path[1].x==5);
            Test.TestTrue(TEXT("A rounded route includes interpolated path points"),
                mapbuilder::tunnelPath(Tunnel{1,{{-4,0,55},{0,0,55},{0,5,55}},"metal-steel",true}).size()>3);
            const FString name=TEXT("TunnelFixture");
            mapbuilder::Document saved;
            Test.TestTrue(TEXT("Hollow rooms and authored paths can be exported and reopened"),
                mapbuilder::writeExport(name,builder.Map.doc) && mapbuilder::readExport(mapbuilder::exportPath(name),saved) &&
                saved.items.contains(room) && saved.items.at(room).hollow && saved.tunnels.size()==4);
            builder.Orbit.frame({3,-8,54},24.f);
            builder.UpdateOrbit(PC);
        } else if (Phase==19) capture(TEXT("Builder-Tunnels.png"));
        else if (Phase==20) {
            const auto id=builder.Map.doc.tunnels.rbegin()->first;
            const auto original=builder.Map.doc.tunnels.at(id);
            const auto a=original.path.front(),b=original.path.back();
            const auto middle=district::along(a,district::difference(b,a),.5f);
            builder.Orbit.frame(middle,16);
            builder.UpdateOrbit(PC);
        } else if (Phase==21) {
            const auto id=builder.Map.doc.tunnels.rbegin()->first;
            const auto original=builder.Map.doc.tunnels.at(id);
            const auto a=original.path.front(),b=original.path.back();
            const auto middle=district::along(a,district::difference(b,a),.5f);
            FVector2D menu;
            if (!Test.TestTrue(TEXT("Can project the actual path into the editor"),builder.ProjectEditPoint(PC,middle,menu))) return true;
            builder.Tick(PC,0,menu.X,menu.Y,true);
            if (!Test.TestTrue(TEXT("Clicking the completed centerline inserts and selects an intermediate point"),
                builder.SelectedTunnel==id && builder.SelectedNode==1 && builder.Map.doc.tunnels.at(id).path.size()==3)) return true;
            const auto onLine=builder.Map.doc.tunnels.at(id).path[1];
            Test.TestTrue(TEXT("Inserted point lies on the already authored route"),
                std::abs(onLine.y-middle.y)<.002f && std::abs(onLine.z-middle.z)<.002f &&
                std::abs(onLine.x-middle.x)<.02f);
            Test.TestEqual(TEXT("Adding a collinear point does not deform the generated route"),
                int(mapbuilder::tunnelPath(builder.Map.doc.tunnels.at(id)).size()),2);
            const auto arrows=builder.ProjectAxes(PC,onLine);
            const auto& up=arrows[2];
            auto& input=*PC.PlayerInput;
            const auto position=up.origin+up.direction*55;
            input.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftMouseButton,IE_Pressed,1.f));
            input.ProcessInputStack({},0.f,false);
            builder.Tick(PC,0,position.X,position.Y,true);
            const auto down=position-up.direction*36;
            builder.Tick(PC,0,down.X,down.Y,false);
            input.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftMouseButton,IE_Released,0.f));
            input.ProcessInputStack({},0.f,false);
            builder.Tick(PC,0,down.X,down.Y,false);
            const auto& changed=builder.Map.doc.tunnels.at(id);
            Test.TestTrue(TEXT("Dragging the Z arrow bends the route down without moving X, Y or the portals"),
                changed.path[1].z<onLine.z-.4f && changed.path[1].x==onLine.x && changed.path[1].y==onLine.y &&
                changed.path.front().x==a.x && changed.path.front().z==a.z &&
                changed.path.back().x==b.x && changed.path.back().z==b.z);
            CtrlTap(EKeys::Z);
            Test.TestEqual(TEXT("One undo restores the height but keeps the added point"),builder.Map.doc.tunnels.at(id).path[1].z,onLine.z);
            CtrlTap(EKeys::Y);
            Test.TestTrue(TEXT("Redo applies the deformation"),builder.Map.doc.tunnels.at(id).path[1].z<onLine.z-.4f);
        } else if (Phase==22) capture(TEXT("Builder-Tunnel-Axes.png"));
        else if (Phase==23) {
            builder.Tick(PC,0,builderui::editMode.x+5,builderui::editMode.y+5,true);
            builder.Selected=builder.Map.doc.items.begin()->first;
            const auto p=builder.SelectedItem()->pos;
            builder.Orbit.frame(p,16);
            builder.UpdateOrbit(PC);
        } else if (Phase==24) {
            const auto initial=*builder.SelectedItem();
            auto& input=*PC.PlayerInput;
            for (const int axis:{0,1,2}) {
                const auto prior=*builder.SelectedItem();
                const auto arrow=builder.ProjectAxes(PC,prior.pos)[axis];
                const auto from=arrow.origin+arrow.direction*56;
                input.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftMouseButton,IE_Pressed,1.f));
                input.ProcessInputStack({},0.f,false);
                builder.Tick(PC,0,from.X,from.Y,true);
                const auto to=from+arrow.direction*28;
                builder.Tick(PC,0,to.X,to.Y,false);
                input.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftMouseButton,IE_Released,0.f));
                input.ProcessInputStack({},0.f,false);
                builder.Tick(PC,0,to.X,to.Y,false);
                const auto now=builder.SelectedItem()->pos;
                Test.TestTrue(TEXT("The selected model moves only on the grabbed world axis"),
                    (axis==0 ? now.x>prior.pos.x : now.x==prior.pos.x) &&
                    (axis==1 ? now.y>prior.pos.y : now.y==prior.pos.y) &&
                    (axis==2 ? now.z>prior.pos.z : now.z==prior.pos.z));
            }
            CtrlTap(EKeys::Z);
            Test.TestEqual(TEXT("Undo reverses the entire final drag in one transaction"),builder.SelectedItem()->pos.z,initial.pos.z);
        } else if (Phase==25) capture(TEXT("Builder-Model-Axes.png"));
        else if (Phase==26) {
            using namespace mapbuilder;
            auto close=[](Point a,Point b) {
                const auto d=district::difference(a,b); return district::dot(d,d)<.000001f;
            };
            const Point pivot{5,-3,44};
            for (const auto mode:{Symmetry::X,Symmetry::Y,Symmetry::Point}) {
                const Point start=mode==Symmetry::X ? Point{-5,-3,44} : mode==Symmetry::Y ? Point{5,-13,44} : Point{-5,-11,44};
                const Point end=mirror(start,mode,pivot);
                const Tunnel straight{91,{start,end},"metal-steel",false};
                const auto at=district::along(start,district::difference(end,start),.27f);
                const auto inserted=insertTunnelPoint(straight,1,at,mode,pivot);
                if (!Test.TestTrue(TEXT("All three symmetries add two points to the existing line"),
                    inserted && inserted->tunnel.path.size()==4 && inserted->mirrorIndex)) continue;
                const auto& path=inserted->tunnel.path;
                Test.TestTrue(TEXT("Counterpart is exactly reflected around the off-centre pivot without changing the portals"),
                    close(path.front(),start) && close(path.back(),end) && close(path[inserted->index],at) &&
                    close(path[*inserted->mirrorIndex],mirror(at,mode,pivot)));
                const Point lower{at.x,at.y,at.z-3};
                const auto moved=moveTunnelPoint(inserted->tunnel,inserted->index,lower,mode,pivot);
                Test.TestTrue(TEXT("Moving either point updates the other to the same elevation"),
                    close(moved.path[inserted->index],lower) &&
                    close(moved.path[*inserted->mirrorIndex],mirror(lower,mode,pivot)));
                const auto center=insertTunnelPoint(straight,1,{pivot.x+.02f,pivot.y,pivot.z},mode,pivot);
                const auto exact=insertTunnelPoint(straight,1,pivot,mode,pivot);
                Test.TestTrue(TEXT("A self-symmetric point is inserted once"),exact && exact->tunnel.path.size()==3 &&
                    pairedTunnelPoint(exact->tunnel,1,mode,pivot)==1);
                if (mode==Symmetry::X) Test.TestTrue(TEXT("A near-axis click snaps to the axis rather than making duplicate near points"),
                    center && center->tunnel.path.size()==3 && close(center->tunnel.path[1],pivot));
                const auto reversed=insertTunnelPoint(straight,1,mirror(at,mode,pivot),mode,pivot);
                Test.TestTrue(TEXT("Insertion from the far side keeps the clicked point selected"),
                    reversed && reversed->index==2 && reversed->mirrorIndex==1);
            }
            const Tunnel bent{92,{{-8,0,44},{-5,3,44},{5,3,44},{8,0,44}},"metal-steel",true};
            const auto branch=insertTunnelPoint(bent,1,{-6.5f,1.5f,44},Symmetry::X,{});
            Test.TestTrue(TEXT("Across different segments the mirrored insert follows the matching span"),
                branch && branch->mirrorIndex==4 && close(branch->tunnel.path[4],{6.5f,1.5f,44}));
            const auto asymmetric=bent;
            const auto missing=insertTunnelPoint(asymmetric,1,{-6.5f,1.5f,44},Symmetry::Point,{});
            Test.TestFalse(TEXT("There is no partial edit when a corresponding mirrored segment does not exist"),missing.has_value());
            builder.Tick(PC,0,builderui::tunnelTool.x+5,builderui::tunnelTool.y+5,true);
            const auto id=builder.Map.doc.tunnels.rbegin()->first;
            const auto t=builder.Map.doc.tunnels.at(id);
            const auto start=t.path.front(),end=t.path.back();
            if (!Test.TestTrue(TEXT("A straight symmetric route can be restored for the UI fixture"),
                builder.CommitTunnel(PC,Tunnel{id,{start,end},t.texture,false}))) return true;
            builder.Orbit.frame(district::along(start,district::difference(end,start),.5f),20);
            builder.UpdateOrbit(PC);
        } else if (Phase==27) {
            const auto id=builder.Map.doc.tunnels.rbegin()->first;
            const auto& t=builder.Map.doc.tunnels.at(id);
            const auto at=district::along(t.path.front(),district::difference(t.path.back(),t.path.front()),.27f);
            FVector2D cursor;
            if (!Test.TestTrue(TEXT("Can project a symmetric route for insertion"),builder.ProjectEditPoint(PC,at,cursor))) return true;
            builder.Tick(PC,0,cursor.X,cursor.Y,true);
            if (!Test.TestEqual(TEXT("One click adds both reflected points"),int(builder.Map.doc.tunnels.at(id).path.size()),4)) return true;
            CtrlTap(EKeys::Z);
            Test.TestEqual(TEXT("Undo removes both points together"),int(builder.Map.doc.tunnels.at(id).path.size()),2);
            CtrlTap(EKeys::Y);
            Test.TestEqual(TEXT("Redo restores both points together"),int(builder.Map.doc.tunnels.at(id).path.size()),4);
            builder.SelectedNode=1;
            auto moved=builder.Map.doc.tunnels.at(id).path[1];
            moved.z-=1.f;
            Test.TestTrue(TEXT("A vertical edit moves both waypoints but not the portals"),
                builder.ApplyAxisDestination(PC,moved) && builder.Map.doc.tunnels.at(id).path[2].z==moved.z &&
                builder.Map.doc.tunnels.at(id).path.front().z>moved.z);
        } else if (Phase==28) capture(TEXT("Builder-Tunnel-Symmetry.png"));
        else if (Phase==29) {
            using namespace mapbuilder;
            Tunnel t{101,{{-10,5,53},{2,9,53},{8,11,53}},"wall-tile-white",false};
            t.width=6.5f;
            t.floorTexture="stone-concrete";
            t.ceilingTexture="metal-corrugated";
            t.portals[0]=Point{1,0,0};
            const auto geo=makeTunnels({{t.id,t}});
            Test.TestTrue(TEXT("Floor, walls and ceiling each have separately textured surfaces"),
                geo.liners.size()==3 && geo.liners[0].texture==t.floorTexture &&
                geo.liners[1].texture==t.texture && geo.liners[2].texture==t.ceilingTexture &&
                !geo.liners[0].vertices.empty() && !geo.liners[1].vertices.empty() && !geo.liners[2].vertices.empty());
            float low=10,high=0;
            if (!geo.liners.empty()) for (const auto& v:geo.liners[0].vertices) {
                if (std::abs(v.x+10)<.001f && v.nz>.5f) {low=std::min(low,v.y); high=std::max(high,v.y);}
                Test.TestTrue(TEXT("The oblique duct liner never projects out of the portal plane"),v.x>=-10.001f);
            }
            Test.TestTrue(TEXT("An oblique route has the authored clear width exactly on the wall plane"),
                FMath::IsNearlyEqual(high-low,6.5f,.001f));
            t.portals[0]=Point{0,0,1}; t.path[1].z=47; t.path[2].z=46;
            const auto shaft=makeTunnels({{t.id,t}});
            Test.TestTrue(TEXT("The cutter for a floor portal crosses the clicked floor plane"),
                std::any_of(shaft.cuts.begin(),shaft.cuts.end(),[](const auto& cut){return cut.low.z<53 && cut.high.z>53;}));
            Tunnel corner{102,{{-12,-22,46},{-2,-22,46},{-2,-12,46}},"tunnel-tile-wall",false};
            corner.width=5;
            const auto hard=makeTunnels({{corner.id,corner}});
            Test.TestTrue(TEXT("A 90-degree hard corner keeps two straight lined sections"),
                validTunnel(corner) && hard.cuts.size()==4 && tunnelPath(corner).size()==3);
            district::Mesh fixture;
            fixture.batch.resize(district::materialCount+1);
            for (const auto& liner:hard.liners)
                fixture.batch.back().insert(fixture.batch.back().end(),liner.vertices.begin(),liner.vertices.end());
            district::WorldCollision walk;
            walk.build(fixture,fixture.batch.size(),{}, {},64);
            const auto firstLeg=walk.moveHorizontal({-8,-22,44.71f},district::standingHeight,district::hitRadius,6,0);
            const auto secondLeg=walk.moveHorizontal(firstLeg,district::standingHeight,district::hitRadius,0,6);
            Test.TestTrue(TEXT("A standing player can take both sides of the 90-degree corner"),
                firstLeg.x>-2.02f && secondLeg.y>-16.02f);
            corner.path[0].x=-2.75f;
            Test.TestFalse(TEXT("A too-short leg is rejected instead of folding a wide right-angle tunnel"),validTunnel(corner));
            auto click=[&](builderui::Rect r){ builder.Tick(PC,0,r.x+4,r.y+4,true); };
            const auto id=builder.SelectedTunnel;
            click(builderui::tunnelTexture);
            if (!Test.TestTrue(TEXT("Tunnel settings offers editable clear width"),builder.BlockFields[0].IsValid())) return true;
            builder.BlockFields[0]->SetText(FText::FromString(TEXT("0")));
            click(builderui::blockAccept);
            Test.TestTrue(TEXT("An invalid width leaves the tunnel settings open"),builder.Modal==decltype(builder.Modal)::Block);
            builder.BlockFields[0]->SetText(FText::FromString(TEXT("7.5")));
            if (!Test.TestTrue(TEXT("Tunnel settings offers an independent clear height"),builder.BlockFields[1].IsValid())) return true;
            builder.BlockFields[1]->SetText(FText::FromString(TEXT("21")));
            click(builderui::blockAccept);
            Test.TestTrue(TEXT("An out-of-range height leaves the settings open"),builder.Modal==decltype(builder.Modal)::Block);
            builder.BlockFields[1]->SetText(FText::FromString(TEXT("3.4")));
            click(builderui::tunnelSurface(0)); builder.BlockDialogTexture="stone-slate";
            click(builderui::tunnelSurface(1)); builder.BlockDialogTexture="wall-brick-light";
            click(builderui::tunnelSurface(2)); builder.BlockDialogTexture="metal-painted";
            click(builderui::blockAccept);
            const auto& changed=builder.Map.doc.tunnels.at(id);
            Test.TestTrue(TEXT("Applying settings stores the three selected material IDs and the new width and height"),
                changed.width==7.5f && changed.height==3.4f && changed.floorTexture=="stone-slate" && changed.texture=="wall-brick-light" &&
                changed.ceilingTexture=="metal-painted");
            auto doc=builder.Map.doc;
            doc.tunnels.emplace(t.id,t);
            FString encoded;
            Document saved;
            Test.TestTrue(TEXT("Width, height, three material roles and a floor attachment survive a saved-map round trip"),
                serialize(doc,encoded) && deserialize(encoded,saved) && saved.tunnels.at(id).width==7.5f && saved.tunnels.at(id).height==3.4f &&
                saved.tunnels.at(id).floorTexture=="stone-slate" && saved.tunnels.at(id).ceilingTexture=="metal-painted" &&
                saved.tunnels.at(t.id).portals[0] && saved.tunnels.at(t.id).portals[0]->z==1.f);
            click(builderui::tunnelTexture);
        } else if (Phase==30) capture(TEXT("Builder-Tunnel-Settings.png"));
        else if (Phase==31) {
            using namespace mapbuilder;
            // Minimal reconstruction of a shaft between a prefab deck and a
            // room roof just above the deck's independently textured underside.
            Tunnel shaft{1,{{.55f,-.60f,43.626f},{.73f,-.59f,45}},"tunnel-wood-wall",false};
            shaft.width=3;
            shaft.portals={Point{0,0,1},Point{0,0,1}};
            const auto bore=makeTunnels({{shaft.id,shaft}});
            std::vector<district::Vertex> underside{
                {-3,-3,43.5f,0,0,0,0,-1},{-3,3,43.5f,0,1,0,0,-1},{3,3,43.5f,1,1,0,0,-1},
                {-3,-3,43.5f,0,0,0,0,-1},{3,3,43.5f,1,1,0,0,-1},{3,-3,43.5f,1,0,0,0,-1}};
            Test.TestTrue(TEXT("An attached shaft cuts through a separate underside just behind its mouth"),
                cutTriangles(underside,bore.cuts));
            auto hits=[&](float at) {
                for (size_t i=0;i<underside.size();i+=3) {
                    auto point=[](const auto& v){return Point{v.x,v.y,v.z};};
                    if (district::WorldCollision::segmentFraction(
                        {point(underside[i]),point(underside[i+1]),point(underside[i+2])},
                        {at,-.59f,43.4f},{at,-.59f,43.6f})>=0) return true;
                }
                return false;
            };
            Test.TestTrue(TEXT("The center opens but the surrounding original textured floor is retained"),!hits(.73f) && hits(2.8f));
            Tunnel diagonal{2,{{-12,-4,52},{3,1,46},{13,8,47}},"tunnel-wood-wall",false};
            diagonal.width=3;
            diagonal.portals[0]=Point{-1,0,0};
            const auto slope=makeTunnels({{diagonal.id,diagonal}});
            Test.TestTrue(TEXT("The angled throat connects inner and outer walls with a raised frame on the attachment plane"),
                slope.liners.size()==3 && std::count_if(slope.liners[1].vertices.begin(),slope.liners[1].vertices.end(),[](const auto& v) {
                    return std::abs(v.x+12.085f)<.005f && v.nx<-.99f;
                })>=24);
            Tunnel tall{3,{{0,0,12},{10,0,12}},"wood-pine",false};
            tall.width=4;
            tall.height=6;
            const auto high=makeTunnels({{3,tall}});
            Test.TestTrue(TEXT("Clear height moves the floor and ceiling without changing the width"),
                high.cuts[0].low.z==9 && high.cuts[0].high.z==15 && high.cuts[0].low.y==-2 && high.cuts[0].high.y==2);
            const auto gate=tunnelPortalOutline({},Point{0,0,1},4,6);
            Test.TestTrue(TEXT("Floor entry preview has the same rectangular size as its cut"),
                std::abs(gate[0].x-gate[1].x)==4 && std::abs(gate[0].y-gate[3].y)==6);
            Document room;
            Item shell;
            shell.id=4; shell.prop=terrainBlock; shell.hollow=true; shell.pos={9,0,0}; shell.boxSize={6,8,6};
            room.items.emplace(shell.id,shell);
            Tunnel entry{5,{{0,1,2},{6,0,2.5f}},"wood-pine",false};
            entry.portals[1]=Point{-1,0,0};
            room.tunnels.emplace(entry.id,entry);
            const auto entrance=makeDocumentTunnels(room);
            const auto around=entrance.liners[1].vertices;
            Test.TestTrue(TEXT("Angled entry spans the hollow shell and places its thick frame against the inside face"),
                std::count_if(around.begin(),around.end(),[](const auto& v) {
                    return std::abs(v.x-6.335f)<.005f && v.nx>.99f;
                })>=24);
            Document reference;
            if (!mapbuilder::readSave(TEXT("RegressionReference"),reference)) return true;
            const int stage=builder.Stages.IndexOfByPredicate([&](const auto& s) { return s.id==UTF8_TO_TCHAR(reference.stage.c_str()); });
            builder.EndSession(PC);
            if (!Test.TestTrue(TEXT("The reference map reloads from an isolated copy"),builder.Start(PC,stage,std::move(reference),FString()))) return true;
            if (builder.Map.doc.stage=="workbench-night" && builder.Map.doc.tunnels.contains(237)) {
                const auto& t=builder.Map.doc.tunnels.at(237);
                const auto p=t.path.front();
                Test.TestFalse(TEXT("The preset underside no longer blocks the saved shaft"),
                    mapbuilder::cast(PC.Game,{p.x,p.y,43.58f},{p.x,p.y,43.39f},0,0,&PC.StagePick).has_value());
                const auto through=PC.Game.cast(0,{p.x,p.y,43.39f},{0,0,1},1.85f,{});
                Test.TestTrue(TEXT("A shot from the cast room reaches above the preset tabletop through its shaft"),
                    !through.surface && through.end.z>45.f);
                if (!builder.Map.doc.tunnels.contains(232)) return true;
                const auto q=builder.Map.doc.tunnels.at(232).path.front();
                // The real slanted entrance hits the outside of the hollow room.
                // Cast across the lining, halfway through the thickness of its wall.
                const float x=q.x+.125f;
                Test.TestTrue(TEXT("The saved room join has no see-through slit between the two faces of the wall"),
                    mapbuilder::cast(PC.Game,{x,q.y-2.35f,q.z},{x,q.y-2.62f,q.z},0,0,&PC.StagePick,false).has_value());
                Test.TestTrue(TEXT("A threshold closes the gap under the higher room floor"),
                    mapbuilder::cast(PC.Game,{q.x+.1f,q.y,38.25f},{q.x+.45f,q.y,38.25f},0,0,&PC.StagePick,false).has_value());
                const auto preserved=mapbuilder::cast(PC.Game,{q.x+.43f,q.y,38.41f},{q.x+.43f,q.y,38.32f},0,0,&PC.StagePick,false);
                Test.TestTrue(TEXT("The cutter leaves the room floor just beyond the inside wall intact"),preserved && preserved->owner==223);
                Test.TestFalse(TEXT("The room join frame does not block the clear doorway"),
                    mapbuilder::cast(PC.Game,{q.x-.15f,q.y,q.z},{q.x+.6f,q.y,q.z},0,0,&PC.StagePick,false).has_value());
                builder.Orbit.frame({p.x,p.y,43.5f},12.f);
                builder.UpdateOrbit(PC);
            }
        } else if (Phase==32) capture(TEXT("Builder-Tunnel-Reference.png"));
        else if (Phase==33 && builder.Map.doc.stage=="workbench-night" && builder.Map.doc.tunnels.contains(232)) {
            const auto q=builder.Map.doc.tunnels.at(232).path.front();
            builder.Tick(PC,.01f,builderui::mode.x+4,builderui::mode.y+4,true);
            PC.Game.player={q.x+1.3f,q.y-.4f,q.z+.55f};
            PC.Game.yaw=district::pi-.15f; PC.Game.pitch=-.16f;
            PC.UpdateCamera(0);
        } else if (Phase==34) capture(TEXT("Builder-Tunnel-RoomJoin.png"));
        else return true;
        ++Phase;
        Due=FPlatformTime::Seconds()+.55;
        return false;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuilderToolBoot,"Mapwar.BuilderApp.Tool",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FBuilderToolBoot::RunTest(const FString&) {
    auto* pc=gameController();
    if (!TestNotNull(TEXT("The builder executable created a local controller"),pc)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FExerciseBuilderApp(*pc,*this));
    return true;
}

#endif
