#include "DistrictOverlay.h"
#include "MapwarGame.h"
#include "Components/LineBatchComponent.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "ProceduralMeshComponent.h"

district::overlay::PartyMap district::overlay::partyMap(const Round& game,const FMapwarRoom& room,TFunctionRef<bool(Point,float)> onScreen) {
    PartyMap result;
    if (!teamMode(game.mode)) return result;
    const bool online=room.Stage==ERoomStage::Playing;
    result.local=online ? room.LocalId : 0;
    const auto contact=[&](int id,Point position,float crouch,int health) {
        if (id==result.local || id<0 || id>=maxPlayers || health<=0 || game.battery.teams[id]<0) return;
        if (game.battery.allies(result.local,id)) {
            if (onScreen(position,crouch)) result.allies[id]=position;
        } else if (game.scannerShowsEnemies(result.local)) result.scannedEnemies[id]=position;
    };
    if (online) {
        for (const auto& seat:room.Seats) contact(seat.Key,seat.Value.Position,seat.Value.Crouch,seat.Value.Health);
    } else {
        for (int i=0;i<game.soloBotCount();++i)
            contact(i+1,game.bots[i].player,game.bots[i].crouch,game.bots[i].health);
    }
    return result;
}

district::overlay::PartyMap district::overlay::partyMap(const Round& game,const FMapwarRoom& room,UCanvas* canvas) {
    return partyMap(game,room,[canvas](Point eye,float crouch) {
        if (!canvas) return false;
        const auto inView=[&](Point p) {
            const auto pixel=canvas->Project(FVector(p.x,-p.y,p.z)*100.);
            return pixel.Z>0 && pixel.X>=0 && pixel.X<canvas->ClipX && pixel.Y>=0 && pixel.Y<canvas->ClipY;
        };
        // The ally nameplate requires both its eye and its overhead anchor inside the view.
        return inView(eye) && inView({eye.x,eye.y,eye.z-eyeHeight(crouch)+bodyHeight(crouch)});
    });
}

namespace {
const FLinearColor Solid(1.f,.30f,.045f), Floor(.14f,.65f,.72f), BodyColor(.29f,1.f,.18f), Limit(.12f,.40f,1.f);
FVector ToWorld(district::Point P) { return FVector(P.x,-P.y,P.z)*100.; }

// Clip long triangles to the inspected area, retaining their original edges.
bool ClipSegment(FVector& A,FVector& B,const FBox& Bounds) {
    const FVector Delta=B-A;
    double First=0,Last=1;
    for (int Axis=0;Axis<3;++Axis) {
        if (FMath::Abs(Delta[Axis])<1.e-8) {
            if (A[Axis]<Bounds.Min[Axis] || A[Axis]>Bounds.Max[Axis]) return false;
        } else {
            const double T0=(Bounds.Min[Axis]-A[Axis])/Delta[Axis],T1=(Bounds.Max[Axis]-A[Axis])/Delta[Axis];
            First=FMath::Max(First,FMath::Min(T0,T1));
            Last=FMath::Min(Last,FMath::Max(T0,T1));
            if (First>=Last) return false;
        }
    }
    B=A+Last*Delta;
    A+=First*Delta;
    return true;
}
}

