#include "JXAstralGroundSurface.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "StaticMeshResources.h"

namespace
{
constexpr double BinWidthCm = 180.;
constexpr double CoplanarToleranceCm = .15;
constexpr double MaximumTreadStepCm = 25.;

FIntPoint BinFor(double X, double Y)
{
    return FIntPoint(FMath::FloorToInt(X / BinWidthCm), FMath::FloorToInt(Y / BinWidthCm));
}

bool ClassifySurface(const AActor& Actor, EJXAstralSurfaceKind& Kind)
{
    if (Actor.ActorHasTag(TEXT("JX_AstralDais"))) Kind = EJXAstralSurfaceKind::Dais;
    else if (Actor.ActorHasTag(TEXT("JX_AstralGround3"))) Kind = EJXAstralSurfaceKind::Ground3;
    else if (Actor.ActorHasTag(TEXT("JX_AstralGround2"))) Kind = EJXAstralSurfaceKind::Ground2;
    else if (Actor.ActorHasTag(TEXT("JX_AstralGround1"))) Kind = EJXAstralSurfaceKind::Ground1;
    else if (Actor.ActorHasTag(TEXT("JX_AstralApproach"))) Kind = EJXAstralSurfaceKind::Approach;
    else return false;
    return true;
}

bool SharesStep(EJXAstralSurfaceKind A, EJXAstralSurfaceKind B)
{
    if (A == B) return true;
    const auto IsOpening = [](EJXAstralSurfaceKind Kind)
    {
        return Kind == EJXAstralSurfaceKind::Ground1 || Kind == EJXAstralSurfaceKind::Dais || Kind == EJXAstralSurfaceKind::Approach;
    };
    return IsOpening(A) && IsOpening(B);
}
}

void FJXAstralGroundSurface::AddTriangle(const FVector& A, const FVector& B, const FVector& C, double Winding)
{
    const FVector AB = B-A, AC = C-A;
    const FVector N = FVector::CrossProduct(AB,AC);
    if (N.Z*Winding <= UE_DOUBLE_SMALL_NUMBER || FMath::Square(N.Z) < N.SizeSquared()*.5) return;
    const int32 Id = Triangles.Add({A, AB, AC, 1./N.Z});
    if (bSimpleBox) return;
    const FIntPoint First = BinFor(FMath::Min3(A.X,B.X,C.X), FMath::Min3(A.Y,B.Y,C.Y));
    const FIntPoint Last = BinFor(FMath::Max3(A.X,B.X,C.X), FMath::Max3(A.Y,B.Y,C.Y));
    for (int32 X=First.X; X<=Last.X; ++X)
        for (int32 Y=First.Y; Y<=Last.Y; ++Y)
            TriangleBins.FindOrAdd(FIntPoint(X,Y)).Add(Id);
}

bool FJXAstralGroundSurface::BuildMesh(const UStaticMeshComponent& Component)
{
    const UStaticMesh* Mesh = Component.GetStaticMesh();
    if (!Mesh) return false;
    const FTransform World = Component.GetComponentTransform();
    Bounds = Mesh->GetBoundingBox().TransformBy(World);
    const double Mirrored = World.GetDeterminant() < 0. ? -1. : 1.;
    // The engine Cube is a true box and its CPU render buffers can be stripped in cooked games.
    // Reconstruct its actual six faces, including tilt, negative and nonuniform scale.
    bSimpleBox = Mesh->GetPathName() == TEXT("/Engine/BasicShapes/Cube.Cube");
    if (bSimpleBox)
    {
        const FBox Box = Mesh->GetBoundingBox();
        FVector Vertices[8];
        for (int32 I=0; I<8; ++I)
            Vertices[I] = World.TransformPosition(FVector((I&1)?Box.Max.X:Box.Min.X,(I&2)?Box.Max.Y:Box.Min.Y,(I&4)?Box.Max.Z:Box.Min.Z));
        static constexpr int32 Quads[6][4] = {{4,5,7,6},{0,2,3,1},{0,1,5,4},{2,6,7,3},{0,4,6,2},{1,3,7,5}};
        for (const auto& Q : Quads)
        {
            AddTriangle(Vertices[Q[0]],Vertices[Q[1]],Vertices[Q[2]],Mirrored);
            AddTriangle(Vertices[Q[0]],Vertices[Q[2]],Vertices[Q[3]],Mirrored);
        }
        return !Triangles.IsEmpty();
    }
    const FStaticMeshRenderData* Render = Mesh->GetRenderData();
    if (!Render || Render->LODResources.IsEmpty()) return false;
    const FStaticMeshLODResources& Lod = Render->LODResources[0];
    const auto& Vertices = Lod.VertexBuffers.PositionVertexBuffer;
    if (!Vertices.GetVertexData() || !Lod.IndexBuffer.GetAllowCPUAccess()) return false;
    const FIndexArrayView Indices = Lod.IndexBuffer.GetArrayView();
    if (!Indices.Num()) return false;
    TArray<FVector> WorldVertices;
    WorldVertices.Reserve(Vertices.GetNumVertices());
    for (uint32 I=0; I<Vertices.GetNumVertices(); ++I)
        WorldVertices.Add(World.TransformPosition(FVector(Vertices.VertexPosition(I))));
    for (int32 I=0; I+2<Indices.Num(); I+=3)
    {
        const uint32 A=Indices[I], B=Indices[I+1], C=Indices[I+2];
        if (A>=Vertices.GetNumVertices() || B>=Vertices.GetNumVertices() || C>=Vertices.GetNumVertices()) continue;
        // Imported static-mesh triangles use clockwise front faces.
        AddTriangle(WorldVertices[A], WorldVertices[B], WorldVertices[C], -Mirrored);
    }
    return !Triangles.IsEmpty();
}

