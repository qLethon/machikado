#pragma once
#include "CoreMinimal.h"
#include "District.h"
#include "PlayableCharacters.h"
#include "NoxVoice.h"
#include "HAL/PlatformProcess.h"

enum class ERoomStage { Offline, JoinPrompt, Connecting, Lobby, Playing, Results };
enum class ERoomDistrictState { Loading, Ready, Failed, Mismatch };
enum class ERoomTeam { Auto, Red, Blue };

struct FRoomDistrict {
    int Revision = 0;
    district::MapKind Kind = district::MapKind::City;
    double Latitude = 0, Longitude = 0;
    FString Fingerprint;
};

struct FRoomSeat {
    district::Point Position;
    float Yaw = 0;
    int Hits = 0, Shots = 0;
    float Crouch = 0;
    int Respawns = 0;
    int Health = district::maxHealth, Score = 0;
    district::Weapon Weapon = district::Weapon::MachineGun;
    float Protection = 0;
    bool Flying = false;
    int PoseBits = 0;
    float AimPitch = 0;
    bool HasPose = false;
    int DeathCameraSeat = -1;
    float RespawnRemaining = 0;
};

// The master owns all movement, hit tests, scoring and round deadlines.
// Updated peers predict numbered commands and replay unacknowledged input on correction.
class FMapwarRoom {
public:
    ~FMapwarRoom();
    ERoomStage Stage = ERoomStage::Offline;
    bool Master = false, MenuOpen = false, DirectOnly = false;
    int LocalId = -1;
    FString Invite, Notice;
    TMap<int, FRoomSeat> Seats;
    FRoomDistrict District;
    void SetHostDistrict(district::MapKind Kind, double Latitude, double Longitude, const FString& Fingerprint);
    void ReportDistrict(int Revision, const FString& LoadedFingerprint);
    void RetryDistrict(int Revision);
    ERoomDistrictState DistrictState(int Seat) const;
    bool HasDistrictSeat(int Seat) const { return DistrictStates.Contains(Seat); }
    int DistrictSeatCount() const { return DistrictStates.Num(); }
    bool LocalDistrictReady() const { return DistrictState(LocalId)==ERoomDistrictState::Ready; }
    int ReadyDistrictCount() const;
    bool DistrictsReady() const;
    void Open(bool AsMaster, const FString& Code = {});
    void Leave(const FString& Message = {});
    void Pump(district::Round& Game, float Dt);
    float LastPumpMilliseconds() const { return LastPumpMs; }
    void ReturnToLobby(district::Round& Game);
    void SetLobbyRules(district::Round& Game, district::Mode Mode, int KillLimit);
    void SelectCharacter(int Index);
    void SelectLoadout(const district::Loadout& Loadout);
    const district::Loadout& LocalLoadout() const { return SelectedLoadout; }
    const district::Loadout& LoadoutFor(int Seat) const {
        return Seat==LocalId ? SelectedLoadout : SeatLoadouts[FMath::Clamp(Seat,0,district::maxPlayers-1)];
    }
    void SetPlayerName(const FString& Name);
    void SetPlayerLevel(int Level);
    int PlayerLevel(int Seat) const { return Seat==LocalId ? LocalLevel : SeatLevels[Seat]; }
    struct FFinalRow { district::MatchDetail Detail; int Seconds=-1; };
    std::array<FFinalRow,district::maxPlayers> FinalRows{};
    void EndExplore(district::Round& Game);
    TFunction<void()> OnResults;
    const char* PlayerName(int Seat,bool Online=true) const;
    void SelectTeam(const district::Round& Game, ERoomTeam Team);
    ERoomTeam TeamChoice(int Seat) const { return TeamChoices[Seat]; }
    district::BatteryMatch LobbyTeams() const;
    int LocalCharacter() const { return SelectedCharacter; }
    int CharacterFor(int Seat) const { return Seat==LocalId ? SelectedCharacter : SeatCharacters[Seat]; }
    void Start(district::Round& Game, float East, float North);
    void Controls(district::Round& Game, float Forward, float Right, bool Sprint, bool Fire, bool JumpPressed = false,
                  bool Crouch = false, int WeaponSlot = -1, bool ToggleFlight = false, bool Ascend = false,bool Zoom = false,
                  bool Heavy = false, bool Reload = false, float Dt = -1);
    bool PredictsInput() const { return Prediction; }
    district::Point CameraMoveOffset() const {
        const float alpha=float((Master ? HostRemainder : MoveRemainder)/MoveMicros);
        return district::along({},LastLocalStep,alpha-1.f);
    }
    int VisualShots(const district::Round& Game) const { return Prediction ? LocalShots : Game.shots; }
    static bool IsInvite(const FString& Code);
    int Generation() const { return RoundId; }
    struct FVoiceEvent {int seat=-1,line=-1,life=0,request=0,serial=0;};
    bool RequestVoice(const district::Round& Game,int Line);
    int VoiceRequestSerial() const {return NextVoiceRequest;}
    TArray<FVoiceEvent> TakeVoices() {auto result=MoveTemp(VoiceEvents);VoiceEvents.Reset();return result;}
    int PingMs(int Id) const {
        if (Id==0) return 0;
        const int* Value=Latencies.Find(Id);
        return Value ? *Value : -1;
    }

private:
    friend class FMapwarRaceTest;
    friend class FMapwarBatteryTest;
    friend class FMapwarSabotageRoomTest;
    friend class FMapwarSabotagePair;
    friend class FCheckObservatoryRoom;
    friend class FMapwarFeedbackSupplyTest;
    friend class FMapwarBatteryPair;
    friend class FReviewPlayStates;
    friend class FMapwarGameplayMotionTest;
    friend class FMapwarExploreFlightRoomTest;
    friend class FMapwarLivePair;
    friend class FCheckTenSeats;
    friend class FMapwarPredictionTest;
    friend class FMapwarLoadoutRoomTest;
    friend class FMeasureShotConfirmation;
    friend class FMeasureRoomFrames;
    friend class FMapwarNoxVoiceRoomTest;
    friend class FExerciseNoxVoice;
    TArray<FVoiceEvent> VoiceEvents;
    int NextVoiceRequest=0,NextVoiceEvent=0;
    std::array<int,district::maxPlayers> VoiceLastRequest{},VoiceLastEvent{};
    std::array<double,district::maxPlayers> VoiceNextAt{};
    bool ReadVoiceMessage(int Peer,const TArray<FString>& Words,const district::Round& Game);
    bool AcceptVoice(const district::Round& Game,int Peer,int Request,int Life,int Line);
    struct FMove {
        int Seq=0, Micros=0, Axes=4, Flags=0, Slot=0, View=0;
        float Yaw=0, Pitch=0;
        district::Point Origin{};
        district::Runner Result;
    };
    struct FRunner {
        district::Runner Sim;
        float Forward = 0, Right = 0;
        bool Sprint = false;
        bool Crouch = false;
        bool Ascend = false, Zoom = false, LocalTrigger = false, HeavyHeld = false;
        FString LastAmmo;
        std::array<int,2> LastSupply{{-1,-1}};
        double LastInput = 0, JoinedRoundAt = 0;
        int TriggerLife = -1;
        int LastPong = 0;
        int MoveAck=0, MoveLife=-1;
        double BudgetTime=0, Budget=.20;
        FString LastCorrection;
        int CorrectionLife=-1, CorrectionAck=-1;
    };
    TMap<int, FRunner> Runners;
    TMap<int,ERoomDistrictState> DistrictStates;
    ERoomDistrictState LocalDistrictStatus = ERoomDistrictState::Loading;
    void SendDistrict(int Peer);
    void BroadcastDistrictStates();
    void ReadDistrictMessage(int Peer, const TArray<FString>& Words, district::Round& Game);
    FProcHandle Process;
    void *ReadPipe = nullptr, *WritePipe = nullptr;
    FString Pending;
    double Started = 0, Deadline = 0, LastSnapshot = 0, LastStateSent = 0, LastSent = 0;
    FIntVector LastMovement{0,0,0};
    float LastYaw=0,LastPitch=0;
    float SpawnEast = 0, SpawnNorth = 0;
    int RoundId = 0;
    int SelectedCharacter = 0;
    district::Loadout SelectedLoadout{};
    std::array<district::Loadout,district::maxPlayers> SeatLoadouts{};
    void BroadcastLoadouts();
    std::string LocalName="プレイヤー";
    std::array<std::string,district::maxPlayers> SeatNames{};
    void BroadcastNames();
    void BroadcastLevels();
    void SendResultDetails();
    void ReadResultDetail(const TArray<FString>& Words);
    int LocalLevel=1;
    std::array<int,district::maxPlayers> SeatLevels{};
    std::array<int,district::maxPlayers> SeatCharacters{};
    std::array<ERoomTeam,district::maxPlayers> TeamChoices{};
    void SetTeamChoice(int Seat, ERoomTeam Team);
    void BroadcastTeamChoices();
    void BroadcastCharacters();
    int SentElimination = 0, SentImpact = 0, ProbeSerial = 0;
    TSet<int> SentPickups;
    double ProbeTimes[5]{};
    TMap<int,int> Latencies;
    struct FPeerNetworkStats {
        double ConnectedAt=0, LastGapEventAt=0, LastLossEventAt=0;
        FString RouteKind=TEXT("UNKNOWN");
        int TransportRttUs=0;
        bool HasTransport=false, HasSelectedPath=false;
        uint64 QuicSentPackets=0, QuicLostPackets=0, QuicSentBytes=0, QuicLostBytes=0;
        uint64 UdpTxDatagrams=0, UdpRxDatagrams=0, UrgentAttempts=0, UrgentRejected=0;
        uint64 LastReportedQuicSentPackets=0, LastReportedQuicLostPackets=0;
        uint64 LastReportedQuicSentBytes=0, LastReportedQuicLostBytes=0;
        uint64 LastReportedUdpTxDatagrams=0, LastReportedUdpRxDatagrams=0;
        uint64 LastReportedUrgentAttempts=0, LastReportedUrgentRejected=0;
        int QuicCounterResets=0;
        int AppMoveGapEvents=0, AppMoveGapRecoveredEvents=0, AppMoveDuplicateBatches=0;
        int PredictionCorrections=0;
        int LastReportedAppMoveGapEvents=0, LastReportedAppMoveGapRecoveredEvents=0;
        int LastReportedAppMoveDuplicateBatches=0, LastReportedPredictionCorrections=0;
        int PendingGapExpected=0, PendingGapRound=-1, PendingGapLife=-1;
    };
    TMap<int,FPeerNetworkStats> PeerNetwork;
    double NextNetworkSummaryAt=0;
    float LastPumpMs=0;
    void LogNetworkSummary(int Peer,FPeerNetworkStats& Stats,bool Final);
    FString LastPose, LastSeatRows;
    int LastClockSecond=-1;
    int ScannerGeneration=-1, ScannerState=district::SabotageMatch::scannerPending;
    bool LastTrigger = false,LastHeavy=false,LastZoom=false;
    bool FlightRequested = false, LastAscend = false;
    int FlightMask = 0;
    bool Prediction=false;
    TSet<int> PredictingPeers;
    TSet<int> GatlingStatePeers, AccuracyPeers;
    int NextMove=0, SentMove=0, AckMove=0, ViewId=0, LocalShots=0;
    static constexpr int MoveHz=128;
    static constexpr double MoveMicros=1000000./MoveHz;
    // Alternate 7812 and 7813 on the integer-microsecond command stream.
    bool LongMove=false;
    double HostRemainder=0, LastControlTime=0, MoveRemainder=0;
    int SampledFlags=0, PartialMicros=0;
    district::Point LastLocalStep{}, PartialStep{};
    void QueueMove(district::Round& Game,int Micros,int Axes,int Flags,int Slot,double Now,bool EndOfFrame);
    TArray<FMove> Moves;
    TArray<FString> LastFullState;
    struct FView { int Id; double Time; TMap<int,FRoomSeat> Seats; };
    TArray<FView> Views;
    TSet<int> MotionPeers;
    int FullViewId=0, MotionMask=0;
    int PendingMotionId=0;
    TArray<FString> PendingMotion;
    void PublishMovement(district::Round& Game);
    void ApplyMovement(const TArray<FString>& Words,const district::Round& Game);
    int RecordView(double Time);
    void Predict(district::Round& Game,float Dt,float Forward,float Right,int Flags,int Slot);
    FString EncodeMoves(int Life,int FirstIndex) const;
    void ReadMoves(district::Round& Game,int Peer,FRunner& Runner,const TArray<FString>& Words);
    void Correct(district::Round& Game,const TArray<FString>& Words);
    void SendCorrection(int Peer,FRunner& Runner);
    static void Step(district::Runner& Runner,const district::Round& Game,const FMove& Move);
    void PredictedShot(district::Round& Game,FMove& Move,bool Replay);
    void ResetMoves();
    void Send(int Peer, const FString& Message,bool Datagram=false);
    bool UseCombatDatagrams=true;
    void ExpediteImpacts(const district::Round& Game,int PreviousImpact);
    TSet<int> EarlyImpacts;
    FString PathKind;
    int PathRttUs=0;
    void Line(const FString& Message, district::Round& Game);
    void TickHost(district::Round& Game, float Dt);
    void AdvanceSabotage(district::Round& Game,const district::Participants& Players);
    void ProbeLatency();
    void Command(district::Round& Game, int Peer, const TArray<FString>& Words);
    void Snapshot(district::Round& Game, bool NewSeat = false, bool Periodic = false);
    void FinishRound(district::Round& Game);
    bool ApplySnapshot(const TArray<FString>& Words, district::Round& Game);
    void SendProjectile(int Peer,const district::ToyProjectile& Shot,int Move=0);
    void Spawn(int Id, district::Round& Map);
    void Fire(district::Round& Game, int Id, int Life, float Yaw, float Pitch,int View=0,int Move=0);
};
