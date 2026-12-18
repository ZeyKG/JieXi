#include "JXRhythmLayout.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#if WITH_EDITOR
#include "Materials/MaterialInstanceDynamic.h"
#endif
#include "Sound/SoundBase.h"
#include "UObject/ConstructorHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(JXRhythmLayout)

namespace
{
    constexpr double SelectionDoorRadius = 280.;
    constexpr double BattleDoorRadius = 140.;
    constexpr double AuthoringEyeHeight = 160.;
    constexpr double BattleDoorCenterAboveFloor = 112.;

    FTransform DoorTransform(double Angle, double Radius, double RelativeHeight = -38.,
        const FVector& Scale = FVector(.72))
    {
        const FVector Direction = FVector::ForwardVector.RotateAngleAxis(Angle, FVector::UpVector);
        return FTransform((-Direction).Rotation(), Direction * Radius + FVector(0., 0., RelativeHeight), Scale);
    }
}

AJXRhythmLayout::AJXRhythmLayout()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("PlayerEyeReference")));
    BattleEyeReference = CreateDefaultSubobject<USceneComponent>(TEXT("BattleEyeReference"));
    BattleEyeReference->SetupAttachment(GetRootComponent());
    BattleEyeReference->SetRelativeLocation(FVector(0., 0., BattleDoorReferenceHeightCm - AuthoringEyeHeight));

    GroveSelectionDoor = CreateDefaultSubobject<USceneComponent>(TEXT("GroveSelectionDoor"));
    CitySelectionDoor = CreateDefaultSubobject<USceneComponent>(TEXT("CitySelectionDoor"));
    AstralSelectionDoor = CreateDefaultSubobject<USceneComponent>(TEXT("AstralSelectionDoor"));
    LeftBattleDoor = CreateDefaultSubobject<USceneComponent>(TEXT("LeftBattleDoor"));
    RightBattleDoor = CreateDefaultSubobject<USceneComponent>(TEXT("RightBattleDoor"));
    CenterBattleDoor = CreateDefaultSubobject<USceneComponent>(TEXT("CenterBattleDoor"));

    const TArray<USceneComponent*> Anchors = {
        GroveSelectionDoor, CitySelectionDoor, AstralSelectionDoor, LeftBattleDoor, RightBattleDoor, CenterBattleDoor
    };
    const double Angles[] = {-29., 0., 29., -36., 36., 0.};
    for (int32 Index = 0; Index < Anchors.Num(); ++Index)
    {
        Anchors[Index]->SetupAttachment(Index < 3 ? GetRootComponent() : BattleEyeReference.Get());
        // Retain the serialized component defaults so pre-cardinal maps load their authored offsets.
        Anchors[Index]->SetRelativeTransform(DoorTransform(Angles[Index], SelectionDoorRadius));
    }

    Grove.Destination = TSoftObjectPtr<UWorld>(FSoftObjectPath(
        TEXT("/Game/BetweenWorlds/Maps/L_JX_OutdoorGrove.L_JX_OutdoorGrove")));
    Grove.DisplayName = NSLOCTEXT("JXRhythm", "GroveName", "PULSE GROVE");
    Grove.PortalColor = FLinearColor(1.f, .56f, .11f);

    City.Destination = TSoftObjectPtr<UWorld>(FSoftObjectPath(
        TEXT("/Game/BetweenWorlds/Maps/L_JX_OutdoorCity.L_JX_OutdoorCity")));
    City.DisplayName = NSLOCTEXT("JXRhythm", "CityName", "INVERTED CITY");
    City.PortalColor = FLinearColor(1.f, .17f, .12f);

    Astral.Destination = TSoftObjectPtr<UWorld>(FSoftObjectPath(
        TEXT("/Game/BetweenWorlds/Maps/L_JX_OutdoorAstral.L_JX_OutdoorAstral")));
    Astral.DisplayName = NSLOCTEXT("JXRhythm", "AstralName", "ASTRAL GALLERY");
    Astral.PortalColor = FLinearColor(.24f, .63f, 1.f);

