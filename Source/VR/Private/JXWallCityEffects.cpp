#include "JXWallConcert.h"
#include "JXWallBossShape.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "JXFractureRoom.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Math/RotationMatrix.h"

namespace
{
constexpr int32 GhostSlotCount = 12;
constexpr int32 AccentSlotCount = 4;
constexpr uint8 RegularBossCore = 1;
constexpr uint8 HeavyBossCore = 2;

UStaticMeshComponent* CreateCombatVisual(AJXWallConcert& Owner, USceneComponent& Parent, UStaticMesh* Mesh)
{
    auto* Visual = NewObject<UStaticMeshComponent>(&Owner, NAME_None, RF_Transient);
    Visual->SetMobility(EComponentMobility::Movable);
    Visual->SetupAttachment(&Parent);
    Visual->SetStaticMesh(Mesh);
    Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Visual->SetGenerateOverlapEvents(false);
    Visual->SetCanEverAffectNavigation(false);
    Visual->SetCastShadow(false);
    Visual->SetReceivesDecals(false);
    Visual->SetAffectDistanceFieldLighting(false);
    Visual->SetRenderCustomDepth(false);
    Visual->SetVisibility(false);
    Owner.AddInstanceComponent(Visual);
    Visual->RegisterComponent();
    return Visual;
}

void SetBossMeshRendered(UStaticMeshComponent& Mesh, bool bRendered)
{
    // The existing shot sweep uses IsVisible() and the original component's geometry.
    Mesh.SetRenderInMainPass(bRendered);
    Mesh.SetRenderInDepthPass(bRendered);
}

struct FCityEffectPalette
{
    FLinearColor Left;
    FLinearColor Right;
    FLinearColor Echo;
};

template<typename TStage>
FCityEffectPalette CityEffectPalette(TStage Stage)
{
    switch (Stage)
    {
    case TStage::Fire:
        return {{.88f, .38f, .14f}, {.98f, .68f, .29f}, {.76f, .39f, .32f}};
    case TStage::Wind:
        return {{.22f, .78f, .72f}, {.55f, .82f, .96f}, {.40f, .63f, .80f}};
    case TStage::Thunder:
        return {{.42f, .59f, .97f}, {.92f, .53f, .66f}, {.63f, .54f, .83f}};
    default:
        return {{.34f, .72f, .86f}, {.93f, .68f, .39f}, {.54f, .65f, .77f}};
    }
}
}