void AMapwarController::DrawCollisionView(bool ShowBody) {
    using namespace district;
    const int width=Game.gridWidth;
    const float radius=Game.worldExtent();
    const auto P=Game.player;
    const float Feet=P.z-eyeHeight(Game.crouch);
    const float Height=bodyHeight(Game.crouch);
    const FVector Base=ToWorld({P.x,P.y,Feet});
    const FBox Nearby(Base-FVector(1200,1200,120),Base+FVector(1200,1200,500));
    const FBox Ground(Base-FVector(380,380,120),Base+FVector(380,380,120));
    TArray<FBatchedLine> Surface,Front;
    auto Edge=[&](FVector A,FVector B,const FBox& Box,const FLinearColor& Color,bool Highlight,float Width) {
        if (!ClipSegment(A,B,Box)) return;
        (Highlight ? Front : Surface).Emplace(A,B,Color,0.f,Width,Highlight ? SDPG_Foreground : SDPG_World);
    };
    if (Game.collision.active()) {
        Game.collision.nearby(P.x,P.y,12.f,[&](const auto& Face) {
            const FVector Corners[]={ToWorld(Face.a),ToWorld(Face.b),ToWorld(Face.c)};
            const double Waist=Base.Z+Height*50.;
            // The bright line is the real surface at the player's current waist level.
            FVector Cross[2];
            int Count=0;
            for (int I=0;I<3;++I) {
                const auto& A=Corners[I];
                const auto& B=Corners[(I+1)%3];
                Edge(A,B,Nearby,Solid,false,0.f);
                if ((A.Z<Waist)!=(B.Z<Waist))
                    Cross[Count++]=A+(B-A)*((Waist-A.Z)/(B.Z-A.Z));
            }
            if (Count==2) Edge(Cross[0],Cross[1],Nearby,Solid,true,1.6f);
        },Game.indoorAccess());
    }
    if (!Game.floor.faces.empty()) {
        const auto& Geometry=Game.floor;
        TSet<uint32> Seen;
        for (int Y=Geometry.bin(P.y-3.8f);Y<=Geometry.bin(P.y+3.8f);++Y) {
            for (int X=Geometry.bin(P.x-3.8f);X<=Geometry.bin(P.x+3.8f);++X) {
                for (const auto Id : Geometry.bins[Y*Geometry.across+X]) {
                    bool AlreadySeen;
                    Seen.Add(Id,&AlreadySeen);
                    if (AlreadySeen) continue;
                    const auto& F=Geometry.faces[Id];
                    const FVector A=ToWorld(F.a),B=ToWorld(F.b),C=ToWorld(F.c);
                    Edge(A,B,Ground,Floor,true,0.f);
                    Edge(B,C,Ground,Floor,true,0.f);
                    Edge(C,A,Ground,Floor,true,0.f);
                }
            }
        }
    } else if (Game.elev.size()==width*width) {
        // The legacy surface is bilinear between the height samples at cell centres.
        const auto First=[radius](float Position) { return FMath::FloorToInt((Position+radius-1.f)/2.f)-2; };
        const auto Axis=[radius](int Node) { return FMath::Clamp(2.f*Node-radius+1.f,-radius,radius); };
        const auto Sample=[&](int X,int Y) {
            const float East=Axis(X),North=Axis(Y);
            return ToWorld({East,North,Game.floorZ(East,North)});
        };
        const int X0=First(P.x),Y0=First(P.y);
        for (int Y=FMath::Max(-1,Y0);Y<=FMath::Min(width,Y0+5);++Y) {
            for (int X=FMath::Max(-1,X0);X<=FMath::Min(width,X0+5);++X) {
                const FVector A=Sample(X,Y);
                if (X<width) Edge(A,Sample(X+1,Y),Ground,Floor,true,0.f);
                if (Y<width) Edge(A,Sample(X,Y+1),Ground,Floor,true,0.f);
            }
        }
    }
    const auto Blocked=[&](int X,int Y) {
        if (X<0 || Y<0 || X>=width || Y>=width) return true;
        const int I=Y*width+X;
        if (!Game.collision.active()) return !Game.nav[I];
        return !Game.collision.blocked.empty() && Game.collision.blocked[I]!=0;
    };
    const int Col=int(std::floor((P.x+radius)/2.f)),Row=int(std::floor((radius-P.y)/2.f));
    for (int Y=FMath::Max(0,Row-6);Y<=FMath::Min(width-1,Row+6);++Y) {
        for (int X=FMath::Max(0,Col-6);X<=FMath::Min(width-1,Col+6);++X) {
            if (Blocked(X,Y)) continue;
            const float L=2.f*X-radius,T=radius-2.f*Y;
            auto Boundary=[&](float X0,float Y0,float X1,float Y1) {
                const FVector A=ToWorld({X0,Y0,Game.floorZ(X0,Y0)}),B=ToWorld({X1,Y1,Game.floorZ(X1,Y1)});
                const FVector Up(0,0,80);
                Edge(A,B,Nearby,Limit,true,1.5f);
                Edge(A,A+Up,Nearby,Limit,true,1.f);
                Edge(A+Up,B+Up,Nearby,Limit,true,1.5f);
                Edge(B,B+Up,Nearby,Limit,true,1.f);
            };
            if (Blocked(X-1,Y)) Boundary(L,T,L,T-2);
            if (Blocked(X+1,Y)) Boundary(L+2,T,L+2,T-2);
            if (Blocked(X,Y-1)) Boundary(L,T,L+2,T);
            if (Blocked(X,Y+1)) Boundary(L,T-2,L+2,T-2);
        }
    }
    if (ShowBody) {
        const FVector Up(0,0,Height*100.);
        FVector Last=Base+FVector(hitRadius*100.,0,0);
        for (int I=1;I<=24;++I) {
            const double Angle=2.*UE_PI*I/24.;
            const FVector Next=Base+FVector(std::cos(Angle),std::sin(Angle),0)*double(hitRadius*100.f);
            Edge(Last,Next,Nearby,BodyColor,true,1.6f);
            Edge(Last+Up,Next+Up,Nearby,BodyColor,true,1.6f);
            if (I%3==0) Edge(Next,Next+Up,Nearby,BodyColor,true,1.3f);
            Last=Next;
        }
    }
    if (auto* WorldLines=GetWorld()->GetLineBatcher(UWorld::ELineBatcherType::World)) WorldLines->DrawLines(Surface);
    if (auto* Foreground=GetWorld()->GetLineBatcher(UWorld::ELineBatcherType::Foreground)) Foreground->DrawLines(Front);
}

