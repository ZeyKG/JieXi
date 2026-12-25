#pragma once

#include "CoreTypes.h"

class UMaterialInstanceDynamic;
class UProceduralMeshComponent;

namespace JXAstralRipple
{
inline constexpr double Duration=.66;

// The local origin is the contact, +Z points out of the sphere. Both sections
// face an observer inside. The caller owns the component transform and lifetime.
void BuildSpherePatch(UProceduralMeshComponent& Mesh, UMaterialInstanceDynamic& Film,
    UMaterialInstanceDynamic& Discharge, double Radius, double Span, int32 Seed);

// Advances the film and gates its shorter discharge, including when replayed.
void Update(UProceduralMeshComponent& Mesh, UMaterialInstanceDynamic& Film,
    UMaterialInstanceDynamic& Discharge, double NormalizedAge);
}
