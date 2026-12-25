#include "JXFractureRoom.h"
#if WITH_EDITOR
#include "JXRiftSelect.h"
#endif
#if WITH_EDITOR
#include "Engine/World.h"
#endif
#include "ProceduralMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"
#include <cmath>

namespace
{
constexpr int32 Columns = 7, SideColumns = 4, Rows = 4;
constexpr int32 AstralFrontColumns = 14, AstralSideColumns = 16, AstralRows = 8;
constexpr double Intact = 1.e20;
constexpr double PeelSeconds = .72;
const FVector Outward[] = {FVector::ForwardVector, FVector::RightVector, -FVector::ForwardVector, -FVector::RightVector, FVector::UpVector};
FVector Along(int32 Side) { return Side == 4 ? FVector::RightVector : FVector::CrossProduct(FVector::UpVector, Outward[Side]); }
constexpr int32 PrismFaces[] = {0,1,2, 3,5,4, 0,3,4, 0,4,1, 1,4,5, 1,5,2, 2,5,3, 2,3,0};
constexpr int32 BoxFaces[] = {0,1,3, 0,3,2, 4,7,5, 4,6,7, 0,4,5, 0,5,1,
    2,3,7, 2,7,6, 0,2,6, 0,6,4, 1,5,7, 1,7,3};

void GetPanelCorners(const UStaticMeshComponent& Panel, FVector (&Corners)[8])
{
    for (int32 I = 0; I < 8; ++I)
        Corners[I] = Panel.GetComponentTransform().TransformPosition(
            FVector((I & 1) ? 50. : -50., (I & 2) ? 50. : -50., (I & 4) ? 50. : -50.));
}

FBox LocalSweepBounds(const FTransform& Transform, const FVector& From, const FVector& To, float Radius)
{
    FBox Bounds(ForceInit);
    Bounds += Transform.InverseTransformPosition(From);
    Bounds += Transform.InverseTransformPosition(To);
    return Bounds.ExpandBy(FTransform::GetSafeScaleReciprocal(Transform.GetScale3D()).GetAbs() * Radius);
}

struct FShardEdge
{
    FIntVector A, B;
    static FIntVector Key(const FVector& V)
    {
        return FIntVector(FMath::RoundToInt(V.X * 100.), FMath::RoundToInt(V.Y * 100.),
                          FMath::RoundToInt(V.Z * 100.));
    }
    FShardEdge(const FVector& From, const FVector& To) : A(Key(From)), B(Key(To))
    {
        if (A.X > B.X || (A.X == B.X && (A.Y > B.Y || (A.Y == B.Y && A.Z > B.Z)))) Swap(A, B);
    }
    bool operator==(const FShardEdge& Other) const { return A == Other.A && B == Other.B; }
    friend uint32 GetTypeHash(const FShardEdge& E) { return HashCombineFast(GetTypeHash(E.A), GetTypeHash(E.B)); }
};
}

// At minimum distance to a triangle, a segment either crosses its face, has an endpoint
// nearest the face, or is nearest an edge. Distance to a convex triangle is convex in time.
bool UJXFractureRoom::SweepTriangle(const FVector& Start, const FVector& End, double Radius, const FVector& A,
    const FVector& B, const FVector& C, double& BestTime, FVector& Contact)
{
    const FVector Normal = FVector::CrossProduct(B - A, C - A).GetSafeNormal();
    if (BestTime <= 0. || Normal.IsNearlyZero() || !FMath::IsFinite(Radius) || Radius < 0.) return false;
    const FVector Delta = End - Start;
    const double Limit = FMath::Min(BestTime, 1.);
    const FVector Last = Start + Delta * Limit;
    const double RadiusSq = Radius * Radius;
    const FVector FirstContact = FMath::ClosestPointOnTriangleToPoint(Start, A, B, C);
    if (FVector::DistSquared(Start, FirstContact) <= RadiusSq)
    {
        if (BestTime <= 0.) return false;
        BestTime = 0.;
        Contact = FirstContact;
        return true;
    }
    if (Delta.IsNearlyZero(UE_SMALL_NUMBER)) return false;
    double MinSq = FVector::DistSquared(Last, FMath::ClosestPointOnTriangleToPoint(Last, A, B, C));
    double MinTime = Limit;
    const double Speed = FVector::DotProduct(Delta, Normal);
    if (FMath::Abs(Speed) > UE_SMALL_NUMBER)
    {
        const double PlaneTime = FVector::DotProduct(A - Start, Normal) / Speed;
        if (PlaneTime >= 0. && PlaneTime <= Limit)
        {
            const FVector P = Start + Delta * PlaneTime;
            const double Sq = FVector::DistSquared(P, FMath::ClosestPointOnTriangleToPoint(P, A, B, C));
            if (Sq < MinSq) { MinSq = Sq; MinTime = PlaneTime; }
        }
    }
    const FVector V[] = {A,B,C};
    for (int32 I = 0; I < 3; ++I)
    {
        FVector OnPath, OnEdge;
        FMath::SegmentDistToSegmentSafe(Start, Last, V[I], V[(I + 1) % 3], OnPath, OnEdge);
        const double Sq = FVector::DistSquared(OnPath, OnEdge);
        if (Sq < MinSq)
        {
            MinSq = Sq;
            MinTime = FMath::Clamp(FVector::DotProduct(OnPath - Start, Delta) / Delta.SizeSquared(), 0., Limit);
        }
    }
    if (MinSq > RadiusSq) return false;
    double Low = 0., High = MinTime;
    for (int32 I = 0; I < 28; ++I)
    {
        const double Mid = (Low + High) * .5;
        const FVector P = Start + Delta * Mid;
        if (FVector::DistSquared(P, FMath::ClosestPointOnTriangleToPoint(P, A, B, C)) <= RadiusSq) High = Mid;
        else Low = Mid;
    }
    if (High >= BestTime) return false;
    BestTime = High;
    Contact = FMath::ClosestPointOnTriangleToPoint(Start + Delta * High, A, B, C);
    return true;
}

