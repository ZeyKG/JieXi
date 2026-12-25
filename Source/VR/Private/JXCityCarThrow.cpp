#include "JXCityCarThrow.h"
#include "JXCityProbe.h"
#include "JXCityTrial.h"
#include "JXCityHandPhase.h"
#include "Components/StaticMeshComponent.h"
#include "Curves/CurveFloat.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"

namespace JXCarThrow
{
// Substrate rough refraction produces an opaque disc on the gallery rings under desktop
// MSAA. Keep distortion, bypass only its blur and restore the previous tagged value.
void SetSharpRefraction(const UObject& Owner, bool bActive)
{
#if PLATFORM_WINDOWS
    IConsoleManager& Console = IConsoleManager::Get();
    IConsoleVariable* Blur = Console.FindConsoleVariable(TEXT("r.Refraction.Blur"));
    if (!Blur) return;
    const FName Tag(TEXT("JXCityRefraction"), Owner.GetUniqueID());
    const IConsoleVariable* AA = Console.FindConsoleVariable(TEXT("r.AntiAliasingMethod"));
    if (!bActive) Blur->Unset(ECVF_SetByTemp, Tag);
    else if (AA && AA->GetInt() == 3) Blur->Set(0, ECVF_SetByTemp, Tag);
#endif
}

double Phase(const UCurveFloat* Timing, double Age)
{
    if (Timing) return FMath::Clamp(double(Timing->GetFloatValue(float(Age))), 0., 5.);
    constexpr double Keys[] = {0., 2., Release - .55, Release - .17, Release, End};
    for (int32 I = 1; I < UE_ARRAY_COUNT(Keys); ++I)
        if (Age < Keys[I]) return I - 1. + FMath::Max(0., (Age - Keys[I-1]) / (Keys[I] - Keys[I-1]));
    return 5.;
}

FTransform Center(const UStaticMeshComponent& Car)
{
    FTransform Pose = Car.GetComponentTransform();
    Pose.SetLocation(Pose.TransformPosition(Car.GetStaticMesh()->GetBounds().Origin));
    return Pose;
}

void Place(UStaticMeshComponent& Car, const FTransform& Pose)
{
    FTransform MeshPose = Pose;
    MeshPose.AddToTranslation(-Pose.TransformVector(Car.GetStaticMesh()->GetBounds().Origin));
    Car.SetWorldTransform(MeshPose, false, nullptr, ETeleportType::TeleportPhysics);
}

FTransform Prepare(const FTransform& Hover, const FVector& Target, double P, bool bLeft)
{
    // Hold still throughout the warning. Release with a non-zero forward velocity.
    if (P <= 1.) return Hover;
    const FVector Aim = (Target - Hover.GetLocation()).GetSafeNormal();
    const FVector Side = FVector::CrossProduct(FVector::UpVector, Aim).GetSafeNormal();
    const double Sign = bLeft ? -1. : 1.;
    const double Lift = FMath::SmoothStep(1., 2.12, P);
    const double Pull = FMath::SmoothStep(1.95, 3., P);
    const double Stroke = FMath::Square(FMath::Clamp(P - 3., 0., 1.));
    FTransform Pose = Hover;
    Pose.AddToTranslation(FVector::UpVector * (142.*Lift + 15.*Pull + 45.*Stroke) + Aim * (-124.*Pull + 126.*Stroke)
        + Side * (Sign * 21. * (Pull - Stroke)));
    Pose.SetRotation(FQuat(Side, .15*Lift + .16*Pull - .165*Stroke) *
        FQuat(Aim, Sign*(.11*Lift - .098*Stroke)) * Hover.GetRotation());
    return Pose;
}

FTransform Flight(const FTransform& Start, const FVector& Target, double Alpha, double Seconds, double Spin)
{
    // The displayed centre uses the sweep's linear progress with its own endpoint.
    // Calculate the spin axis from the full path so it is defined even at release.
    const FVector Point = FMath::Lerp(Start.GetLocation(), Target, Alpha);
    const FVector Aim = (Target - Start.GetLocation()).GetSafeNormal();
    const FVector Side = FVector::CrossProduct(FVector::UpVector, Aim).GetSafeNormal();
    const FVector Axis = (-Side * .165 - Aim * (.098 * FMath::Sign(Spin))).GetSafeNormal();
    return FTransform(FQuat(Axis, FMath::Abs(Spin) * Alpha * Seconds) * Start.GetRotation(), Point, Start.GetScale3D());
}

UNiagaraComponent* CreateFX(AActor& Owner, USceneComponent& Parent, UNiagaraSystem* System)
{
    if (!System) return nullptr;
    auto* FX = NewObject<UNiagaraComponent>(&Owner, NAME_None, RF_Transient);
    FX->SetupAttachment(&Parent);
    FX->SetAbsolute(true, true, true);
    FX->SetAutoActivate(false);
    FX->SetAsset(System);
    FX->SetCastShadow(false);
    Owner.AddInstanceComponent(FX);
    FX->RegisterComponent();
    return FX;
}

void CreateFlames(FFlames& Flames, AActor& Owner, UStaticMeshComponent& Car, UNiagaraSystem* System)
{
    if (!System) return;
    // A single set of trails and sparks, plus local flame patches over the hood and boot.
    // Avoid three overlapping Niagara ribbon simulations on mobile.
    constexpr int32 Plumes=PLATFORM_ANDROID ? 1 : 3;
    for (int32 I = 0; I < Plumes; ++I)
    {
        UNiagaraComponent* Fire = CreateFX(Owner, Car, System);
        #if WITH_JX_PICO_ROOM_SCENE
        // Keep the red flame, bright ribbon and foreground sparks. Do not
        // simulate the overlapping dark trails and lens bursts on every car.
        if (Fire)
            for (const FName Emitter : {FName(TEXT("Trail_Black")), FName(TEXT("Sparks_Black")),
                FName(TEXT("Reflaction")), FName(TEXT("Wave_Burst"))})
                Fire->SetEmitterEnable(Emitter, false);
#endif
        if (I != 0)
            for (const FName Emitter : {FName(TEXT("Trail_Color")), FName(TEXT("Trail_Black")), FName(TEXT("Sparks_Black")),
                FName(TEXT("Sparks_Lights")), FName(TEXT("Reflaction")), FName(TEXT("Wave_Burst"))})
                Fire->SetEmitterEnable(Emitter, false);
        Flames.Add(Fire);
    }
}

void Wrap(UStaticMeshComponent& Car, UNiagaraComponent* Smoke, const FFlames& Flames, UNiagaraComponent* Staff,
    double Age, const FVector& Eye, bool bShow)
{
    const FTransform Pose = Center(Car);
    const FVector Extent = Car.GetStaticMesh()->GetBounds().BoxExtent * Pose.GetScale3D().GetAbs();
    const double Length = 2. * Extent.GetMax();
    const FVector View = Eye - Pose.GetLocation();
    const double Distance = View.Size();
    const FVector ToViewer = View.GetSafeNormal();
    const FVector LocalView = Pose.GetRotation().UnrotateVector(ToViewer);

    // Trace from each anchor to the viewer-facing skin of the oriented bounds.
    // Re-evaluate in the car's frame so rolling the roof away reveals fire on the underside.
    const auto Skin = [&](const FVector& Anchor)
    {
        const FVector Point = Extent * Anchor;
        const FVector Ray = (LocalView * Distance - Point).GetSafeNormal();
        double Depth = Length;
        for (int32 I = 0; I < 3; ++I)
            if (FMath::Abs(Ray[I]) > UE_DOUBLE_SMALL_NUMBER)
                Depth = FMath::Min(Depth, (Extent[I] - FMath::Sign(Ray[I]) * Point[I]) / FMath::Abs(Ray[I]));
        return Pose.GetLocation() + Pose.GetRotation().RotateVector(Point + Ray * (Depth + .015 * Length));
    };
    const auto Bind = [&](UNiagaraComponent* FX, const FVector& Origin, double Size, bool bVisible, bool bStaff = false)
    {
        if (!FX) return;
#if PLATFORM_ANDROID && !UE_BUILD_SHIPPING
        // Keep particle age, car transforms and contact times identical.
        FX->SetVisibility(bVisible && (bStaff || !JXCityProbe::SuppressCarParticles(FX->GetWorld())));
#else
        FX->SetVisibility(bVisible);
#endif
        if (!bVisible) return;
        FX->SetWorldTransform(FTransform(Pose.GetRotation(), Origin, FVector(Size)));
        if (!FX->IsActive())
        {
            FX->Activate(false);
            if (bStaff) FX->AdvanceSimulationByTime(.37f, 1.f / 60.f);
        }
    };
    Bind(Smoke, Pose.GetLocation() + ToViewer * Length * .075,
        (Length / 145.) * FMath::Lerp(.14, 1., FMath::SmoothStep(0., 1.58, Age)) *
        FMath::Lerp(.48, 1., FMath::SmoothStep(140., 820., Distance)), bShow && Distance > 130.);

    const double Near = FMath::SmoothStep(80., 360., Distance);
    const double Strength = .28 + .52 * FMath::SmoothStep(.12, 1.95, Age) + .20 * FMath::SmoothStep(2., Release, Age);
    // Overlap the three plumes across a broadside view, without enlarging them at contact.
    const double FireSize = Length / 360. * Strength * FMath::Lerp(.45, 1., Near) * (Staff ? .78 : 1.);
    for (int32 I = 0; I < Flames.Num(); ++I)
    {
        const double EndSign = I == 0 ? 0. : (I == 1 ? -1. : 1.);
        const FVector Anchor(.62 * EndSign, .31 * EndSign, I ? -.10 : .30);
        Bind(Flames[I].Get(), Skin(Anchor), FireSize*(WITH_JX_PICO_ROOM_SCENE?.86:(PLATFORM_ANDROID?1.16:1.)), bShow && Distance > 88.);
    }

    // Keep all ten gallery emitters together. Reduce angular coverage only at the guard.
    Bind(Staff, Skin(FVector::ZeroVector), Length / 402. * FMath::Lerp(.45, 1., Near),
        bShow && Distance > 90., true);
}
}

