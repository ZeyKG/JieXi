#include "JXPortal.h"
#include "JXDesktopCharacter.h"
#include "JXRealityWorldManager.h"
#include "JXPortalPreview.h"
#include "JXRhythmStage.h"
#include "JXWallConcert.h"
#include "JXTravelSubsystem.h"
#include "EngineUtils.h"
#include "Engine/GameInstance.h"
#include "GameFramework/PlayerController.h"
#include "Components/BoxComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "UObject/ConstructorHelpers.h"

AJXPortal::AJXPortal()
{
    PrimaryActorTick.bCanEverTick = true;
    PortalPreview = CreateDefaultSubobject<UJXPortalPreviewComponent>(TEXT("PortalPreview"));
    Trigger = CreateDefaultSubobject<UBoxComponent>(TEXT("Trigger"));
    SetRootComponent(Trigger);
    Trigger->SetBoxExtent(FVector(55.f, 100.f, 120.f));
    Trigger->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Trigger->SetCollisionResponseToAllChannels(ECR_Ignore);
    Trigger->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
    Trigger->SetGenerateOverlapEvents(true);
    DoorVisual = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("DoorVisual"));
    DoorVisual->SetupAttachment(Trigger);
    DoorVisual->SetRelativeScale3D(FVector(.12f, 1.8f, 2.4f));
    DoorVisual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    FrameLeft = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("FrameLeft"));
    FrameRight = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("FrameRight"));
    FrameTop = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("FrameTop"));
    FrameLeft->SetupAttachment(Trigger); FrameRight->SetupAttachment(Trigger); FrameTop->SetupAttachment(Trigger);
    FrameLeft->SetRelativeLocation(FVector(0.f, -100.f, 0.f));
    FrameRight->SetRelativeLocation(FVector(0.f, 100.f, 0.f));
    FrameTop->SetRelativeLocation(FVector(0.f, 0.f, 120.f));
    FrameLeft->SetRelativeScale3D(FVector(.15f,.15f,2.4f));
    FrameRight->SetRelativeScale3D(FVector(.15f,.15f,2.4f));
    FrameTop->SetRelativeScale3D(FVector(.15f,2.15f,.15f));
    FrameLeft->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    FrameRight->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    FrameTop->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Light = CreateDefaultSubobject<UPointLightComponent>(TEXT("PortalLight"));
    Light->SetupAttachment(Trigger);
    Light->SetIntensity(12000.f);
    Light->SetAttenuationRadius(600.f);
    Label = CreateDefaultSubobject<UTextRenderComponent>(TEXT("Label"));
    Label->SetupAttachment(Trigger);
    Label->SetRelativeLocation(FVector(-18.f, 0.f, 130.f));
    Label->SetRelativeRotation(FRotator(0.f, 180.f, 0.f));
    Label->SetHorizontalAlignment(EHTA_Center);
    Label->SetWorldSize(24.f);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (Cube.Succeeded())
    {
        PortalMesh = Cube.Object;
        FrameLeft->SetStaticMesh(Cube.Object); FrameRight->SetStaticMesh(Cube.Object); FrameTop->SetStaticMesh(Cube.Object);
    }
}

void AJXPortal::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    RefreshVisuals();
}

void AJXPortal::RefreshVisuals()
{
    DoorVisual->SetStaticMesh(PortalMesh);
    if (PortalMaterial) DoorVisual->SetMaterial(0, PortalMaterial);
    DoorVisual->SetVisibility(!bRealityOverlayPortal || bShowOverlaySurface);
    for (UStaticMeshComponent* Frame : {FrameLeft.Get(), FrameRight.Get(), FrameTop.Get()})
    {
        Frame->SetVisibility(bShowDefaultFrame && (bRealityOverlayPortal || bRequirePlaneCrossingForTravel));
        if (PortalMaterial) Frame->SetMaterial(0, PortalMaterial);
    }
    Light->SetLightColor(PortalColor);
    Label->SetText(PortalLabel);
    Label->SetTextRenderColor(PortalColor.ToFColor(true));
}

