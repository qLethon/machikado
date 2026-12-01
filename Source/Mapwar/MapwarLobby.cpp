#include "MapwarGame.h"
#include "MapwarRunner.h"
#include "DistrictOverlay.h"
#include "GameHudVisual.h"
#include "VisualUI.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "HAL/PlatformApplicationMisc.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Materials/MaterialInterface.h"

CSV_DECLARE_CATEGORY_EXTERN(MapwarRoom);

namespace {
const FLinearColor Panel(.013f,.027f,.033f,1), Accent(.30f,.84f,.66f), Muted(.56f,.68f,.66f);
const FLinearColor Colors[] = {{.98f,.52f,.20f},{.25f,.78f,1.f},{.79f,.51f,.98f},{.58f,.91f,.38f},
    {1.f,.78f,.22f},{1.f,.45f,.61f},{.19f,.87f,.78f},{.59f,.69f,1.f},{.90f,.64f,.39f},{.86f,.88f,.90f}};
static_assert(UE_ARRAY_COUNT(Colors)==district::maxPlayers);
std::string CompactName(const char* name,int units) {
    const FString text=UTF8_TO_TCHAR(name);
    int width=0;
    for (int i=0;i<text.Len();++i) {
        const int start=i;
        const TCHAR ch=text[i];
        if (ch>=0xd800 && ch<=0xdbff && i+1<text.Len()) ++i;
        width+=ch<128 ? 1 : 2;
        if (width>units) return TCHAR_TO_UTF8(*(text.Left(start)+TEXT("…")));
    }
    return name;
}
FVector Position(district::Point V) { return FVector(V.x,-V.y,V.z)*100.; }

const char* DistrictStatus(ERoomDistrictState state) {
    switch (state) {
    case ERoomDistrictState::Ready: return "準備完了";
    case ERoomDistrictState::Mismatch: return "街が不一致";
    case ERoomDistrictState::Failed: return "読み込み失敗";
    default: return "街を準備中";
    }
}

menu::Glyph districtSymbol(ERoomDistrictState state) {
    switch (state) {
    case ERoomDistrictState::Ready: return menu::Glyph::Check;
    case ERoomDistrictState::Mismatch: return menu::Glyph::Link;
    case ERoomDistrictState::Failed: return menu::Glyph::Close;
    default: return menu::Glyph::Waiting;
    }
}
}

