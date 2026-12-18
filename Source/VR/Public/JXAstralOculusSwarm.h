#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "JXPunchTiming.h"
#include "JXAstralOculusSwarm.generated.h"

class UStaticMesh;
class UStaticMeshComponent;
class UMeshComponent;
class UPoseableMeshComponent;
class USkeletalMesh;
class UMaterialInterface;

USTRUCT()
struct FJXAstralOculusFormationEntry
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category="Formation")
    TObjectPtr<UStaticMesh> Mesh;

    UPROPERTY(EditAnywhere, Category="Formation")
    FTransform Pose = FTransform::Identity;
};

struct FJXAstralOculusCue
{
    double Time = 0.;
    bool bDouble = false;
};

struct FJXCityHandPlacement
{
    FTransform Pose = FTransform::Identity;
    TWeakObjectPtr<UPoseableMeshComponent> Component;
    FVector SizeReference = FVector::OneVector;
};

enum class EJXAstralOculusState : uint8 { Formation, Preview, Ready, Windup, Lunge, Dissolve, Done };
enum class EJXAstralOculusPunch : uint8 { Ignored, Armed, Hit, Perfect, ArmedPerfect };

struct FJXAstralOculusUpdate
{
    int32 Misses = 0;
    int32 Damage = 0;
};

struct FJXAstralOculusPrompt
{
    FVector Location = FVector::ZeroVector;
    FVector Target = FVector::ZeroVector;
    float Radius = 0.f;
    float StopRadius = 0.f;
    double CueTime = 0.;
    double PreviewStart = 0.;
    double FlightStart = 0.;
    double CountdownStart = 0.;
    double Deadline = 0.;
    float CountdownRemaining = 0.f;
    bool bPrewarm = false;
    bool bCanStrike = false;
    bool bDouble = false;
    uint8 Hands = 0;
    EJXAstralOculusState State = EJXAstralOculusState::Formation;
};

/** Clocked by the concert. The authored pose is the starting point of the opening encounter. */
UCLASS()
class VR_API AJXAstralOculusSwarm : public AActor
{
    GENERATED_BODY()

public:
    AJXAstralOculusSwarm();

    UPROPERTY(EditInstanceOnly, Category="Astral|Formation")
    TArray<FJXAstralOculusFormationEntry> Formation;

    /** Show the target guide before departure. The outer ring uses the shared beat countdown. */
    UPROPERTY(EditAnywhere, Category="Astral|Eye Timing", meta=(ClampMin="1.0", ClampMax="9.0", Units="s"))
    float PreviewLeadSeconds = 6.25f;

    /** How far ahead of the chart beat an eye starts flying towards its stop point. */
    UPROPERTY(EditAnywhere, Category="Astral|Eye Timing", meta=(ClampMin="1.0", ClampMax="8.0", Units="s"))
    float ApproachSeconds = 4.75f;

    /** Skip opening chart marks that leave less warning than this after free break. */
    UPROPERTY(EditAnywhere, Category="Astral|Eye Timing", meta=(ClampMin="2.0", ClampMax="5.0", Units="s"))
    float OpeningReactionSeconds = 2.5f;

    double FirstAllowedEyeBeat(double CombatStartTime) const
    {
        return CombatStartTime + FMath::Clamp(double(OpeningReactionSeconds),2.,5.);
    }

    /** Time to hit with the other hand after starting a double punch. */
    UPROPERTY(EditAnywhere, Category="Astral|Eye Timing", meta=(ClampMin="0.12", ClampMax="1.5", Units="s"))
    float DoublePunchWindowSeconds = .80f;

    /** Extra starting radius for the mob and Boss countdown rings, in HUD units. */
    UPROPERTY(EditAnywhere, Category="Astral|Eye Timing", meta=(ClampMin="60.0", ClampMax="270.0"))
    float CountdownStartPadding = 212.f;

    void StartRound(const TArray<FJXAstralOculusCue>& Cues, const FVector& Eye, const FVector& Forward,
        double BreachTime, double PhaseTime, uint32 RoundSeed, double CombatStartTime, const FJXPunchTiming& Timing);
    bool StartCityRound(const TArray<FJXAstralOculusCue>& Cues, USkeletalMesh* HandMesh, const FVector& BossCenter,
        const FVector& Eye, const FVector& Forward, double BreachTime, double PhaseTime, uint32 RoundSeed,
        double CombatStartTime, double FirstAttackBeat, TConstArrayView<FJXCityHandPlacement> AuthoredHands,
        TConstArrayView<TObjectPtr<UMaterialInterface>> HandMaterials, const FJXPunchTiming& Timing);