namespace
{
using FCarSlot = FJXCityCarFleet::FSlot;

UStaticMeshComponent* NewCar(AActor& Owner, FCarSlot& Slot, const FTransform& At)
{
    UStaticMeshComponent* Source = Slot.Source.Get();
    if (!Source) return nullptr;
    if (!Slot.bRetired)
    {
        Source->UnregisterComponent();
        Slot.bRetired = true;
    }
    auto* Car = NewObject<UStaticMeshComponent>(&Owner, NAME_None, RF_Transient);
    Car->SetMobility(EComponentMobility::Movable);
    Car->SetCanEverAffectNavigation(false);
    Car->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Car->SetGenerateOverlapEvents(false);
    Car->SetCastShadow(false);
    Car->SetLightingChannels(true, true, false);
    Car->SetStaticMesh(Source->GetStaticMesh());
    // The thrown car is a new component. Copy the parked car's verified
    // detail level before registration so it cannot pop into a lower LOD.
    if (JXCityTrial::Enabled() && Car->GetStaticMesh())
    {
        Car->bOverrideMinLOD = true;
        Car->MinLOD = Source->MinLOD;
        Car->SetForcedLodModel(Source->GetForcedLodModel());
#if !UE_BUILD_SHIPPING
        UE_LOG(LogTemp, Display, TEXT("JX_GEOMETRY throw=%s forced=%d minLOD=%d triangles=%d"),
            *Car->GetStaticMesh()->GetName(), Car->GetForcedLodModel(), int32(Car->MinLOD),
            Car->GetStaticMesh()->GetNumTriangles(0));
#endif
    }
#if WITH_JX_PICO_ROOM_SCENE
    else if (Car->GetStaticMesh() && Car->GetStaticMesh()->GetNumLODs()>1)
    {
        Car->bOverrideMinLOD=true;
        Car->MinLOD=1;
    }
#endif
    for (int32 I = 0; I < Source->GetNumMaterials(); ++I)
        Car->SetMaterial(I, Source->GetMaterial(I));
    Car->SetAbsolute(true, true, true);
    JXCarThrow::Place(*Car, At);
    Owner.AddInstanceComponent(Car);
    Car->RegisterComponent();
    Slot.Car = Car;
    return Car;
}

template<class T>
void RemoveCarPart(TWeakObjectPtr<T>& Part)
{
    if (T* C = Part.Get())
    {
        C->GetOwner()->RemoveInstanceComponent(C);
        C->DestroyComponent();
    }
    Part.Reset();
}
}

