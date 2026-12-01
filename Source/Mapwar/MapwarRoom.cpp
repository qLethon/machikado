#include "MapwarRoom.h"
#include "PlayerProfiles.h"
#include "Misc/Base64.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "HAL/PlatformFileManager.h"
#include "ProfilingDebugging/CsvProfiler.h"

CSV_DEFINE_CATEGORY(MapwarRoom,true);

namespace {
constexpr int LastSeat=district::maxPlayers-1;
double Now() { return FPlatformTime::Seconds(); }
bool Number(const FString& S, float& N, float MaxMagnitude) {
    return LexTryParseString(N, *S) && FMath::IsFinite(N) && FMath::Abs(N) <= MaxMagnitude;
}
bool Integer(const FString& S, int& N, int Max) {
    return LexTryParseString(N, *S) && N >= 0 && N <= Max;
}
bool UnsignedCount(const FString& S, uint64& N) {
    if (S.IsEmpty() || S.Len()>20) return false;
    for (TCHAR Ch : S) if (Ch<'0' || Ch>'9') return false;
    return LexTryParseString(N,*S);
}
bool IsFingerprint(const FString& Value) {
    if (Value.Len()!=32 && Value.Len()!=40 && Value.Len()!=64) return false;
    for (TCHAR Ch : Value) if (!FChar::IsHexDigit(Ch)) return false;
    return true;
}
bool DecodeName(const FString& token,std::string& value) {
    FString name;
    if (token.Len()>64 || !FBase64::Decode(token,name) || !FPlayerProfiles::ValidName(name) ||
        FBase64::Encode(name)!=token) return false;
    value=TCHAR_TO_UTF8(*name);
    return true;
}
constexpr double CoordinateScale = 1.e7;
int32 EncodeCoordinate(double Degrees) {
    // UE's SSE RoundToInt32 doubles its input and overflows at longitudes beyond 107 degrees.
    return static_cast<int32>(std::llround(Degrees*CoordinateScale));
}
}

FMapwarRoom::~FMapwarRoom() { Leave(); }

bool FMapwarRoom::IsInvite(const FString& Code) {
    if (!Code.StartsWith(TEXT("mapwar9-endpoint")) || Code.Len() < 60 || Code.Len() > 2048) return false;
    for (TCHAR C : Code.Mid(16))
        if (!((C >= 'a' && C <= 'z') || (C >= '2' && C <= '7'))) return false;
    return true;
}

void FMapwarRoom::Open(bool AsMaster, const FString& Code) {
    if (!AsMaster && !IsInvite(Code)) {
        Stage = ERoomStage::JoinPrompt;
        Notice = Code.StartsWith(TEXT("mapwar")) && Code.Contains(TEXT("-endpoint")) ? TEXT("同じバージョンのゲームで部屋を作成してください") :
            TEXT("招待コードをコピーしてから貼り付けてください");
        return;
    }
    Leave();
    Master = AsMaster;
    LocalId = Master ? 0 : -1;
    FString Helper = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPlatformProcess::BaseDir(), TEXT("mapwar-peer.exe")));
    if (!FPaths::FileExists(Helper))
        Helper = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("Source/ThirdParty/MapwarPeer/Win64/mapwar-peer.exe")));
    void *ChildOut = nullptr, *ChildIn = nullptr;
    if (FPlatformProcess::CreatePipe(ReadPipe, ChildOut) && FPlatformProcess::CreatePipe(ChildIn, WritePipe, true)) {
        const FString Args = AsMaster ? TEXT("host") : TEXT("join ") + Code;
        Process = FPlatformProcess::CreateProc(*Helper, *Args, false, true, true, nullptr, 0, nullptr, ChildOut, ChildIn);
    }
    FPlatformProcess::ClosePipe(ChildIn, ChildOut);
    if (!Process.IsValid()) {
        Leave(TEXT("通信機能を起動できませんでした。配布用フォルダーから起動してください"));
        return;
    }
    Stage = ERoomStage::Connecting;
    Started = Now();
    NextNetworkSummaryAt = Started+10.;
}

void FMapwarRoom::LogNetworkSummary(int Peer,FPeerNetworkStats& Stats,bool Final) {
    if (!Process.IsValid() || Stats.ConnectedAt<=0) return;
    const auto Delta=[](uint64 Current,uint64 Previous) -> uint64 { return Current>=Previous ? Current-Previous : 0; };
    const uint64 Sent=Delta(Stats.QuicSentPackets,Stats.LastReportedQuicSentPackets);
    const uint64 Lost=Delta(Stats.QuicLostPackets,Stats.LastReportedQuicLostPackets);
    const FString LossPct=Sent ? FString::Printf(TEXT("%.2f"),100.*double(Lost)/double(Sent)) : FString(TEXT("na"));
    const double Time=Now();
    UE_LOG(LogTemp,Display,TEXT("MAPWAR_NET_SUMMARY role=%s peer=%d session_s=%.1f peer_s=%.1f final=%d transport=%d path_selected=%d route=%s rtt_ms=%.1f app_rtt_ms=%d quic_sent=%llu quic_lost=%llu quic_loss_pct=%s quic_sent_total=%llu quic_lost_total=%llu quic_reset=%d quic_tx_bytes=%llu quic_lost_bytes=%llu udp_tx=%llu udp_rx=%llu urgent_attempts=%llu urgent_rejected=%llu app_gap=%d app_gap_recovered=%d app_duplicate_batches=%d corrections=%d move_unacked=%d"),
        Master ? TEXT("host") : TEXT("guest"),Peer,
        Started>0 ? FMath::Max(0.,Time-Started) : 0.,FMath::Max(0.,Time-Stats.ConnectedAt),int(Final),int(Stats.HasTransport),int(Stats.HasSelectedPath),
        *Stats.RouteKind,Stats.TransportRttUs/1000.,Master ? PingMs(Peer) : -1,
        static_cast<unsigned long long>(Sent),static_cast<unsigned long long>(Lost),*LossPct,
        static_cast<unsigned long long>(Stats.QuicSentPackets),static_cast<unsigned long long>(Stats.QuicLostPackets),Stats.QuicCounterResets,
        static_cast<unsigned long long>(Delta(Stats.QuicSentBytes,Stats.LastReportedQuicSentBytes)),
        static_cast<unsigned long long>(Delta(Stats.QuicLostBytes,Stats.LastReportedQuicLostBytes)),
        static_cast<unsigned long long>(Delta(Stats.UdpTxDatagrams,Stats.LastReportedUdpTxDatagrams)),
        static_cast<unsigned long long>(Delta(Stats.UdpRxDatagrams,Stats.LastReportedUdpRxDatagrams)),
        static_cast<unsigned long long>(Delta(Stats.UrgentAttempts,Stats.LastReportedUrgentAttempts)),
        static_cast<unsigned long long>(Delta(Stats.UrgentRejected,Stats.LastReportedUrgentRejected)),
        Stats.AppMoveGapEvents-Stats.LastReportedAppMoveGapEvents,
        Stats.AppMoveGapRecoveredEvents-Stats.LastReportedAppMoveGapRecoveredEvents,
        Stats.AppMoveDuplicateBatches-Stats.LastReportedAppMoveDuplicateBatches,
        Stats.PredictionCorrections-Stats.LastReportedPredictionCorrections,
        !Master && Peer==0 ? FMath::Max(0,SentMove-AckMove) : -1);
    Stats.LastReportedQuicSentPackets=Stats.QuicSentPackets;
    Stats.LastReportedQuicLostPackets=Stats.QuicLostPackets;
    Stats.LastReportedQuicSentBytes=Stats.QuicSentBytes;
    Stats.LastReportedQuicLostBytes=Stats.QuicLostBytes;
    Stats.LastReportedUdpTxDatagrams=Stats.UdpTxDatagrams;
    Stats.LastReportedUdpRxDatagrams=Stats.UdpRxDatagrams;
    Stats.LastReportedUrgentAttempts=Stats.UrgentAttempts;
    Stats.LastReportedUrgentRejected=Stats.UrgentRejected;
    Stats.LastReportedAppMoveGapEvents=Stats.AppMoveGapEvents;
    Stats.LastReportedAppMoveGapRecoveredEvents=Stats.AppMoveGapRecoveredEvents;
    Stats.LastReportedAppMoveDuplicateBatches=Stats.AppMoveDuplicateBatches;
    Stats.LastReportedPredictionCorrections=Stats.PredictionCorrections;
}

void FMapwarRoom::Leave(const FString& Message) {
    if (Process.IsValid()) {
        for (auto& Pair:PeerNetwork) LogNetworkSummary(Pair.Key,Pair.Value,true);
        UE_LOG(LogTemp,Display,TEXT("MAPWAR_NET_EVENT role=%s peer=-1 session_s=%.1f event=session_end"),
            Master ? TEXT("host") : TEXT("guest"),Started>0 ? FMath::Max(0.,Now()-Started) : 0.);
    }
    VoiceEvents.Reset();NextVoiceRequest=NextVoiceEvent=0;
    VoiceLastRequest={};VoiceLastEvent={};VoiceNextAt={};
    if (Process.IsValid()) {
        if (FPlatformProcess::IsProcRunning(Process)) {
            // Closing stdin releases the peer endpoint even if the game exits unexpectedly.
            FPlatformProcess::ClosePipe(nullptr, WritePipe);
            WritePipe = nullptr;
        }
        FPlatformProcess::CloseProc(Process);
    }
    FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
    ReadPipe = WritePipe = nullptr;
    LastPose.Reset(); LastZoom=LastHeavy=false;
    Prediction=false; PredictingPeers.Reset(); MotionPeers.Reset(); GatlingStatePeers.Reset(); AccuracyPeers.Reset(); Views.Reset(); EarlyImpacts.Reset(); PathKind.Reset(); PathRttUs=0;
    ViewId=FullViewId=MotionMask=PendingMotionId=0; PendingMotion.Reset(); ResetMoves();
    Pending.Reset(); Invite.Reset(); Runners.Empty(); Seats.Empty();
    District = {};
    DistrictStates.Empty();
    LocalDistrictStatus = ERoomDistrictState::Loading;
    Stage = ERoomStage::Offline;
    Master = MenuOpen = DirectOnly = false;
    LocalId = -1; RoundId = 0;
    ScannerGeneration=-1; ScannerState=district::SabotageMatch::scannerPending;
    SeatCharacters.fill(0);
    SeatNames={}; SeatLevels={}; FinalRows={}; SeatLoadouts={};
    TeamChoices.fill(ERoomTeam::Auto);
    LastSnapshot = LastStateSent = LastSent = 0;
    Latencies.Empty();
    PeerNetwork.Empty(); NextNetworkSummaryAt=0;
    LastPumpMs=0;
    LastTrigger = false;
    FlightRequested = LastAscend = false;
    FlightMask = 0;
    Notice = Message;
}

void FMapwarRoom::Send(int Peer, const FString& Message,bool Datagram) {
    if (WritePipe && (!Datagram || UseCombatDatagrams)) {
        CSV_SCOPED_TIMING_STAT(MapwarRoom,WritePipe);
        CSV_CUSTOM_STAT(MapwarRoom,SentMessages,1,ECsvCustomStatOp::Accumulate);
        CSV_CUSTOM_STAT(MapwarRoom,SentPayloadBytes,Message.Len(),ECsvCustomStatOp::Accumulate);
        FPlatformProcess::WritePipe(WritePipe, FString::Printf(TEXT("%s %d %s"), Datagram ? TEXT("DGRAM") : TEXT("SEND"),Peer,*Message));
    }
}

ERoomDistrictState FMapwarRoom::DistrictState(int Seat) const {
    if (Seat==LocalId) return LocalDistrictStatus;
    const auto* State = DistrictStates.Find(Seat);
    return State ? *State : ERoomDistrictState::Loading;
}

int FMapwarRoom::ReadyDistrictCount() const {
    int Count = 0;
    for (const auto& Pair : DistrictStates) if (DistrictState(Pair.Key)==ERoomDistrictState::Ready) ++Count;
    return Count;
}

bool FMapwarRoom::DistrictsReady() const {
    return District.Revision>0 && LocalDistrictReady() && DistrictStates.Num()>0 && ReadyDistrictCount()==DistrictStates.Num();
}

void FMapwarRoom::SendDistrict(int Peer) {
    if (District.Revision>0) Send(Peer,FString::Printf(TEXT("MAP %d %d %d %d %s"),
        District.Revision,int(District.Kind),EncodeCoordinate(District.Latitude),
        EncodeCoordinate(District.Longitude),*District.Fingerprint));
}

void FMapwarRoom::BroadcastDistrictStates() {
    if (District.Revision<=0) return;
    FString Message=FString::Printf(TEXT("MAPSEATS %d"),District.Revision);
    for (int Id=0;Id<=LastSeat;++Id) {
        const auto* State=DistrictStates.Find(Id);
        Message+=FString::Printf(TEXT(" %d"),State ? int(*State) : -1);
    }
    for (const auto& Pair : DistrictStates) if (Pair.Key!=0) Send(Pair.Key,Message);
}

void FMapwarRoom::SetHostDistrict(district::MapKind Kind,double Latitude,double Longitude,const FString& Fingerprint) {
    if (!Master || (Stage!=ERoomStage::Connecting && Stage!=ERoomStage::Lobby) || !IsFingerprint(Fingerprint) ||
        !FMath::IsFinite(Latitude) || FMath::Abs(Latitude)>85. || !FMath::IsFinite(Longitude) || FMath::Abs(Longitude)>180.) return;
    Latitude=EncodeCoordinate(Latitude)/CoordinateScale;
    Longitude=EncodeCoordinate(Longitude)/CoordinateScale;
    if (District.Revision>0 && District.Kind==Kind &&
        District.Latitude==Latitude && District.Longitude==Longitude &&
        District.Fingerprint.Equals(Fingerprint,ESearchCase::IgnoreCase)) return;
    ++District.Revision;
    District.Kind=Kind;
    District.Latitude=Latitude;
    District.Longitude=Longitude;
    District.Fingerprint=Fingerprint.ToLower();
    LocalDistrictStatus=ERoomDistrictState::Ready;
    DistrictStates.Add(0,LocalDistrictStatus);
    for (auto& Pair : DistrictStates) if (Pair.Key!=0) {
        Pair.Value=ERoomDistrictState::Loading;
        SendDistrict(Pair.Key);
    }
    BroadcastDistrictStates();
}

