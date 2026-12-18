#include "JXWallConcert.h"

#include "JXFractureRoom.h"
#include "Components/BoxComponent.h"
#include "Components/MeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/WidgetComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/StaticMesh.h"

namespace
{
constexpr double BodyMargin = 12.;

bool IsBodyMesh(const UMeshComponent* Mesh)
{
    return IsValid(Mesh) && Mesh->IsRegistered() && Mesh->IsVisible()
        && !Mesh->IsA<UWidgetComponent>() && Mesh->GetBounds().SphereRadius > 1.;
}

FBox MeshLocalBox(const UMeshComponent& Mesh)
{
    if (const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(&Mesh); Static && Static->GetStaticMesh())
        return Static->GetStaticMesh()->GetBoundingBox();
    FBox Box = Mesh.CalcBounds(FTransform::Identity).GetBox();
    if (const USkinnedMeshComponent* Skinned = Cast<USkinnedMeshComponent>(&Mesh); Skinned && Skinned->GetSkinnedAsset())
        Box += Skinned->GetSkinnedAsset()->GetBounds().GetBox();
    return Box;
}

FBox RoomEnvelope(const UJXFractureRoom& Room, const FTransform& RoomFrame)
{
    FBox Envelope(FVector(-Room.HalfSizeCm.X, -Room.HalfSizeCm.Y, 0.),
        FVector(Room.HalfSizeCm.X, Room.HalfSizeCm.Y, Room.HeightCm));
    for (const UBoxComponent* Barrier : TInlineComponentArray<UBoxComponent*>(Room.GetOwner()))
    {
        if (Barrier->GetAttachParent() != &Room || !Barrier->ComponentHasTag(TEXT("JXRoomGenerated"))) continue;
        const FVector Extent = Barrier->GetUnscaledBoxExtent();
        Envelope += FBox(-Extent, Extent).TransformBy(Barrier->GetComponentTransform().GetRelativeTransform(RoomFrame));
    }
    if (const UStaticMeshComponent* Ceiling = Room.GetCeiling(); Ceiling && Ceiling->GetStaticMesh())
    {
        Envelope += Ceiling->GetStaticMesh()->GetBoundingBox().TransformBy(
            Ceiling->GetComponentTransform().GetRelativeTransform(RoomFrame));
    }
    return Envelope;
}

struct FBodySupport
{
    FBox WorldBox{ForceInit};
    double XyRadius = 0.;
    double Radius = 0.;
    double Down = 0.;
    double Up = 0.;
    int32 MeshCount = 0;
};

FBodySupport MeasureBody(const AActor& Boss, const FVector& MuzzlePosition)
{
    FBodySupport Result;
    for (const UMeshComponent* Mesh : TInlineComponentArray<UMeshComponent*>(&Boss))
    {
        if (!IsBodyMesh(Mesh)) continue;
        const FBox Box = MeshLocalBox(*Mesh);
        if (!Box.IsValid) continue;
        const FTransform& Transform = Mesh->GetComponentTransform();
        ++Result.MeshCount;
        for (int32 Corner = 0; Corner < 8; ++Corner)
        {
            const FVector Local(Corner & 1 ? Box.Max.X : Box.Min.X, Corner & 2 ? Box.Max.Y : Box.Min.Y,
                Corner & 4 ? Box.Max.Z : Box.Min.Z);
            const FVector World = Transform.TransformPosition(Local);
            Result.WorldBox += World;
            const FVector Offset = World - MuzzlePosition;
            Result.Radius = FMath::Max(Result.Radius, Offset.Size());
            Result.XyRadius = FMath::Max(Result.XyRadius, Offset.Size2D());
            Result.Down = FMath::Max(Result.Down, -Offset.Z);
            Result.Up = FMath::Max(Result.Up, Offset.Z);
        }
    }
    return Result;
}

void FitVisibleBoss(AActor& Boss, double Fit)
{
    TArray<TPair<USceneComponent*, FVector>, TInlineAllocator<4>> AbsoluteScales;
    for (USceneComponent* Component : TInlineComponentArray<USceneComponent*>(&Boss))
    {
        if (Component != Boss.GetRootComponent() && Component->IsUsingAbsoluteScale())
        {
            AbsoluteScales.Emplace(Component, Component->GetComponentScale());
        }
    }
    Boss.SetActorScale3D(Boss.GetActorScale3D() * Fit);
    for (const TPair<USceneComponent*, FVector>& Component : AbsoluteScales)
        Component.Key->SetWorldScale3D(Component.Value * Fit);
}

double BodyClearance(const AActor& Boss, const FTransform& RoomFrame, const FBox& Envelope, double& MinForward)
{
    double Clearance = TNumericLimits<double>::Max();
    for (const UMeshComponent* Mesh : TInlineComponentArray<UMeshComponent*>(&Boss))
    {
        if (!IsBodyMesh(Mesh)) continue;
        const FBox Body = MeshLocalBox(*Mesh).TransformBy(Mesh->GetComponentTransform().GetRelativeTransform(RoomFrame));
        if (!Body.IsValid) continue;
        MinForward = FMath::Min(MinForward,Body.Min.X);
        // At least one room face separates every visible component from the room.
        const double Front = Body.Min.X - Envelope.Max.X;
        const double Left = Envelope.Min.Y - Body.Max.Y;
        const double Right = Body.Min.Y - Envelope.Max.Y;
        const double Above = Body.Min.Z - Envelope.Max.Z;
        Clearance = FMath::Min(Clearance, FMath::Max3(Front, FMath::Max(Left, Right), Above));
    }
    return Clearance;
}
}