UJXFractureRoom::UJXFractureRoom()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Shape(TEXT("/Engine/BasicShapes/Cube.Cube"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Plaster(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Ground(TEXT("/Game/BetweenWorlds/Materials/M_JX_ConcertFloor.M_JX_ConcertFloor"));
    Cube = Shape.Object;
    WallMaterial = Plaster.Object;
    CeilingMaterial = Plaster.Object;
    FloorMaterial = Ground.Object;
}

FVector UJXFractureRoom::LocalPoint(int32 Side, double U, double V) const
{
    const double Depth = Side % 2 == 0 ? HalfSizeCm.X : HalfSizeCm.Y;
    const double Span = Side % 2 == 0 ? HalfSizeCm.Y : HalfSizeCm.X;
    return Outward[Side] * Depth + Along(Side) * (U * Span) + FVector::UpVector * (V * HeightCm);
}

FVector UJXFractureRoom::GetWallImpact(int32 Side, float Lateral01, float Height01) const
{
    // Existing overhead charts use positive depth. Negative depth selects the rear half.
    if (Side == 4)
        return GetComponentTransform().TransformPosition(FVector(HalfSizeCm.X * FMath::Clamp(Height01, -1.f, 1.f),
            HalfSizeCm.Y * FMath::Clamp(Lateral01, -1.f, 1.f), HeightCm));
    return GetComponentTransform().TransformPosition(LocalPoint(FMath::Clamp(Side, 0, 3),
        FMath::Clamp(Lateral01, -1.f, 1.f), FMath::Clamp(Height01, 0.f, 1.f)));
}

void UJXFractureRoom::BuildRoom()
{
    if (Surface || !GetOwner()) return;
    const auto Mount = [this](USceneComponent* Child)
    {
        Child->SetFlags(RF_DuplicateTransient);
        Child->ComponentTags.Add(TEXT("JXRoomGenerated"));
        Child->SetupAttachment(this);
        Child->RegisterComponent();
    };
    const auto Panel = [&](const FVector& Center, const FRotator& Rotation, const FVector& Size,
        UMaterialInterface* Material)
    {
        UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(GetOwner(), NAME_None, RF_Transient);
        Mesh->SetStaticMesh(Cube);
        Mesh->SetMaterial(0, Material);
        Mesh->SetLightingChannels(false, true, false);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetRelativeLocationAndRotation(Center, Rotation);
        Mesh->SetRelativeScale3D(Size / 100.);
        Mount(Mesh);
        return Mesh;
    };
    Floor = NewObject<UStaticMeshComponent>(GetOwner(), NAME_None, RF_Transient);
    Floor->SetStaticMesh(Cube);
    // One desktop floor for the entire measured room. Never attach the moving
    // rift projection to the floor or replace a custom room material.
    Floor->SetMaterial(0, FloorMaterial);
    if (FloorMaterial == GetDefault<UJXFractureRoom>()->FloorMaterial)
        if (auto* Base=LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Game/BetweenWorlds/Materials/M_JX_RiftWhiteRoom.M_JX_RiftWhiteRoom")))
            if (auto* Material=Floor->CreateDynamicMaterialInstance(0,Base))
                Material->SetScalarParameterValue(TEXT("RoomGain"),.18f);
    Floor->SetLightingChannels(false,true,false);
    Floor->SetCollisionProfileName(TEXT("BlockAll"));
    Floor->SetRelativeLocation(FVector(0., 0., -2.));
    Floor->SetRelativeScale3D(FVector(HalfSizeCm.X * .02, HalfSizeCm.Y * .02, .08));
    Mount(Floor);
    const double Thickness = FMath::Max(1., static_cast<double>(CeilingThicknessCm));
    Ceiling = Panel(FVector(0.,0.,HeightCm + Thickness * .5), FRotator::ZeroRotator,
        FVector(2.*HalfSizeCm.X + 6., 2.*HalfSizeCm.Y + 6., Thickness), CeilingMaterial);
    // The room boundary persists independently from the visual roof, just like the four wall boxes.
    Ceiling->SetVisibility(false);
    Ceiling->SetHiddenInGame(true);
    Ceiling->SetCastShadow(false);
    Ceiling->SetCollisionProfileName(TEXT("BlockAll"));
    Surface = NewObject<UProceduralMeshComponent>(GetOwner(), NAME_None, RF_Transient);
    Surface->SetLightingChannels(false,true,false);
    Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mount(Surface);
    for (int32 Side = 0; Side < 4; ++Side)
    {
        UBoxComponent* Boundary = NewObject<UBoxComponent>(GetOwner(), NAME_None, RF_Transient);
        Boundary->SetRelativeLocation(LocalPoint(Side, 0., .5) + Outward[Side] * 3.);
        Boundary->SetRelativeRotation(Outward[Side].Rotation());
        Boundary->SetBoxExtent(FVector(3., Side % 2 == 0 ? HalfSizeCm.Y : HalfSizeCm.X, HeightCm * .5));
        Boundary->SetCollisionProfileName(TEXT("BlockAll"));
        Boundary->SetGenerateOverlapEvents(false);
        Mount(Boundary);
        SafetyBoundaries.Add(Boundary);
        BuildWall(Side);
    }
    BuildWall(4);
    if (bAstralFractureEnabled) BuildAstralSeams();
#if WITH_EDITOR
    if (!IsRunningCommandlet() && !IsTemplate() && GetWorld() && GetWorld()->WorldType == EWorldType::Editor)
    {
        const FString Package = GetOutermost()->GetName();
        if (Package == TEXT("/Game/BetweenWorlds/Maps/L_JX_WallRoom") ||
            Package == TEXT("/Game/BetweenWorlds/Maps/L_JX_RiftSelect"))
        {
            RiftPreview = MakeShared<FJXRiftSelect>();
            RiftPreview->PreviewInEditor(*this);
        }
    }
#endif
}

void UJXFractureRoom::UpdateMobileRoom(bool bAvailable)
{
    if(bMobileRoom==bAvailable || !Surface || !Floor)return;
    auto* Mask=bAvailable?LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/BetweenWorlds/Materials/M_JX_MobileRoom.M_JX_MobileRoom")):nullptr;
    if(bAvailable && !Mask)return;
    bMobileRoom=bAvailable;
    Floor->SetMaterial(0,Mask?Mask:FloorMaterial.Get());
    Floor->SetTranslucentSortPriority(-100);
    Surface->SetTranslucentSortPriority(-99);
    for(int32 I=0;I<5;++I)
        Surface->SetMaterial(I,Mask?Mask:(I==4?CeilingMaterial.Get():WallMaterial.Get()));
    UE_LOG(LogTemp,Display,TEXT("JX_MOBILE passthrough room=%d"),bMobileRoom);
}

bool UJXFractureRoom::SetBarrierProjection(UMaterialInterface* Projection, bool bEnabled)
{
    if (!IsValid(Surface) || !Projection) return false;
    UMaterialInterface* Plaster = GetDefault<UJXFractureRoom>()->WallMaterial;
    if (!Plaster) return false;
    UMaterialInterface* Expected = bEnabled ? Plaster : Projection;
    UMaterialInterface* Replacement = bEnabled ? Projection : Plaster;
    bool bChanged = false;
    for (int32 Side = 0; Side < UE_ARRAY_COUNT(Walls); ++Side)
    {
        if (Surface->GetMaterial(Side) != Expected) continue;
        Surface->SetMaterial(Side, Replacement);
        bChanged = true;
    }
    return bChanged;
}

#if WITH_EDITOR
void UJXFractureRoom::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
    Super::PostEditChangeProperty(Event);
    if (!GetOwner() || !GetWorld() || GetWorld()->WorldType != EWorldType::Editor || IsTemplate()) return;
    RebuildRoom();
}
#endif

void UJXFractureRoom::RebuildRoom()
{
    if(!GetOwner())return;
#if WITH_EDITOR
    RiftPreview.Reset();
#endif
    SetComponentTickEnabled(false);
    Clock=0.;
    VictoryEndTime=-1.;
    ImpactShardCount=0;
    for (USceneComponent* Child : TInlineComponentArray<USceneComponent*>(GetOwner()))
        if (Child->GetAttachParent() == this && Child->ComponentHasTag(TEXT("JXRoomGenerated"))) Child->DestroyComponent();
    bMobileRoom=false;
    Surface=nullptr;
    Floor=nullptr;
    Ceiling=nullptr;
    SafetyBoundaries.Reset();
    for (FWall& Wall : Walls) Wall=FWall{};
    BuildRoom();
}

void UJXFractureRoom::SetAstralFractureEnabled(bool bEnabled)
{
    if (bAstralFractureEnabled == bEnabled) return;
    bAstralFractureEnabled = bEnabled;
    if (!Surface) return;
    // Switching the fracture topology affects only the five breakable panels.
    // Preserve the measured floor, room transform, and collision boundaries.
    for (int32 Side=0; Side<UE_ARRAY_COUNT(Walls); ++Side)
    {
        Walls[Side]=FWall{};
        BuildWall(Side);
    }
    if (bEnabled) BuildAstralSeams();
    ResetWalls();
}

void UJXFractureRoom::BuildWall(int32 Side)
{
    FWall& Wall = Walls[Side];
    FRandomStream Random(631 + Side * 127);
    constexpr int32 FullSideColumns = 2 * SideColumns;
    static_assert(FullSideColumns >= Columns);
    FVector Grid[AstralFrontColumns + 1][AstralSideColumns + 1];
    const bool bSplitAtMidline = Side == 1 || Side == 3 || Side == 4;
    const int32 Count = bAstralFractureEnabled ? (bSplitAtMidline ? AstralSideColumns : AstralFrontColumns)
                                              : (bSplitAtMidline ? FullSideColumns : Columns);
    const int32 RowCount = bAstralFractureEnabled ? (Side == 4 ? AstralFrontColumns : AstralRows) : Rows;
    for (int32 Y = 0; Y <= RowCount; ++Y)
    {
        for (int32 X = 0; X <= Count; ++X)
        {
            double U = X, V = Y;
            const bool bInteriorX = X > 0 && X < Count;
            const bool bInteriorY = Y > 0 && Y < RowCount;
            // Astral's grids align at complete, uniformly divided shared edges.
            // Only interior vertices get displaced for the finer fracture contour.
            if (bInteriorX && !(bSplitAtMidline && X == Count / 2) && (!bAstralFractureEnabled || bInteriorY))
                U += Random.FRandRange(-.31f, .31f);
            if (bInteriorY && (!bAstralFractureEnabled || bInteriorX)) V += Random.FRandRange(-.31f, .31f);
            // Reserve an intact band below a partial live wall plane.
            // The floor always stays at the OpenXR LocalFloor elevation.
            if(MeasuredBottom>0. && Side!=4 && Y>0)
            {
                if(Y==1)V=1.;
                V=RowCount*(MeasuredBottom/HeightCm+
                    (1.-MeasuredBottom/HeightCm)*(V-1.)/(RowCount-1.));
            }
            const double Across = 2. * U / Count - 1.;
            Grid[Y][X] = Side == 4
                ? FVector(HalfSizeCm.X * Across, HalfSizeCm.Y * (2. * V / RowCount - 1.), HeightCm)
                : LocalPoint(Side, Across, V / RowCount);
        }
    }
    TArray<int32> Indices;
    const auto AddTriangle = [&](const FVector& A, const FVector& B, const FVector& C)
    {
        const int32 First = Wall.Rest.Num();
        const FVector Thickness = Outward[Side] * (Side == 4 ? FMath::Max(1.f, CeilingThicknessCm) : 3.f);
        Wall.Rest.Append({A, B, C, A + Thickness, B + Thickness, C + Thickness});
        Wall.Shards.Add({(A + B + C) / 3., FVector::CrossProduct(B - A, C - A).Size() * .5, Intact,
            FBox(Wall.Rest.GetData() + First, 6), FMath::Clamp(ShardDurability, 1, 32), {}, {}});
        for (int32 J = 0; J < 6; ++J) Wall.Normals.Add(J < 3 ? -Outward[Side] : Outward[Side]);
        for (int32 I : PrismFaces) Indices.Add(First + I);
    };
    for (int32 Y = 0; Y < RowCount; ++Y)
    {
        for (int32 X = 0; X < Count; ++X)
        {
            const FVector A = Grid[Y][X], B = Grid[Y][X+1], C = Grid[Y+1][X+1], D = Grid[Y+1][X];
            if (Random.RandRange(0, 1))
            {
                AddTriangle(A, B, C);
                AddTriangle(A, C, D);
            }
            else
            {
                AddTriangle(A, B, D);
                AddTriangle(B, C, D);
            }
        }
    }
    for (int32 I = 0; !bAstralFractureEnabled && I < Wall.Shards.Num(); ++I)
    {
        for (int32 J = I + 1; J < Wall.Shards.Num(); ++J)
        {
            int32 Shared = 0;
            for (int32 A = 0; A < 3; ++A)
                for (int32 B = 0; B < 3; ++B)
                    Shared += Wall.Rest[I * 6 + A] == Wall.Rest[J * 6 + B];
            if (Shared != 2) continue;
            Wall.Shards[I].Neighbours.Add(J);
            Wall.Shards[J].Neighbours.Add(I);
        }
    }
    Wall.Vertices = Wall.Rest;
    Wall.AnimatedNormals = Wall.Normals;
    Surface->CreateMeshSection_LinearColor(Side, Wall.Rest, Indices, Wall.Normals, {}, {}, {}, false);
    // Rebuilding the breakable mesh must retain the same passthrough mask as the floor.
    if(bMobileRoom && Floor) Surface->SetMaterial(Side,Floor->GetMaterial(0));
    else Surface->SetMaterial(Side, Side == 4 ? CeilingMaterial : WallMaterial);
}

void UJXFractureRoom::BuildAstralSeams()
{
    TMap<FShardEdge, FIntPoint> Edges;
    for (int32 Side = 0; Side < UE_ARRAY_COUNT(Walls); ++Side)
    {
        FWall& Wall = Walls[Side];
        for (int32 Index = 0; Index < Wall.Shards.Num(); ++Index)
        {
            const FIntPoint Here(Side, Index);
            const FVector* Triangle = Wall.Rest.GetData() + Index * 6;
            for (int32 Corner = 0; Corner < 3; ++Corner)
            {
                const FShardEdge Edge(Triangle[Corner], Triangle[(Corner + 1) % 3]);
                if (const FIntPoint* Opposite = Edges.Find(Edge))
                {
                    FShard& Neighbour = Walls[Opposite->X].Shards[Opposite->Y];
                    if (Opposite->X == Side)
                    {
                        Wall.Shards[Index].Neighbours.Add(Opposite->Y);
                        Neighbour.Neighbours.Add(Index);
                    }
                    else
                    {
                        Wall.Shards[Index].SeamNeighbours.Add(*Opposite);
                        Neighbour.SeamNeighbours.Add(Here);
                    }
                    Edges.Remove(Edge);
                }
                else Edges.Add(Edge, Here);
            }
        }
    }
}

void UJXFractureRoom::ExtendAstralRegion(TArray<FIntPoint>& Region, TFunctionRef<bool(FIntPoint)> TryAdd) const
{
    for (int32 I = 0; I < Region.Num(); ++I)
    {
        const FIntPoint Current = Region[I];
        const FShard& Piece = Walls[Current.X].Shards[Current.Y];
        for (const int32 SameFace : Piece.Neighbours)
        {
            const FIntPoint Neighbour(Current.X, SameFace);
            if (TryAdd(Neighbour)) Region.Add(Neighbour);
        }
        for (const FIntPoint Seam : Piece.SeamNeighbours)
            if (TryAdd(Seam)) Region.Add(Seam);
    }
}

void UJXFractureRoom::FindUnsupportedAstralShards(TArray<FIntPoint>& Unsupported) const
{
    TSet<FIntPoint> Standing;
    TArray<FIntPoint> Anchored;
    for (int32 Side = 0; Side < UE_ARRAY_COUNT(Walls); ++Side)
    {
        const FWall& Wall = Walls[Side];
        for (int32 I = 0; I < Wall.Shards.Num(); ++I)
        {
            if (Wall.Shards[I].StartAt != Intact) continue;
            const FIntPoint Id(Side,I);
            const FVector* Corners = Wall.Rest.GetData() + I * 6;
            int32 FloorCorners = 0;
            for (int32 Corner = 0; Corner < 3; ++Corner)
                if (FMath::IsNearlyZero(Corners[Corner].Z)) ++FloorCorners;
            // The visual front, sides and roof share their load only along an
            // intact edge. The floor stays fixed and anchors the lower edges.
            if (FloorCorners == 2) Anchored.Add(Id);
            else Standing.Add(Id);
        }
    }
    ExtendAstralRegion(Anchored, [&](FIntPoint Id){ return Standing.Remove(Id) > 0; });
    Unsupported = Standing.Array();
}

void UJXFractureRoom::GetAstralFractureTopology(int32& TotalShards, int32& OpenComponents,
    int32& LargestOpening, int32& UnsupportedShards) const
{
    TotalShards = OpenComponents = LargestOpening = UnsupportedShards = 0;
    TSet<FIntPoint> Broken;
    for (int32 Side = 0; Side < UE_ARRAY_COUNT(Walls); ++Side)
    {
        const FWall& Wall = Walls[Side];
        TotalShards += Wall.Shards.Num();
        for (int32 I = 0; I < Wall.Shards.Num(); ++I)
            if (Wall.Shards[I].StartAt != Intact) Broken.Add(FIntPoint(Side, I));
    }
    while (!Broken.IsEmpty())
    {
        const FIntPoint Start = *Broken.CreateConstIterator();
        Broken.Remove(Start);
        TArray<FIntPoint> Region = { Start };
        ExtendAstralRegion(Region, [&](FIntPoint Id){ return Broken.Remove(Id) > 0; });
        ++OpenComponents;
        LargestOpening = FMath::Max(LargestOpening, Region.Num());
    }
    TArray<FIntPoint> Unsupported;
    FindUnsupportedAstralShards(Unsupported);
    UnsupportedShards = Unsupported.Num();
}

void UJXFractureRoom::ResetWalls()
{
    Clock = 0.;
    VictoryEndTime = -1.;
    ImpactShardCount = 0;
    SetComponentTickEnabled(false);
    if (!Surface) return;
    for (int32 Side = 0; Side < UE_ARRAY_COUNT(Walls); ++Side)
    {
        FWall& Wall = Walls[Side];
        if (Wall.Shards.IsEmpty()) continue;
        for (FShard& Piece : Wall.Shards)
        {
            Piece.StartAt = Intact;
            Piece.HitsRemaining = FMath::Clamp(ShardDurability, 1, 32);
        }
        Wall.Vertices = Wall.Rest;
        Wall.AnimatedNormals = Wall.Normals;
        Surface->UpdateMeshSection_LinearColor(Side, Wall.Rest, Wall.Normals, {}, {}, {});
        Surface->SetMeshSectionVisible(Side, true);
    }
}

void UJXFractureRoom::BeginVictoryReveal(FVector Eye)
{
    if (!Surface || VictoryEndTime >= 0. || Eye.ContainsNaN()) return;
    const FVector LocalEye = GetComponentTransform().InverseTransformPosition(Eye);
    const double TanHalfAngle = FMath::Tan(FMath::DegreesToRadians(
        static_cast<double>(FMath::Clamp(VictoryClearHalfAngle, 45.f, 89.f))));
    const double EdgeWidth = FMath::Clamp(static_cast<double>(VictoryEdgeWidthCm), 0., HalfSizeCm.X * .3);
    const double WaveSeconds = FMath::Clamp(static_cast<double>(VictoryRevealSeconds), .8, 5.) - PeelSeconds;
    FRandomStream Random(VictoryRevealSeed);
    VictoryEndTime = Clock;
    for (int32 Side = 0; Side < UE_ARRAY_COUNT(Walls); ++Side)
    {
        FWall& Wall = Walls[Side];
        for (int32 I = 0; I < Wall.Shards.Num(); ++I)
        {
            FShard& Piece = Wall.Shards[I];
            if(!CanFracture(Side) || Piece.Center.Z<MeasuredBottom)continue;
            // Rear pieces answer only to impacts; the winning reveal owns the front half.
            // The grid has an exact midline, so no triangle can extend into both halves.
            if (Piece.Center.X < 0.)
            {
                if (Piece.StartAt != Intact)
                    VictoryEndTime = FMath::Max(VictoryEndTime, Piece.StartAt + PeelSeconds);
                continue;
            }
            // Consume both draws even if gameplay already cleared this piece.
            const double EdgeRoll = Random.FRand();
            const double Stagger = Random.FRandRange(0.f, .065f);
            if (Piece.StartAt == Intact)
            {
                // An edge fragment must share a whole edge with a standing rear shard. Every
                // vertex must sit beyond the same vertical view-cone plane, at every pitch.
                // Remove every front roof triangle, including those sharing the rear roof seam.
                bool bCanRemain = (Side == 1 || Side == 3) && EdgeRoll < VictoryEdgeKeepChance;
                if (bCanRemain)
                {
                    int32 AttachedVertices = 0;
                    const double Sign = Side == 1 ? 1. : -1.;
                    for (int32 V = 0; V < 6; ++V)
                    {
                        const FVector& P = Wall.Rest[I * 6 + V];
                        if (V < 3 && FMath::IsNearlyZero(P.X)) ++AttachedVertices;
                        const FVector Relative = P - LocalEye;
                        bCanRemain &= P.X <= EdgeWidth &&
                            Sign * Relative.Y > FMath::Max(0., Relative.X) * TanHalfAngle + 3.;
                    }
                    bCanRemain &= AttachedVertices == 2 && Piece.Neighbours.ContainsByPredicate([&Wall](int32 N)
                    {
                        return Wall.Shards[N].StartAt == Intact && Wall.Shards[N].Center.X < 0.;
                    });
                }
                if (bCanRemain) continue;

                // Open the vista at eye height first, spread to the side returns, then peel
                // the overhead rows from the distant lintel back towards the protected roof.
                const double FromFront = FMath::Clamp(1. - Piece.Center.X / HalfSizeCm.X, 0., 1.);
                double Phase;
                if (Side == 0)
                    Phase = .3 * FMath::Abs(Piece.Center.Y) / HalfSizeCm.Y
                        + .12 * FMath::Abs(Piece.Center.Z - LocalEye.Z) / HeightCm;
                else if (Side == 4)
                    Phase = .53 + .40 * FromFront;
                else
                    Phase = .29 + .39 * FromFront;
                Piece.StartAt = Clock + WaveSeconds * FMath::Clamp(Phase + Stagger, 0., 1.);
            }
            VictoryEndTime = FMath::Max(VictoryEndTime, Piece.StartAt + PeelSeconds);
        }
    }
    if (VictoryEndTime > Clock) SetComponentTickEnabled(true);
}

void UJXFractureRoom::ClearRenderedShard(FWall& Wall, int32 Shard)
{
    FShard& Piece = Wall.Shards[Shard];
    Piece.HitsRemaining = 0;
    Piece.StartAt = Clock - PeelSeconds - .001;
    for (int32 Vertex = Shard * 6; Vertex < Shard * 6 + 6; ++Vertex)
        Wall.Vertices[Vertex] = Piece.Center;
}

bool UJXFractureRoom::FractureContact(int32 Side, int32 Shard, const FVector& LocalHit, const FBox* LocalPassage)
{
    FWall& Wall = Walls[Side];
    TArray<int32, TInlineAllocator<3>> Neighbours;
    for (int32 I : Wall.Shards[Shard].Neighbours)
        if (Wall.Shards[I].StartAt == Intact) Neighbours.Add(I);
    Neighbours.Sort([&](int32 A, int32 B)
    {
        return FVector::DistSquared(Wall.Shards[A].Center, LocalHit) < FVector::DistSquared(Wall.Shards[B].Center, LocalHit);
    });
    const int32 Count = FMath::Clamp(ShardsPerBlock - 1, 0, Neighbours.Num());
    int32 NewlyBroken = 0;
    bool bClearedRenderedPassage = false;
    if (LocalPassage) Wall.Shards[Shard].HitsRemaining = 1;
    const auto Damage = [&](int32 Index, double Delay)
    {
        FShard& Piece = Wall.Shards[Index];
        if(Piece.Center.Z<MeasuredBottom)return;
        if (--Piece.HitsRemaining > 0) return;
        Piece.StartAt = Clock + Delay;
        if (LocalPassage && (Index == Shard || Piece.Bounds.Intersect(*LocalPassage)))
        {
            // Collision opens immediately. Let the ball be seen through the same opening,
            // while fragments around its path still peel away normally.
            ClearRenderedShard(Wall, Index);
            bClearedRenderedPassage = true;
        }
        ++NewlyBroken;
    };
    Damage(Shard, 0.);
    for (int32 I = 0; I < Count; ++I) Damage(Neighbours[I], .035 * (I + 1));
    if (bClearedRenderedPassage)
        Surface->UpdateMeshSection_LinearColor(Side, Wall.Vertices, Wall.AnimatedNormals, {}, {}, {});
    ImpactShardCount += NewlyBroken;
    if (NewlyBroken > 0) SetComponentTickEnabled(true);
    return NewlyBroken > 0;
}

bool UJXFractureRoom::FractureAstralContact(int32 Side, int32 Shard, const FVector& LocalHit)
{
    FWall& Wall = Walls[Side];
    double TotalArea = 0.;
    for (const FShard& Piece : Wall.Shards) TotalArea += Piece.Area;
    const int32 CoarseColumns = Side == 1 || Side == 3 || Side == 4 ? 2 * SideColumns : Columns;
    const double TargetArea = TotalArea * (1.38 * ShardsPerBlock / (2. * CoarseColumns * Rows));
    TArray<int32, TInlineAllocator<24>> Frontier = { Shard };
    TBitArray<> Queued(false, Wall.Shards.Num());
    Queued[Shard] = true;
    int32 Broken = 0;
    double SelectedArea = 0.;
    double OpenedArea = 0.;
    while (!Frontier.IsEmpty() && SelectedArea < TargetArea)
    {
        int32 Closest = 0;
        for (int32 I = 1; I < Frontier.Num(); ++I)
            if (FVector::DistSquared(Wall.Shards[Frontier[I]].Center, LocalHit) <
                FVector::DistSquared(Wall.Shards[Frontier[Closest]].Center, LocalHit)) Closest = I;
        const int32 Current = Frontier[Closest];
        Frontier.RemoveAtSwap(Closest, 1, EAllowShrinking::No);
        FShard& Piece = Wall.Shards[Current];
        for (const int32 Next : Piece.Neighbours)
        {
            if (Queued[Next] || Wall.Shards[Next].Center.Z<MeasuredBottom || Wall.Shards[Next].StartAt != Intact) continue;
            Frontier.Add(Next);
            Queued[Next] = true;
        }
        SelectedArea += Piece.Area;
        if (--Piece.HitsRemaining > 0) continue;
        Piece.StartAt = Clock + .012 * FMath::Min(Broken, 8);
        OpenedArea += Piece.Area;
        ++Broken;
    }
    if (Broken == 0) return false;
    TArray<FIntPoint> Unsupported;
    FindUnsupportedAstralShards(Unsupported);
    for (const FIntPoint Id : Unsupported)
    {
        if(!CanFracture(Id.X) || Walls[Id.X].Shards[Id.Y].Center.Z<MeasuredBottom)continue;
        FShard& Piece = Walls[Id.X].Shards[Id.Y];
        Piece.HitsRemaining = 0;
        Piece.StartAt = Clock + .075;
    }
    ImpactShardCount += Broken + Unsupported.Num();
    SetComponentTickEnabled(true);
    UE_LOG(LogTemp, Display,
        TEXT("JX_ASTRAL_BREACH expand face=%d pieces=%d fraction=%.3f target=%.3f detached=%d"),
        Side, Broken, OpenedArea / TotalArea, TargetArea / TotalArea, Unsupported.Num());
    return true;
}

int32 UJXFractureRoom::GetStruckShardCount() const
{
    return ImpactShardCount;
}

bool UJXFractureRoom::FindStructureContact(const FVector& From, const FVector& To, float Radius,
    int32& Side, FVector& Point, float& Fraction, int32& HitShard) const
{
    Side = INDEX_NONE;
    Point = FVector::ZeroVector;
    HitShard = INDEX_NONE;
    Fraction = 1.f;
    if (!Surface || From.ContainsNaN() || To.ContainsNaN() ||
        !FMath::IsFinite(Radius) || Radius <= 0.f) return false;

    double BestTime = 2.;
    // The floor is the only permanent projectile blocker. Side/roof safety colliders limit
    // player movement independently of the actual holes in the room's visible structure.
    FBox Path(ForceInit);
    Path += From;
    Path += To;
    if (Floor && Path.ExpandBy(Radius).Intersect(Floor->Bounds.GetBox()))
    {
        FVector Corners[8];
        GetPanelCorners(*Floor, Corners);
        const FVector FloorLocal = Floor->GetComponentTransform().InverseTransformPosition(From);
        const bool bStartsInsideFloor = FloorLocal.GetAbsMax() <= 50.;
        double NearestSq = TNumericLimits<double>::Max();
        for (int32 J = 0; J < UE_ARRAY_COUNT(BoxFaces); J += 3)
        {
            const FVector& A = Corners[BoxFaces[J]];
            const FVector& B = Corners[BoxFaces[J+1]];
            const FVector& C = Corners[BoxFaces[J+2]];
            if (bStartsInsideFloor)
            {
                const FVector Closest = FMath::ClosestPointOnTriangleToPoint(From, A, B, C);
                const double Sq = FVector::DistSquared(Closest, From);
                if (Sq < NearestSq) { NearestSq = Sq; Point = Closest; }
                Side = 5;
                BestTime = 0.;
            }
            else if (SweepTriangle(From, To, Radius, A, B, C, BestTime, Point)) Side = 5;
        }
    }
    const double FloorTime = BestTime;
    const FVector FloorPoint = Point;
    const FTransform& Transform = Surface->GetComponentTransform();
    const FVector Start = Transform.InverseTransformPosition(From);
    const FVector End = Transform.InverseTransformPosition(To);
    FBox LocalPath(ForceInit);
    LocalPath += Start;
    LocalPath += End;
    // A sphere under nonuniform scale becomes an ellipsoid; use its local AABB only for
    // rejection, then solve the actual radius in world space for each surviving triangle.
    const FVector InverseScale = FTransform::GetSafeScaleReciprocal(Transform.GetScale3D()).GetAbs();
    LocalPath = LocalPath.ExpandBy(InverseScale * Radius);
    for (int32 I = 0; I < UE_ARRAY_COUNT(Walls); ++I)
    {
        if(!CanFracture(I))continue;
        const FWall& Wall = Walls[I];
        for (int32 Shard = 0; Shard < Wall.Shards.Num(); ++Shard)
        {
            const FShard& Piece = Wall.Shards[Shard];
            if (Piece.Center.Z<MeasuredBottom || BestTime == 0. || Piece.StartAt != Intact || !Piece.Bounds.Intersect(LocalPath)) continue;
            const FVector* Rest = Wall.Rest.GetData() + Shard * 6;
            if (Piece.Bounds.IsInsideOrOn(Start))
            {
                // A sweep may begin wholly inside a thick prism (particularly with a small
                // sphere). Treat the existing penetration as time zero, even without motion.
                const FVector Projected = Start - Outward[I] * FVector::DotProduct(Start - Rest[0], Outward[I]);
                if (FMath::ClosestPointOnTriangleToPoint(Projected, Rest[0], Rest[1], Rest[2]).Equals(Projected, 1.e-6))
                {
                    BestTime = 0.;
                    Point = Transform.TransformPosition(Projected);
                    HitShard = Shard;
                    Side = I;
                    continue;
                }
            }
            FVector V[6];
            for (int32 J = 0; J < 6; ++J)
                V[J] = Transform.TransformPosition(Rest[J]);
            for (int32 J = 0; J < UE_ARRAY_COUNT(PrismFaces); J += 3)
            {
                if (SweepTriangle(From, To, Radius, V[PrismFaces[J]], V[PrismFaces[J+1]],
                    V[PrismFaces[J+2]], BestTime, Point))
                {
                    Side = I;
                    HitShard = Shard;
                }
            }
        }
    }
    // Do not spend wall durability on an indistinguishable floor contact at the skirting.
    if (FloorTime <= 1. && (FloorTime - BestTime) * FVector::Distance(From, To) <= .001)
    {
        Side = 5;
        Point = FloorPoint;
        BestTime = FloorTime;
        HitShard = INDEX_NONE;
    }
    if (Side == INDEX_NONE) return false;
    Fraction = static_cast<float>(BestTime);
    // A caller may replay only up to the returned fraction. Round towards contact rather
    // than to a point just before it on a long path.
    if (static_cast<double>(Fraction) < BestTime) Fraction = std::nextafter(Fraction, 1.f);
    return true;
}

bool UJXFractureRoom::SweepStructure(const FVector& From, const FVector& To, float Radius,
    int32& Side, FVector& Point, float& Fraction) const
{
    int32 Shard;
    return FindStructureContact(From, To, Radius, Side, Point, Fraction, Shard);
}

bool UJXFractureRoom::FindClearOpening(const FVector& From, const FVector& To, float Radius, FVector& Waypoint) const
{
    Waypoint = FVector::ZeroVector;
    if (!Surface || From.ContainsNaN() || To.ContainsNaN() || From.Equals(To, UE_SMALL_NUMBER) ||
        !FMath::IsFinite(Radius) || Radius <= 0.f) return false;
    int32 Side;
    float Fraction;
    FVector Hit;
    if (!SweepStructure(From, To, Radius, Side, Hit, Fraction))
    {
        if (!TraceWallSegment(From, To, Side, Waypoint)) Waypoint = (From + To) * .5;
        return true;
    }
    struct FOpening { FVector Position; double DistanceSq; };
    TArray<FOpening, TInlineAllocator<64>> Candidates;
    const FTransform& Frame = Surface->GetComponentTransform();
    const FVector Observer = Frame.InverseTransformPosition(From);
    for (int32 Face = 0; Face < UE_ARRAY_COUNT(Walls); ++Face)
    {
        const FWall& Wall = Walls[Face];
        if (Wall.Shards.IsEmpty()) continue;
        // Only use the room face which this leg could enter from outside. A way around
        // the back of a wall is not an opening through it.
        if (FVector::DotProduct(Observer - Wall.Rest[0], Outward[Face]) < 0.) continue;
        const auto AddCandidate = [&](const FVector& Position)
        {
            const FVector World = Frame.TransformPosition(Position);
            Candidates.Add({World, FVector::DistSquared(World, Hit)});
        };
        for (int32 I = 0; I < Wall.Shards.Num(); ++I)
        {
            const FShard& Piece = Wall.Shards[I];
            if (Piece.StartAt == Intact) continue;
            AddCandidate(Piece.Center);
            // Where two adjoining pieces broke, the shared edge can clear a larger
            // sphere than the centre of either narrow triangle.
            for (int32 N : Piece.Neighbours)
            {
                if (N <= I || Wall.Shards[N].StartAt == Intact) continue;
                FVector EdgeSum = FVector::ZeroVector;
                for (int32 A = 0; A < 3; ++A)
                    for (int32 B = 0; B < 3; ++B)
                        if (Wall.Rest[I * 6 + A] == Wall.Rest[N * 6 + B]) EdgeSum += Wall.Rest[I * 6 + A];
                AddCandidate(EdgeSum * .5);
            }
        }
    }
    Candidates.Sort([](const FOpening& A, const FOpening& B) { return A.DistanceSq < B.DistanceSq; });
    for (const FOpening& Opening : Candidates)
    {
        if (SweepStructure(From, Opening.Position, Radius, Side, Hit, Fraction) ||
            SweepStructure(Opening.Position, To, Radius, Side, Hit, Fraction)) continue;
        Waypoint = Opening.Position;
        return true;
    }
    return false;
}

bool UJXFractureRoom::StrikeSegment(FVector From, FVector To, float Radius, int32& Side, FVector& Point,
    bool bClearPassage)
{
    int32 Shard;
    float Fraction;
    if (!FindStructureContact(From, To, Radius, Side, Point, Fraction, Shard) || Shard == INDEX_NONE) return false;
    const FTransform& Transform = Surface->GetComponentTransform();
    if(!CanFracture(Side) || (MeasuredFaces && ImpactShardCount==0 && Side!=0))return false;
    if (bAstralFractureEnabled && !bClearPassage)
        return FractureAstralContact(Side, Shard, Transform.InverseTransformPosition(Point));
    const FBox LocalPassage = bClearPassage ? LocalSweepBounds(Transform, From, To, Radius) : FBox(ForceInit);
    return FractureContact(Side, Shard, Transform.InverseTransformPosition(Point),
        bClearPassage ? &LocalPassage : nullptr);
}

int32 UJXFractureRoom::ClearWallRegion(int32 Side, const FBox& Region)
{
    if(!CanFracture(Side))return 0;
    FWall& Wall = Walls[Side];
    int32 Opened = 0;
    bool bDirty = false;
    for (int32 Shard = 0; Shard < Wall.Shards.Num(); ++Shard)
    {
        const FShard& Piece = Wall.Shards[Shard];
        if (Piece.Center.Z<MeasuredBottom || Piece.StartAt + PeelSeconds <= Clock || !Piece.Bounds.Intersect(Region)) continue;
        Opened += Piece.StartAt == Intact;
        ClearRenderedShard(Wall, Shard);
        bDirty = true;
    }
    if (bDirty)
        Surface->UpdateMeshSection_LinearColor(Side, Wall.Vertices, Wall.AnimatedNormals, {}, {}, {});
    ImpactShardCount += Opened;
    return Opened;
}

void UJXFractureRoom::OpenFrontView(int32& FrontOpened, int32& RoofOpened)
{
    FrontOpened = RoofOpened = 0;
    if (!Surface) return;
    const double FrontWidth = HalfSizeCm.Y * .52;
    FrontOpened = ClearWallRegion(0, FBox(FVector(HalfSizeCm.X - 1., -FrontWidth, HeightCm * .22),
        FVector(HalfSizeCm.X + 4., FrontWidth, HeightCm * .81)));
    const double RoofWidth = HalfSizeCm.Y * .46;
    RoofOpened = ClearWallRegion(4, FBox(FVector(HalfSizeCm.X * .13, -RoofWidth, HeightCm - 1.),
        FVector(HalfSizeCm.X * .84, RoofWidth, HeightCm + 1.)));
}

FIntPoint UJXFractureRoom::OpenAstralBreach(int32 Side, const FVector& WorldContact, uint32 RoundSeed, bool bAerial)
{
    if ((MeasuredFaces && Side!=0) || !Surface || !bAstralFractureEnabled || Side < 0 || Side >= UE_ARRAY_COUNT(Walls) ||
        Side == 2 || WorldContact.ContainsNaN()) return FIntPoint::ZeroValue;
    const FVector Hit = Surface->GetComponentTransform().InverseTransformPosition(WorldContact);
    if (Side != 0 && Hit.X < -1.) return FIntPoint::ZeroValue;
    const FIntVector StrikeCell(FMath::RoundToInt(Hit.X / 12.), FMath::RoundToInt(Hit.Y / 12.),
                                FMath::RoundToInt(Hit.Z / 12.));
    const uint32 Seed = HashCombineFast(RoundSeed, HashCombineFast(GetTypeHash(StrikeCell), GetTypeHash(Side)));
    FRandomStream Random(static_cast<int32>(Seed));
    const double Phase = Random.FRandRange(0., 2. * UE_PI);
    const double EyeY = FMath::Clamp(Hit.Y / HalfSizeCm.Y * .14, -.14, .14);
    const double EyeZ = .635 + FMath::Clamp((Hit.Z / HeightCm - .54) * .11, -.045, .045);
    const double RightReach = Random.FRandRange(.80, .98);
    const double LeftReach = Random.FRandRange(.79, .97);
    const double RoofReach = Random.FRandRange(.90, .99);
    const auto FrontHeight = [&](double Y)
    {
        return EyeZ + .034 * FMath::Sin(3.8 * Y + Phase) + .024 * FMath::Cos(7.3 * Y - Phase);
    };
    const auto FrontHalfWidth = [&](double Y)
    {
        return .166 + .075 * (1. - FMath::Square(Y)) + .016 * FMath::Sin(8.1 * Y + Phase);
    };
    const auto CrownCenter = [&](double Height)
    {
        return EyeY + .055 * FMath::Sin(Height * 6.2 + Phase);
    };
    // A shared rip curve spans the front and folds a short distance around both
    // corners. Its rising middle reaches the roof through the same grid seam.
    const auto InOpening = [&](int32 Face, const FVector& Position)
    {
        const double Y = Position.Y / HalfSizeCm.Y;
        const double Z = Position.Z / HeightCm;
        const double Depth = 1. - Position.X / HalfSizeCm.X;
        const double Ragged = .012 * FMath::Sin(Y * 28. + Z * 21. + Depth * 13. + Phase);
        // All playable stages share the high opening. Carve a
        // continuous upper opening with the same seam/unsupported-shard pass.
        if (bAerial)
        {
            // A seated player may be looking almost level with the old sill.
            // Use the locked opening eye, never the current camera pose.
            const double Base=MeasuredFaces?FMath::Clamp((BreakEyeCm-62.)/HeightCm,.14,.34):.34;
            const double Rim=Base+.039*FMath::Sin(7.*Y+6.*Depth+Phase)+Ragged;
            if (Face==0)
            {
                if (!MeasuredFaces || bTrialEnclosure) return Z>Rim;
                // Keep the real outer boundary intact. Break the silhouette
                // inside the measured wall rather than exposing its quad.
                const double Edge=FMath::Pow(FMath::Abs(Y),4.);
                const double Torn=.031*FMath::Sin(14.*Y+Phase)+Ragged;
                const double Top=1.-.13*Edge+Torn;
                const double Reach=.96+.05*FMath::Sin(18.*Z+Phase)+Ragged;
                return Z>Rim+.13*Edge && Z<Top && FMath::Abs(Y)<Reach;
            }
            const double Reach=Face==4?.88:.81;
            if (Depth<Reach+.045*FMath::Sin(9.*(Face==4?Y:Z)+Phase)+Ragged && (Face==4 || Z>Rim)) return true;
        }
        if (Face == 0)
        {
            if (FMath::Abs(Z - FrontHeight(Y)) < FrontHalfWidth(Y) + Ragged) return true;
            const double CrownWidth = .30 + .09 * (1. - Z) + .033 * FMath::Sin(12. * Z + Phase);
            return Z > FrontHeight(Y) && FMath::Abs(Y - CrownCenter(Z)) < CrownWidth + Ragged;
        }
        if (Face == 4)
        {
            const double Spread = Depth / RoofReach;
            if (Spread >= 1.) return false;
            const double Sweep = (1. - FMath::Square(Spread)) * (.44 + .028 * FMath::Sin(8. * Spread + Phase));
            return FMath::Abs(Y - CrownCenter(1.) - .10 * Spread * FMath::Sin(7. * Spread + Phase)) < Sweep + Ragged;
        }
        const double Edge = Face == 1 ? 1. : -1.;
        const double Reach = Face == 1 ? RightReach : LeftReach;
        const double Spread = Depth / Reach;
        if (Spread >= 1.) return false;
        const double TurnHeight = FrontHeight(Edge) + .09 * Spread * FMath::Sin(3.6 * Spread + Edge * Phase);
        const double Width = (1. - FMath::Square(Spread)) * FrontHalfWidth(Edge);
        return FMath::Abs(Z - TurnHeight) < Width + Ragged;
    };

    TSet<FIntPoint> Candidate;
    FIntPoint Start(INDEX_NONE, INDEX_NONE);
    double Closest = TNumericLimits<double>::Max();
    const FVector FrontCenter(HalfSizeCm.X, EyeY * HalfSizeCm.Y, EyeZ * HeightCm);
    for (const int32 Face : { 0, 1, 3, 4 })
    {
        if(!CanFracture(Face))continue;
        const FWall& Wall = Walls[Face];
        for (int32 I = 0; I < Wall.Shards.Num(); ++I)
        {
            const FShard& Piece = Wall.Shards[I];
            if (Piece.Center.Z<MeasuredBottom || Piece.StartAt != Intact || !InOpening(Face, Piece.Center)) continue;
            const FIntPoint Id(Face, I);
            Candidate.Add(Id);
            const double Distance = FVector::DistSquared(FrontCenter, Piece.Center);
            if (Face == 0 && Distance < Closest)
            {
                Start = Id;
                Closest = Distance;
            }
        }
    }
    if (Start.X == INDEX_NONE) return FIntPoint::ZeroValue;
    TArray<FIntPoint> Opening = { Start };
    Candidate.Remove(Start);
    ExtendAstralRegion(Opening, [&](FIntPoint Id){ return Candidate.Remove(Id) > 0; });

    // If the punch hit outside the main rip, join the visible impact along a
    // short chain on that surface. A remote hit never leaves a separate pinhole.
    const FWall& ContactWall = Walls[Side];
    int32 ContactShard = INDEX_NONE;
    double ClosestContact = TNumericLimits<double>::Max();
    for (int32 I = 0; I < ContactWall.Shards.Num(); ++I)
    {
        if (ContactWall.Shards[I].Center.Z<MeasuredBottom || ContactWall.Shards[I].StartAt != Intact) continue;
        const FVector* Triangle = ContactWall.Rest.GetData() + I * 6;
        const FVector ClosestPoint = FMath::ClosestPointOnTriangleToPoint(Hit, Triangle[0], Triangle[1], Triangle[2]);
        const double Gap = FVector::DistSquared(Hit, ClosestPoint);
        if (Gap < ClosestContact)
        {
            ContactShard = I;
            ClosestContact = Gap;
        }
    }
    if (ContactShard != INDEX_NONE && !Opening.Contains(FIntPoint(Side, ContactShard)))
    {
        TSet<int32> AtEdge;
        for (const FIntPoint Id : Opening)
            if (Id.X == Side) AtEdge.Add(Id.Y);
        TArray<int32> Parent;
        Parent.Init(INDEX_NONE, ContactWall.Shards.Num());
        TArray<int32> Search = { ContactShard };
        Parent[ContactShard] = ContactShard;
        for (int32 I = 0; I < Search.Num(); ++I)
        {
            const int32 Current = Search[I];
            if (AtEdge.Contains(Current))
            {
                TArray<FIntPoint, TInlineAllocator<5>> Trail;
                for (int32 From = Current; From != ContactShard && Trail.Num() < 5;)
                {
                    From = Parent[From];
                    Trail.Emplace(Side, From);
                }
                if (Trail.Num() < 5) Opening.Append(Trail);
                break;
            }
            for (const int32 Next : ContactWall.Shards[Current].Neighbours)
            {
                if (Parent[Next] != INDEX_NONE || ContactWall.Shards[Next].Center.Z<MeasuredBottom || ContactWall.Shards[Next].StartAt != Intact ||
                    (Side != 0 && ContactWall.Shards[Next].Center.X < 0.)) continue;
                Parent[Next] = Current;
                Search.Add(Next);
            }
        }
    }

    int32 Pieces[UE_ARRAY_COUNT(Walls)] = {};
    const auto Drop = [&](const FIntPoint Id)
    {
        ++Pieces[Id.X];
        FShard& Piece=Walls[Id.X].Shards[Id.Y];
        const double Radius=FVector::Distance(Piece.Center,Hit);
        if (MeasuredFaces && bAerial && Radius>64. && (Id.X!=Side || Id.Y!=ContactShard))
        {
            // Open the centre immediately. Let the existing animated shards
            // peel outwards across the remaining passthrough mesh.
            Piece.StartAt=Clock+FMath::Min(.28,(Radius-64.)/1050.);
            Piece.HitsRemaining=0;
        }
        else ClearRenderedShard(Walls[Id.X], Id.Y);
    };
    for (const FIntPoint Id : Opening) Drop(Id);
    TArray<FIntPoint> Unsupported;
    FindUnsupportedAstralShards(Unsupported);
    for (const FIntPoint Id : Unsupported) if(CanFracture(Id.X) && Walls[Id.X].Shards[Id.Y].Center.Z>=MeasuredBottom)Drop(Id);
    int32 WallsOpened = 0;
    for (int32 Face = 0; Face < UE_ARRAY_COUNT(Walls); ++Face)
    {
        if (Pieces[Face] == 0) continue;
        FWall& Wall = Walls[Face];
        Surface->UpdateMeshSection_LinearColor(Face, Wall.Vertices, Wall.AnimatedNormals, {}, {}, {});
        if (Face != 4) WallsOpened += Pieces[Face];
    }
    ImpactShardCount += WallsOpened + Pieces[4];
    if(MeasuredFaces && bAerial)
    {
        SetComponentTickEnabled(true);
        UE_LOG(LogTemp,Display,TEXT("JX_FRONT breach enclosure=%d eyeCm=%.1f front=%d right=%d left=%d roof=%d rear=%d"),
            int32(bTrialEnclosure),BreakEyeCm,Pieces[0],Pieces[1],Pieces[3],Pieces[4],Pieces[2]);
    }
    int32 TotalShards, OpenComponents, LargestOpening, UnsupportedShards;
    GetAstralFractureTopology(TotalShards, OpenComponents, LargestOpening, UnsupportedShards);
    UE_LOG(LogTemp, Display,
        TEXT("JX_ASTRAL_BREACH pattern seed=%u impact=%d front=%d/%.3f right=%d/%.3f left=%d/%.3f roof=%d/%.3f rear=%.3f boundaries=%d total=%d openComponents=%d largest=%d unsupported=%d"),
        Seed, Side, Pieces[0], GetOpenFraction(0), Pieces[1], GetOpenFraction(1), Pieces[3], GetOpenFraction(3),
        Pieces[4], GetOpenFraction(4), GetOpenFraction(2), GetProtectedOpenCount(), TotalShards, OpenComponents,
        LargestOpening, UnsupportedShards);
    return FIntPoint(WallsOpened, Pieces[4]);
}

void UJXFractureRoom::ClearDetachedFlightPath(const FVector& From, const FVector& To, float Radius)
{
    if (!Surface) return;
    const FBox Path = LocalSweepBounds(Surface->GetComponentTransform(), From, To, Radius);
    for (int32 Side : {0, 1, 3, 4})
    {
        FWall& Wall = Walls[Side];
        bool bDirty = false;
        for (int32 Shard = 0; Shard < Wall.Shards.Num(); ++Shard)
        {
            const FShard& Piece = Wall.Shards[Shard];
            if (Piece.StartAt == Intact || Piece.StartAt + PeelSeconds <= Clock) continue;
            const FBox Rendered(Wall.Vertices.GetData() + Shard * 6, 6);
            if (!Path.Intersect(Rendered)) continue;
            ClearRenderedShard(Wall, Shard);
            bDirty = true;
        }
        if (bDirty)
            Surface->UpdateMeshSection_LinearColor(Side, Wall.Vertices, Wall.AnimatedNormals, {}, {}, {});
    }
}

float UJXFractureRoom::GetOpenFraction(int32 Side) const
{
    double Open = 0., Total = 0.;
    for (int32 I = 0; I < UE_ARRAY_COUNT(Walls); ++I)
    {
        if (Side != INDEX_NONE && Side != I) continue;
        for (const FShard& Piece : Walls[I].Shards)
        {
            Total += Piece.Area;
            if (Piece.StartAt + PeelSeconds <= Clock) Open += Piece.Area;
        }
    }
    return Total > 0. ? static_cast<float>(Open / Total) : 0.f;
}

float UJXFractureRoom::GetPlayableOpenFraction() const
{
    return GetOpenFraction(INDEX_NONE);
}

int32 UJXFractureRoom::GetProtectedOpenCount() const
{
    if (!Surface) return 0;
    const auto MissingBoundary = [](const UPrimitiveComponent* Part)
    {
        return !IsValid(Part) || !Part->IsRegistered() || Part->GetCollisionEnabled() == ECollisionEnabled::NoCollision;
    };
    const bool FloorLost = MissingBoundary(Floor.Get()) || !Floor->IsVisible() || Floor->bHiddenInGame;
    int32 Count = FloorLost + MissingBoundary(Ceiling.Get()) + FMath::Max(0, 4 - SafetyBoundaries.Num());
    for (const UBoxComponent* Part : SafetyBoundaries) Count += MissingBoundary(Part);
    return Count;
}

bool UJXFractureRoom::TraceWallSegment(const FVector& From, const FVector& To, int32& Side, FVector& Hit) const
{
    Side = INDEX_NONE;
    Hit = FVector::ZeroVector;
    if (From.ContainsNaN() || To.ContainsNaN()) return false;
    const FVector Start = GetComponentTransform().InverseTransformPosition(From);
    const FVector End = GetComponentTransform().InverseTransformPosition(To);
    const FVector Delta = End - Start;
    double Nearest = 2.;
    constexpr double Tolerance = .01;
    for (int32 I = 0; I <= 4; ++I)
    {
        if(!CanFracture(I))continue;
        const FVector Normal = I == 4 ? FVector::UpVector : Outward[I];
        const double Plane = I == 4 ? HeightCm : (I % 2 == 0 ? HalfSizeCm.X : HalfSizeCm.Y);
        const double Speed = FVector::DotProduct(Delta, Normal);
        if (FMath::Abs(Speed) <= UE_SMALL_NUMBER) continue;
        const double T = (Plane - FVector::DotProduct(Start, Normal)) / Speed;
        if (T < 0. || T > 1. || T >= Nearest) continue;
        const FVector Point = Start + Delta * T;
        if (FMath::Abs(Point.X) > HalfSizeCm.X + Tolerance || FMath::Abs(Point.Y) > HalfSizeCm.Y + Tolerance ||
            Point.Z < -Tolerance || Point.Z > HeightCm + Tolerance) continue;
        Nearest = T;
        Side = I;
        Hit = GetComponentTransform().TransformPosition(Point);
    }
    return Side != INDEX_NONE;
}

bool UJXFractureRoom::TraceVisibleRoom(const FVector& From, const FVector& To, int32& Side, FVector& Hit) const
{
    Side = INDEX_NONE;
    Hit = FVector::ZeroVector;
    if (!Surface || From.ContainsNaN() || To.ContainsNaN() || From.Equals(To, UE_SMALL_NUMBER)) return false;
    double BestDistanceSq = TNumericLimits<double>::Max();
    const auto CheckTriangle = [&](int32 Face, const FVector& A, const FVector& B, const FVector& C)
    {
        FVector Point, Normal;
        if (!FMath::SegmentTriangleIntersection(From, To, A, B, C, Point, Normal)) return;
        const double DistanceSq = FVector::DistSquared(From, Point);
        if (DistanceSq >= BestDistanceSq) return;
        BestDistanceSq = DistanceSq;
        Side = Face;
        Hit = Point;
    };
    // Query the vertices and visibility actually submitted to the procedural mesh, including
    // moving pieces. Inferring openness from fracture counts would miss a hanging roof panel.
    if (Surface->IsVisible() && !Surface->bHiddenInGame)
    {
        const FTransform& Transform = Surface->GetComponentTransform();
        for (int32 I = 0; I < UE_ARRAY_COUNT(Walls); ++I)
        {
            const FProcMeshSection* Section = Surface->GetProcMeshSection(I);
            if (!Section || !Section->bSectionVisible) continue;
            const auto& Indices = Section->ProcIndexBuffer;
            const auto& Vertices = Section->ProcVertexBuffer;
            for (int32 J = 0; J + 2 < Indices.Num(); J += 3)
                CheckTriangle(I, Transform.TransformPosition(Vertices[Indices[J]].Position),
                    Transform.TransformPosition(Vertices[Indices[J + 1]].Position),
                    Transform.TransformPosition(Vertices[Indices[J + 2]].Position));
        }
    }
    const auto CheckPanel = [&](const UStaticMeshComponent* Panel, int32 Face)
    {
        if (!IsValid(Panel) || !Panel->IsVisible() || Panel->bHiddenInGame) return;
        FVector Corners[8];
        GetPanelCorners(*Panel, Corners);
        for (int32 J = 0; J < UE_ARRAY_COUNT(BoxFaces); J += 3)
            CheckTriangle(Face, Corners[BoxFaces[J]], Corners[BoxFaces[J + 1]], Corners[BoxFaces[J + 2]]);
    };
    CheckPanel(Floor, 5);
    CheckPanel(Ceiling, 4);
    return Side != INDEX_NONE;
}

void UJXFractureRoom::TickComponent(float DeltaTime, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(DeltaTime, Type, Tick);
    if (!Surface) return;
    const double Previous = Clock;
    Clock += DeltaTime;
    bool bPending = false;
    for (int32 Side = 0; Side < UE_ARRAY_COUNT(Walls); ++Side)
    {
        FWall& Wall = Walls[Side];
        bool bDirty = false;
        int32 Gone = 0;
        for (int32 I = 0; I < Wall.Shards.Num(); ++I)
        {
            const FShard& Piece = Wall.Shards[I];
            if (Piece.StartAt == Intact) continue;
            const double End = Piece.StartAt + PeelSeconds;
            bPending |= Clock < End;
            Gone += Clock >= End;
            if (Clock < Piece.StartAt || Previous >= End) continue;
            bDirty = true;
            const double T = FMath::Clamp((Clock - Piece.StartAt) / PeelSeconds, 0., 1.);
            const double Peel = FMath::Clamp((T - .16) / .84, 0., 1.);
            const double Scale = (1. - .045 * FMath::Min(1., T / .16)) * (1. - Peel * Peel);
            const FVector Offset = Outward[Side] * (32. * Peel)
                + FVector::UpVector * (14. * Peel - 63. * Peel * Peel);
            const FQuat Turn(Along(Side), Peel * (I % 2 == 0 ? 1.25 : -.95));
            for (int32 J = I * 6; J < I * 6 + 6; ++J)
            {
                Wall.Vertices[J] = Piece.Center + Offset + Turn.RotateVector((Wall.Rest[J] - Piece.Center) * Scale);
                Wall.AnimatedNormals[J] = Turn.RotateVector(Wall.Normals[J]);
            }
        }
        if (bDirty)
        {
            Surface->UpdateMeshSection_LinearColor(Side, Wall.Vertices, Wall.AnimatedNormals, {}, {}, {});
            Surface->SetMeshSectionVisible(Side, Gone < Wall.Shards.Num());
        }
    }
    SetComponentTickEnabled(bPending);
}
