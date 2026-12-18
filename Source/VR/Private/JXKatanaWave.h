#pragma once

#include "CoreMinimal.h"

class UProceduralMeshComponent;
class UMaterialInterface;

namespace JXKatana
{
    enum ELayer : int32 { Edge, LayerCount };
    // One continuous strip. The glow, crest and wake share the same vertices.
    inline constexpr int32 Columns=157, Rows=18, RootRow=1;
    constexpr int32 CrestIndex(int32 Column) { return Column*Rows+RootRow; }
    bool LoadLight(TArray<TObjectPtr<UMaterialInterface>>& Materials);
    UProceduralMeshComponent* CreateWave(AActor& Owner, const TArray<TObjectPtr<UMaterialInterface>>& Materials,
        int32 Cut, int32 Cue, const FVector& Origin, const FQuat& Aim, double Facing=1.);
    void UpdateFlight(UProceduralMeshComponent& Mesh, double Age, double Alpha, double Distance, double Speed);
    void SetLight(UProceduralMeshComponent& Mesh, double Age, double Gain, double Remnant=0.);
    void RemoveWave(AActor& Owner, UProceduralMeshComponent* Mesh);
}