void AJXWallConcert::BuildPatrol()
{
    Patrol.Reset();
    PatrolPeriod = 0.;
    BreachRoomBounds.Init();
    LastClearanceSecond = INDEX_NONE;
    if (!Boss || !Muzzle || !Room) return;

    // Match the route's first pose before measuring source components. Recenter
    // on their actual visible geometry after any exceptional size adjustment.
    const bool bAstral = GetAstralBoss() != nullptr;
    AstralLastGaitTime = AstralHoldStart = AstralRejoinStart = AstralLastRouteTime = -1.;
    Boss->SetActorRotation(FRotator(0., RoomFrame.Rotator().Yaw + (bAstral ? 90. : 180.), 0.));
    FBodySupport Body = MeasureBody(*Boss, Muzzle->GetComponentLocation());
    if (!Body.WorldBox.IsValid) return;
    if (!bAstral) Muzzle->SetWorldLocation(Body.WorldBox.GetCenter());
    Body = MeasureBody(*Boss, Muzzle->GetComponentLocation());

    const FVector InvScale = FTransform::GetSafeScaleReciprocal(RoomFrame.GetScale3D().GetAbs());
    const double HalfX = Room->HalfSizeCm.X;
    const double HalfY = Room->HalfSizeCm.Y;
    const double Height = Room->HeightCm;
    const double TargetRadius = FMath::Min(105., FMath::Min(HalfX, HalfY) * .42);
    const double TargetHeight = FMath::Min(108., Height * .41);
    const double Radius = Body.XyRadius * FMath::Max(InvScale.X, InvScale.Y);
    const double HalfHeight = FMath::Max(Body.Down, Body.Up) * InvScale.Z;
    const double Fit = FMath::Min3(1., TargetRadius / FMath::Max(1., Radius),
        TargetHeight / FMath::Max(1., HalfHeight));
    if (!bAstral && Fit < .999)
    {
        FitVisibleBoss(*Boss, Fit);
        Body = MeasureBody(*Boss, Muzzle->GetComponentLocation());
        if (!bAstral) Muzzle->SetWorldLocation(Body.WorldBox.GetCenter());
        Body = MeasureBody(*Boss, Muzzle->GetComponentLocation());
    }

    const FBox Envelope = RoomEnvelope(*Room, RoomFrame);
    if (IsBreachBattle())
    {
        // Work in room-aligned world centimetres so scaled rooms still enforce a world-space clearance.
        const FVector Scale = RoomFrame.GetScale3D().GetAbs();
        BreachRoomBounds = FBox(Envelope.Min * Scale, Envelope.Max * Scale);
        BreachVisualRadius = FMath::Max(Body.Radius, BreachPlateRadius());
        UE_LOG(LogTemp, Display, TEXT("JX_BREACH patrolBounds song=%d meshCount=%d bodyRadiusCm=%.2f fullVisualRadiusCm=%.2f marginCm=%.2f"),
            Song, Body.MeshCount, Body.Radius, BreachVisualRadius, BodyMargin);
    }
    if (bAstral)
    {
        BuildAstralGroundRoute();
        return;
    }
    const double BodyX = Body.XyRadius * InvScale.X;
    const double BodyY = Body.XyRadius * InvScale.Y;
    const double Front = Envelope.Max.X + BodyX + BodyMargin;
    const double Right = Envelope.Max.Y + BodyY + BodyMargin;
    const double Left = Envelope.Min.Y - BodyY - BodyMargin;
    const double Roof = Envelope.Max.Z + Body.Down * InvScale.Z + BodyMargin;
    const double RoofX = FMath::Clamp(FMath::Max(HalfX * .78, BodyX + BodyMargin), BodyMargin, HalfX - BodyMargin);
    const double SideX = FMath::Clamp(FMath::Max(RoofX, FMath::Max(Right, -Left) * .75), RoofX, Front);
    const FVector StandingEye = RoomFrame.InverseTransformPosition(
        StandingOrigin + FVector::UpVector * FMath::Clamp(DesktopEyeHeight, 105.f, 205.f));
    const FVector OpeningStation(Front, StandingEye.Y, StandingEye.Z);

    // Each pair shares a separating plane for its whole segment. Corners stay
    // beyond both walls before turning, and lateral roof crossings start above
    // the ceiling slab. Interior roof XY also keeps the actual shot aimed
    // at the player inside the roof footprint.
    const FVector Route[] = {
        OpeningStation,
        {Front, .52 * HalfY, .76 * Height},
        {Front, Right, .88 * Height},
        {SideX, Right, .79 * Height},
        {RoofX, Right, Roof},
        {RoofX, .53 * HalfY, Roof + 7.},
        {RoofX, .04 * HalfY, Roof + 13.},
        {RoofX, -.52 * HalfY, Roof + 5.},
        {RoofX, Left, Roof},
        {SideX, Left, .84 * Height},
        {Front, Left, .91 * Height},
        {Front, -.72 * HalfY, .71 * Height},
        OpeningStation
    };
    for (int32 Station = 1; Station < UE_ARRAY_COUNT(Route); ++Station)
    {
        const FVector A = RoomFrame.TransformPosition(Route[Station - 1]);
        const FVector B = RoomFrame.TransformPosition(Route[Station]);
        const int32 Steps = FMath::Max(1, FMath::CeilToInt(FVector::Dist(A, B) / FMath::Max(PatrolLegCm, 40.f)));
        for (int32 Step = 0; Step < Steps; ++Step)
        {
            const FVector Start = FMath::Lerp(A, B, double(Step) / Steps);
            const FVector End = FMath::Lerp(A, B, double(Step + 1) / Steps);
            const double Length = FVector::Dist(Start, End);
            // Quintic easing is C2 through the stopping points and at the loop seam.
            const double Duration = FMath::Max(1.875 * Length / FMath::Max(15.f, PatrolSpeed),
                FMath::Sqrt(5.774 * Length / FMath::Max(15.f, PatrolAcceleration)));
            Patrol.Add({Start, End, PatrolPeriod, Duration});
            PatrolPeriod += Duration + (Step + 1 == Steps ? FMath::Max(.1f, StationHold) : 0.);
        }
    }
    UE_LOG(LogTemp, Display,
        TEXT("JX_V62 patrolEnvelope meshes=%d fit=%.4f bodyRadiusXY=%.2f bodyDown=%.2f roofTop=%.2f roofMuzzle=%.2f minPlannedClearance=%.2f"),
        Body.MeshCount, Fit, Body.XyRadius, Body.Down, Envelope.Max.Z, Roof, BodyMargin);
    UE_LOG(LogTemp, Display, TEXT("JX_V64 openingPatrol holdUntil=%.6f eyeLocal=%s stationLocal=%s"),
        TutorialHoldUntil, *StandingEye.ToString(), *OpeningStation.ToString());
}

