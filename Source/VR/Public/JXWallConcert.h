#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/HUD.h"
#include "GameFramework/GameModeBase.h"
#include "B1DualGunActor.h"
#include "JXPunchTiming.h"
#include "JXActionHints.h"
#include "JXWallConcert.generated.h"

struct FJXPlayResult
{
    FString PlayedAt, Title;
    int32 Stage=0, Points=0, Perfects=0, BestStreak=0;
    bool bHard=false, bVictory=false;
    static constexpr int32 PageSize=5;
};

class UAudioComponent;
struct FJXTitleTouch;
struct FJXWallNote;
struct FJXWallChartLimits;
class AJXAstralEyeSky;
class AJXAstralOculusSwarm;
class AJXAstralSceneTransition;
class AJXCityHandPhase;
struct FJXCityCarFleet;
class UCurveFloat;
class AMageRuneWard;
class UDataTable;
struct FKey;
class UCameraComponent;
class AFistWave;
class ANatureWater;
class AJXWaterBolt;
class AJXWaterShield;
class AHissBurst;
class APlayerController;
class USkeletalMeshComponent;
class UVoidShieldComponent;
class UStaticMeshComponent;
class UProceduralMeshComponent;
class UTexture2D;
class UNiagaraComponent;
class UNiagaraSystem;
class UJXFractureRoom;
class ULevelStreamingDynamic;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UMaterialBillboardComponent;
class UMeshComponent;
class UJXWallWave;
class USoundBase;
class USoundWave;
class USceneComponent;
class USkeletalMesh;
class USkeletalMeshComponent;
class UAnimSequence;
class UAnimSequenceBase;
class UAnimNotify_PlayNiagaraEffect;
class UJXPulseAttackLibrary;
struct FJXWallTrack;
struct FJXPulseImport;
struct FJXPulseRoute;
struct FJXPulseWard;
namespace JXKatana { class FOptics; }
struct FJXPulseChairs;
struct FJXAstralOculusPrompt;
struct FJXAstralGroundRoute;

UENUM(BlueprintType)
enum class EJXUISound : uint8 { Click, Accept, Back };

USTRUCT()
struct FJXUIClip
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category="UI") TObjectPtr<USoundBase> Sound;
    /** Skip only the quiet lead-in. The imported wave stays intact. */
    UPROPERTY(EditAnywhere, Category="UI", meta=(ClampMin="0", Units="s")) float StartSeconds = 0.f;
    UPROPERTY(EditAnywhere, Category="UI", meta=(ClampMin="0", ClampMax="1")) float Volume = 1.f;
};

USTRUCT(BlueprintType)
struct FJXRoomSong
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category="Music") FString Title;
    /** Local WAV path. Use an absolute path, Saved/..., or a path relative to Content/RhythmRoom. */
    UPROPERTY(EditAnywhere, Category="Music") FString Wav;
    /** CSV with JX Wall Score Row columns, relative to Content/RhythmRoom. */
    UPROPERTY(EditAnywhere, Category="Music") FString ChartFile;
    /** Fixed-song cues on the absolute audio timeline. Local WAVs generate their own chart. */
    UPROPERTY(EditAnywhere, Category="Music") TSoftObjectPtr<UDataTable> Score;
    UPROPERTY(EditAnywhere, Category="Music") float BPM = 120.f;
    UPROPERTY(EditAnywhere, Category="Music") float Offset = 0.f;
    /** Lead already added to guard arrivals in the fixed chart. Zero keeps literal arrival times. */
    UPROPERTY(EditAnywhere, Category="Music", meta=(ClampMin="0",ClampMax=".5",Units="s"))
    double ChartGuardLeadSeconds = 0.;
    /** Measured render lead over this song's desktop presentation clock. */
    UPROPERTY(EditAnywhere, Category="Timing", meta=(ClampMin="0", ClampMax=".3", Units="s"))
    float OutputLeadSeconds = 0.f;
    UPROPERTY(EditAnywhere, Category="World") TSoftObjectPtr<UWorld> World;
    UPROPERTY(EditAnywhere, Category="World") FName BossName = TEXT("BP_JX_RealityEmitter_C_0");
    UPROPERTY(EditAnywhere, Category="World") TSoftObjectPtr<UStaticMesh> GuardianShell;
    UPROPERTY(EditAnywhere, Category="Audio") TObjectPtr<USoundBase> GuardSuccessSound;
    UPROPERTY(EditAnywhere, Category="Audio") TArray<TObjectPtr<USoundBase>> GuardSuccessVariants;
    UPROPERTY(EditAnywhere, Category="Audio") TArray<TObjectPtr<USoundBase>> PlayerHurtSounds;
    UPROPERTY(EditAnywhere, Category="Audio") TObjectPtr<USoundBase> BossVolleyApproach;
    UPROPERTY(EditAnywhere, Category="Audio") TObjectPtr<USoundBase> BossVolleyPass;
    UPROPERTY(EditAnywhere, Category="Battle") bool bOpeningCounterplay = false;
};

