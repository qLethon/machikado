#include "MapwarGame.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "ToyArmory.h"
#include "Materials/MaterialInterface.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "UnrealClient.h"

namespace {
bool validPart(const toyarmory::Part& part) {
    const int vertices=part.positions.Num();
    if (vertices<3 || part.indices.Num()<3 || part.indices.Num()%3!=0
        || part.normals.Num()!=vertices || part.uv.Num()!=vertices) return false;
    for (int index:part.indices) if (!part.positions.IsValidIndex(index)) return false;
    for (int i=0;i<vertices;++i) {
        const auto uv=part.uv[i];
        if (part.positions[i].ContainsNaN() || !part.normals[i].IsNormalized() || uv.ContainsNaN()
            || uv.X<0 || uv.X>1 || uv.Y<0 || uv.Y>1) return false;
    }
    return true;
}

// Project opaque triangles onto a common-sized frame. Repainting, retessellation or resizing
// an otherwise identical prop cannot produce the distinct outlines required for its shop models.
TBitArray<> silhouette(const toyarmory::Prop& prop,bool overhead) {
    constexpr int width=64,height=40;
    TBitArray<> mask(false,width*height);
    FBox bounds(ForceInit);
    for (const auto* part:{&prop.body,&prop.rotor})
        for (const auto& p:part->positions) bounds+=p;
    const auto project=[&](const FVector& p) {
        const auto size=bounds.GetSize(),offset=p-bounds.Min;
        return FVector2D(width*offset.X/size.X,overhead ? height*offset.Y/size.Y : height*offset.Z/size.Z);
    };
    const auto edge=[](FVector2D a,FVector2D b,FVector2D p) {
        return (b.X-a.X)*(p.Y-a.Y)-(b.Y-a.Y)*(p.X-a.X);
    };
    for (const auto* part:{&prop.body,&prop.rotor}) {
        TArray<FVector2D> projected;
        projected.Reserve(part->positions.Num());
        for (const auto& vertex:part->positions) projected.Add(project(vertex));
        for (int i=0;i<part->indices.Num();i+=3) {
            const auto a=projected[part->indices[i]],b=projected[part->indices[i+1]],c=projected[part->indices[i+2]];
            const double area=edge(a,b,c);
            if (FMath::Abs(area)<1.e-8) continue;
            const int left=FMath::Max(0,FMath::FloorToInt(std::min({a.X,b.X,c.X})));
            const int right=FMath::Min(width,FMath::CeilToInt(std::max({a.X,b.X,c.X})));
            const int top=FMath::Max(0,FMath::FloorToInt(std::min({a.Y,b.Y,c.Y})));
            const int bottom=FMath::Min(height,FMath::CeilToInt(std::max({a.Y,b.Y,c.Y})));
            for (int y=top;y<bottom;++y) for (int x=left;x<right;++x) {
                const FVector2D middle(x+.5,y+.5);
                if (area*edge(a,b,middle)>=0 && area*edge(b,c,middle)>=0 && area*edge(c,a,middle)>=0)
                    mask[y*width+x]=true;
            }
        }
    }
    return mask;
}

double differingOutline(const TBitArray<>& a,const TBitArray<>& b) {
    int occupied=0,changed=0;
    for (int i=0;i<a.Num();++i) {
        occupied+=a[i] || b[i];
        changed+=bool(a[i])!=bool(b[i]);
    }
    return double(changed)/FMath::Max(1,occupied);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarPropTest,"Mapwar.Gameplay.ToyProps",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarPropTest::RunTest(const FString&) {
    using namespace district;
    TestNotNull(TEXT("The enamel shader is cooked"),LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Generated/M_ToyEnamel.M_ToyEnamel")));
    TestNotNull(TEXT("The packed enamel texture decodes"),toyarmory::enamel());
    int available=0;
    for (int slot=0;slot<int(weapons.size());++slot) {
        const auto weapon=static_cast<Weapon>(slot);
        const auto& starter=toyarmory::get(weapon);
        std::array<std::array<TBitArray<>,2>,4> outlines;
        for (int model=0;model<4;++model) {
            const auto variant=static_cast<WeaponVariant>(model);
            const auto& prop=toyarmory::get(weapon,variant);
            const FString label=FString::Printf(TEXT("Slot %d, variant %d"),slot,model);
            if (!weaponVariantAvailable(weapon,variant)) {
                TestTrue(label+TEXT(" falls back to the starter"),&prop==&starter);
                continue;
            }
            ++available;
            const bool rotating=weapon==Weapon::Gatling;
            const bool geometry=prop.body.indices.Num()>800 && validPart(prop.body)
                && (rotating ? validPart(prop.rotor) : prop.rotor.positions.IsEmpty() && prop.rotor.indices.IsEmpty());
            if (!TestTrue(label+TEXT(" has triangles, UVs and normals; only gatlings have a separate rotor"),geometry)) continue;
            FBox bounds(ForceInit);
            for (const auto* part:{&prop.body,&prop.rotor}) for (const auto& p:part->positions) bounds+=p;
            const FVector size=bounds.GetSize();
            if (!TestTrue(label+TEXT(" has a three-dimensional model and a forward pulse tip"),
                size.GetMin()>0 && !prop.tip.ContainsNaN() && prop.tip.X>0
                && bounds.ExpandBy(5).IsInsideOrOn(prop.tip) && FMath::Abs(prop.tip.X-bounds.Max.X)<FMath::Max(5.,.12*size.X))) continue;
            auto& views=outlines[model];
            views={silhouette(prop,false),silhouette(prop,true)};
            for (int previous=0;previous<model;++previous) {
                const auto& other=outlines[previous];
                if (other[0].IsEmpty()) continue;
                TestTrue(label+FString::Printf(TEXT(" differs in silhouette from variant %d"),previous),
                    FMath::Max(differingOutline(views[0],other[0]),differingOutline(views[1],other[1]))>.05);
            }
        }
        TestTrue(TEXT("An out-of-range variant uses that slot's starter"),
            &toyarmory::get(weapon,static_cast<WeaponVariant>(99))==&starter);
    }
    TestTrue(TEXT("An unknown slot resolves safely to the starter pencil"),
        &toyarmory::get(static_cast<Weapon>(99),WeaponVariant::Heavy)==&toyarmory::get(Weapon::Spade));
    TestEqual(TEXT("Every available item in the 23-model armory was exercised"),available,23);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FExploreArmoryTest,"Mapwar.Gameplay.ExploreArmory",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FExploreArmoryTest::RunTest(const FString&) {
    using namespace district;
    Round game;
    game.nav.assign(grid*grid,2);
    game.elev.assign(grid*grid,0);
    game.mode=Mode::Explore;
    for (int slot=0;slot<int(weapons.size());++slot) {
        game.start(0,0);
        const auto weapon=static_cast<Weapon>(slot);
        game.equip(weapon);
        game.pitch=-1.f;
        for (int frame=0;frame<150 && !game.shots;++frame) {
            game.update(1.f/60,0,0,false);
            game.shoot();
        }
        TestTrue(TEXT("Each explore weapon fires through the normal solo trigger"),game.shots==1 && !game.trails.empty());
        if (isLauncher(weapon)) {
            TestEqual(TEXT("Explore launcher creates an active projectile"),int(game.projectiles.size()),1);
            for (int frame=0;frame<150 && game.blasts.empty();++frame) game.update(1.f/60,0,0,false);
            TestTrue(TEXT("Solo simulation resolves the shot and displays its blast"),game.projectiles.empty() && !game.blasts.empty());
        }
        TestTrue(TEXT("Trying weapons keeps the walk free of damage, opponents and match scoring"),
            game.soloBotCount()==0 && game.health==maxHealth && !game.respawns && !game.hits && !game.score &&
            game.seconds==0 && game.screen==Screen::Play);
    }
    return true;
}

namespace {
class FCaptureArmory final : public IAutomationLatentCommand {
    AMapwarController& pc;
    bool& chase;
    FAutomationTestBase& test;
    district::Round saved;
    bool oldChase;
    int shot=0;
    bool swung=false;
    double ready=0;
    FString file;
    district::Point eye{};
    float yaw=0;
public:
    FCaptureArmory(AMapwarController& c,bool& view,FAutomationTestBase& t)
        :pc(c),chase(view),test(t),saved(c.Game),oldChase(view) {}
    bool Update() override {
        using namespace district;
        auto& g=pc.Game;
        if (!ready) {
            g.mode=Mode::FreeForAll;
            g.start(g.player.x,g.player.y);
            eye=g.player;
            for (int a=0;a<36;++a) {
                const float heading=a*pi/18;
                const Point dir{cosf(heading),sinf(heading),0};
                if (g.clear(eye,along(eye,dir,-5)) && g.clear(eye,along(eye,dir,15))) { yaw=heading;break; }
            }
            ready=FPlatformTime::Seconds()+.6;
        }
        const Weapon equip[]={Weapon::Grenade,Weapon::Bazooka,Weapon::Grenade,Weapon::Bazooka,Weapon::MachineGun,
                              Weapon::Spade,Weapon::Spade,Weapon::Spade,Weapon::Spade,Weapon::Spade,Weapon::Spade,Weapon::MachineGun,
                              Weapon::Bazooka,Weapon::Bazooka};
        if (shot==11) g.mode=Mode::Explore;
        g.screen=Screen::Play;g.player=eye;g.yaw=yaw;g.pitch=-.09f;
        g.weapon=equip[shot];g.protection=0;g.nextBotShot={10000,10000};
        chase=shot==0 || shot==6 || shot==8 || shot==10;
        g.projectiles.clear();g.blasts.clear();g.rocketSmoke.clear();
        if (shot==2) {
            auto dir=g.aim();
            auto pos=along(eye,dir,10);
            pos.z=g.floorZ(pos.x,pos.y)+.15f;
            g.blasts.push_back({71,g.weapon,pos,blastDuration(g.weapon)*.72f});
            auto airborne=launchToy(72,0,g.weapon,along(eye,dir,4.2f),dir);
            airborne.position.y+=.45f; airborne.position.z+=.18f;
            g.projectiles.push_back(airborne);
        }
        if (shot==3 || shot==12) {
            const Point forward{cosf(yaw),sinf(yaw),0},right{sinf(yaw),-cosf(yaw),0};
            const auto start=along(along(eye,forward,6),right,-3.f);
            auto dir=along(along({},right,.84f),forward,.5f);
            dir.z=-std::sqrt(1.f-dot(dir,dir));
            g.projectiles.push_back(launchToy(72,1,Weapon::Bazooka,start,dir));
            g.advanceProjectiles(shot==3 ? .125f : .38f,{});
            g.pitch=-.14f;
        }
        if (shot==13) {
            g.pitch=.04f;
            g.projectiles.push_back(launchToy(73,0,Weapon::Bazooka,eye,g.aim()));
            g.trails.clear();
            g.addTrail(0,eye,along(eye,g.aim(),.55f),Weapon::Bazooka,73);
            g.trails.back().audioPending=false;
            g.advanceProjectiles(.18f,{});
        }
        if (shot>=7 && g.weapon==Weapon::Spade && !swung && FPlatformTime::Seconds()>=ready) {
            ++g.shots;g.heavySwing=shot<=8;swung=true;
            // Leave a few rendered frames for the second grip to close.
            ready=FPlatformTime::Seconds()+(g.heavySwing ? .38 : .2);
        }
        if (FPlatformTime::Seconds()<ready) return false;
        const TCHAR* names[]={TEXT("Armory-Chase.png"),TEXT("Armory-FirstPerson.png"),
                             TEXT("Armory-Discharge.png"),TEXT("Armory-Rocket.png"),TEXT("Armory-MachineGun-Grip.png"),
                             TEXT("Armory-Spade-FirstPerson.png"),TEXT("Armory-Spade-Chase.png"),
                             TEXT("Armory-Spade-Swing-FirstPerson.png"),TEXT("Armory-Spade-Swing-Chase.png"),
                             TEXT("Armory-Spade-Light-FirstPerson.png"),TEXT("Armory-Spade-Light-Chase.png"),TEXT("Armory-Explore-Ammo.png"),
                             TEXT("Armory-Rocket-AfterImpact.png"),TEXT("Armory-Rocket-FromMuzzle.png")};
        if (file.IsEmpty()) {
            file=FPaths::Combine(FPaths::ScreenShotDir(),names[shot]);
            FScreenshotRequest::RequestScreenshot(file,true,false);
            return false;
        }
        if (FScreenshotRequest::IsScreenshotRequested()) return false;
        test.TestTrue(TEXT("The staged game produced a weapon review frame"),IFileManager::Get().FileSize(*file)>0);
        if (++shot==UE_ARRAY_COUNT(equip)) {g=MoveTemp(saved);chase=oldChase;return true;}
        swung=false;file.Reset();ready=FPlatformTime::Seconds()+(shot>=4 ? .9 : .3);
        return false;
    }
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapwarArmoryCapture,"Mapwar.Visual.Armory",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FMapwarArmoryCapture::RunTest(const FString&) {
    for (const auto& context:GEngine->GetWorldContexts()) {
        if (context.WorldType!=EWorldType::Game || !context.World()) continue;
        auto* pc=Cast<AMapwarController>(context.World()->GetFirstPlayerController());
        if (!pc || !pc->DistrictActor) continue;
        ADD_LATENT_AUTOMATION_COMMAND(FCaptureArmory(*pc,pc->ChaseView,*this));
        return true;
    }
    AddError(TEXT("The playable district must be loaded to photograph the equipment"));
    return false;
}
#endif