FVector AJXWallConcert::ExteriorBreachPosition(const FVector& DesiredLocal) const
{
    if (!BreachRoomBounds.IsValid) return RoomFrame.TransformPosition(DesiredLocal);
    const FVector Scale = RoomFrame.GetScale3D().GetAbs();
    const FVector Desired = DesiredLocal * Scale;
    const FVector Extent = BreachRoomBounds.GetExtent();
    const FVector Offset = Desired - BreachRoomBounds.GetCenter();
    const FVector Ratio = Offset / Extent;
    // Blend the face normals continuously around corners and the roof, including the
    // interpolation toward the opening station. A fifth power favors the nearest face.
    const FVector Squared = Ratio * Ratio;
    const FVector Normal = (Ratio * Squared * Squared).GetSafeNormal(UE_SMALL_NUMBER,FVector::ForwardVector);
    const double PlaneDistance = FVector::DotProduct(Offset,Normal) - FVector::DotProduct(Extent,Normal.GetAbs());
    const FVector Safe = Desired + Normal * FMath::Max(0., BreachVisualRadius + BodyMargin - PlaneDistance);
    return RoomFrame.TransformPosition(Safe / Scale);
}

double AJXWallConcert::BreachRenderedClearance() const
{
    const FVector Scale = RoomFrame.GetScale3D().GetAbs();
    const FVector MuzzlePoint = RoomFrame.InverseTransformPosition(Muzzle->GetComponentLocation()) * Scale;
    const FVector Face = BreachRoomBounds.GetClosestPointTo(MuzzlePoint);
    const FVector Normal = (MuzzlePoint - Face).GetSafeNormal();
    double Clearance = TNumericLimits<double>::Max();
    const auto Include = [&](const UMeshComponent* Mesh)
    {
        if (!IsBodyMesh(Mesh)) return;
        const FBox Box = MeshLocalBox(*Mesh);
        if (!Box.IsValid) return;
        for (int32 I = 0; I < 8; ++I)
        {
            const FVector Corner(I & 1 ? Box.Max.X : Box.Min.X,I & 2 ? Box.Max.Y : Box.Min.Y,I & 4 ? Box.Max.Z : Box.Min.Z);
            const FVector World = Mesh->GetComponentTransform().TransformPosition(Corner);
            const FVector Local = RoomFrame.InverseTransformPosition(World) * Scale;
            Clearance = FMath::Min(Clearance,FVector::DotProduct(Local - Face,Normal));
        }
    };
    for (const UMeshComponent* Mesh : TInlineComponentArray<UMeshComponent*>(Boss)) Include(Mesh);
    Include(ChargeCore);
    Include(BreachShield);
    Include(FixedBossCoreVisual.Get());
    for (const auto& Wing : FixedBossShieldWings) Include(Wing.Get());
    return Clearance;
}

