#include "MapwarGame.h"
#include "GameHudVisual.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "TextureResource.h"

namespace {
// Theme 02: Pop Street Lime Reticle (#C8FF00) + Deep Ink Outline (#14121F) + Hot Pink Center Dot (#FF2E93)
const FLinearColor Shadow(FColor(20,18,31,210));
const FLinearColor Etching(FColor(200,255,0,225));
const FLinearColor Paper(FColor(200,255,0,255));
const FLinearColor PopDot(FColor(255,46,147,255));

FVector2D direction(float degrees) {
    float s,c;
    FMath::SinCos(&s,&c,FMath::DegreesToRadians(degrees));
    return {c,s};
}

// Dimensions are in pixels in a 1080-high reference frame.
struct Sight {
    FVector2D center;
    float scale;
    TArray<FCanvasUVTri> triangles;

    void triangle(FVector2D a,FVector2D b,FVector2D c,FLinearColor ca,FLinearColor cb,FLinearColor cc) {
        auto& t=triangles.AddDefaulted_GetRef();
        t.V0_Pos=center+a*scale; t.V1_Pos=center+b*scale; t.V2_Pos=center+c*scale;
        t.V0_Color=ca; t.V1_Color=cb; t.V2_Color=cc;
    }
    void fill(FVector2D a,FVector2D b,FVector2D c,FLinearColor color) {
        triangle(a,b,c,color,color,color);
    }
    void arc(FVector2D origin,float radius,float width,float start,float sweep,FLinearColor color) {
        if (sweep<=0) return;
        const int steps=FMath::Max(1,FMath::CeilToInt(sweep/9.f));
        // Feather both edges by about one physical pixel, including at windowed resolutions.
        const float feather=FMath::Min(width*.5f,.75f/scale);
        const float inner=radius-width*.5f,outer=radius+width*.5f;
        const float radii[]={inner-feather,inner+feather,outer-feather,outer+feather};
        FLinearColor clear=color;clear.A=0;
        const FLinearColor colors[]={clear,color,color,clear};
        FVector2D prev=direction(start);
        for (int i=1;i<=steps;++i) {
            const FVector2D next=direction(start+sweep*i/steps);
            for (int j=0;j<3;++j) {
                const auto a=origin+prev*radii[j], b=origin+next*radii[j];
                const auto c=origin+next*radii[j+1], d=origin+prev*radii[j+1];
                triangle(a,b,c,colors[j],colors[j],colors[j+1]);
                triangle(a,c,d,colors[j],colors[j+1],colors[j+1]);
            }
            prev=next;
        }
    }
    void engraved(FVector2D origin,float radius,float width,float start,float sweep) {
        arc(origin,radius,width+2.4f,start,sweep,FLinearColor(FColor(20,18,31,200)));
        arc(origin,radius,width,start,sweep,Etching);
    }
    void dot() {
        for (int a=0;a<360;a+=30) {
            const auto p=direction(a),q=direction(a+30);
            fill({},p*3.4f,q*3.4f,Shadow);
            fill({},p*2.1f,q*2.1f,PopDot);
        }
    }
    void pointer(float angle,float tip,float length,float halfWidth,FLinearColor color) {
        const auto axis=direction(angle),side=FVector2D(-axis.Y,axis.X)*halfWidth;
        const auto base=axis*(tip-length);
        fill(axis*tip,base+side,base-side,color);
    }
    void bloodSpatter(FVector2D half,float angle,bool radial,int seed,float age) {
        FRandomStream rng(seed);
        const float fade=1.f-FMath::SmoothStep(.32f,1.f,age);
        const FLinearColor blood(.58f,.009f,.022f,.93f*fade),rim(.20f,.002f,.008f,.80f*fade);
        for (int cluster=0;cluster<3;++cluster) {
            const auto ray=direction(angle+(radial ? 120.f : 29.f)*(cluster-1)+rng.FRandRange(-6.f,6.f));
            const FVector2D side(-ray.Y,ray.X);
            const double edge=FMath::Min(half.X/FMath::Max(.001,FMath::Abs(ray.X)),half.Y/FMath::Max(.001,FMath::Abs(ray.Y)));
            // Leave space for the health bar, loadout and minimap along the bottom edge.
            const auto origin=ray*(edge*rng.FRandRange(.67f,.80f));
            for (int i=0;i<9;++i) {
                const auto p=origin+side*rng.FRandRange(-86.f,86.f)-ray*rng.FRandRange(0.f,80.f)
                    +FVector2D(0,age*age*13.f);
                const float radius=i==0 ? rng.FRandRange(24.f,33.f) : rng.FRandRange(4.f,12.f);
                FVector2D ring[12];
                for (int k=0;k<12;++k) {
                    const auto axis=direction(30.f*k);
                    const double length=radius*rng.FRandRange(.74f,1.24f);
                    ring[k]=p+(side*(axis.X*.82)+ray*(axis.Y*1.4))*length;
                }
                for (int k=0;k<12;++k) triangle(p,ring[k],ring[(k+1)%12],blood,rim,rim);
                if (i%3==0) triangle(ring[2],ring[4],p+ray*(radius*2.8),rim,rim,blood);
            }
        }
    }
};
}

