#include "JXPulsePlayerStart.h"

#include "Components/SceneComponent.h"
#if WITH_EDITORONLY_DATA
#include "Components/ArrowComponent.h"
#include "Components/CapsuleComponent.h"
#endif

AJXPulsePlayerStart::AJXPulsePlayerStart()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("SpawnOrigin")));
    SetHidden(true);
    SetActorEnableCollision(false);
    SetCanBeDamaged(false);
#if WITH_EDITORONLY_DATA
    StandingPreview=CreateEditorOnlyDefaultSubobject<UCapsuleComponent>(TEXT("StandingPreview"));
    if (StandingPreview)
    {
        StandingPreview->SetupAttachment(RootComponent);
        StandingPreview->SetAbsolute(false,true,true);
        StandingPreview->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        StandingPreview->SetGenerateOverlapEvents(false);
        StandingPreview->SetCanEverAffectNavigation(false);
        StandingPreview->ShapeColor=FColor(52,222,224);
        StandingPreview->SetLineThickness(2.f);
        StandingPreview->SetHiddenInGame(true);
    }
    if (UArrowComponent* Arrow=CreateEditorOnlyDefaultSubobject<UArrowComponent>(TEXT("Facing")))
    {
        Arrow->SetupAttachment(RootComponent);
        Arrow->SetArrowFColor(FColor(255,177,46));
        Arrow->SetArrowSize(1.5f);
        Arrow->SetArrowLength(110.f);
        Arrow->SetHiddenInGame(true);
    }
#endif
}

FTransform AJXPulsePlayerStart::GetAuthoredFloor() const
{
    const FVector Feet=RootComponent->GetRelativeLocation()-FVector::UpVector*HeightAboveFloor;
    return FTransform(FRotator(0.,RootComponent->GetRelativeRotation().Yaw,0.),Feet);
}

#if WITH_EDITOR
void AJXPulsePlayerStart::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    if (StandingPreview)
    {
        constexpr double HalfHeight=88.;
        StandingPreview->SetCapsuleSize(34.f,HalfHeight);
        StandingPreview->SetRelativeLocation(Transform.InverseTransformVector(FVector::UpVector*(HalfHeight-HeightAboveFloor)));
    }
}
#endif