void FMapwarRoom::RetryDistrict(int Revision) {
    if (Master || Stage!=ERoomStage::Lobby || LocalId<=0 || Revision<=0 || Revision!=District.Revision ||
        LocalDistrictStatus==ERoomDistrictState::Ready) return;
    LocalDistrictStatus=ERoomDistrictState::Loading;
    Send(0,FString::Printf(TEXT("MAPSTATUS %d LOADING"),Revision));
}

void FMapwarRoom::ReportDistrict(int Revision,const FString& LoadedFingerprint) {
    if (Master || Stage!=ERoomStage::Lobby || LocalId<=0 || Revision<=0 || Revision!=District.Revision ||
        LocalDistrictStatus==ERoomDistrictState::Ready) return;
    const FString Fingerprint=IsFingerprint(LoadedFingerprint) ? LoadedFingerprint.ToLower() : TEXT("FAILED");
    LocalDistrictStatus=Fingerprint==District.Fingerprint ? ERoomDistrictState::Ready :
        Fingerprint==TEXT("FAILED") ? ERoomDistrictState::Failed : ERoomDistrictState::Mismatch;
    Send(0,FString::Printf(TEXT("MAPSTATUS %d %s"),Revision,*Fingerprint));
}

void FMapwarRoom::ReadDistrictMessage(int Peer,const TArray<FString>& W,district::Round& Game) {
    int Revision;
    if (W.Num()<2 || !Integer(W[1],Revision,MAX_int32) || Revision==0) return;
    if (Master) {
        auto* State=DistrictStates.Find(Peer);
        if (W[0]!=TEXT("MAPSTATUS") || W.Num()!=3 || Peer<=0 || !State || Revision!=District.Revision ||
            *State==ERoomDistrictState::Ready) return;
        ERoomDistrictState Next;
        if (W[2]==TEXT("LOADING")) Next=ERoomDistrictState::Loading;
        else if (W[2]==TEXT("FAILED")) Next=ERoomDistrictState::Failed;
        else if (IsFingerprint(W[2])) Next=W[2].Equals(District.Fingerprint,ESearchCase::IgnoreCase) ?
            ERoomDistrictState::Ready : ERoomDistrictState::Mismatch;
        else return;
        if (*State==Next) return;
        *State=Next;
        BroadcastDistrictStates();
        if (Next==ERoomDistrictState::Ready && Runners.Contains(Peer) && Stage==ERoomStage::Lobby) Snapshot(Game);
        if (Next==ERoomDistrictState::Ready && !Runners.Contains(Peer) && Stage!=ERoomStage::Results) {
            Runners.Add(Peer);
            if (Stage==ERoomStage::Playing) Spawn(Peer,Game);
            Snapshot(Game,true);
            BroadcastCharacters();
            if (Stage==ERoomStage::Playing) for (const auto& Shot : Game.projectiles) SendProjectile(Peer,Shot);
        }
        return;
    }
    if (Peer!=0 || LocalId<=0) return;
    if (W[0]==TEXT("MAP") && W.Num()==6 && Revision>District.Revision &&
        (Stage==ERoomStage::Connecting || Stage==ERoomStage::Lobby)) {
        int Kind,Lat,Lon;
        if (!Integer(W[2],Kind,int(district::fixedRooms.back())) || !LexTryParseString(Lat,*W[3]) || Lat < -850000000 || Lat > 850000000 ||
            !LexTryParseString(Lon,*W[4]) || Lon < -1800000000 || Lon > 1800000000 || !IsFingerprint(W[5])) return;
        District={Revision,static_cast<district::MapKind>(Kind),Lat/CoordinateScale,Lon/CoordinateScale,W[5].ToLower()};
        DistrictStates.Empty();
        LocalDistrictStatus=ERoomDistrictState::Loading;
        Stage=ERoomStage::Lobby;
        Game.screen=district::Screen::Map;
    } else if (W[0]==TEXT("MAPSEATS") && W.Num()==2+district::maxPlayers && Revision==District.Revision) {
        TMap<int,ERoomDistrictState> States;
        for (int Id=0;Id<=LastSeat;++Id) {
            int State;
            if (!LexTryParseString(State,*W[2+Id]) || State < -1 || State>int(ERoomDistrictState::Mismatch)) return;
            if (State>=0) States.Add(Id,static_cast<ERoomDistrictState>(State));
        }
        DistrictStates=MoveTemp(States);
    }
}

void FMapwarRoom::Spawn(int Id, district::Round& Map) {
    auto& R = Runners.FindOrAdd(Id);
    R = {};
    Map.pickupCounts[Id]={};
    R.Sim.setLoadout(SeatLoadouts[Id]);
    R.JoinedRoundAt=Now();
    Map.matchDetails[Id]={};
    if (Map.mode==district::Mode::Sabotage) {
        Map.battery.join(Id);
        R.Sim.player=Map.sabotageSpawn(Id);
        R.Sim.yaw=Map.sabotageSeatYaw(Id);
        // Joining an active match reserves a place in the next round.
        if (Stage==ERoomStage::Playing) R.Sim.health=0;
        return;
    }
    if (Map.mode==district::Mode::CaptureBattery) {
        Map.battery.join(Id);
        R.Sim.player=Map.batterySpawn(Id);
        R.Sim.face(Map.batteryBase(Map.battery.teams[Id]));
        return;
    }
    const auto center = Map.roadSpawn(SpawnEast, SpawnNorth);
    R.Sim.player = center;
    if (Map.mapKind==district::MapKind::OsakaExpo && Map.mode==district::Mode::Explore &&
        std::hypot(center.x-Map.mapStart.x,center.y-Map.mapStart.y)<8.f) R.Sim.face({325,-25,16});
    if (Id != 0) {
        if (Map.mode == district::Mode::FreeForAll) {
            district::Participants Occupied{};
            for (auto& Pair : Runners) if (Pair.Key != Id && (Stage == ERoomStage::Playing || Pair.Key < Id))
                Occupied[Pair.Key] = &Pair.Value.Sim;
            R.Sim.player = Map.arenaSpawn(Occupied);
            R.Sim.face(center);
        } else {
            R.Sim.player = Map.roadSpawn(SpawnEast+2*(Id%2),SpawnNorth+2*((Id+1)/2));
        }
    }
    if (Map.mapKind==district::MapKind::Apartment && Map.mode==district::Mode::Explore &&
        std::hypot(center.x-Map.mapStart.x,center.y-Map.mapStart.y)<5.f) R.Sim.face({0,-11.5f,20});
    if (Map.mapKind==district::MapKind::FountainGarden && Map.mode==district::Mode::Explore)
        R.Sim.face({0,3,4.7f});
}

void FMapwarRoom::BroadcastCharacters() {
    FString Msg=TEXT("V");
    for (int Index : SeatCharacters) Msg+=FString::Printf(TEXT(" %d"),Index);
    for (const auto& Pair : Runners) if (Pair.Key!=0) Send(Pair.Key,Msg);
}

void FMapwarRoom::SetPlayerName(const FString& name) {
    if (FPlayerProfiles::ValidName(name)) LocalName=TCHAR_TO_UTF8(*name);
}
const char* FMapwarRoom::PlayerName(int seat,bool online) const {
    if (seat<0 || seat>LastSeat) return "";
    if (!online) return seat==0 ? LocalName.c_str() : seat==1 ? "CPU 1" : "CPU 2";
    if (seat==LocalId) return LocalName.c_str();
    static constexpr const char* fallback[]={"マスター","プレイヤー 2","プレイヤー 3","プレイヤー 4","プレイヤー 5",
        "プレイヤー 6","プレイヤー 7","プレイヤー 8","プレイヤー 9","プレイヤー 10"};
    static_assert(UE_ARRAY_COUNT(fallback)==district::maxPlayers);
    return SeatNames[seat].empty() ? fallback[seat] : SeatNames[seat].c_str();
}
void FMapwarRoom::SetPlayerLevel(int level) {
    if (level==LocalLevel) return;
    LocalLevel=level;
    if (Stage!=ERoomStage::Lobby) return;
    if (Master) BroadcastLevels();
    else if (LocalId>0) Send(0,FString::Printf(TEXT("LEVEL %d"),level));
}
void FMapwarRoom::BroadcastLevels() {
    FString message=TEXT("LEVELS");
    for (int id=0;id<=LastSeat;++id) message+=FString::Printf(TEXT(" %d"),id==0 ? LocalLevel : SeatLevels[id]);
    for (const auto& peer:DistrictStates) if (peer.Key!=0) Send(peer.Key,message);
}
void FMapwarRoom::BroadcastNames() {
    FString message=TEXT("NAMES");
    for (int id=0;id<=LastSeat;++id) {
        const auto& name=id==0 ? LocalName : SeatNames[id];
        message+=TEXT(" ");
        message+=name.empty() ? TEXT("-") : FBase64::Encode(UTF8_TO_TCHAR(name.c_str()));
    }
    for (const auto& peer:DistrictStates) if (peer.Key!=0) Send(peer.Key,message);
}

void FMapwarRoom::SelectCharacter(int Index) {
    if (!playable::valid(Index)) return;
    SelectedCharacter=Index;
    if (Stage!=ERoomStage::Lobby) return;
    if (Master) {
        SeatCharacters[0]=Index;
        BroadcastCharacters();
    } else if (LocalId>0) Send(0,FString::Printf(TEXT("V %d"),Index));
}

void FMapwarRoom::SelectLoadout(const district::Loadout& Loadout) {
    if (Stage==ERoomStage::Playing || Stage==ERoomStage::Results) return;
    SelectedLoadout=Loadout;
    for (size_t slot=0;slot<SelectedLoadout.size();++slot)
        if (!district::weaponVariantAvailable(static_cast<district::Weapon>(slot),SelectedLoadout[slot]))
            SelectedLoadout[slot]=district::WeaponVariant::Starter;
    if (Stage!=ERoomStage::Lobby) return;
    if (Master) {
        SeatLoadouts[0]=SelectedLoadout;
        Runners.FindOrAdd(0).Sim.setLoadout(SelectedLoadout);
        BroadcastLoadouts();
        LastSnapshot=0;
    } else if (LocalId>0) {
        FString message=TEXT("LOADOUT");
        for (auto variant:SelectedLoadout) message+=FString::Printf(TEXT(" %d"),int(variant));
        Send(0,message);
    }
}

void FMapwarRoom::BroadcastLoadouts() {
    FString message=TEXT("LOADOUTS");
    SeatLoadouts[0]=SelectedLoadout;
    for (const auto& loadout:SeatLoadouts)
        for (auto variant:loadout) message+=FString::Printf(TEXT(" %d"),int(variant));
    for (const auto& peer:DistrictStates) if (peer.Key!=0) Send(peer.Key,message);
}

district::BatteryMatch FMapwarRoom::LobbyTeams() const {
    district::BatteryMatch match;
    for (const auto& seat:DistrictStates) {
        const auto choice=TeamChoices[seat.Key];
        if (choice!=ERoomTeam::Auto) match.teams[seat.Key]=choice==ERoomTeam::Red ? 0 : 1;
    }
    // Reserve explicit selections before balancing the remaining seats in a stable order.
    for (int id=0;id<=LastSeat;++id) if (HasDistrictSeat(id)) match.join(id);
    return match;
}

void FMapwarRoom::BroadcastTeamChoices() {
    FString msg=TEXT("TEAMS");
    for (auto choice:TeamChoices) msg+=FString::Printf(TEXT(" %d"),int(choice));
    for (const auto& seat:DistrictStates) if (seat.Key!=0) Send(seat.Key,msg);
}

void FMapwarRoom::SetTeamChoice(int Seat, ERoomTeam Team) {
    if (TeamChoices[Seat]==Team) return;
    TeamChoices[Seat]=Team;
    Notice.Empty();
    BroadcastTeamChoices();
}

void FMapwarRoom::SelectTeam(const district::Round& Game, ERoomTeam Team) {
    if (Stage!=ERoomStage::Lobby || !district::teamMode(Game.mode) || !HasDistrictSeat(LocalId)) return;
    if (Master) SetTeamChoice(LocalId,Team);
    else Send(0,FString::Printf(TEXT("TEAM %d %d"),RoundId,int(Team)));
}

void FMapwarRoom::SetLobbyRules(district::Round& Game, district::Mode Mode, int KillLimit) {
    if (!Master || Stage != ERoomStage::Lobby || !district::validKillLimit(KillLimit)) return;
    Game.mode = district::mapMode(Game.mapKind,Mode);
    Game.killLimit = KillLimit;
    Notice.Empty();
    Snapshot(Game);
}

void FMapwarRoom::ReturnToLobby(district::Round& Game) {
    if (!Master || Stage!=ERoomStage::Results) return;
    Stage=ERoomStage::Lobby;
    Game.screen=district::Screen::Map;
    Game.flying=false;
    Game.clearEffects();
    Game.battery={};
    Game.sabotage={};
    Notice.Empty();
    // Rebuild the lobby seats at neutral positions, including peers still loading the map.
    for (const auto& seat:DistrictStates) {
        auto& runner=Runners.FindOrAdd(seat.Key);
        runner={};
        runner.Sim.setLoadout(SeatLoadouts[seat.Key]);
    }
    BroadcastLoadouts();
    Snapshot(Game);
}

