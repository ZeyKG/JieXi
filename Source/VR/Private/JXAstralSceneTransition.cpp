#include "JXAstralSceneTransition.h"

#include "JXAstralGroundSurface.h"
#include "JXAstralJumpFX.h"
#include "Components/LightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"

namespace
{
constexpr double RevealPlatformLatestStart = .10;
constexpr double IvoryFadeSeconds = 2.;

struct FSpinTarget
{
    FName Actor;
    FName Mesh;
    double DegreesPerSecond;
};

// Stable instance and mesh names from L_JX_OutdoorAstral. The middle
// piece of this set uses the CofferMass mesh and its own outliner label.
const FSpinTarget SpinTargets[] =
{
    { TEXT("StaticMeshActor_31"), TEXT("SM_S1_TwinReveal"), 2. },
    { TEXT("StaticMeshActor_32"), TEXT("SM_S1_CofferMass"), 4. },
    { TEXT("StaticMeshActor_33"), TEXT("SM_S1_TwinReveal"), 6. }
};
const FName IvoryLightActor(TEXT("SpotLight_1"));
}

AJXAstralSceneTransition::AJXAstralSceneTransition()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("AuthoredSceneOrigin")));
    JumpFX = CreateDefaultSubobject<UJXAstralJumpFX>(TEXT("BossEntranceDischarge"));
    JumpFX->SetupAttachment(GetRootComponent());
}