void JXCarThrow::ClearFlames(FFlames& Flames)
{
    for (auto& Fire : Flames) RemoveCarPart(Fire);
    Flames.Reset();
}

void FJXCityCarFleet::Init(AJXCityHandPhase& Phase, UCurveFloat* Curve, UNiagaraSystem* Smoke, UNiagaraSystem* Fire)
{
    Timing = Curve;
    SmokeSystem = Smoke;
    FireSystem = Fire;
    Random.GenerateNewSeed();
    for (const FJXCityOpeningActor& Entry : Phase.OpeningActors)
    {
        auto* Actor = Cast<AStaticMeshActor>(Entry.Actor.Get());
        auto* Mesh = Actor ? Actor->GetStaticMeshComponent() : nullptr;
        if (!Mesh || !Mesh->GetStaticMesh() || Entry.bRetireAfterEnd) continue;
        const FName Name = Mesh->GetStaticMesh()->GetFName();
        if (Name != TEXT("SM_Sedan_01a") && Name != TEXT("SM_SUV_01a")) continue;
        FSlot& Slot = Slots.AddDefaulted_GetRef();
        Slot.Source = Mesh;
        const auto ToWorld = [&](const FTransform& Local)
        {
            FTransform World = Local * Phase.GetActorTransform();
            World.SetLocation(World.TransformPosition(Mesh->GetStaticMesh()->GetBounds().Origin));
            return World;
        };
        Slot.Ground = ToWorld(Entry.StartPose);
        Slot.Anchor = Slot.Hover = ToWorld(Entry.EndPose);
    }
    // The high cars can be hidden by the lip of the player's initial wall opening.
    // Lead with the low sedan, so the first two-second warning is readable.
    Slots.StableSort([](const FSlot& A, const FSlot& B){ return A.Anchor.GetLocation().Z < B.Anchor.GetLocation().Z; });
    UE_LOG(LogTemp, Display, TEXT("JX_THROW fleet=%d smoke=%s curve=%s"), Slots.Num(), *GetNameSafe(Smoke), *GetNameSafe(Curve));
}

