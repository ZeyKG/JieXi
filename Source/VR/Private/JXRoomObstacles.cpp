#include "JXRoomObstacles.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

namespace
{
    constexpr double FootprintPadding = 10.0;
    constexpr double MinimumMarkerSpacing = 20.0;
    constexpr double MaximumMarkerSpacing = 1000.0;
    constexpr double WallHeight = 220.0;
    constexpr double WallThickness = 10.0;
    constexpr double ApproachWarningDistance = 25.0;
    constexpr int32 MaximumObstacles = 24;

    UStaticMeshComponent* CreateBox(AActor& Owner, const FTransform& Pose, const FVector& Size, bool bVisible)
    {
        USceneComponent* Root = Owner.GetRootComponent();
        UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
        if (!Root || !Cube) return nullptr;

        FTransform MeshToWorld = Pose;
        MeshToWorld.SetScale3D(Pose.GetScale3D() * Size / (Cube->GetBounds().BoxExtent * 2.0));
        UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(&Owner, NAME_None, RF_Transient);
        Mesh->SetMobility(EComponentMobility::Movable);
        Mesh->SetStaticMesh(Cube);
        if (UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
        {
            Mesh->SetMaterial(0, Material);
        }
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetGenerateOverlapEvents(false);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->SetCastShadow(false);
        Mesh->SetHiddenInGame(!bVisible);
        Mesh->SetupAttachment(Root);
        Mesh->SetRelativeTransform(MeshToWorld.GetRelativeTransform(Root->GetComponentTransform()));
        Owner.AddInstanceComponent(Mesh);
        Mesh->RegisterComponent();
        return Mesh;
    }

    void RemoveBox(UStaticMeshComponent* Mesh)
    {
        if (!IsValid(Mesh)) return;
        if (AActor* Owner = Mesh->GetOwner()) Owner->RemoveInstanceComponent(Mesh);
        Mesh->DestroyComponent();
    }
}

bool FJXRoomObstacles::AddBox(AActor& Owner, const FTransform& TrackingToWorld, const FVector& CornerAWorld,
    const FVector& CornerBWorld, const FVector& FloorPointWorld)
{
    USceneComponent* Root = Owner.GetRootComponent();
    if (!Root || Meshes.Num() >= MaximumObstacles || TrackingToWorld.ContainsNaN() ||
        CornerAWorld.ContainsNaN() || CornerBWorld.ContainsNaN() || FloorPointWorld.ContainsNaN())
    {
        return false;
    }

    const FVector A = TrackingToWorld.InverseTransformPosition(CornerAWorld);
    const FVector B = TrackingToWorld.InverseTransformPosition(CornerBWorld);
    const double FloorZ = TrackingToWorld.InverseTransformPosition(FloorPointWorld).Z;
    const FVector Horizontal(B.X - A.X, B.Y - A.Y, 0.0);
    const double Length = Horizontal.Size();
    const double MarkedHeight = FMath::Max(A.Z, B.Z) - FloorZ;
    if (Length < MinimumMarkerSpacing || Length > MaximumMarkerSpacing || MarkedHeight < -10.0 || MarkedHeight > 350.0)
    {
        return false;
    }

    const bool bWall = FMath::Abs(B.Z - A.Z) < 20.0;
    const double Height = bWall ? FMath::Max(WallHeight, MarkedHeight) : FMath::Max(20.0, MarkedHeight + 6.0);
    FVector Center = (A + B) * 0.5;
    Center.Z = FloorZ + Height * 0.5;
    const FQuat Rotation = bWall ? Horizontal.ToOrientationQuat() : FQuat::Identity;
    const FVector Size = bWall
        ? FVector(Length + 2.0 * FootprintPadding, WallThickness + 2.0 * FootprintPadding, Height)
        : FVector(FMath::Abs(Horizontal.X) + 2.0 * FootprintPadding,
            FMath::Abs(Horizontal.Y) + 2.0 * FootprintPadding, Height);

    UStaticMeshComponent* Mesh = CreateBox(Owner, FTransform(Rotation, Center) * TrackingToWorld, Size, bVisibleInTheme);
    if (!Mesh) return false;
    Meshes.Add(Mesh);
    UE_LOG(LogTemp, Display, TEXT("JX room: marked %s %d (%s cm)"), bWall ? TEXT("wall") : TEXT("box"),
        Meshes.Num(), *Size.ToCompactString());
    return true;
}

bool FJXRoomObstacles::ReplaceScanned(AActor& Owner, const FTransform& TrackingToWorld, TConstArrayView<FJXScannedBox> Boxes)
{
    if (TrackingToWorld.ContainsNaN()) return false;
    TArray<TWeakObjectPtr<UStaticMeshComponent>> NewMeshes;
    NewMeshes.Reserve(Boxes.Num());
    for (const FJXScannedBox& Box : Boxes)
    {
        UStaticMeshComponent* Mesh = CreateBox(Owner, Box.TrackingPose * TrackingToWorld, Box.Size, bVisibleInTheme);
        if (!Mesh)
        {
            for (const auto& Entry : NewMeshes) RemoveBox(Entry.Get());
            return false;
        }
        NewMeshes.Add(Mesh);
    }
    ClearScanned();
    ScannedMeshes = MoveTemp(NewMeshes);
    UE_LOG(LogTemp, Display, TEXT("JX room: accepted %d scanned obstacles"), ScannedMeshes.Num());
    return true;
}

void FJXRoomObstacles::ClearScanned()
{
    for (const auto& Entry : ScannedMeshes) RemoveBox(Entry.Get());
    ScannedMeshes.Reset();
}

void FJXRoomObstacles::SetVisible(bool bVisible, bool bPreviewLast)
{
    if (bVisibleInTheme == bVisible && bPreviewingLast == bPreviewLast) return;
    bVisibleInTheme = bVisible;
    bPreviewingLast = bPreviewLast;
    for (int32 Index = 0; Index < Meshes.Num(); ++Index)
    {
        const bool bShow = bVisible || (bPreviewLast && Index == Meshes.Num() - 1);
        if (UStaticMeshComponent* Mesh = Meshes[Index].Get()) Mesh->SetHiddenInGame(!bShow);
    }
    for (const auto& Entry : ScannedMeshes)
        if (UStaticMeshComponent* Mesh = Entry.Get()) Mesh->SetHiddenInGame(!bVisible);
    if (bVisible && !Meshes.IsEmpty())
        UE_LOG(LogTemp, Display, TEXT("JX room: showing %d marked obstacles in theme"), Meshes.Num());
}

bool FJXRoomObstacles::RemoveLast()
{
    if (Meshes.IsEmpty()) return false;
    RemoveBox(Meshes.Pop(EAllowShrinking::No).Get());
    return true;
}

void FJXRoomObstacles::Clear()
{
    while (RemoveLast()) {}
    ClearScanned();
}

bool FJXRoomObstacles::IsNear(const FVector& WorldPoint) const
{
    if (!bVisibleInTheme) return false;
    const auto IsNearMesh = [&WorldPoint](const TWeakObjectPtr<UStaticMeshComponent>& Entry)
    {
        const UStaticMeshComponent* Mesh = Entry.Get();
        if (!Mesh || !Mesh->GetStaticMesh()) return false;

        // Compare the player's plan position against the footprint so low boxes
        // still produce a warning while the headset itself is above them.
        const FTransform& Transform = Mesh->GetComponentTransform();
        const FVector Point = Transform.InverseTransformPositionNoScale(WorldPoint).GetAbs();
        const FVector HalfSize = Mesh->GetStaticMesh()->GetBounds().BoxExtent * Transform.GetScale3D().GetAbs();
        const FVector2D Gap(FMath::Max(0.0, Point.X - HalfSize.X), FMath::Max(0.0, Point.Y - HalfSize.Y));
        return Gap.SizeSquared() < FMath::Square(ApproachWarningDistance);
    };
    return Meshes.ContainsByPredicate(IsNearMesh) || ScannedMeshes.ContainsByPredicate(IsNearMesh);
}

bool FJXRoomObstacles::BlocksWalkingPath(const FVector& Start, const FVector& End) const
{
    const auto BlocksPath = [&Start, &End](const TWeakObjectPtr<UStaticMeshComponent>& Entry)
    {
        const UStaticMeshComponent* Mesh = Entry.Get();
        if (!Mesh || !Mesh->GetStaticMesh()) return false;
        const FTransform& Transform = Mesh->GetComponentTransform();
        FVector A = Transform.InverseTransformPositionNoScale(Start);
        FVector B = Transform.InverseTransformPositionNoScale(End);
        A.Z = B.Z = 0.;
        FVector Extent = Mesh->GetStaticMesh()->GetBounds().BoxExtent * Transform.GetScale3D().GetAbs();
        Extent += FVector(25., 25., 1.);
        return FMath::LineBoxIntersection(FBox(-Extent, Extent), A, B, B - A);
    };
    return Meshes.ContainsByPredicate(BlocksPath) || ScannedMeshes.ContainsByPredicate(BlocksPath);
}
