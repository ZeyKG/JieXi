#include "JXWallDamageLightning.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "Math/RandomStream.h"

namespace JXWallDamageLightning
{
namespace
{
using FArcPoints = TArray<FVector2D, TInlineAllocator<40>>;

struct FEdge
{
    FVector2D Origin;
    FVector2D Along;
    FVector2D Inward;
    double Length;

    FVector2D At(double AlongEdge, double Depth) const { return Origin + Along * AlongEdge + Inward * Depth; }
};

void AddTriangle(FCanvasTriangleItem& Item, FVector2D A, FVector2D B, FVector2D C,
    FLinearColor ColorA, FLinearColor ColorB, FLinearColor ColorC)
{
    FCanvasUVTri& Face = Item.TriangleList.AddDefaulted_GetRef();
    Face.V0_Pos = A;
    Face.V1_Pos = B;
    Face.V2_Pos = C;
    Face.V0_UV = Face.V1_UV = Face.V2_UV = FVector2D(.5, .5);
    Face.V0_Color = ColorA;
    Face.V1_Color = ColorB;
    Face.V2_Color = ColorC;
}

// The outer vertices are transparent and the inner ones carry the violet-white core.
// Canvas's line primitive discards vertex alpha, so batch the strokes as triangle strips.
void AddArc(FCanvasTriangleItem& Glow, FCanvasTriangleItem& Core, const FArcPoints& Path,
    double Width, float Intensity, double Knot, bool bCrossesView = false)
{
    constexpr double Profile[] = {-1., -.32, -.105, .105, .32, 1.};
    const FLinearColor Color[] = {
        FLinearColor(.21f,.10f,.69f,0.f), FLinearColor(.41f,.32f,.96f,.30f), FLinearColor(.96f,.94f,1.f,1.f),
        FLinearColor(.96f,.94f,1.f,1.f), FLinearColor(.41f,.32f,.96f,.30f), FLinearColor(.21f,.10f,.69f,0.f)};
    FVector2D Previous[UE_ARRAY_COUNT(Profile)];
    FLinearColor PreviousColor[UE_ARRAY_COUNT(Profile)];
    for (int32 I = 0; I < Path.Num(); ++I)
    {
        const FVector2D Direction = (Path[FMath::Min(I + 1, Path.Num() - 1)] - Path[FMath::Max(0, I - 1)]).GetSafeNormal();
        const FVector2D Normal(-Direction.Y, Direction.X);
        const double T = double(I) / (Path.Num() - 1);
        // Every path starts either offscreen or at a connected branch point.
        const double TipFade = bCrossesView ? 1. : 1. - FMath::SmoothStep(.60, 1., T);
        const double Hot = FMath::Exp(-62. * FMath::Square(T - Knot));
        const float Light = Intensity * float(TipFade * (.76 + .24 * Hot));
        const double Radius = Width * (.38 + .62 * TipFade + .39 * Hot);
        FVector2D Current[UE_ARRAY_COUNT(Profile)];
        FLinearColor CurrentColor[UE_ARRAY_COUNT(Profile)];
        for (int32 J = 0; J < UE_ARRAY_COUNT(Profile); ++J)
        {
            Current[J] = Path[I] + Normal * (Profile[J] * Radius);
            CurrentColor[J] = Color[J];
            CurrentColor[J].A *= Light;
        }
        if (I > 0)
        {
            for (int32 J = 1; J < UE_ARRAY_COUNT(Profile); ++J)
            {
                FCanvasTriangleItem& Item = J == 3 ? Core : Glow;
                AddTriangle(Item, Previous[J - 1], Previous[J], Current[J - 1],
                    PreviousColor[J - 1], PreviousColor[J], CurrentColor[J - 1]);
                AddTriangle(Item, Previous[J], Current[J], Current[J - 1],
                    PreviousColor[J], CurrentColor[J], CurrentColor[J - 1]);
            }
        }
        for (int32 J = 0; J < UE_ARRAY_COUNT(Profile); ++J)
        {
            Previous[J] = Current[J];
            PreviousColor[J] = CurrentColor[J];
        }
    }
}

void AddKnot(FCanvasTriangleItem& Item, FVector2D Center, FVector2D Tangent, double Radius, float Intensity)
{
    const FVector2D Normal(-Tangent.Y, Tangent.X);
    const FLinearColor Core(.91f,.87f,1.f,.57f * Intensity);
    const FLinearColor Rim(.36f,.23f,.86f,0.f);
    FVector2D Previous = Center + Tangent * Radius;
    constexpr int32 Sides = 14;
    for (int32 Index = 1; Index <= Sides; ++Index)
    {
        const double Angle = UE_TWO_PI * Index / Sides;
        const FVector2D Current = Center + Tangent * (Radius * FMath::Cos(Angle)) + Normal * (.50 * Radius * FMath::Sin(Angle));
        AddTriangle(Item, Center, Previous, Current, Core, Rim, Rim);
        Previous = Current;
    }
}

FArcPoints MakePath(FVector2D Start, FVector2D End, int32 Segments, double Roughness,
    double Age, FRandomStream& Random)
{
    FArcPoints Points;
    const FVector2D Travel = End - Start;
    const FVector2D Direction = Travel.GetSafeNormal();
    const FVector2D Normal(-Direction.Y, Direction.X);
    const double Bow = Random.FRandRange(-.72f, .72f);
    const double Phase = Random.FRandRange(0.f, float(UE_TWO_PI));
    const double RipplePhase = Random.FRandRange(0.f, float(UE_TWO_PI));
    for (int32 Index = 0; Index <= Segments; ++Index)
    {
        const double T = double(Index) / Segments;
        const double Taper = FMath::Sin(UE_PI * T);
        const double Along = T + Random.FRandRange(-.29f, .29f) * Taper / Segments;
        const double Jag = Bow + .50 * FMath::Sin(8.4 * T + Phase) +
            .24 * FMath::Sin(20. * T + RipplePhase) + Random.FRandRange(-.39f, .39f) +
            .095 * FMath::Sin(27. * T + RipplePhase + 24. * Age);
        Points.Add(Start + Travel * Along + Normal * (Taper * Roughness * Jag));
    }
    return Points;
}

FVector2D ImpactKick(double Age, double PixelScale, float Direction)
{
    constexpr double KickSeconds = .12;
    constexpr double PeakPixels = 1.65; // At 720px on the short axis, and only on this overlay.
    const double Remaining = 1. - FMath::Clamp(Age / KickSeconds, 0., 1.);
    const double Kick = PeakPixels * PixelScale * FMath::Square(Remaining) *
        FMath::Cos(UE_PI * 1.4 * (1. - Remaining));
    return FVector2D(FMath::Cos(Direction), FMath::Sin(Direction)) * Kick;
}
}

void Draw(UCanvas& Canvas, FVector2D View, double DamageAge, uint32 Seed, bool bWriteStraightAlpha)
{
    const FTexture* Texture = Canvas.DefaultTexture ? Canvas.DefaultTexture->GetResource() : nullptr;
    const double ShortSide = FMath::Min(View.X, View.Y);
    if (!Texture || ShortSide <= 0. || DamageAge < 0. || DamageAge >= Duration) return;

    const FEdge Edges[] = {
        {{0., 0.}, {1., 0.}, {0., 1.}, View.X},
        {{View.X, 0.}, {0., 1.}, {-1., 0.}, View.Y},
        {{View.X, View.Y}, {-1., 0.}, {0., -1.}, View.X},
        {{0., View.Y}, {0., -1.}, {1., 0.}, View.Y},
    };
    FRandomStream Random(Seed);

    FCanvasTriangleItem Item(FVector2D::ZeroVector, FVector2D::ZeroVector, FVector2D::ZeroVector, Texture);
    // OpenXR's layer expects straight alpha. Submit its core after all halos, so overlaps
    // with a zero-alpha halo edge cannot delete the visible stroke.
    Item.BlendMode = bWriteStraightAlpha ? SE_BLEND_Opaque : SE_BLEND_Translucent;
    Item.TriangleList.Reset(1200);
    FCanvasTriangleItem CoreItem(FVector2D::ZeroVector, FVector2D::ZeroVector, FVector2D::ZeroVector, Texture);
    CoreItem.BlendMode = Item.BlendMode;
    CoreItem.TriangleList.Reset(bWriteStraightAlpha ? 240 : 0);
    FCanvasTriangleItem& Core = bWriteStraightAlpha ? CoreItem : Item;
    const float Fade = float(1. - DamageAge / Duration);
    const double PixelScale = ShortSide / 720.;
    const FVector2D Kick = ImpactKick(DamageAge, PixelScale, Random.FRandRange(0.f, float(UE_TWO_PI)));
    // Anchor beyond the frame far enough that the glow and kick cannot reveal an endpoint.
    const double Overscan = ShortSide * .045;
    const int32 EntryIndex = Random.RandRange(0, 3);
    const FEdge& Entry = Edges[EntryIndex];
    const FEdge& Exit = Edges[(EntryIndex + 2) % 4];
    const FVector2D Start = Entry.At(Entry.Length * Random.FRandRange(.11f, .85f), -Overscan) + Kick;
    const FVector2D End = Exit.At(Exit.Length * Random.FRandRange(.12f, .87f), -Overscan) + Kick;
    const int32 Steps = Random.RandRange(29, 37);
    const FArcPoints Main = MakePath(Start, End, Steps, .085 * ShortSide, DamageAge, Random);
    const int32 Joint = Random.RandRange(Steps / 4, Steps * 3 / 4);
    const FVector2D Tangent = (Main[Joint + 1] - Main[Joint - 1]).GetSafeNormal();
    const float Pulse = .95f + .05f * FMath::Sin(float(32. * DamageAge) + Random.FRandRange(0.f, float(UE_TWO_PI)));
    const float Strength = Fade * Pulse;
    const double MainWidth = PixelScale * 11.25;

    const int32 NumEdgeBolts = Random.RandRange(2, 4);
    int32 EdgeOrder[] = {0, 1, 2, 3};
    for (int32 Index = UE_ARRAY_COUNT(EdgeOrder) - 1; Index > 0; --Index)
        Swap(EdgeOrder[Index], EdgeOrder[Random.RandRange(0, Index)]);
    for (int32 Index = 0; Index < NumEdgeBolts; ++Index)
    {
        const FEdge& Edge = Edges[EdgeOrder[Index]];
        const double At = Edge.Length * Random.FRandRange(.14f, .86f);
        const double TipAt = FMath::Clamp(At + ShortSide * Random.FRandRange(-.22f, .22f), .035 * Edge.Length, .965 * Edge.Length);
        const FVector2D Root = Edge.At(At, -Overscan) + Kick;
        const FVector2D Tip = Edge.At(TipAt, ShortSide * Random.FRandRange(.115f, .24f)) + Kick;
        const FArcPoints Branch = MakePath(Root, Tip, Random.RandRange(8, 14), .042 * ShortSide, DamageAge, Random);
        AddArc(Item, Core, Branch, PixelScale * Random.FRandRange(4.2f, 6.3f),
            Strength * Random.FRandRange(.46f, .76f), .38);
    }

    const FVector2D MainDirection = (End - Start).GetSafeNormal();
    const FVector2D Across(-MainDirection.Y, MainDirection.X);
    const int32 NumForks = Random.RandRange(2, 4);
    for (int32 Fork = 0; Fork < NumForks; ++Fork)
    {
        const int32 From = Fork == 0 ? Joint : Random.RandRange(Steps / 7, Steps * 6 / 7);
        const FVector2D Root = Main[From];
        const double Side = Fork % 2 == 0 ? 1. : -1.;
        const FVector2D Tip = Root + MainDirection * (ShortSide * Random.FRandRange(-.19f, .20f)) +
            Across * (Side * ShortSide * Random.FRandRange(.038f, .11f));
        const FArcPoints Branch = MakePath(Root, Tip, Random.RandRange(5, 9), .023 * ShortSide, DamageAge, Random);
        AddArc(Item, Core, Branch, MainWidth * .47, Strength * .49f, .15);
    }
    AddKnot(Item, Main[Joint], Tangent, MainWidth * 2.8, Strength);
    AddArc(Item, Core, Main, MainWidth, Strength, double(Joint) / Steps, true);
    Canvas.DrawItem(Item);
    if (bWriteStraightAlpha) Canvas.DrawItem(CoreItem);
}
}