void AJXWallConcert::UpdateFixedBossPresentation(const FBreachVolley* Charge, const FVector& FaceNormal,
    const FVector& PlateUp, double Lift)
{
    using namespace JXWallBossShape;
    if ((!IsCityPrototype() && !IsPulseGroveStage()) || !Charge || !Notes.IsValidIndex(Charge->Cue) || !Boss || Boss->IsHidden() || !Room || !ChargeCore || !BreachShield)
    {
        ResetFixedBossPresentation();
        return;
    }

    const bool bHeavy = IsHeavyCoreCharge(*Charge);
    const bool bCoreOpen = ChargeCore->IsVisible();
    if (!bHeavy && !bCoreOpen)
    {
        ResetFixedBossPresentation();
        return;
    }

    const uint8 Mode = bHeavy ? HeavyBossCore : RegularBossCore;
    if (!FixedBossCoreVisual.IsValid())
    {
        UMaterialInterface* Glow = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Game/HissOpticalFlow/Mesh/M_Emissive.M_Emissive"));
        if (!Glow) Glow = ChargeCore->GetMaterial(0);
        UStaticMeshComponent* CoreVisual = CreateCombatVisual(*this, *Room, ChargeCore->GetStaticMesh());
        FixedBossCoreVisual = CoreVisual;
        if (Glow) FixedBossCoreTint = CoreVisual->CreateDynamicMaterialInstance(0, Glow);
        for (int32 WingIndex = 0; WingIndex < 2; ++WingIndex)
        {
            UStaticMeshComponent* Wing = CreateCombatVisual(*this, *Room, BreachShield->GetStaticMesh());
            FixedBossShieldWings[WingIndex] = Wing;
            if (UMaterialInterface* ShieldMaterial = GetDefault<AJXWallConcert>()->BreachShield->GetMaterial(0))
                FixedBossWingTint[WingIndex] = Wing->CreateDynamicMaterialInstance(0, ShieldMaterial);
        }
    }

    UStaticMeshComponent* CoreVisual = FixedBossCoreVisual.Get();
    if (Mode != FixedBossPresentationMode)
    {
        CoreVisual->SetStaticMesh(bHeavy ? BreachShield->GetStaticMesh() : ChargeCore->GetStaticMesh());
        SetBossMeshRendered(*ChargeCore, false);
        SetBossMeshRendered(*BreachShield, !bHeavy && !CityMageWard.IsValid());
        FixedBossPresentationMode = Mode;
    }
    if (FixedBossPresentationCue != Charge->Cue)
    {
        FixedBossPresentationCue = Charge->Cue;
        UE_LOG(LogTemp, Display, TEXT("JX_FIXED bossVisual song=%d run=%u cue=%s type=%s phase=%s time=%.6f"),
            Song, PlaybackRun, *Notes[Charge->Cue].Id.ToString(), bHeavy ? TEXT("heavy") : TEXT("regular"),
            bCoreOpen ? TEXT("open") : TEXT("windup"), Playhead);
    }
    else if (bHeavy && bCoreOpen && !CoreVisual->IsVisible())
    {
        UE_LOG(LogTemp, Display, TEXT("JX_FIXED bossVisual song=%d run=%u cue=%s type=heavy phase=open time=%.6f"),
            Song, PlaybackRun, *Notes[Charge->Cue].Id.ToString(), Playhead);
    }

    const FQuat Align = FRotationMatrix::MakeFromXZ(FaceNormal, PlateUp).ToQuat();
    const FVector PlayerRight = Align.GetAxisY();
    const FVector CorePoint = ChargeCore->GetComponentLocation();
    if (bCoreOpen)
    {
        // A square turned in the player's view forms a distinct diamond silhouette.
        const FQuat CoreRotation = bHeavy ? FQuat(FaceNormal, UE_DOUBLE_PI / 4.) * Align : Align;
        const FVector CoreScale = bHeavy ? HeavyCoreMeshScale : ChargeCore->GetComponentScale();
        CoreVisual->SetWorldTransform(FTransform(CoreRotation, CorePoint - FaceNormal * (bHeavy ? HeavyCoreInsetCm : 0.), CoreScale));
    }
    CoreVisual->SetVisibility(bHeavy && bCoreOpen);
    if (UMaterialInstanceDynamic* Glow = FixedBossCoreTint.Get())
    {
        const double ContactAge = Playhead - Charge->CityCoreFirstHit;
        const float Flash = bHeavy && Charge->CityCoreHands && ContactAge >= 0.
            ? float(1. - FMath::Clamp(ContactAge / .13, 0., 1.)) : 0.f;
        const FLinearColor Gold(1.f, .54f, .12f);
        const FLinearColor White(.95f, .98f, 1.f);
        Glow->SetVectorParameterValue(TEXT("Colour"), bHeavy ? FMath::Lerp(Gold, White, Flash * .5f) : White);
        Glow->SetScalarParameterValue(TEXT("Power"), bHeavy ? 1.95f + Flash * .6f : 1.5f);
    }

    const FVector ShieldPoint = BreachShield->GetComponentLocation();
    const double Windup = FMath::SmoothStep(0., .38, Playhead - Charge->Warning);
    const double Spread = FMath::Max(.26 * Windup, Lift);
    for (int32 WingIndex = 0; WingIndex < 2; ++WingIndex)
    {
        UStaticMeshComponent* Wing = FixedBossShieldWings[WingIndex].Get();
        if (!Wing) continue;
        const bool bShowWing = bHeavy && !IsPulseGroveStage() && !GetAstralBoss() && !(IsCityPrototype() && CityMageStaffSystem);
        if (bShowWing)
        {
            const double Side = WingIndex == 0 ? -1. : 1.;
            const FQuat Flare(FaceNormal, Side * FMath::DegreesToRadians(24. * Spread));
            const FVector Point = ShieldPoint + PlayerRight * (Side * (WingRestCm + WingTravelCm * Spread));
            Wing->SetWorldTransform(FTransform(Flare * Align, Point, WingMeshScale));
            if (UMaterialInstanceDynamic* Tint = FixedBossWingTint[WingIndex].Get())
            {
                Tint->SetVectorParameterValue(TEXT("ShieldGray"), FLinearColor(.70f, .45f, .24f));
                Tint->SetScalarParameterValue(TEXT("ShieldOpacity"), .49f);
            }
        }
        Wing->SetVisibility(bShowWing);
    }
}

