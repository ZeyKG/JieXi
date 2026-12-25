#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXRhythmBattle.h"
#include "JXRhythmGateCrossing.h"
#include "JXRhythmStage.generated.h"

class AJXPortal;
class AJXRhythmLayout;
class AJXSeamlessWorld;
class AJXXRCharacter;
class UAudioComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UQuartzClockHandle;
class USoundBase;
class UStaticMeshComponent;
class UTextRenderComponent;
class UJXRhythmPortalViews;

/** Local session that runs on the persistent MR room. */
UCLASS(Config=Game)
class AJXRhythmStage : public AActor
{
    GENERATED_BODY()

public:
    AJXRhythmStage();
    static bool IsRhythmWorld(const UWorld* World);
    static AJXRhythmStage* Find(const UWorld* World);

    void Tick(float DeltaSeconds) override;
    void EndPlay(EEndPlayReason::Type Reason) override;

    void UpdateGaze(const FVector& Eye, const FVector& Forward, float DeltaSeconds);
    void UpdateXRPose(const FVector& Eye, const FVector& Forward, float DeltaSeconds);
    void UpdateHands(const FVector Palms[2], const FVector Velocities[2], const bool Tracked[2],
        const bool Pinching[2], float DeltaSeconds, bool bControllerTracked = false);
    void LoseTracking();
    void Confirm();
    void ReturnToSelection();
    void DesktopStrike();
    void TogglePause();
    bool CanDesktopWalk() const;
    FVector ConstrainDesktopWalkInput(const FVector& PawnLocation, const FVector& WorldInput) const;
    void SampleDesktopTraversal(const FVector& Eye, const FVector& Forward);
    bool IsInRhythmDestination() const { return bInDestination; }
    int32 GetGateCrossingCount() const { return GateCrossingCount; }
    FVector GetStrikeDirection() const;
    FTransform GetBattleFrame() const { return BattleFrame; }
    FVector GetActiveFlightOrigin() const;
    FVector GetActiveFlightAperture() const;
    FVector GetActiveFlightBossPosition() const;
    bool HasActiveFlightAperture() const;
    bool IsTrackingPaused() const { return bTrackingPaused; }
    void SetTrackingRequiredForRound(bool bRequired) { bTrackingRequired = bRequired; }

    bool IsReady() const { return bReady; }
    FString GetDesktopPrompt() const;
    FVector GetGateCenter(int32 Index) const;
    int32 GetPreviewIndex() const { return PreviewIndex; }
    int32 GetSelectedIndex() const { return SelectedIndex; }
    int32 GetAccentCount() const { return AccentCount; }
    int32 GetGateCueCount() const { return GateCueCount; }
    int32 GetHighlightedGate() const;
    int32 GetStrikeCount() const { return StrikeCount; }
    double GetMusicTime() const;
    double GetRoundMusicEnd() const { return RoundMusicEnd; }
    double GetGatePathCm(EJXRhythmSide Side) const;
    const FJXRhythmBattle& GetBattle() const { return Battle; }
    const UStaticMeshComponent* GetBall() const { return Ball; }
    const UAudioComponent* GetPreviewAudioComponent() const { return PreviewAudio; }
    const UAudioComponent* GetAccentAudioComponent() const { return AccentAudio; }
    const UAudioComponent* GetGateCueAudioComponent() const { return GateCueAudio; }
    bool HasBoss() const;
    int32 GetBossViewCount() const;

private:
    struct FWorldEntry
    {
        TSoftObjectPtr<UWorld> Destination;
        FText DisplayName;
        FName BossName;
        FLinearColor Color;
        TSoftObjectPtr<USoundBase> Track;
        float AuthoredBPM;
        float AuthoredFirstBeatSeconds;
        USoundBase* (*CreateTemporaryTrack)(UObject* Outer);
        float TemporaryBPM;
        float StrikeEarlySeconds = 0.f;
        float StrikeLateSeconds = 0.f;
    };

    UPROPERTY(Config) TSoftObjectPtr<USoundBase> CityTrack;
    UPROPERTY(Config) float CityBPM = 96.f;
    UPROPERTY(Config) float CityFirstBeatSeconds = 0.f;
    UPROPERTY(Config) TSoftObjectPtr<USoundBase> GroveTrack;
    UPROPERTY(Config) float GroveBPM = 84.f;
    UPROPERTY(Config) float GroveFirstBeatSeconds = 0.f;
    UPROPERTY(Config) TSoftObjectPtr<USoundBase> AstralTrack;
    UPROPERTY(Config) float AstralBPM = 112.f;
    UPROPERTY(Config) float AstralFirstBeatSeconds = 0.f;
    UPROPERTY(Transient) TObjectPtr<AJXSeamlessWorld> Streaming;
    UPROPERTY(Transient) TObjectPtr<AJXRhythmLayout> Layout;
    UPROPERTY(Transient) TArray<TObjectPtr<AJXPortal>> Gates;
    UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> GateMaterials;
    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> ApertureMaterial;
    UPROPERTY(Transient) TObjectPtr<UJXRhythmPortalViews> PortalViews;
    UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Ball;
    UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Trail;
    UPROPERTY(Transient) TObjectPtr<UTextRenderComponent> Instructions;
    UPROPERTY(Transient) TObjectPtr<UTextRenderComponent> Status;
    UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> StrikeGuides;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> PreviewAudio;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> MusicAudio;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> AccentAudio;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> GateCueAudio;
    UPROPERTY(Transient) TArray<TObjectPtr<USoundBase>> TemporaryTracks;
    UPROPERTY(Transient) TObjectPtr<UQuartzClockHandle> MusicClock;

