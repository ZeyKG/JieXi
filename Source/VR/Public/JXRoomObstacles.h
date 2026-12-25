#pragma once

#include "CoreMinimal.h"
#include "JXRoomGeometry.h"

class AActor;
class UStaticMeshComponent;

/** Lit, non-colliding representations of measured room obstacles. */
class VR_API FJXRoomObstacles
{
public:
    // Opposite ground/top corners mark a box. Two similarly high endpoints mark a wall.
    bool AddBox(AActor& Owner, const FTransform& TrackingToWorld, const FVector& CornerAWorld,
        const FVector& CornerBWorld, const FVector& FloorPointWorld);
    void SetVisible(bool bVisible, bool bPreviewLast = false);
    bool RemoveLast();
    void Clear();
    bool ReplaceScanned(AActor& Owner, const FTransform& TrackingToWorld, TConstArrayView<FJXScannedBox> Boxes);
    void ClearScanned();
    int32 Num() const { return Meshes.Num(); }
    int32 NumScanned() const { return ScannedMeshes.Num(); }
    bool IsNear(const FVector& WorldPoint) const;
    bool BlocksWalkingPath(const FVector& Start, const FVector& End) const;

private:
    TArray<TWeakObjectPtr<UStaticMeshComponent>> Meshes;
    TArray<TWeakObjectPtr<UStaticMeshComponent>> ScannedMeshes;
    bool bVisibleInTheme = false;
    bool bPreviewingLast = false;
};