void AJXWallConcert::ResetFixedBossPresentation()
{
    if (!FixedBossPresentationMode) return;
    if (UStaticMeshComponent* CoreVisual = FixedBossCoreVisual.Get()) CoreVisual->SetVisibility(false);
    for (const TWeakObjectPtr<UStaticMeshComponent>& Wing : FixedBossShieldWings)
        if (Wing.IsValid()) Wing->SetVisibility(false);
    if (ChargeCore) SetBossMeshRendered(*ChargeCore, false);
    if (BreachShield) SetBossMeshRendered(*BreachShield, !CityMageWard.IsValid());
    FixedBossPresentationMode = 0;
    FixedBossPresentationCue = INDEX_NONE;
}

void AJXWallConcert::PrepareCityEffects()
{
    if (!IsCityPrototype() || !CityEffectSlots.IsEmpty() || !Room || !InBall || !InBall->GetStaticMesh()) return;

    UMaterialInterface* Ghost = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/BetweenWorlds/Materials/M_JX_CityBreachGrayShield.M_JX_CityBreachGrayShield"));
    const bool bTranslucentGhost = Ghost && Ghost->GetBlendMode() == BLEND_Translucent;
    if (!bTranslucentGhost) Ghost = InBall->GetMaterial(0);

    // Hiss Optical Flow's system writes shared scene render targets. Its standalone demo
    // emissive surface is safe on small meshes and does not install a post-process pass.
    UMaterialInterface* Hiss = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/HissOpticalFlow/Mesh/M_Emissive.M_Emissive"));
    CityEffectSlots.Reserve(GhostSlotCount + AccentSlotCount);
    for (int32 SlotIndex = 0; SlotIndex < GhostSlotCount + AccentSlotCount; ++SlotIndex)
    {
        FCityEffectSlot& Slot = CityEffectSlots.AddDefaulted_GetRef();
        Slot.bAccent = SlotIndex >= GhostSlotCount;
        Slot.bHissSurface = Slot.bAccent && Hiss != nullptr;
        UStaticMeshComponent* Visual = CreateCombatVisual(*this, *Room, InBall->GetStaticMesh());
        Slot.Mesh = Visual;
        if (UMaterialInterface* Base = Slot.bHissSurface ? Hiss : Ghost)
        {
            // The component holds the instance alive. Each slot owns independent fade parameters.
            Slot.Material = Visual->CreateDynamicMaterialInstance(0, Base);
        }
    }
    UE_LOG(LogTemp, Display, TEXT("JX_CITY_VFX prepared slots=%d translucent=%d hissSurface=%d"),
        CityEffectSlots.Num(), bTranslucentGhost, Hiss != nullptr);
}

void AJXWallConcert::EmitCityEffect(const FVector& EffectOrigin, const FVector& Axis, const FVector& Travel,
    const FVector& Scale, double Duration, const FLinearColor& Tint, float Strength, bool bAccent)
{
    FCityEffectSlot* Chosen = nullptr;
    for (FCityEffectSlot& Slot : CityEffectSlots)
    {
        if (Slot.bAccent != bAccent || !Slot.Mesh.IsValid()) continue;
        if (!Chosen || Slot.Start < Chosen->Start) Chosen = &Slot;
        if (Slot.Start < 0. || Playhead - Slot.Start >= Slot.Duration)
        {
            Chosen = &Slot;
            break;
        }
    }
    if (!Chosen) return;

    Chosen->Origin = EffectOrigin;
    Chosen->Travel = Travel;
    Chosen->StartScale = Scale;
    Chosen->Rotation = Axis.ToOrientationQuat();
    Chosen->Tint = Tint;
    Chosen->Start = Playhead;
    Chosen->Duration = Duration;
    Chosen->Strength = Strength;
    UStaticMeshComponent* Visual = Chosen->Mesh.Get();
    Visual->SetWorldTransform(FTransform(Chosen->Rotation, EffectOrigin, Scale * .92));
    if (UMaterialInstanceDynamic* Material = Chosen->Material.Get())
    {
        if (Chosen->bHissSurface)
        {
            Material->SetVectorParameterValue(TEXT("Colour"), Tint);
            Material->SetScalarParameterValue(TEXT("Power"), Strength);
        }
        else
        {
            Material->SetVectorParameterValue(TEXT("ShieldGray"), Tint);
            Material->SetScalarParameterValue(TEXT("ShieldOpacity"), Strength);
        }
    }
    Visual->SetVisibility(true);
}