UCLASS()
class VR_API AJXWallConcert : public AActor
{
    GENERATED_BODY()
public:
    bool NeedsCueLayer() const
    {
        // Do not leave a compositor overlay in front of interactive wrist pages.
        return (State==EState::Playing || State==EState::CityDefeated || State==EState::Tail ||
            State==EState::Preroll || State==EState::ChartAuthor) && !WristCapturesInput();
    }
    bool IsChartAuthoring() const { return State==EState::ChartAuthor; }
    bool IsTitleShowing() const { return bTitleActive && State == EState::Songs; }
    bool IsOpeningPlaying() const;
    AJXWallConcert();
    virtual void PostRegisterAllComponents() override;
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void Tick(float Dt) override;
    UFUNCTION(BlueprintCallable, Category="Input") void SetGuardPose(bool bRaised);
    UFUNCTION(BlueprintCallable, Category="Input") void Punch();
    /** Fire from the player's defensive position along an observed world-space punch direction. */
    UFUNCTION(BlueprintCallable, Category="Input") bool FireInDirection(FVector WorldDirection);
    UFUNCTION(BlueprintCallable, Category="Input") bool FireFromHandInDirection(FVector WorldDirection, bool bLeftHand);
    const FTransform* RoundFront() const
    {
        if(bWaitingForWall && StartPanelPose.IsSet())return &StartPanelPose.GetValue();
        return LockedFront.IsSet() ? &LockedFront.GetValue() : nullptr;
    }
    bool WaitingToEnter() const { return bWaitingForWall && bStartOnWall; }
    /** Apply provider-fitted upright room bounds before selecting a track. Dimensions are centimetres. */
    UFUNCTION(BlueprintCallable, Category="Room") bool SetMeasuredRoom(FVector FloorCenter, float FloorYaw,
        FVector2D HalfExtentCm, float WallHeightCm);
    /** Incremental turn as seen by the player. Positive degrees advance clockwise, negative degrees rewind. */
    UFUNCTION(BlueprintCallable, Category="Concert|Rift") void TurnRift(float Degrees);
    /** Signed incremental turn aimed at the main aperture or a nearby name. Reach uses the viewer's pose. */
    UFUNCTION(BlueprintCallable, Category="Concert|Rift") bool TurnRiftAt(FVector OriginWorld, FVector DirectionWorld, float Degrees);
    /** Compatibility focus probe only. A click never commits an entry. */
    UFUNCTION(BlueprintCallable, Category="Concert|Rift") bool ClickRift(FVector OriginWorld, FVector DirectionWorld);
    /** For a discrete UI action. Existing native actions already play their own feedback. */
    UFUNCTION(BlueprintCallable, Category="Concert|UI") void PlayUISound(EJXUISound Kind);
    /** For touch-only controls. Report the current contacted button per hand, None on release or tracking loss. */
    UFUNCTION(BlueprintCallable, Category="Concert|UI") void SetUIButtonContact(FName ButtonId, EJXUISound Kind, bool bRightHand=false);
    /** Non-clickable, raised icons only. Send None on leave or tracking loss. */
    UFUNCTION(BlueprintCallable, Category="Concert|UI") void SetUIIconHover(FName IconId, bool bRightHand=false);
    UPROPERTY(EditAnywhere, Category="Audio|UI", meta=(ClampMin="0", ClampMax="1")) float UIVolume = .85f;
    UPROPERTY(EditAnywhere, Category="Audio|UI") FJXUIClip UIAccept;
    UPROPERTY(EditAnywhere, Category="Audio|UI") FJXUIClip UIBack;
    UPROPERTY(EditAnywhere, Category="Audio|UI") FJXUIClip UITurn;
    UPROPERTY(EditAnywhere, Category="Audio|UI") TArray<FJXUIClip> UIClicks;
    UPROPERTY(EditAnywhere, Category="Audio|UI") TArray<FJXUIClip> UIHovers;
    UPROPERTY(EditAnywhere, Category="Concert|Rift", meta=(ClampMin="95",ClampMax="145",Units="cm"))
    float RiftReachCm = 110.f;
    void InputKey(FKey Key);
    void QueueMouseEdge(FKey Key, bool Pressed, double PlatformSeconds);
    double PlatformTimeForSongStamp(double SongStamp) const;
    void Draw(AHUD& HUD, float Width, float Height) const;
    UPROPERTY(EditAnywhere, Category="Concert") TArray<FJXRoomSong> Songs;
    UPROPERTY(EditAnywhere, Category="Audio|Combat") TArray<TObjectPtr<USoundBase>> GoodBossHitSounds;
    UPROPERTY(EditAnywhere, Category="Audio|Combat") TArray<TObjectPtr<USoundBase>> PerfectBossHitSounds;
    UPROPERTY(EditAnywhere, Category="Audio|Combat") TArray<TObjectPtr<USoundBase>> WallBreakSounds;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Room") TObjectPtr<UJXFractureRoom> Room;
    UPROPERTY(EditAnywhere, Category="Timing", meta=(ClampMin=".02",ClampMax=".16")) float PerfectSeconds = .095f;
    UPROPERTY(EditAnywhere, Category="Timing", meta=(ClampMin=".06",ClampMax=".32")) float GoodSeconds = .170f;
    UPROPERTY(EditAnywhere, Category="Timing|Punch", meta=(ClampMin=".02",ClampMax=".32",Units="s")) double PerfectPunchSeconds = FJXPunchTiming::DefaultPerfect;
    UPROPERTY(EditAnywhere, Category="Timing|Punch", meta=(ClampMin=".05",ClampMax="1.5",Units="s")) double GoodPunchEarlySeconds = FJXPunchTiming::DefaultGoodEarly;
    UPROPERTY(EditAnywhere, Category="Timing|Punch", meta=(ClampMin=".05",ClampMax="1.5",Units="s")) double GoodPunchLateSeconds = FJXPunchTiming::DefaultGoodLate;
    UPROPERTY(EditAnywhere, Category="Timing", meta=(ClampMin=".5",ClampMax="2")) float TelegraphSeconds = 1.15f;
    /** Shortest approach permitted after the previous late window closes. */
    UPROPERTY(EditAnywhere, Category="Timing", meta=(ClampMin=".30",ClampMax="1",Units="s")) float MinimumCueLead = .48f;
    UPROPERTY(EditAnywhere, Category="Timing", meta=(ClampMin="-.3",ClampMax=".3")) float AVOffsetSeconds = 0.f;
    UPROPERTY(EditAnywhere, Category="Timing|Guard", meta=(ClampMin=".01",ClampMax=".5",Units="s")) float GuardPerfectLeadSeconds=.070f;
    UPROPERTY(EditAnywhere, Category="Timing|Guard", meta=(ClampMin=".01",ClampMax=".2",Units="s")) float GuardPerfectHalfWindowSeconds=.065f;
    UPROPERTY(EditAnywhere, Category="Input") bool bMouseGuard = true;
    UPROPERTY(EditAnywhere, Category="Patrol", meta=(ClampMin="15",ClampMax="160",Units="cm/s")) float PatrolSpeed = 64.f;
    UPROPERTY(EditAnywhere, Category="Patrol", meta=(ClampMin="15",ClampMax="240")) float PatrolAcceleration = 83.f;
    UPROPERTY(EditAnywhere, Category="Patrol", meta=(ClampMin="40",ClampMax="350",Units="cm")) float PatrolLegCm = 165.f;
    UPROPERTY(EditAnywhere, Category="Patrol", meta=(ClampMin="0.1",ClampMax="1.5",Units="s")) float StationHold = .38f;
    UPROPERTY(EditAnywhere, Category="Player", meta=(ClampMin="105",ClampMax="205",Units="cm")) float DesktopEyeHeight = 154.f;
    UPROPERTY(EditAnywhere, Category="Player", meta=(ClampMin="25",ClampMax="75",Units="cm")) float GuardReach = 48.f;
    /** T5.1 held orb size at the fingertips, independent of flight and contact. */
    UPROPERTY(EditAnywhere, Category="Player|Water Glove", meta=(ClampMin=".25",ClampMax=".75"))
    float WaterGloveScale = .54f;
    UPROPERTY(EditAnywhere, Category="Player|Water Glove", meta=(ClampMin=".02",ClampMax=".25",Units="s"))
    float WaterGloveHideSeconds = .09f;
    UPROPERTY(EditAnywhere, Category="Player|Water Glove", meta=(ClampMin=".1",ClampMax=".7",Units="s"))
    float WaterGloveGatherSeconds = .22f;
    UPROPERTY(EditAnywhere, Category="Projectile", meta=(ClampMin="3",ClampMax="14",Units="cm")) float BallRadiusCm = 8.5f;
    UPROPERTY(EditAnywhere, Category="Projectile", meta=(ClampMin=".12",ClampMax=".48",Units="s")) float CounterFlightSeconds = .26f;
    UPROPERTY(EditAnywhere, Category="Battle", meta=(ClampMin="1",ClampMax="30")) int32 MaxPlayerHP=5;
    UPROPERTY(EditAnywhere, Category="Battle", meta=(ClampMin="1",ClampMax="100")) int32 MaxBossHP=8;
    UPROPERTY(EditAnywhere, Category="Battle|City", meta=(ClampMin="1",ClampMax="30")) int32 CityPlayerHP=10;
    UPROPERTY(EditAnywhere, Category="Battle|City", meta=(ClampMin="450",ClampMax="800",Units="cm/s"))
    float CityIncomingSpeedCmPerSecond=500.f;
    UPROPERTY(EditAnywhere, Category="Battle|Score", meta=(ClampMin="0",ClampMax="10000")) int32 GoodBossScore=100;
    UPROPERTY(EditAnywhere, Category="Battle|Score", meta=(ClampMin="0",ClampMax="10000")) int32 PerfectBossScore=150;
    UPROPERTY(EditAnywhere, Category="Battle|Score", meta=(ClampMin="0",ClampMax="10000")) int32 BossCoreBonusScore=50;
    UPROPERTY(EditAnywhere, Category="Battle|Shot", meta=(ClampMin="15",ClampMax="300",Units="cm"))
    FVector BossBodyHalfExtentCm=FVector(62.,70.,92.);
    UPROPERTY(EditAnywhere, Category="Battle|Score", meta=(ClampMin="0",ClampMax="10000")) int32 PerfectGuardScore=100;
    UPROPERTY(EditAnywhere, Category="Battle|Shot", meta=(ClampMin="2600",ClampMax="8400",Units="cm/s")) float PlayerShotSpeedCmPerSecond=3600.f;
    UPROPERTY(EditAnywhere, Category="Battle|Shot", meta=(ClampMin="300",ClampMax="3500",Units="cm")) float PlayerShotRangeCm=2400.f;
    void StepPlayer(APawn& Pawn,const FVector& Direction,float DeltaSeconds) const;
private:
    friend class FJXRiftSelect;
    void InitUIClips();
    void PlayUIClip(TWeakObjectPtr<UAudioComponent>& Voice, const FJXUIClip& Clip, const TCHAR* Kind, float FadeIn = 0.f);
    void OnRiftTurn();
    void OnRiftConfirm(int32 Entry);
    void StopRiftTurn();
    void TickUIAudio(APlayerController& PC, float Dt);
    void UpdateCustomIconHover(FVector2D Pointer, FVector2D View);
    void UpdateIconPointer(int32 Pointer, FName IconId);
    void ClearUIFocus();
    void StopUIAudio();
    FRandomStream UISoundRandom;
    TWeakObjectPtr<UAudioComponent> UIButtonVoice, UIHoverVoice, UITurnVoice;
    FName ButtonContacts[2]{};
    FName IconPointers[3]{}; // left hand, right hand, desktop pointer
    float CustomIconLift[3]{};
    double UITurnBegan = -1., UILastTurn = -1.;
    friend struct FJXRiftRegression;
    friend struct FJXSongMenuRegression;
    TSharedPtr<class FJXRiftSelect> RiftSelect;
    friend struct FJXWallEditorRegression;
    friend struct FJXElementHitPreview;
    friend struct FJXGloveRewardRegression;
    friend struct FJXThunderPreview;
    friend struct FJXAstralIntegrationRegression;
    friend struct FJXAstralPhaseRegression;
    friend class AJXAstralPerformancePreview;
    friend struct FJXCityHandPhaseRegression;
    friend struct FJXPulseGroveRegression;
    friend class AJXWallMode;
    TOptional<FTransform> LockedFront;
    // Gameplay keeps the opening dial's heading. The destruction surface
    // retains its independent, measured transform in the tracking space.
    TOptional<FTransform> SelectorFront() const;
    FTransform StageFrame() const;
    TOptional<FTransform> StartPanelPose;
    uint32 StartPanelRevision=0;
    void CaptureStartPanel(bool bNewStart=false);
    void ResetStartPanel();
    bool LockRoundFront();
    bool RoundOriginValid() const;
    bool QueueRoomEntry(bool bLesson);
    void CompleteRoomEntry();
    // The normal rules page stays interactive while measurements arrive.
    bool bWaitingForWall=false;
    bool bStartOnWall=false;
    bool bWallPractice=false;
    bool bNextProbeIsMesh=true;
    uint32 LockedOriginRevision=0;
    double NextStagePoseLog=0.;
    uint64 LastWallRevision=0;
    double NextWallProbe=0.;
#if WITH_EDITOR
    double SimulatedWallReadyAt=0.;
#endif
    bool bMobileCamera=false;
    bool bStagePerformanceRequested=false;
    int32 AppliedQuality=INDEX_NONE;
    double PrecacheDeadline=0.;
    void SetStagePerformance(bool bCombat);
    void UpdateXRRoom();
    friend class AJXWristUI;
    UPROPERTY(Transient) TObjectPtr<class AJXWristUI> WristUI;
    bool WristCapturesInput() const;
    void RefreshWristGloves();

