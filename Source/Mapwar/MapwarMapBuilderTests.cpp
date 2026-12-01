#include "MapBuilderSave.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DistrictMeshIO.h"
#include "DistrictPrepared.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonSerializer.h"

namespace {
using namespace mapbuilder;
using district::WorldCollision;
constexpr auto flags=EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter;
constexpr float geometryTolerance=1.e-5f; // Ray interpolation and trigonometry operate on float.

std::vector<WorldCollision::Face> Flat(float height,float side) {
    return {{{-side,-side,height},{side,-side,height},{side,side,height}},
            {{-side,-side,height},{side,side,height},{-side,side,height}}};
}
void SetStage(Round& game) {
    game.mode=district::Mode::Explore;
    game.screen=district::Screen::Play;
    game.builderStage=true;
    game.gridWidth=16;
    game.elev.assign(16*16,0.f);
    game.nav.assign(16*16,2);
    district::Mesh mesh;
    mesh.batch.resize(district::materialCount);
    for (const auto& f:Flat(0,9))
        for (Point p:{f.a,f.b,f.c}) mesh.batch[0].push_back({p.x,p.y,p.z,-2,0,0,0,1});
    game.floor.build(mesh.batch[0],16);
    game.collision.build(mesh,district::materialCount,{}, {},16);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuilderShotFloors,"Mapwar.MapBuilder.TunnelShots",flags)
bool FBuilderShotFloors::RunTest(const FString&) {
    Round game;
    SetStage(game);
    // The navigation grid still represents an uncut deck. Its remaining
    // geometry is on only one side of the shaft.
    game.elev.assign(16*16,45.f);
    const std::vector<district::Vertex> deck{
        {2,-4,45,-2,0,0,0,1},{8,-4,45,-2,0,0,0,1},{2,8,45,-2,0,0,0,1}};
    game.floor.build(deck,16);
    for (const bool preview:{false,true}) {
        game.builderStage=preview;
        game.authoredShotFloors=!preview;
        const auto shaft=game.cast(0,{0,0,43},{0,0,1},4,{});
        TestTrue(TEXT("Preview and exported maps both use the carved floor, not the height grid"),
            !shaft.surface && shaft.end.z==47.f);
        const auto intact=game.cast(0,{3,0,47},{0,0,-1},4,{});
        TestTrue(TEXT("Uncut walkable triangles still stop shots"),intact.surface && std::abs(intact.end.z-45.f)<.005f);
        TestTrue(TEXT("Grenade bounce takes its normal from the actual contact floor"),
            game.bounceNormal(intact.end,{0,0,-1}).z>.99f);
    }
    game.builderStage=false;
    game.authoredShotFloors=false;
    TestTrue(TEXT("Ordinary city maps still use the terrain-height fallback"),
        game.cast(0,{0,0,43},{0,0,1},4,{}).surface);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuilderRay,"Mapwar.MapBuilder.Ray",flags)
bool FBuilderRay::RunTest(const FString&) {
    Round game;
    SetStage(game);
    const std::vector<Surface> build{{{{-9,-9,0},{9,-9,0},{9,9,0},{-9,9,0}},0}};
    const auto stage=cast(game,{0,0,8},{0,0,-5});
    TestTrue(TEXT("Stage contact batch is pickable"),stage && stage->owner==0 && stage->pos.z==0 && permitted(*stage,build));
    game.collision.setEditorObject(17,Flat(1.4f,2));
    game.collision.setEditorObject(18,Flat(2.8f,1));
    const auto top=cast(game,{0,0,8},{0,0,-5});
    TestTrue(TEXT("The uppermost placed surface receives the next prop"),
        top && top->owner==18 && FMath::IsNearlyEqual(top->pos.z,2.8f,geometryTolerance) && permitted(*top,build));
    const auto under=cast(game,{0,0,8},{0,0,-5},18);
    TestTrue(TEXT("Moving ignores the object being held"),under && under->owner==17);
    const auto floorOnly=cast(game,{0,0,8},{0,0,-5},18,17);
    TestTrue(TEXT("A moving pair is excluded from its own placement ray"),floorOnly && floorOnly->owner==0);
    TestFalse(TEXT("Undersides cannot receive an object"),permitted(Hit{{0,0,1},{0,0,-1},.5f,17},build));
    TestFalse(TEXT("Outside the mesh there is no floor to place on"),cast(game,{13,0,8},{13,0,-5}).has_value());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuilderSymmetry,"Mapwar.MapBuilder.Symmetry",flags)
bool FBuilderSymmetry::RunTest(const FString&) {
    Item a; a.id=1; a.kind=Kind::Red; a.pos={3,4,5}; a.yaw=.37f; a.surfaceZ=5;
    for (Symmetry mode:{Symmetry::Off,Symmetry::X,Symmetry::Y,Symmetry::Point}) {
        a.pairMode=mode; a.mate=mode==Symmetry::Off ? 0 : 2;
        const Item b=mirrorItem(a,mode);
        const bool fx=mode==Symmetry::X || mode==Symmetry::Point, fy=mode==Symmetry::Y || mode==Symmetry::Point;
        TestEqual(TEXT("Position X"),b.pos.x,fx ? -3.f : 3.f);
        TestEqual(TEXT("Position Y"),b.pos.y,fy ? -4.f : 4.f);
        TestTrue(TEXT("Heading vector follows the same reflection as the position"),
            FMath::IsNearlyEqual(std::cos(b.yaw),(fx ? -1.f : 1.f)*std::cos(a.yaw),geometryTolerance) &&
            FMath::IsNearlyEqual(std::sin(b.yaw),(fy ? -1.f : 1.f)*std::sin(a.yaw),geometryTolerance));
        TestTrue(TEXT("Teams are swapped only when mirroring"),b.kind==(mode==Symmetry::Off ? Kind::Red : Kind::Blue));
        TestTrue(TEXT("Partners point back to the edited object"),b.id==(a.mate ? a.mate : a.id) && b.mate==(a.mate ? a.id : 0));
        TestTrue(TEXT("Reflecting either partner restores the original"),sameItem(mirrorItem(b,mode),a));
        Item pad=a; pad.kind=Kind::Pad; pad.landing={-7,2,9};
        const Item otherPad=mirrorItem(pad,mode);
        TestTrue(TEXT("Jump landing XY follows the same transform as launch XY"),
            otherPad.landing.x==(fx ? 7.f : -7.f) && otherPad.landing.y==(fy ? -2.f : 2.f) && otherPad.landing.z==9.f);
    }
    Item odd; odd.id=1; odd.mate=2; odd.pairMode=Symmetry::X; odd.pos={5,1,0}; odd.yaw=.3f;
    const std::vector<WorldCollision::Face> local{{{0,0,0},{1,0,0},{.8f,2,0}}};
    const auto f=transformedFaces(local,odd).front();
    const auto g=transformedFaces(local,mirrorItem(odd,odd.pairMode)).front();
    auto same=[](Point p,Point q) {
        return FMath::IsNearlyEqual(p.x,q.x,geometryTolerance) && FMath::IsNearlyEqual(p.y,q.y,geometryTolerance) && p.z==q.z;
    };
    TestTrue(TEXT("An asymmetric model is actually reflected, with its upward winding preserved"),
        same(mirror(f.a,Symmetry::X),g.a) && same(mirror(f.b,Symmetry::X),g.c) && same(mirror(f.c,Symmetry::X),g.b));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuilderReplace,"Mapwar.MapBuilder.ReplaceAndHistory",flags)
bool FBuilderReplace::RunTest(const FString&) {
    Item a; a.id=1; a.prop="crate"; a.pos={2,4,6}; a.surfaceZ=6; a.yaw=.5f; a.mate=2; a.pairMode=Symmetry::X;
    Item b=a;
    TestTrue(TEXT("All three dimensions at the relative boundary are included"),similarSize({4,4,4},{3,5,5}));
    TestFalse(TEXT("Matching footprint does not hide excess height"),similarSize({4,4,4},{4,4,5.01f}));
    TestFalse(TEXT("Zero dimensions are excluded"),similarSize({0,4,4},{0,4,4}));
    TestTrue(TEXT("Replacement is available for matching size"),replaceProp(b,"barrel",{4,4,4},{3,5,4}));
    TestTrue(TEXT("Placement and contact elevation are unchanged"),sameItem(Item{b.id,b.mate,b.kind,"crate",b.pos,b.landing,b.yaw,b.surfaceZ,b.reflected,b.pairMode},a));
    const Item mate=mirrorItem(a,a.pairMode), newMate=mirrorItem(b,b.pairMode);
    History history;
    history.reset({"workbench-day",Symmetry::X,{{a.id,a},{mate.id,mate}}});
    history.commit({{{a,b},{mate,newMate}},Symmetry::X,Symmetry::X});
    TestTrue(TEXT("Paired replacement is a single transaction"),sameItem(history.doc.items.at(2),newMate));
    history.undo();
    TestTrue(TEXT("Undo restores both members"),sameItem(history.doc.items.at(1),a) && sameItem(history.doc.items.at(2),mate));
    history.redo();
    TestTrue(TEXT("Redo does not change the saved partner ID"),sameItem(history.doc.items.at(2),newMate));
    history.commit({{{b,{}},{newMate,{}}},Symmetry::X,Symmetry::X});
    TestTrue(TEXT("Erasing a pair is atomic"),history.doc.items.empty());
    history.undo();
    TestEqual(TEXT("Undo restores both deleted members"),int(history.doc.items.size()),2);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuilderContacts,"Mapwar.MapBuilder.Contacts",flags)
bool FBuilderContacts::RunTest(const FString&) {
    Round game;
    SetStage(game);
    auto tick=[&](float seconds) { for (int i=0;i<int(seconds*120);++i) {
        game.update(1.f/120,0,0,false);
    }};
    game.collision.setEditorObject(1,Flat(2,1.5f));
    game.collision.setEditorObject(2,{{{4,-2,0},{4,2,0},{4,0,3}}});
    game.player={0,0,4+district::eyeHeight(0)};
    game.airborne=true;
    tick(1);
    TestTrue(TEXT("Runner lands on new triangles"),!game.airborne && FMath::Abs(game.player.z-district::eyeHeight(0)-2)<.01f);
    game.collision.setEditorObject(1,{});
    tick(1);
    TestTrue(TEXT("Removing the support makes the runner fall"),FMath::Abs(game.player.z-district::eyeHeight(0))<.01f);
    TestFalse(TEXT("Removing one object keeps another solid"),game.collision.clearSegment({3,0,1},{5,0,1}));
    game.jumpPads.push_back({{0,0,0},{3,0,0},.6f});
    tick(.96f);
    TestTrue(TEXT("The existing pad motion lands near the edited target"),
        FMath::Abs(game.player.x-3)<.15f && FMath::Abs(game.player.z-district::eyeHeight(0))<.06f);
    game.hazards.push_back({{2,-1,-1},{3.5f,1,.2f},9999});
    game.protection=2;
    tick(.01f);
    TestTrue(TEXT("The stage hazard eliminates even during spawn protection"),
        game.respawns==1 && !game.eliminations.empty() && game.eliminations.back().hazard);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuilderPreparedStage,"Mapwar.MapBuilder.PreparedStage",flags)
bool FBuilderPreparedStage::RunTest(const FString&) {
    constexpr int width=16;
    district::Mesh mesh;
    const auto backdrop=district::materialCount, walk=backdrop+1;
    mesh.batch.resize(walk+1);
    for (const auto& f:Flat(0,4))
        for (Point p:{f.a,f.b,f.c}) {
            mesh.batch[0].push_back({p.x,p.y,p.z,-2,0,0,0,1});
            mesh.batch[walk].push_back({p.x,p.y,p.z,0,0,0,0,1});
        }
    for (Point p: {Point{6,-2,0},Point{6,2,0},Point{6,0,3}})
        mesh.batch[backdrop].push_back({p.x,p.y,p.z,0,0,1,0,0});
    district::PreparedDistrict live;
    live.build(mesh,width,true,{});
    TestEqual(TEXT("Only the trailing walk photo is excluded from world collision"),
        district::collisionInput::firstRoadPhotoBatch(mesh),size_t(walk));
    TestEqual(TEXT("The floor keeps the marked batch-0 triangles"),live.floor.faces.size(),size_t(2));
    TestEqual(TEXT("The backdrop remains solid without duplicate walk faces"),live.collision.faces.size(),size_t(1));
    live.collision.setEditorObject(1,Flat(2,1));
    TestFalse(TEXT("The live editor object blocks rays"),live.collision.clearSegment({0,0,3},{0,0,1}));

    std::vector<uint8_t> bytes;
    district::PreparedWriter writer{[&](const void* data,size_t count) {
        const auto* first=static_cast<const uint8_t*>(data);
        bytes.insert(bytes.end(),first,first+count);
        return true;
    }};
    if (!TestTrue(TEXT("Prepared stage can be written with an active edit"),live.archive(writer,mesh,width,true))) return false;
    district::PreparedReader reader{bytes.data(),bytes.size()};
    district::PreparedDistrict cached;
    if (!TestTrue(TEXT("Static collision cache loads"),cached.archive(reader,mesh,width,true) && !reader.left)) return false;
    TestEqual(TEXT("Floor contacts survive cache reload"),cached.floor.faces.size(),size_t(2));
    TestFalse(TEXT("Backdrop still blocks rays after reload"),cached.collision.clearSegment({5,0,1},{7,0,1}));
    TestTrue(TEXT("Live editor geometry never leaks into the cache"),cached.collision.clearSegment({0,0,3},{0,0,1}));
    cached.collision.setEditorObject(1,Flat(2,1));
    TestFalse(TEXT("Editor collision can be added after cache reload"),cached.collision.clearSegment({0,0,3},{0,0,1}));
    cached.collision.setEditorObject(1,{});
    TestFalse(TEXT("Removing an edit preserves the cached backdrop"),cached.collision.clearSegment({5,0,1},{7,0,1}));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuilderSave,"Mapwar.MapBuilder.SaveRoundTrip",flags)
bool FBuilderSave::RunTest(const FString&) {
    Item a; a.id=1; a.prop="crate"; a.pos={1,2,3}; a.surfaceZ=3; a.yaw=.25f;
    Item b; b.id=2; b.kind=Kind::Red; b.pos={4,3,2}; b.surfaceZ=2; b.yaw=-2.3f; b.mate=3; b.pairMode=Symmetry::Y;
    const Item c=mirrorItem(b,b.pairMode);
    Item pad; pad.id=4; pad.kind=Kind::Pad; pad.pos={1,2,3}; pad.surfaceZ=3; pad.landing={-4,3,4};
    Document original{"workbench-day",Symmetry::Point,{{1,a},{2,b},{3,c},{4,pad}}}, loaded;
    FString json;
    if (!TestTrue(TEXT("Can write a valid map"),serialize(original,json)) ||
        !TestTrue(TEXT("Can read it back"),deserialize(json,loaded))) return false;
    TestTrue(TEXT("Stage and current symmetry carry over"),loaded.stage==original.stage && loaded.symmetry==original.symmetry);
    for (const auto& [id,item]:original.items) {
        const auto found=loaded.items.find(id);
        TestTrue(TEXT("All placed values and partner IDs carry over"),found!=loaded.items.end() && sameItem(item,found->second));
    }
    const FString name=TEXT("ビルダー往復-")+FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString file=FPaths::ProjectSavedDir()/TEXT("MapBuilder")/(name+TEXT(".json"));
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*file,false); };
    Document fromDisk;
    if (TestTrue(TEXT("Named save creates a JSON file"),writeSave(name,original)) &&
        TestTrue(TEXT("Named load reads the same file"),readSave(name,fromDisk))) {
        const auto jump=fromDisk.items.find(4), partner=fromDisk.items.find(3);
        TestTrue(TEXT("File reload preserves the jump's landing and pair link"),
            jump!=fromDisk.items.end() && partner!=fromDisk.items.end() &&
            sameItem(jump->second,pad) && sameItem(partner->second,c));
    }
    TestFalse(TEXT("Malformed saves do not change the active document"),deserialize(TEXT("{\"version\":1}"),loaded));
    TestEqual(TEXT("Items remain after failure"),int(loaded.items.size()),4);
    original.items.erase(3);
    TestFalse(TEXT("Dangling pairs cannot be saved"),serialize(original,json));
    TestTrue(TEXT("Named maps can use Japanese"),validSaveName(TEXT("工作机 1")));
    TestFalse(TEXT("Names cannot escape Saved/MapBuilder"),validSaveName(TEXT("../Map")));
    TestFalse(TEXT("Windows device names are rejected"),validSaveName(TEXT("COM1.test")));
    return true;
}