void AJXWallConcert::PlayCityFistEffect(bool bLeft, const FVector& EffectOrigin, const FVector& Direction)
{
    if (!IsCityPrototype() || State != EState::Playing || UsingThunder() || FireGlove) return;
    PrepareCityEffects();
    const auto Stage = CityCosmeticForStage();
    const FCityEffectPalette Colors = CityEffectPalette(Stage);
    const FLinearColor Tint = bLeft ? Colors.Left : Colors.Right;
    const FVector Forward = Direction.GetSafeNormal(UE_SMALL_NUMBER, RoomFrame.GetUnitAxis(EAxis::X));
    const FVector Side = FVector::CrossProduct(FVector::UpVector, Forward)
        .GetSafeNormal(UE_SMALL_NUMBER, RoomFrame.GetUnitAxis(EAxis::Y)) * (bLeft ? -1. : 1.);
    const FVector Up = FVector::CrossProduct(Forward, Side).GetSafeNormal();
    using TStage = decltype(CityCosmeticForStage());
    const double Spread = Stage == TStage::Thunder ? .52 : .25;
    for (int32 Strand = 0; Strand < 3; ++Strand)
    {
        const double Layer = double(Strand);
        const FVector Axis = (Forward + Side * (Spread - .16 * Layer) + Up * (.08 * Layer)).GetSafeNormal();
        const FVector Center = EffectOrigin + Forward * (9. + 3. * Layer) + Side * (2. + 5. * Layer);
        EmitCityEffect(Center, Axis, Forward * (22. + 5. * Layer) + Side * (6. - 2. * Layer),
            FVector(.44 - .06 * Layer, .056 - .010 * Layer, .042 - .007 * Layer), .15 + .026 * Layer,
            Tint, float(.28 - .048 * Layer));
    }
    EmitCityEffect(EffectOrigin + Forward * 18. + Side * 3., Forward, Forward * 29.,
        FVector(.14, .024, .024), .095, Tint, .72f, true);
    UE_LOG(LogTemp, Display, TEXT("JX_CITY_VFX fist run=%u hand=%s time=%.6f stage=%d"),
        PlaybackRun, bLeft ? TEXT("left") : TEXT("right"), Playhead, int32(Stage));
}

void AJXWallConcert::PlayCityDodgeEffect(const FVector& Point, const FVector& Direction)
{
    if (!IsCityPrototype() || State != EState::Playing) return;
    PrepareCityEffects();
    const auto Stage = CityCosmeticForStage();
    const FLinearColor Tint = CityEffectPalette(Stage).Echo;
    const FVector Slide = Direction.GetSafeNormal(UE_SMALL_NUMBER, RoomFrame.GetUnitAxis(EAxis::Y));
    const FVector Up = FVector::UpVector;
    const FVector Echo = Point - Slide * 12.;
    EmitCityEffect(Echo + Up * 4., Up, -Slide * 10. + Up * 1.5,
        FVector(.16, .125, .13), .21, Tint, .29f);
    EmitCityEffect(Echo - Up * 29., Up, -Slide * 9.,
        FVector(.47, .21, .26), .24, Tint, .24f);
    EmitCityEffect(Echo - Up * 17. - Slide * 8., Slide, -Slide * 23.,
        FVector(.44, .052, .072), .20, Tint, .20f);
    EmitCityEffect(Echo - Up * 34. - Slide * 10., Slide, -Slide * 28.,
        FVector(.38, .041, .052), .17, Tint, .16f);
    UE_LOG(LogTemp, Display, TEXT("JX_CITY_VFX dodge run=%u time=%.6f stage=%d"),
        PlaybackRun, Playhead, int32(Stage));
}