bool FJXAstralGroundSurface::HeightAt(FVector2D XY, double& Z) const
{
    if (XY.X < Bounds.Min.X || XY.X > Bounds.Max.X || XY.Y < Bounds.Min.Y || XY.Y > Bounds.Max.Y) return false;
    double Highest = -TNumericLimits<double>::Max();
    const auto Test = [&](const FTriangle& T)
    {
        const double X=XY.X-T.A.X, Y=XY.Y-T.A.Y;
        const double U=(X*T.AC.Y-Y*T.AC.X)*T.InverseDeterminant;
        const double V=(T.AB.X*Y-T.AB.Y*X)*T.InverseDeterminant;
        if (U>=-1.e-7 && V>=-1.e-7 && U+V<=1.+1.e-7)
            Highest = FMath::Max(Highest,T.A.Z+U*T.AB.Z+V*T.AC.Z);
    };
    if (bSimpleBox) for (const FTriangle& T : Triangles) Test(T);
    else if (const TArray<int32>* Bin = TriangleBins.Find(BinFor(XY.X,XY.Y)))
        for (int32 Id : *Bin) Test(Triangles[Id]);
    if (Highest == -TNumericLimits<double>::Max()) return false;
    Z = Highest;
    return true;
}

bool FJXAstralGroundSurfaces::Build(ULevel* Level)
{
    Surfaces.Reset();
    Decks.Reset();
    if (!Level) return false;
    TSet<const UMaterialInterface*> FloorMaterials;
    TArray<const UStaticMeshComponent*> Candidates;
    for (AActor* Actor : Level->Actors)
    {
        if (!IsValid(Actor) || Actor->IsHidden() || Actor->ActorHasTag(TEXT("JX_PreviewReality"))) continue;
        EJXAstralSurfaceKind Kind = EJXAstralSurfaceKind::Ground1;
        const bool bTagged = ClassifySurface(*Actor, Kind);
        FName Name = Actor->GetFName();
        for (FName Tag : Actor->Tags)
        {
            FString StableName = Tag.ToString();
            if (StableName.RemoveFromStart(TEXT("JX_AstralName_"))) { Name = FName(*StableName); break; }
        }
        for (const UStaticMeshComponent* Comp : TInlineComponentArray<UStaticMeshComponent*>(Actor))
        {
            if (!Comp || !Comp->GetStaticMesh() || !Comp->IsVisible() || Comp->bHiddenInGame ||
                Comp->bVisibleInSceneCaptureOnly || !Comp->bRenderInMainPass) continue;
            if (!bTagged)
            {
                if (Comp->GetStaticMesh()->GetPathName() == TEXT("/Engine/BasicShapes/Cube.Cube"))
                    Candidates.Add(Comp);
                continue;
            }
            FJXAstralGroundSurface& New = Surfaces.AddDefaulted_GetRef();
            New.Name=Name;
            New.Kind=Kind;
            if (!New.BuildMesh(*Comp))
            {
                UE_LOG(LogTemp,Error,TEXT("JX_ASTRAL groundGeometryUnavailable actor=%s mesh=%s"),*Name.ToString(),*Comp->GetStaticMesh()->GetPathName());
                Surfaces.Pop();
            }
            else if (Kind==EJXAstralSurfaceKind::Ground1 && Comp->GetMaterial(0))
                FloorMaterials.Add(Comp->GetMaterial(0));
        }
    }
    // The broad basal Cube in OutdoorAstral has no route tag. Its visible top
    // covers Cube40 by ~66 cm. Keep the existing tagged footprint and jumps,
    // and only adopt a visible deck intersecting the same arena floor material.
    for (const UStaticMeshComponent* Comp : Candidates)
    {
        if (!FloorMaterials.Contains(Comp->GetMaterial(0))) continue;
        FJXAstralGroundSurface Deck;
        if (!Deck.BuildMesh(*Comp)) continue;
        const bool bCoversRoute=Surfaces.ContainsByPredicate([&Deck](const FJXAstralGroundSurface& Tile)
        {
            return Tile.Kind==EJXAstralSurfaceKind::Ground1 && Deck.Bounds.Intersect(Tile.Bounds) &&
                Deck.Bounds.Max.Z>Tile.Bounds.Max.Z+CoplanarToleranceCm;
        });
        if (!bCoversRoute) continue;
        Deck.Name=Comp->GetOwner()->GetFName();
        UE_LOG(LogTemp,Display,TEXT("JX_GROUND deck actor=%s bounds=%s"),*Deck.Name.ToString(),*Deck.Bounds.ToString());
        Decks.Add(MoveTemp(Deck));
    }
    UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL groundGeometry count=%d level=%s"),Surfaces.Num(),*Level->GetPathName());
    return !Surfaces.IsEmpty();
}

