#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXAstralSceneTransition.generated.h"

class ULightComponentBase;
class UJXAstralJumpFX;

/** The authored Astral scene is revealed against the concert's audible playhead. */
UCLASS()
class VR_API AJXAstralSceneTransition : public AActor
{
    GENERATED_BODY()

public:
    AJXAstralSceneTransition();

    UPROPERTY(VisibleAnywhere, Category="Astral Transition")
    TObjectPtr<UJXAstralJumpFX> JumpFX;

    /** Reference point for the rising props. This platform is visible from the start. */
    UPROPERTY(EditInstanceOnly, Category="Astral Transition")
    TObjectPtr<AActor> PlayPlatform;

    /** The boss's authored root on its landing platform. */
    UPROPERTY(EditInstanceOnly, Category="Astral Transition")
    TObjectPtr<AActor> BossLandingAnchor;

    /** Optional override for the rising platform on which the boss first appears. */
    UPROPERTY(EditInstanceOnly, Category="Astral Transition")
    TObjectPtr<AActor> BossRevealPlatform;

    /** Optional override for the prop that rises only after the boss has landed. */
    UPROPERTY(EditInstanceOnly, Category="Astral Transition")
    TObjectPtr<AActor> LandingRiseActor;

    UPROPERTY(EditInstanceOnly, Category="Astral Transition")
    TArray<TObjectPtr<AActor>> RiseActors;

    /** Travel along the placed transition actor's +X. Place it at the authored world origin. */
    UPROPERTY(EditInstanceOnly, Category="Astral Transition")
    TArray<TObjectPtr<AActor>> FlyInActors;

    UPROPERTY(EditInstanceOnly, Category="Astral Transition")
    TArray<TObjectPtr<AActor>> RevealOnlyActors;

    void Prepare();
    void Reset();
    void Update(double PhaseElapsed, double FadeDuration, double SecondsUntilLanding);
    void UpdateBossLandingEffects(double SecondsSinceLanding, double PauseSeconds);
    void UpdateOngoingEffects(double PhaseElapsed, double SecondsSinceMonolithSettle);
    /** The world-space top of the boss's reveal platform once it starts rising. */
    bool TryGetBossRevealPlatformTransform(FTransform& Out) const;
    FTransform GetBossLandingTransform() const;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend struct FJXAstralPhaseRegression;
#endif

    struct FPlacement
    {
        TWeakObjectPtr<AActor> Actor;
        FTransform Final;
        double TravelCm = 0.;
        double Start = 0.;
        EComponentMobility::Type OriginalMobility = EComponentMobility::Movable;
        int32 SpinIndex = INDEX_NONE;
        bool bShown = false;
        bool bSettled = false;
    };

    struct FLightPose
    {
        TWeakObjectPtr<ULightComponentBase> Light;
        float Intensity = 0.f;
        bool bMonolithCue = false;
    };

    struct FSpinPose
    {
        TWeakObjectPtr<AActor> Actor;
        FQuat AuthoredRotation;
        FQuat TransitionRotation;
        double DegreesPerSecond;
    };

    void CapturePlacement(AActor& Actor, FPlacement& Entry, bool bFlyIn);
    static void RestorePlacement(const FPlacement& Entry);
    void UpdatePlacement(FPlacement& Entry, double Progress, bool bFlyIn);
    void UpdateGroup(TArray<FPlacement>& Group, double Progress, bool bFlyIn);
    void SetLightingFraction(float Fraction, bool bMonolithCue = false);

    TArray<FPlacement> Rising;
    TArray<FPlacement> Flying;
    TArray<TWeakObjectPtr<AActor>> RevealOnly;
    FPlacement LandingMonolith;
    TWeakObjectPtr<AActor> RevealPlatform;
    FVector RevealPlatformTopLocal = FVector::ZeroVector;
    TArray<FLightPose> AuthoredLights;
    TArray<FSpinPose> SpinActors;
    float LightingFraction = -1.f;
    float MonolithLightFraction = -1.f;
    bool bPrepared = false;
    bool bFinished = false;
};