void FJXCityCarFleet::Add(int32 Cue, double Fire)
{
    FCast& Cast = Casts.AddDefaulted_GetRef();
    Cast.Cue = Cue;
    Cast.Fire = Fire;
}

void FJXCityCarFleet::Reserve(AActor& Owner, FCast& Cast, const FTransform& Body, const FVector& Target)
{
    if (Cast.Slot != INDEX_NONE || bDropped) return;
    const FCast* Last = nullptr;
    for (const FCast& Other : Casts)
        if (Other.Slot != INDEX_NONE && Other.Fire < Cast.Fire && (!Last || Other.Fire > Last->Fire))
            Last = &Other;

    double Best = -DBL_MAX;
    for (int32 I = 0; I < Slots.Num(); ++I)
    {
        const FSlot& Slot = Slots[I];
        if (!Slot.Source.IsValid() || Slot.RefillAt >= 0. || Cast.Fire - Slot.LastFire < JXCarThrow::End) continue;
        const FVector Local = Body.InverseTransformPositionNoScale(Slot.Hover.GetLocation());
        // Prefer the free arm in dense runs and avoid reaching through the caster.
        const bool bBehind = Local.X < 0. && FMath::Abs(Local.Y) < -.42 * Local.X;
        const bool bLeft = Last && bBehind ? !Last->bLeft : Local.Y < 0.;
        const double Side = Last && bLeft == Last->bLeft ? -5000. : 0.;
        const double Room = FMath::Min(0., Local.Size2D() - 1000.) * 5. - (Local.Size2D() < 775. ? 9000. : 0.);
        const double Score = Side + Room + FMath::Clamp(Local.X, -1000., 300.) * .45
            + Random.FRandRange(0.f, 220.f) - Slot.LastFire * 8.;
        if (Last && Score <= Best) continue;
        Best = Score;
        Cast.Slot = I;
        Cast.bLeft = bLeft;
        if (!Last) break;
    }
    if (Cast.Slot == INDEX_NONE) return;
    FSlot& Slot = Slots[Cast.Slot];
    if (!Slot.Car.IsValid())
    {
        Slot.Hover = JXCarThrow::Center(*Slot.Source.Get());
        NewCar(Owner, Slot, Slot.Hover);
    }
    Slot.LastFire = Cast.Fire;
    Cast.ArmReady = Cast.Fire - JXCarThrow::Release;
    for (const FCast& Earlier : Casts)
        if (Earlier.Slot != INDEX_NONE && Earlier.Fire < Cast.Fire && Earlier.bLeft == Cast.bLeft)
            Cast.ArmReady = FMath::Max(Cast.ArmReady, Earlier.Fire + (JXCarThrow::End - JXCarThrow::Release) - .07);
    Cast.Target = Target;
    Cast.Hover = Slot.Hover;
    // The red system already marks the car. Keep smoke as fallback if fire is unavailable.
#if WITH_JX_PICO_ROOM_SCENE
    if (!FireSystem.IsValid())
#endif
        Cast.Smoke = JXCarThrow::CreateFX(Owner, *Slot.Car.Get(), SmokeSystem.Get());
    JXCarThrow::CreateFlames(Cast.Flames, Owner, *Slot.Car.Get(), FireSystem.Get());
    UE_LOG(LogTemp, Display, TEXT("JX_THROW mark cue=%d slot=%d left=%d fire=%.3f center=%s"), Cast.Cue, Cast.Slot,
        Cast.bLeft, Cast.Fire, *Cast.Hover.GetLocation().ToCompactString());
}