int32 FJXAstralGroundSurfaces::IndexOf(FName Name) const
{
    return Surfaces.IndexOfByPredicate([Name](const FJXAstralGroundSurface& S){ return S.Name==Name; });
}

int32 FJXAstralGroundSurfaces::TopAt(FVector2D XY, double& Z) const
{
    int32 Best=INDEX_NONE;
    for (int32 I=0; I<Surfaces.Num(); ++I)
    {
        const FJXAstralGroundSurface& S=Surfaces[I];
        double Height;
        if (!S.HeightAt(XY,Height)) continue;
        const bool bSamePlane = Best!=INDEX_NONE && FMath::Abs(Height-Z)<=CoplanarToleranceCm;
        if (Best==INDEX_NONE || Height>Z+CoplanarToleranceCm || (bSamePlane && S.Kind==EJXAstralSurfaceKind::Ground3))
        { Best=I; Z=Height; }
    }
    if (Best!=INDEX_NONE && Surfaces[Best].Kind==EJXAstralSurfaceKind::Ground1)
    {
        for (const FJXAstralGroundSurface& Deck : Decks)
        {
            double Height;
            if (Deck.HeightAt(XY,Height)) Z=FMath::Max(Z,Height);
        }
    }
    return Best;
}

bool FJXAstralGroundSurfaces::SupportAt(int32 Index, FVector2D XY, double& Z, double FootMargin) const
{
    if (!Surfaces.IsValidIndex(Index)) return false;
    const FJXAstralGroundSurface& S = Surfaces[Index];
    if (S.Kind==EJXAstralSurfaceKind::Ground3 || !S.HeightAt(XY,Z)) return false;
    double Highest=0.;
    const int32 Top=TopAt(XY,Highest);
    if (Top==INDEX_NONE || Surfaces[Top].Kind==EJXAstralSurfaceKind::Ground3 ||
        (Top!=Index && Highest>Z+CoplanarToleranceCm)) return false;
    Z=Highest;
    if (FootMargin<=0.) return true;
    constexpr double D=.7071067811865475;
    const FVector2D Directions[]={{1,0},{-1,0},{0,1},{0,-1},{D,D},{D,-D},{-D,D},{-D,-D}};
    for (const FVector2D& Dir : Directions)
    {
        double EdgeZ=0.;
        const int32 Edge=TopAt(XY+Dir*FootMargin,EdgeZ);
        if (Edge==INDEX_NONE || !SharesStep(S.Kind,Surfaces[Edge].Kind) || FMath::Abs(EdgeZ-Z)>MaximumTreadStepCm) return false;
    }
    return true;
}