void gamehud::drawTeamRoster(const FMapwarRoom& room,const menu::Canvas& ui) {
    using menu::Ink; using menu::Glyph;
    const auto match=room.LobbyTeams();
    const bool seated=room.HasDistrictSeat(room.LocalId);
    const auto choice=seated ? room.TeamChoice(room.LocalId) : ERoomTeam::Auto;
    for (int side=0;side<2;++side) {
        const bool red=side==0;
        const auto r=red ? menu::redRoster : menu::blueRoster;
        const Ink color=teamInk(side);
        const int count=int(std::count(match.teams.begin(),match.teams.end(),side));
        const bool selected=choice==(red ? ERoomTeam::Red : ERoomTeam::Blue);
        const bool hover=r.contains(ui.mouseX,ui.mouseY);
        ui.box(r,hover ? color : Ink::Grid);
        ui.box({r.x+2,r.y+2,r.w-4,r.h-4},Ink::Panel);
        ui.box({r.x,r.y,r.w,48},color);
        ui.symbol({r.x+10,r.y+6,36,36},teamEmblem(side),Ink::Background);
        ui.symbol({r.x+52,r.y+10,28,28},Glyph::House,Ink::Background);
        ui.text(r.x+90,r.y+11,20,red ? "赤チーム" : "青チーム",Ink::Background);
        char total[24];
        std::snprintf(total,sizeof(total),"%d 人",count);
        ui.symbol({r.x+218,r.y+12,25,25},Glyph::People,Ink::Background);
        ui.text(r.x+252,r.y+12,18,total,Ink::Background);
        ui.symbol({r.x+r.w-136,r.y+9,29,29},selected ? Glyph::Check : Glyph::Join,Ink::Background);
        ui.box({r.x+r.w-89,r.y+10,74,28},Ink::Background);
        ui.text(r.x+r.w-79,r.y+12,16,red ? "左 / 2" : "右 / 3",Ink::Paper);

        const bool vacancy=room.DistrictSeatCount()<district::maxPlayers;
        const bool split=count+int(vacancy)>4;
        const float cardWidth=split ? 260.f : r.w-24.f;
        const float height=split ? 41.f : 48.f;
        const auto card=[&](int index) {
            return menu::Rect{r.x+12+(split ? index%2:0)*(cardWidth+7),r.y+53+(split ? index/2:index)*(height+3),cardWidth,height};
        };
        int row=0;
        for (int id=0;id<district::maxPlayers;++id) if (match.teams[id]==side) {
            const auto place=card(row++);
            const bool local=id==room.LocalId;
            ui.box(place,Ink::Background);
            ui.characterArt({place.x+3,place.y+2,height-4,height-4},room.CharacterFor(id));
            if (local) {
                ui.box({place.x,place.y,3,height},color);
                ui.symbol({place.x+height+2,place.y+4,15,15},Glyph::Pointer,color);
            }
            const float nameX=place.x+height+4+(local?17:0);
            ui.text(nameX,place.y+4,16,CompactName(room.PlayerName(id),split ? 14 : 25).c_str(),Ink::Paper);
            ui.text(place.x+height+4,place.y+23,12,playable::characters[room.CharacterFor(id)].name,Ink::Muted);
            const auto state=room.DistrictState(id);
            const auto stateInk=state==ERoomDistrictState::Ready ? Ink::Mint : state==ERoomDistrictState::Loading ? Ink::Muted : Ink::Orange;
            if (room.TeamChoice(id)==ERoomTeam::Auto)
                ui.symbol({place.x+place.w-(split?55.f:150.f),place.y+10,19,19},Glyph::Balanced,Ink::Muted);
            const float sx=place.x+place.w-(split?31.f:116.f);
            ui.symbol({sx,place.y+9,23,23},districtSymbol(state),stateInk);
            if (state==ERoomDistrictState::Mismatch) ui.symbol({sx+12,place.y+18,13,13},Glyph::Close,Ink::Orange);
            if (!split) ui.text(sx+30,place.y+12,13,DistrictStatus(state),stateInk);
        }
        if (vacancy) {
            const auto place=card(row);
            ui.box(place,Ink::Grid);
            ui.box({place.x+1,place.y+1,place.w-2,place.h-2},Ink::Panel);
            ui.symbol({place.x+9,place.y+7,26,26},Glyph::Person,Ink::Muted);
            ui.symbol({place.x+34,place.y+18,13,13},Glyph::Plus,Ink::Muted);
            ui.text(place.x+60,place.y+10,14,"空席",Ink::Muted);
        }
    }
    if (!seated) return;
    const bool automatic=choice==ERoomTeam::Auto;
    ui.action(menu::autoTeam,Glyph::Balanced,"自動","1",
              automatic ? menu::Style::Primary : menu::Style::Quiet);
    if (automatic) ui.symbol({menu::autoTeam.x+139,menu::autoTeam.y+10,22,22},Glyph::Check,Ink::Background);
}