void AJXAstralSceneTransition::Prepare()
{
    ULevel* Level = GetLevel();
    if (bPrepared || !Level) return;
    bPrepared = true;
    for (AActor* Actor : Level->Actors)
    {
        if (!IsValid(Actor) || Actor->IsHidden() || Actor->HasAnyFlags(RF_Transient)) continue;
        for (ULightComponentBase* Light : TInlineComponentArray<ULightComponentBase*>(Actor))
        {
            if (!IsValid(Light) || Light->HasAnyFlags(RF_Transient)) continue;
            if (Light->IsA<ULightComponent>() || Light->IsA<USkyLightComponent>())
                AuthoredLights.Add({Light, Light->Intensity, Actor->GetFName() == IvoryLightActor});
        }
    }
    SetLightingFraction(0.f);
    SetLightingFraction(0.f, true);
    const FVector PlatformOrigin = IsValid(PlayPlatform) ? PlayPlatform->GetActorLocation() : GetActorLocation();
    TSet<AActor*> Registered;
    Registered.Add(PlayPlatform.Get());
    Registered.Add(BossLandingAnchor.Get());
    const auto FindRiseActor = [&](AActor* Override, FName MeshName) -> AActor*
    {
        if (IsValid(Override)) return Override;
        for (AActor* Actor : RiseActors)
        {
            if (!IsValid(Actor)) continue;
            const UStaticMeshComponent* Component = Actor->FindComponentByClass<UStaticMeshComponent>();
            const UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
            if (Mesh && Mesh->GetFName() == MeshName) return Actor;
        }
        return nullptr;
    };
    AActor* RearPlatform = FindRiseActor(BossRevealPlatform.Get(), TEXT("SM_S2_RearAmbulatory"));
    if (IsValid(RearPlatform) && !RearPlatform->IsHidden())
    {
        FVector Center, Extent;
        RearPlatform->GetActorBounds(false, Center, Extent);
        double Top = Center.Z + Extent.Z;
        if (const UStaticMeshComponent* Mesh = RearPlatform->FindComponentByClass<UStaticMeshComponent>())
        {
            FJXAstralGroundSurface Surface;
            if (Surface.BuildMesh(*Mesh)) Surface.HeightAt(FVector2D(Center), Top);
        }
        RevealPlatform = RearPlatform;
        RevealPlatformTopLocal = RearPlatform->GetActorTransform().InverseTransformPosition(FVector(Center.X, Center.Y, Top));
    }
    AActor* Monolith = FindRiseActor(LandingRiseActor.Get(), TEXT("SM_S2_FaultMonolith"));
    if (IsValid(Monolith) && !Monolith->IsHidden() && Monolith->GetRootComponent() && !Registered.Contains(Monolith))
    {
        Registered.Add(Monolith);
        CapturePlacement(*Monolith, LandingMonolith, false);
        // Start the entire tower below the foundation before it emerges.
        const FBox Bounds = Monolith->GetComponentsBoundingBox(true);
        if (Bounds.IsValid)
            LandingMonolith.TravelCm = FMath::Max(LandingMonolith.TravelCm, Bounds.Max.Z - Bounds.Min.Z);
    }
    const auto CollectGroup = [&](const TArray<TObjectPtr<AActor>>& Actors, TArray<FPlacement>& Group,
                                  const FVector& SortOrigin, bool bFlyIn)
    {
        for (AActor* Actor : Actors)
        {
            if (!IsValid(Actor) || Actor->IsHidden() || Registered.Contains(Actor) || !Actor->GetRootComponent()) continue;
            Registered.Add(Actor);
            CapturePlacement(*Actor, Group.AddDefaulted_GetRef(), bFlyIn);
        }
        Group.StableSort([&](const FPlacement& A, const FPlacement& B)
        {
            return FVector::DistSquared(SortOrigin, A.Final.GetLocation()) <
                   FVector::DistSquared(SortOrigin, B.Final.GetLocation());
        });
        const double LastStart = bFlyIn ? .60 : .65;
        for (int32 Index = 0; Index < Group.Num(); ++Index)
            Group[Index].Start = LastStart * Index / FMath::Max(1, Group.Num() - 1);
    };

    CollectGroup(RiseActors, Rising, PlatformOrigin, false);
    if (RevealPlatform.IsValid() && !Registered.Contains(RearPlatform) && RearPlatform->GetRootComponent())
    {
        Registered.Add(RearPlatform);
        CapturePlacement(*RearPlatform, Rising.AddDefaulted_GetRef(), false);
    }
    if (FPlacement* Reveal = Rising.FindByPredicate([RearPlatform](const FPlacement& Entry)
        { return Entry.Actor.Get() == RearPlatform; }))
    {
        Reveal->Start = FMath::Min(Reveal->Start, RevealPlatformLatestStart);
        Rising.StableSort([](const FPlacement& A, const FPlacement& B) { return A.Start < B.Start; });
    }
    CollectGroup(FlyInActors, Flying, GetActorLocation(), true);
    for (AActor* Actor : RevealOnlyActors)
    {
        if (!IsValid(Actor) || Actor->IsHidden() || Registered.Contains(Actor)) continue;
        Registered.Add(Actor);
        RevealOnly.Add(Actor);
        Actor->SetActorHiddenInGame(true);
    }
    UE_LOG(LogTemp, Display,
        TEXT("JX_ASTRAL_SCENE prepared rises=%d flyins=%d visibility=%d platform=%s landing=%s bossReveal=%s monolith=%s lights=%d spins=%d ivory=%d"),
        Rising.Num(), Flying.Num(), RevealOnly.Num(), *GetNameSafe(PlayPlatform.Get()), *GetNameSafe(BossLandingAnchor.Get()),
        *GetNameSafe(RevealPlatform.Get()), *GetNameSafe(LandingMonolith.Actor.Get()), AuthoredLights.Num(),
        SpinActors.Num(), AuthoredLights.ContainsByPredicate([](const FLightPose& Pose) { return Pose.bMonolithCue; }));
}

void AJXAstralSceneTransition::CapturePlacement(AActor& Actor, FPlacement& Entry, bool bFlyIn)
{
    FVector BoundsOrigin, Extent;
    Actor.GetActorBounds(false, BoundsOrigin, Extent);
    Entry.Actor = &Actor;
    Entry.Final = Actor.GetActorTransform();
    Entry.OriginalMobility = Actor.GetRootComponent()->Mobility;
    Entry.TravelCm = bFlyIn ? FMath::Clamp(630. + .32 * Extent.X, 650., 1450.)
                            : FMath::Clamp(475. + .51 * Extent.Z, 560., 2900.);
    for (const FSpinTarget& Target : SpinTargets)
    {
        if (Actor.GetFName() != Target.Actor) continue;
        const UStaticMeshComponent* Component = Actor.FindComponentByClass<UStaticMeshComponent>();
        const UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
        if (Mesh && Mesh->GetFName() == Target.Mesh)
        {
            const FQuat Rotation = Entry.Final.GetRotation();
            Entry.SpinIndex = SpinActors.Add({&Actor, Rotation, Rotation, Target.DegreesPerSecond});
        }
        break;
    }
    Actor.SetActorHiddenInGame(true);
}