#if WITH_EDITORONLY_DATA
    if (!GIsEditor) return;

    static ConstructorHelpers::FObjectFinder<UStaticMesh> Plane(TEXT("/Engine/BasicShapes/Plane"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Aperture(
        TEXT("/Game/BetweenWorlds/PortalPreviews/M_JX_XRPortalAperture"));
    GuidePlane = Plane.Object;
    GuideAperture = Aperture.Object;
    for (int32 Index = 0; Index < Anchors.Num(); ++Index)
    {
        const FString Prefix = Anchors[Index]->GetName();
        UStaticMeshComponent* Guide = CreateEditorOnlyDefaultSubobject<UStaticMeshComponent>(
            FName(*(Prefix + TEXT("Guide"))));
        Guide->SetupAttachment(Anchors[Index]);
        Guide->SetStaticMesh(GuidePlane);
        Guide->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Guide->SetCastShadow(false);
        Guide->SetHiddenInGame(true);
        DoorGuides.Add(Guide);

        UTextRenderComponent* Label = CreateEditorOnlyDefaultSubobject<UTextRenderComponent>(
            FName(*(Prefix + TEXT("Label"))));
        Label->SetupAttachment(Anchors[Index]);
        Label->SetHorizontalAlignment(EHTA_Center);
        Label->SetHiddenInGame(true);
        DoorLabels.Add(Label);
    }
#endif
}

void AJXRhythmLayout::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    MigrateBattleDoorAnchors();
#if WITH_EDITOR
    RefreshEditorGuides();
#endif
}

void AJXRhythmLayout::PostRegisterAllComponents()
{
    Super::PostRegisterAllComponents();
    MigrateBattleDoorAnchors();
#if WITH_EDITOR
    RefreshEditorGuides();
#endif
}

FTransform AJXRhythmLayout::GetDefaultDoorTransform(int32 Slot, bool bBattle)
{
    const double SelectionAngles[] = {-29., 0., 29.};
    const double BattleAngles[] = {-90., 0., 90.};
    if (Slot < 0 || Slot >= UE_ARRAY_COUNT(SelectionAngles)) return FTransform::Identity;
    // The authored aperture is pitched by 90 degrees, so its local X scale sets the opening height.
    return bBattle ? DoorTransform(BattleAngles[Slot], BattleDoorRadius,
                        BattleDoorCenterAboveFloor - BattleDoorReferenceHeightCm, FVector(.94, .82, .94))
                   : DoorTransform(SelectionAngles[Slot], SelectionDoorRadius);
}

void AJXRhythmLayout::MigrateBattleDoorAnchors()
{
    if (bFloorAlignedBattleAnchors || IsTemplate()) return;

    const auto MoveAnchor = [this](USceneComponent* Anchor, int32 Slot, double PreviousAngle, double InitialAngle,
        double CardinalAngle)
    {
        if (!Anchor) return;

        if (Anchor->GetAttachParent() != BattleEyeReference)
        {
            Anchor->AttachToComponent(BattleEyeReference, FAttachmentTransformRules::KeepRelativeTransform);
        }
        const FTransform Saved = Anchor->GetRelativeTransform();
        FTransform Previous = DoorTransform(PreviousAngle, SelectionDoorRadius);
        if (bCardinalBattleAnchors)
        {
            Previous = DoorTransform(CardinalAngle, BattleDoorRadius);
        }
        else if (!Saved.GetLocation().Equals(Previous.GetLocation(), .01))
        {
            // Early MusicStage was saved when battles shared the selection-side guides.
            Previous = DoorTransform(InitialAngle, SelectionDoorRadius);
        }
        const FTransform Default = GetDefaultDoorTransform(Slot, true);
        const FQuat RotateOffset = Default.GetRotation() * Previous.GetRotation().Inverse();
        const FVector Offset = RotateOffset.RotateVector(Saved.GetLocation() - Previous.GetLocation());
        const FVector Scale = Default.GetScale3D() * (Saved.GetScale3D() / Previous.GetScale3D());
        Anchor->SetRelativeTransform(FTransform(
            RotateOffset * Saved.GetRotation(), Default.GetLocation() + Offset, Scale));
    };

    MoveAnchor(LeftBattleDoor, 0, -36., -29., -90.);
    MoveAnchor(CenterBattleDoor, 1, 0., 0., 0.);
    MoveAnchor(RightBattleDoor, 2, 36., 29., 90.);
    bCardinalBattleAnchors = true;
    bFloorAlignedBattleAnchors = true;
}