bool AMapwarController::OnlineInput(float Dt, bool Click, float X, float Y, bool SettingsInput) {
    auto Press = [&](FKey Key) { return WasInputKeyJustPressed(Key); };
    auto Button = [&](menu::Rect Bounds) { return Click && Bounds.contains(X,Y); };
    auto ExitRoom = [&]() {
        ResetRoomPin();
        Room.Leave(); Game.screen = district::Screen::Start;
    };
    if (Room.Stage == ERoomStage::Offline) {
        AudioRound = -1;
        return false;
    }
    const int OldHits = Game.hits, OldLife = Game.respawns;
    const int PreviousRound = Room.Generation();
    const auto OldStage = Room.Stage;
    const bool WasFlying = Game.flying, WasDead=Game.waitingToRespawn();
    const FVector BeforePump=Position(Game.player)-FVector(0,0,100.f*district::eyeHeight(Game.crouch));
    if (OldStage == ERoomStage::Playing) Game.ageTrails(Dt);
    Room.Pump(Game, Dt);
    if (GuestMap.opened && Room.Stage!=ERoomStage::Lobby) CloseGuestMap();
    const bool teamLobby=Room.Stage==ERoomStage::Lobby && district::teamMode(Game.mode);
    if (Room.Stage!=ERoomStage::Lobby || (teamLobby && LobbyPanel==menu::LobbyPanel::Members))
        LobbyPanel=menu::LobbyPanel::None;
    if (Room.Stage == ERoomStage::Offline) { ResetRoomPin(); return true; }
    SyncRoomDistrict();
    if (Room.Stage == ERoomStage::Playing) {
        const bool NewRound = PreviousRound != Room.Generation() || OldStage != Room.Stage;
        if (NewRound) {
            DelayedSounds.Reset();
            for (auto& pending:MeleeAudio) pending={};
        }
        const FVector Feet=Position(Game.player)-FVector(0,0,100.f*district::eyeHeight(Game.crouch));
        if (NewRound || OldLife != Game.respawns || WasDead!=Game.waitingToRespawn() ||
            (WasFlying && (!Game.flying || FVector::DistSquared(SmoothedFeet,Feet)>FMath::Square(600.)))) {
            SmoothedFeet=Feet;
            RoomCorrection=FVector::ZeroVector;
        } else if (Room.PredictsInput()) {
            // Only blend a server correction. This frame's input still moves the camera immediately.
            const FVector adjustment=BeforePump-Feet;
            RoomCorrection=adjustment.SizeSquared()<FMath::Square(100.) ?
                (RoomCorrection+adjustment).GetClampedToMaxSize(100.) : FVector::ZeroVector;
        }
        UpdateRoomAudio(Dt);
    }
    if (OldStage == ERoomStage::Playing && Game.hits > OldHits && PreviousRound == Room.Generation()) {
        if (!Room.MenuOpen) PlayHitConfirmation(Room.LocalId);
    }
    if (OldStage != Room.Stage) return true;
    if (Room.Stage == ERoomStage::JoinPrompt) {
        if (Press(EKeys::Escape) || Button(menu::back)) ExitRoom();
        else if (Press(EKeys::V) || Press(EKeys::Enter) || Button(menu::paste)) {
            FString Code;
            FPlatformApplicationMisc::ClipboardPaste(Code);
            Room.Open(false,Code.TrimStartAndEnd());
            if (Room.Stage==ERoomStage::Offline) {
                MenuFeedback.report(menufeedback::Event::Rejected);
                Game.screen=district::Screen::Start;
            }
        }
    } else if (Room.Stage == ERoomStage::Connecting) {
        if (Press(EKeys::Escape) || Button(menu::back)) ExitRoom();
    } else if (Room.Stage == ERoomStage::Lobby) {
        if (SettingsInput) return true;
        if (Pin.opened || GuestMap.opened) { ReadWorldMapInput(X,Y,Click); return true; }
        if (LobbyInput(X,Y,Click)) return true;
        if (Press(EKeys::Escape) || Button(menu::leaveLobby)) ExitRoom();
        else if (Room.Master && (Press(EKeys::C) || Button(teamLobby ? menu::teamLobby.invite : menu::copy))) {
            FPlatformApplicationMisc::ClipboardCopy(*Room.Invite);
            Room.Notice = TEXT("招待コードをコピーしました");
            MenuFeedback.report(menufeedback::Event::Copied);
        } else if (Press(EKeys::Enter) || Button(menu::start)) {
            if (Room.Master) {
                const auto point=Departure.Get(Game.mapStart);
                Room.Start(Game,point.x,point.y);
                if (Room.Stage!=ERoomStage::Playing) MenuFeedback.report(menufeedback::Event::NotReady);
            } else if (Room.DistrictState(Room.LocalId)==ERoomDistrictState::Failed ||
                       Room.DistrictState(Room.LocalId)==ERoomDistrictState::Mismatch) RetryRoomDistrict();
            else MenuFeedback.report(menufeedback::Event::NotReady);
        }
    } else if (Room.Stage == ERoomStage::Results) {
        constexpr menu::ResultCard card{};
        if (Press(EKeys::Escape) || Button(card.leave)) ExitRoom();
        else if (Room.Master && (Press(EKeys::Enter) || Button(card.replay))) Room.ReturnToLobby(Game);
    } else if (Room.Stage == ERoomStage::Playing) {
        Game.elapsed += Dt;
        if (!Room.Master && (Game.mode!=district::Mode::Sabotage || Game.sabotage.playing())) {
            Game.protection = FMath::Max(0.f,Game.protection-Dt);
            if (!Room.PredictsInput()) Game.advanceFireCooldown(Dt);
            Game.advanceProjectiles(Dt,{},false);
        }
        if (!Room.PredictsInput()) Game.flash = FMath::Max(0.f, Game.flash-Dt);
        const bool MenuWasOpen = Room.MenuOpen;
        if (SettingsInput) {
            Room.Controls(Game,0,0,false,false,false,false,INDEX_NONE,false,false,false,false,false,Dt);
            return true;
        }
        if (Press(EKeys::Escape) || (Room.MenuOpen && (Press(EKeys::Enter) || Button(menu::primary)))) {
            Room.MenuOpen = !Room.MenuOpen;
            Game.screen = Room.MenuOpen ? district::Screen::Pause : district::Screen::Play;
        } else if (Room.MenuOpen && (Press(EKeys::M) || Button(menu::secondary))) {
            if (Game.mode==district::Mode::Explore) {
                if (Room.Master) Room.EndExplore(Game);
                else {
                    CaptureMatchResult(true);
                    ExitRoom();
                    Game.screen=district::Screen::Result;
                }
            } else ExitRoom();
            return true;
        }
        float Forward = 0, Right = 0;
        bool Fire = false;
        if (!Room.MenuOpen && !Game.waitingToRespawn()) {
            float DX,DY;
            GetInputMouseDelta(DX,DY);
            const float Scale = WeaponLookScale();
            Game.look(-DX*Scale,DY*Scale);
            Forward = Bindings.Down(*this,EPlayAction::Forward)-Bindings.Down(*this,EPlayAction::Back);
            Right = Bindings.Down(*this,EPlayAction::Right)-Bindings.Down(*this,EPlayAction::Left);
            Fire = !MenuWasOpen && ReadTrigger();
        }
        const auto OldWeapon = Game.weapon;
        const bool JumpPressed = !Room.MenuOpen && Bindings.Pressed(*this,EPlayAction::Jump);
        const int slot=Room.MenuOpen ? INDEX_NONE : WeaponKey();
        Room.Controls(Game,Forward,Right,!Room.MenuOpen && Bindings.Down(*this,EPlayAction::Sprint),
                      Fire,JumpPressed,
                      !Room.MenuOpen && Bindings.Down(*this,EPlayAction::Crouch),
                      slot,
                      !Room.MenuOpen && Bindings.Pressed(*this,EPlayAction::ExploreFlight),
                      JumpPressed || (!Room.MenuOpen && Bindings.Down(*this,EPlayAction::Jump)),
                      WantsWeaponZoom() && Game.weapon==district::Weapon::Rifle && (slot==INDEX_NONE || slot==int(district::Weapon::Rifle)),
                      !MenuWasOpen && !Room.MenuOpen && (Bindings.Pressed(*this,EPlayAction::Zoom) || Bindings.Down(*this,EPlayAction::Zoom)),
                      !Room.MenuOpen && Bindings.Pressed(*this,EPlayAction::Reload),Dt);
        if (Game.weapon != OldWeapon) PlayDraw(Game.weapon);
    }
    return true;
}