void FMapwarRoom::Start(district::Round& Game, float East, float North) {
    if (!Master || Stage != ERoomStage::Lobby) return;
    if (!DistrictsReady()) {
        Notice=TEXT("全員が同じ街を読み込むまでお待ちください");
        return;
    }
    Game.mode=district::mapMode(Game.mapKind,Game.mode);
    if (Game.battle() && Runners.Num() < 2) {
        Notice = TEXT("対戦には2人以上必要です。");
        return;
    }
    district::BatteryMatch battery;
    if (district::teamMode(Game.mode)) {
        battery=LobbyTeams();
        if (std::count(battery.teams.begin(),battery.teams.end(),0)==0 ||
            std::count(battery.teams.begin(),battery.teams.end(),1)==0) {
            Notice=TEXT("赤と青に1人以上必要です。参加チームを選び直してください");
            return;
        }
    }
    Notice.Empty();
    SpawnEast = East; SpawnNorth = North;
    ++RoundId;
    VoiceEvents.Reset();VoiceLastEvent={};
    FinalRows={};
    Views.Reset(); ViewId=FullViewId=MotionMask=0;
    Game.battery=battery;
    Game.sabotage={};
    SentElimination = SentImpact = ProbeSerial = 0;
    SentPickups.Reset();
    Latencies.Empty();
    if (Game.mode==district::Mode::FreeForAll)
        Game.prepareArena(Game.roadSpawn(East,North));
    BroadcastLoadouts();
    for (int Id=0; Id<district::maxPlayers; ++Id) if (Runners.Contains(Id)) Spawn(Id,Game);
    if (Game.mode==district::Mode::FreeForAll) {
        for (const auto& Pair : Runners) if (Pair.Key != 0) {
            Runners[0].Sim.face(Pair.Value.Sim.player);
            break;
        }
    }
    MenuOpen = false; Stage = ERoomStage::Playing;
    Deadline = Game.battle() ? Now()+district::ffaSeconds : 0.;
    Game.yaw = Runners[0].Sim.yaw; Game.pitch = Runners[0].Sim.pitch;
    Game.flash = Game.fireCooldown = Game.protection = Game.elapsed = 0;
    Game.clearEffects();
    if (Game.mode==district::Mode::Sabotage) {
        district::Participants players{};
        for (auto& seat:Runners) players[seat.Key]=&seat.Value.Sim;
        Game.beginSabotageRound(players);
        Deadline=Now()+Game.seconds;
        Game.yaw=Runners[0].Sim.yaw;
    }
    Snapshot(Game);
    UE_LOG(LogTemp, Display, TEXT("Room round %d started with %d players"), RoundId, Runners.Num());
}

static FString ImpactRecord(int round,const district::DamageImpact& hit) {
    FString event=FString::Printf(TEXT("H %d %d %d %d %.3f %.3f %.3f %.5f"),round,hit.serial,
        hit.attacker,hit.victim,hit.position.x,hit.position.y,hit.position.z,hit.bearing);
    if (hit.headshot) event+=TEXT(" 1");
    return event;
}

void FMapwarRoom::ExpediteImpacts(const district::Round& Game,int PreviousImpact) {
    if (Game.lastImpact==PreviousImpact) return;
    for (auto it=Game.impacts.rbegin();it!=Game.impacts.rend() && it->serial>PreviousImpact;++it) {
        const auto message=ImpactRecord(RoundId,*it);
        if (PredictingPeers.Contains(it->attacker)) Send(it->attacker,message,true);
        if (it->victim!=it->attacker && PredictingPeers.Contains(it->victim)) Send(it->victim,message,true);
    }
}

void FMapwarRoom::Fire(district::Round& Game, int Id, int Life, float Yaw, float Pitch,int View,int Move) {
    auto* R = Runners.Find(Id);
    if (!R || R->Sim.waitingToRespawn() || Stage != ERoomStage::Playing ||
        (Game.mode==district::Mode::Sabotage && !Game.sabotage.playing()) ||
        (Game.battle() && Now() >= Deadline) || Life != R->Sim.respawns) return;
    R->Sim.yaw = Yaw; R->Sim.pitch = Pitch;
    district::Participants Players{};
    for (auto& Pair : Runners) Players[Pair.Key] = &Pair.Value.Sim;
    const int OldShots = R->Sim.shots;
    const int previousImpact=Game.lastImpact;
    const FView* seen=View && !district::isLauncher(R->Sim.weapon) ?
        Views.FindByPredicate([View](const FView& v){return v.Id==View;}) : nullptr;
    if (seen && Now()-seen->Time<=.25) {
        std::array<district::Runner,district::maxPlayers> poses{};
        district::Participants historical{};
        for (const auto& entry:seen->Seats) {
            const int seat=entry.Key;
            const auto& pose=entry.Value;
            if (seat==Id || !Players[seat] || pose.Respawns!=Players[seat]->respawns ||
                !Players[seat]->canTakeDamage() || pose.Health<=0 || pose.Protection>0) continue;
            poses[seat].player=pose.Position;
            poses[seat].crouch=pose.Crouch;
            historical[seat]=&poses[seat];
        }
        Game.pulse(R->Sim,Players,R->HeavyHeld,&historical);
    } else Game.pulse(R->Sim,Players,R->HeavyHeld);
    if (R->Sim.shots == OldShots) return;
    if (Move) Send(Id,FString::Printf(TEXT("SHOT %d %d %d %d %d"),RoundId,Life,Move,R->Sim.shots,R->Sim.hits),true);
    ExpediteImpacts(Game,previousImpact);
    if (Id == LocalId) {
        Game.flash=district::pulseDuration; Game.shots=R->Sim.shots;
        Game.ammo=R->Sim.ammo; Game.heavySwing=R->Sim.heavySwing;
        Game.gatling=R->Sim.gatling;
        Game.accuracy=R->Sim.accuracy; Game.fireCooldown=R->Sim.fireCooldown;
    }
    if (district::isLauncher(R->Sim.weapon)) {
        const auto& Shot = Game.projectiles.back();
        for (const auto& Pair : Runners) if (Pair.Key!=0) SendProjectile(Pair.Key,Shot,Pair.Key==Id ? Move : 0);
    } else {
        const int Count = district::tracesPerShot(R->Sim.weapon,R->Sim.loadout[int(R->Sim.weapon)]);
        for (int i=0; i<Count; ++i) {
            const auto& Trail=Game.trails[Game.trails.size()-Count+i];
            const FString Event=FString::Printf(TEXT("T %d %d %.3f %.3f %.3f %.3f %.3f %.3f %d"),RoundId,Id,
                Trail.start.x,Trail.start.y,Trail.start.z,Trail.end.x,Trail.end.y,Trail.end.z,
                (Trail.audioPending ? 1 : 0)+(Trail.weapon==district::Weapon::Spade ? 2 : 0));
            for (const auto& Pair : Runners) if (Pair.Key!=0 && Pair.Key!=Id) Send(Pair.Key,Event);
        }
    }
    LastSnapshot = 0;
    if (Game.screen == district::Screen::Result) FinishRound(Game);
}

void FMapwarRoom::SendProjectile(int Peer,const district::ToyProjectile& Shot,int Move) {
    FString event=FString::Printf(TEXT("P %d %d %d %d %.9g %.9g %.9g %.9g %.9g %.9g %.9g"),RoundId,
        Shot.serial,Shot.owner,int(Shot.weapon),Shot.position.x,Shot.position.y,Shot.position.z,
        Shot.velocity.x,Shot.velocity.y,Shot.velocity.z,Shot.remaining);
    // An in-flight snapshot resumes the same fixed tick, hull orientation and rotation.
    if (Shot.weapon==district::Weapon::Grenade && (Shot.age>0 || Shot.fuseRunning() || Shot.body.remainder>0)) {
        const auto& body=Shot.body;
        event+=FString::Printf(TEXT(" %.9g %d %d %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g"),
            FMath::Max(.00001f,Shot.fuse),Shot.bounces,int(Shot.resting),body.rotation.xyz.x,body.rotation.xyz.y,
            body.rotation.xyz.z,body.rotation.w,body.spin.x,body.spin.y,body.spin.z,body.remainder);
    }
    if (Shot.variant!=district::WeaponVariant::Starter) event+=FString::Printf(TEXT(" %d"),int(Shot.variant));
    if (Move) event=FString::Printf(TEXT("OWN %d %d "),Shot.ownerLife,Move)+event;
    Send(Peer,event);
}

void FMapwarRoom::Controls(district::Round& Game, float Forward, float Right, bool Sprint, bool Pulse,
                           bool JumpPressed, bool Crouch, int WeaponSlot, bool ToggleFlight, bool Ascend,bool Zoom,bool Heavy,bool Reload,float Dt) {
    CSV_SCOPED_TIMING_STAT(MapwarRoom,Controls);
    if (Stage != ERoomStage::Playing || LocalId < 0 || Game.waitingToRespawn() ||
        (Game.mode==district::Mode::Sabotage && (!Game.sabotage.playing() || (Master && Now()>=Deadline)))) return;
    Game.yaw = FMath::UnwindRadians(Game.yaw);
    const bool SelectWeapon = WeaponSlot >= 0 && WeaponSlot < int(district::weapons.size());
    const auto selected=SelectWeapon ? static_cast<district::Weapon>(WeaponSlot) : Game.weapon;
    Heavy = Heavy && selected==district::Weapon::Spade;
    Pulse = Pulse || Heavy;
    if (Prediction && !Master) {
        const int flags=int(Sprint) | (int(Crouch)<<1) | (int(JumpPressed)<<2) | (int(ToggleFlight)<<3) |
            (int(Ascend)<<4) | (int(Zoom)<<5) | (int(Pulse)<<6) | (int(Heavy)<<7) | (int(Reload)<<8);
        Predict(Game,Dt,Forward,Right,flags,SelectWeapon ? WeaponSlot+1 : 0);
        return;
    }
    if (Master) {
        auto& R = Runners[0];
        if (ToggleFlight && Game.mode == district::Mode::Explore) {
            R.Sim.setFlight(Game,!R.Sim.flying);
            LastSnapshot = 0;
        }
        R.Zoom=Zoom;R.LocalTrigger=Pulse;R.HeavyHeld=Heavy;
        R.Ascend = R.Sim.flying && Ascend;
        R.Forward = Forward; R.Right = Right; R.Sprint = Sprint; R.Crouch = Crouch;
        R.Sim.yaw = Game.yaw; R.Sim.pitch = Game.pitch; R.LastInput = Now();
        if (SelectWeapon) {
            R.Sim.equip(static_cast<district::Weapon>(WeaponSlot));
            Game.weapon=R.Sim.weapon;
            Game.previousWeapon=R.Sim.previousWeapon;
            Game.ammo=R.Sim.ammo;
            Game.drawRemaining=R.Sim.drawRemaining;
            Game.fireCooldown=R.Sim.fireCooldown;
            Game.spinning=R.Sim.spinning;
            Game.gatling=R.Sim.gatling;
            Game.accuracy=R.Sim.accuracy;
        }
        R.Sim.trackScope(Zoom,0);
        if (Reload) R.Sim.reload(R.Sim.weapon);
        if (JumpPressed) R.Sim.jump();
        if (!Pulse) R.Sim.spinning=false;
        if (Pulse) Fire(Game, 0, Game.respawns, Game.yaw, Game.pitch);
    } else {
        if (Game.mode == district::Mode::Explore) {
            // Keep the requested mode across snapshots while the host processes ordered toggles.
            if (ToggleFlight) FlightRequested = !FlightRequested;
            const bool Rise = FlightRequested && Ascend;
            if (ToggleFlight || Rise != LastAscend) {
                Send(0,FString::Printf(TEXT("FLY %d %d %d %d"),RoundId,Game.respawns,int(FlightRequested),int(Rise)));
                LastAscend = Rise;
            }
        }
        if (Zoom!=LastZoom) {
            Send(0,FString::Printf(TEXT("ZOOM %d %d %d"),RoundId,Game.respawns,int(Zoom)));
            LastZoom=Zoom;
        }
        if (SelectWeapon) Send(0,FString::Printf(TEXT("W %d %d %d"),RoundId,Game.respawns,WeaponSlot));
        if (SelectWeapon) Game.equip(selected);
        Game.trackScope(Zoom,Dt);
        if (Reload) {
            Game.reload(selected);
            Send(0,FString::Printf(TEXT("RELOAD %d %d %d"),RoundId,Game.respawns,int(selected)));
        }
        const FIntVector movement(FMath::RoundToInt(Forward),FMath::RoundToInt(Right),int(Sprint) | (int(Crouch)<<1));
        const bool aiming=Game.yaw!=LastYaw || Game.pitch!=LastPitch;
        const double now=Now();
        // Send press/release edges immediately. Unchanged controls only need to keep
        // the host's 450 ms input timeout alive; active aiming keeps its normal rate.
        if (movement!=LastMovement || Heavy!=LastHeavy || Pulse!=LastTrigger || JumpPressed || SelectWeapon ||
            now-LastSent >= (aiming ? 1./MoveHz : .15)) {
            FString Input = FString::Printf(TEXT("I %d %d %d %d %d %.5f %.5f %d %d"),
                RoundId, Game.respawns, movement.X, movement.Y, int(Sprint), Game.yaw, Game.pitch, int(Crouch), Heavy ? 2 : int(Pulse));
            Send(0, Input);
            LastSent=now; LastMovement=movement; LastYaw=Game.yaw; LastPitch=Game.pitch;
            LastTrigger = Pulse;LastHeavy=Heavy;
        }
        if (JumpPressed) Send(0, FString::Printf(TEXT("J %d %d"), RoundId, Game.respawns));
        if (!Pulse) Game.spinning=false;
        if (Pulse && Game.readyToFire()) {
            const auto weapon=Game.weapon;
            Game.startShot(weapon,Heavy);
            if (district::isLauncher(weapon)) return;
            // Display the local shot immediately using the same aim test against the visible seats.
            std::array<district::Runner,district::maxPlayers> Targets{};
            district::Participants Players{};
            for (const auto& Pair : Seats) if (Pair.Key != LocalId) {
                auto& Target = Targets[Pair.Key];
                Target.player = Pair.Value.Position;
                Target.crouch = Pair.Value.Crouch;
                Target.protection = Pair.Value.Protection;
                Target.health = Pair.Value.Health;
                Players[Pair.Key] = &Target;
            }
            auto Shooter = static_cast<const district::Runner&>(Game);
            Shooter.weapon = weapon;
            Game.traceWeapon(LocalId,Shooter,Players);
        }
    }
}