    enum class EState { Songs, Custom, ChartAuthor, CityRewards, Rules, Loading, Preroll, Playing, Paused, CityDefeated, Tail, Results, Practice };
    TSharedPtr<struct FJXPractice> Practice;
    UPROPERTY(Transient) TObjectPtr<class UWidgetComponent> PracticeBoard;
    UPROPERTY() TObjectPtr<class UPointLightComponent> RoomLamp;
    void BeginPractice();
    void EndPractice();
    void TickPractice(APlayerController& PC,float Dt);
    bool PracticePointer() const;
    bool PracticeAllowsPunch() const;
    void PracticePunch(int32 Hand,const FVector& Direction);

    enum class ECityDesktopInput : uint8 { None, Shield, ShiftLeft, ShiftRight, LeanLeft, LeanRight };
    enum class ECityCosmetic : uint8 { Default, Thunder, Fire, Wind };
    static constexpr int32 GloveDodgeGoal = 5;
    static constexpr int32 GlovePerfectGoal = 10;
    int32 GloveScoreGoal() const { return 15 * FMath::Max(1, PerfectBossScore); }
    static constexpr double CityComboWindowSeconds=.65;
    static constexpr double ActionSwitchSeconds=.50;
    static constexpr double ReactionPreviewSeconds=1.65;
    static constexpr double PulseFreeBreakSeconds=15.;
    static constexpr double PulseSwordMaxTravelSeconds=1.60;
    static constexpr double PulseSwordWindupSeconds=.55;
    // Last chair clearance, condensed assembly, and the longest sword tell.
    static constexpr double PulseTransitionSeconds=.35+1.50+PulseSwordMaxTravelSeconds+PulseSwordWindupSeconds;
    static constexpr double MinimumBluePreviewSeconds=.40;
    static constexpr double DoubleContactReserve=.32;
    struct FCityRewardProfile
    {
        int32 Dodges=0, BestPerfects=0;
        int32 CityScore=0, AstralScore=0;
        ECityCosmetic Equipped=ECityCosmetic::Default;
    };
    FCityRewardProfile CityRewards;
    int32 RunPerfects=0, PerfectStreak=0, BestPerfectStreak=0;
    void BreakPerfectStreak();
    TArray<FJXPlayResult> PlayHistory;
    int32 HistoryPage=0;
    bool bHistory=false;
    int32 HistoryPageCount() const { return FMath::Max(1,FMath::DivideAndRoundUp(PlayHistory.Num(),FJXPlayResult::PageSize)); }
    void OpenHistory();
    void RecordResult();
    double PerfectNoticeTime = -10.;
    TSet<int32> GloveDodgeCues;
    TSet<int32> CityPreciseDodgeCues,CityDualHandInterruptCues;
    TSet<int32> HeavyTransferSources, EmpoweredGuardCues;
    FString CityRewardStatus;
    bool bCityRewardsLoaded=false,bCityRewardsDirty=false,bCityRewardsFromResults=false;
    struct FNote
    {
        double Time=0.;
        bool Attack=false;
        int32 Wall=INDEX_NONE;
        float Lateral=0.;
        float Height=0.;
        FName Id;
        FString ReferenceId;
        double Lead = 0.;
        double Early = 0.;
        double Late = 0.;
        double Response = 0.;
        FString ResponseReferenceId;
        bool bHeavyOnly=false;
        double DefenseBeat=-1., ResponseBeat=-1.;
        bool bManualHeavy=false;
        int32 ManualBeat=INDEX_NONE, ManualResponseBeat=INDEX_NONE;
        uint32 PulseVariation=0;
        double PulseRelease=-1.;
        bool bChairDouble=false; // Two hands on one flying chair. No boss response.
        bool bPulseDouble=false; // The two-hand input does not require a later guard.
        bool HasHeavyProjectile() const { return bPulseDouble || bHeavyOnly || (Attack && Response>Time); }
    };
    struct FManualBeat
    {
        FName Id;
        int64 Sample;
        int32 Lane;
        int32 Cue;
        double Time;
    };
    TArray<FManualBeat> ManualBeats;
    mutable int32 NextManualBeatPreview=0, NextManualBeatCenter=0;
    struct FCityRecordedMark
    {
        int64 Sample=0;
        bool bAttack=false;
        bool bHeavyArrival=false;
        int32 Lane() const { return bHeavyArrival?2:bAttack?1:0; }
        void SetLane(int32 Value) { bAttack=Value==1; bHeavyArrival=Value==2; }
    };
    // Derived from the selected level, both in the recorder and when a round starts.
    struct FChartWindow
    {
        double MobStart=0., MobEnd=0., BossStart=0.;
        int64 FirstHand=-1, LastHand=-1;
        double EntranceGuard=-1.;
        bool IsMob(double Time) const { return Time>=MobStart && Time<MobEnd; }
        bool IsFixed(int64 Sample) const { return Sample==FirstHand || Sample==LastHand; }
        bool Accepts(double Time,int32 Lane) const { return Time>=BossStart || (IsMob(Time) && Lane!=0); }
    };
    FChartWindow ChartWindow;
    TArray<FCityRecordedMark> CityRecordedMarks;
    struct FChartUndo { TArray<FCityRecordedMark> Marks; int32 Selected; };
    TArray<FChartUndo> ChartUndo;
    enum class EChartDrag { None, Mark, Timeline };
    TSharedPtr<struct FJXChartTouch> ChartTouch;
    EChartDrag ChartDrag=EChartDrag::None;
    int32 ChartSelection=INDEX_NONE;
    double ChartViewStart=0., ChartViewLength=14.;
    double ChartDragStartX=0., ChartDragStartY=0., ChartDragViewStart=0.;
    int64 ChartDragSample=0;
    bool bChartDragEdited=false, bChartFollow=true;
    bool bCityRecorderDirty=false, bChartDraftOnly=false;
    double CityRecorderDiscardWarningUntil=0.;
    FString CityRecorderMessage;
    struct FWaterIntercept
    {
        FVector Surface;
        FVector Display;
    };
    struct FBreachVolley
    {
        int32 Cue=INDEX_NONE, Face=INDEX_NONE;
        FVector Origin=FVector::ZeroVector, Target=FVector::ZeroVector, Previous=FVector::ZeroVector;
        FVector Crossing=FVector::ZeroVector;
        double Warning=0., Fire=0., Arrival=0., LastSweep=0., AttackEnd=-1., BreachDefensePreview=-1.;
        // The body sweep stays independent of the presentation at the membrane.
        TOptional<FWaterIntercept> WaterIntercept;
        bool bLaunched=false, bResolved=false, bInterrupted=false, bStopped=false;
        bool bAttackSettled=false;
        bool bHeadTarget=false, bGuardCounterCore=false, bBrokePassage=false, bOpeningShot=false;
        bool bApproachGuard=false;
        bool bGuardAimLocked=false;
        bool bAwaitingLateGuard=false;
        bool bPlayedGuardSound=false;
        bool bBossApproachStarted=false;
        bool bDodgePoseCaptured=false, bDodgeTracksHeadset=false;
        uint32 DodgeTrackingGeneration=0;
        FVector DodgeLaunchAnchor=FVector::ZeroVector, DodgeLaunchTracking=FVector::ZeroVector;
        TWeakObjectPtr<UAudioComponent> BossApproachAudio;
        bool bAstralReleased = false;
        bool bAstralBig = false;
        int32 LockedWallFace=INDEX_NONE;
        double LockedWallTime=-1.;
        uint8 CityCoreHands=0,CityCoreScoredHands=0;
        double CityCoreFirstHit=-100., FirstPairInput=-100.;
        TWeakObjectPtr<UStaticMeshComponent> Ball, Trail, ChargeBand;
        TWeakObjectPtr<AActor> AstralBoltVisual;
        TWeakObjectPtr<UStaticMeshComponent> AstralOpticalWake;
        TWeakObjectPtr<UNiagaraComponent> AstralFlightFX;
        TWeakObjectPtr<UNiagaraComponent> CityMageNormalProjectile;
        TArray<TWeakObjectPtr<UNiagaraComponent>> CityCarFlames;
        TWeakObjectPtr<UStaticMeshComponent> CityMageNormalCore;
        TWeakObjectPtr<UNiagaraComponent> CityMageProjectileStaff;
        FTransform CarRelease = FTransform::Identity;
        FVector CarDisplayTarget = FVector::ZeroVector;
        double CarSpin = 0.;
        double CityMagePromotedAt = -1.;
        TWeakObjectPtr<UProceduralMeshComponent> PulseWave;
    };
    struct FPulseStrike
    {
        TWeakObjectPtr<UAnimSequenceBase> Clip;
        TWeakObjectPtr<UAnimNotify_PlayNiagaraEffect> Release;
        double ReleaseTime = 0.;
        FVector SwingNormal = FVector::ZeroVector;
    };
    struct FPulseWake
    {
        TWeakObjectPtr<UProceduralMeshComponent> Mesh;
        double Fire, Arrival;
    };
    TArray<FPulseWake> PulseWakes;
    TSharedPtr<JXKatana::FOptics> PulseOptics;
    TSharedPtr<FJXPulseWard> PulseWard;
    UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInterface>> PulseWaveMaterials;
    TArray<FPulseStrike> PulseStrikes;
    TSharedPtr<FJXPulseRoute> PulseRoute;
    UPROPERTY(Transient) TObjectPtr<UJXPulseAttackLibrary> PulseAttackLibrary;
    UPROPERTY(Transient) TArray<TObjectPtr<UAnimSequenceBase>> PulsePlaybackClips;
    double PulseLastTime = 0., PulseWindupStart = 0., PulseRecoveryEnd = 0.;
    int32 PulseStrikeCue = INDEX_NONE, PulseStrikeIndex = INDEX_NONE;
    bool bPulseStrikeReleased = false, bPulsePlayerOpened = false;
    TArray<FBreachVolley> BreachVolleys;
    struct FBossPassAudio
    {
        TWeakObjectPtr<UAudioComponent> Audio;
        FVector Origin=FVector::ZeroVector, Velocity=FVector::ZeroVector;
        double Start=0., Falloff=0.;
    };
    TArray<FBossPassAudio,TInlineAllocator<4>> BossPassSounds;
    FVector BossDodgePreviousTracking=FVector::ZeroVector, BossDodgeLatestTracking=FVector::ZeroVector;
    double BossDodgePreviousTrackingAt=-1., BossDodgeLatestTrackingAt=-1.;
    uint32 BossDodgeTrackingGeneration=0;
    bool bBossVolleyAudioPaused=false;
    TArray<int32> BreachPlanOrder;
    int32 BreachNextPlan=0, BreachCoreCue=INDEX_NONE, BreachDefenseCue=INDEX_NONE;
    uint32 BreachPatrolSeed=0;
    FBox BreachRoomBounds{ForceInit};
    double BreachVisualRadius=0.;
    int32 LastClearanceSecond=INDEX_NONE;
    int32 BreachOpeningCue=INDEX_NONE;
    double BreachOpeningBeat=-100.;
    bool bOpeningBreachShotScheduled=false;
    EState State = EState::Songs;
    UPROPERTY(Transient) TObjectPtr<class UJXOpeningSession> OpeningSession;
    void UpdateLobbyMusic();
    // One opening title per concert. Returning to Songs keeps the selection screen.
    bool bTitleActive = false;
    float TitleElapsed = 0.f;
    float TitleExitElapsed = -1.f;
    TSharedPtr<FJXTitleTouch> TitleTouch;
    void CloseTitle();
    TArray<FNote> Notes;
    TSharedPtr<FJXWallTrack, ESPMode::ThreadSafe> Track;
    UPROPERTY() TObjectPtr<UAudioComponent> Audio;
    UPROPERTY() TObjectPtr<UJXWallWave> Wave;
    UPROPERTY() TObjectPtr<ULevelStreamingDynamic> Stream;
    UPROPERTY(Transient) TObjectPtr<ULevelStreamingDynamic> RiftPreload;
    int32 RiftPreloadSong = INDEX_NONE;
    ULevelStreamingDynamic* LoadHiddenStage(int32 Choice);
    void PreloadRiftStage(int32 Choice);
    TWeakObjectPtr<AJXAstralEyeSky> AstralEyeSky;
    TWeakObjectPtr<AJXAstralSceneTransition> AstralScene;
    TWeakObjectPtr<AJXAstralOculusSwarm> AstralOculus;
    TWeakObjectPtr<AJXCityHandPhase> CityHandPhase;
    TSharedPtr<FJXCityCarFleet> CityCars;
    UPROPERTY(Transient) TObjectPtr<UCurveFloat> CityThrowTiming;
    struct FAstralEyeBeat
    {
        double Time;
        bool bDouble;
    };
    TArray<FAstralEyeBeat> AstralEyeBeats;
    static constexpr double AstralFreeBreakSeconds = 15.;
    FTransform AstralBossAuthoredPose;
    FTransform AstralBossLandedTransform;
    FTransform AstralBossTakeoffTransform;
    double AstralTransitionTime=60., AstralBossJumpTime=68., AstralBossLandTime=70.75;
    double AstralBossApproachStartTime=72.75, AstralBossRevealAlpha=0.;
    double AstralEntrancePoseTime=-1.;
    bool bPartitionAstralChart=false;
    bool bPartitionCityHandChart=false;
    bool bAstralPlayerOpened=false, bAstralTransitionStarted=false, bAstralBossReady=false;
    bool bAstralBossJumping=false, bAstralBossLanded=false, bAstralSceneComplete=false;
    TSet<int32> AstralApproachSkippedPunches;
    TArray<int32> AstralDeferredPunches;
    UPROPERTY() TArray<TObjectPtr<UMaterialInterface>> AstralEntranceVariants;
    UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInterface>> AstralEntranceOriginals;
    UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> AstralEntranceMIDs;
    bool bAstralSpaceHeld=false;
    double AstralGuardTapEnd=-1.;
    UPROPERTY() TObjectPtr<AActor> Boss;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> InBall;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> ImpactFlash;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> ChargeCore;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> BreachShield;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> BreachTrail;
    UPROPERTY(Transient) TObjectPtr<UClass> AstralBoltVisualClass;
    UPROPERTY(Transient) TObjectPtr<UNiagaraSystem> AstralChargeSystem;
    UPROPERTY(Transient) TObjectPtr<UNiagaraSystem> AstralFlightSystem;
    UPROPERTY(Transient) TObjectPtr<UNiagaraSystem> AstralDeathSystem;
    UPROPERTY(EditAnywhere, Category="Audio|Combat") TArray<TObjectPtr<USoundBase>> AstralFinaleImpactSounds;
    UPROPERTY(EditAnywhere, Category="Audio|Combat") TObjectPtr<USoundBase> AstralFinaleChargeSound;
    TWeakObjectPtr<UNiagaraComponent> AstralDeathFX;
    TWeakObjectPtr<class AJXAstralDeathStorm> AstralDeathStorm;
    TArray<TWeakObjectPtr<UAudioComponent>,TInlineAllocator<4>> AstralFinaleVoices;
    TWeakObjectPtr<UNiagaraComponent> AstralMuzzleFX[2];
    int32 AstralMuzzleCue[2] = { INDEX_NONE, INDEX_NONE };
    double AstralMuzzleStart[2] = {};
    UPROPERTY() TObjectPtr<UStaticMeshComponent> ContactFlash;
    UPROPERTY() TObjectPtr<USceneComponent> Muzzle;
    struct FPatrolLeg { FVector Start,End; double Begin,Duration; };
    TArray<FPatrolLeg> Patrol;
    FTransform RoomFrame;
    int32 PlayerHP=5, BossHP=8, Score=0;
    double ShotImpactTime=-100., TutorialHoldUntil=0.;
    bool bIncomingThreat=false,bIncomingBlockedAtCue=false,bShotActive=false;
    bool bTutorialWallMarked=false;
    FVector IncomingStop=FVector::ZeroVector,TutorialWallPoint=FVector::ZeroVector;
    TSet<int32> ScoredShotNotes;
    FVector IncomingWaypoint=FVector::ZeroVector;
    double IncomingWaypointAlpha=0.;
    FVector StandingOrigin;
    double PatrolPeriod=0., ContactTime=-10., LastPatrolTime=-1.;
    int32 CueWall=INDEX_NONE;
    FVector Origin, Impact, Guard;
    FVector FilteredGuard, LaunchEye, LaunchLook;
    bool bInboundStruck=false, bOutboundStruck=false, bReached=false, bSightMoved=false;
    double PreviousFlightTime=0., DissolveTime=-10.;
    struct FMouseEdge
    {
        double Seconds;
        bool Left,Down;
        FVector2D Pointer=FVector2D(-1.,-1.);
        ECityDesktopInput CityControl=ECityDesktopInput::None;
    };
    TArray<FMouseEdge> MouseEdges;
    bool bResultsPointer=false;
    bool bDesktopSpaceGuardHeld=false, bGuardPoseRaised=false;
    double PlatformNow=0., PlatformBefore=0., SongBefore=0.;
    double AudioFinishedAt=0., FrameSongTime=0.;
    double RingClock=0., RingFrameAt=-1.;
    mutable FVector2D CueCenter=FVector2D::ZeroVector;
    mutable double CueCenterAt=-1., CueCenterKey=-1.;
    mutable FJXActionHints ActionHints;
    double PostAudioVisualSeconds=0.;
    mutable int32 LastBreachRingLog=INDEX_NONE;
    mutable int32 LastBreachDefenseRingLog=INDEX_NONE;
    mutable int32 LastGuardPerfectRingLog=INDEX_NONE;
    mutable TSet<int32> LoggedQueuedAttackRings, LoggedQueuedDefenseRings;
    mutable TSet<int32> DrawnAttackWarnings, DrawnGuardWarnings;
    FVector BreachTarget=FVector::ZeroVector;
    double BreachArrivalTime=0., BreachPreviewStart=0.;
    bool bBreachTargetVisible=false;
    FRandomStream BreachHitRandom;
    int32 BreachFlashCue=INDEX_NONE;
    FVector BreachFlashTarget=FVector::ZeroVector;
    double BreachFlashTime=-100., BreachFlashPlatform=-100., BreachDamageTime=-100.;
    bool bBreachFlashBlocked=false;
    bool bBreachFlashPerfect=false;
    bool bCityDodgeFlash=false;
    FVector2D CityPoseFrom=FVector2D::ZeroVector,CityPoseTo=FVector2D::ZeroVector;
    double CityPoseChangedAt=-100.,CityDodgeStartedAt=-100.,CityLastDodgeAwardedStart=-100.;
    FVector CityDodgeStartOffset=FVector::ZeroVector;
    uint8 CityPoseKeys=0;
    struct FOutgoingShot
    {
        // Only the artwork starts at the live knuckles. Keep the sweep and beat times intact.
        FVector VisualOffset=FVector::ZeroVector;
        // The sweep follows this point even if the cosmetic fist wave has already ended.
        FVector Position=FVector::ZeroVector;
        TWeakObjectPtr<AFistWave> FlightVisual;
        TWeakObjectPtr<AJXWaterBolt> WaterFlight;
        bool bThunderFlight=false;
        FVector From=FVector::ZeroVector,To=FVector::ZeroVector;
        double Spawn=0.,Duration=0.,Raw=-100.,Calibrated=-100.;
        int32 Cue=INDEX_NONE,Hand=1;
        uint64 Order=0;
        bool bActive=false,bOnBeat=false,bPerfect=false,bPlayedPunchSound=false;
    };
    TArray<FOutgoingShot> OutgoingShots;
    UPROPERTY(Transient) TSubclassOf<AFistWave> PlayerWaveClass;
    UPROPERTY(Transient) TSubclassOf<AHissBurst> PlayerImpactClass;
    UPROPERTY(Transient) TObjectPtr<USkeletalMeshComponent> PlayerHands[2];
    UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> PlayerGlints[2];
    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> PlayerAirWrap;
    FTransform PlayerForearmFrames[2];
    TOptional<FQuat> DesktopHandTurn[2];
    FVector PlayerForearmAxis[2]={FVector::UpVector,FVector::UpVector};
    double ArmExtension[2]={};
    double ArmStartExtension[2]={};
    double ArmGrip[2]={};
    TOptional<FTransform> ArmMenuFrame[2];
    double WristBlend=0.;
    double CombatBlend=0.;
    TSharedPtr<struct FJXThunderGlove> ThunderGlove;
    TSharedPtr<struct FJXFireGlove> FireGlove;
    TWeakObjectPtr<ANatureWater> WaterGloves[2];
    TWeakObjectPtr<AJXWaterShield> WaterShield;
    UPROPERTY(Transient) TSubclassOf<AJXWaterBolt> WaterBoltClass;
    TArray<TWeakObjectPtr<AJXWaterBolt>> WaterCasts;
    TSharedPtr<struct FJXGloveTracking> GloveTracking;
    TSharedPtr<struct FJXMobileFeedback> XRFeedback;
    friend struct FJXMobileFeedback;
    bool UsesGloveAim() const;
    FVector GloveOrigin(int32 Side, const FVector& Fallback) const;
    UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> HandWindows[2];
    bool bLoggedBothOrbs=false;
    UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> TrackedAir[2];
    UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> PalmLight[2];
    int32 PalmStyle[2]={INDEX_NONE,INDEX_NONE};
#if WITH_EDITOR
    int32 ReviewStyle=INDEX_NONE;
#endif
    bool bOwnsTrackedGuard=false;
    FRotator GuardStance=FRotator::ZeroRotator;
    UPROPERTY(Transient) TObjectPtr<UVoidShieldComponent> PlayerShieldFX;
    TArray<TWeakObjectPtr<AActor>> PlayerEffectActors;
    float PlayerPunchAge[2]={1.f,1.f};
    float PlayerBraceAlpha=0.f;
    uint64 NextShotOrder=0;
    int32 CityCoreHitCount=0;
    struct FCityEffectSlot
    {
        TWeakObjectPtr<UStaticMeshComponent> Mesh;
        TWeakObjectPtr<UMaterialInstanceDynamic> Material;
        FVector Origin=FVector::ZeroVector,Travel=FVector::ZeroVector,StartScale=FVector::OneVector;
        FQuat Rotation=FQuat::Identity;
        FLinearColor Tint=FLinearColor::White;
        double Start=-1.,Duration=0.;
        float Strength=0.f;
        bool bAccent=false,bHissSurface=false;
    };
    TArray<FCityEffectSlot> CityEffectSlots;
    double AcceptedStamp=-1.;
    bool bInputPerfect=false, bTimingQA=false;
    bool bGuardConsumed=false, bPausedInTail=false;
    FString Message, Feedback, LocalPath;
    int32 Song=0, Index=0, LastCue=INDEX_NONE, Blocks=0, Attacks=0, Misses=0;
    uint32 PlaybackRun=0;
    double GuardOn=-100., GuardOff=-100.;
    double Playhead=0., LastAudioUpdate=0., LastPCMTime=0., FeedbackTime=-10., LoadStarted=0.;
    float Confidence=0.f;
    double LocalOffset=0., LocalBPM=120.;
    TArray<double> PulseBeatTimes;
    bool bAnalyzingPulse=false;
    float PulseProgress=0.f;
    TSharedPtr<FJXPulseImport, ESPMode::ThreadSafe> PulseImport;
    bool bPulseLibrary=false, bPulseHard=false;
    int32 PulsePreset=INDEX_NONE;
    void OpenPulseLibrary();
    void BeginPulseImport(const FString& Path, int32 Preset=INDEX_NONE);
    void CancelPulseImport();
    void PollPulseImport();
    bool PrepareCustomTrack();
    bool bGuard=false, bManualOffset=false, bPreview=false, bPrepared=false, bWon=false, bAudioDone=false;
    bool bAwaitingPCM=false;
    bool SelectTrack(int32 Choice,bool bAudioOnly=false);
    bool bChartPicker=false, bPlayerCharts=false;
    // The active song stays paused on its original mixer voice during editing.
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> PausedSong;
    UPROPERTY(Transient) TObjectPtr<UJXWallWave> PausedWave;
    struct FChartReturn
    {
        EState From;
        double Time, PCM, FinishedAt, VisualTail;
        bool Done;
        uint32 Run;
        FChartWindow Window;
    };
    FChartReturn ChartReturn{};
    TArray<FCityRecordedMark> ChartSessionStart;
    void EditCurrentChart();
    void ReturnFromChart();
    void BeginChartEditor();
    void OpenChartPicker(bool bPersonal=false);
    void OpenChartRecorder(int32 Choice,bool Hard=false,int32 Preset=INDEX_NONE);
    bool ApplyPresetEdits(TArray<FJXWallNote>& Generated,const FJXWallChartLimits& Limits,double Offset);
    FString PulsePlacementError(const FCityRecordedMark& Mark,const FCityRecordedMark* Previous) const;
    bool ValidatePresetMarks(const TArray<FCityRecordedMark>& Sorted,FString& Error,int32* FailedIndex=nullptr) const;
    FString ChartWaveName() const;
    bool ReadRecorderTiming();
    void SyncRecorderMarks();
    bool CheckChartPlacement(int64 Sample,int32 Lane,int32 Ignore=INDEX_NONE);
    void SeedChartRecorder();
    void ChartRecorderKey(FKey Key);
    void TickChartRecorder(APlayerController& Player);
    void SeekChartRecorder(double Seconds,bool bResume);
    void AddChartMark(int32 Lane,double Seconds);
    void RememberChartEdit();
    void SaveChartRecording(bool bRecoveryOnly);
    bool LoadManualChart(TArray<FNote>& OutNotes,FString& Error);
    void CompileManualChart(const TArray<FCityRecordedMark>& Marks,int32 Version,TArray<FNote>& OutNotes);
    bool ReadFixedChart(bool bPreferManual=true);
    double MinimumBeatGap() const;
    double CueLead(int32 NoteIndex) const;
    double CueEarly(const FNote& Note) const;
    double CueLate(const FNote& Note) const;
    FJXPunchTiming GetPunchTiming() const;
    bool IsBreachBattle() const;
    bool IsAstralBossStage() const;
    bool IsPulseGroveStage() const;
    bool UsesSpaceGuard() const;
    bool PreparePulseBoss();
    TSharedPtr<FJXPulseChairs> PulseChairs;
    UPROPERTY(Transient) TArray<TObjectPtr<UObject>> PulseChairAssets;
    bool PreparePulseChairs();
    void OnPulseBreach(double Stamp);
    void TickPulseFlights();
    bool TryPulseChairPunch(double Stamp,int32 Hand,const FVector& Eye,const FVector& Aim);
    bool GetPulseChairPrompt(FJXAstralOculusPrompt& Prompt,TArray<FJXAstralOculusPrompt>& Following) const;
    bool PulseCombatReady() const;
    void TickPulseEntrance();
    bool UpdatePulseFinale(double Visual);
    double PulseSwordFireTime(double Beat) const;
    void TickPulseWakes(bool bClear);
    void TickPulseBoss();
    void PlayPulseHit(const FVector& Impact, const FVector& Travel, bool bProxy);
    void StartPulseStrike(const FBreachVolley& Volley);
    void LaunchPulseSword(FBreachVolley& Volley);
    void UpdatePulseSword(FBreachVolley& Volley, const FVector& Position, double Alpha);
    void ClearPulseSword(FBreachVolley& Volley);
    bool IsAstralPhaseRound() const;
    bool HasManualBreachOpening() const;
    bool IsBreachBossCombatOpen() const;
    bool SetupCityHandChart();
    void UpdateCityHandTransition(double SongTime);
    double OpeningFreeBreakTime() const;
    bool SetCityChartTiming(const AJXCityHandPhase& Phase);
    void SetAstralChartTiming(const AJXAstralEyeSky& Sky,const AJXAstralOculusSwarm& Eyes);
    static FName CityEntranceCueName();
    // Authored time from the Boss combat gate to the first defence beat, independent of vehicle speed.
    static constexpr double CityEntranceGuardOffset = 1.830;
    bool IsAstralApproachDefenseOnly() const;
    bool AllowsAstralBossPunch(int32 Cue) const;
    bool SetupAstralPhaseChart();
    void ResetAstralPhase(bool bRestoreScene);
    void SetAstralPhaseTime(double Seconds);
    void UpdateAstralJumpFX(double Seconds);
    void SetAstralEntranceMaterials(float Opacity);
    void RestoreAstralEntranceMaterials();
    void AdvanceAstralEyes();
    bool TryAstralEyePunch(double InputTime, int32 Hand, const FVector& Eye, const FVector& Aim);
    void SetAstralSpaceGuard(bool bPressed, double Stamp);
    void ExpireAstralGuardTap(double Stamp);
    bool OpenAstralFirstBreach(int32 Side, const FVector& Contact);
    void EnterFixedDefeat(double SongSeconds);
    TSharedPtr<FJXAstralGroundRoute> AstralGroundRoute;
    bool BuildAstralGroundRoute();
    void StartAstralApproach(double ImpactTime);
    FVector AstralGroundCenter() const;
    bool IsAstralGroundAirborne() const;
    bool GetAstralGroundSample(FName& Surface, int32& Kind, FVector& SupportPoint, bool& Airborne, bool& Breached, bool& ReachedCube23) const;
    bool PrepareAstralBoss(ULevel* Level);
    AB1DualGunActor* GetAstralBoss() const;
    FVector AstralMuzzleLocation(EB1GunHand Hand) const;
    FVector AstralChestLocation() const;
    FVector AstralHeadLocation() const;
    struct FAstralGuardHit
    {
        double Fraction = 2.;
        FVector Point = FVector::ZeroVector;
        FVector Normal = FVector::ZeroVector;
        FVector AxisA = FVector::ZeroVector, AxisB = FVector::ZeroVector;
        double Radius = 0.;
        FName Bone;
    };
    bool AstralBodyContact(const FVector& Start, const FVector& End, double Radius, FAstralGuardHit& Hit) const;
    struct FGuardRipple
    {
        double Start = -1.;
        TWeakObjectPtr<UProceduralMeshComponent> Mesh;
        TWeakObjectPtr<UMaterialInstanceDynamic> Tint, Discharge;
        TWeakObjectPtr<class UPointLightComponent> ContactLight;
    };
    FGuardRipple GuardRipples[4];
    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> GuardRippleMaterial;
    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> GuardDischargeMaterial;
    void PlayGuardRipple(const FAstralGuardHit& Hit, double Time);
    void UpdateGuardRipples(double Time);
    void ClearGuardRipples();
    void PositionAstralBoss(double SongTime);
    void UpdateAstralPatrol(double SongTime);
    double AstralLastGaitTime = -1.;
    FVector AstralLastGaitPosition = FVector::ZeroVector;
    double AstralHoldStart = -1.;
    double AstralRejoinStart = -1.;
    double AstralLastRouteTime = -1.;
    void TickAstralAttackClock();
    const FB1PerformanceAction* FindAstralShot(const FBreachVolley& Volley, bool bCharge) const;
    void TickAstralMuzzleFX();
    void ClearAstralMuzzleFX();
    void StopAstralAttackPose();
    enum class EAstralFinalPhase : uint8 { None, Settling, Dying };
    EAstralFinalPhase AstralFinalPhase = EAstralFinalPhase::None;
    double AstralFinaleStart = -1., AstralFinaleFadeAt = -1., AstralFinaleEntryAge = 0.;
    int32 AstralFinaleCue = 0;
    double AstralRiseAt = -1.;
    void UpdateAstralRecovery(double Time);
    double AstralFlinchStart = -100.;
    int32 AstralFlinchSide = 1;
    void AstralHitReaction(int32 CueIndex, int32 Hand, double Time, bool bCoreContact, bool bBreak);
    void UpdateAstralFlinch(double Time);
    void SetAstralPaused(bool bPaused);
    void ResetAstralReaction();
    bool bAstralBossHit = false;
    int32 AstralFinishingHand = INDEX_NONE;
    bool IsLastBreachEvent(int32 Cue) const;
    bool IsLastScoredPunch(int32 Cue) const;
    void StartAstralFinale(double Time);
    UAudioComponent* PlayAstralFinaleSound(USoundBase* Sound, float StartOffset);
    void UpdateAstralFinale(double VisualTime);
    void ClearAstralDeathFX();
    double AstralSecondsUntilNextRelease(double Now) const;
    struct FAstralAimWindow
    {
        double Start;
        double Expiry;
    };
    TArray<FAstralAimWindow> AstralAimWindows;
    TOptional<FVector> AstralAimPoint;
    void ReserveAstralAimWindow(const FBreachVolley& Volley);
    double AstralFreeTravelSeconds(double Now) const;
    bool BuildGuardCounter(int32 Cue, double GuardArrival, FBreachVolley& Counter) const;
    UFUNCTION() void OnAstralGunRelease(EB1GunHand Hand, EB1GunMotion Motion, float ShotSeconds);
    int32 AstralAttackCue = INDEX_NONE;
    FName AstralAttackName;
    double AstralReleaseBeat = 0.;
    float AstralReleasePhase = 0.f;
    bool bAstralChargingOnly = false;
    bool bAstralDispatching = false;
    TMap<int32, double> AstralEmpowerTimes;
    bool IsCityPrototype() const;
    bool IsHeavyCoreCharge(const FBreachVolley& Volley) const;
    bool IsHeavyTransferCue(const FBreachVolley& Volley) const;
    bool IsEmpoweredGuard(const FBreachVolley& Volley) const;
    void TransferHeavyToNextGuard(const FBreachVolley& Source, double Deadline);
    double BreachBallRadius(const FBreachVolley& Volley) const;
    void UpdateWaterIntercept(FBreachVolley& Volley,double Time) const;
    void StyleBreachBall(FBreachVolley& Volley);
    bool SpawnAstralBoltVisual(FBreachVolley& Volley);
    void UpdateAstralBoltVisual(FBreachVolley& Volley, const FVector& Position, double VisibilityScale);
    double FixedSinglePunchTime(const FBreachVolley& Volley) const;
    double FixedSinglePunchPreviewStart(const FBreachVolley& Volley) const;
    static double ReactionPreviewStart(double Target);
    bool CanPreviewPunch(const FBreachVolley& Volley) const;
    void SpaceBreachChart(TArray<FNote>& Chart) const;
    static int32 FindBreachOpeningCue(const TArray<FNote>& Chart);
    double BreachAttackPreview(const FNote& Note) const;
    double BreachAttackDeadline(const FNote& Note) const;
    double BreachAttackEnd(const FBreachVolley& Volley) const;
    double GuardPreviewAfterActions(double Arrival,double DesiredStart) const;
    int32 GetPlayerMaxHP() const;
    double OutputLead() const;
    double CueTail(const FNote& Note) const;
    void ResetBreach();
    void ClearBreachVolleys();
    FVector BreachBodyAnchor() const;
    void MoveBreachBoss();
    double BreachWarningStart(const FNote& Note) const;
    double BreachPlanStart(const FNote& Note) const;
    FVector BreachPatrolPosition(double SongTime) const;
    FVector ExteriorBreachPosition(const FVector& DesiredLocal) const;
    double BreachPlateRadius() const;
    double BreachRenderedClearance() const;
    void PlanBreachVolley(int32 CueIndex,double Warning);
    void TickBreachCues();
    void SweepBreachVolley(FBreachVolley& Volley,double ThroughTime);
    bool UsesBossDodgeInput() const;
    void UpdateBossDodgeTracking();
    bool SampleBossDodgeTracking(double SongStamp,FVector& Position) const;
    void CaptureBossVolleyDodgePose(FBreachVolley& Volley) const;
    bool HasBossVolleyDodged(const FBreachVolley& Volley,bool bHeldAtArrival);
    void TickBossVolleyAudio();
    void StopBossVolleyApproach(FBreachVolley& Volley,const TCHAR* Reason);
    void PlayBossVolleyPass(const FBreachVolley& Volley);
    void ClearBossPassAudio();
    void SetBossVolleyAudioPaused(bool bPaused);
    UAudioComponent* CreateBossVolleyAudio(USoundBase* Sound,const FVector& Position,float Volume,float Pitch,float StartOffset,float FadeIn);
    void PlayGuardSound(FBreachVolley& Volley, bool bPerfect, bool bOnInput);
    void JudgeBreach(FBreachVolley& Volley,bool Hit,EJXPunchGrade Grade);
    bool UsesSharedDefenseTiming() const;
    bool UsesGuardTap() const { return IsAstralPhaseRound() || IsPulseGroveStage(); }
    double GuardInputDeadline(double Arrival) const;
    double GuardPerfectLead() const;
    double GuardPerfectCueTime(double Arrival) const;
    double GuardPerfectWindow() const;
    double LegacyGuardPerfectWindow() const;
    void OnBreachShieldHit();
    void OnBreachCoreHit(double ContactTime,const FOutgoingShot& Shot,bool bCoreContact);
    void ScoreCityBossHit(int32 CueIndex,const FOutgoingShot& Shot,double ContactTime,bool bCoreContact);
    void AwardCityCombo(int32 CueIndex,double ContactTime,const FVector& Point);
    void AwardCityDodge(int32 CueIndex,double Arrival,const FVector& Direction);
    FVector2D SampleCityPose(double SongStamp) const;
    FVector CityDodgeOffsetAt(double SongStamp) const;
    void SetCityDodgeInput(ECityDesktopInput Input,bool Down,double Stamp);
    void ResetCityPose();
    void LoadCityRewards();
    void ResetCityRewardRun();
    static const TCHAR* GloveLabel(ECityCosmetic Choice);
    const struct FJXAttackGuide& AttackGuide() const;
    void NoteGloveDodge(int32 CueIndex);
    void AddRhythmScore(int32 Points, bool bPerfect);
    void NoteCityPreciseDodge(int32 CueIndex);
    void NoteCityDualHandInterrupt(int32 CueIndex);
    bool IsCityRewardStage() const;
    bool IsCityCosmeticUnlocked(ECityCosmetic Choice) const;
    bool EquipCityCosmetic(ECityCosmetic Choice);
    ECityCosmetic CityCosmeticForStage() const;
    ECityCosmetic VisibleHandCosmetic() const;
    int32 PresentedGlove=INDEX_NONE;
    bool SaveCityRewards(bool bEquipChange=false);
    void OpenCityRewards(bool bFromResults);
    void CloseCityRewards();
    void OnCityRewardsClick(FVector2D P,FVector2D Size);
    void PrepareCityEffects();
    void EmitCityEffect(const FVector& Origin,const FVector& Axis,const FVector& Travel,const FVector& Scale,double Duration,const FLinearColor& Tint,float Strength,bool bAccent=false);
    void PlayCityFistEffect(bool bLeft,const FVector& Origin,const FVector& Forward);
    void PlayCityDodgeEffect(const FVector& Point,const FVector& Direction);
    void PlayCityInterruptEffect(const FVector& Point,int32 Combo,double Size=1.);
    void TickCityEffects();
    void ResetCityEffects();
    void UpdateFixedBossPresentation(const FBreachVolley* Charge,const FVector& FaceNormal,const FVector& PlateUp,double Lift);
    void ResetFixedBossPresentation();
    void LoadCityMageAssets();
    void PrepareCityMagePresentation();
    void TickCityMagePresentation();
    void ResetCityMagePresentation();
    void UpdateCityMageWard(const USkeletalMeshComponent& Body);
    void UpdateCityMageEntranceFX(const USkeletalMeshComponent& Body);
    void UpdateCityMageStaff(const USkeletalMeshComponent& Body, bool bCharging, double Charge);
    void UpdateCityMageChargeCore(const USkeletalMeshComponent& Body, double Energy, bool bUltimate);
    double CityMageChargeStart(const FBreachVolley& Volley) const;
    double CityMageNormalCastLead(const FBreachVolley& Volley) const;
    double CityMageNormalCastRecovery(const FBreachVolley& Volley) const;
    const FBreachVolley* FindCityMageChargeCue() const;
    bool IsCityMageChargeHoldingPosition() const;
    void PlayCityMageChargeInterrupt(int32 Cue, double StrikeTime, const FVector& Contact);
    void TransferCityMageCharge(int32 SourceCue, int32 GuardCue, double Deadline, const FBreachVolley* Target);
    void ReleaseCityMageCharge(const FBreachVolley& Volley, double ReleaseTime, bool bInFlight);
    FVector CityMagePalmLaunch(const FBreachVolley& Volley, const FVector& LaunchCenter) const;
    bool SweepCityMageWard(const FVector& From, const FVector& To, double BallRadius, double& Fraction, FVector& Point) const;
    bool PlayCityMageShieldImpact(const FVector& Point);
    void PlayCityMageHit(double SongSeconds,const FVector& Point,const FVector& Incoming,bool bStrong);
    void StartCityMageDefeat(double SongSeconds);
    void UpdateCityMageDefeat(USkeletalMeshComponent& Body, double FrameDelta);
    bool StyleCityMageProjectile(FBreachVolley& Volley);
    void UpdateCityMageProjectile(FBreachVolley& Volley, double Alpha);
    void ClearCityMageProjectile(FBreachVolley& Volley);