void AMapwarController::UpdateRoomAudio(float Dt) {
    const bool NewRound = AudioRound != Room.Generation();
    AudioRound = Room.Generation();
    for (int Id = 0; Id < UE_ARRAY_COUNT(SeatAudio); ++Id) {
        auto& State = SeatAudio[Id];
        const FRoomSeat* Seat = Room.Seats.Find(Id);
        if (!Seat || NewRound) State = {};
        if (!Seat) continue;
        const auto& P = Seat->Position;
        const bool Remote = Id != Room.LocalId;
        State.Flash = State.Respawns == Seat->Respawns ? FMath::Max(0.f,State.Flash-Dt) : 0.f;
        if (!Room.MenuOpen) {
            if (Remote && State.Respawns == Seat->Respawns && State.Weapon != Seat->Weapon)
                PlayDraw(Seat->Weapon,&P);
            if (Remote && State.Shots >= 0 && Seat->Shots > State.Shots) {
                if (State.Respawns == Seat->Respawns) State.Flash = district::pulseDuration;
            }
        }
        State.Shots = Seat->Shots;
        State.Weapon = Seat->Weapon;
        State.Respawns = Seat->Respawns;
    }
}

void AMapwarController::UpdatePlayers(float Dt) {
    CSV_SCOPED_TIMING_STAT(MapwarRoom,UpdatePlayers);
    const bool Solo = Room.Stage == ERoomStage::Offline && Game.battle() &&
        (Game.screen == district::Screen::Play || Game.screen == district::Screen::Pause);
    const bool Online = Room.Stage == ERoomStage::Playing;
    if (Online && !Room.Master) {
        const FVector feet=Position(Game.player)-FVector(0,0,100.f*district::eyeHeight(Game.crouch));
        if (Room.PredictsInput()) {
            RoomCorrection=FMath::VInterpTo(RoomCorrection,FVector::ZeroVector,Dt,20.f);
            SmoothedFeet=feet+RoomCorrection;
        } else SmoothedFeet=FMath::VInterpTo(SmoothedFeet,feet,Dt,24.f);
    }
    for (int Id = 0; Id < district::maxPlayers; ++Id) {
        const auto* Seat = Online && Id != Room.LocalId ? Room.Seats.Find(Id) : nullptr;
        const auto* Bot = Solo && Id >= 1 && Id <= Game.soloBotCount() ? &Game.bots[Id-1] : nullptr;
        if (!Seat && !Bot) {
            if (auto* Old = Avatars.Find(Id)) { (*Old)->Destroy(); Avatars.Remove(Id); }
            continue;
        }
        if (Bot ? Bot->waitingToRespawn() : Seat->Health==0) {
            if (auto* avatar=Avatars.FindRef(Id).Get()) avatar->SetActorHiddenInGame(true);
            continue;
        }
        const auto P = Bot ? Bot->player : Seat->Position;
        const float Crouch = Bot ? Bot->crouch : Seat->Crouch;
        const float Yaw = Bot ? Bot->yaw : Seat->Yaw;
        FVector Feet = Position(P)-FVector(0,0,100.f*district::eyeHeight(Crouch));
        auto& Avatar = Avatars.FindOrAdd(Id);
        if (!Avatar) {
            Avatar = GetWorld()->SpawnActor<AMapwarRunner>();
            if (!Game.battle()) Avatar->SetBadge(Colors[Id]);
            Avatar->SetActorLocation(Feet);
        }
        Avatar->SetActorHiddenInGame(false);
        const int character=Bot ? 0 : Room.CharacterFor(Id);
        if (!EnsureCharacter(character)) continue;
        Avatar->SetModel(CharacterModels[character],CharacterTextures[character],PulseMaterial,character!=0);
        Avatar->SetLoadout(Bot ? Bot->loadout : Room.LoadoutFor(Id));
        Avatar->SetSpawnProtection(Bot ? Bot->protection : Seat->Protection);
        if (Online && FVector::DistSquared(Avatar->GetActorLocation(),Feet)<300.f*300.f)
            Feet = FMath::VInterpTo(Avatar->GetActorLocation(),Feet,Dt,22.f);
        motion::Input state;
        state.weapon=Bot ? Bot->weapon : Seat->Weapon;
        state.pitch=Bot ? Bot->pitch : Seat->AimPitch;
        state.heavySwing=Bot ? Bot->heavySwing : (Seat->PoseBits&256)!=0;
        state.trigger=Bot ? Bot->flash>0 : (Seat->PoseBits&1)!=0;
        state.zoom=Seat && (Seat->PoseBits&2)!=0;
        state.spinning=Bot ? Bot->spinning : (Seat->PoseBits&4)!=0;
        state.secondJump=Bot ? Bot->usedAirJump : (Seat->PoseBits&8)!=0;
        state.sprint=Seat && (Seat->PoseBits&16)!=0;
        state.flying=Seat && Seat->Flying;
        state.vertical=Bot ? Bot->verticalSpeed : 0.f;
        state.shots=Bot ? Bot->shots : Seat->Shots;
        state.delayedRespawn=district::teamMode(Game.mode);
        state.health=Bot ? Bot->health : Seat->Health;state.life=Bot ? Bot->respawns : Seat->Respawns;
        state.hitSide=Bot ? Bot->hitSide : (Seat->PoseBits>>6)&3;
        const bool airborne=Bot ? Bot->airborne : Seat->HasPose ? (Seat->PoseBits&32)!=0 :
            Game.poseAirborne(P,Crouch,P.z-district::eyeHeight(Crouch));
        const auto step=Avatar->PoseAt(Feet,-FMath::RadiansToDegrees(Yaw),Crouch,state.flying || airborne,Dt,&state);
        if (!Room.MenuOpen && Game.screen==district::Screen::Play) {
            if (Online) PlayEffect(step,&P);
            PlaySwingAudio(*Avatar,Id,&P);
        }
        Avatar->SetFlash(Game.screen == district::Screen::Play ? (Bot ? Bot->flash : SeatAudio[Id].Flash) : 0.f);
    }
}