void AJXAstralSceneTransition::RestorePlacement(const FPlacement& Entry)
{
    AActor* Actor = Entry.Actor.Get();
    if (!Actor) return;
    // The level transform can be applied between Prepare and Reset.
    // Actors that have not started moving already have the right world position.
    if (Entry.bShown && (!Entry.bSettled || Entry.SpinIndex != INDEX_NONE))
    {
        Actor->SetActorTransform(Entry.Final, false, nullptr, ETeleportType::TeleportPhysics);
        Actor->GetRootComponent()->SetMobility(Entry.OriginalMobility);
    }
    Actor->SetActorHiddenInGame(false);
}

void AJXAstralSceneTransition::Reset()
{
    for (const FPlacement& Entry : Rising) RestorePlacement(Entry);
    for (const FPlacement& Entry : Flying) RestorePlacement(Entry);
    RestorePlacement(LandingMonolith);
    Rising.Reset();
    Flying.Reset();
    SpinActors.Reset();
    LandingMonolith = FPlacement{};
    RevealPlatform.Reset();
    for (const auto& Item : RevealOnly)
        if (AActor* Actor = Item.Get()) Actor->SetActorHiddenInGame(false);
    RevealOnly.Reset();
    SetLightingFraction(1.f);
    SetLightingFraction(1.f, true);
    AuthoredLights.Reset();
    LightingFraction = -1.f;
    MonolithLightFraction = -1.f;
    bPrepared = false;
    bFinished = false;
}

void AJXAstralSceneTransition::Update(double PhaseElapsed, double FadeDuration, double SecondsUntilLanding)
{
    if (!bPrepared || PhaseElapsed < 0.) return;
    const double LightingDuration = PhaseElapsed + FMath::Max(0., SecondsUntilLanding);
    const double LightProgress = SecondsUntilLanding <= 0. ? 1. : PhaseElapsed / LightingDuration;
    SetLightingFraction(static_cast<float>(FMath::SmoothStep(0., 1., LightProgress)));

    if (bFinished) return;
    const double Progress = FadeDuration > 0. ? FMath::Clamp(PhaseElapsed / FadeDuration, 0., 1.) : 1.;
    UpdateGroup(Rising, Progress, false);
    UpdateGroup(Flying, Progress, true);
    if (Progress < 1.) return;
    for (const auto& Item : RevealOnly)
        if (AActor* Actor = Item.Get()) Actor->SetActorHiddenInGame(false);
    bFinished = true;
    UE_LOG(LogTemp, Display, TEXT("JX_ASTRAL_SCENE settled elapsed=%.3f rises=%d flyins=%d visibility=%d"),
        PhaseElapsed, Rising.Num(), Flying.Num(), RevealOnly.Num());
}

void AJXAstralSceneTransition::SetLightingFraction(float Fraction, bool bMonolithCue)
{
    float& LastFraction = bMonolithCue ? MonolithLightFraction : LightingFraction;
    if (LastFraction == Fraction) return;
    LastFraction = Fraction;
    for (const FLightPose& Pose : AuthoredLights)
    {
        if (Pose.bMonolithCue != bMonolithCue) continue;
        const float Intensity = Pose.Intensity * Fraction;
        if (ULightComponent* Light = Cast<ULightComponent>(Pose.Light.Get())) Light->SetIntensity(Intensity);
        else if (USkyLightComponent* Sky = Cast<USkyLightComponent>(Pose.Light.Get())) Sky->SetIntensity(Intensity);
    }
}

void AJXAstralSceneTransition::UpdateOngoingEffects(double PhaseElapsed, double SecondsSinceMonolithSettle)
{
    if (!bPrepared || PhaseElapsed < 0.) return;
    for (const FSpinPose& Pose : SpinActors)
    {
        AActor* Actor = Pose.Actor.Get();
        if (!Actor || Actor->IsHidden()) continue;
        const double Degrees = FMath::Fmod(PhaseElapsed * Pose.DegreesPerSecond, 360.);
        // Positive Unreal roll is clockwise when looking along world +X.
        const FQuat Spin = FRotator(0., 0., Degrees).Quaternion();
        Actor->SetActorRotation(Spin * Pose.TransitionRotation, ETeleportType::TeleportPhysics);
    }

    if (!LandingMonolith.bSettled || SecondsSinceMonolithSettle < 0.) return;
    const float Fraction = static_cast<float>(FMath::SmoothStep(0., IvoryFadeSeconds, SecondsSinceMonolithSettle));
    const bool bComplete = MonolithLightFraction < 1.f && SecondsSinceMonolithSettle >= IvoryFadeSeconds;
    SetLightingFraction(Fraction, true);
    if (bComplete)
        UE_LOG(LogTemp, Display, TEXT("JX_ASTRAL_SCENE ivoryFadeComplete elapsed=%.3f"), SecondsSinceMonolithSettle);
}

