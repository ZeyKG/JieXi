#include "JXCityDamageFX.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Math/RandomStream.h"

namespace JXCityDamageFX
{
namespace
{
struct FRegion
{
    FVector2D Min;
    FVector2D Max;
};

struct FAtlasLayout
{
    int32 Frames;
    int32 CellPixels;
};

// Each asset stores four motions in rows, with chronological frames along U.
constexpr FAtlasLayout SmokeLayout{8, 256};
constexpr FAtlasLayout FlameLayout{4, 512};
constexpr int32 VariantCount = 4;

struct FParticleStyle
{
    FVector2D Size;
    FVector2D Delay;
    FVector2D Life;
    FVector2D Opacity;
    FVector2D Stretch;
    double ExpandFrom;
    double FadeIn;
    double FadeOut;
    double Curl;
    int32 Subdivisions;
};

const FParticleStyle Cloud{{.84, 1.}, {.01, .085}, {.60, .76}, {.57, .79}, {.83, 1.56}, .64, .20, .39, .31, 3};
const FParticleStyle Tongue{{.66, .96}, {0., .052}, {.30, .47}, {.86, 1.}, {.82, 1.49}, .80, .13, .25, .20, 2};
const FParticleStyle Ember{{.28, .53}, {.018, .115}, {.27, .45}, {.63, .94}, {.78, 1.72}, .72, .13, .31, .16, 2};
const FParticleStyle Wisps{{.54, .83}, {.047, .14}, {.43, .69}, {.40, .64}, {1.04, 1.76}, .64, .22, .38, .28, 3};
const FParticleStyle Inner{{.37, .67}, {.055, .145}, {.33, .59}, {.42, .63}, {.74, 1.58}, .78, .19, .37, .24, 2};

double Pick(FRandomStream& Random, FVector2D Range)
{
    return Random.FRandRange(Range.X, Range.Y);
}

struct FParticleVertex
{
    FVector2D Position;
    FVector2D UV;
};

void AddTriangle(FCanvasTriangleItem& Batch, const FParticleVertex& A, const FParticleVertex& B,
    const FParticleVertex& C, const FLinearColor& Color)
{
    FCanvasUVTri& Triangle = Batch.TriangleList.AddDefaulted_GetRef();
    Triangle.V0_Pos = A.Position;
    Triangle.V1_Pos = B.Position;
    Triangle.V2_Pos = C.Position;
    Triangle.V0_UV = A.UV;
    Triangle.V1_UV = B.UV;
    Triangle.V2_UV = C.UV;
    Triangle.V0_Color = Triangle.V1_Color = Triangle.V2_Color = Color;
}

void DrawParticle(FCanvasTriangleItem& Batch, const FAtlasLayout& Atlas, const FParticleStyle& Style,
    const FRegion& Region, FVector2D View, double Age, int32 Variant, FRandomStream& Random)
{
    // Keep the random draws fixed for both eyes and across frames, even before a particle is born.
    const double Delay = Pick(Random, Style.Delay);
    const double Life = Pick(Random, Style.Life);
    const double Size = Pick(Random, Style.Size);
    const double Opacity = Pick(Random, Style.Opacity);
    const double Stretch = Pick(Random, Style.Stretch);
    const double InitialAngle = Random.FRandRange(-UE_PI, UE_PI);
    const double Turn = Random.FRandRange(-.84, .84);
    const double Phase = Random.FRandRange(0., UE_TWO_PI);
    const double Playback = Random.FRandRange(.82, 1.22);
    const double Mirror = Random.RandHelper(2) ? -1. : 1.;
    const FVector2D Start(Random.FRandRange(-.70, .70), Random.FRandRange(-.62, .72));
    const FVector2D Wind(Random.FRandRange(-1.10, 1.10), Random.FRandRange(-1.12, .79));

    const double T = (Age - Delay) / Life;
    if (T < 0. || T >= 1.) return;
    const double Alpha = Opacity * FMath::SmoothStep(0., Style.FadeIn, T) *
        (1. - FMath::SmoothStep(Style.FadeOut, 1., T));
    if (Alpha <= .004) return;

    const double FrameProgress = FMath::Clamp(T * Playback, 0., 1.);
    const int32 Frame = FMath::Min(FMath::FloorToInt(FrameProgress * Atlas.Frames), Atlas.Frames - 1);
    const FVector2D AtlasStep(1. / Atlas.Frames, 1. / VariantCount);
    const FVector2D Margin = AtlasStep * (.5 / Atlas.CellPixels);
    const FVector2D UVStart = FVector2D(Frame, Variant) * AtlasStep + Margin;
    const FVector2D UVSpan = AtlasStep - 2. * Margin;

    const double Rotation = InitialAngle + Turn * T + .13 * FMath::Sin(Phase + 4.8 * T);
    const FVector2D AxisX(FMath::Cos(Rotation), FMath::Sin(Rotation));
    const FVector2D AxisY(-AxisX.Y, AxisX.X);
    const FVector2D Extent = AxisX.GetAbs() * Stretch + AxisY.GetAbs();
    const FVector2D BoxHalf = (Region.Max - Region.Min) * View * .5;
    const double Fit = FMath::Min(BoxHalf.X / Extent.X, BoxHalf.Y / Extent.Y);
    const double Half = Fit * Size * FMath::Lerp(Style.ExpandFrom, 1., FMath::SmoothStep(0., .85, T));
    const FVector2D Room = BoxHalf - Extent * Half;
    const double Travel = 1. - FMath::Square(1. - T);
    const FVector2D Eddy(-Wind.Y, Wind.X);
    const FVector2D Drift = Start + Wind * Travel + Eddy * (.18 * FMath::Sin(UE_PI * T));
    const FVector2D Offset(FMath::Clamp(Drift.X, -.98, .98), FMath::Clamp(Drift.Y, -.98, .98));
    const FVector2D Position = (Region.Min + Region.Max) * View * .5 + Room * Offset;
    const FVector2D X = AxisX * (Stretch * Half);
    const FVector2D Y = AxisY * Half;

    // Bend the interior without moving the feathered edge. Each cloud stretches
    // and rolls while the original footage supplies the finer internal motion.
    FParticleVertex Grid[4][4];
    const int32 Steps = Style.Subdivisions;
    for (int32 Row = 0; Row <= Steps; ++Row)
    {
        const double V = double(Row) / Steps;
        const double LocalY = V * 2. - 1.;
        for (int32 Column = 0; Column <= Steps; ++Column)
        {
            const double U = double(Column) / Steps;
            const double LocalX = U * 2. - 1.;
            const double Interior = (1. - FMath::Abs(LocalX)) * (1. - FMath::Abs(LocalY));
            const double Bend = Interior * Style.Curl;
            const double RollX = Bend * FMath::Sin(Phase + LocalY * 3.7 - 7.1 * T);
            const double RollY = Bend * FMath::Sin(Phase - LocalX * 4.3 + 5.5 * T);
            Grid[Row][Column] = {Position + X * (LocalX + RollX) + Y * (LocalY + RollY),
                UVStart + FVector2D(Mirror < 0. ? 1. - U : U,V) * UVSpan};
        }
    }
    const FLinearColor Tint(1.f,1.f,1.f,float(Alpha));
    for (int32 Row = 0; Row < Steps; ++Row)
    {
        for (int32 Column = 0; Column < Steps; ++Column)
        {
            AddTriangle(Batch,Grid[Row][Column],Grid[Row][Column+1],Grid[Row+1][Column+1],Tint);
            AddTriangle(Batch,Grid[Row][Column],Grid[Row+1][Column+1],Grid[Row+1][Column],Tint);
        }
    }
}
}

bool Draw(UCanvas& Canvas, const FTexture* FlameAtlas, const FTexture* SmokeAtlas, FVector2D View,
    double DamageAge, uint32 Seed, bool bWriteStraightAlpha)
{
    if (!FlameAtlas || !SmokeAtlas || View.X <= 0. || View.Y <= 0. || DamageAge < 0. || DamageAge >= Duration)
        return false;

    FRandomStream Random(Seed);
    // Vary the region boundaries per impact. Keeping the quads disjoint permits
    // direct writes in straight alpha to the face-locked OpenXR layer.
    const double Left = Random.FRandRange(.23, .36);
    const double Right = Random.FRandRange(.63, .77);
    const double Top = Random.FRandRange(.22, .35);
    const double Bottom = Random.FRandRange(.64, .78);
    constexpr double Gap = .008;
    const FRegion Perimeter[] = {
        {{-.07, -.075}, {Left - Gap, Top - Gap}},
        {{Left, -.075}, {Right - Gap, Top - Gap}},
        {{Right, -.075}, {1.07, Top - Gap}},
        {{-.07, Top}, {Left - Gap, Bottom - Gap}},
        {{Right, Top}, {1.07, Bottom - Gap}},
        {{-.07, Bottom}, {Left - Gap, 1.075}},
        {{Left, Bottom}, {Right - Gap, 1.075}},
        {{Right, Bottom}, {1.07, 1.075}}
    };
    int32 Order[] = {0,1,2,3,4,5,6,7};
    static_assert(UE_ARRAY_COUNT(Order) == UE_ARRAY_COUNT(Perimeter));
    for (int32 Index = UE_ARRAY_COUNT(Order)-1; Index > 0; --Index)
        Swap(Order[Index],Order[Random.RandRange(0, Index)]);

    FCanvasTriangleItem Smoke(FVector2D::ZeroVector, FVector2D::ZeroVector, FVector2D::ZeroVector, SmokeAtlas);
    FCanvasTriangleItem Fire(FVector2D::ZeroVector, FVector2D::ZeroVector, FVector2D::ZeroVector, FlameAtlas);
    Smoke.BlendMode = Fire.BlendMode = bWriteStraightAlpha ? SE_BLEND_Opaque : SE_BLEND_Translucent;
    Smoke.TriangleList.Reset(64);
    Fire.TriangleList.Reset(24);

    const int32 FirstCloud = Random.RandHelper(2);
    const int32 Flame = Random.RandHelper(VariantCount);
    const bool bExtraWisp = Random.FRand() < .72f;
    const bool bExtraEmber = Random.FRand() < .62f;
    const bool bCenter = Random.FRand() < .78f;
    const bool bCenterOnLeft = Random.RandHelper(2) == 0;
    DrawParticle(Smoke,SmokeLayout,Cloud,Perimeter[Order[0]],View,DamageAge,FirstCloud,Random);
    DrawParticle(Smoke,SmokeLayout,Cloud,Perimeter[Order[1]],View,DamageAge,1-FirstCloud,Random);
    DrawParticle(Smoke,SmokeLayout,Tongue,Perimeter[Order[2]],View,DamageAge,2,Random);
    DrawParticle(Fire,FlameLayout,Tongue,Perimeter[Order[3]],View,DamageAge,Flame,Random);
    DrawParticle(Smoke,SmokeLayout,Ember,Perimeter[Order[4]],View,DamageAge,3,Random);
    if (bExtraWisp)
        DrawParticle(Smoke,SmokeLayout,Wisps,Perimeter[Order[5]],View,DamageAge,FirstCloud,Random);
    if (bExtraEmber)
        DrawParticle(Fire,FlameLayout,Ember,Perimeter[Order[6]],View,DamageAge,(Flame+2)%VariantCount,Random);
    if (bCenter)
    {
        const FRegion Middle = bCenterOnLeft
            ? FRegion{{Left,Top},{.475,Bottom-Gap}}
            : FRegion{{.525,Top},{Right-Gap,Bottom-Gap}};
        DrawParticle(Smoke,SmokeLayout,Inner,Middle,View,DamageAge,Random.RandHelper(VariantCount),Random);
    }
    if (!Smoke.TriangleList.IsEmpty()) Canvas.DrawItem(Smoke);
    if (!Fire.TriangleList.IsEmpty()) Canvas.DrawItem(Fire);
    return true;
}
}