    FJXRhythmBattle Battle;
    FVector StageEye = FVector::ZeroVector;
    FVector StageFloor = FVector::ZeroVector;
    FVector StageForward = FVector::ForwardVector;
    FVector ViewerEye = FVector::ZeroVector;
    FVector ViewerForward = FVector::ForwardVector;
    FTransform BattleFrame;
    FVector BattleEye = FVector::ZeroVector;
    FJXRhythmGateCrossing CrossingSamples[3];
    FJXRhythmGateOpening GateOpenings[3];
    FVector CalibrationEye = FVector::ZeroVector;
    FVector CalibrationForward = FVector::ForwardVector;
    FVector PreviousPalms[2] = {};
    bool bPreviousTracked[2] = {};
    bool bReady = false;
    bool bEntryInvalid = false;
    bool bWaitingForBoss = false;
    bool bInDestination = false;
    bool bTraversalHasValidBounds = false;
    bool bSyntheticGaze = false;
    bool bSinglePinch = false;
    bool bBothPinching = false;
    bool bIgnoreUntilRelease = false;
    bool bTrackingRequired = false;
    bool bTrackingPaused = false;
    bool bManuallyPaused = false;
    bool bQuartzResuming = false;
    bool bHeadTracking = false;
    bool bCanCalibrateWithController = false;
    float CalibrationHeld = 0.f;
    float TrackingRecoveryHeld = 0.f;
    float HandsMissingTime = 0.f;
    int32 PinchPreviewIndex = INDEX_NONE;
    float BothPinchTime = 0.f;
    int32 GazeCandidate = INDEX_NONE;
    float GazeTime = 0.f;
    int32 PreviewIndex = INDEX_NONE;
    int32 SelectedIndex = INDEX_NONE;
    int32 AccentCount = 0;
    int32 GateCueCount = 0;
    int32 StrikeCount = 0;
    int32 AccurateStrikes = 0;
    int32 GateCrossingCount = 0;
    uint32 RoundSerial = 0;
    double PreviewEnd = 0.0;
    double MusicStart = 0.0;
    double RoundMusicEnd = 0.0;
    double WaitingSince = 0.0;
    double LastImpact = -10.0;
    int32 LastImpactGate = INDEX_NONE;
    bool bLastImpactBrokeCore = false;
    double PausedMusicTime = 0.0;
    double PauseStart = 0.0;
    double ClockPendingSince = 0.0;
    FName ClockName;

    struct FFlightRoute
    {
        FVector Start = FVector::ZeroVector;
        FVector End = FVector::ZeroVector;
        FVector Aperture = FVector::ZeroVector;
        double ApertureAlpha = -1.0;
        bool bStartsInDestination = true;

        FVector At(double Alpha) const;
        bool IsInDestination(double Alpha) const;
    };

    struct FFlight
    {
        FFlightRoute Inbound;
        FFlightRoute Redirect;
        FFlightRoute Return;
        FVector BossPosition = FVector::ZeroVector;
        double RedirectAlpha = -1.0;
        int32 Gate = INDEX_NONE;
    } Flight;

    FWorldEntry GetEntry(int32 Index) const;
    FString GetSongName(int32 Index, const FWorldEntry& Entry) const;
    void SetSongGateLabel(int32 Index);
    bool InitializeStage(const FVector& Eye, const FVector& Forward);
    void CaptureBattleFrame();
    void ApplyDoorLayout(bool bBattle);
    void SampleTraversal(const FVector& Eye, const FVector& Forward, const AJXXRCharacter* XRPlayer);
    void ResetCrossingSamples();
    void AimFlight(int32 Gate);
    void RedirectFlightAfterCrossing();
    FFlightRoute PlanRoute(const FVector& From, bool bStartsInDestination, const FVector& To,
        bool bEndsInDestination, int32 Gate) const;
    const FFlightRoute& GetInboundRoute(double& Alpha) const;
    void UpdatePauseState();
    void SetPreview(int32 Index);
    void SetGateVisible(int32 Index, bool bVisible);
    void SetGateAperture(int32 Index, int32 WorldIndex, bool bFill);
    void LoadBossViews(int32 WorldIndex, bool bBattle);
    void StartRound();
    void StopMusic();
    USoundBase* GetTrack(int32 Index);
    void Strike();
    void ApplyEvents(const TArray<FJXRhythmEvent>& Events);
    void UpdateBattleVisuals();
    void UpdateInstructions();
    FVector GetStrikePoint(EJXRhythmSide Side) const;
    FVector GetStrikePointFrom(const FVector& Eye, const FVector& Origin) const;
    FVector GetInboundOrigin(EJXRhythmSide Side) const;
    FVector GetBallPosition() const;
};
