#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXAstralOculusSwarm.h"
#include "JXCityHandPhase.generated.h"

class ABWBallEmitter;
class AJXAstralOculusSwarm;
class APointLight;
class ASkeletalMeshActor;
class UAudioComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UMeshComponent;
class USceneComponent;
class USkeletalMesh;
class USoundWave;

USTRUCT(BlueprintType)
struct FJXCityOpeningActor
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category="City|Scene") TObjectPtr<AActor> Actor;
    // Both poses are relative to the scene phase actor, so they follow the room-aligned stream.
    UPROPERTY(EditAnywhere, Category="City|Scene") FTransform StartPose = FTransform::Identity;
    UPROPERTY(EditAnywhere, Category="City|Scene") FTransform EndPose = FTransform::Identity;
    UPROPERTY(EditAnywhere, Category="City|Scene", meta=(ClampMin="0", Units="s")) float StartSeconds = 108.f;
    UPROPERTY(EditAnywhere, Category="City|Scene", meta=(ClampMin="0", Units="s")) float EndSeconds = 132.f;
    // Interpret the two times as offsets from the Boss's first forward flight.
    UPROPERTY(EditAnywhere, Category="City|Scene") bool bRelativeToBossFlight = false;
    // Reveal at the start of a quiet set-down and keep the prop visible when it lands.
    UPROPERTY(EditAnywhere, Category="City|Scene") bool bRevealWithSetDown = false;
    UPROPERTY(EditAnywhere, Category="City|Scene") bool bHeavySetDown = false;
    UPROPERTY(EditAnywhere, Category="City|Scene") bool bRetireAfterEnd = false;
    UPROPERTY(EditAnywhere, Category="City|Scene", meta=(ClampMin="0", Units="s")) float DecalFadeSeconds = 0.f;
};

UCLASS()
class VR_API AJXCityHandActor : public AActor
{
    GENERATED_BODY()

public:
    AJXCityHandActor();

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="City|Hand") TObjectPtr<UPoseableMeshComponent> Hand;
    UPROPERTY(EditInstanceOnly, AdvancedDisplay, Category="City|Hand") FVector GameplaySizeReference = FVector::OneVector;
};

UCLASS()
class VR_API AJXCityHandPhase : public AActor
{
    GENERATED_BODY()

public:
    AJXCityHandPhase();

    UPROPERTY(EditInstanceOnly, Category="City|Hand Phase") TObjectPtr<USkeletalMesh> HandMesh;
    UPROPERTY(EditInstanceOnly, Category="City|Hand Phase") TArray<TObjectPtr<UMaterialInterface>> HandMaterials;
    UPROPERTY(EditInstanceOnly, Category="City|Hand Phase") TObjectPtr<ABWBallEmitter> BossActor;
    UPROPERTY(EditInstanceOnly, Category="City|Boss Placement") TObjectPtr<ASkeletalMeshActor> MageActor;
    UPROPERTY(EditInstanceOnly, Category="City|Boss Placement") TSubclassOf<ABWBallEmitter> MageCollisionClass;
    UPROPERTY(EditInstanceOnly, Category="City|Boss Placement") FTransform MageCollisionTransform = FTransform::Identity;
    UPROPERTY(EditInstanceOnly, Category="City|Boss Placement") FName MageMuzzleParent;
    UPROPERTY(EditInstanceOnly, Category="City|Boss Placement") FName MageMuzzleSocket;
    UPROPERTY(EditInstanceOnly, Category="City|Boss Placement") FTransform MageMuzzleTransform = FTransform::Identity;
    UPROPERTY(EditInstanceOnly, Category="City|Hand Phase") TArray<TObjectPtr<AActor>> HandFormation;
    /** Offstage hands retain their authored poses and materials when a shorter chart is saved. */
    UPROPERTY(VisibleInstanceOnly, Category="City|Hand Phase") TArray<TObjectPtr<AJXCityHandActor>> ReserveHands;
    UPROPERTY(EditInstanceOnly, Category="City|Scene") TArray<TObjectPtr<AActor>> RevealActors;
    UPROPERTY(EditInstanceOnly, Category="City|Scene") TArray<FJXCityOpeningActor> OpeningActors;
    // One shuffled travel sound and one ordered impact sound per unique set-down interval.
    UPROPERTY(EditInstanceOnly, Category="City|Scene") TArray<TObjectPtr<USoundWave>> OpeningSetDownMoveSounds;
    UPROPERTY(EditInstanceOnly, Category="City|Scene") TArray<TObjectPtr<USoundWave>> OpeningSetDownHitSounds;
    UPROPERTY(EditInstanceOnly, Category="City|Timing", meta=(ClampMin="0", Units="s")) float FreeBreakUntil = 25.f;
    UPROPERTY(EditInstanceOnly, Category="City|Timing", meta=(ClampMin="1", Units="s")) float FirstHandBeat = 26.f;
    UPROPERTY(EditInstanceOnly, Category="City|Timing", meta=(ClampMin="18", Units="s")) float LastHandBeat = 108.f;
    /** Start the entrance cast 1.830 s before the fixed guard at 131.864 s. */
    UPROPERTY(EditInstanceOnly, Category="City|Timing", meta=(ClampMin="20", Units="s")) float FirstBossAttack = 130.034f;