void AMapwarHUD::DrawKillHeadshotMark(float x,float y) {
    const float scale=FMath::Min(Canvas->ClipX/1280.f,Canvas->ClipY/720.f);
    if (scale<=0) return;
    const FVector2D center(Canvas->ClipX*.5f+(x-640.f)*scale,Canvas->ClipY*.5f+(y-360.f)*scale);
    Sight mark{center,scale,{}};
    mark.arc({},7.f,3.f,0,360,FLinearColor(FColor(20,18,31,255)));
    mark.arc({},4.0f,2.0f,0,360,FLinearColor(FColor(200,255,0,255)));
    mark.dot();
    FCanvasTriangleItem item(mark.triangles,Canvas->DefaultTexture->GetResource());
    item.BlendMode=SE_BLEND_Translucent;
    Canvas->DrawItem(item);
}

void AMapwarHUD::DrawWeaponReticle(const district::Round& g) {
    using district::Weapon;
    const float scale=FMath::Min(Canvas->ClipX,Canvas->ClipY)/1080.f;
    if (scale<=0) return;
    const float elapsed=g.elapsed-ReticleTime;
    const bool reset=ReticleLife!=g.respawns || ReticleWeapon!=g.weapon || elapsed<0 || elapsed>.5f;
    const float dt=reset ? 0.f : elapsed;
    if (reset) ReticleSpeed=Spread=GatlingHeat=GatlingAngle=0;
    const FVector2D position(g.player.x,g.player.y);
    if (dt>0) {
        // Local movement arrives every frame; a room seat moves in snapshot increments.
        const float speed=FVector2D::Distance(position,ReticlePosition)/dt;
        ReticleSpeed=FMath::Lerp(ReticleSpeed,speed,1.f-FMath::Exp(-10.f*dt));
    }
    ReticleWeapon=g.weapon; ReticleLife=g.respawns; ReticleTime=g.elapsed; ReticlePosition=position;
    const bool firing=g.drawRemaining<=0 && g.flash>0;
    const float movement=g.airborne ? 1.f : .55f*FMath::Clamp(ReticleSpeed/5.f,0.f,1.f);
    const auto& machineGun=g.weaponBehavior(district::Weapon::MachineGun);
    const float recoil=g.weapon==district::Weapon::MachineGun
        ? float(FMath::Max(0,g.accuracy.burstShots-machineGun.firstSpreadShot+1)) /
          FMath::Max(1,machineGun.burstLimit-machineGun.firstSpreadShot+1) : float(firing);
    const float target=FMath::Max(movement,recoil);
    Spread=FMath::FInterpConstantTo(Spread,target,dt,target>Spread ? 7.f : 3.f);

    Sight sight{{Canvas->ClipX*.5f,Canvas->ClipY*.5f},scale,{}};
    switch (g.weapon) {
    case Weapon::Spade:
    case Weapon::Rifle:
        break;
    case Weapon::MachineGun:
        for (int i=0;i<4;++i) {
            const float a=90.f*i;
            const float tip=18+10*Spread;
            sight.engraved({},10+5*Spread,2,a-31,62);
            sight.pointer(a+45,tip,6.8f,4.f,Shadow);
            sight.pointer(a+45,tip-1.7f,4.f,2.5f,Paper);
        }
        sight.dot();
        break;
    case Weapon::Shotgun:
        for (int i=0;i<4;++i) {
            const float a=90.f*i;
            const FVector2D offset=direction(a+45)*(29.f+8.f*Spread);
            sight.engraved(offset,21.f,3.3f,a+4,82);
        }
        break;
    case Weapon::Gatling:
        if (g.spinning || g.gatling.warmRemaining>0) GatlingAngle=FMath::Fmod(GatlingAngle+dt*330.f,360.f);
        GatlingHeat=g.gatling.heat/g.weaponBehavior(district::Weapon::Gatling).heat.limit;
        for (int i=0;i<2;++i)
            sight.engraved({},39.f,5.4f,GatlingAngle+i*180-28,56);
        sight.arc({},34.5f,4.5f,0,GatlingHeat*360,FLinearColor(.90f,.045f,.026f,.76f));
        sight.dot();
        break;
    case Weapon::Bazooka:
        for (int i=0;i<2;++i) {
            sight.engraved({},27.5f,3.6f,180.f*i-36,32);
            sight.engraved({},27.5f,3.6f,180.f*i+4,32);
        }
        sight.dot();
        break;
    case Weapon::Grenade: {
        sight.engraved({},31.f,3.5f,0,360);
        // The short, bevel-ended bar sits just above the center of the circle.
        auto bar=[&](float halfWidth,float halfHeight,FLinearColor color) {
            const float y=-5;
            const FVector2D a(-halfWidth+2,y-halfHeight),b(halfWidth-2,y-halfHeight);
            const FVector2D c(halfWidth-2,y+halfHeight),d(-halfWidth+2,y+halfHeight);
            sight.fill(a,b,c,color); sight.fill(a,c,d,color);
            sight.fill(a,d,{-halfWidth,y},color); sight.fill(b,{halfWidth,y},c,color);
        };
        bar(20,2.8f,Shadow);bar(19,1.65f,Paper);
        break;
    }
    }
    // The open lower arc fills towards the next usable shot, clear of the hit marker.
    const auto status=gamehud::shotStatus(g);
    using Phase=gamehud::ShotPhase;
    const bool cycling=status.phase==Phase::Cycling && g.weaponStats().interval>=.25f;
    if (cycling || status.phase==Phase::Reloading || status.phase==Phase::Drawing ||
        status.phase==Phase::Spooling || status.phase==Phase::Cooling) {
        float fraction=status.progress;
        if (g.weapon==Weapon::Rifle && (cycling || status.phase==Phase::Reloading))
            fraction=std::clamp(1.f-g.timeToNextShot()/std::max(g.weaponStats().interval,g.ammoSpec(g.weapon).reloadSeconds),0.f,1.f);
        const FLinearColor fill=status.phase==Phase::Cooling ? FLinearColor(FColor(255,134,68)) : FLinearColor(FColor(128,240,206));
        sight.arc({},62,7,53,74,Shadow);
        sight.arc({},62,4.5f,53,74,Etching);
        sight.arc({},62,4.5f,53,74.f*fraction,fill);
    }
    if (!sight.triangles.IsEmpty()) {
        FCanvasTriangleItem item(sight.triangles,Canvas->DefaultTexture->GetResource());
        item.BlendMode=SE_BLEND_Translucent;
        Canvas->DrawItem(item);
    }
}

