#include "JXWallDamagePrism.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Math/RandomStream.h"

namespace JXWallDamagePrism
{
namespace
{
constexpr int32 AtlasCells = 4;
constexpr double UVStep = 1. / AtlasCells;

struct FPatchRegion
{
    FVector2D Min;
    FVector2D Max;
};

// Disjoint regions let the XR target be drawn directly in straight alpha.
// Every patch varies within its region, including its position, tilt, size and texture.
const FPatchRegion Edges[] = {
    {{-.035, -.055}, {.315, .235}},
    {{.326, -.075}, {.674, .225}},
    {{.685, -.065}, {1.035, .24}},
    {{-.075, .249}, {.247, .735}},
    {{.753, .254}, {1.070, .732}},
    {{-.045, .747}, {.315, 1.07}},
    {{.326, .76}, {.674, 1.085}},
    {{.685, .747}, {1.042, 1.055}}
};
const FPatchRegion Center[] = {
    {{.283, .298}, {.483, .697}},
    {{.517, .306}, {.715, .702}}
};

void AddTriangle(FCanvasTriangleItem& Batch, const FVector2D (&Points)[4], const FVector2D (&UV)[4],
    int32 A, int32 B, int32 C, const FLinearColor& Color)
{
    FCanvasUVTri& Triangle = Batch.TriangleList.AddDefaulted_GetRef();
    Triangle.V0_Pos = Points[A];
    Triangle.V1_Pos = Points[B];
    Triangle.V2_Pos = Points[C];
    Triangle.V0_UV = UV[A];
    Triangle.V1_UV = UV[B];
    Triangle.V2_UV = UV[C];
    Triangle.V0_Color = Triangle.V1_Color = Triangle.V2_Color = Color;
}

void AddPatch(FCanvasTriangleItem& Batch, FRandomStream& Random, const FPatchRegion& Region, FVector2D View,
    double Age, int32 Variant, bool bCentral, bool bEcho = false)
{
    // Draw order and layout are derived from the impact seed once per view sample.
    // Keep the random draws invariant even while a delayed patch is still invisible.
    const double Delay = bEcho ? Random.FRandRange(.055, .087) : Random.FRandRange(0., .040);
    const double Life = Random.FRandRange(.78, 1.);
    const double Angle = Random.FRandRange(-UE_PI, UE_PI);
    const double Turn = Random.FRandRange(-.23, .23);
    const double Stretch = Random.FRandRange(.82, 1.2);
    const FVector2D Offset(Random.FRandRange(-.88,.88),Random.FRandRange(-.88,.88));
    const FVector2D Drift(Random.FRandRange(-.24,.24),Random.FRandRange(-.21,.21));
    const double Size = bCentral ? Random.FRandRange(.63,.93) : Random.FRandRange(.81,1.);
    const float Intensity = bEcho ? Random.FRandRange(.31f,.45f) :
        bCentral ? Random.FRandRange(.60f,.76f) : Random.FRandRange(.82f,1.f);
    const bool bMirror = Random.RandHelper(2) == 1;
    const bool bReverse = Random.RandHelper(2) == 1;

    const double LocalAge = (Age - Delay) / ((Duration - Delay) * Life);
    if (LocalAge < 0. || LocalAge >= 1.) return;
    const double FadeIn = FMath::SmoothStep(0., .10, LocalAge);
    const double FadeOut = 1. - FMath::SmoothStep(.20, 1., LocalAge);
    const float Opacity = Intensity * float(FadeIn * FadeOut);
    if (Opacity <= .003f) return;

    const int32 Progress = FMath::RoundToInt(FMath::SmoothStep(0.,1.,LocalAge) * (AtlasCells - 1));
    const int32 Frame = bReverse ? AtlasCells - 1 - Progress : Progress;
    constexpr double UVInset = .5 / (AtlasCells * 512.);
    const double UMin = Frame * UVStep + UVInset;
    const double UMax = (Frame + 1) * UVStep - UVInset;
    const double VMin = Variant * UVStep + UVInset;
    const double VMax = (Variant + 1) * UVStep - UVInset;
    const double ULeft = bMirror ? UMax : UMin;
    const double URight = bMirror ? UMin : UMax;
    const FVector2D UV[] = {{ULeft,VMin},{URight,VMin},{URight,VMax},{ULeft,VMax}};

    const double Rotation = Angle + Turn * LocalAge;
    const FVector2D AxisX(FMath::Cos(Rotation), FMath::Sin(Rotation));
    const FVector2D AxisY(-AxisX.Y, AxisX.X);
    const FVector2D RotatedExtent = AxisX.GetAbs() * Stretch + AxisY.GetAbs();
    const FVector2D BoxHalf = (Region.Max - Region.Min) * View * .5;
    const double Fit = FMath::Min(BoxHalf.X / RotatedExtent.X, BoxHalf.Y / RotatedExtent.Y);
    const double Half = Fit * Size * FMath::Lerp(.86,1.,LocalAge);
    const FVector2D Room = BoxHalf - RotatedExtent * Half;
    const FVector2D Placement = ((Region.Max + Region.Min) * .5) * View +
        Room * (Offset * (1. - LocalAge * .35) + Drift * LocalAge);
    const FVector2D X = AxisX * (Stretch * Half);
    const FVector2D Y = AxisY * Half;
    const FVector2D Points[] = {Placement-X-Y, Placement+X-Y, Placement+X+Y, Placement-X+Y};
    const FLinearColor Color(1.f,1.f,1.f,Opacity);
    AddTriangle(Batch,Points,UV,0,1,2,Color);
    AddTriangle(Batch,Points,UV,0,2,3,Color);
}
}

bool Draw(UCanvas& Canvas, const FTexture* Atlas, FVector2D View, double DamageAge, uint32 Seed, bool bWriteStraightAlpha)
{
    if (!Atlas || View.X <= 0. || View.Y <= 0. || DamageAge < 0. || DamageAge >= Duration) return false;

    FRandomStream Random(Seed);
    FCanvasTriangleItem Batch(FVector2D::ZeroVector, FVector2D::ZeroVector, FVector2D::ZeroVector, Atlas);
    // OpenXR's compositor reads an unpremultiplied texture. The quads are disjoint,
    // so writing straight alpha leaves each neighboring patch and its feather intact.
    Batch.BlendMode = bWriteStraightAlpha ? SE_BLEND_Opaque : SE_BLEND_Translucent;
    Batch.TriangleList.Reset(18);

    int32 Order[] = {0,1,2,3,4,5,6,7};
    static_assert(UE_ARRAY_COUNT(Order) == UE_ARRAY_COUNT(Edges));
    for (int32 Index = UE_ARRAY_COUNT(Order) - 1; Index > 0; --Index)
        Swap(Order[Index],Order[Random.RandRange(0,Index)]);
    const int32 Count = Random.RandRange(5,7);
    const int32 StartVariant = Random.RandHelper(AtlasCells);
    const int32 CenterSide = Random.RandHelper(2);
    const bool bCenterEcho = Random.FRand() < .27f;
    for (int32 Index = 0; Index < Count; ++Index)
        AddPatch(Batch,Random,Edges[Order[Index]],View,DamageAge,(StartVariant + Index) % AtlasCells,false);
    AddPatch(Batch,Random,Center[CenterSide],View,DamageAge,(StartVariant + 1) % AtlasCells,true);
    if (bCenterEcho)
        AddPatch(Batch,Random,Center[1-CenterSide],View,DamageAge,(StartVariant + 3) % AtlasCells,true,true);

    if (!Batch.TriangleList.IsEmpty()) Canvas.DrawItem(Batch);
    return true;
}
}