void FMapwarRoom::Command(district::Round& Game, int Peer, const TArray<FString>& W) {
    auto* R = Runners.Find(Peer);
    int Round, Life, Sprint, Crouch, Trigger, WeaponSlot;
    float Forward, Right, Yaw, Pitch;
    if (!R || Stage != ERoomStage::Playing || W.Num() < 3 || !Integer(W[1], Round, MAX_int32) || Round != RoundId) return;
    if (W[0]==TEXT("A") && W.Num()==3) {
        int Serial;
        if (Integer(W[2],Serial,ProbeSerial) && Serial>R->LastPong && ProbeSerial-Serial<UE_ARRAY_COUNT(ProbeTimes)) {
            R->LastPong=Serial;
            Latencies.Add(Peer,FMath::RoundToInt((Now()-ProbeTimes[Serial%UE_ARRAY_COUNT(ProbeTimes)])*1000.));
        }
        return;
    }
    if (!Integer(W[2], Life, MAX_int32) || Life != R->Sim.respawns || R->Sim.waitingToRespawn() ||
        (Game.mode==district::Mode::Sabotage && (!Game.sabotage.playing() || Now()>=Deadline))) return;
    if (PredictingPeers.Contains(Peer)) {
        if (W[0]==TEXT("MOVES")) ReadMoves(Game,Peer,*R,W);
        return;
    }
    if (W[0]==TEXT("ZOOM") && W.Num()==4) {
        int Value;
        if (Integer(W[3],Value,1)) { R->Zoom=Value!=0; R->Sim.trackScope(R->Zoom,0); }
        return;
    }
    if (W[0] == TEXT("I") && W.Num() == 10 && Number(W[3], Forward, 1) && Number(W[4], Right, 1) &&
        Integer(W[5], Sprint, 1) && Number(W[6], Yaw, 3.15f) && Number(W[7], Pitch, 1.5f) &&
        Integer(W[8],Crouch,1) && Integer(W[9],Trigger,2)) {
        if (Trigger==2 && R->Sim.weapon!=district::Weapon::Spade) return;
        if (bool(Trigger)!=(R->TriggerLife==Life)) R->LastAmmo.Reset();
        R->HeavyHeld=Trigger==2;
        if (R->Forward!=Forward || R->Right!=Right || R->Sprint!=bool(Sprint) || R->Crouch!=bool(Crouch))
            LastSnapshot=0; // Publish the first simulated frame of the new movement.
        R->Forward = Forward; R->Right = Right; R->Sprint = Sprint != 0; R->Crouch = Crouch != 0;
        R->Sim.yaw = Yaw; R->Sim.pitch = Pitch; R->LastInput = Now();
        if (!Trigger) R->Sim.spinning=false;
        if (Trigger && R->TriggerLife != Life) Fire(Game,Peer,Life,Yaw,Pitch);
        R->TriggerLife = Trigger ? Life : -1;
    } else if (W[0]==TEXT("RELOAD") && W.Num()==4 && Integer(W[3],WeaponSlot,int(district::weapons.size())-1) && WeaponSlot==int(R->Sim.weapon)) {
        R->Sim.reload(R->Sim.weapon);
    } else if (W[0] == TEXT("J") && W.Num() == 3) {
        R->Sim.jump();
    } else if (W[0] == TEXT("FLY") && W.Num() == 5 && Game.mode == district::Mode::Explore) {
        int Enabled, Ascend;
        if (!Integer(W[3],Enabled,1) || !Integer(W[4],Ascend,1)) return;
        if (R->Sim.flying != bool(Enabled)) {
            R->Sim.setFlight(Game,Enabled!=0);
            LastSnapshot=0;
        }
        R->Ascend = R->Sim.flying && Ascend!=0;
        R->LastInput = Now();
    } else if (W[0] == TEXT("W") && W.Num() == 4 &&
               Integer(W[3],WeaponSlot,int(district::weapons.size())-1)) {
        const auto Next=static_cast<district::Weapon>(WeaponSlot);
        if (Next!=R->Sim.weapon) {
            R->Sim.equip(Next);
            // The input following a switch carries the trigger and aim for the new weapon.
            R->TriggerLife=-1;
        }
        LastSnapshot = 0;
    }
}

int FMapwarRoom::RecordView(double time) {
    Views.RemoveAll([time](const FView& v){return time-v.Time>.25;});
    Views.Add({++ViewId,time,Seats});
    return ViewId;
}

void FMapwarRoom::PublishMovement(district::Round& Game) {
    int changed=0;
    for (const auto& pair:Runners) {
        const auto& sim=pair.Value.Sim;
        auto* seat=Seats.Find(pair.Key);
        if (!seat || seat->Respawns!=sim.respawns || seat->Health!=sim.health) {
            Snapshot(Game); // A new seat, life or damage needs the complete reliable state.
            return;
        }
        if (seat->Position.x!=sim.player.x || seat->Position.y!=sim.player.y || seat->Position.z!=sim.player.z ||
            seat->Yaw!=sim.yaw || seat->Crouch!=sim.crouch) {
            seat->Position=sim.player; seat->Yaw=sim.yaw; seat->Crouch=sim.crouch;
            changed|=1<<pair.Key;
        }
        seat->Protection=sim.protection;
    }
    if (!changed || MotionPeers.IsEmpty() || !FullViewId || !UseCombatDatagrams) return;
    MotionMask|=changed;
    // Every row is absolute. Include all movers since the last reliable view so a
    // later datagram repairs a lost one, even when a player has since stopped.
    FString msg=FString::Printf(TEXT("MOTION %d %d %d"),RoundId,FullViewId,RecordView(Now()));
    for (const auto& pair:Seats) if (MotionMask & (1<<pair.Key)) {
        const auto& s=pair.Value;
        msg.Appendf(TEXT(" %d %.3f %.3f %.3f %.4f %.3f"),pair.Key,s.Position.x,s.Position.y,s.Position.z,s.Yaw,s.Crouch);
    }
    for (int peer:MotionPeers) Send(peer,msg,true);
}

void FMapwarRoom::ApplyMovement(const TArray<FString>& w,const district::Round& game) {
    int round,base,view;
    if (Stage!=ERoomStage::Playing || w.Num()<10 || w.Num()>4+6*district::maxPlayers || (w.Num()-4)%6 ||
        !Integer(w[1],round,MAX_int32) || round!=RoundId || !Integer(w[2],base,MAX_int32) || !base || base<FullViewId ||
        !Integer(w[3],view,MAX_int32) || view<=ViewId || view<=base) return;
    if (base>FullViewId) {
        // QUIC datagrams can beat the reliable baseline. Keep only the freshest one.
        if (view>PendingMotionId) { PendingMotion=w; PendingMotionId=view; }
        return;
    }
    struct FRow {int Id; district::Point Position; float Yaw,Crouch;};
    TArray<FRow,TInlineAllocator<district::maxPlayers>> rows;
    int mask=0;
    for (int i=4;i<w.Num();i+=6) {
        FRow row{};
        if (!Integer(w[i],row.Id,LastSeat) || !Seats.Contains(row.Id) || (mask & (1<<row.Id)) ||
            !Number(w[i+1],row.Position.x,game.worldExtent()+1) || !Number(w[i+2],row.Position.y,game.worldExtent()+1) ||
            !Number(w[i+3],row.Position.z,1000) || !Number(w[i+4],row.Yaw,3.2f) ||
            !Number(w[i+5],row.Crouch,1) || row.Crouch<0) return;
        mask|=1<<row.Id;
        rows.Add(row);
    }
    for (const auto& row:rows) {
        auto& seat=Seats[row.Id];
        seat.Position=row.Position; seat.Yaw=row.Yaw; seat.Crouch=row.Crouch;
    }
    ViewId=view; // Shots reference the exact remote positions displayed by this client.
}

void FMapwarRoom::Snapshot(district::Round& Game, bool NewSeat, bool Periodic) {
    CSV_SCOPED_TIMING_STAT(MapwarRoom,BuildSnapshot);
    const int Phase = Stage == ERoomStage::Playing ? 1 : Stage == ERoomStage::Results ? 2 : 0;
    const float Remaining = Phase == 1 && Game.battle() ?
        float(FMath::Clamp(Deadline-Now(),0.,double(district::ffaSeconds))) : Phase == 2 ? Game.seconds : 0.f;
    if (Phase==2) SendResultDetails();
    FString seatRows;
    const bool batteryRound=Phase && Game.mode==district::Mode::CaptureBattery;
    const bool sabotageRound=Phase && Game.mode==district::Mode::Sabotage;
    if (batteryRound || sabotageRound) {
        int blue=0;
        for (int id=0;id<district::maxPlayers;++id) if (Game.battery.teams[id]==1) blue|=1<<id;
        seatRows=FString::Printf(TEXT(" %d"),blue);
    }
    if (sabotageRound) {
        seatRows+=FString::Printf(TEXT(" %d %d %d %d"),Game.sabotage.wins[0],Game.sabotage.wins[1],
            Game.sabotage.round,Game.sabotage.winner+2);
    } else if (batteryRound) {
        seatRows+=FString::Printf(TEXT(" %d %d"),Game.battery.captures[0],Game.battery.captures[1]);
        for (const auto& cell:Game.battery.cells)
            seatRows+=FString::Printf(TEXT(" %d %d %.3f %.3f %.3f"),int(cell.place),cell.carrier+1,cell.drop.x,cell.drop.y,cell.drop.z);
    }
    FString pose=FString::Printf(TEXT("POSE %d"),RoundId);
    Seats.Empty();
    int FlyingSeats = 0;
    for (auto& Pair : Runners) {
        const auto& V = Pair.Value.Sim;
        if (V.flying) FlyingSeats |= 1 << Pair.Key;
        const auto& r=Pair.Value;
        const bool trigger=Pair.Key==0 ? r.LocalTrigger : r.TriggerLife==V.respawns;
        const int bits=int(trigger) | (int(V.rifleScoped())<<1) | (int(V.spinning)<<2) | (int(V.usedAirJump)<<3) |
                       (int(r.Sprint)<<4) | (int(V.airborne)<<5) | (V.hitSide<<6) | (int(V.heavySwing)<<8);
        Seats.Add(Pair.Key,{V.player,V.yaw,V.hits,V.shots,V.crouch,V.respawns,V.health,V.score,V.weapon,V.protection,V.flying,bits,V.pitch,true,V.deathCameraSeat,float(V.respawnRemaining)});
        pose+=FString::Printf(TEXT(" %d %d %d %d"),Pair.Key,V.respawns,bits,90+FMath::RoundToInt(FMath::RadiansToDegrees(V.pitch)));
        seatRows += FString::Printf(TEXT(" %d %.3f %.3f %.3f %.4f %d %d %.3f %d %d %d %d %.3f"), Pair.Key, V.player.x,
            V.player.y,V.player.z,V.yaw,V.hits,V.shots,V.crouch,V.respawns,V.health,V.score,int(V.weapon),V.protection);
        if (batteryRound) seatRows+=FString::Printf(TEXT(" %d %d"),V.deathCameraSeat+1,int(FMath::CeilToInt(V.respawnRemaining*10)));
        if (sabotageRound) seatRows+=FString::Printf(TEXT(" %d"),V.deathCameraSeat+1);
    }
    // Repeating the same ten seats at 20 Hz queues seconds of stale data ahead of hit events on a relay.
    const int clockSecond=FMath::CeilToInt(Remaining);
    const bool exploreHeartbeat=Game.mode==district::Mode::Explore && Now()-LastStateSent>=.25;
    if (!Periodic || MotionMask || exploreHeartbeat || seatRows!=LastSeatRows || clockSecond!=LastClockSecond) {
        const FString msg=FString::Printf(TEXT("S %d %d %d %.3f %d"),RoundId,Phase,int(Game.mode),Remaining,Game.killLimit)+seatRows;
        FString predicted;
        if (Phase==1 && PredictingPeers.Num()) {
            FullViewId=RecordView(Now());
            predicted=FString::Printf(TEXT("VIEW %d "),FullViewId)+msg;
        }
        MotionMask=0;
        // Stage the scanner before the snapshot that commits it on the guest. A
        // joining player then receives the current objective and seats in one frame.
        // Older factory clients can ignore the record and use the original layout.
        FString scanner;
        if (sabotageRound && (NewSeat || Phase==2 || ScannerGeneration!=RoundId || ScannerState!=Game.sabotage.scanner)) {
            ScannerGeneration=RoundId; ScannerState=Game.sabotage.scanner;
            scanner=FString::Printf(TEXT("SCANNER %d %d"),RoundId,ScannerState+2);
        }
        for (const auto& pair:Runners) if (pair.Key!=0) {
            if (!scanner.IsEmpty()) Send(pair.Key,scanner);
            Send(pair.Key,!predicted.IsEmpty() && PredictingPeers.Contains(pair.Key) ? predicted : msg);
        }
        LastSeatRows=MoveTemp(seatRows);
        LastStateSent=Now();
        LastClockSecond=clockSecond;
    }
    if (Phase==1 && (NewSeat || pose!=LastPose)) {
        for (const auto& pair:Runners) if (pair.Key!=0) Send(pair.Key,pose);
        LastPose=pose;
    }
    if (Phase==1 && Game.battle()) {
        auto broadcast=[&](const FString& msg) {
            for (const auto& pair:Runners) if (pair.Key!=0) Send(pair.Key,msg);
        };
        for (auto it=SentPickups.CreateIterator();it;++it) {
            if (Game.pickups.count(*it)) continue;
            broadcast(FString::Printf(TEXT("ITEM %d %d"),RoundId,*it));
            it.RemoveCurrent();
        }
        for (const auto& [id,item]:Game.pickups) {
            if (!NewSeat && SentPickups.Contains(id)) continue;
            broadcast(FString::Printf(TEXT("ITEM %d %d %d %.3f %.3f %.3f"),RoundId,id,int(item.kind),
                item.position.x,item.position.y,item.position.z));
            SentPickups.Add(id);
        }
    }
    if (Phase) for (auto& pair:Runners) {
        if (pair.Key==0) continue;
        const auto& supply=Game.pickupCounts[pair.Key];
        if (Game.battle() && supply!=pair.Value.LastSupply) {
            Send(pair.Key,FString::Printf(TEXT("SUPPLY %d %d %d"),RoundId,supply[0],supply[1]));
            pair.Value.LastSupply=supply;
        }
        if (Phase!=1) continue;
        if (PredictingPeers.Contains(pair.Key)) { SendCorrection(pair.Key,pair.Value); continue; }
        const auto& sim=pair.Value.Sim;
        FString msg=FString::Printf(TEXT("AMMO %d %d"),RoundId,sim.respawns);
        for (size_t i=1;i<sim.ammo.size();++i) {
            const auto& mag=sim.ammo[i];
            msg+=FString::Printf(TEXT(" %d %d %d"),mag.loaded,mag.reserve,FMath::CeilToInt(mag.reloading*10));
        }
        if (NewSeat || msg!=pair.Value.LastAmmo) {
            Send(pair.Key,msg);
            pair.Value.LastAmmo=MoveTemp(msg);
        }
    }
    // Send changed flight flags after the normal snapshot, including for a new observer mid-flight.
    if (Game.mode == district::Mode::Explore && Phase == 1 && (FlyingSeats != FlightMask || (NewSeat && FlyingSeats))) {
        const FString Flight = FString::Printf(TEXT("FLIGHT %d %d"),RoundId,FlyingSeats);
        for (const auto& Pair : Runners) if (Pair.Key != 0) Send(Pair.Key,Flight);
    }
    FlightMask = FlyingSeats;
    for (const auto& hit : Game.impacts) if (Phase && hit.serial>SentImpact) {
        const auto event=ImpactRecord(RoundId,hit);
        for (const auto& pair:Runners) if (pair.Key!=0) Send(pair.Key,event);
        SentImpact=hit.serial;
    }
    for (const auto& E : Game.eliminations) if (Phase && E.serial>SentElimination) {
        const FString Event=FString::Printf(TEXT("K %d %d %d %d %d %d %d"),RoundId,E.serial,E.killer,E.victim,
            int(E.weapon),int(E.headshot),E.lifeKills);
        for (const auto& Pair : Runners) if (Pair.Key!=0) {
            // Named peers understand the held weapon and a trailing hazard flag. Older peers keep the original kill feed.
            if (SeatNames[Pair.Key].empty() || E.victimWeapon<0) Send(Pair.Key,Event);
            else Send(Pair.Key,Event+FString::Printf(TEXT(" %d"),E.victimWeapon)+(E.hazard ? TEXT(" 1") : TEXT("")));
        }
        SentElimination=E.serial;
    }
    if (Phase && Runners.Contains(0)) {
        const auto& Me = Runners[0].Sim;
        if (Game.respawns != Me.respawns || (Game.waitingToRespawn() && Me.health>0)) { Game.yaw = Me.yaw; Game.pitch = Me.pitch; }
        Game.player = Me.player; Game.seconds = Remaining; Game.crouch = Me.crouch;
        Game.flying = Me.flying;
        Game.airborne=Me.airborne;Game.usedAirJump=Me.usedAirJump;Game.spinning=Me.spinning;
        Game.gatling=Me.gatling;
        Game.accuracy=Me.accuracy; Game.fireCooldown=Me.fireCooldown;
        Game.verticalSpeed=Me.verticalSpeed;Game.hitSide=Me.hitSide;
        Game.hits = Me.hits; Game.shots = Me.shots; Game.respawns = Me.respawns; Game.protection = Me.protection;
        Game.deathCameraSeat=Me.deathCameraSeat; Game.respawnRemaining=Me.respawnRemaining;
        Game.health = Me.health; Game.score = Me.score; Game.weapon = Me.weapon;
        Game.previousWeapon=Me.previousWeapon;
        Game.loadout=Me.loadout;
        Game.drawRemaining = Me.drawRemaining;Game.ammo=Me.ammo;Game.heavySwing=Me.heavySwing;
        Game.screen = Phase == 2 ? district::Screen::Result : MenuOpen ? district::Screen::Pause : district::Screen::Play;
    }
    LastSnapshot = Now();
    if (Phase==2 && OnResults) OnResults();
}

