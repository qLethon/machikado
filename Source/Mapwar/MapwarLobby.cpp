#include "MapwarGame.h"
#include "MapwarRunner.h"
#include "DistrictOverlay.h"
#include "GameHudVisual.h"
#include "VisualUI.h"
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
    using menu::Ink; using menu::Glyph; using menu::SurfaceKind;
    const auto match=room.LobbyTeams();
    const bool seated=room.HasDistrictSeat(room.LocalId);
    const auto choice=seated ? room.TeamChoice(room.LocalId) : ERoomTeam::Auto;
    for (int side=0;side<2;++side) {
        const bool red=side==0;
        const auto r=red ? menu::redRoster : menu::blueRoster;
        const Ink color=teamInk(side);
        const Ink headFg=red ? Ink::Paper : Ink::Background;
        const int count=int(std::count(match.teams.begin(),match.teams.end(),side));
        const bool selected=choice==(red ? ERoomTeam::Red : ERoomTeam::Blue);
        const bool hover=r.contains(ui.mouseX,ui.mouseY);
        ui.panelBox(r,hover ? SurfaceKind::CardHot : SurfaceKind::Card,color,15.f);
        ui.panelBox({r.x,r.y,r.w,48},red ? SurfaceKind::RedHeader : SurfaceKind::BlueHeader,color,15.f);
        ui.symbol({r.x+12,r.y+8,32,32},teamEmblem(side),headFg);
        ui.symbol({r.x+52,r.y+11,26,26},Glyph::House,headFg);
        ui.text(r.x+88,r.y+12,19,red ? "赤チーム" : "青チーム",headFg);
        char total[24];
        std::snprintf(total,sizeof(total),"%d 人",count);
        ui.panelBox({r.x+212,r.y+11,88,26},SurfaceKind::Keycap,Ink::Background,13.f);
        ui.symbol({r.x+220,r.y+14,20,20},Glyph::People,Ink::Mint);
        ui.text(r.x+247,r.y+14,15,total,Ink::Paper);
        if (selected) ui.panelBox({r.x+r.w-137,r.y+9,31,31},SurfaceKind::Keycap,Ink::Background,15.f);
        ui.symbol({r.x+r.w-134,r.y+11,25,25},selected ? Glyph::Check : Glyph::Join,selected ? Ink::Mint : headFg);
        ui.badge({r.x+r.w-89,r.y+10,74,28},red ? "左 / 2" : "右 / 3",true);

        const bool vacancy=room.DistrictSeatCount()<district::maxPlayers;
        const bool split=count+int(vacancy)>4;
        const float cardWidth=split ? 260.f : r.w-24.f;
        const float height=split ? 41.f : 48.f;
        const auto card=[&](int index) {
            return menu::Rect{r.x+12+(split ? index%2:0)*(cardWidth+7),r.y+55+(split ? index/2:index)*(height+4),cardWidth,height};
        };
        int row=0;
        for (int id=0;id<district::maxPlayers;++id) if (match.teams[id]==side) {
            const auto place=card(row++);
            const bool local=id==room.LocalId;
            ui.panelBox(place,local ? SurfaceKind::CardActive : SurfaceKind::Recessed,color,9.f);
            ui.box({place.x+3,place.y+2,height-4,height-4},Ink::Background);
            ui.characterArt({place.x+5,place.y+4,height-8,height-8},room.CharacterFor(id));
            if (local) {
                ui.symbol({place.x+height+4,place.y+5,14,14},Glyph::Pointer,Ink::Pink);
            }
            const float nameX=place.x+height+6+(local?16:0);
            ui.text(nameX,place.y+4,16,CompactName(room.PlayerName(id),split ? 14 : 25).c_str(),Ink::Background);
            ui.text(place.x+height+6,place.y+24,12,playable::characters[room.CharacterFor(id)].name,Ink::SubInk);
            const auto state=room.DistrictState(id);
            const auto stateInk=state==ERoomDistrictState::Ready ? Ink::Mint : state==ERoomDistrictState::Loading ? Ink::SubInk : Ink::Orange;
            if (room.TeamChoice(id)==ERoomTeam::Auto)
                ui.symbol({place.x+place.w-(split?55.f:150.f),place.y+11,18,18},Glyph::Balanced,Ink::SubInk);
            const float sx=place.x+place.w-(split?31.f:118.f);
            if (state==ERoomDistrictState::Ready) ui.panelBox({sx-2,place.y+8,26,26},SurfaceKind::Keycap,Ink::Background,13.f);
            ui.symbol({sx,place.y+10,22,22},districtSymbol(state),stateInk);
            if (state==ERoomDistrictState::Mismatch) ui.symbol({sx+11,place.y+19,13,13},Glyph::Close,Ink::Orange);
            if (!split) ui.text(sx+29,place.y+13,13,DistrictStatus(state),state==ERoomDistrictState::Ready ? Ink::Background : stateInk);
        }
        if (vacancy) {
            const auto place=card(row);
            ui.panelBox(place,SurfaceKind::Disabled,Ink::Grid,9.f);
            ui.symbol({place.x+10,place.y+9,24,24},Glyph::Person,Ink::SubInk);
            ui.symbol({place.x+34,place.y+19,12,12},Glyph::Plus,Ink::SubInk);
            ui.text(place.x+58,place.y+12,14,"空席",Ink::SubInk);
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
        const auto* seat=online ? PC->Room.Seats.Find(entry.Key) : nullptr;
        if (online ? !seat : (entry.Key<1 || entry.Key>game.soloBotCount())) continue;
        const float crouch=online ? seat->Crouch : game.bots[entry.Key-1].crouch;
        const auto feet=avatar->GetActorLocation();
        auto anchor=Canvas->Project(feet+FVector(0,0,100.f*district::bodyHeight(crouch)));
        if (anchor.Z<=0 || anchor.X<0 || anchor.X>=Canvas->ClipX || anchor.Y>=Canvas->ClipY) continue;
        const auto marker=district::overlay::playerMarker(game,viewer,entry.Key,camera,districtPoint(feet),crouch,
            [&](district::Point p){return onScreen(Canvas->Project(Position(p)));});
        if (marker==district::overlay::PlayerMarker::None) continue;
        const float x=anchor.X, tip=FMath::Max(18.f*Scale,float(anchor.Y)-4.f*Scale);
        if (marker==district::overlay::PlayerMarker::AllyName) {
            const FString name=UTF8_TO_TCHAR(PC->Room.PlayerName(entry.Key,online));
            const float fontScale=.85f*Scale;
            static const bool noText=FParse::Param(FCommandLine::Get(),TEXT("MapwarVisualNoText"));
            float w=0,h=16.f*Scale;
            if (!noText) GetTextSize(name,w,h,PC->RoomFont,fontScale);
            const float y=FMath::Max(3.f*Scale,tip-h);
            const float left=x-(w+21*Scale)*.5f;
            visualui::surface(Canvas,{left-5*Scale,y-3*Scale,w+31*Scale,h+6*Scale},menu::SurfaceKind::DarkCard,FLinearColor(FColor(0,229,255,255)),8.f,1.f,0.f,0.f);
            visualui::glyph(Canvas,{left,y,18*Scale,18*Scale},menu::Glyph::People,FLinearColor(FColor(200,255,0,255)),1,0,0);
            if (!noText) DrawText(name,FLinearColor(FColor(255,253,245,255)),left+21*Scale,y,PC->RoomFont,fontScale);
        } else {
            auto triangle=[&](float half,float top,float bottom,FLinearColor color) {
                FCanvasUVTri tri{};
                tri.V0_Pos={x-half*Scale,tip-top*Scale};
                tri.V1_Pos={x+half*Scale,tip-top*Scale};
                tri.V2_Pos={x,tip-bottom*Scale};
                tri.V0_Color=tri.V1_Color=tri.V2_Color=color;
                return tri;
            };
            Canvas->K2_DrawTriangle(nullptr,{triangle(9.5f,16,0,FLinearColor(FColor(20,18,31))),
                triangle(6.5f,13.5f,3,FLinearColor(FColor(255,46,147)))});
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
        const float y=result ? 12.f+32.f*(line%2) : 24.f+34.f*line;
        const bool self=it->killer==it->victim;
        const bool fresh=line==0;
        const menu::Ink shadowAccent=it->killer==local ? (self ? menu::Ink::Orange : menu::Ink::Mint) :
            it->victim==local ? menu::Ink::Pink : menu::Ink::Background;
        // Theme 02 Pop Kill Feed: newest pill is Cream White sticker, older pills are Deep Ink pills
        UI.panelBox({x,y,334,30},fresh ? menu::SurfaceKind::HudGlass : menu::SurfaceKind::DarkCard,shadowAccent,10.f);
        const menu::Ink killerInk=fresh
            ? (it->killer==local ? (self ? menu::Ink::Orange : menu::Ink::CyanInk) : menu::Ink::Background)
            : (it->killer==local ? (self ? menu::Ink::Orange : menu::Ink::Mint) : menu::Ink::Seafoam);
        const menu::Ink victimInk=fresh
            ? (it->victim==local ? menu::Ink::Pink : menu::Ink::Pink)
            : (it->victim==local ? menu::Ink::Orange : menu::Ink::Pink);
        UI.text(x+12,y+5,14,CompactName(name(it->killer),13).c_str(),killerInk);
        if (it->hazard) {  // A fall reads as a downward arrow, not the weapon that was held.
            UI.symbol({x+145,y+3,24,23},menu::Glyph::ArrowDown,menu::Ink::Orange);
            UI.text(x+206,y+5,14,"落下",victimInk);
            continue;
        }
        UI.icon({x+133,y+3,46,23},int(it->weapon),fresh ? menu::Ink::Background : menu::Ink::Paper);
        if (it->headshot && !self) {
            UI.panelBox({x+182,y+5,24,20},menu::SurfaceKind::Tag,menu::Ink::Pink,6.f);
            DrawKillHeadshotMark(x+194,y+15.f);
        }
        UI.text(x+212,y+5,14,self ? "自爆" : CompactName(name(it->victim),13).c_str(),victimInk);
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

void AMapwarHUD::DrawRoom(AMapwarController* PC,float,float,float,const menu::Canvas& UI) {
    using menu::Glyph;
    using menu::Ink;
    auto& R = PC->Room;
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
        else {
            char line[48];
            std::snprintf(line,sizeof(line),"散策    %d 人",R.Seats.Num());
            UI.tag({448,248,90,26},"EXPLORE",Ink::Seafoam,Ink::Background);
            UI.text(548,250,19,line,Ink::Background);
        }
        UI.action(menu::primary,Glyph::Play,"ゲームを再開！","Esc",menu::Style::Primary);
        const bool explore=PC->Game.mode==district::Mode::Explore;
        UI.action(menu::secondary,explore ? Glyph::Flag : R.Master ? Glyph::Close : Glyph::Back,
                  explore ? "散策の結果を見る" : leave,"M");
        UI.quit(menu::quitRound);
        return;
    }
    if (R.Stage == ERoomStage::JoinPrompt || R.Stage == ERoomStage::Connecting) {
        UI.box({0,0,494,720},Ink::Cream);
        UI.box({490,0,4,720},Ink::Background);
        const bool Prompt = R.Stage == ERoomStage::JoinPrompt;
        UI.tag({52,86,120,22},Prompt ? "JOIN ROOM" : "CONNECTING",Prompt ? Ink::Seafoam : Ink::Pink,Prompt ? Ink::Background : Ink::Paper);
        UI.panelBox({52,118,76,76},Prompt ? menu::SurfaceKind::CyanCard : menu::SurfaceKind::PinkCard,Ink::Background,14.f);
        UI.symbol({62,128,56,56},Prompt ? Glyph::Join : R.Master ? Glyph::Host : Glyph::Network,Prompt ? Ink::Background : Ink::Paper);
        UI.text(146,141,25,Prompt ? "招待で参加！" : R.Master ? "部屋を作成中…" : "マスターに接続中…",Ink::Background);
        if (Prompt) {
            UI.panelBox({52,212,386,102},menu::SurfaceKind::Recessed,Ink::Background,13.f);
            UI.symbol({74,224,42,42},Glyph::Link,Ink::Background);
            UI.symbol({134,236,18,18},Glyph::ChevronRight,Ink::SubInk);
            UI.symbol({172,224,42,42},Glyph::Copy,Ink::CyanInk);
            UI.symbol({234,236,18,18},Glyph::ChevronRight,Ink::SubInk);
            UI.symbol({274,222,46,46},Glyph::Join,Ink::Pink);
            UI.text(74,282,15,"招待コードをコピーして貼り付け",Ink::SubInk);
            UI.action(menu::paste,Glyph::Copy,"貼り付けて参加！","V",menu::Style::Primary);
        } else {
            UI.panelBox({52,212,386,92},menu::SurfaceKind::Recessed,Ink::Background,13.f);
            UI.symbol({68,227,40,40},Glyph::Person,Ink::Background);
            UI.symbol({378,226,42,42},R.Master ? Glyph::Host : Glyph::People,Ink::CyanInk);
            UI.panelBox({124,244,238,10},menu::SurfaceKind::Keycap,Ink::Background,5.f);
            const float position=float(.5-.5*std::cos(FPlatformTime::Seconds()*2.5));
            UI.panelBox({124+position*186,243,52,12},menu::SurfaceKind::Primary,Ink::Background,6.f);
            UI.symbol({231,264,22,22},Glyph::Waiting,Ink::Pink);
        }
        if (!R.Notice.IsEmpty()) {
            UI.panelBox({52,326,386,38},menu::SurfaceKind::Toast,Ink::Orange,9.f);
            UI.text(66,336,14,TCHAR_TO_UTF8(*R.Notice),Ink::Paper);
        }
        UI.action(menu::back,Glyph::Back,"戻る","Esc",menu::Style::Quiet); return;
    }
    if (district::teamMode(PC->Game.mode)) {
        gamehud::drawTeamRoster(R,UI);
        return;
    }
    UI.panelBox({374,164,532,384},menu::SurfaceKind::Modal,Ink::Background,18.f);
    UI.tag({406,152,108,24},"MEMBERS",Ink::Seafoam,Ink::Background);
    UI.symbol({405,187,36,36},Glyph::People,Ink::Background);
    char seats[24];
    std::snprintf(seats,sizeof(seats),"%d / %d",R.DistrictSeatCount(),district::maxPlayers);
    UI.panelBox({450,188,88,34},menu::SurfaceKind::Keycap,Ink::Background,10.f);
    UI.centered({450,188,88,34},seats,20,Ink::Mint);
    UI.action(menu::closePanel,Glyph::Back,"戻る","Esc",menu::Style::Quiet);
    UI.box({406,240,468,2},Ink::Background);
    int row=0;
    for (int id=0;id<district::maxPlayers;++id) if (R.HasDistrictSeat(id)) {
        const float left=408.f+238.f*(row/5), top=254.f+52.f*(row%5);
        const auto state=R.DistrictState(id);
        const bool ready=state==ERoomDistrictState::Ready;
        const bool failed=state==ERoomDistrictState::Failed || state==ERoomDistrictState::Mismatch;
        UI.panelBox({left-4,top-2,226,44},R.LocalId==id ? menu::SurfaceKind::CardActive : menu::SurfaceKind::Recessed,Ink::Pink,9.f);
        UI.box({left-1,top+1,37,37},Ink::Background);
        UI.characterArt({left,top+2,35,35},R.CharacterFor(id));
        if (ready) UI.panelBox({left+173,top+4,28,28},menu::SurfaceKind::Keycap,Ink::Background,14.f);
        UI.symbol({left+175,top+6,24,24},districtSymbol(state),
                  ready ? Ink::Mint : failed ? Ink::Orange : Ink::SubInk);
        if (state==ERoomDistrictState::Mismatch) UI.symbol({left+186,top+17,13,13},Glyph::Close,Ink::Orange);
        if (R.LocalId==id) UI.symbol({left+38,top+5,14,14},Glyph::Pointer,Ink::Pink);
        UI.text(left+(R.LocalId==id ? 55 : 41),top+2,15,CompactName(R.PlayerName(id),14).c_str(),Ink::Background);
        UI.text(left+41,top+23,12,DistrictStatus(state),Ink::SubInk);
        ++row;
    }
}