    UPROPERTY() TObjectPtr<USkeletalMesh> CityMageBodyAsset;
    UPROPERTY() TObjectPtr<UAnimSequence> CityMageInitialPose;
    UPROPERTY() TObjectPtr<UAnimSequence> CityMageIdle;
    UPROPERTY() TArray<TObjectPtr<UAnimSequence>> CityMageFlightClips;
    UPROPERTY() TArray<TObjectPtr<UAnimSequence>> CityMageHitClips;
    UPROPERTY() TObjectPtr<UAnimSequence> CityMageCast;
    UPROPERTY() TObjectPtr<UAnimSequence> CityMageHeavyCast;
    UPROPERTY() TObjectPtr<UAnimSequence> CityMageDown;
    UPROPERTY() TSubclassOf<AMageRuneWard> CityMageWardClass;
    UPROPERTY() TObjectPtr<UNiagaraSystem> CityMageNormalProjectileSystem;
    UPROPERTY() TObjectPtr<UStaticMesh> CityMageNormalCoreMesh;
    UPROPERTY() TObjectPtr<UMaterialInterface> CityMageNormalCoreMaterial;
    UPROPERTY() TObjectPtr<UNiagaraSystem> CityMageEntranceSystem;
    UPROPERTY() TObjectPtr<UNiagaraSystem> CityMageDeathSystem;
    UPROPERTY() TObjectPtr<UNiagaraSystem> CityMageStaffSystem;
    UPROPERTY(Transient) TObjectPtr<UNiagaraSystem> CityCarStaffSystem;
    UPROPERTY(Transient) TObjectPtr<UNiagaraSystem> CityCarFireSystem;
    UPROPERTY() TObjectPtr<UMaterialInterface> CityMageOrbShell;
    UPROPERTY() TObjectPtr<UMaterialInterface> CityMageOrbLight;
    UPROPERTY() TObjectPtr<UMaterialInterface> CityMageUltimateSurface;