bool FMapwarRoom::ApplySnapshot(const TArray<FString>& W, district::Round& Game) {
    CSV_SCOPED_TIMING_STAT(MapwarRoom,ApplySnapshot);
    constexpr int BaseStride=13;
    int Header=6;
    int NextRound, Phase, Mode, KillLimit;
    float Seconds;
    if (W.Num() < Header+BaseStride ||
        !Integer(W[1], NextRound, MAX_int32) || !Integer(W[2], Phase, 2) || !Integer(W[3], Mode, int(district::Mode::Sabotage)) ||
        !Number(W[4], Seconds, district::ffaSeconds) || Seconds < 0 ||
        !Integer(W[5], KillLimit, district::killLimits.back()) || !district::validKillLimit(KillLimit)) return false;
    const bool batteryRound=Phase && Mode==int(district::Mode::CaptureBattery);
    const bool sabotageRound=Phase && Mode==int(district::Mode::Sabotage);
    const int Stride=BaseStride+(batteryRound ? 2 : sabotageRound ? 1 : 0);
    district::BatteryMatch battery;
    district::SabotageMatch sabotage;
    int blue=0;
    if (batteryRound) {
        if (!district::supportsTeamMode(District.Kind,district::Mode::CaptureBattery) || W.Num()<19+Stride ||
            !Integer(W[6],blue,(1<<district::maxPlayers)-1) ||
            !Integer(W[7],battery.captures[0],battery.target) || !Integer(W[8],battery.captures[1],battery.target)) return false;
        Header=19;
        for (int side=0;side<2;++side) {
            auto& cell=battery.cells[side];
            const int k=9+5*side;
            int place,carrier;
            if (!Integer(W[k],place,2) || !Integer(W[k+1],carrier,district::maxPlayers) ||
                !Number(W[k+2],cell.drop.x,Game.worldExtent()) || !Number(W[k+3],cell.drop.y,Game.worldExtent()) ||
                !Number(W[k+4],cell.drop.z,1000) || ((place==int(district::BatteryPlace::Carried))!=(carrier>0))) return false;
            cell.place=static_cast<district::BatteryPlace>(place);
            cell.carrier=carrier-1;
        }
    } else if (sabotageRound) {
        Header=11;
        int outcome;
        if (!district::supportsTeamMode(District.Kind,district::Mode::Sabotage) || W.Num()<Header+Stride ||
            !Integer(W[6],blue,(1<<district::maxPlayers)-1) ||
            !Integer(W[7],sabotage.wins[0],sabotage.target) || !Integer(W[8],sabotage.wins[1],sabotage.target) ||
            !Integer(W[9],sabotage.round,MAX_int32) || sabotage.round<1 || !Integer(W[10],outcome,3)) return false;
        sabotage.winner=outcome-2;
        if (Seconds>float(sabotage.playing() ? sabotage.roundSeconds : sabotage.intermissionSeconds) ||
            (Phase==2 && sabotage.playing())) return false;
    }
    if (W.Num()>Header+district::maxPlayers*Stride || (W.Num()-Header)%Stride) return false;
    const bool NewRound = NextRound != RoundId || Stage == ERoomStage::Connecting || Stage == ERoomStage::Lobby;
    const bool NextLeg=NewRound && Stage==ERoomStage::Playing && sabotageRound &&
        Game.mode==district::Mode::Sabotage && sabotage.round>Game.sabotage.round;
    if (sabotageRound && ScannerGeneration==NextRound) sabotage.scanner=ScannerState;
    const bool intermission=sabotageRound && !sabotage.playing();
    const int SnapshotFlights=(!NewRound && Phase==1 && Mode==int(district::Mode::Explore)) ? FlightMask : 0;
    TMap<int,FRoomSeat> Received;
    for (int I = Header; I < W.Num(); I += Stride) {
        int Id, WeaponSlot;
        FRoomSeat Seat;
        if (!Integer(W[I], Id, LastSeat) || Received.Contains(Id) || !Number(W[I+1], Seat.Position.x,Game.worldExtent()+1) ||
            !Number(W[I+2], Seat.Position.y,Game.worldExtent()+1) || !Number(W[I+3], Seat.Position.z, 1000) ||
            !Number(W[I+4], Seat.Yaw, 3.2f) || !Integer(W[I+5], Seat.Hits, MAX_int32) ||
            !Integer(W[I+6], Seat.Shots, MAX_int32) || !Number(W[I+7],Seat.Crouch,1) || Seat.Crouch < 0 ||
            !Integer(W[I+8],Seat.Respawns,MAX_int32) || !Integer(W[I+9],Seat.Health,district::maxHealth) ||
            !Integer(W[I+10],Seat.Score,MAX_int32) || !Integer(W[I+11],WeaponSlot,int(district::weapons.size())-1) ||
            !Number(W[I+12],Seat.Protection,district::spawnProtectionSeconds) || Seat.Protection < 0) return false;
        Seat.Weapon = static_cast<district::Weapon>(WeaponSlot);
        Seat.Flying=(SnapshotFlights & (1<<Id))!=0;
        if (const auto* old=Seats.Find(Id); !NewRound && old && old->Respawns==Seat.Respawns) {
            Seat.PoseBits=old->PoseBits;Seat.AimPitch=old->AimPitch;Seat.HasPose=old->HasPose;
        }
        if (batteryRound) {
            int camera, tenths;
            if (!Integer(W[I+13],camera,district::maxPlayers) || !Integer(W[I+14],tenths,int(district::batteryRespawnSeconds*10)) ||
                ((Seat.Health==0)!=(tenths>0)) || (Seat.Health>0 && camera!=0)) return false;
            Seat.DeathCameraSeat=camera-1;
            Seat.RespawnRemaining=tenths*.1f;
        } else if (sabotageRound) {
            int camera;
            if (!Integer(W[I+13],camera,district::maxPlayers) || (Seat.Health>0 && camera)) return false;
            Seat.DeathCameraSeat=camera-1;
        }
        if (batteryRound || sabotageRound) battery.teams[Id]=(blue>>Id)&1;
        Received.Add(Id, Seat);
    }
    if (!Received.Contains(0) || !Received.Contains(LocalId) || (Phase!=0 && !LocalDistrictReady())) return false;
    if (batteryRound) {
        for (int side=0;side<2;++side) {
            const int id=battery.cells[side].carrier;
            if (id>=0 && (!Received.Contains(id) || battery.teams[id]!=1-side)) return false;
        }
    }
    if (batteryRound && !NewRound) {
        for (int side=0;side<2;++side) if (battery.captures[side]>Game.battery.captures[side])
            Game.captureEffect[side]=district::Round::captureEffectDuration;
    }
    if (NextLeg) Game.beginSabotageRound({});
    if (intermission && Game.sabotage.playing()) ResetMoves();
    Game.battery=battery;
    Game.sabotage=sabotage;
    FlightMask=SnapshotFlights;
    for (auto It=Latencies.CreateIterator();It;++It) if (!Received.Contains(It.Key())) It.RemoveCurrent();
    Seats = MoveTemp(Received);
    const bool returnedToLobby=Phase==0 && Stage!=ERoomStage::Lobby;
    Stage = Phase == 1 ? ERoomStage::Playing : Phase == 2 ? ERoomStage::Results : ERoomStage::Lobby;
    Game.mode = district::mapMode(District.Kind,static_cast<district::Mode>(Mode));
    Game.killLimit = KillLimit;
    RoundId = NextRound;
    if (Phase == 0) {
        Game.pickups.clear(); Game.flying=false; Game.screen = district::Screen::Map;
        if (returnedToLobby) SelectLoadout(SelectedLoadout);
        return true;
    }
    const auto& Me = Seats[LocalId];
    const bool spawn=NewRound || Game.respawns != Me.Respawns || (Game.waitingToRespawn() && Me.Health>0);
    if (spawn) {
        ResetMoves();
        LocalShots=Me.Shots;
        Game.projectiles.erase(std::remove_if(Game.projectiles.begin(),Game.projectiles.end(),
            [](const district::ToyProjectile& shot){return shot.serial<0;}),Game.projectiles.end());
        Game.yaw = Me.Yaw; Game.pitch = 0;
        // Within a life, this seat selects its own weapon over the ordered input stream.
        // An older snapshot may still show the slot used before the latest local switch.
        if (NewRound || Game.weapon!=Me.Weapon) Game.previousWeapon.reset();
        Game.weapon = Me.Weapon;
        Game.setLoadout(SeatLoadouts[LocalId]);Game.heavySwing=false;LastHeavy=false;
        Game.drawRemaining = 0;
        Game.fireCooldown = 0; Game.spinning=false; Game.gatling={}; Game.accuracy={};
        LastTrigger = false;
        LastSent=0;
        LastZoom=false;
        FlightRequested = LastAscend = false;
    }
    if (NewRound) {
        Game.flash=0;
        if (!NextLeg) {
            MenuOpen=false; FinalRows={}; Game.elapsed=0; Game.clearEffects(); Latencies.Empty();
            Game.pickupCounts[LocalId]={-1,-1}; // Wait for the host's initial supply totals.
        }
    }
    Game.seconds = Seconds;
    if (!Prediction || spawn || Me.Health<=0 || Phase!=1 || intermission) {
        Game.player=Me.Position; Game.crouch=Me.Crouch; Game.flying=Me.Flying;
    }
    Game.hits=Prediction && !spawn ? FMath::Max(Game.hits,Me.Hits) : Me.Hits;
    Game.shots=Prediction && !spawn ? FMath::Max(Game.shots,Me.Shots) : Me.Shots;
    Game.respawns=Me.Respawns;
    if (NewRound) {EarlyImpacts.Reset();VoiceEvents.Reset();VoiceLastEvent={};}
    Game.deathCameraSeat=Me.DeathCameraSeat; Game.respawnRemaining=Me.RespawnRemaining;
    Game.health = Me.Health; Game.score = Me.Score; Game.protection = Me.Protection;
    if (Phase==2) Game.weapon=Me.Weapon;
    Game.screen = Phase == 2 ? district::Screen::Result : MenuOpen ? district::Screen::Pause : district::Screen::Play;
    if (Phase==2 && OnResults) OnResults();
    return true;
}