void AMapwarHUD::DrawPlayerMarkers(AMapwarController* PC,float Scale) {
    const auto& game=PC->Game;
    const bool online=PC->Room.Stage==ERoomStage::Playing;
    const int viewer=online ? PC->Room.LocalId : 0;
    FVector eye;
    FRotator rotation;
    PC->GetPlayerViewPoint(eye,rotation);
    auto districtPoint=[](FVector v) { return district::Point{float(v.X*.01),float(-v.Y*.01),float(v.Z*.01)}; };
    auto onScreen=[&](FVector p) {
        return p.Z>0 && p.X>=0 && p.X<Canvas->ClipX && p.Y>=0 && p.Y<Canvas->ClipY;
    };
    const auto camera=districtPoint(eye);
    for (const auto& entry:PC->Avatars) {
        const auto* avatar=entry.Value.Get();
        if (!avatar || avatar->IsHidden() || entry.Key==viewer) continue;
        if (game.waitingToRespawn() && entry.Key==game.deathCameraSeat) continue;
        const auto* seat=online ? PC->Room.Seats.Find(entry.Key) : nullptr;
        if (online ? !seat : (entry.Key<1 || entry.Key>game.soloBotCount())) continue;
        const float crouch=online ? seat->Crouch : game.bots[entry.Key-1].crouch;
        const auto feet=avatar->GetActorLocation();
        const auto feetPoint=districtPoint(feet);
        const auto marker=district::overlay::playerMarker(game,viewer,entry.Key,camera,feetPoint,crouch,
            [&](district::Point p){return onScreen(Canvas->Project(Position(p)));});
        if (marker==district::overlay::PlayerMarker::None) continue;
        if (marker==district::overlay::PlayerMarker::ScannedEnemy) {
            const auto center=Canvas->Project(Position(district::overlay::scanMarkerPoint(feetPoint)));
            if (!onScreen(center)) continue;
            const float cx=float(center.X), cy=float(center.Y);
            const int team=game.battery.teams[entry.Key];
            const FLinearColor color(team==0 ? FColor(255,113,125) : FColor(99,185,255));
            const FLinearColor backing(.008f,.017f,.021f,.72f);
            const float pulse=1.f+.06f*std::sin(game.elapsed*5.f);
            const float size=22.f*Scale*pulse;
            const float half=size*.5f;
            auto diamond=[&](float r,FLinearColor c) {
                TArray<FCanvasUVTri> tris;
                tris.Reserve(2);
                auto add=[&](FVector2D a,FVector2D b,FVector2D d) {
                    auto& t=tris.AddDefaulted_GetRef();
                    t.V0_Pos=a; t.V1_Pos=b; t.V2_Pos=d;
                    t.V0_Color=t.V1_Color=t.V2_Color=c;
                };
                const FVector2D top(cx,cy-r), right(cx+r,cy),
                    bottom(cx,cy+r), left(cx-r,cy);
                add(top,right,bottom);
                add(top,bottom,left);
                FCanvasTriangleItem item(tris,Canvas->DefaultTexture->GetResource());
                item.BlendMode=SE_BLEND_Translucent;
                Canvas->DrawItem(item);
            };
            diamond(half+3.f*Scale,backing);
            visualui::glyph(Canvas,{cx-half,cy-half,size,size},menu::Glyph::Target,color,1,0,0);
            diamond(2.5f*Scale,color);
            continue;
        }
        auto anchor=Canvas->Project(feet+FVector(0,0,100.f*district::bodyHeight(crouch)));
        if (!onScreen(anchor)) continue;
        const float x=anchor.X, tip=FMath::Max(18.f*Scale,float(anchor.Y)-4.f*Scale);
        if (marker==district::overlay::PlayerMarker::AllyName) {
            const FString name=UTF8_TO_TCHAR(PC->Room.PlayerName(entry.Key,online));
            const float fontScale=.85f*Scale;
            static const bool noText=FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"));
            float w=0,h=16.f*Scale;
            if (!noText) GetTextSize(name,w,h,PC->RoomFont,fontScale);
            const float y=FMath::Max(3.f*Scale,tip-h);
            const float left=x-(w+21*Scale)*.5f;
            DrawRect(FLinearColor(0.f,.025f,.012f,.83f),left-3*Scale,y-2*Scale,w+27*Scale,h+4*Scale);
            visualui::glyph(Canvas,{left,y,18*Scale,18*Scale},menu::Glyph::People,FLinearColor(FColor(108,255,139)),1,0,0);
            if (!noText) DrawText(name,FLinearColor(FColor(108,255,139)),left+21*Scale,y,PC->RoomFont,fontScale);
        } else {
            auto triangle=[&](float half,float top,float bottom,FLinearColor color) {
                FCanvasUVTri tri{};
                tri.V0_Pos={x-half*Scale,tip-top*Scale};
                tri.V1_Pos={x+half*Scale,tip-top*Scale};
                tri.V2_Pos={x,tip-bottom*Scale};
                tri.V0_Color=tri.V1_Color=tri.V2_Color=color;
                return tri;
            };
            Canvas->K2_DrawTriangle(nullptr,{triangle(9,15,0,FLinearColor(FColor(65,12,22))),
                triangle(6.5f,13,3,FLinearColor(FColor(255,68,76)))});
        }
    }
}