    struct FCityMageProxyRenderState
    {
        TWeakObjectPtr<UMeshComponent> Mesh;
        bool bMainPass = false;
        bool bDepthPass = false;
        bool bShadow = false;
    };
    TArray<FCityMageProxyRenderState, TInlineAllocator<4>> CityMageProxyMeshStates;
    TWeakObjectPtr<USkeletalMeshComponent> CityMageBody;
    TWeakObjectPtr<AMageRuneWard> CityMageWard;
    TWeakObjectPtr<UNiagaraComponent> CityMageEntranceFX;
    TWeakObjectPtr<UNiagaraComponent> CityMageDeathFX;
    TWeakObjectPtr<UNiagaraComponent> CityMageStaffFX;
    TWeakObjectPtr<UAnimSequence> CityMageHitPose;
    TWeakObjectPtr<UMaterialBillboardComponent> CityMageChargeGlow;
    TWeakObjectPtr<UMaterialInstanceDynamic> CityMageChargeGlowMID;
    TWeakObjectPtr<UStaticMeshComponent> CityMageChargeShell;
    TWeakObjectPtr<UMaterialInstanceDynamic> CityMageChargeShellMID;
    enum class ECityMageChargeMotion : uint8 { None, Interrupted, Release, Disperse };
    ECityMageChargeMotion CityMageChargeMotion = ECityMageChargeMotion::None;
    TMap<int32, double> CityMageStoredCharges;
    double CityMageChargeMotionAt = 0.;
    int32 CityMageReleaseGuardCue = INDEX_NONE;
    bool bCityMageReleaseToFlyingBall = false;
    bool bCityMageChargeHeavy = false;
    bool bCityMageEntranceFXPlayed = false;
    bool bCityMageEntranceFXWindingDown = false;
    bool bCityMageStaffPlaying = false;
    FVector CityMageMeshCenter = FVector::ZeroVector;
    FVector CityMageLastLocation = FVector::ZeroVector;
    FVector CityMageFlightSpeed = FVector::ZeroVector;
    enum class ECityMageDefeatStage : uint8 { None, Falling, Landed };
    ECityMageDefeatStage CityMageDefeatStage = ECityMageDefeatStage::None;
    FTransform CityMageFallPose = FTransform::Identity;
    double CityMageBodyScale = 1.;
    double CityMageProxyBaseScale = 1.;
    double CityMageInitialPoseSeconds = 0.;
    double CityMageLastMoveAt = -1.;
    double CityMageHitAt = -100.;
    double CityMageDefeatElapsed = 0.;
    double CityMageFallElapsed = 0.;
    FVector CityMageLandingPoint = FVector::ZeroVector;
    int32 CityMageHitSerial = 0;
    TWeakObjectPtr<UStaticMeshComponent> FixedBossCoreVisual, FixedBossShieldWings[2];
    TWeakObjectPtr<UMaterialInstanceDynamic> FixedBossCoreTint, FixedBossWingTint[2];
    int32 FixedBossPresentationCue=INDEX_NONE;
    uint8 FixedBossPresentationMode=0;
    void UpdateNotesAt(double SongSeconds);
    bool MakeCustomChart(bool UseEdits=true);
    void OpenCustom();
    void RequestRound();
    void Start();
    void PlayAudio(bool Preview,double StartSeconds=0.);
    void StopAudio();
    void OnAudioPercent(const UAudioComponent* Component,const USoundWave* Sound,float Percent);
    void OnAudioFinish(UAudioComponent* Component);
    void PrepareWorld();
    void Menu();
    void TogglePause();
    void Cue();
    FVector ViewGuard(FVector& Eye, FVector& Direction) const;
    void FlyIncoming(double Beat,double FlightSeconds=0.);
    void BeginIncoming();
    void TickOutgoing(double VisualTime);
    void PreparePlayerPresentation();
    void UpdatePlayerPresentation(const APlayerController& Player,float DeltaSeconds);
    void PrepareWaterGloves();
    void PrepareFireGloves();
    AJXWaterBolt* LaunchWaterCast(const FVector& From,const FVector& Direction,int32 Hand);
    void PresentWaterCasts(float DeltaSeconds);
    void ResetPlayerPresentation();
    bool UsingThunder() const;
    void SpawnPlayerFlight(FOutgoingShot& Shot,const FVector& Direction);
    bool PlayPlayerBossImpact(const FVector& Point,const FVector& Direction);
    void PlayPlayerSmallEnemyImpact(const FVector& Point,const FVector& Direction,int32 Hand,bool bFirstOfPair);
    bool SpawnPlayerImpact(const FTransform& Transform,bool bSmallEnemy);
    bool PlayPlayerGuardContact(const FVector& Point);
    bool HasRaisedPlayerShield() const;
    bool FireShotAt(double Stamp,const FVector& Direction,double RawStamp=-1.,int32 Hand=1);
    void ClearOutgoingShots();
    void ResetProjectiles();
    void ShowProjectileContact(const FVector& Point,const FVector& Direction);
    void OnPhysicalBossHit(const FOutgoingShot& Shot,int32 CueIndex);
    void ApplyRhythmDamage(int32 Damage, FName Cue);
    void PlayPunchHitSound(bool bPerfect, double ImpactSeconds);
    USoundBase* PlayRandomCombatSound(const TArray<TObjectPtr<USoundBase>>& Sounds, float Volume, USoundBase* Fallback=nullptr);
    void PlayCombatSound(const TArray<TObjectPtr<USoundBase>>& Sounds, double ImpactSeconds, float Volume);
    void PlayWallBreakSound(double ImpactSeconds);
    void FinishBattle(bool bVictory);
    int32 ResultButtonAt(FVector2D P,FVector2D Size) const;
    void ActivateRiftEntry(int32 Entry, bool bFromGate = false);
    void BeginRoundAudio();
    static constexpr double RiftSilence = 3.;
    static constexpr float RiftFadeSeconds = 6.f;
    double RiftRestoredAt = -1.;
    bool bRiftRound = false;
    int32 RulesButtonAt(FVector2D P,FVector2D Size) const;
    void OnResultClick(FVector2D P,FVector2D Size);
    void StrikeStructure(const FVector& From,const FVector& To,bool Outgoing,int32 OutgoingCue=INDEX_NONE);
    void DrainMouseEdges();
    void PunchAt(double SongSeconds,double RawSeconds=-1.,int32 Hand=1);
    void GuardAt(bool Raised,double SongSeconds);
    void AcceptInput(bool Attack,double SongSeconds);
    void RunTimingQA();
    void BuildPatrol();
    FVector PatrolPosition(double SongSeconds) const;
    void MoveBoss();
    void QAView();
    void Judge(bool Hit, bool IsPerfect=false);
    void FinishChart();
    void UpdateRound();
    void RunQA();
    int32 QAStep=0;
#if PLATFORM_ANDROID && !UE_BUILD_SHIPPING
    void TickSimHands();
    TSharedPtr<struct FJXCityProbe> CityProbe;
    void UpdateCityProbe(int32 Phase);
    void EndCityProbe();
    uint32 SimRun=0;
    double SimLastStrike=-1., SimNextReport=0.;
    int32 SimVisualGlove=INDEX_NONE;
#endif
#if WITH_EDITOR || (PLATFORM_ANDROID && !UE_BUILD_SHIPPING)
    bool bSimulatedRun=false;
#else
    static constexpr bool bSimulatedRun=false;
#endif
    bool bQA=false;
    bool bQARecorded=false, bQARecording=false;
    int32 QATransport=0;
    double QAPauseAt=0., QAPauseCursor=0.;
    double QARecordAt=8.,QARecordEnd=18.;
    bool bQAExpectLoss=false,bQAUpper=false;
    int32 QALines=0;
    FVector QALastMuzzle,QALastVelocity;
    double QAMinForward=1.e9,QAMaxSpeed=0.,QAMaxAccel=0.,QALastDt=0.;
    double QACenterErrorPx=0.,QAMinEyeCm=1.e9,QAMinBodyClearance=1.e9,QAStaticError=0.;
    int32 QAHitsIn=0,QAHitsOut=0,QAThrough=0;
    TWeakObjectPtr<UStaticMeshComponent> QAFloor;
    FTransform QAFloorPose;
    TWeakObjectPtr<UMaterialInterface> QAFloorMaterial;
};

