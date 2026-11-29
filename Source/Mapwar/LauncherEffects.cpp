#include "LauncherEffects.h"
#include "District.h"
#include "ProceduralMeshComponent.h"

namespace launchervfx {
namespace {
FVector world(district::Point p) { return FVector(p.x,-p.y,p.z)*100.; }
struct Layer {
    TArray<FVector> p,n;
    TArray<FLinearColor> colors;
    TArray<FVector2D> uv;
    void triangle(FVector a,FVector b,FVector c,FLinearColor tint,int paint=0) {
        const FVector normal=FVector::CrossProduct(c-a,b-a).GetSafeNormal();
        for (FVector v:{a,b,c}) {
            p.Add(v); n.Add(normal); colors.Add(tint);
            uv.Emplace(((paint%8)*64+32)/512.,((paint/8)*48+24)/512.);
        }
    }
    void sprite(FVector center,FVector right,FVector up,FVector normal,FLinearColor tint) {
        for (FVector2D corner:{FVector2D(-1,-1),FVector2D(1,-1),FVector2D(1,1),
                               FVector2D(-1,-1),FVector2D(1,1),FVector2D(-1,1)}) {
            p.Add(center+right*corner.X+up*corner.Y);
            n.Add(normal); colors.Add(tint);
            uv.Add((corner+FVector2D(1,1))*.5);
        }
    }
    void submit(UProceduralMeshComponent* mesh,int index) {
        auto* section=mesh->GetProcMeshSection(index);
        if (p.IsEmpty()) {
            if (section && section->ProcVertexBuffer.Num()) mesh->ClearMeshSection(index);
        } else if (section && section->ProcVertexBuffer.Num()==p.Num()) {
            mesh->UpdateMeshSection_LinearColor(index,p,n,uv,colors,{});
        } else {
            TArray<int32> indices;
            indices.Reserve(p.Num());
            for (int i=0;i<p.Num();++i) indices.Add(i);
            mesh->CreateMeshSection_LinearColor(index,p,indices,n,uv,colors,{},false);
        }
    }
};
struct Painter {
    FVector eye;
    Layer solid,light,smoke;
    void exhaust(const district::RocketSmokePuff& puff) {
        const double t=puff.age/district::RocketSmokePuff::duration;
        const double angle=puff.sample*2.39996;
        const FVector axis=world(puff.direction).GetSafeNormal();
        const FVector drift(cos(angle),sin(angle),.65+.35*sin(angle*2.1));
        const auto position=district::rocketVisualPoint(puff.position,puff.muzzleOffset,puff.sample*puff.spacing);
        const FVector center=world(position)-axis*16.+drift*(2.+16.*t)+FVector::UpVector*(19.*t*t);
        const FVector view=eye-center;
        const double distance=view.Size();
        if (distance<75.) return;
        const FVector normal=view/distance;
        const FVector right=FVector::CrossProduct(FVector::UpVector,normal).GetSafeNormal(.001,FVector::RightVector);
        const FVector up=FVector::CrossProduct(normal,right);
        const double radius=(23.+26.*t)*(.98+.17*sin(angle*1.7));
        const double heat=FMath::Max(0.,1.-puff.age/.16);
        const double life=1.-t;
        // Looking down the barrel stacks dozens of puffs on the reticle.
        const double alignment=FMath::Abs(FVector::DotProduct(axis,normal));
        const double density=(1.-.77*pow(alignment,10.))*FMath::Clamp((distance-75.)/85.,0.,1.);
        const double ash=.23+.05*cos(angle);
        const FLinearColor tint(ash+(.99-ash)*heat,ash+.095*heat,ash+.02-.23*heat,.94*life*(1.-.45*t)*density);
        smoke.sprite(center,(right*cos(angle)+up*sin(angle))*radius,
                     (up*cos(angle)-right*sin(angle))*(radius*.87),normal,tint);
    }
    void beam(FVector a,FVector b,double w,FLinearColor color,double endWidth=.3) {
        auto side=FVector::CrossProduct(b-a,eye-(a+b)*.5).GetSafeNormal(.0001,FVector::RightVector)*w;
        const auto end=side*endWidth;
        light.triangle(a-side,b-end,b+end,color);
        light.triangle(a-side,b+end,a+side,color);
    }
    void ring(FVector center,double r,double width,FLinearColor color) {
        FVector last=center+FVector(r,0,0);
        for (int k=1;k<=32;++k) {
            const double a=k*(2*PI/32);
            auto next=center+FVector(r*cos(a),r*sin(a),0);
            beam(last,next,width,color,1.);
            last=next;
        }
    }
    void flight(const district::ToyProjectile& shot) {
        const bool arc=shot.weapon==district::Weapon::Grenade;
        FVector p=world(shot.position);
        if (!arc) p=world(district::rocketVisualPoint(shot.position,shot.muzzleOffset,
                          district::projectilePathLimit(shot.weapon,shot.variant)-shot.remaining));
        // Keep the visual capsule just above the simulation's point of street contact.
        if (arc) p.Z+=7;
        FVector axis=world(shot.velocity).GetSafeNormal(.001,FVector::ForwardVector);
        if (arc) {
            const float phase=shot.age*11.f;
            axis=FVector(cos(phase),.32,sin(phase)).GetSafeNormal();
        }
        FVector side=FVector::CrossProduct(axis,FVector::UpVector).GetSafeNormal(.001,FVector::RightVector);
        FVector up=FVector::CrossProduct(axis,side);
        const float capsule[][2]={{-10,2},{-7,6},{-2,7},{1,7.4f},{4,7},{8,5.2f},{10,1}};
        const float rocket[][2]={{-19,.7f},{-17,4},{-12,4},{-10,3.6f},{6,4.5f},{12,3.5f},{18,.2f}};
        const int capsulePaint[]={4,3,5,9,8,5};
        const int rocketPaint[]={6,1,6,7,4,5};
        const auto* rings=arc ? capsule : rocket;
        for (int k=0;k<6;++k) for (int i=0;i<12;++i) {
            auto vertex=[&](int row,int j) {
                const double angle=j*PI/6;
                return p+axis*rings[row][0]+(side*cos(angle)+up*sin(angle))*rings[row][1];
            };
            const auto a=vertex(k,i),b=vertex(k+1,i),c=vertex(k+1,i+1),d=vertex(k,i+1);
            const int paint=arc ? capsulePaint[k] : rocketPaint[k];
            solid.triangle(a,b,c,FLinearColor::White,paint);
            solid.triangle(a,c,d,FLinearColor::White,paint);
        }
        if (arc) {
            const double flash=shot.fuse<.45f ? .9 : .35;
            beam(p-axis*2-up*7,p-axis*2+up*7,2,FLinearColor(.15f,.9f,1.f,flash));
        } else {
            const FVector rear=p-axis*16;
            beam(rear,rear-axis*100,5.8,FLinearColor(1,.18f,.03f,.70f),.06);
            beam(rear,rear-axis*40,3.2,FLinearColor(1,.85f,.30f,.94f),.04);
        }
    }
    void impact(const district::DamageImpact& hit) {
        const float t=1.f-hit.remaining/district::DamageImpact::duration;
        const float fade=FMath::Clamp(1.f-t/.84f,0.f,1.f);
        if (fade<=0) return;
        const auto normal=(eye-world(hit.position)).GetSafeNormal();
        const auto right=FVector::CrossProduct(normal,FVector::UpVector).GetSafeNormal(.001,FVector::RightVector);
        const auto up=FVector::CrossProduct(right,normal);
        const auto center=world(hit.position)+normal*9.;
        const double radius=34.+43.*(1.-fade*fade);
        // The shared additive material multiplies vertex colour by 9000. Leave blue headroom in sunlight.
        const FLinearColor blue(0,.012f,.23f,.91f*fade),cyan(0,.11f,.38f,.82f*fade);
        for (int i=0;i<12;++i) {
            const double a=2*PI*i/12+std::fmod(hit.serial*.37,2*PI)+.09*sin(i*5.4);
            const auto ray=right*cos(a)+up*sin(a),side=up*cos(a)-right*sin(a);
            const double length=radius*(i%2==0 ? 1. : .62)*(1.+.12*cos(i*2.7));
            const auto base=center+ray*(2.+10.*t), shoulder=base+ray*(length*.23);
            const auto wing=side*(6.5*fade+1.5), tip=base+ray*length;
            light.triangle(base-wing,base+wing,tip,blue);
            light.colors.Last().A=.15f*fade;
            light.triangle(base-wing*.52,base+wing*.52,base+ray*(length*.76),cyan);
            light.colors.Last().A=.23f*fade;
            if (t<.28f) beam(center,shoulder,1.7,FLinearColor(.20f,.60f,.83f,fade*.72f));
        }
    }
    void capture(district::Point base,int team,int score,double age) {
        const FVector dock=world(base)+FVector(0,0,21);
        for (int i=0;i<32;++i) {
            const double t=age-.045*(i%5);
            const double duration=1.05+.07*(i%6);
            if (t<0 || t>=duration) continue;
            const double angle=i*2.39996+score*.8;
            const FVector radial(cos(angle),sin(angle),0),tangent(-radial.Y,radial.X,0);
            const double lift=4.*(125.+14.*(i%6))*(t/duration)*(1.-t/duration);
            const auto p=dock+radial*(53.+t*(55.+16.*(i%4)))+FVector(0,0,lift);
            const double size=FMath::Clamp((duration-t)*5.,0.,1.);
            const double spin=i+6.*t;
            const auto width=tangent*(4.5*size);
            const auto length=(radial*cos(spin)+FVector::UpVector*sin(spin))*(9.*size);
            const int paint=i%4==0 ? 5 : i%4==1 ? 11 : team==0 ? 4 : 10;
            // Turn the foil through the air with colour on both sides.
            for (int side:{-1,1}) {
                const auto w=width*double(side);
                solid.triangle(p-w,p+length,p+w,FLinearColor::White,paint);
                solid.triangle(p-w,p+w,p-length,FLinearColor::White,paint);
            }
        }
    }
    void burst(const district::ToyBlast& blast) {
        const bool arc=blast.weapon==district::Weapon::Grenade;
        const double t=FMath::Clamp(1.-blast.remaining/district::blastDuration(blast.weapon),0.,1.);
        const double fade=1-t, radius=100*district::weaponDefinition(blast.weapon,blast.variant).stats.radius;
        const FVector center=world(blast.position)+FVector(0,0,9);
        const double wave=radius*(.07+.93*(1-fade*fade));
        const FLinearColor edge=arc ? FLinearColor(.08f,.48f,1.f,fade*.85) : FLinearColor(1,.27f,.035f,fade*.67);
        ring(center,wave,arc ? 3.2 : 5.2,edge);
        for (int i=0;i<(arc ? 11 : 17);++i) {
            const double angle=i*2.39996+blast.serial*.73;
            const FVector ray=FVector(cos(angle),sin(angle),.12+(i%5)*.17).GetSafeNormal();
            const FVector side(-sin(angle),cos(angle),0);
            if (arc) {
                FVector last=center+ray*(wave*.06);
                for (int j=1;j<=5;++j) {
                    const double flicker=sin(i*11.3+j*3.9+FMath::FloorToInt(t*13)*1.7);
                    const auto next=center+ray*(wave*j*.18)+side*(wave*.095*flicker);
                    beam(last,next,3.8,edge,1.);
                    beam(last,next,1.45,FLinearColor(.64f,.98f,1.f,fade),1.);
                    last=next;
                }
            } else {
                auto head=center+ray*(wave*(.38+.12*(i%5)))-FVector(0,0,t*t*37);
                beam(head,head-ray*(15+fade*42),2.9+i%3,FLinearColor(1,.42f+.12f*(i%3),.08f,fade));
            }
        }
        if (t<.55) {
            const double size=(arc ? 33 : 68)*(.25+sin(PI*t/.55)*.75);
            const FLinearColor core=arc ? FLinearColor(.52f,.95f,1.f,fade) : FLinearColor(1,.76f,.23f,fade);
            for (const FVector axis:{FVector::RightVector,FVector::ForwardVector,FVector::UpVector})
                beam(center-axis*size,center+axis*size,size*.18,core,.1);
        }
    }
};
}
void draw(UProceduralMeshComponent* mesh,FVector eye,const district::Round& game,int localId) {
    Painter pen{eye};
    for (int side=0;side<2;++side) if (game.captureEffect[side]>0)
        pen.capture(game.batteryBase(side),side,game.battery.captures[side],game.captureEffectDuration-game.captureEffect[side]);
    for (const auto& s:game.projectiles) pen.flight(s);
    for (const auto& puff:game.rocketSmoke) pen.exhaust(puff);
    for (const auto& b:game.blasts) pen.burst(b);
    for (const auto& hit:game.impacts) if (hit.victim!=localId) pen.impact(hit);
    pen.solid.submit(mesh,1);
    pen.light.submit(mesh,2);
    pen.smoke.submit(mesh,3);
}
}