    FJXAstralOculusUpdate Advance(double SongTime, const FVector& Eye);
    EJXAstralOculusPunch Punch(double InputTime, double VisualTime, int32 Hand, const FVector& Eye, const FVector& Aim,
        FVector& OutHitCenter);
    bool GetPrompt(double Time, FJXAstralOculusPrompt& Out, const FVector& ViewEye = FVector::ZeroVector,
        const FVector& ViewDirection = FVector::ZeroVector, TArray<FJXAstralOculusPrompt>* Following = nullptr) const;
    // A late breach can discard expired chart entries before the swarm is created.
    const FJXAstralOculusCue* FirstPlayableCue() const { return Eyes.IsEmpty() ? nullptr : &Eyes[0].Cue; }
    void Reset();

private:
    friend struct FJXAstralPhaseRegression;
    friend struct FJXCityHandPhaseRegression;

    struct FOculus
    {
        FJXAstralOculusCue Cue;
        TWeakObjectPtr<UMeshComponent> Mesh;
        FTransform AuthoredPose;
        FVector CityCombatVisualScale = FVector::OneVector;
        FVector LaunchOrigin = FVector::ZeroVector;
        FVector Target = FVector::ZeroVector;
        FVector LastPosition = FVector::ZeroVector;
        double PreviewTime = 0.;
        double LaunchTime = 0.;
        double NextDistantPose = -1.;
        double CountdownTime = 0.;
        double StateTime = 0.;
        double FirstPunchTime = 0.;
        double CounterScale = 1.;
        float Radius = 0.f;
        float LastScale = 0.f;
        float LastCurl = 0.f;
        float PalmReveal = 0.f;
        int32 FormationLayer = 0;
        uint8 Hands = 0;
        bool bTargetLatched = false;
        bool bPerfectFirst = false;
        bool bBorrowedCityHand = false;
        EJXAstralOculusState State = EJXAstralOculusState::Formation;
    };

    struct FCityFingerJoint
    {
        int32 Index;
        FQuat ReferenceRotation;
        double MaxBendRadians;
    };

    void StartRoundInternal(const TArray<FJXAstralOculusCue>& Cues, const FVector& Eye, const FVector& Forward,
        double BreachTime, double PhaseTime, uint32 RoundSeed, double CombatStartTime, USkeletalMesh* HandMesh,
        const FVector& BossCenter, double FirstAttackBeat, TConstArrayView<FJXCityHandPlacement> AuthoredHands,
        TConstArrayView<TObjectPtr<UMaterialInterface>> HandMaterials, const FJXPunchTiming& Timing);
    TArray<FJXCityHandPlacement> BuildCityHandShell(int32 Count, TConstArrayView<FJXCityHandPlacement> AuthoredHands,
        uint32 RoundSeed) const;
    void PlaceCityHand(FOculus& Eye, UPoseableMeshComponent& Mesh, const FVector& Location, const FVector& LookAt,
        float Scale, double SongTime) const;

    FVector FormationPoint(const FOculus& Eye, double At, int32 Index) const;
    void Place(FOculus& Eye, const FVector& Location, const FVector& LookAt, float Scale, float Facing, double SongTime);
    double PunchDeadline(const FOculus& Eye) const;
    static double AimError(const FOculus& Eye, const FVector& EyePosition, const FVector& Ray);

    TArray<FOculus> Eyes;
    FJXPunchTiming PunchTiming;
    FVector InitialEye = FVector::ZeroVector;
    FVector InitialForward = FVector::ForwardVector;
    FVector InitialRight = FVector::RightVector;
    FVector CityFormationCenter = FVector::ZeroVector;
    FVector CityPalmLocal = FVector(0.,-1.8,13.4);
    TArray<FCityFingerJoint,TInlineAllocator<15>> CityFingerJoints;
    float CityCombatScale = 1.f;
    bool bCityRound = false;
    double OpenedAt = 0.;
    double CombatStartsAt = 0.;
    double EndsAt = 0.;
    double ActiveDoubleWindow = .80;
};