void AJXPortal::BeginPlay()
{
    RefreshVisuals();
    const bool bMusicGate = AJXRhythmStage::IsRhythmWorld(GetWorld()) || GetWorld()->GetAuthGameMode<AJXWallMode>();
    if (bMusicGate)
    {
        Trigger->SetGenerateOverlapEvents(false);
        Trigger->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
    Super::BeginPlay();
    if (bMusicGate)
    {
        SetActorTickEnabled(false);
        return;
    }
    // Streaming can end and restart an actor without recreating its components.
    // Avoid binding the same overlap handler twice when a level is shown again.
    Trigger->OnComponentBeginOverlap.AddUniqueDynamic(this, &AJXPortal::OnEnter);
    Trigger->OnComponentEndOverlap.AddUniqueDynamic(this, &AJXPortal::OnExit);
    bTravelRequested = false;
    CrossingPlayer.Reset();
    PreviousSide = 0;
    SetActorTickEnabled(bRealityOverlayPortal || bRequirePlaneCrossingForTravel);
}

int32 AJXPortal::GetSide(const AJXDesktopCharacter* Player) const
{
    if (!Player) return 0;
    const float SignedDistance = FVector::DotProduct(Player->GetActorLocation() - Trigger->GetComponentLocation(), Trigger->GetForwardVector());
    return SignedDistance > CrossingThreshold ? 1 : (SignedDistance < -CrossingThreshold ? -1 : 0);
}

void AJXPortal::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    AJXDesktopCharacter* Player = CrossingPlayer.Get();
    if ((!bRealityOverlayPortal && !bRequirePlaneCrossingForTravel) || !Player || bTravelRequested) return;
    const int32 CurrentSide = GetSide(Player);
    if (!CurrentSide) return;
    if (PreviousSide && CurrentSide != PreviousSide)
    {
        if (bRealityOverlayPortal)
        {
            AJXRealityWorldManager* Manager = RealityManager;
            if (!Manager)
                if (TActorIterator<AJXRealityWorldManager> It{GetWorld()}; It) Manager = *It;
            if (Manager) Manager->CrossPortal(OverlayTheme);
            else UE_LOG(LogTemp, Warning, TEXT("JX overlay portal has no reality world manager: %s"), *GetName());
        }
        else RequestMapTravel(Player);
    }
    PreviousSide = CurrentSide;
}

void AJXPortal::OnEnter(UPrimitiveComponent*, AActor* Other, UPrimitiveComponent*, int32, bool, const FHitResult&)
{
    if (AJXRhythmStage::IsRhythmWorld(GetWorld()) || GetWorld()->GetAuthGameMode<AJXWallMode>()) return;
    AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(Other);
    if (!Player || bTravelRequested || (bRequirePlaneCrossingForTravel && Player->bSuppressPortalUntilClear)) return;
    if (bRealityOverlayPortal || bRequirePlaneCrossingForTravel)
    {
        CrossingPlayer = Player;
        PreviousSide = GetSide(Player);
        return;
    }
    if (DestinationMap.IsNull())
    {
        // Backward compatibility for the original single-map prototype.
        Player->TeleportTo(Destination, Player->GetActorRotation(), false, true);
        return;
    }
    RequestMapTravel(Player);

}

void AJXPortal::RequestMapTravel(AJXDesktopCharacter* Player)
{
    if (!IsValid(Player) || DestinationMap.IsNull() || bTravelRequested) return;
    UGameInstance* GameInstance = GetGameInstance();
    UJXTravelSubsystem* Travel = GameInstance ? GameInstance->GetSubsystem<UJXTravelSubsystem>() : nullptr;
    if (Travel) bTravelRequested = Travel->TravelTo(Cast<APlayerController>(Player->GetController()), DestinationMap, bPreservePositionOnTravel);
}

void AJXPortal::OnExit(UPrimitiveComponent*, AActor* Other, UPrimitiveComponent*, int32)
{
    if (CrossingPlayer.Get() == Other)
    {
        CrossingPlayer.Reset();
        PreviousSide = 0;
    }
}
