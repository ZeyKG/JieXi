#include "JXRepairNode.h"
#include "JXStabilityCore.h"
#include "JXWorldProgressSubsystem.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"

AJXRepairNode::AJXRepairNode()
{
    PrimaryActorTick.bCanEverTick = false;
    Visual = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Visual"));
    SetRootComponent(Visual);
    Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
    if (Cylinder.Succeeded()) Visual->SetStaticMesh(Cylinder.Object);
    StatusText = CreateDefaultSubobject<UTextRenderComponent>(TEXT("StatusText"));
    StatusText->SetupAttachment(Visual);
    StatusText->SetRelativeLocation(FVector(0.f, 0.f, 100.f));
    StatusText->SetHorizontalAlignment(EHTA_Center);
    StatusText->SetWorldSize(28.f);
}

void AJXRepairNode::BeginPlay()
{
    Super::BeginPlay();
    UGameInstance* GI = GetGameInstance();
    UJXWorldProgressSubsystem* Progress = GI ? GI->GetSubsystem<UJXWorldProgressSubsystem>() : nullptr;
    bRepaired = Progress && Progress->IsRepaired(Area);
    StatusText->SetText(FText::FromString(bRepaired ? TEXT("REPAIRED") : TEXT("REPAIR NODE")));
}

bool AJXRepairNode::TryInject(AJXStabilityCore* Core)
{
    if (bRepaired || !IsValid(Core) || Core->State != EJXCoreState::Stable || Core->TargetNode != this ||
        FVector::DistSquared(Core->GetActorLocation(), GetActorLocation()) > FMath::Square(FMath::Max(0.f, InjectionRadius))) return false;
    UGameInstance* GI = GetGameInstance();
    UJXWorldProgressSubsystem* Progress = GI ? GI->GetSubsystem<UJXWorldProgressSubsystem>() : nullptr;
    if (!Progress || !Progress->MarkRepaired(Area)) return false;
    bRepaired = true;
    Core->MarkInjected();
    StatusText->SetText(FText::FromString(TEXT("REPAIRED")));
    OnRepairCompleted.Broadcast();
    return true;
}

void AJXRepairNode::ResetForRetry()
{
    if (UGameInstance* GI = GetGameInstance())
        if (UJXWorldProgressSubsystem* Progress = GI->GetSubsystem<UJXWorldProgressSubsystem>()) Progress->ClearRepair(Area);
    const bool bWasRepaired = bRepaired;
    bRepaired = false;
    StatusText->SetText(FText::FromString(TEXT("REPAIR NODE")));
    if (bWasRepaired) OnRepairReset.Broadcast();
}
