#include "MapwarGame.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "ToyArmory.h"

namespace {
// Flat enamel facets share the colour swatches used by the other toy props.
struct ToyPropMesh {
    toyarmory::Part part;
    void face(FVector a,FVector b,FVector c,int paint) {
        const auto normal=FVector::CrossProduct(c-a,b-a).GetSafeNormal();
        for (const auto& v:{a,b,c}) {
            part.indices.Add(part.positions.Add(v));
            part.normals.Add(normal);
            part.uv.Emplace(((paint%8)*64+32)/512.,((paint/8)*48+24)/512.);
        }
    }
    void prism(const TArray<FVector2D>& rim,double bottom,double top,int paint) {
        const auto p=[&](int i,double z) { return FVector(rim[i].X,rim[i].Y,z); };
        for (int i=0;i<rim.Num();++i) {
            const int j=(i+1)%rim.Num();
            face(p(i,bottom),p(i,top),p(j,top),paint);
            face(p(i,bottom),p(j,top),p(j,bottom),paint);
            if (i>0 && i+1<rim.Num()) {
                face(p(0,top),p(j,top),p(i,top),paint);
                face(p(0,bottom),p(i,bottom),p(j,bottom),paint);
            }
        }
    }
    void drum(double x,double radius,double lo,double hi,int sides,int paint) {
        TArray<FVector2D> rim;
        for (int i=0;i<sides;++i) {
            const double a=2*PI*i/sides;
            rim.Emplace(x+radius*cos(a),radius*sin(a));
        }
        prism(rim,lo,hi,paint);
    }
    void battery(bool dock,int team) {
        const int enamel=team==0 ? 4 : 10;
        if (dock) {
            drum(0,91,0,6,32,0);
            drum(0,87,6,13,32,enamel);
            drum(0,69,13,14,32,1);
            drum(0,48,14,15,32,11);
            return;
        }
        const TArray<FVector2D> shell{{-25,-16},{25,-16},{29,-12},{29,12},{25,16},{-25,16},{-29,12},{-29,-12}};
        prism(shell,0,5,0);
        prism(shell,5,70,enamel);
        prism(shell,70,83,6);
        prism(shell,83,86,0);
        drum(-14,7,86,92,16,11);
        drum(14,9,86,92,6,11);
        drum(14,5,92,92.5,6,1);
        // Print the lightning flash on both broad faces of the 9V battery.
        for (int side:{-1,1}) {
            const auto p=[&](double x,double z){return FVector(side*x,side*16.2,z);};
            face(p(3,61),p(-12,35),p(3,39),5);
            face(p(-3,42),p(-5,18),p(13,44),5);
            face(p(3,39),p(-12,35),p(13,44),5);
        }
    }
    void box(double x,double y,double halfX,double halfY,double bottom,double top,int paint) {
        prism({{x-halfX,y-halfY},{x+halfX,y-halfY},{x+halfX,y+halfY},{x-halfX,y+halfY}},bottom,top,paint);
    }
    void scanner() {
        // A tilted enamel radar face, with a sweep hand and two raised returns.
        drum(0,42,0,9,32,0);
        drum(0,39,9,12,32,11);
        drum(0,34,12,14,32,1);
        prism({{-2,-2},{3,-2},{24,18},{22,21}},14,15,12);
        box(-15,-10,3,3,14,16,5);
        box(6,20,2,2,14,16,12);
        const FRotator tilt(0,0,62);
        for (auto& p:part.positions) p=tilt.RotateVector(p)+FVector(0,0,66);
        for (auto& n:part.normals) n=tilt.RotateVector(n);
        box(0,0,26,21,0,9,0);
        box(0,0,23,18,9,16,11);
        box(0,0,6,6,16,62,6);
    }
    void pickup(district::PickupKind kind) {
        const TArray<FVector2D> shell{{-27,-16},{27,-16},{31,-12},{31,12},{27,16},{-27,16},{-31,12},{-31,-12}};
        prism(shell,0,4,0);
        if (kind==district::PickupKind::Health) {
            prism(shell,4,30,9);
            prism(shell,30,34,1);
            prism(shell,34,38,9);
            // Raised white crosses on the lid and both sides of the first-aid kit.
            box(0,0,4,12,38,39,13);
            box(-8,0,4,4,38,39,13);
            box(8,0,4,4,38,39,13);
            for (int side:{-1,1}) {
                box(0,side*16,3,1,7,27,13);
                box(-6,side*16,3,1,14,20,13);
                box(6,side*16,3,1,14,20,13);
            }
        } else {
            prism(shell,4,21,1);
            prism(shell,21,25,8);
            for (int x:{-17,0,17}) {
                drum(x,6.5,25,29,12,11);
                drum(x,6,29,40,12,6);
                drum(x,4.5,40,45,12,5);
            }
        }
    }
};

UProceduralMeshComponent* spawnProp(UWorld* world,UMaterialInstanceDynamic* material,const toyarmory::Part& part) {
    auto* actor=world->SpawnActor<AActor>();
    auto* mesh=NewObject<UProceduralMeshComponent>(actor);
    actor->SetRootComponent(mesh);
    actor->AddInstanceComponent(mesh);
    mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    mesh->SetMaterial(0,material);
    mesh->RegisterComponent();
    part.apply(mesh);
    return mesh;
}
}