void AMapwarHUD::DrawBattleOverlay(AMapwarController* PC,const menu::Canvas& UI) {
    const auto& room=PC->Room;
    const auto& game=PC->Game;
    const bool online=room.Stage==ERoomStage::Playing || room.Stage==ERoomStage::Results;
    const int local=online ? room.LocalId : 0;
    const auto name=[&](int id){return room.PlayerName(id,online);};
    DrawBattleAwards(game,local,PC->RoomFont);
    int line=0;
    for (auto it=game.eliminations.rbegin();it!=game.eliminations.rend() && line<4;++it,++line) {
        const bool result=game.screen==district::Screen::Result;
        const float x=result ? 914.f-342.f*(line/2) : 914.f;
        const float y=result ? 12.f+32.f*(line%2) : 27.f+32.f*line;
        UI.box({x,y,330,29},menu::Ink::Glass);
        const bool self=it->killer==it->victim;
        UI.text(x+11,y+3,16,CompactName(name(it->killer),14).c_str(),it->killer==local ? (self ? menu::Ink::Orange : menu::Ink::Mint) : menu::Ink::Paper);
        UI.icon({x+133,y+3,48,23},int(it->weapon),menu::Ink::Muted);
        if (it->headshot && !self) DrawKillHeadshotMark(x+193,y+14.5f);
        UI.text(x+206,y+3,16,self ? "自爆" : CompactName(name(it->victim),14).c_str(),it->victim==local ? menu::Ink::Orange : menu::Ink::Paper);
    }
    if (game.screen!=district::Screen::Play || !PC->Bindings.Down(*PC,EPlayAction::Scoreboard)) return;
    menu::Scores rows{};
    int count=0;
    if (online) {
        for (int id=0;id<district::maxPlayers;++id) if (const auto* seat=room.Seats.Find(id))
            rows[count++]={name(id),seat->Score,seat->Respawns,id==local,room.PingMs(id)};
    } else {
        rows[count++]={name(0),game.score,game.respawns,true};
        for (int i=0;i<game.soloBotCount();++i) {
            const auto& bot=game.bots[i];
            rows[count]={name(count),bot.score,bot.respawns,false};
            ++count;
        }
    }
    UI.scoreboard(rows,count);
}