void AJXWallConcert::PlayCityInterruptEffect(const FVector& Point, int32 Combo, double Size)
{
    // Fire already bursts at each physical contact. Keep the interruption
    // animation without superimposing a second star at the mage's hands.
    if (!IsCityPrototype() || State != EState::Playing || UsingThunder() || FireGlove) return;
    PrepareCityEffects();
    const auto Stage = CityCosmeticForStage();
    const FCityEffectPalette Colors = CityEffectPalette(Stage);
    const int32 Tier = FMath::Clamp(Combo, 1, 5) - 1;
    const int32 Rays = 4 + Tier;
    const double Reach = 22. + 7. * Tier;
    const FVector Side = RoomFrame.GetUnitAxis(EAxis::Y);
    const FVector Up = FVector::UpVector;
    for (int32 Ray = 0; Ray < Rays; ++Ray)
    {
        const double Angle = (double(Ray) + .20) * UE_DOUBLE_TWO_PI / Rays;
        const FVector Radial = Side * FMath::Cos(Angle) + Up * FMath::Sin(Angle);
        const FLinearColor Tint = Ray % 2 == 0 ? Colors.Right : Colors.Left;
        EmitCityEffect(Point + Radial * (6. * Size), Radial, Radial * (Reach * Size),
            FVector(.24 + .044 * Tier, .047, .047) * Size, .22 + .028 * Tier,
            Tint, .27f + .036f * float(Tier));
        if (Ray % 3 == 0)
        {
            EmitCityEffect(Point + Radial * (11. * Size), Radial, Radial * (Reach * .88 * Size),
                FVector(.094 + .022 * Tier, .026, .026) * Size, .12 + .015 * Tier,
                Tint, .82f + .15f * float(Tier), true);
        }
    }
    UE_LOG(LogTemp, Display, TEXT("JX_CITY_VFX interrupt run=%u time=%.6f combo=%d rays=%d stage=%d"),
        PlaybackRun, Playhead, Combo, Rays, int32(Stage));
}

void AJXWallConcert::TickCityEffects()
{
    if (!IsCityPrototype() || State != EState::Playing) return;
    if (!Notes.IsValidIndex(BreachCoreCue)) ResetFixedBossPresentation();
    for (FCityEffectSlot& Slot : CityEffectSlots)
    {
        UStaticMeshComponent* Visual = Slot.Mesh.Get();
        if (!Visual || Slot.Start < 0.) continue;
        const double Age = FMath::Max(0., Playhead - Slot.Start);
        if (Age >= Slot.Duration)
        {
            Visual->SetVisibility(false);
            Slot.Start = -1.;
            continue;
        }
        const double Progress = Age / Slot.Duration;
        const float Fade = float(FMath::Square(1. - Progress));
        const double Drift = 1. - FMath::Square(1. - Progress);
        const double Size = (Slot.bHissSurface ? .91 : .94) - (.38 * Progress);
        Visual->SetWorldTransform(FTransform(Slot.Rotation, Slot.Origin + Slot.Travel * Drift, Slot.StartScale * Size));
        if (UMaterialInstanceDynamic* Material = Slot.Material.Get())
        {
            if (Slot.bHissSurface)
                Material->SetScalarParameterValue(TEXT("Power"), Slot.Strength * Fade);
            else
                Material->SetScalarParameterValue(TEXT("ShieldOpacity"), Slot.Strength * Fade);
        }
    }
}

void AJXWallConcert::ResetCityEffects()
{
    ResetFixedBossPresentation();
    for (FCityEffectSlot& Slot : CityEffectSlots)
    {
        if (UStaticMeshComponent* Visual = Slot.Mesh.Get()) Visual->SetVisibility(false);
        Slot.Start = -1.;
    }
}
