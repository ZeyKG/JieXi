#pragma once

#include "CoreMinimal.h"
#include "JXCityMageAnimInstance.h"

class AJXCityHandPhase;
class UCurveFloat;
class UNiagaraComponent;
class UNiagaraSystem;
class UStaticMeshComponent;

// All car poses refer to the centre of the body, never to the tyre-level asset pivot.
namespace JXCarThrow
{
    // Keep the smoke cue and the music's impact beat fixed. Only the lift borrows flight time.
    constexpr double WarningToImpact = 5.05;
    constexpr double FlightSeconds = 1.60;
    constexpr double Release = WarningToImpact - FlightSeconds;
    constexpr double End = Release + .48;
    constexpr double FireTime(double Arrival) { return Arrival - FlightSeconds; }
    constexpr const TCHAR* SmokePath = TEXT("/Game/Animation/VFX/NS_JX_CarSmoke.NS_JX_CarSmoke");
    constexpr const TCHAR* FirePath = TEXT("/Game/Animation/VFX/NS_JX_CarFire.NS_JX_CarFire");
    constexpr const TCHAR* CarStaffPath = TEXT("/Game/Animation/VFX/NS_JX_CarStaffFull.NS_JX_CarStaffFull");
    constexpr const TCHAR* TimingPath = TEXT("/Game/Animation/Curve_JX_CarThrow.Curve_JX_CarThrow");
    constexpr const TCHAR* StaffPath = TEXT("/Game/BOSS/B2/MageMotionStudio/Dark_Element_Spell_VFX/VFX/Wizard_Staff/NS_Wizard_Staff.NS_Wizard_Staff");
    void SetSharpRefraction(const UObject& Owner, bool bActive);
    double Phase(const UCurveFloat* Timing, double Age);
    double SurfaceHeight(const ULevel* Level, const FVector& Position, double FallbackZ);
    FTransform Center(const UStaticMeshComponent& Car);
    void Place(UStaticMeshComponent& Car, const FTransform& Pose);
    FTransform Prepare(const FTransform& Hover, const FVector& Target, double Phase, bool bLeft);
    FTransform Flight(const FTransform& Start, const FVector& Target, double Alpha, double Seconds, double Spin);
    UNiagaraComponent* CreateFX(AActor& Owner, USceneComponent& Parent, UNiagaraSystem* System);
    using FFlames = TArray<TWeakObjectPtr<UNiagaraComponent>>;
    void CreateFlames(FFlames& Flames, AActor& Owner, UStaticMeshComponent& Car, UNiagaraSystem* System);
    void ClearFlames(FFlames& Flames);
    void Wrap(UStaticMeshComponent& Car, UNiagaraComponent* Smoke, const FFlames& Flames, UNiagaraComponent* Staff,
        double Age, const FVector& Eye, bool bShow = true);
}

struct FJXCityCarFleet
{
    struct FSlot
    {
        TWeakObjectPtr<UStaticMeshComponent> Source, Car;
        FTransform Ground, Anchor, Rise, Hover;
        double RefillAt = -1., RiseSeconds = 0., LastFire = -100.;
        double FloorZ = 0.;
        bool bRetired = false;
    };
    struct FCast
    {
        int32 Cue = INDEX_NONE, Slot = INDEX_NONE;
        double Fire = 0., ArmReady = 0.;
        bool bLeft = false, bReleased = false;
        TWeakObjectPtr<UNiagaraComponent> Smoke;
        JXCarThrow::FFlames Flames;
        FTransform Hover;
        FVector Target = FVector::ZeroVector;
    };
    TArray<FSlot> Slots;
    TArray<FCast> Casts;
    FRandomStream Random;
    TWeakObjectPtr<UCurveFloat> Timing;
    TWeakObjectPtr<UNiagaraSystem> SmokeSystem, FireSystem;
    bool bDropped = false, bCleared = false, bRefracting = false;

    void Init(AJXCityHandPhase& Phase, UCurveFloat* Curve, UNiagaraSystem* Smoke, UNiagaraSystem* Fire);
    void Add(int32 Cue, double Fire);
    void StopMarking();
    void Update(AActor& Owner, double Time, const FTransform& Body, const FVector& Target, double FallTime,
        FJXCityMageThrowPose (&Hands)[2]);
    bool Launch(AActor& Owner, int32 Cue, const FVector& Target, const FTransform& Body,
        FTransform& Start, double& Spin, TWeakObjectPtr<UStaticMeshComponent>& Car, TWeakObjectPtr<UNiagaraComponent>& Smoke,
        JXCarThrow::FFlames& Flames);
    void Reset();
private:
    void Reserve(AActor& Owner, FCast& Cast, const FTransform& Body, const FVector& Target);
    void Refill(AActor& Owner, FSlot& Slot, double Time);
    void Drop(AActor& Owner, double Age);
};