// The editable preset catalog is intentionally absent from the packaged game.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuilderStageFalls,"Mapwar.MapBuilder.StageFalls",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBuilderStageFalls::RunTest(const FString&) {
    for (const TCHAR* stage:{TEXT("workbench-day"),TEXT("workbench-night"),TEXT("pool"),TEXT("round-pool")}) {
        const FString folder=FPaths::ProjectContentDir()/TEXT("District/Stages")/stage;
        TArray<uint8> bytes;
        district::Mesh mesh;
        Round game;
        FString manifest;
        TSharedPtr<FJsonObject> json;
        const TArray<TSharedPtr<FJsonValue>>* hazards=nullptr;
        if (!TestTrue(FString::Printf(TEXT("%s: read bundled contact mesh, navigation and hazards"),stage),
            FFileHelper::LoadFileToArray(bytes,*(folder/TEXT("district.mesh"))) && ReadMapwarDistrictMesh(bytes,mesh) &&
            FFileHelper::LoadFileToArray(bytes,*(folder/TEXT("district.nav"))) && game.load(bytes.GetData(),bytes.Num()) &&
            FFileHelper::LoadFileToString(manifest,*(folder/TEXT("district.json"))) &&
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(manifest),json) &&
            json.IsValid() && json->TryGetArrayField(TEXT("hazards"),hazards) && !hazards->IsEmpty())) continue;

        district::PreparedDistrict prepared;
        prepared.build(mesh,game.gridWidth,game.meshFloor,{});
        game.floor=std::move(prepared.floor);
        game.collision=std::move(prepared.collision);
        for (const auto& hazard:*hazards) {
            const auto& object=hazard->AsObject();
            auto point=[&](const TCHAR* key) {
                const auto& xyz=object->GetArrayField(key);
                return Point{float(xyz[0]->AsNumber()),float(xyz[1]->AsNumber()),float(xyz[2]->AsNumber())};
            };
            game.hazards.push_back({point(TEXT("min")),point(TEXT("max"))});
        }
        game.builderStage=true;
        game.mode=district::Mode::Explore;
        game.start(0,0);
        const bool desk=FStringView(stage).StartsWith(TEXT("workbench"));
        game.player=desk ? Point{44.7f,15,45+district::eyeHeight(0)} : Point{0,0,15+district::eyeHeight(0)};
        game.yaw=0;
        game.airborne=!desk;
        if (desk) for (int i=0;i<120;++i) game.update(1.f/120,1,0,false);
        for (int i=0;i<360 && game.eliminations.empty();++i) game.update(1.f/120,0,0,false);
        TestTrue(FString::Printf(TEXT("%s: landing on the rug or water counts as a fall"),stage),
            game.respawns==1 && !game.eliminations.empty() && game.eliminations.back().hazard);
    }
    return true;
}
#endif