void AMapwarHUD::DrawRoom(AMapwarController* PC,float S,float X,float Y,const menu::Canvas& UI) {
    using menu::Glyph;
    using menu::Ink;
    auto& R = PC->Room;
    auto Box = [&](float L,float T,float W,float H,FLinearColor Color) {
        DrawRect(Color,X+L*S,Y+T*S,W*S,H*S);
    };
    static const bool hideText=FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"));
    auto Text = [&](float L,float T,const FString& Str,float Size,FLinearColor Color) {
        if (!hideText) DrawText(Str,Color,X+L*S,Y+T*S,PC->RoomFont,Size*S/21.f);
    };
    const bool InGame = R.Stage == ERoomStage::Playing || R.Stage == ERoomStage::Results;
    if (InGame) {
        menu::Scores scores{};
        int count=0;
        if (PC->Game.mode==district::Mode::FreeForAll) {
            for (int Id=0; Id<district::maxPlayers; ++Id) if (auto* Seat = R.Seats.Find(Id))
                scores[count++]={R.PlayerName(Id),Seat->Score,Seat->Respawns,Id==R.LocalId};
        }
        const char* leave=R.Master ? "部屋を解散する" : "部屋を退出する";
        const bool wide=count>4;
        UI.panel("オンラインルーム",wide);
        UI.action(menu::settingsRound,Glyph::Settings,"設定","O",menu::Style::Quiet);
        if (count) UI.ranking(scores,count,448,wide ? 228.f : 237.f);
        else if (district::teamMode(PC->Game.mode)) UI.teamResult(PC->Game,448,250,false);
        else Text(448,250,FString::Printf(TEXT("散策    %d 人"),R.Seats.Num()),19,Accent);
        UI.action(menu::primary,Glyph::Play,"ゲームを再開","Esc",menu::Style::Primary);
        const bool explore=PC->Game.mode==district::Mode::Explore;
        UI.action(menu::secondary,explore ? Glyph::Flag : R.Master ? Glyph::Close : Glyph::Back,
                  explore ? "散策の結果を見る" : leave,"M");
        UI.quit(menu::quitRound);
        return;
    }
    if (R.Stage == ERoomStage::JoinPrompt || R.Stage == ERoomStage::Connecting) {
        Box(0,0,494,720,Panel);
        const bool Prompt = R.Stage == ERoomStage::JoinPrompt;
        UI.symbol({52,113,85,85},Prompt ? Glyph::Join : R.Master ? Glyph::Host : Glyph::Network,Ink::Mint);
        Text(154,139,Prompt ? TEXT("招待で参加") : R.Master ? TEXT("部屋を作成中…") : TEXT("マスターに接続中…"),28,FLinearColor::White);
        if (Prompt) {
            UI.symbol({67,224,44,44},Glyph::Link,Ink::Paper);
            UI.symbol({129,237,19,20},Glyph::ChevronRight,Ink::Muted);
            UI.symbol({171,224,44,44},Glyph::Copy,Ink::Paper);
            UI.symbol({236,237,19,20},Glyph::ChevronRight,Ink::Muted);
            UI.symbol({281,223,48,48},Glyph::Join,Ink::Mint);
            Text(60,284,TEXT("招待コードをコピー"),17,Muted);
            UI.action(menu::paste,Glyph::Copy,"貼り付けて参加","V",menu::Style::Primary);
        } else {
            UI.symbol({55,227,42,42},Glyph::Person,Ink::Paper);
            UI.symbol({285,226,44,44},R.Master ? Glyph::Host : Glyph::People,Ink::Seafoam);
            UI.box({108,247,164,4},Ink::Grid);
            const float position=float(.5-.5*std::cos(FPlatformTime::Seconds()*2.5));
            UI.box({108+position*136,245,28,8},Ink::Mint);
            UI.symbol({177,263,24,24},Glyph::Waiting,Ink::Seafoam);
        }
        Text(52,330,R.Notice,15,Accent);
        UI.action(menu::back,Glyph::Back,"戻る","Esc"); return;
    }
    if (district::teamMode(PC->Game.mode)) {
        gamehud::drawTeamRoster(R,UI);
        return;
    }
    UI.box({374,164,532,384},menu::Ink::Background);
    UI.symbol({405,187,38,38},Glyph::People,Ink::Mint);
    Text(456,188,FString::Printf(TEXT("%d / %d"),R.DistrictSeatCount(),district::maxPlayers),27,FLinearColor::White);
    UI.action(menu::closePanel,Glyph::Back,"戻る","Esc",menu::Style::Quiet);
    int row=0;
    for (int id=0;id<district::maxPlayers;++id) if (R.HasDistrictSeat(id)) {
        const float left=408.f+238.f*(row/5), top=257.f+48.f*(row%5);
        const auto state=R.DistrictState(id);
        const bool ready=state==ERoomDistrictState::Ready;
        const bool failed=state==ERoomDistrictState::Failed || state==ERoomDistrictState::Mismatch;
        UI.characterArt({left,top+2,35,35},R.CharacterFor(id));
        UI.symbol({left+173,top+5,26,26},districtSymbol(state),
                  ready ? Ink::Mint : failed ? Ink::Orange : Ink::Muted);
        if (state==ERoomDistrictState::Mismatch) UI.symbol({left+185,top+17,13,13},Glyph::Close,Ink::Orange);
        if (R.LocalId==id) UI.symbol({left+36,top+4,15,15},Glyph::Pointer,Ink::Mint);
        UI.text(left+(R.LocalId==id ? 55 : 39),top+1,15,CompactName(R.PlayerName(id),14).c_str(),Ink::Paper);
        UI.text(left+39,top+23,12,DistrictStatus(state),Ink::Muted);
        ++row;
    }
}
