#include "JXCityThrowPreview.h"
#include "JXCityCarThrow.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Curves/CurveFloat.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"

AJXCityThrowPreview::AJXCityThrowPreview()
{
    PrimaryActorTick.bCanEverTick = true;
}

void AJXCityThrowPreview::BeginPlay()
{
    Super::BeginPlay();
    const auto Tagged = [this](FName Tag) -> AActor*
    {
        TArray<AActor*> Actors;
        UGameplayStatics::GetAllActorsWithTag(this, Tag, Actors);
        return Actors.IsEmpty() ? nullptr : Actors[0];
    };
    if (AActor* Mage = Tagged(TEXT("JXPreviewMage"))) Body = Mage->FindComponentByClass<USkeletalMeshComponent>();
    if (AActor* Vehicle = Tagged(TEXT("JXPreviewCar"))) Car = Vehicle->FindComponentByClass<UStaticMeshComponent>();
    Target = Tagged(TEXT("JXPreviewTarget"));
    if (!Timing) Timing = LoadObject<UCurveFloat>(nullptr, JXCarThrow::TimingPath);
    Idle = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/BOSS/B2/MageMotionStudio/FlyingMage/Animations/InPlace/idle.idle"));
    if (!Body || !Car || !Car->GetStaticMesh() || !Target || !Idle)
    {
        UE_LOG(LogTemp, Error, TEXT("JX_THROW preview requires tagged mage, vehicle, target and idle animation"));
        SetActorTickEnabled(false);
        return;
    }
    if (AActor* Camera = Tagged(TEXT("JXPreviewCamera")))
        if (auto* PC = GetWorld()->GetFirstPlayerController())
        {
            PC->bAutoManageActiveCameraTarget = false;
            PC->SetViewTarget(Camera);
        }
    Body->SetAnimInstanceClass(UJXCityMageAnimInstance::StaticClass());
    Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    Body->SetComponentTickEnabled(true);
    Body->AddTickPrerequisiteActor(this);
    Car->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Hover = JXCarThrow::Center(*Car);
    Smoke = JXCarThrow::CreateFX(*this, *Car, LoadObject<UNiagaraSystem>(nullptr, JXCarThrow::SmokePath));
    JXCarThrow::CreateFlames(Flames, *this, *Car, LoadObject<UNiagaraSystem>(nullptr, JXCarThrow::FirePath));
    auto* StaffAsset = LoadObject<UNiagaraSystem>(nullptr, JXCarThrow::CarStaffPath);
    Staff = JXCarThrow::CreateFX(*this, *Car, StaffAsset ? StaffAsset : LoadObject<UNiagaraSystem>(nullptr, JXCarThrow::StaffPath));
}

void AJXCityThrowPreview::EndPlay(const EEndPlayReason::Type Reason)
{
    if (bRefracting) JXCarThrow::SetSharpRefraction(*this, false);
    bRefracting = false;
    Super::EndPlay(Reason);
}

void AJXCityThrowPreview::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    using namespace JXCarThrow;
    const double Dt = DeltaSeconds * PlayRate;
    Clock += Dt;
    constexpr double Period = Release + FlightSeconds + .85;
    const int32 Index = FMath::FloorToInt(Clock / Period);
    const double Age = FMath::Fmod(Clock, Period);
    const bool bHeavy = bHeavyFirst != (bAlternateHeavy && Index % 2 != 0);
    if (Cycle != Index)
    {
        Cycle = Index;
        if (Smoke) Smoke->DeactivateImmediate();
        for (const auto& Fire : Flames)
            if (Fire.IsValid()) Fire->DeactivateImmediate();
        if (Staff) Staff->DeactivateImmediate();
        UE_LOG(LogTemp, Display, TEXT("JX_THROW preview cycle=%d heavy=%d smoke=%s staff=%s"), Cycle, bHeavy,
            *GetNameSafe(Smoke.Get()), *GetNameSafe(Staff.Get()));
    }
    const FTransform Mage = Body->GetComponentTransform();
    FTransform From = Hover;
    if (bAlternateSides && Index % 2)
    {
        FVector Other = Mage.InverseTransformPosition(From.GetLocation());
        Other.Y *= -1.;
        From.SetLocation(Mage.TransformPosition(Other));
    }
    const bool bLeft = Mage.InverseTransformPosition(From.GetLocation()).Y < 0.;
    const double P = Phase(Timing, Age);
    const FVector Aim = Target->GetActorLocation();
    const FTransform Start = Prepare(From, Aim, Age < Release ? P : 4., bLeft);
    const double A = FMath::Clamp((Age - Release) / FlightSeconds, 0., 1.);
    Place(*Car, Flight(Start, Aim, A, FlightSeconds, (bLeft ? -2.2 : 2.2)*SpinScale));
    Car->SetVisibility(A < 1.);
    if (bRefracting != (A < 1.))
    {
        bRefracting = A < 1.;
        SetSharpRefraction(*this, bRefracting);
    }
    FVector Eye = Aim;
    FRotator Look;
    if (auto* PC = GetWorld()->GetFirstPlayerController()) PC->GetPlayerViewPoint(Eye, Look);
    Wrap(*Car, Smoke, Flames, bHeavy && Age >= Release ? Staff.Get() : nullptr, Age, Eye, A < 1.);
    if (auto* Anim = Cast<UJXCityMageAnimInstance>(Body->GetAnimInstance()))
    {
        const FJXCityMagePoseSample Base{Idle.Get(), FMath::Fmod(Clock / 1.25, 1.) * Idle->GetPlayLength()};
        Anim->SetPoseFrame(MakeArrayView(&Base, 1), Dt);
        for (bool bArm : {false, true})
            Anim->SetThrowPose({Mage.InverseTransformPosition(Start.GetLocation()), Mage.InverseTransformPosition(Aim),
                P, (bArm == bLeft && P < 5.) ? 1.f : 0.f, bArm});
    }
}