bool FJXCityCarFleet::Launch(AActor& Owner, int32 Cue, const FVector& Target, const FTransform& Body,
    FTransform& Start, double& Spin, TWeakObjectPtr<UStaticMeshComponent>& Car, TWeakObjectPtr<UNiagaraComponent>& Smoke,
    JXCarThrow::FFlames& Flames)
{
    FCast* Cast = Casts.FindByPredicate([Cue](const FCast& Item){ return Item.Cue == Cue; });
    if (!Cast || Cast->bReleased || bDropped) return false;
    Reserve(Owner, *Cast, Body, Target);
    if (Cast->Slot == INDEX_NONE) return false;
    FSlot& Slot = Slots[Cast->Slot];
    if (!Slot.Car.IsValid()) return false;
    Cast->bReleased = true;
    Cast->Target = Target;
    Start = JXCarThrow::Prepare(Cast->Hover, Target, 4., Cast->bLeft);
    Spin = Random.FRandRange(1.68f, 2.72f) * (Cast->bLeft ? -1. : 1.);
    Car = Slot.Car;
    Smoke = Cast->Smoke;
    Flames = MoveTemp(Cast->Flames);
    Slot.Car.Reset();
    Cast->Smoke.Reset();
    Slot.RefillAt = Cast->Fire + Random.FRandRange(.09f, .21f);
    Slot.RiseSeconds = Random.FRandRange(2.10f, 2.70f);
    JXCarThrow::Place(*Car.Get(), Start);
    UE_LOG(LogTemp, Display, TEXT("JX_THROW launch cue=%d slot=%d spin=%.3f refill=%.3f"), Cue, Cast->Slot, Spin, Slot.RefillAt);
    return true;
}