FVector AJXWallConcert::PatrolPosition(double SongSeconds) const
{
    if (Patrol.IsEmpty() || PatrolPeriod <= UE_SMALL_NUMBER)
        return Muzzle ? Muzzle->GetComponentLocation() : RoomFrame.GetLocation();

    // Hold both teaching shots at the first station, then start the same eased route.
    const double Phase = FMath::Fmod(FMath::Max(0., SongSeconds - TutorialHoldUntil), PatrolPeriod);
    for (int32 LegNumber = 0; LegNumber < Patrol.Num(); ++LegNumber)
    {
        const FPatrolLeg& Leg = Patrol[LegNumber];
        if (LegNumber + 1 < Patrol.Num() && Phase >= Patrol[LegNumber + 1].Begin) continue;
        const double U = FMath::Clamp((Phase - Leg.Begin) / Leg.Duration, 0., 1.);
        const double Ease = U * U * U * (10. + U * (-15. + 6. * U));
        return FMath::Lerp(Leg.Start, Leg.End, Ease);
    }
    return Patrol[0].Start;
}

void AJXWallConcert::MoveBoss()
{
    if (!Boss || !Muzzle || Patrol.IsEmpty()) return;
    if (IsBreachBattle())
    {
        MoveBreachBoss();
        return;
    }
    const FVector Position = PatrolPosition(Playhead);
    const FRotator Heading(0., (RoomFrame.GetLocation() - Position).Rotation().Yaw, 0.);
    Boss->SetActorRotation(Heading);
    Boss->AddActorWorldOffset(Position - Muzzle->GetComponentLocation());
    const FVector RealMuzzle = Muzzle->GetComponentLocation();
    ChargeCore->SetWorldLocation(RealMuzzle);
    const bool bCharging = Notes.IsValidIndex(Index) && LastCue != Index;
    const double Pulse = bCharging ? FMath::Clamp(1. - (Notes[Index].Time - CueLead(Index) - Playhead) / .55, 0., 1.) : 0.;
    ChargeCore->SetVisibility(!Boss->IsHidden() && Pulse > 0.);
    ChargeCore->SetWorldScale3D(FVector(.085 + .065 * Pulse));

    if (!bQA) return;
    QAMinBodyClearance = FMath::Min(QAMinBodyClearance, BodyClearance(*Boss, RoomFrame, RoomEnvelope(*Room, RoomFrame), QAMinForward));
    QAMinForward = FMath::Min(QAMinForward, RoomFrame.InverseTransformPosition(RealMuzzle).X);
    const double Dt = Playhead - LastPatrolTime;
    if (LastPatrolTime >= 0. && Dt > .001 && Dt < .15)
    {
        const FVector Velocity = (RealMuzzle - QALastMuzzle) / Dt;
        QAMaxSpeed = FMath::Max(QAMaxSpeed, Velocity.Size());
        if (QALastDt > 0.)
            QAMaxAccel = FMath::Max(QAMaxAccel, (Velocity - QALastVelocity).Size() / (.5 * (Dt + QALastDt)));
        QALastVelocity = Velocity;
        QALastDt = Dt;
    }
    else
    {
        QALastDt = 0.;
    }
    QALastMuzzle = RealMuzzle;
    LastPatrolTime = Playhead;
}