void FMapwarRoom::Line(const FString& Message, district::Round& Game) {
    TArray<FString> W;
    Message.ParseIntoArrayWS(W);
    if (W.IsEmpty()) return;
    if (W[0] == TEXT("ROOM") && W.Num() == 3 && Master && Stage == ERoomStage::Connecting && IsInvite(W[2])) {
        Invite = W[2]; DirectOnly = W[1] == TEXT("direct");
        Stage = ERoomStage::Lobby; Runners.Add(0); SeatCharacters[0]=SelectedCharacter;
        SeatLoadouts[0]=SelectedLoadout; Runners[0].Sim.setLoadout(SelectedLoadout); Snapshot(Game);
        return;
    }
    if (W[0] == TEXT("ERROR")) { Leave(TEXT("部屋に接続できませんでした。満室・解散・通信状況を確認してください")); return; }
    int Peer;
    if (W.Num() < 2 || !Integer(W[1], Peer, LastSeat)) return;
    if (W[0]==TEXT("NETSTAT")) {
        uint64 Sent,Lost,SentBytes,LostBytes,UdpTx,UdpRx,UrgentAttempts,UrgentRejected;
        int RttUs;
        if (W.Num()!=12 ||
            (W[2]!=TEXT("DIRECT") && W[2]!=TEXT("RELAY") && W[2]!=TEXT("REGIONAL") && W[2]!=TEXT("UNKNOWN")) ||
            !Integer(W[3],RttUs,MAX_int32) || !UnsignedCount(W[4],Sent) || !UnsignedCount(W[5],Lost) ||
            !UnsignedCount(W[6],SentBytes) || !UnsignedCount(W[7],LostBytes) ||
            !UnsignedCount(W[8],UdpTx) || !UnsignedCount(W[9],UdpRx) ||
            !UnsignedCount(W[10],UrgentAttempts) || !UnsignedCount(W[11],UrgentRejected) ||
            Lost>Sent || UrgentRejected>UrgentAttempts) return;
        auto& Stats=PeerNetwork.FindOrAdd(Peer);
        const double Time=Now();
        if (Stats.ConnectedAt<=0) Stats.ConnectedAt=Time;
        const bool Reset=Stats.HasTransport &&
            (Sent<Stats.QuicSentPackets || Lost<Stats.QuicLostPackets || SentBytes<Stats.QuicSentBytes ||
             LostBytes<Stats.QuicLostBytes || UdpTx<Stats.UdpTxDatagrams || UdpRx<Stats.UdpRxDatagrams ||
             UrgentAttempts<Stats.UrgentAttempts || UrgentRejected<Stats.UrgentRejected);
        if (Reset) {
            ++Stats.QuicCounterResets;
            Stats.LastReportedQuicSentPackets=Sent; Stats.LastReportedQuicLostPackets=Lost;
            Stats.LastReportedQuicSentBytes=SentBytes; Stats.LastReportedQuicLostBytes=LostBytes;
            Stats.LastReportedUdpTxDatagrams=UdpTx; Stats.LastReportedUdpRxDatagrams=UdpRx;
            Stats.LastReportedUrgentAttempts=UrgentAttempts; Stats.LastReportedUrgentRejected=UrgentRejected;
            if (Process.IsValid()) UE_LOG(LogTemp,Warning,
                TEXT("MAPWAR_NET_EVENT role=%s peer=%d session_s=%.1f event=counter_reset"),
                Master ? TEXT("host") : TEXT("guest"),Peer,Started>0 ? FMath::Max(0.,Time-Started) : 0.);
        }
        if (Stats.HasTransport && W[2]!=TEXT("UNKNOWN") && Stats.RouteKind!=W[2] &&
            Stats.RouteKind!=TEXT("UNKNOWN") && Process.IsValid())
            UE_LOG(LogTemp,Display,TEXT("MAPWAR_NET_EVENT role=%s peer=%d session_s=%.1f event=route_change from=%s to=%s"),
                Master ? TEXT("host") : TEXT("guest"),Peer,Started>0 ? FMath::Max(0.,Time-Started) : 0.,
                *Stats.RouteKind,*W[2]);
        if (Stats.HasTransport && !Reset && Sent>=Stats.QuicSentPackets && Lost>=Stats.QuicLostPackets) {
            const uint64 WindowSent=Sent-Stats.QuicSentPackets;
            const uint64 WindowLost=Lost-Stats.QuicLostPackets;
            if (WindowLost>=3 && WindowSent>0 && double(WindowLost)/double(WindowSent)>=.05 &&
                Time-Stats.LastLossEventAt>=10. && Process.IsValid()) {
                UE_LOG(LogTemp,Warning,TEXT("MAPWAR_NET_EVENT role=%s peer=%d session_s=%.1f event=quic_loss_spike quic_sent=%llu quic_lost=%llu rtt_ms=%.1f"),
                    Master ? TEXT("host") : TEXT("guest"),Peer,Started>0 ? FMath::Max(0.,Time-Started) : 0.,
                    static_cast<unsigned long long>(WindowSent),static_cast<unsigned long long>(WindowLost),RttUs/1000.);
                Stats.LastLossEventAt=Time;
            }
        }
        Stats.HasSelectedPath=W[2]!=TEXT("UNKNOWN");
        if (Stats.HasSelectedPath) { Stats.RouteKind=W[2]; Stats.TransportRttUs=RttUs; }
        Stats.HasTransport=true;
        Stats.QuicSentPackets=Sent; Stats.QuicLostPackets=Lost;
        Stats.QuicSentBytes=SentBytes; Stats.QuicLostBytes=LostBytes;
        Stats.UdpTxDatagrams=UdpTx; Stats.UdpRxDatagrams=UdpRx;
        Stats.UrgentAttempts=UrgentAttempts; Stats.UrgentRejected=UrgentRejected;
        if (!Master && Peer==0 && Stats.HasSelectedPath) { PathKind=W[2]; PathRttUs=RttUs; }
        return;
    }
    if (W[0]==TEXT("QUEUE_FULL") && W.Num()==2) {
        if (Process.IsValid()) UE_LOG(LogTemp,Warning,
            TEXT("MAPWAR_NET_EVENT role=%s peer=%d session_s=%.1f event=reliable_queue_full"),
            Master ? TEXT("host") : TEXT("guest"),Peer,Started>0 ? FMath::Max(0.,Now()-Started) : 0.);
        return;
    }
    if (W[0]==TEXT("PATH") && !Master && Peer==0 && W.Num()==4 &&
        (W[2]==TEXT("DIRECT") || W[2]==TEXT("RELAY") || W[2]==TEXT("REGIONAL"))) {
        if (Integer(W[3],PathRttUs,MAX_int32)) PathKind=W[2];
        return;
    }
    const bool early=W[0]==TEXT("FASTDATA");
    if (early && (!UseCombatDatagrams || W.Num()<3 ||
        (Master ? W[2]!=TEXT("MOVES") : W[2]!=TEXT("H") && W[2]!=TEXT("SHOT") && W[2]!=TEXT("MOTION")))) return;
    if (W[0]==TEXT("UP") && W.Num()==2 && (Master ? Peer>0 : Peer==0)) {
        auto& Stats=PeerNetwork.FindOrAdd(Peer);
        Stats=FPeerNetworkStats{};
        Stats.ConnectedAt=Now();
        if (Process.IsValid()) UE_LOG(LogTemp,Display,TEXT("MAPWAR_NET_EVENT role=%s peer=%d session_s=%.1f event=peer_up"),
            Master ? TEXT("host") : TEXT("guest"),Peer,Started>0 ? FMath::Max(0.,Stats.ConnectedAt-Started) : 0.);
    }
    if (W[0] == TEXT("UP") && Master && Peer != 0 && !DistrictStates.Contains(Peer)) {
        DistrictStates.Add(Peer,ERoomDistrictState::Loading);
        SeatLoadouts[Peer]={};
        Send(Peer,FString::Printf(TEXT("ID %d"),Peer));
        BroadcastNames();
        BroadcastLevels();
        BroadcastLoadouts();
        Send(Peer,TEXT("PREDICT 1"));
        SendDistrict(Peer);
        BroadcastDistrictStates();
        // During a match the new seat begins simulation only after its district matches.
        if (Stage==ERoomStage::Lobby) {
            Runners.Add(Peer);
            Snapshot(Game);
        }
        BroadcastCharacters();
        BroadcastTeamChoices();
    } else if (W[0] == TEXT("DOWN")) {
        if (auto* Stats=PeerNetwork.Find(Peer)) LogNetworkSummary(Peer,*Stats,true);
        if (Process.IsValid()) UE_LOG(LogTemp,Display,TEXT("MAPWAR_NET_EVENT role=%s peer=%d session_s=%.1f event=peer_down"),
            Master ? TEXT("host") : TEXT("guest"),Peer,Started>0 ? FMath::Max(0.,Now()-Started) : 0.);
        PeerNetwork.Remove(Peer);
        if (!Master) { Leave(TEXT("ルームマスターとの接続が終了しました")); return; }
        if (Peer==0) return;
        DistrictStates.Remove(Peer); PredictingPeers.Remove(Peer); MotionPeers.Remove(Peer); GatlingStatePeers.Remove(Peer); AccuracyPeers.Remove(Peer);
        for (auto& v:Views) v.Seats.Remove(Peer);
        Game.projectiles.erase(std::remove_if(Game.projectiles.begin(),Game.projectiles.end(),
            [Peer](const district::ToyProjectile& Shot) { return Shot.owner==Peer; }),Game.projectiles.end());
        if (district::teamMode(Game.mode)) {
            if (Game.mode==district::Mode::CaptureBattery && Runners.Contains(Peer)) Game.dropBattery(Peer,Runners[Peer].Sim);
            Game.battery.teams[Peer]=-1;
            for (auto& pair:Runners) if (pair.Value.Sim.deathCameraSeat==Peer) pair.Value.Sim.deathCameraSeat=-1;
        }
        TeamChoices[Peer]=ERoomTeam::Auto;
        SeatNames[Peer].clear(); SeatLevels[Peer]=0;
        SeatLoadouts[Peer]={};
        BroadcastNames();
        Runners.Remove(Peer); Latencies.Remove(Peer); SeatCharacters[Peer]=0; Snapshot(Game); BroadcastCharacters();
        BroadcastTeamChoices();
        BroadcastLoadouts();
        BroadcastDistrictStates();
    } else if ((W[0] == TEXT("DATA") || early) && W.Num() >= 3) {
        W.RemoveAt(0, 2);
        if (ReadVoiceMessage(Peer,W,Game)) {
            return;
        } else if (W[0].StartsWith(TEXT("MAP"))) {
            ReadDistrictMessage(Peer,W,Game);
        } else if (Master && W[0]==TEXT("LOADOUT") && Peer>0 && HasDistrictSeat(Peer) &&
                   W.Num()==1+int(district::weapons.size()) &&
                   (Stage==ERoomStage::Lobby ||
                    ((Stage==ERoomStage::Playing || Stage==ERoomStage::Results) && !Runners.Contains(Peer)))) {
            district::Loadout received{};
            for (size_t slot=0;slot<received.size();++slot) {
                int variant;
                if (!Integer(W[1+slot],variant,3) ||
                    !district::weaponVariantAvailable(static_cast<district::Weapon>(slot),static_cast<district::WeaponVariant>(variant))) return;
                received[slot]=static_cast<district::WeaponVariant>(variant);
            }
            SeatLoadouts[Peer]=received;
            if (auto* runner=Runners.Find(Peer)) runner->Sim.setLoadout(received);
            BroadcastLoadouts();
            LastSnapshot=0;
        } else if (!Master && Peer==0 && W[0]==TEXT("LOADOUTS") && W.Num()==1+district::maxPlayers*int(district::weapons.size())) {
            decltype(SeatLoadouts) received{};
            for (int seat=0;seat<district::maxPlayers;++seat) for (size_t slot=0;slot<district::weapons.size();++slot) {
                int variant;
                if (!Integer(W[1+seat*int(district::weapons.size())+slot],variant,3) ||
                    !district::weaponVariantAvailable(static_cast<district::Weapon>(slot),static_cast<district::WeaponVariant>(variant))) return;
                received[seat][slot]=static_cast<district::WeaponVariant>(variant);
            }
            SeatLoadouts=received;
            if (LocalId>=0 && Stage!=ERoomStage::Playing && SeatLoadouts[LocalId]==SelectedLoadout && Game.loadout!=SelectedLoadout)
                Game.setLoadout(SelectedLoadout);
        } else if (Master && W[0]==TEXT("LEVEL") && Peer>0 && HasDistrictSeat(Peer) && W.Num()==2) {
            int level;
            if (Integer(W[1],level,district::maxPlayerLevel) && level>0 && level!=SeatLevels[Peer]) {
                SeatLevels[Peer]=level; BroadcastLevels();
            }
        } else if (!Master && Peer==0 && W[0]==TEXT("LEVELS") && W.Num()==1+district::maxPlayers) {
            decltype(SeatLevels) levels{};
            for (int id=0;id<=LastSeat;++id) if (!Integer(W[id+1],levels[id],district::maxPlayerLevel)) return;
            SeatLevels=levels;
        } else if (!Master && Peer==0 && W[0]==TEXT("RESULTDETAIL")) {
            ReadResultDetail(W);
        } else if (Master && W[0]==TEXT("NAME") && Peer>0 && HasDistrictSeat(Peer) && W.Num()==2) {
            std::string name;
            if (DecodeName(W[1],name) && SeatNames[Peer]!=name) {SeatNames[Peer]=std::move(name); BroadcastNames();}
        } else if (!Master && Peer==0 && W[0]==TEXT("NAMES") && W.Num()==1+district::maxPlayers) {
            decltype(SeatNames) names{};
            for (int i=0;i<=LastSeat;++i) if (W[i+1]!=TEXT("-") && !DecodeName(W[i+1],names[i])) return;
            SeatNames=std::move(names);
        } else if (Master && Peer>0 && W[0]==TEXT("TEAM") && W.Num()==3 && Stage==ERoomStage::Lobby &&
                   district::teamMode(Game.mode) && HasDistrictSeat(Peer)) {
            int round,choice;
            if (Integer(W[1],round,MAX_int32) && round==RoundId && Integer(W[2],choice,int(ERoomTeam::Blue)))
                SetTeamChoice(Peer,static_cast<ERoomTeam>(choice));
        } else if (Master && Peer>0 && W[0]==TEXT("V") && W.Num()==2 && DistrictStates.Contains(Peer)) {
            int Index;
            if (Integer(W[1],Index,int(playable::characters.size())-1) && SeatCharacters[Peer]!=Index) {
                SeatCharacters[Peer]=Index;
                BroadcastCharacters();
            }
        } else if (Master && Peer>0 && W.Num()==2 && W[0]==TEXT("PREDICT") && W[1]==TEXT("1") && DistrictStates.Contains(Peer)) {
            PredictingPeers.Add(Peer);
        } else if (Master && Peer>0 && W.Num()==2 && W[0]==TEXT("GATSTATE") && W[1]==TEXT("1") && PredictingPeers.Contains(Peer)) {
            GatlingStatePeers.Add(Peer);
        } else if (Master && Peer>0 && W.Num()==2 && W[0]==TEXT("AIMSTATE") && W[1]==TEXT("1") && GatlingStatePeers.Contains(Peer)) {
            AccuracyPeers.Add(Peer);
        } else if (Master && Peer>0 && W.Num()==2 && W[0]==TEXT("MOTION") && W[1]==TEXT("1") && PredictingPeers.Contains(Peer)) {
            MotionPeers.Add(Peer);
        } else if (Master && Peer > 0) Command(Game,Peer,W);
        else if (!Master && Peer == 0) {
            if (W[0] == TEXT("ID") && W.Num() == 2 && LocalId < 0) {
                int Id;
                if (Integer(W[1], Id, LastSeat) && Id > 0) {
                    LocalId=Id;
                    Send(0,TEXT("NAME ")+FBase64::Encode(UTF8_TO_TCHAR(LocalName.c_str())));
                    Send(0,FString::Printf(TEXT("LEVEL %d"),LocalLevel));
                    Send(0,FString::Printf(TEXT("V %d"),SelectedCharacter));
                    FString loadout=TEXT("LOADOUT");
                    for (auto variant:SelectedLoadout) loadout+=FString::Printf(TEXT(" %d"),int(variant));
                    Send(0,loadout);
                }
            } else if (W[0]==TEXT("PREDICT") && W.Num()==2 && W[1]==TEXT("1") && LocalId>0) {
                Prediction=true; Send(0,TEXT("PREDICT 1"));
                Send(0,TEXT("GATSTATE 1"));
                Send(0,TEXT("AIMSTATE 1"));
                if (UseCombatDatagrams) Send(0,TEXT("MOTION 1"));
            } else if (W[0]==TEXT("SCANNER") && W.Num()==3 && LocalId>0 && LocalDistrictReady() &&
                       district::supportsTeamMode(District.Kind,district::Mode::Sabotage)) {
                int generation,state;
                if (Integer(W[1],generation,MAX_int32) && generation>=RoundId && Integer(W[2],state,3)) {
                    ScannerGeneration=generation;
                    ScannerState=state-2;
                }
            } else if (Prediction && early && W[0]==TEXT("MOTION")) {
                ApplyMovement(W,Game);
            } else if (Prediction && W[0]==TEXT("VIEW") && W.Num()>3 && W[2]==TEXT("S")) {
                int view;
                if (Integer(W[1],view,MAX_int32)) {
                    W.RemoveAt(0,2);
                    if (ApplySnapshot(W,Game)) {
                        ViewId=FullViewId=view;
                        if (!PendingMotion.IsEmpty()) {
                            auto pending=MoveTemp(PendingMotion);
                            PendingMotionId=0;
                            ApplyMovement(pending,Game);
                        }
                    }
                }
            } else if (Prediction && (W[0]==TEXT("STATE") || W[0]==TEXT("ACK")) && Stage==ERoomStage::Playing) {
                if (Game.mode!=district::Mode::Sabotage || Game.sabotage.playing()) Correct(Game,W);
            } else if (W[0]==TEXT("TEAMS") && W.Num()==1+district::maxPlayers) {
                decltype(TeamChoices) choices{};
                for (int i=0;i<district::maxPlayers;++i) {
                    int choice;
                    if (!Integer(W[i+1],choice,int(ERoomTeam::Blue))) return;
                    choices[i]=static_cast<ERoomTeam>(choice);
                }
                TeamChoices=choices;
            } else if (W[0]==TEXT("V") && W.Num()==1+district::maxPlayers) {
                decltype(SeatCharacters) Received{};
                for (int i=0;i<district::maxPlayers;++i)
                    if (!Integer(W[i+1],Received[i],int(playable::characters.size())-1)) return;
                SeatCharacters=Received;
            } else if (W[0] == TEXT("S") && LocalId > 0) ApplySnapshot(W, Game);
            else if (W[0]==TEXT("ITEM") && Stage==ERoomStage::Playing && Game.battle() && (W.Num()==3 || W.Num()==7)) {
                int round,id,kind;
                if (!Integer(W[1],round,MAX_int32) || round!=RoundId || !Integer(W[2],id,MAX_int32) || !id) return;
                if (W.Num()==3) { Game.pickups.erase(id); return; }
                district::Point p;
                if (Integer(W[3],kind,int(district::PickupKind::Ammo)) &&
                    Number(W[4],p.x,Game.worldExtent()+1) && Number(W[5],p.y,Game.worldExtent()+1) && Number(W[6],p.z,1000))
                    Game.pickups.emplace(id,district::Pickup{static_cast<district::PickupKind>(kind),p});
            }
            else if (W[0]==TEXT("SUPPLY") && (Stage==ERoomStage::Playing || Stage==ERoomStage::Results) &&
                     Game.battle() && LocalId>0 && W.Num()==4) {
                int round,health,ammo;
                auto& counts=Game.pickupCounts[LocalId];
                if (Integer(W[1],round,MAX_int32) && round==RoundId && Integer(W[2],health,MAX_int32) &&
                    Integer(W[3],ammo,MAX_int32) && health>=counts[0] && ammo>=counts[1])
                    counts={health,ammo};
            }
            else if (W[0]==TEXT("AMMO") && Stage==ERoomStage::Playing && W.Num()==3+3*(int(Game.ammo.size())-1)) {
                int round,life;
                if (!Integer(W[1],round,MAX_int32) || round!=RoundId ||
                    !Integer(W[2],life,MAX_int32) || life!=Game.respawns) return;
                district::Inventory next{};
                for (int i=1;i<int(next.size());++i) {
                    const auto& spec=Game.ammoSpec(static_cast<district::Weapon>(i));
                    int tenths;
                    if (!Integer(W[3*i],next[i].loaded,spec.capacity) || !Integer(W[3*i+1],next[i].reserve,spec.reserve) ||
                        !Integer(W[3*i+2],tenths,FMath::CeilToInt(spec.reloadSeconds*10))) return;
                    next[i].reloading=tenths*.1f;
                }
                Game.ammo=next;
            }
            else if (W[0]==TEXT("POSE") && Stage==ERoomStage::Playing && W.Num()==2+4*Seats.Num()) {
                int round;
                if (!Integer(W[1],round,MAX_int32) || round!=RoundId) return;
                struct FPose { int id,life,bits,degrees; };
                TArray<FPose,TInlineAllocator<district::maxPlayers>> updates;
                int seen=0;
                for (int k=2;k<W.Num();k+=4) {
                    FPose p;
                    if (!Integer(W[k],p.id,LastSeat) || (seen & (1<<p.id)) || !Seats.Contains(p.id) ||
                        !Integer(W[k+1],p.life,MAX_int32) || Seats[p.id].Respawns!=p.life ||
                        !Integer(W[k+2],p.bits,511) || !Integer(W[k+3],p.degrees,180)) return;
                    seen|=1<<p.id;updates.Add(p);
                }
                for (const auto& p:updates) {
                    auto& seat=Seats[p.id];seat.PoseBits=p.bits;seat.AimPitch=FMath::DegreesToRadians(float(p.degrees-90));seat.HasPose=true;
                    if (p.id==LocalId) {
                        Game.hitSide=(p.bits>>6)&3;
                        if (!Prediction) {Game.airborne=(p.bits&32)!=0;Game.usedAirJump=(p.bits&8)!=0;Game.heavySwing=(p.bits&256)!=0;}
                    }
                }
            }
            else if (W[0]==TEXT("FLIGHT") && W.Num()==3 && Stage==ERoomStage::Playing && Game.mode==district::Mode::Explore) {
                int Round, Mask;
                if (!Integer(W[1],Round,MAX_int32) || Round!=RoundId || !Integer(W[2],Mask,(1<<district::maxPlayers)-1)) return;
                FlightMask=Mask;
                for (auto& Pair : Seats) Pair.Value.Flying=(Mask & (1<<Pair.Key))!=0;
                if (!Prediction) Game.flying=LocalId>0 && (Mask & (1<<LocalId))!=0;
            }
            else if (W[0]==TEXT("Q") && W.Num()==3+LastSeat && Stage==ERoomStage::Playing) {
                int Round,Serial;
                if (!Integer(W[1],Round,MAX_int32) || Round!=RoundId || !Integer(W[2],Serial,MAX_int32)) return;
                TMap<int,int> Measured;
                for (int Id=1;Id<=LastSeat;++Id) {
                    int Ms;
                    if (!LexTryParseString(Ms,*W[Id+2]) || Ms < -1) return;
                    if (Ms>=0) Measured.Add(Id,Ms);
                }
                Latencies=MoveTemp(Measured);
                Send(0,FString::Printf(TEXT("A %d %d"),Round,Serial));
            } else if (W[0]==TEXT("H") && (W.Num()==9 || (W.Num()==10 && W[9]==TEXT("1"))) && Game.battle() &&
                       (Stage==ERoomStage::Playing || Stage==ERoomStage::Results)) {
                district::DamageImpact hit{};
                hit.headshot=W.Num()==10;
                int round;
                if (Integer(W[1],round,MAX_int32) && round==RoundId && Integer(W[2],hit.serial,MAX_int32) &&
                    Integer(W[3],hit.attacker,LastSeat) && Integer(W[4],hit.victim,LastSeat) &&
                    Number(W[5],hit.position.x,Game.worldExtent()+1) && Number(W[6],hit.position.y,Game.worldExtent()+1) && Number(W[7],hit.position.z,1750) &&
                    Number(W[8],hit.bearing,district::DamageImpact::allDirections) &&
                    (FMath::Abs(hit.bearing)<=PI+.00001f || hit.bearing==district::DamageImpact::allDirections)) {
                    if (early) {
                        if (!Prediction || hit.serial<=Game.lastImpact || EarlyImpacts.Contains(hit.serial) || EarlyImpacts.Num()>=128) return;
                        Game.displayImpact(hit); EarlyImpacts.Add(hit.serial);
                    } else if (EarlyImpacts.Remove(hit.serial)) Game.lastImpact=FMath::Max(Game.lastImpact,hit.serial);
                    else Game.recordImpact(hit);
                }
            } else if (early && Prediction && W[0]==TEXT("SHOT") && W.Num()==6 && Stage==ERoomStage::Playing) {
                int round,life,move,shots,hits;
                if (Integer(W[1],round,MAX_int32) && round==RoundId && Integer(W[2],life,MAX_int32) && life==Game.respawns &&
                    Integer(W[3],move,SentMove) && move>0 && Integer(W[4],shots,MAX_int32) && Integer(W[5],hits,MAX_int32)) {
                    Game.shots=FMath::Max(Game.shots,shots); Game.hits=FMath::Max(Game.hits,hits);
                }
            } else if (W[0]==TEXT("K") && (W.Num()==6 || W.Num()==8 || W.Num()==9 || W.Num()==10) &&
                       (Stage==ERoomStage::Playing || Stage==ERoomStage::Results)) {
                int Round,Serial,Killer,Victim,Slot,Head=0,Streak=0,Held=-1,Hazard=0;
                if (Integer(W[1],Round,MAX_int32) && Round==RoundId && Integer(W[2],Serial,MAX_int32) &&
                    Integer(W[3],Killer,LastSeat) && Integer(W[4],Victim,LastSeat) &&
                    Integer(W[5],Slot,int(district::weapons.size())-1) &&
                    (W.Num()==6 || (Integer(W[6],Head,1) && Integer(W[7],Streak,MAX_int32))) &&
                    (W.Num()<9 || Integer(W[8],Held,int(district::weapons.size())-1)) &&
                    (W.Num()!=10 || Integer(W[9],Hazard,1)) &&
                    (Killer!=Victim || Hazard || district::isLauncher(static_cast<district::Weapon>(Slot))))
                    Game.recordElimination(Serial,Killer,Victim,static_cast<district::Weapon>(Slot),Head!=0,Streak,Held,Hazard!=0);
            }
            else if (W[0] == TEXT("T") && W.Num()==10 && Stage==ERoomStage::Playing &&
                     !MenuOpen) {
                int Round, Id, Flags;
                district::Point Start, End;
                if (Integer(W[1],Round,MAX_int32) && Round==RoundId && Integer(W[2],Id,LastSeat) &&
                    Id!=LocalId && Seats.Contains(Id) && Number(W[3],Start.x,Game.worldExtent()+1) && Number(W[4],Start.y,Game.worldExtent()+1) &&
                    Number(W[5],Start.z,1000) && Number(W[6],End.x,Game.worldExtent()+1) && Number(W[7],End.y,Game.worldExtent()+1) &&
                    Number(W[8],End.z,1750) && Integer(W[9],Flags,3)) {
                    // Equipment snapshots precede firing by the weapon's draw time.
                    const auto Fired = (Flags&2) ? district::Weapon::Spade : Seats[Id].Weapon;
                    Game.addTrail(Id,Start,End,Fired);
                    Game.trails.back().audioPending=(Flags&1)!=0;
                }
            } else if ((W[0]==TEXT("P") || W[0]==TEXT("B") || W[0]==TEXT("OWN")) && Stage==ERoomStage::Playing && W.Num()>=7) {
                int move=0;
                if (W[0]==TEXT("OWN")) {
                    int life;
                    if (!Prediction || W[3]!=TEXT("P") || !Integer(W[1],life,MAX_int32) || life!=Game.respawns ||
                        !Integer(W[2],move,NextMove) || move<=0) return;
                    W.RemoveAt(0,3);
                }
                int Round, Serial, Slot;
                if (!Integer(W[1],Round,MAX_int32) || Round!=RoundId || !Integer(W[2],Serial,MAX_int32)) return;
                const bool rigid=W.Num()==23 || W.Num()==24;
                if (W[0]==TEXT("P") && (W.Num()==12 || W.Num()==13 || W.Num()==15 || W.Num()==16 || rigid)) {
                    district::ToyProjectile Shot{};
                    const bool timer=W.Num()==15 || W.Num()==16 || rigid;
                    const bool model=W.Num()==13 || W.Num()==16 || W.Num()==24;
                    int variant=0;
                    if (!Integer(W[3],Shot.owner,LastSeat) || !Integer(W[4],Slot,int(district::weapons.size())-1) ||
                        !district::isLauncher(static_cast<district::Weapon>(Slot)) ||
                        (model && !Integer(W.Last(),variant,3)) ||
                        !district::weaponVariantAvailable(static_cast<district::Weapon>(Slot),static_cast<district::WeaponVariant>(variant))) return;
                    Shot.serial=Serial; Shot.weapon=static_cast<district::Weapon>(Slot);
                    Shot.variant=static_cast<district::WeaponVariant>(variant);
                    const auto& projectile=district::weaponBehavior(Shot.weapon,Shot.variant).projectile;
                    Shot.fuse=projectile.fuseSeconds;
                    if (
                        !Number(W[5],Shot.position.x,Game.worldExtent()+1) || !Number(W[6],Shot.position.y,Game.worldExtent()+1) ||
                        !Number(W[7],Shot.position.z,1750) || !Number(W[8],Shot.velocity.x,50) ||
                        !Number(W[9],Shot.velocity.y,50) || !Number(W[10],Shot.velocity.z,100) ||
                        !Number(W[11],Shot.remaining,district::projectilePathLimit(Shot.weapon,Shot.variant)+.001f) ||
                        Shot.remaining<=0) return;
                    if (projectile.lifetimeSeconds>0 && projectile.speed>0)
                        Shot.age=std::max(0.f,(district::projectilePathLimit(Shot.weapon,Shot.variant)-Shot.remaining)/projectile.speed);
                    int resting=0;
                    if (timer && (!Number(W[12],Shot.fuse,std::max(2.f,projectile.fuseSeconds)) || Shot.fuse<=0 ||
                        !Integer(W[13],Shot.bounces,2048) || !Integer(W[14],resting,1))) return;
                    Shot.resting=resting!=0;
                    if (rigid) {
                        auto& body=Shot.body;
                        auto& q=body.rotation;
                        if (Shot.weapon!=district::Weapon::Grenade ||
                            !Number(W[15],q.xyz.x,1.00001f) || !Number(W[16],q.xyz.y,1.00001f) ||
                            !Number(W[17],q.xyz.z,1.00001f) || !Number(W[18],q.w,1.00001f) ||
                            FMath::Abs(district::dot(q.xyz,q.xyz)+q.w*q.w-1.f)>.0001f ||
                            !Number(W[19],body.spin.x,10000.f) || !Number(W[20],body.spin.y,10000.f) ||
                            !Number(W[21],body.spin.z,10000.f) || !Number(W[22],body.remainder,district::GrenadeBody::tick) ||
                            body.remainder<0) return;
                    }
                    if (move && Shot.owner==LocalId) {
                        for (auto& trail:Game.trails) if (trail.projectile==-move) trail.projectile=Serial;
                        for (auto& puff:Game.rocketSmoke) if (puff.serial==-move) puff.serial=Serial;
                        for (auto& existing:Game.projectiles) if (existing.serial==-move && existing.ownerLife==Game.respawns) {
                            const auto* input=Moves.FindByPredicate([move](const FMove& m){return m.Seq==move;});
                            if (input) existing.position=district::along(existing.position,district::difference(Shot.position,input->Origin),1.f);
                            existing.serial=Shot.serial; existing.variant=Shot.variant;
                        }
                        return;
                    }
                    for (auto& existing:Game.projectiles) if (existing.serial==Serial) { existing=Shot; return; }
                    Game.projectiles.push_back(Shot);
                    if (!timer && Shot.age<.0001f)
                        Game.addTrail(Shot.owner,Shot.position,along(Shot.position,Shot.velocity,.012f),Shot.weapon,Shot.serial);
                } else if (W[0]==TEXT("B") && (W.Num()==7 || W.Num()==8)) {
                    district::Point P;
                    int variant=0;
                    if (!Integer(W[3],Slot,int(district::weapons.size())-1) || !district::isLauncher(static_cast<district::Weapon>(Slot)) ||
                        (W.Num()==8 && !Integer(W[7],variant,3)) ||
                        !district::weaponVariantAvailable(static_cast<district::Weapon>(Slot),static_cast<district::WeaponVariant>(variant)) ||
                        !Number(W[4],P.x,Game.worldExtent()+1) || !Number(W[5],P.y,Game.worldExtent()+1) || !Number(W[6],P.z,1750)) return;
                    Game.receiveBlast(Serial,static_cast<district::Weapon>(Slot),P,static_cast<district::WeaponVariant>(variant));
                }
            }
        }
    }
}