void FJXCityCarFleet::Refill(AActor& Owner, FSlot& Slot, double Time)
{
    if (Slot.RefillAt < 0. || Time < Slot.RefillAt) return;
    if (!Slot.Car.IsValid())
    {
        // No standby meshes. Derive each replacement from the authored locations, never from the previous jitter.
        const auto Jitter = [&](float Span){ return Random.FRandRange(-Span, Span); };
        Slot.Rise = Slot.Ground;
        Slot.Rise.AddToTranslation(FVector(Jitter(135), Jitter(120), 0.));
        Slot.Rise.SetRotation(FQuat(FVector::UpVector, Jitter(.55f)) * Slot.Ground.GetRotation());
        const FVector Previous = Slot.Hover.GetLocation();
        for (int32 Try = 0; Try < 12; ++Try)
        {
            Slot.Hover = Slot.Anchor;
            Slot.Hover.AddToTranslation(FVector(Jitter(185), Jitter(135), Jitter(215)));
            const FVector At = Slot.Hover.GetLocation();
            if (FVector::Dist(At, Previous) < 120.) continue;
            if (!Slots.ContainsByPredicate([&](const FSlot& Other)
                { return &Other != &Slot && FVector::Dist(At, Other.Hover.GetLocation()) < 510.; })) break;
        }
        Slot.Hover.SetRotation(FRotator(Jitter(22), Jitter(44), Jitter(26)).Quaternion() * Slot.Anchor.GetRotation());
        if (!NewCar(Owner, Slot, Slot.Rise)) return;
        UE_LOG(LogTemp, Display, TEXT("JX_THROW rise at=%.3f ground=%s hover=%s"), Time,
            *Slot.Rise.GetLocation().ToCompactString(), *Slot.Hover.GetLocation().ToCompactString());
    }
    const double T = (Time - Slot.RefillAt) / Slot.RiseSeconds;
    FTransform Pose;
    Pose.Blend(Slot.Rise, Slot.Hover, FMath::SmoothStep(0., 1., T));
#if WITH_JX_PICO_ROOM_SCENE
    // Avoid submitting replacements entirely below the tracked floor. Mark/
    // Launch uses only fully refilled slots and therefore always gets a visible car.
    const UStaticMesh* Model=Slot.Car->GetStaticMesh();
    const double Top=Pose.GetLocation().Z+(Model ? Model->GetBounds().SphereRadius*Pose.GetScale3D().GetAbsMax() : 0.);
    const bool bVisible=T>=1. || Top>=-40.;
    if (Slot.Car->IsVisible()!=bVisible) Slot.Car->SetVisibility(bVisible,false);
    if (!bVisible) return;
#endif
    JXCarThrow::Place(*Slot.Car.Get(), Pose);
    if (T >= 1.) Slot.RefillAt = -1.;
}