#if WITH_EDITOR
void AJXRhythmLayout::RefreshEditorGuides()
{
    if (IsRunningCookCommandlet() || !GetWorld() || GetWorld()->IsGameWorld() || !GuidePlane || !GuideAperture) return;

    for (int32 Index = 0; Index < DoorGuides.Num(); ++Index)
    {
        UStaticMeshComponent* Guide = DoorGuides[Index];
        UTextRenderComponent* Label = DoorLabels[Index];
        const FJXRhythmWorldSlot* Slot = GetWorldSlot(Index);
        const bool bVisible = bPreviewBattleDoors == (Slot == nullptr);
        // Match the 240 x 180 cm authored aperture before applying the anchor's scale.
        Guide->SetStaticMesh(GuidePlane);
        Guide->SetRelativeTransform(FTransform(FRotator(90., 0., 0.), FVector::ZeroVector, FVector(2.4, 1.8, 1.)));
        UMaterialInstanceDynamic* Rim = Cast<UMaterialInstanceDynamic>(Guide->GetMaterial(0));
        if (!Rim)
        {
            Rim = UMaterialInstanceDynamic::Create(GuideAperture, Guide);
            Rim->SetFlags(RF_Transient);
            Guide->SetMaterial(0, Rim);
        }
        Rim->SetScalarParameterValue(TEXT("FillAperture"), 0.f);
        const FLinearColor Tint = Slot ? Slot->PortalColor : FLinearColor(.68f, .79f, .93f);
        Rim->SetVectorParameterValue(TEXT("PortalRim"), FMath::Lerp(Tint, FLinearColor::White, .25f) * 1.7f);
        Guide->SetVisibility(bVisible);
        Label->SetRelativeLocation(FVector(12., 0., 142.));
        Label->SetWorldSize(14.f);
        Label->SetVisibility(bVisible);
        const FText BattleNames[] = {
            NSLOCTEXT("JXRhythm", "LeftBattleDoorGuide", "BATTLE LEFT"),
            NSLOCTEXT("JXRhythm", "RightBattleDoorGuide", "BATTLE RIGHT"),
            NSLOCTEXT("JXRhythm", "CenterBattleDoorGuide", "BATTLE CENTER")
        };
        Label->SetText(Slot ? Slot->DisplayName : BattleNames[Index - 3]);
        Label->SetTextRenderColor(FColor(244, 247, 255));
    }
}
#endif

FTransform AJXRhythmLayout::GetSelectionDoorTransform(int32 Index) const
{
    switch (Index)
    {
    case 0: return GroveSelectionDoor->GetRelativeTransform();
    case 1: return CitySelectionDoor->GetRelativeTransform();
    case 2: return AstralSelectionDoor->GetRelativeTransform();
    default: return FTransform::Identity;
    }
}

FTransform AJXRhythmLayout::GetBattleDoorTransform(int32 Side) const
{
    switch (Side)
    {
    case 0: return LeftBattleDoor->GetRelativeTransform();
    case 1: return CenterBattleDoor ? CenterBattleDoor->GetRelativeTransform() : GetDefaultDoorTransform(1, true);
    default: return RightBattleDoor->GetRelativeTransform();
    }
}

const FJXRhythmWorldSlot* AJXRhythmLayout::GetWorldSlot(int32 Index) const
{
    switch (Index)
    {
    case 0: return &Grove;
    case 1: return &City;
    case 2: return &Astral;
    default: return nullptr;
    }
}
