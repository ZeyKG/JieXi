#pragma once

#include "CoreMinimal.h"

class ULevel;
class UStaticMeshComponent;

enum class EJXAstralSurfaceKind : uint8 { Ground1, Ground2, Ground3, Approach, Dais };

struct FJXAstralGroundSurface
{
    FName Name;
    EJXAstralSurfaceKind Kind = EJXAstralSurfaceKind::Ground1;
    FBox Bounds{ForceInit};

    // Highest upward-facing walkable triangle belonging to this component at this world XY.
    bool HeightAt(FVector2D XY, double& Z) const;

private:
    friend class AJXAstralSceneTransition;
    friend struct FJXAstralGroundSurfaces;
    struct FTriangle
    {
        FVector A, AB, AC;
        double InverseDeterminant;
    };
    TArray<FTriangle> Triangles;
    TMap<FIntPoint,TArray<int32>> TriangleBins;
    bool bSimpleBox = false;
    bool BuildMesh(const UStaticMeshComponent& Component);
    void AddTriangle(const FVector& A, const FVector& B, const FVector& C, double Winding);
};

struct FJXAstralGroundSurfaces
{
    TArray<FJXAstralGroundSurface> Surfaces;
    // Rendered arena slabs that cover some route tiles but do not grant navigation.
    TArray<FJXAstralGroundSurface> Decks;
    bool Build(ULevel* Level);
    int32 IndexOf(FName Name) const;
    int32 TopAt(FVector2D XY, double& Z) const;
    // Checks real exposure, including overlapping higher platforms and Ground3 obstacles.
    // Optional rim samples accept touching same-group treads within one stair riser.
    bool SupportAt(int32 Index, FVector2D XY, double& Z, double FootMargin = 0.) const;
};