    double FirstEditableHandBeat() const { return FirstHandBeat + .55; }
    double HandBeatCutoff() const { return LastHandBeat - .42; }
#if WITH_EDITOR
    UFUNCTION(CallInEditor, BlueprintCallable, Category="City|Hand Phase", meta=(DisplayName="同步手怪与当前谱面"))
    void SyncCityHandsFromChart();
    static bool TickEditorChart(float DeltaTime);
#endif
    AJXAstralOculusSwarm* Prepare(AActor& Boss, USceneComponent& Muzzle, int32 HandCount);
    void PrepareOpeningActors(const AActor& Boss);
    void UpdateOpeningActors(double SongTime);
    void SetCarHoverDeadline(const AActor* Car, double Deadline);
    void SetOpeningAudioPaused(bool bPaused);
    ABWBallEmitter* ResolveBoss(bool bWallBattle);
    virtual void Reset() override;
    void Update(double SongTime, AActor& Boss, USceneComponent& Muzzle, FVector EntranceTarget, FVector Player);
    bool IsBossRevealed() const { return bBossRevealed; }
    bool HasMagePresentation() const { return bMagePresentation; }
    ASkeletalMeshActor* GetMagePlacement() const;
    double GetMageEntranceFlightStartTime() const;
    double GetMageEntranceArriveTime() const;
    double GetMageEntranceDepartureAlpha(double SongTime) const;
    double GetMageCombatDistanceCm(const FTransform& RoomTransform) const;
    FVector GetMagePatrolTravelBound(const FTransform& RoomTransform) const;
    TOptional<FVector> GetMagePatrolLightLocation() const;
    FVector FitMageCombatPoint(FVector RoomPosition, const FTransform& RoomTransform) const;
    bool TryGetMageEntranceMuzzle(double SongTime, FVector& Out) const;
    FVector GetMagePatrolPoint(double SongTime, const FTransform& RoomTransform, double MinimumForward) const;
    void AdvanceMagePatrol(double SongTime, double SecondsUntilHold);
    double GetMagePatrolTime(double SongTime) const;
    bool IsMagePatrolHeld() const { return bMagePatrolHeld; }
    bool TryGetMagePresentationTransform(double SongTime, const AActor& Boss, const USceneComponent& Muzzle, FTransform& Out) const;
    const TArray<FJXCityHandPlacement>& GetHandPlacements() const { return HandPlacements; }
    FVector GetFormationCenter() const { return FormationCenter; }

protected:
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    void MatchHandFormation(int32 HandCount);