void FMapwarRoom::Pump(district::Round& Game, float Dt) {
    CSV_SCOPED_TIMING_STAT(MapwarRoom,Pump);
    const double PumpStarted=Now();
    ON_SCOPE_EXIT { LastPumpMs=float((Now()-PumpStarted)*1000.); };
    if (!Process.IsValid()) return;
    Pending += FPlatformProcess::ReadPipe(ReadPipe);
    int End;
    while (Pending.FindChar('\n', End)) {
        FString Next = Pending.Left(End);
        CSV_CUSTOM_STAT(MapwarRoom,ReceivedMessages,1,ECsvCustomStatOp::Accumulate);
        Pending.RightChopInline(End + 1);
        Line(Next, Game);
        if (!Process.IsValid()) { Game.screen = district::Screen::Start; return; }
    }
    if (!FPlatformProcess::IsProcRunning(Process) || (Stage == ERoomStage::Connecting && Now() - Started > 38)) {
        Leave(TEXT("接続が終了しました。招待コードと通信状況を確認してください"));
        Game.screen = district::Screen::Start; return;
    }
    if (NextNetworkSummaryAt>0 && Now()>=NextNetworkSummaryAt) {
        for (auto& Pair:PeerNetwork) LogNetworkSummary(Pair.Key,Pair.Value,false);
        NextNetworkSummaryAt=Now()+10.;
    }
    TickHost(Game,Dt);
}