void AMapwarHUD::DrawCollisionLegend(const AMapwarController& PC,const menu::Canvas& UI,float S,float X,float Y) {
    const float top=PC.Game.mode==district::Mode::CaptureBattery ? 178.f : 86.f;
    UI.panelBox({36,top,266,108},menu::SurfaceKind::HudGlass,menu::Ink::Background,13.f);
    char Title[96];
    std::snprintf(Title,sizeof(Title),"当たり判定　%s で閉じる",PC.Bindings.Label(EPlayAction::CollisionView));
    UI.symbol({46,top+8,20,20},menu::Glyph::View,menu::Ink::Pink);
    UI.text(74,top+8,16,Title,menu::Ink::Background);
    auto Key=[&](float L,float T,const FLinearColor& Color,const char* Label,menu::Glyph glyph) {
        DrawRect(Color,X+L*S,Y+(T+21)*S,19*S,3*S);
        UI.symbol({L,T,19,19},glyph,menu::Ink::Background);
        UI.text(L+25,T,14,Label,menu::Ink::Background);
    };
    Key(48,top+36,Solid,"建物・樹木など",menu::Glyph::Building);
    Key(184,top+36,BodyColor,"身体",menu::Glyph::Person);
    Key(48,top+68,Floor,"路面",menu::Glyph::Road);
    Key(146,top+68,Limit,PC.Game.collision.active() ? "水域・外周" : "通行不可",menu::Glyph::Close);
}

void AMapwarController::UpdateBoundary() {
    if (!BoundaryMesh) return;
    const bool InDistrict = Game.screen == district::Screen::Play || Game.screen == district::Screen::Pause;
    if (!InDistrict || !district::overlay::nearEdge(Game.player,Game.worldExtent())) {
        BoundaryMesh->SetVisibility(false);
        return;
    }
    const FVector2D Position(Game.player.x,Game.player.y);
    if (BoundaryMesh->IsVisible() && LastBoundaryPosition.Equals(Position,.05)) return;
    LastBoundaryPosition = Position;

    TArray<FVector> Vertices;
    TArray<FLinearColor> Colors;
    district::overlay::boundary(Game,[&](const district::overlay::WallQuad& Quad) {
        for (const auto& V : Quad) {
            Vertices.Emplace(V.pos.x*100.,-V.pos.y*100.,V.pos.z*100.);
            Colors.Emplace(.055f,.86f,.75f,V.alpha);
        }
    });
    const auto* Section = BoundaryMesh->GetProcMeshSection(0);
    if (Section && Section->ProcVertexBuffer.Num() == Vertices.Num()) {
        BoundaryMesh->UpdateMeshSection_LinearColor(0,Vertices,{}, {},Colors,{});
    } else {
        TArray<int32> Indices;
        Indices.Reserve(Vertices.Num()/4*6);
        for (int32 I=0; I<Vertices.Num(); I+=4)
            Indices.Append({I,I+1,I+2,I,I+2,I+3});
        BoundaryMesh->CreateMeshSection_LinearColor(0,Vertices,Indices,{}, {},Colors,{},false);
    }
    BoundaryMesh->SetVisibility(true);
}