void FJXCityCarFleet::Drop(AActor& Owner, double Age)
{
    if (!bDropped)
    {
        bDropped = true;
        StopMarking();
        for (FSlot& Slot : Slots)
        {
            if (!Slot.Car.IsValid() && !Slot.bRetired && Slot.Source.IsValid())
                NewCar(Owner, Slot, JXCarThrow::Center(*Slot.Source.Get()));
            if (!Slot.Car.IsValid()) continue;
#if WITH_JX_PICO_ROOM_SCENE
            if(!Slot.Car->IsVisible()) Slot.Car->SetVisibility(true,false);
#endif
            Slot.Hover = JXCarThrow::Center(*Slot.Car.Get());
            const double GroundZ = Slot.Ground.GetLocation().Z -
                Slot.Car->GetStaticMesh()->GetBounds().BoxExtent.Z * Slot.Ground.GetScale3D().Z;
            Slot.FloorZ = JXCarThrow::SurfaceHeight(Slot.Source->GetOwner()->GetLevel(), Slot.Hover.GetLocation(), GroundZ);
        }
        UE_LOG(LogTemp, Display, TEXT("JX_THROW drop count=%d"), Slots.FilterByPredicate([](const FSlot& S){ return S.Car.IsValid(); }).Num());
    }
    bCleared = true;
    for (FSlot& Slot : Slots)
    {
        auto* Car = Slot.Car.Get();
        if (!Car) continue;
        FTransform Pose = Slot.Hover;
        Pose.AddToTranslation(FVector(0., 0., -490. * Age * Age));
        Pose.SetRotation(FQuat(FVector::RightVector, Age * .45) * Pose.GetRotation());
        JXCarThrow::Place(*Car, Pose);
        if (Car->Bounds.Origin.Z - Car->Bounds.BoxExtent.Z <= Slot.FloorZ) RemoveCarPart(Slot.Car);
        else bCleared = false;
    }
    if (bCleared) UE_LOG(LogTemp, Display, TEXT("JX_THROW clear age=%.3f"), Age);
}

void FJXCityCarFleet::Update(AActor& Owner, double Time, const FTransform& Body, const FVector& Target, double FallTime,
    FJXCityMageThrowPose (&Hands)[2])
{
    using namespace JXCarThrow;
    if (bCleared) return;
    if (FallTime >= 0.) { Drop(Owner, FallTime); return; }
    for (FSlot& Slot : Slots) Refill(Owner, Slot, Time);
    for (FCast& Cast : Casts)
    {
        const double Age = Time - Cast.Fire + Release;
        if (Age < 0.) continue;
        if (Age > End)
        {
            // A skipped chart section or cancelled cue must not leave a permanent smoke emitter.
            if (Cast.Smoke.IsValid()) RemoveCarPart(Cast.Smoke);
            if (!Cast.Flames.IsEmpty()) ClearFlames(Cast.Flames);
            continue;
        }
        Reserve(Owner, Cast, Body, Target);
        if (Cast.Slot == INDEX_NONE) continue;
        const double P = Phase(Timing.Get(), Age);
        const FTransform Pose = Prepare(Cast.Hover, Cast.Target, P, Cast.bLeft);
        if (!Cast.bReleased)
            if (auto* Car = Slots[Cast.Slot].Car.Get())
            {
                Place(*Car, Pose);
                Wrap(*Car, Cast.Smoke.Get(), Cast.Flames, nullptr, Age, Target);
            }
        FJXCityMageThrowPose& Arm = Hands[Cast.bLeft ? 1 : 0];
        // A second marked vehicle can wait for the previous follow-through on dense beats.
        if (Arm.Weight > 0.f && Arm.Phase < 4.85) continue;
        const float Blend = float(FMath::SmoothStep(Cast.ArmReady, Cast.ArmReady + .17, Time));
        Arm = { Body.InverseTransformPosition(Pose.GetLocation()), Body.InverseTransformPosition(Target), P, Blend, Cast.bLeft };
    }
}

void FJXCityCarFleet::StopMarking()
{
    for (FCast& Cast : Casts)
    {
        RemoveCarPart(Cast.Smoke);
        JXCarThrow::ClearFlames(Cast.Flames);
    }
}

void FJXCityCarFleet::Reset()
{
    StopMarking();
    for (FSlot& Slot : Slots)
    {
        RemoveCarPart(Slot.Car);
        if (Slot.bRetired && Slot.Source.IsValid() && !Slot.Source->IsRegistered() &&
            IsValid(Slot.Source->GetOwner()) && Slot.Source->GetOwner()->GetWorld() &&
            !Slot.Source->GetOwner()->GetWorld()->bIsTearingDown)
            Slot.Source->RegisterComponent();
    }
    Slots.Reset();
    Casts.Reset();
}