    struct FSceneActor
    {
        TWeakObjectPtr<AActor> Actor;
        FTransform Pose;
        EComponentMobility::Type Mobility = EComponentMobility::Static;
        bool bWasHidden = false;
        bool bSettled = false;
        double TravelCm = 0.;
    };

    struct FHandState
    {
        TWeakObjectPtr<AActor> Actor;
        TWeakObjectPtr<UPoseableMeshComponent> Hand;
        FTransform Pose;
        bool bWasHidden = false;
        bool bWasVisible = false;
    };

    struct FOpeningFade
    {
        TWeakObjectPtr<UMeshComponent> Mesh;
        TWeakObjectPtr<UMaterialInterface> Original;
        TWeakObjectPtr<UMaterialInstanceDynamic> Material;
        int32 Slot = 0;
        float AuthoredOpacity = 1.f;
    };

    struct FOpeningMobility
    {
        TWeakObjectPtr<USceneComponent> Component;
        EComponentMobility::Type Value = EComponentMobility::Static;
    };

    struct FOpeningActorState
    {
        TWeakObjectPtr<AActor> Actor;
        FTransform OriginalPose;
        FTransform StartPose;
        FTransform EndPose;
        double StartSeconds = 0.;
        double EndSeconds = 0.;
        double FadeStartSeconds = 0.;
        TArray<FOpeningMobility> Mobilities;
        TArray<FOpeningFade> Fades;
        bool bRevealWithSetDown = false;
        bool bHeavySetDown = false;
        bool bRetireAfterEnd = false;
        bool bWasHidden = false;
        bool bWasTicking = false;
        bool bHadRegisteredComponents = false;
        bool bStarted = false;
        bool bFinished = false;
    };

    struct FOpeningSetDownGroup
    {
        double StartSeconds = 0.;
        double EndSeconds = 0.;
        TWeakObjectPtr<USoundWave> MoveSound;
        TWeakObjectPtr<USoundWave> HitSound;
        TWeakObjectPtr<UAudioComponent> MoveAudio;
        TWeakObjectPtr<UAudioComponent> HitAudio;
        bool bMoveStarted = false;
        bool bHitPlayed = false;
    };

    TArray<FHandState> HiddenHands;
    TArray<FSceneActor> Scenery;
    TArray<FOpeningActorState> OpeningActorStates;
    TArray<FOpeningSetDownGroup> OpeningSetDownGroups;
    int32 ActiveOpeningActors = 0;
    TArray<FJXCityHandPlacement> HandPlacements;
    TWeakObjectPtr<AActor> RuntimeBoss;
    TWeakObjectPtr<ABWBallEmitter> RuntimeMageCollision;
    TWeakObjectPtr<APointLight> MagePatrolLight;
    TWeakObjectPtr<AJXAstralOculusSwarm> RuntimeSwarm;
    FTransform BossPose;
    FTransform AuthoredMagePose = FTransform::Identity;
    FVector MageBoundsOrigin = FVector::ZeroVector;
    double MageBoundsHalfHeight = 0.;
    TOptional<FVector> MageEntranceStation;
    double MagePatrolTime = -1.;
    double MagePatrolLastUpdate = -1.;
    double MagePatrolResumeTime = 0.;
    FVector FormationCenter = FVector::ZeroVector;
    bool bMagePresentation = false;
    bool bMageArrivalLogged = false;
    bool bMagePatrolHeld = false;
    bool bBossRevealed = false;
    bool bEntranceComplete = false;

    void ResetPhase(bool bKeepOpeningActors);
    void ResetOpeningActors();
    void PrepareOpeningSetDownSounds();
    void UpdateOpeningSetDownSounds(double SongTime);
    void StopOpeningSounds();
    static void RestoreOpeningMobility(const FOpeningActorState& Item);
    double GetMageEntranceTravelAlpha(double SongTime) const;
};