void AMapwarHUD::DrawDamageFeedback(const district::Round& game,int localId,float viewYaw,bool scoped) {
    const district::DamageImpact* received=nullptr;
    const district::DamageImpact* dealt=nullptr;
    for (const auto& hit:game.impacts) {
        if (hit.victim==localId) received=&hit;
        else if (hit.attacker==localId) dealt=&hit;
    }
    if (!received && !dealt) return;
    const float scale=FMath::Min(Canvas->ClipX,Canvas->ClipY)/1080.f;
    if (scale<=0) return;
    const FVector2D center(Canvas->ClipX*.5f,Canvas->ClipY*.5f);
    Sight sight{center,scale,{}};
    if (received) {
        const bool radial=received->bearing==district::DamageImpact::allDirections;
        const float angle=FMath::RadiansToDegrees(viewYaw-received->bearing)-90.f;
        const auto source=direction(angle);
        const float fade=FMath::Clamp(received->remaining/(district::DamageImpact::duration*.78f),0.f,1.f);
        const auto half=center/scale;
        sight.bloodSpatter(half,angle,radial,received->serial,1.f-received->remaining/district::DamageImpact::duration);
        // Sample all four edges, tapering the warm rim towards the centre and away from the hit.
        const FVector2D corners[]={{-half.X,-half.Y},{half.X,-half.Y},{half.X,half.Y},{-half.X,half.Y}};
        auto edgeColor=[&](FVector2D p) {
            const float weight=FMath::Max(0.f,float(FVector2D::DotProduct(p.GetSafeNormal(),source)));
            return FLinearColor(.95f,.055f,.018f,fade*(radial ? .62f : .10f+.72f*weight*weight*weight));
        };
        const FLinearColor clear(.8f,.018f,.008f,0);
        for (int side=0;side<4;++side) {
            const auto start=corners[side],end=corners[(side+1)%4];
            for (int i=0;i<12;++i) {
                const auto a=FMath::Lerp(start,end,i/12.),b=FMath::Lerp(start,end,(i+1)/12.);
                const auto ca=edgeColor(a),cb=edgeColor(b);
                sight.triangle(a,b,b*.84,ca,cb,clear);
                sight.triangle(a,b*.84,a*.84,ca,clear,clear);
            }
        }
        if (!radial) {
            sight.arc({},112,9,angle-17,34,FLinearColor(.19f,.018f,.012f,fade*.75f));
            sight.arc({},112,5,angle-16,32,FLinearColor(1.f,.19f,.075f,fade));
        }
    }
    if (dealt && !game.waitingToRespawn() && game.screen==district::Screen::Play) {
        const float age=1.f-dealt->remaining/district::DamageImpact::duration;
        const float fade=FMath::Clamp((1.f-age)*2.4f,0.f,1.f);
        const float radius=38.f+27.f*FMath::Square(1.f-FMath::Min(age*3.f,1.f));
        for (int i=0;i<4;++i) {
            const float angle=i*90.f+(scoped ? 45.f : 0.f);
            sight.pointer(angle,radius+2,17,8,FLinearColor(.01f,.105f,.045f,.95f*fade));
            const auto color=dealt->headshot ? FLinearColor(1.f,.62f,.06f,fade) : FLinearColor(.14f,1.f,.26f,fade);
            if (dealt->headshot) sight.pointer(angle,radius+10,9,4,color);
            sight.pointer(angle,radius,13,5.8f,color);
            sight.pointer(angle,radius-4,6,2.6f,FLinearColor(.87f,1.f,.79f,fade));
        }
    }
    if (sight.triangles.IsEmpty()) return;
    FCanvasTriangleItem item(sight.triangles,Canvas->DefaultTexture->GetResource());
    item.BlendMode=SE_BLEND_Translucent;
    Canvas->DrawItem(item);
}