UCLASS()
class VR_API AJXWallPawn : public APawn
{
    GENERATED_BODY()
public:
    AJXWallPawn();
    virtual void Tick(float DeltaSeconds) override;
    void SetEyeHeight(float Cm);
    void SetDodgeOffset(const FVector& Offset);
private:
    UPROPERTY() TObjectPtr<UCameraComponent> Camera;
    float StandingEyeHeight=154.f;
};

enum class EJXDamageOverlay : uint8 { Lightning, CitySmoke, Prism };

UCLASS()
class VR_API AJXWallHUD : public AHUD
{
    GENERATED_BODY()
public:
    AJXWallHUD();
    virtual void DrawHUD() override;
    virtual void PostRender() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    void DrawDamageOverlay(UCanvas& TargetCanvas, FVector2D View, double Age, uint32 Seed, EJXDamageOverlay Style);
    void HideStereoDamageOverlay();
    UCanvas* WallCanvas() const { return Canvas.Get(); }
    UPROPERTY(Transient) TObjectPtr<UFont> ConcertFont;
    void DrawNotice(FVector2D View, const TCHAR* Target, int32 Streak=0);
    bool DrawCountdownDigit(int32 Digit, double Progress, FVector2D Center, float Size);
    bool DrawOpeningStereo(const FJXTitleTouch* Touch, TFunctionRef<void(UCanvas&, FVector2D)> Paint);
    void ReleaseOpeningStereo();
    bool PaintCueLayer(AJXWallConcert& Concert);
    bool GetChartBoard(FTransform& Out) const;
    void HideCueLayer(bool bRelease);
    bool IsPaintingCues() const { return bPaintingCues; }
private:
    UPROPERTY(Transient) TObjectPtr<class UTextureRenderTarget2D> OpeningTarget;
    TWeakPtr<class IStereoRendering, ESPMode::ThreadSafe> OpeningDevice;
    uint32 OpeningLayerId = 0;
    UPROPERTY(Transient) TObjectPtr<UTextureRenderTarget2D> CueTarget;
    TWeakPtr<class IStereoRendering, ESPMode::ThreadSafe> CueDevice;
    uint32 CueLayerId=0;
    bool UpdateCueSurface(AJXWallConcert& Concert);
    UPROPERTY() TObjectPtr<UMaterialInterface> CueMaterial;
    UPROPERTY(Transient) TObjectPtr<class UProceduralMeshComponent> CueSurface;
    FTransform CueFrame=FTransform::Identity;
    double CueDepth=0.;
    uint64 LastCueFrame=MAX_uint64;
    bool bPaintingCues=false;
    double DeferredDamageAge=-1.;
    uint32 DeferredDamageSeed=0;
    EJXDamageOverlay DeferredDamageStyle=EJXDamageOverlay::Lightning;
    FString ActiveNotice;
    int32 NoticeStreak=0;
    FString DepartingNotice;
    int32 DepartingStreak=0;
    double NoticeInAt=-1., NoticeExitAt=-1.;
    bool DrawStereoDamageOverlay(double Age, uint32 Seed, EJXDamageOverlay Style);
    bool DrawDamageEffect(UCanvas& TargetCanvas, FVector2D View, double Age, uint32 Seed, EJXDamageOverlay Style,
        bool bWriteStraightAlpha) const;
    void ReleaseDamageStereoLayer();
    UPROPERTY() TObjectPtr<UTexture2D> DamagePrismAtlas;
    UPROPERTY() TObjectPtr<UTexture2D> CityDamageSmokeAtlas;
    UPROPERTY(Transient) TObjectPtr<class UTextureRenderTarget2D> DamageOverlayTarget;
    TWeakPtr<class IStereoRendering, ESPMode::ThreadSafe> DamageStereoDevice;
    uint32 DamageStereoLayerId = 0;
    bool bDamageStereoLayerVisible = false;
    bool bDrewStereoDamageOverlay = false;
};

UCLASS()
class VR_API AJXWallMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    AJXWallMode();
    virtual void BeginPlay() override;
    UPROPERTY(Transient) TObjectPtr<AJXWallConcert> Concert;
};