void FMapwarRoom::EndExplore(district::Round& game) {
    if (Master && Stage==ERoomStage::Playing && game.mode==district::Mode::Explore) FinishRound(game);
}
void FMapwarRoom::SendResultDetails() {
    for (const auto& seat:Runners) {
        const int id=seat.Key;
        const auto& detail=FinalRows[id].Detail;
        const int seconds=FinalRows[id].Seconds;
        if (seconds<0) continue;
        FString msg=FString::Printf(TEXT("RESULTDETAIL %d %d %d %d %d %d"),RoundId,id,seconds,
            detail.captures,detail.headshots,detail.bestStreak);
        for (int kills:detail.weaponKills) msg+=FString::Printf(TEXT(" %d"),kills);
        for (const auto& peer:Runners) if (peer.Key!=0) Send(peer.Key,msg);
    }
}
void FMapwarRoom::ReadResultDetail(const TArray<FString>& w) {
    int round,id;
    FFinalRow row;
    if (Stage!=ERoomStage::Playing || w.Num()!=7+int(row.Detail.weaponKills.size()) ||
        !Integer(w[1],round,MAX_int32) || round!=RoundId || !Integer(w[2],id,LastSeat) ||
        !Integer(w[3],row.Seconds,86400*7) || !Integer(w[4],row.Detail.captures,district::BatteryMatch::target) ||
        !Integer(w[5],row.Detail.headshots,1000000) || !Integer(w[6],row.Detail.bestStreak,1000000)) return;
    for (int i=0;i<int(row.Detail.weaponKills.size());++i)
        if (!Integer(w[7+i],row.Detail.weaponKills[i],1000000)) return;
    FinalRows[id]=row;
}
void FMapwarRoom::FinishRound(district::Round& Game) {
    const double now=Now();
    for (const auto& seat:Runners) FinalRows[seat.Key]={Game.matchDetails[seat.Key],
        FMath::Clamp(int(now-seat.Value.JoinedRoundAt),0,86400*7)};
    Game.seconds = Game.mode==district::Mode::Sabotage ? 0.f : float(FMath::Clamp(Deadline-Now(),0.,double(district::ffaSeconds)));
    Stage = ERoomStage::Results;
    MenuOpen = false;
    Snapshot(Game);
}

void FMapwarRoom::ProbeLatency() {
    constexpr int Window=UE_ARRAY_COUNT(ProbeTimes);
    const double Time=Now();
    if (ProbeSerial && Time-ProbeTimes[ProbeSerial%Window]<1.) return;
    ++ProbeSerial;
    ProbeTimes[ProbeSerial%Window]=Time;
    FString Query=FString::Printf(TEXT("Q %d %d"),RoundId,ProbeSerial);
    for (int Id=1;Id<=LastSeat;++Id) {
        const auto* R=Runners.Find(Id);
        if (!R || ProbeSerial-R->LastPong>=Window) Latencies.Remove(Id);
        Query+=FString::Printf(TEXT(" %d"),PingMs(Id));
    }
    for (const auto& Pair : Runners) if (Pair.Key!=0) Send(Pair.Key,Query);
}

void FMapwarRoom::TickHost(district::Round& Game, float Dt) {
    if (!Master || Stage != ERoomStage::Playing) return;
    const bool sabotage=Game.mode==district::Mode::Sabotage;
    if (!sabotage && Game.battle() && Now() >= Deadline) { FinishRound(Game); return; }
    if (Game.battle()) ProbeLatency();
    district::Participants players{};
    for (auto& pair:Runners) {
        auto& r=pair.Value;
        players[pair.Key]=&r.Sim;
        if (!r.Sim.waitingToRespawn()) continue;
        r.Forward=r.Right=0;
        r.Sprint=r.Crouch=r.Ascend=r.Zoom=r.LocalTrigger=r.HeavyHeld=false;
        r.TriggerLife=-1;
    }
    if (sabotage && (!Game.sabotage.playing() || Now()>=Deadline)) {
        AdvanceSabotage(Game,players);
        if (Stage==ERoomStage::Playing && Now()-LastSnapshot>=.05) Snapshot(Game,false,true);
        return;
    }
    Game.advanceLifeTimers(Dt,players);
    HostRemainder+=FMath::Clamp(double(Dt),0.,.1)*1.e6;
    const int Steps=int(HostRemainder/MoveMicros);
    HostRemainder-=Steps*MoveMicros;
    for (auto& Pair : Runners) {
        auto& R = Pair.Value;
        const bool InputRecent = Now() - R.LastInput <= .45;
        if (PredictingPeers.Contains(Pair.Key) && R.MoveLife==R.Sim.respawns && InputRecent) continue;
        if (!InputRecent) { R.Forward = R.Right = 0; R.Crouch = false; R.TriggerLife = -1; R.Sim.spinning=false; }
        if (!R.Sim.waitingToRespawn()) {
            R.Sim.flash=FMath::Max(0.f,R.Sim.flash-Dt);
            R.Sim.advanceFireCooldown(Dt);
            R.Sim.trackScope(R.Zoom,Dt);
        }
        for (int i=0;i<Steps;++i) {
            const auto previous=R.Sim.player;
            R.Sim.move(Game,MoveMicros*1.e-6f,R.Forward,R.Right,R.Sprint,R.Crouch,InputRecent && R.Ascend,R.Zoom,false);
            if (Pair.Key==0) LastLocalStep=district::difference(R.Sim.player,previous);
        }
        if (Pair.Key != 0 && !PredictingPeers.Contains(Pair.Key) && R.TriggerLife == R.Sim.respawns && R.Sim.fireCooldown <= 0)
            Fire(Game,Pair.Key,R.TriggerLife,R.Sim.yaw,R.Sim.pitch);
        if (Stage==ERoomStage::Results) return;
    }
    // The host judges hazards on every seat, predicted guests included, from their latest positions.
    Game.touchHazards(players);
    if (!Game.projectiles.empty()) {
        const auto Before=Game.blasts.size();
        const int previousImpact=Game.lastImpact;
        Game.advanceProjectiles(Dt,players);
        ExpediteImpacts(Game,previousImpact);
        for (auto i=Before;i<Game.blasts.size();++i) {
            const auto& B=Game.blasts[i];
            auto Event=FString::Printf(TEXT("B %d %d %d %.3f %.3f %.3f"),RoundId,B.serial,int(B.weapon),
                B.position.x,B.position.y,B.position.z);
            if (B.variant!=district::WeaponVariant::Starter) Event+=FString::Printf(TEXT(" %d"),int(B.variant));
            for (const auto& Pair : Runners) if (Pair.Key!=0) Send(Pair.Key,Event);
        }
        if (Game.blasts.size()!=Before) LastSnapshot=0;
        if (Game.screen==district::Screen::Result) { FinishRound(Game); return; }
    }
    Game.collectPickups(players);
    if (Game.mode==district::Mode::CaptureBattery) {
        Game.updateBatteries(Dt,players);
        if (Game.screen==district::Screen::Result) { FinishRound(Game); return; }
    } else if (sabotage) {
        AdvanceSabotage(Game,players);
        if (Stage==ERoomStage::Results || !Game.sabotage.playing()) return;
    }
    Game.player = Runners[0].Sim.player;
    Game.drawRemaining = Runners[0].Sim.drawRemaining;
    Game.fireCooldown = Runners[0].Sim.fireCooldown;
    Game.accuracy = Runners[0].Sim.accuracy;
    Game.ammo = Runners[0].Sim.ammo;
    Game.crouch = Runners[0].Sim.crouch;
    Game.flying = Runners[0].Sim.flying;
    Game.airborne = Runners[0].Sim.airborne;
    Game.seconds = Game.battle() ? FMath::Max(0.,Deadline - Now()) : 0.f;
    if (Now() - LastSnapshot >= .05) Snapshot(Game,false,true);
    else if (Steps>0) PublishMovement(Game);
}

void FMapwarRoom::AdvanceSabotage(district::Round& Game,const district::Participants& Players) {
    const int round=Game.sabotage.round, winner=Game.sabotage.winner;
    const int scanner=Game.sabotage.scanner;
    Game.seconds=float(FMath::Max(0.,Deadline-Now()));
    Game.updateSabotage(0,Players);
    if (Game.screen==district::Screen::Result) { FinishRound(Game); return; }
    if (round==Game.sabotage.round && winner==Game.sabotage.winner) {
        if (scanner!=Game.sabotage.scanner) Snapshot(Game);
        return;
    }
    if (round!=Game.sabotage.round) {
        // A survivor has the same death counter: invalidate movement from the previous round too.
        ++RoundId;
        ResetMoves();
        Views.Reset(); FullViewId=MotionMask=0;
        LastTrigger=LastHeavy=LastZoom=false;
        for (auto& pair:Runners) {
            FRunner fresh;
            auto& seat=pair.Value;
            fresh.Sim=MoveTemp(seat.Sim);
            fresh.JoinedRoundAt=seat.JoinedRoundAt;
            fresh.LastPong=seat.LastPong;
            seat=MoveTemp(fresh);
        }
        Game.yaw=Runners[0].Sim.yaw; Game.pitch=Runners[0].Sim.pitch;
    } else {
        for (auto& pair:Runners) {
            auto& seat=pair.Value;
            seat.Sprint=seat.LocalTrigger=seat.HeavyHeld=seat.Sim.spinning=false;
            seat.TriggerLife=-1;
        }
    }
    Deadline=Now()+Game.seconds;
    Snapshot(Game);
}