void AJXAstralSceneTransition::UpdateBossLandingEffects(double SecondsSinceLanding, double PauseSeconds)
{
    if (!bPrepared || SecondsSinceLanding < 0. || !LandingMonolith.Actor.IsValid() || LandingMonolith.bSettled) return;
    const bool bWasShown = LandingMonolith.bShown;
    const double Progress = PauseSeconds > 0. ? FMath::Clamp(SecondsSinceLanding / PauseSeconds, 0., 1.) : 1.;
    UpdatePlacement(LandingMonolith, Progress, false);
    if (!bWasShown)
        UE_LOG(LogTemp, Display, TEXT("JX_ASTRAL_SCENE monolithRise elapsed=%.3f duration=%.3f"), SecondsSinceLanding, PauseSeconds);
    if (LandingMonolith.bSettled)
        UE_LOG(LogTemp, Display, TEXT("JX_ASTRAL_SCENE monolithSettled elapsed=%.3f"), SecondsSinceLanding);
}

void AJXAstralSceneTransition::UpdateGroup(TArray<FPlacement>& Group, double Progress, bool bFlyIn)
{
    const double MoveSpan = bFlyIn ? .40 : .35;
    for (FPlacement& Entry : Group)
    {
        if (Progress < Entry.Start) break;
        UpdatePlacement(Entry, FMath::Clamp((Progress - Entry.Start) / MoveSpan, 0., 1.), bFlyIn);
    }
}

void AJXAstralSceneTransition::UpdatePlacement(FPlacement& Entry, double Progress, bool bFlyIn)
{
    AActor* Actor = Entry.Actor.Get();
    if (!Actor || Entry.bSettled) return;
    const FVector Direction = bFlyIn ? GetActorForwardVector() : FVector::UpVector;
    const double Remaining = 1. - FMath::SmoothStep(0., 1., Progress);
    const bool bSpins = Entry.SpinIndex != INDEX_NONE;
    if (!Entry.bShown && (Progress < 1. || bSpins)) Actor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
    if (Progress < 1. || Entry.bShown)
    {
        const FVector Position = Entry.Final.GetLocation() - Direction * (Entry.TravelCm * Remaining);
        // Looking along +X, easing a positive starting roll to zero turns clockwise.
        const FQuat Rotation = bFlyIn ? FQuat(Direction, FMath::DegreesToRadians(6. * Remaining)) * Entry.Final.GetRotation()
                                     : Entry.Final.GetRotation();
        if (bSpins) SpinActors[Entry.SpinIndex].TransitionRotation = Rotation;
        Actor->SetActorLocationAndRotation(Position, Rotation, false, nullptr, ETeleportType::TeleportPhysics);
    }
    if (!Entry.bShown)
    {
        Entry.bShown = true;
        Actor->SetActorHiddenInGame(false);
    }
    if (Progress < 1.) return;
    if (!bSpins) Actor->GetRootComponent()->SetMobility(Entry.OriginalMobility);
    Entry.bSettled = true;
}

bool AJXAstralSceneTransition::TryGetBossRevealPlatformTransform(FTransform& Out) const
{
    const AActor* Platform = RevealPlatform.Get();
    if (!Platform || Platform->IsHidden()) return false;
    const FTransform PlatformTransform = Platform->GetActorTransform();
    Out = FTransform(PlatformTransform.GetRotation(), PlatformTransform.TransformPosition(RevealPlatformTopLocal));
    return true;
}

FTransform AJXAstralSceneTransition::GetBossLandingTransform() const
{
    return IsValid(BossLandingAnchor) ? BossLandingAnchor->GetActorTransform() : GetActorTransform();
}