void AMapwarController::UpdateBatteryProps() {
    const bool scannerVisible=Game.scannerOnFloor() &&
        (Game.screen==district::Screen::Play || Game.screen==district::Screen::Pause);
    if (scannerVisible && !ScannerProp) {
        ToyPropMesh shape;
        shape.scanner();
        ScannerProp=spawnProp(GetWorld(),toyarmory::paint(this),shape.part);
    }
    if (ScannerProp) {
        ScannerProp->SetVisibility(scannerVisible);
        if (scannerVisible) {
            const auto p=Game.scannerSpot();
            ScannerProp->SetWorldLocationAndRotation(FVector(p.x,-p.y,p.z)*100.,FRotator(0,Game.elapsed*44.f,0));
        }
    }
    const bool visible=Game.mode==district::Mode::CaptureBattery &&
        (Game.screen==district::Screen::Play || Game.screen==district::Screen::Pause);
    if (visible && BatteryProps.IsEmpty()) {
        auto* material=toyarmory::paint(this);
        for (int i=0;i<4;++i) {
            ToyPropMesh shape;
            shape.battery(i<2,i%2);
            BatteryProps.Add(spawnProp(GetWorld(),material,shape.part));
        }
    }
    for (int i=0;i<BatteryProps.Num();++i) {
        auto* mesh=BatteryProps[i].Get();
        const int team=i%2;
        auto p=Game.batteryBase(team);
        const auto& cell=Game.battery.cells[team];
        bool show=visible;
        float yaw=0;
        if (visible && i>=2) {
            if (cell.place==district::BatteryPlace::Home) p.z+=.15f;
            else if (cell.place==district::BatteryPlace::Dropped) p=cell.drop;
            else {
                const int id=cell.carrier;
                const bool online=Room.Stage==ERoomStage::Playing;
                const bool local=id==(online ? Room.LocalId : 0);
                if (local) { p=Game.player; yaw=Game.yaw; show=ChaseView && !IsRifleScoped(); }
                else if (online) {
                    if (const auto* seat=Room.Seats.Find(id)) { p=seat->Position; yaw=seat->Yaw; }
                    else show=false;
                } else if (id==1) { p=Game.bots[0].player; yaw=Game.bots[0].yaw; }
                else show=false;
                p.x+=-.24f*cos(yaw)+.09f*sin(yaw);
                p.y+=-.24f*sin(yaw)-.09f*cos(yaw);
                p.z-=.67f;
            }
        }
        mesh->SetVisibility(show);
        if (show) {
            const bool carried=i>=2 && cell.place==district::BatteryPlace::Carried;
            mesh->SetWorldTransform(FTransform(FRotator(0,carried ? 90-FMath::RadiansToDegrees(yaw) : 0,0),
                FVector(p.x,-p.y,p.z)*100.,FVector(carried ? .44 : 1.)));
        }
    }
}

void AMapwarController::UpdatePickupProps() {
    const bool visible=Game.battle() && (Game.screen==district::Screen::Play || Game.screen==district::Screen::Pause);
    int healthCount=0,ammoCount=0;
    if (visible) for (const auto& [id,item]:Game.pickups) {
        const bool heal=item.kind==district::PickupKind::Health;
        auto& pool=heal ? HealthProps : AmmoProps;
        const int index=heal ? healthCount++ : ammoCount++;
        if (index==pool.Num()) {
            static const auto shapes=[] {
                std::array<ToyPropMesh,2> result;
                result[0].pickup(district::PickupKind::Health);
                result[1].pickup(district::PickupKind::Ammo);
                return result;
            }();
            if (!PickupPaint) PickupPaint=toyarmory::paint(this);
            pool.Add(spawnProp(GetWorld(),PickupPaint,shapes[int(item.kind)].part));
        }
        const auto p=item.position;
        pool[index]->SetWorldLocation(FVector(p.x,-p.y,p.z)*100.);
        pool[index]->SetVisibility(true);
    }
    for (int i=healthCount;i<HealthProps.Num();++i) HealthProps[i]->SetVisibility(false);
    for (int i=ammoCount;i<AmmoProps.Num();++i) AmmoProps[i]->SetVisibility(false);
}
