#include "JXWallConcert.h"
#include "JXXRInteraction.h"
#include "JXPulseLibrary.h"
#include "JXOpeningSession.h"
#include "WristUI/JXWristUI.h"
#include "WristUI/AttackGuide.h"
#include "JXTitleTouch.h"
#include "JXRiftSelect.h"
#include "JXAstralOculusSwarm.h"
#include "JXPulseChairs.h"
#include "JXGloveTracking.h"
#include "Engine/World.h"
#include "JXWallAudio.h"
#include "JXWallChartLayout.h"
#include "JXChartTouch.h"
#include "JXWallCueLayout.h"
#include "Algo/BinarySearch.h"
#include "Algo/Count.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "BatchedElements.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/WidgetComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "JXGameFont.h"
#include "WristUI/KitPaint.h"
#include "Engine/Texture2D.h"
#include "Fonts/SlateFontInfo.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Paths.h"

namespace JXWallHUD
{
const FLinearColor White = FLinearColor::White;
const FLinearColor SinglePunchColor = FLinearColor::FromSRGBColor(FColor(0xFA,0xFA,0xFF));
const FLinearColor Muted(.65f, .76f, .80f);
const FLinearColor Coral(1.f, .31f, .28f);
const FLinearColor DoublePunchColor = FLinearColor::FromSRGBColor(FColor(0xFF, 0xEF, 0x89, 0xFF));
const FLinearColor GuardColor = FLinearColor::FromSRGBColor(FColor(0x82, 0xB9, 0xEB, 0xFF));
const FLinearColor ChargePink(1.f, .25f, .74f);
constexpr double ArrivalFlashSeconds = .28;

// Canvas paints after tonemapping. Keep light text on the room as well as
// the outdoor scenes. Keep the white, yellow and blue action codes above.
struct FPosterInk
{
    FLinearColor Text = White;
    FLinearColor Main=FLinearColor::FromSRGBColor(FColor(0xBC,0xAA,0xDB));
    FLinearColor Back=FLinearColor::FromSRGBColor(FColor(0xD7,0xC8,0xEC));
    FLinearColor Detail=FLinearColor::FromSRGBColor(FColor(0xC9,0xC7,0xD5));
};

struct FCaptionFade
{
    float InSeconds;
    float OutSeconds;
};
// Only the text eases in and out. The count-in atlas and judgement rings
// still follow the song clock and retain their original timing.
constexpr FCaptionFade NoticeFadeTimes{.62f, .46f};
constexpr FCaptionFade PerfectFadeTimes{.15f, .48f};
constexpr FCaptionFade DigitFadeTimes{.43f, .45f};
constexpr double PerfectHoldSeconds = .58;
constexpr const TCHAR* PerfectText = TEXT("PERFECT");
// Match the Cue masks in build_kit_slices.cjs when drawing without the atlas.
constexpr float CueStrokeScale = .038f / .046f;
constexpr float LegacyAttackRadius = 11.f;
constexpr float LegacyAttackStartRadius = 72.f;
constexpr float LegacyDefenseRadius = 12.f;
constexpr float LegacyDefenseStartRadius = 68.f;
constexpr float QueuedCueSeparation = 3.f;

using JXWallCueLayout::EPromptKind;

const TCHAR* PromptName(EPromptKind Kind)
{
    switch (Kind)
    {
        case EPromptKind::Guard: return TEXT("guard");
        case EPromptKind::Punch: return TEXT("punch");
        case EPromptKind::DoublePunch: return TEXT("doublePunch");
        case EPromptKind::HeavyIncoming: return TEXT("heavyIncoming");
    }
    checkNoEntry();
    return TEXT("unknown");
}

const TCHAR* SlotName(JXWallCueLayout::ELane Lane)
{
    using JXWallCueLayout::ELane;
    return Lane == ELane::Defense ? TEXT("defense") : Lane == ELane::Attack ? TEXT("attack") : TEXT("heavy");
}

// The combat colours belong to the 1.1 rings. The guide, chart and
// first-occurrence labels keep the 1.2 UI palette.
FLinearColor PromptColor(EPromptKind Kind)
{
    static const FLinearColor Blue=FLinearColor::FromSRGBColor(FColor(0x79,0xAC,0xD6,0xFF));
    static const FLinearColor Yellow=FLinearColor::FromSRGBColor(FColor(0xFF,0xFD,0x8D,0xFF));
    switch (Kind)
    {
        case EPromptKind::Guard: return Blue;
        case EPromptKind::Punch: return White;
        case EPromptKind::DoublePunch: return Yellow;
        case EPromptKind::HeavyIncoming: return ChargePink;
    }
    checkNoEntry();
    return White;
}

// The stereo layer and the desktop preview share the frame's full head pose.
bool ProjectCue(APlayerController& PC, const FVector& Point, FVector2D View, FVector2D& Out)
{
    const auto* HUD=Cast<AJXWallHUD>(PC.GetHUD());
    if (!HUD || !HUD->IsPaintingCues()) return PC.ProjectWorldLocationToScreen(Point,Out,true);
    FVector Origin;
    FRotator Rotation;
    PC.GetPlayerViewPoint(Origin,Rotation);
    return JXWallCueLayout::ProjectHeadRay(Rotation.UnrotateVector(Point-Origin),View,Out);
}

bool ProjectBossAnchor(APlayerController& Controller, const AActor& Boss, FVector2D View, FVector2D& Pixel,
    const TOptional<FVector>& AnimatedAnchor, bool bOnBody)
{
    FVector Anchor;
    if (AnimatedAnchor.IsSet()) Anchor = AnimatedAnchor.GetValue();
    else
    {
        FBox Body(ForceInit);
        for (const UMeshComponent* Mesh : TInlineComponentArray<UMeshComponent*>(&Boss))
            if (Mesh->IsRegistered() && Mesh->IsVisible() && !Mesh->IsA<UWidgetComponent>() && Mesh->Bounds.SphereRadius > 1.)
                Body += Mesh->Bounds.GetBox();
        if (!Body.IsValid) return false;
        Anchor = Body.GetCenter();
        if (!bOnBody) Anchor.Z = Body.Max.Z;
    }
    if (ProjectCue(Controller,Anchor,View,Pixel)) return true;

    // A player can turn away while a warning is running. Keep its direction and timing readable at the edge.
    FVector Eye;
    FRotator Look;
    Controller.GetPlayerViewPoint(Eye, Look);
    const FVector CameraSpace = Look.UnrotateVector(Anchor - Eye);
    FVector2D Direction(CameraSpace.Y, -CameraSpace.Z);
    if (!Direction.Normalize()) Direction = FVector2D(0., 1.);
    Pixel = View * .5 + Direction * View.Size();
    return true;
}

float BeatRingRadius(float TargetRadius, float StartRadius, double Now, double Preview, double Target)
{
    const double Lead = FMath::Max(.001, Target - Preview);
    const float Remaining = float(FMath::Clamp((Target - Now) / Lead, 0., 1.));
    return FMath::Lerp(TargetRadius, StartRadius, Remaining);
}

float LayoutScale(const FVector2D& View)
{
    return FMath::Clamp(FMath::Min(float(View.X / 1120.), float(View.Y / 630.)), .05f, 2.2f);
}

FBox2D MenuPanel(FVector2D View)
{
    const float S = LayoutScale(View);
    const FVector2D Origin(32.f * S, (View.Y - 412.f * S) * .5);
    return FBox2D(Origin, Origin + FVector2D(534., 412.) * S);
}

const FName CustomIconIds[] = {TEXT("ImportPunch"), TEXT("ImportDouble"), TEXT("ImportGuard")};

FBox2D CustomStatBox(FVector2D View, int32 Column)
{
    const float S = LayoutScale(View);
    const FVector2D At = MenuPanel(View).Min + FVector2D(26. + 163.*Column, 151.) * S;
    return FBox2D(At, At + FVector2D(156.,38.) * S);
}

FBox2D ResultPanel(FVector2D View)
{
    const float S = LayoutScale(View);
    const FVector2D BottomRight = View - FVector2D(34., 27.) * S;
    return FBox2D(BottomRight - FVector2D(346., 180.) * S, BottomRight);
}

FBox2D ResultBox(FVector2D View, int32 I)
{
    const float S = LayoutScale(View);
    const FVector2D Origin(View.X - (34. + 170.) * S, (42. + 80. * I) * S);
    return FBox2D(Origin, Origin + FVector2D(170., 64.) * S);
}

FBox2D RulesPanel(FVector2D View)
{
    const FVector2D Extent = FVector2D(335., 181.) * LayoutScale(View);
    return FBox2D(View * .5 - Extent, View * .5 + Extent);
}

FBox2D RulesBox(FVector2D View, int32 Button)
{
    const float S = LayoutScale(View);
    const FVector2D A = RulesPanel(View).Min + FVector2D(Button == 0 ? 461. : 24., 304.) * S;
    return FBox2D(A, A + FVector2D(Button == 0 ? 185. : 120., 40.) * S);
}

FBox2D RewardsPanel(FVector2D View)
{
    const FVector2D Extent=FVector2D(332.,238.)*LayoutScale(View);
    return FBox2D(View*.5-Extent,View*.5+Extent);
}

FBox2D RewardBox(FVector2D View,int32 Choice)
{
    const float S=LayoutScale(View);
    const FVector2D A=RewardsPanel(View).Min+FVector2D(26.,96.+86.*Choice)*S;
    return FBox2D(A,A+FVector2D(612.,78.)*S);
}

FBox2D RewardsBackBox(FVector2D View)
{
    const float S=LayoutScale(View);
    const FVector2D A=RewardsPanel(View).Min+FVector2D(542.,27.)*S;
    return FBox2D(A,A+FVector2D(96.,34.)*S);
}

UFont* HudFont(AJXWallHUD& Hud)
{
    if (!Hud.ConcertFont) Hud.ConcertFont = JXGameFont::Load();
    return Hud.ConcertFont.Get();
}

// Draw each outline once. Duplicate subpixel passes turn the Kit hairlines into bold type.
class FGameTextItem final : public FCanvasTextItem
{
public:
    using FCanvasTextItem::FCanvasTextItem;

    bool bWriteCueAlpha=false;

    void Fit(double Width)
    {
        const double Natural = GetTextSize(1.f).X;
        if (Natural > Width) Scale = FVector2D(Width / Natural);
    }

private:
    virtual void DrawStringInternal(FCanvas* InCanvas, const FVector2D& DrawPos, const FLinearColor& DrawColor,
        TArrayView<FTextEffect>) override
    {
        TArray<FTextEffect, TInlineAllocator<3>> Layers;
        Layers.Add({FVector2f::ZeroVector, DrawColor});
        // Draw() replaces BlendMode for runtime fonts. Restore coverage after
        // that selection so OpenXR sees the glyphs in the transparent quad.
        if (bWriteCueAlpha) BlendMode=SE_BLEND_TranslucentAlphaOnlyWriteAlpha;
        FCanvasTextItem::DrawStringInternal(InCanvas, DrawPos.RoundToVector(), DrawColor, Layers);
    }
};

struct FPainter
{
    AHUD& Hud;
    UCanvas& Canvas;
    UFont* Font;
    float S;

    void Rect(const FBox2D& Box, FLinearColor Color) const
    {
        Hud.DrawRect(Color, Box.Min.X, Box.Min.Y, Box.GetSize().X, Box.GetSize().Y);
    }

    // One batch per rounded surface. The XR cue target starts transparent,
    // so the visible chart has no full-screen dimmer behind it.
    void Panel(const FBox2D& Box,double Radius,FLinearColor Top,FLinearColor Bottom) const
    {
        const FTexture* Texture=Canvas.DefaultTexture?Canvas.DefaultTexture->GetResource():nullptr;
        if(!Texture || !Box.bIsValid)return;
        const FVector2D Center=Box.GetCenter(),Size=Box.GetSize();
        const double R=FMath::Min(Radius*S,FMath::Min(Size.X,Size.Y)*.5);
        if(R<=0.)return;
        FCanvasTriangleItem Item(Center,Center,Center,Texture);
        Item.BlendMode=CastChecked<AJXWallHUD>(&Hud)->IsPaintingCues()?SE_BLEND_AlphaBlend:SE_BLEND_Translucent;
        constexpr int Steps=8,Count=4*(Steps+1);
        Item.TriangleList.Reset(Count);
        auto Vertex=[&](int Index)
        {
            const int Corner=Index/(Steps+1);
            const double Angle=(Corner+double(Index%(Steps+1))/Steps)*UE_HALF_PI;
            const double X=Corner==0||Corner==3?Box.Max.X-R:Box.Min.X+R;
            const double Y=Corner<2?Box.Max.Y-R:Box.Min.Y+R;
            return FVector2D(X+R*FMath::Cos(Angle),Y+R*FMath::Sin(Angle));
        };
        FCanvasUVTri T;
        T.V0_UV=T.V1_UV=T.V2_UV=FVector2D(.5,.5);
        T.V0_Pos=Center;
        T.V0_Color=FMath::Lerp(Top,Bottom,.5f);
        T.V2_Pos=Vertex(0);
        T.V2_Color=FMath::Lerp(Top,Bottom,float((T.V2_Pos.Y-Box.Min.Y)/Size.Y));
        for(int I=1;I<=Count;++I)
        {
            T.V1_Pos=T.V2_Pos;
            T.V1_Color=T.V2_Color;
            T.V2_Pos=Vertex(I%Count);
            T.V2_Color=FMath::Lerp(Top,Bottom,float((T.V2_Pos.Y-Box.Min.Y)/Size.Y));
            Item.TriangleList.Add(T);
        }
        Canvas.DrawItem(Item);
    }

    void Line(FVector2D A, FVector2D B, FLinearColor Color, float Weight = 1.f) const
    {
        Hud.DrawLine(A.X, A.Y, B.X, B.Y, Color, FMath::Max(1.f, Weight * S));
    }

    // Text shares the vertical centres of the chart and fallback input cells.
    // Fit long localisation, live counters and file diagnostics inside their own column.
    void Type(FVector2D At, const FString& Text, float Points, FLinearColor Color, double Width,
        bool Center = false) const
    {
        if (Text.IsEmpty() || Color.A <= 0.f || Width <= 0.) return;
        FGameTextItem Item(At, FText::FromString(Text), FSlateFontInfo(Font, Points * S, Points>=36.f?TEXT("Light"):TEXT("Regular")), Color);
        Item.bCentreX = Center;
        Item.bCentreY = true;
        Item.Fit(Width * S);
        Item.bWriteCueAlpha=CastChecked<AJXWallHUD>(&Hud)->IsPaintingCues();
        Canvas.DrawItem(Item);
    }

    void Caption(FVector2D Center, const FString& Text, float Points, float Opacity, FLinearColor Color = White) const
    {
        Color.A *= Opacity;
        Type(Center, Text, Points, Color, 920., true);
    }

    void Crosshair(FVector2D Center) const
    {
        for (const FVector2D Axis : {FVector2D(1,0), FVector2D(-1,0), FVector2D(0,1), FVector2D(0,-1)})
            Line(Center + Axis * (3.f*S), Center + Axis * (7.f*S), White, 1.5f);
        Rect(FBox2D(Center - FVector2D(S,S), Center + FVector2D(S,S)), White);
    }

    void Arc(FVector2D Center, float Radius, double Fraction, FLinearColor Color, float Weight) const
    {
        if (Fraction <= 0.) return;
        const int32 Steps = FMath::Max(1, FMath::CeilToInt(56. * Fraction));
        FVector2D Previous = Center - FVector2D(0., Radius * S);
        for (int32 I = 1; I <= Steps; ++I)
        {
            const double Angle = -UE_HALF_PI + UE_TWO_PI * Fraction * I / Steps;
            const FVector2D Current = Center + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * (Radius * S);
            Line(Previous, Current, Color, Weight);
            Previous = Current;
        }
    }

    void CueArc(FVector2D Center, float Radius, FLinearColor Color, float Weight) const
    {
        Arc(Center, Radius, 1., FLinearColor(.012f,.020f,.033f,Color.A*.86f), (Weight + 2.4f) * CueStrokeScale);
        Arc(Center, Radius, 1., Color, Weight * CueStrokeScale);
    }

    void TranslucentRing(FVector2D Center, float Radius, FLinearColor Color, float Weight) const
    {
        const FTexture* Texture = Canvas.DefaultTexture ? Canvas.DefaultTexture->GetResource() : nullptr;
        if (!Texture || Color.A <= .005f) return;

        // Canvas lines ignore vertex alpha. A triangle strip lets the preview fade over the scene.
        FCanvasTriangleItem Item(FVector2D::ZeroVector, FVector2D::ZeroVector, FVector2D::ZeroVector, Texture);
        Item.BlendMode = CastChecked<AJXWallHUD>(&Hud)->IsPaintingCues() ? SE_BLEND_AlphaBlend : SE_BLEND_Translucent;
        constexpr int32 Segments = 68;
        Item.TriangleList.Reset(Segments * 2);
        const auto AddFace = [&](FVector2D A, FVector2D B, FVector2D C)
        {
            FCanvasUVTri& Face = Item.TriangleList.AddDefaulted_GetRef();
            Face.V0_Pos = A;
            Face.V1_Pos = B;
            Face.V2_Pos = C;
            Face.V0_UV = Face.V1_UV = Face.V2_UV = FVector2D(.5, .5);
            Face.V0_Color = Face.V1_Color = Face.V2_Color = Color;
        };
        const double Inner = (Radius - Weight * .5f) * S;
        const double Outer = (Radius + Weight * .5f) * S;
        FVector2D Previous(1., 0.);
        for (int32 Segment = 1; Segment <= Segments; ++Segment)
        {
            const double Angle = UE_TWO_PI * Segment / Segments;
            const FVector2D Direction = Segment == Segments ? FVector2D(1., 0.) :
                FVector2D(FMath::Cos(Angle), FMath::Sin(Angle));
            const FVector2D A = Center + Previous * Inner;
            const FVector2D B = Center + Previous * Outer;
            const FVector2D C = Center + Direction * Inner;
            const FVector2D D = Center + Direction * Outer;
            AddFace(A, B, C);
            AddFace(B, D, C);
            Previous = Direction;
        }
        Canvas.DrawItem(Item);
    }

    void ActionRing(FVector2D Center, float Radius, FLinearColor Color, float Thickness, float BossPlane=0.f) const
    {
        if(CastChecked<AJXWallHUD>(&Hud)->IsPaintingCues() && Canvas.Canvas)
        {
            const FTexture* WhiteTex=Canvas.DefaultTexture ? Canvas.DefaultTexture->GetResource() : nullptr;
            if(!WhiteTex || Color.A<=.005f) return;
            // Share vertices across adjacent segments. Draw the outline and
            // both antialias fringes as one indexed strip without line snapping.
            constexpr int32 Steps=80;
            static const TArray<FVector2f> UnitCircle=[]()
            {
                TArray<FVector2f> Points;
                Points.Reserve(Steps);
                for(int32 I=0;I<Steps;++I)
                {
                    const float A=2.f*UE_PI*I/Steps;
                    Points.Emplace(FMath::Cos(A),FMath::Sin(A));
                }
                return Points;
            }();
            const auto Blend=SE_BLEND_AlphaBlend;
            FBatchedElements* Batch=Canvas.Canvas->GetBatchedElements(FCanvas::ET_Triangle,nullptr,WhiteTex,Blend);
            const auto Proxy=Canvas.Canvas->GetHitProxyId();
            Batch->ReserveVertices(Steps*6);
            Batch->ReserveTriangles(Steps*10,WhiteTex,Blend);
            const float R=Radius*S;
            const float Half=.5f*S*FMath::Max(Thickness,Color.A>.65f?3.5f:2.35f);
            const float Rim[6]={R-Half-1.7f,R-Half-.6f,R-Half+.5f,R+Half-.5f,R+Half+.6f,R+Half+1.7f};
            const FLinearColor Border(.012f,.020f,.033f,Color.A*.82f);
            const FLinearColor End(Border.R,Border.G,Border.B,0.f);
            const FLinearColor Shades[6]={End,Border,Color,Color,Border,End};
            int32 Ids[Steps][6];
            for(int32 I=0;I<Steps;++I)
            {
                const FVector2f Mid=FVector2f(Center)+UnitCircle[I]*R;
                const float Opacity=BossPlane>0.f ? JXXRInteraction::BossRimVisibility(.5f+(Mid.X-Canvas.ClipX*.5f)/BossPlane,Mid.Y/BossPlane) : 1.f;
                for(int32 K=0;K<6;++K)
                {
                    const FVector2f V=FVector2f(Center)+UnitCircle[I]*Rim[K];
                    FLinearColor Shade=Shades[K];
                    Shade.A*=Opacity;
                    Ids[I][K]=Batch->AddVertexf(FVector4f(V.X,V.Y,0,1),FVector2f(.5f,.5f),Shade,Proxy);
                }
            }
            for(int32 I=0;I<Steps;++I)
                for(int32 K=0;K<5;++K)
                {
                    const int32 N=(I+1)%Steps;
                    Batch->AddTriangle(Ids[I][K],Ids[I][K+1],Ids[N][K],WhiteTex,Blend);
                    Batch->AddTriangle(Ids[I][K+1],Ids[N][K+1],Ids[N][K],WhiteTex,Blend);
                }
            return;
        }
        TranslucentRing(Center, Radius, FLinearColor(.012f,.020f,.033f,Color.A*.82f), Thickness + 2.2f);
        TranslucentRing(Center, Radius, Color, Thickness);
    }

    void Diamond(FVector2D Center, float Radius, FLinearColor Color, float Weight = 2.f) const
    {
        const FVector2D X(Radius * S, 0.), Y(0., Radius * S);
        Line(Center-Y, Center+X, Color, Weight);
        Line(Center+X, Center+Y, Color, Weight);
        Line(Center+Y, Center-X, Color, Weight);
        Line(Center-X, Center-Y, Color, Weight);
    }

};

// Exported Kit 2 art. Only fixed words and individual glyphs are baked.
// Both canvases compose the live score, health and audio clock in the kit's 1920 x 1080 space.
namespace CombatKit
{
constexpr int32 Sheet=19;
constexpr BWKit::FSlice Crop(int32 U,int32 V,int32 Width,int32 Height)
{
    return {Sheet,U,V,Width,Height,0,0};
}

// The wider combat layer leaves a 1024-square central playfield. Spend
// the extra width on larger live values, leaving a binocular edge margin.
void PlaceStatus(BWKit::FHUDPaint& Draw,double Height)
{
    if(Draw.bWriteAlpha) Draw.Origin.Y=Height*.104-101.*Draw.Zoom;
}

void Glyph(const BWKit::FHUDPaint& Draw,const BWKit::FSlice& Art,float X,float Y,float W,float H,FLinearColor Ink)
{
    // Only the opaque parts of each glyph get contrast against bright walls.
    Draw.Center(Art,X+2,Y+3,W,H,BWKit::Color(0x100E22,.82f*Ink.A));
    Draw.Center(Art,X,Y,W,H,Ink);
}

void ClockLine(const BWKit::FHUDPaint& Draw,double Time,float Edge,bool bRight,FLinearColor Ink)
{
    const FString Value=BWKit::Clock(Time);
    const float Advance=Draw.bWriteAlpha?27.f:20.f;
    const float Width=Advance*Value.Len()-.6f;
    const float Fit=FMath::Min(1.f,(Draw.bWriteAlpha?140.f:104.f)/Width);
    float X=Edge-(bRight?Width*Fit:0.f)+Advance*.5f*Fit;
    for(const TCHAR Ch:Value)
    {
        const int32 I=Ch==':'?10:Ch-'0';
        Glyph(Draw,Crop(516+40*I,344,36,64),X,101,Advance*1.1f*Fit,Advance*2.f,Ink);
        X+=Advance*Fit;
    }
}

void ScoreLine(const BWKit::FHUDPaint& Draw,int32 Points)
{
    const FString Value=FString::Printf(TEXT("%06d"),FMath::Max(Points,0));
    constexpr float Unit=57.f/7.f, Advance=Unit*6.21f;
    const float Scale=FMath::Min(Draw.bWriteAlpha?1.32f:1.f,
        (Draw.bWriteAlpha?425.f:335.f)/(Value.Len()*Advance-Unit*1.21f));
    float X=(Draw.bWriteAlpha?1792.f:1808.f)-((Value.Len()-1)*Advance+Unit*2.5f)*Scale;
    for(const TCHAR Ch:Value)
    {
        Glyph(Draw,Crop(970+52*(Ch-'0'),344,46,64),X,101,46*Scale,64*Scale,White);
        X+=Advance*Scale;
    }
}

void Status(const BWKit::FHUDPaint& Draw,const FPainter& Pen,const FString& TrackName,
            int32 HP,int32 MaxHP,double Time,double Duration,int32 Points)
{
    // The old Kit title slice also contains an opaque rectangle. Typeset the
    // actual track name so presets and local recordings float identically.
    const bool XR=Draw.bWriteAlpha;
    const float Left=XR?128.f:112.f;
    const FVector2D Label=Draw.Origin+FVector2D(Left,XR?74:83)*Draw.Zoom;
    const float TextSize=XR?30.f:18.f, TextLimit=XR?300.f:192.f;
    Pen.Type(Label+FVector2D(2.,3.)*Draw.Zoom,TrackName,TextSize,BWKit::Color(0x100E22,.92f),TextLimit);
    Pen.Type(Label,TrackName,TextSize,White,TextLimit);
    const float Health=MaxHP>0?10.f*FMath::Clamp(float(HP)/MaxHP,0.f,1.f):0.f;
    for(int32 I=0;I<10;++I)
        Glyph(Draw,Crop(1550,344,40,40),Left+(XR?15.f+42*I:10.f+31*I),XR?153:139,XR?38:26,XR?38:26,
            I<Health?BWKit::Color(0xF5F6F1,.97f):BWKit::Color(0xC1C4D5,.32f));
    const float Fraction=Duration>0.?float(FMath::Clamp(Time/Duration,0.,1.)):0.f;
    const float RailLeft=XR?755.f:691.f, Span=1920.f-2.f*RailLeft, Stroke=XR?6.f:4.f;
    ClockLine(Draw,Time,RailLeft-27.f,true,BWKit::Color(0xF5F6F1));
    ClockLine(Draw,FMath::RoundToDouble(Duration),1947.f-RailLeft,false,BWKit::Color(0xC5DCFF));
    Draw.Rule(RailLeft,101,Span,Stroke+1,BWKit::Color(0x100E22,.80f));
    Draw.Rule(RailLeft,101-Stroke*.5f,Span,Stroke,BWKit::Color(0xF5F6F1,.50f));
    Draw.Rule(RailLeft,101-Stroke*.5f,Fraction*Span,Stroke,BWKit::Color(0xBDABFF));
    Draw.Center(Crop(1500,344,32,32),RailLeft+Fraction*Span,101,Stroke*4,Stroke*4);
    ScoreLine(Draw,Points);
}

int32 LineIndex(const FString& Text)
{
    if(Text==TEXT("出拳击碎前方墙面"))return 0;
    if(Text==TEXT("继续击碎墙面"))return 1;
    if(Text==TEXT("生命耗尽"))return 2;
    if(Text==TEXT("留意缺口，格挡来球"))return 3;
    if(Text==TEXT("暂停"))return 4;
    if(Text==TEXT("正在载入异世界"))return 5;
    return INDEX_NONE;
}

// Slice the glyph alpha, never the aiming or judgement layers. The stepped animation
// uses the same clock for both eyes and draws a single clean strip during the hold.
void Hint(const BWKit::FHUDPaint& Draw,const FPainter& Pen,const FString& Text,float Phase,bool bExit)
{
    const float K=FMath::Clamp(Phase,0.f,1.f);
    const float Visibility=bExit?1.f-K:K;
    if(Visibility<=0.f || Text.IsEmpty())return;
    const float Alpha=FMath::Min(1.f,Visibility*3.8f);
    const float Force=1.f-Visibility;
    const int32 Index=LineIndex(Text);
    const int32 Frame=FMath::Min(11,FMath::FloorToInt(K*12.f));
    constexpr int32 Offset[]={-3,7,-5,2,-7,1,5,-4,2,-1,3,0};
    const float X=960.f+Offset[Frame]*Force*(bExit?-2.f:2.f);
    const float Y=964.f;
    if(Index==INDEX_NONE)
    {
        const FVector2D Center=Draw.Origin+FVector2D(X,Y)*Draw.Zoom;
        if(Force>.05f)
        {
            Pen.Caption(Center-FVector2D(48*Force*Draw.Zoom,0.),Text,22.f,Alpha*Force,BWKit::Color(0xFF3876));
            Pen.Caption(Center+FVector2D(57*Force*Draw.Zoom,0.),Text,22.f,Alpha*Force,BWKit::Color(0x5CFBFF));
        }
        Pen.Caption(Center,Text,22.f,Alpha);
        return;
    }
    // Matching CSS steps(1,end): t, x, y and the two clip insets in percent.
    struct FCut { int32 At,X,Y,Top,Bottom; };
    static constexpr FCut Enter[]={
        {0,0,0,100,0},{5,32,0,42,41},{12,-23,-2,5,32},{20,10,2,43,22},
        {26,-5,0,5,0},{39,12,0,19,12},{45,0,0,0,0},{57,-6,0,0,0},
        {65,0,0,0,0},{78,3,1,0,13},{88,0,0,0,0}
    };
    static constexpr FCut Exit[]={
        {0,0,0,0,0},{8,7,0,9,4},{15,0,0,0,0},{26,-11,0,4,11},{37,2,0,0,0},
        {46,-18,0,35,13},{59,14,-2,7,24},{68,-24,0,16,55},{78,48,0,58,28},{87,-27,0,44,46}
    };
    const auto Strip=Crop(4+672*(Index%3),556+88*(Index/3),664,80);
    // Atlas includes breathing room for the baked shadow. Insets are relative
    // to the glyph bounds, as in fill-box, rather than the padded texture.
    const int32 GlyphTop=(Index==0 || Index==1 || Index==4)?23:20;
    const int32 GlyphHeight=(Index==0 || Index==1 || Index==4)?35:40;
    const auto Slice=[&](int32 Top,int32 Bottom,int32 XShift,int32 YShift,FLinearColor Ink,float Stretch=1.f)
    {
        const int32 Start=Top<=0?0:GlyphTop+FMath::RoundToInt(GlyphHeight*Top*.01f);
        const int32 End=Bottom<=0?Strip.H:GlyphTop+FMath::RoundToInt(GlyphHeight*(100-Bottom)*.01f);
        if(Start>=End || Top+Bottom>=100)return;
        BWKit::FSlice Run=Strip;
        Run.V+=Start;Run.H=End-Start;
        Draw.Quad(Run,960.f-Strip.W*Stretch*.5f+XShift,Y-40.f+Start+YShift,Strip.W*Stretch,Run.H,Ink);
    };
    const auto* Cuts=bExit?Exit:Enter;
    const int32 Count=bExit?int32(UE_ARRAY_COUNT(Exit)):int32(UE_ARRAY_COUNT(Enter));
    int32 Step=0;
    while(Step+1<Count && Cuts[Step+1].At<=K*100)++Step;
    const FCut& Base=Cuts[Step];
    if(!bExit && Base.At==57)
    {
        Slice(0,51,-6,0,FLinearColor::White);
        Slice(60,0,-6,0,FLinearColor::White);
    }
    else Slice(Base.Top,Base.Bottom,Base.X,Base.Y,FLinearColor::White);
    // Three masked colour copies are phase-shifted by 0, 21 and 39 ms.
    struct FSplit { int32 At,Top,Bottom,Kick,Y; float Alpha; };
    static constexpr FSplit Split[]={
        {0,0,0,0,0,0},{5,11,62,0,-4,.92f},{14,56,12,1,0,.92f},{22,5,49,2,4,.92f},
        {29,26,53,0,0,.92f},{39,62,1,2,3,.94f},{49,0,0,0,0,0},{56,41,37,1,0,.98f},
        {65,7,46,2,-3,.98f},{71,75,3,0,0,.98f},{79,31,39,2,0,.75f},{91,56,36,1,0,.91f}
    };
    static constexpr int32 Kicks[3][3]={{-48,31,-9},{57,-36,12},{19,-54,6}};
    static constexpr uint32 Colors[]={0xFF3876,0x5CFBFF,0xFFFFFF};
    static constexpr float Delays[]={0,.021f,.039f};
    for(int32 Channel=0;Channel<3;++Channel)
    {
        const float T=(K*(bExit?NoticeFadeTimes.OutSeconds:NoticeFadeTimes.InSeconds)-Delays[Channel])/(bExit?.410f:.550f);
        if(T<0 || T>=1)continue;
        const float Pct=(bExit?1-T:T)*100.f;
        int32 Key=0;
        while(Key+1<int32(UE_ARRAY_COUNT(Split)) && Split[Key+1].At<=Pct)++Key;
        const FSplit& Copy=Split[Key];
        if(Copy.Alpha>0.f)
            Slice(Copy.Top,Copy.Bottom,Kicks[Channel][Copy.Kick],Copy.Y,
                  BWKit::Color(Colors[Channel],Copy.Alpha),Copy.At==5?1.15f:1.f);
    }
}
} // namespace CombatKit

FString TimeLabel(double Seconds)
{
    const int32 Whole = FMath::Max(0, FMath::FloorToInt(Seconds));
    return FString::Printf(TEXT("%d:%02d"), Whole / 60, Whole % 60);
}

FString WorldLabel(const FJXRoomSong& Entry)
{
    const FString Map = Entry.World.GetAssetName();
    if (Map == TEXT("L_JX_OutdoorCity")) return TEXT("倒悬之城");
    if (Map == TEXT("wyr") || Map == TEXT("L_JX_OutdoorGrove")) return TEXT("自由选曲");
    if (Map == TEXT("L_JX_OutdoorAstral")) return TEXT("天体回廊");
    return Map;
}
}

bool AJXWallHUD::DrawCountdownDigit(int32 Digit,double Progress,FVector2D Center,float Size)
{
    if(!WallCanvas()||Digit<1||Digit>3)return false;
    const FVector2D View(WallCanvas()->ClipX,WallCanvas()->ClipY);
    BWKit::FHUDPaint D(*this,*WallCanvas(),View,IsPaintingCues());
    const float K=FMath::Clamp(float(Progress),0.f,1.f);
    const float A=FMath::SmoothStep(0.f,JXWallHUD::DigitFadeTimes.InSeconds,K)*
                  FMath::SmoothStep(0.f,JXWallHUD::DigitFadeTimes.OutSeconds,1.f-K);
    const FVector2D Local=(Center-D.Origin)/D.Zoom;
    const float Height=IsPaintingCues()?206.f:168.f;
    D.Led(FString::FromInt(Digit),Local.X+3,Local.Y-18,Height,BWKit::Color(0x100E22,.88f*A),.5f);
    D.Led(FString::FromInt(Digit),Local.X,Local.Y-23,Height,BWKit::White(A),.5f);
    return true;
}

void AJXWallHUD::DrawNotice(FVector2D View, const TCHAR* Target, int32 Streak)
{
    using namespace JXWallHUD;
    const double Now=GetWorld()->GetRealTimeSeconds();
    if(!Target)
    {
        ActiveNotice.Reset();
        DepartingNotice.Reset();
        return;
    }
    const bool bPerfect=FCString::Strcmp(Target,PerfectText)==0;
    if(ActiveNotice!=Target)
    {
        if(Now>=NoticeInAt)DepartingNotice=MoveTemp(ActiveNotice);else DepartingNotice.Reset();
        DepartingStreak=NoticeStreak;
        NoticeExitAt=Now;
        const bool bComboCut=bPerfect || DepartingNotice==PerfectText;
        ActiveNotice=Target;
        // A cue can interrupt a tip. The grade must always reach the player on time.
        NoticeInAt=Now+((!bComboCut && !DepartingNotice.IsEmpty())?NoticeFadeTimes.OutSeconds-.090:0.);
    }
    if(bPerfect)NoticeStreak=Streak;
    if(ActiveNotice.IsEmpty() && DepartingNotice.IsEmpty())return;
    BWKit::FHUDPaint Draw(*this,*WallCanvas(),View,IsPaintingCues());
    BWKit::FHUDPaint Combo=Draw;
    if(IsPaintingCues())
    {
        Draw.Zoom*=1.40f;
        Draw.Origin=View*FVector2D(.5,.870)-FVector2D(960.,964.)*Draw.Zoom;
        Combo.Zoom*=1.26f;
        Combo.Origin=View*FVector2D(.5,.858)-FVector2D(1486.,370.)*Combo.Zoom;
    }
    const FPainter Pen{*this,*WallCanvas(),ConcertFont.Get(),LayoutScale(View)*(IsPaintingCues()?JXXRInteraction::TextScale:1.f)};
    if(!DepartingNotice.IsEmpty())
    {
        const bool bOldCombo=DepartingNotice==PerfectText;
        const double Fade=bOldCombo?PerfectFadeTimes.OutSeconds:NoticeFadeTimes.OutSeconds;
        const float Out=FMath::Clamp(float((Now-NoticeExitAt)/Fade),0.f,1.f);
        if(Out>=1.f || (bOldCombo && (Streak<=0 || bPerfect)))DepartingNotice.Reset();
        else if(bOldCombo)
        {
            const float Alpha=1.f-FMath::SmoothStep(0.f,1.f,Out);
            Combo.Combo(DepartingStreak,Alpha,Alpha);
        }
        else CombatKit::Hint(Draw,Pen,DepartingNotice,Out,true);
    }
    if(ActiveNotice.IsEmpty() || Now<NoticeInAt)return;
    if(bPerfect)
    {
        const float Alpha=FMath::SmoothStep(0.f,PerfectFadeTimes.InSeconds,float(Now-NoticeInAt));
        Combo.Combo(NoticeStreak,Alpha,Alpha);
    }
    else CombatKit::Hint(Draw,Pen,ActiveNotice,float((Now-NoticeInAt)/NoticeFadeTimes.InSeconds),false);
}

const FJXAttackGuide& AJXWallConcert::AttackGuide() const
{
    static constexpr FJXAttackGuide Fists{
        true,TEXT("单拳"),TEXT("双拳"),TEXT("任一手出拳"),TEXT("左右各一拳"),
        TEXT("出拳击碎前方墙面"),TEXT("换手补拳"),TEXT("护盾挡住出拳"),TEXT("错过出拳节拍")};
    static constexpr FJXAttackGuide Push{
        false,TEXT("单手推掌"),TEXT("双手推掌"),TEXT("掌心朝前，张开手指前推"),TEXT("左右手各推掌一次"),
        TEXT("张掌前推，用火焰击碎墙面"),TEXT("换手推掌"),TEXT("护盾挡住火焰"),TEXT("错过推掌节拍")};
    static constexpr FJXAttackGuide Throw{
#if PLATFORM_ANDROID
        false,TEXT("单手发射"),TEXT("双手发射"),TEXT("向前伸掌即可发射水球"),TEXT("左右手各向前伸一次"),
        TEXT("向前伸掌，用水球击碎墙面"),TEXT("换手发射"),TEXT("护盾挡住水球"),TEXT("错过发射节拍")};
#else
        false,TEXT("单手抛球"),TEXT("双手抛球"),TEXT("掌心朝上托球，前抛时张开手"),TEXT("左右手各抛一颗水球"),
        TEXT("掌心朝上托球，向前抛出破墙"),TEXT("换手抛球"),TEXT("护盾挡住水球"),TEXT("错过抛球节拍")};
#endif
    switch(VisibleHandCosmetic())
    {
    case ECityCosmetic::Fire: return Push;
    case ECityCosmetic::Wind: return Throw; // Water occupies the legacy Wind slot.
    default: return Fists;
    }
}

int32 AJXWallConcert::ResultButtonAt(FVector2D P, FVector2D Size) const
{
    if (State == EState::Results && Size.X > 0. && Size.Y > 0.)
        for (int32 I = 0; I < 2; ++I)
            if (JXWallHUD::ResultBox(Size, I).IsInsideOrOn(P)) return I;
    return INDEX_NONE;
}

int32 AJXWallConcert::RulesButtonAt(FVector2D P, FVector2D Size) const
{
    if (State == EState::Rules)
        for (int32 I = 0; I < 2; ++I)
            if (JXWallHUD::RulesBox(Size, I).IsInsideOrOn(P)) return I;
    return INDEX_NONE;
}

void AJXWallConcert::OpenCityRewards(bool bFromResults)
{
    bCityRewardsFromResults=bFromResults;
    State=EState::CityRewards;
}

void AJXWallConcert::CloseCityRewards()
{
    ClearUIFocus();
    PlayUISound(EJXUISound::Back);
    State=bCityRewardsFromResults?EState::Results:EState::Songs;
}

void AJXWallConcert::OnCityRewardsClick(FVector2D P,FVector2D Size)
{
    using namespace JXWallHUD;
    if(RewardsBackBox(Size).IsInsideOrOn(P))
    {
        CloseCityRewards();
        return;
    }
    for(int32 Choice=0;Choice<4;++Choice)
        if(RewardBox(Size,Choice).IsInsideOrOn(P))
        {
            const bool bEquipped = EquipCityCosmetic(ECityCosmetic(Choice));
            PlayUISound(bEquipped ? EJXUISound::Accept : EJXUISound::Click);
            return;
        }
}

void AJXWallConcert::UpdateCustomIconHover(FVector2D Pointer, FVector2D View)
{
    // Test the stationary footprint so the icon's lift cannot retrigger its own enter event.
    FName Hovered = NAME_None;
    if (State == EState::Custom && !bAnalyzingPulse && Track && !Notes.IsEmpty() && View.X>0 && View.Y>0)
        for (int32 I = 0; I < UE_ARRAY_COUNT(JXWallHUD::CustomIconIds); ++I)
            if (JXWallHUD::CustomStatBox(View,I).IsInsideOrOn(Pointer))
            {
                Hovered = JXWallHUD::CustomIconIds[I];
                break;
            }
    UpdateIconPointer(2, Hovered);
}

void AJXWallConcert::TickUIAudio(APlayerController& PC, float Dt)
{
    if (UILastTurn >= 0. && GetWorld()->GetTimeSeconds() - UILastTurn > .14) StopRiftTurn();
    if (State != EState::Custom || WristUI) return;
    int32 W=0,H=0;
    float X=0.f,Y=0.f;
    PC.GetViewportSize(W,H);
    const bool bPointer = PC.bShowMouseCursor && !(GEngine && GEngine->IsStereoscopic3D()) && PC.GetMousePosition(X,Y);
    UpdateCustomIconHover(bPointer ? FVector2D(X,Y) : FVector2D(-1,-1), FVector2D(W,H));
    for (int32 I = 0; I < UE_ARRAY_COUNT(CustomIconLift); ++I)
    {
        const FName Id = JXWallHUD::CustomIconIds[I];
        const bool bRaised = IconPointers[0]==Id || IconPointers[1]==Id || IconPointers[2]==Id;
        CustomIconLift[I] = FMath::FInterpTo(CustomIconLift[I], bRaised ? 1.f : 0.f, Dt, 16.f);
    }
}

void AJXWallConcert::Draw(AHUD& Hud, float W, float H) const
{
    using namespace JXWallHUD;
    if(State==EState::Practice)return; // The stereo practice board owns its cues.
    auto* WallHUD = Cast<AJXWallHUD>(&Hud);
    if (!WallHUD || !WallHUD->WallCanvas() || W <= 0.f || H <= 0.f) return;
    if (IsOpeningPlaying())
    {
        OpeningSession->Draw(*WallHUD, FVector2D(W,H));
        return;
    }
    const FVector2D View(W, H), Middle = View * .5;
    // Widening the peripheral fields must not enlarge the central rings,
    // shift the aim point, or alter how fast the warning closes.
    const float S = LayoutScale(WallHUD->IsPaintingCues()?FVector2D(H,H):View);
    const FPainter Pen{Hud, *WallHUD->WallCanvas(), HudFont(*WallHUD), S};
    if (IsTitleShowing())
    {
        const auto Paint = [&](UCanvas& Target, FVector2D Extent)
        {
            const bool bPanel = &Target != WallHUD->WallCanvas();
            const float Unit = LayoutScale(Extent);
            const FPainter Print{Hud, Target, Pen.Font, Unit};
            BWKit::FHUDPaint D(Hud,Target,Extent,bPanel);
            if(!bPanel)
            {
                D.Zoom*=.92f;
                D.Origin=(Extent-FVector2D(1920,1080)*D.Zoom)*.5;
            }
            const float In=FMath::SmoothStep(.05f,1.f,TitleElapsed);
            const float Out=FMath::SmoothStep(0.f,.8f,TitleExitElapsed);
            D.Title(In*(1.f-Out));
            const float Reveal = FMath::SmoothStep(1.12f, FJXTitleTouch::ReadyAt, TitleElapsed)
                * (1.f - FMath::SmoothStep(0.f, .32f, TitleExitElapsed));
            if (Reveal <= 0.f) return;
            const float Alpha = Reveal * (.82f + .18f * FMath::Cos((TitleElapsed - FJXTitleTouch::ReadyAt) * 1.85f));
            const FVector2D Prompt(Extent.X * .5, Extent.Y * FJXTitleTouch::PromptV);
            constexpr TCHAR Hint[] = TEXT("触碰开始");
            const float Advance = (bPanel ? 27.f : 22.f) * Unit;
            for (int32 I = 0; I < UE_ARRAY_COUNT(Hint) - 1; ++I)
                Print.Caption(Prompt + FVector2D((I - 1.5) * Advance, 0.), FString::Chr(Hint[I]), bPanel ? 21.f : 16.f, Alpha);
            float Proximity = 0.f;
            const float PixelsPerCm = Extent.X / FJXTitleTouch::WidthCm;
            if (bPanel && TitleTouch && TitleExitElapsed < 0.f)
            {
                // The title board obscures the hands. Give the player a short
                // fingertip glint only during the last part of the approach.
                for (const FJXTitleTouch::FFinger& Finger : TitleTouch->Fingers)
                {
                    const FVector& Tip = Finger.Position;
                    if (!Finger.bValid || Tip.X < -17. || Tip.X > 3. ||
                        FMath::Abs(Tip.Y) > 17. || FMath::Abs(Tip.Z) > 9.) continue;
                    const FVector2D P = Prompt + FVector2D(Tip.Y, -Tip.Z) * PixelsPerCm;
                    const float Near = FMath::SmoothStep(-17.f, -1.f, float(Tip.X));
                    if (FMath::Abs(Tip.Y) <= FJXTitleTouch::HalfWidthCm &&
                        FMath::Abs(Tip.Z) <= FJXTitleTouch::HalfHeightCm) Proximity = FMath::Max(Proximity, Near);
                    const FVector2D R(PixelsPerCm * .36f, 0.);
                    Target.K2_DrawLine(P - R, P + R, 4.f, FLinearColor(1.f, 1.f, 1.f, Near * Reveal));
                }
            }
            const double Start = Advance * 2.67;
            const double End = bPanel ? PixelsPerCm * FJXTitleTouch::HalfWidthCm : Unit * 99.;
            for (double Sign : {-1., 1.})
            {
                const FVector2D Axis(Sign, 0.);
                Target.K2_DrawLine(Prompt + Axis * Start, Prompt + Axis * FMath::Lerp(Start, End, Reveal),
                    1.f + Proximity * 2.f, FLinearColor(1.f, 1.f, 1.f, Alpha * (.42f + .58f * Proximity)));
            }
        };
        if (TitleTouch && TitleTouch->bLocated)
        {
            TitleTouch->bPresented = WallHUD->DrawOpeningStereo(TitleTouch.Get(), Paint);
            if (TitleTouch->bPresented) return;
        }
        WallHUD->ReleaseOpeningStereo();
        Paint(*WallHUD->WallCanvas(), View);
        return;
    }
    const auto Offset = [S](double X, double Y) { return FVector2D(X, Y) * S; };
    const auto NoteBeat = [this](const FNote& Note)
    {
        if (Note.Attack && !Note.bHeavyOnly) return Note.Time;
        return Note.DefenseBeat >= 0. ? Note.DefenseBeat : GuardPerfectCueTime(Note.Time);
    };
    const auto NoteKind = [](const FNote& Note)
    {
        if (!Note.Attack || Note.bHeavyOnly) return EPromptKind::Guard;
        return Note.bChairDouble || Note.HasHeavyProjectile() ? EPromptKind::DoublePunch : EPromptKind::Punch;
    };
    FVector2D Mouse(-1., -1.);
    float MouseX = 0.f, MouseY = 0.f;
    if (Hud.PlayerOwner && Hud.PlayerOwner->bShowMouseCursor && Hud.PlayerOwner->GetMousePosition(MouseX, MouseY))
        Mouse = FVector2D(MouseX, MouseY);

    if (State == EState::Rules || State == EState::CityRewards || State == EState::ChartAuthor ||
        State == EState::Custom || State == EState::Results)
        WallHUD->DrawNotice(View, nullptr);

    // Gameplay can advance after the wrist update. Keep the legacy fallback
    // off screen until the new page has actually tried to load.
    if (WristUI && !WristUI->TriedPage(int32(State)) &&
        (State==EState::Rules || State==EState::CityRewards || State==EState::Loading))
        return;
    if (WristUI && (WristCapturesInput() || WristUI->bReadingRules || WristUI->bLoadingWorld ||
        State==EState::Paused))
    {
        WallHUD->DrawNotice(View,nullptr);
        return;
    }
    if (State == EState::Rules)
    {
        // Fallback for missing spatial assets. Follow the same reading order
        // as the arc and retain the two existing click targets.
        const FPosterInk Theme;
        Pen.Panel(RulesPanel(View),29.,FLinearColor(.031f,.027f,.046f,.94f),FLinearColor(.006f,.007f,.014f,.94f));
        const FVector2D Top = RulesPanel(View).Min;
        const auto Type = [&](double X, double Y, const FString& Text, float Size, FLinearColor Color, double Width)
        {
            Pen.Type(Top + Offset(X,Y),Text,Size,Color,Width);
        };
        Type(24,35,TEXT("游戏规则"),28.f,Theme.Text,178.);
        Type(238,35,TEXT("可以任意打破房间中的墙体"),16.f,Theme.Detail,405.);
        const double Phase = FMath::Fmod(FPlatformTime::Seconds(),3.4);
        const float Remaining = float(FMath::Clamp(1.-Phase/JXWallCueLayout::RingSeconds,0.,1.));
        const auto& Guide=AttackGuide();
        const TCHAR* Actions[] = {Guide.Single, Guide.Pair, TEXT("防守")};
        const TCHAR* Gestures[] = {Guide.SingleHint, Guide.PairHint, TEXT("双拳抬起，前臂竖直")};
        const FLinearColor Tints[] = {White,DoublePunchColor,GuardColor};
        for (int32 Card=0; Card<3; ++Card)
        {
            const double X = 24. + 215.*Card;
            const FVector2D Center = Top + Offset(X + 142.,119.);
            Pen.CueArc(Center,14.f,Tints[Card],1.6f);
            Pen.CueArc(Center,14.f+15.f*Remaining,Tints[Card],2.3f);
            Type(X,119,FString::Printf(TEXT("%02d"),Card+1),48.f,Theme.Main,95.);
            Type(X,181,Actions[Card],22.f,Theme.Text,180.);
            Type(X,221,Gestures[Card],14.f,Theme.Detail,186.);
        }
        Type(24,269,TEXT("双圈重合时行动，侧身或下蹲闪避"),14.f,Theme.Detail,620.);
        const int32 Hover = RulesButtonAt(Mouse, View);
        for (int32 I=0; I<2; ++I)
        {
            const FBox2D Button = RulesBox(View,I);
            Pen.Type(Button.GetCenter(),I == 0 ? TEXT("开始游戏") : TEXT("返回选曲"),
                (I == 0 ? 20.f : 16.f) + (Hover == I ? 2.f : 0.f),
                Hover == I || I == 1 ? Theme.Back : Theme.Main,Button.GetSize().X/S-8.,true);
        }
        return;
    }

    if (State == EState::CityRewards)
    {
        // Text-only backup when the physical cards cannot be loaded.
        const FPosterInk Theme;
        const FBox2D Panel = RewardsPanel(View);
        Pen.Panel(Panel,29.,FLinearColor(.031f,.027f,.046f,.94f),FLinearColor(.006f,.007f,.014f,.94f));
        Pen.Type(Panel.Min + Offset(26,42),TEXT("拳套印记"),29.f,Theme.Text,415.);
        const FBox2D Back = RewardsBackBox(View);
        Pen.Type(Back.GetCenter(),TEXT("返回"),Back.IsInsideOrOn(Mouse)?19.f:16.f,Theme.Back,90.,true);

        for (int32 Choice=0; Choice<4; ++Choice)
        {
            const auto Cosmetic = ECityCosmetic(Choice);
            const bool bUnlocked = IsCityCosmeticUnlocked(Cosmetic);
            const bool bEquipped = CityRewards.Equipped == Cosmetic;
            const FBox2D Box = RewardBox(View,Choice);
            const bool Focus = Box.IsInsideOrOn(Mouse);
            const FLinearColor Color = Focus ? Theme.Back : bEquipped ? Theme.Main : Theme.Text;
            const auto Type = [&](double X,double Y,const FString& Text,float Size,FLinearColor Tint,double Width,bool Center=false)
            {
                Pen.Type(Box.Min+Offset(X,Y),Text,Size,Tint,Width,Center);
            };
            Type(0,39,FString::Printf(TEXT("%02d"),Choice+1),Focus?38.f:35.f,Focus?Theme.Back:Theme.Main,72.);
            Type(85,39,GloveLabel(Cosmetic),19.f,Color,100.);
            const auto Progress = [&](double Y,const TCHAR* Goal,int32 Value,int32 Target)
            {
                Type(212,Y,Goal,13.f,Theme.Detail,143.);
                Type(426,Y,FString::Printf(TEXT("%d / %d"),FMath::Min(Value,Target),Target),13.f,
                    Value >= Target ? Theme.Main : Theme.Detail,133.,true);
            };
            switch (Cosmetic)
            {
                case ECityCosmetic::Default: Type(212,39,TEXT("基础配色"),13.f,Theme.Detail,184.); break;
                case ECityCosmetic::Thunder: Progress(39,TEXT("累计闪避"),CityRewards.Dodges,GloveDodgeGoal); break;
                case ECityCosmetic::Fire: Progress(39,TEXT("单局 Perfect"),CityRewards.BestPerfects,GlovePerfectGoal); break;
                case ECityCosmetic::Wind:
                    Progress(23,TEXT("天体回廊"),CityRewards.AstralScore,GloveScoreGoal());
                    Progress(55,TEXT("倒悬之城"),CityRewards.CityScore,GloveScoreGoal());
                    break;
            }
            Type(563,39,bEquipped?TEXT("使用中"):bUnlocked?TEXT("装备"):TEXT("未解锁"),
                Focus?17.f:15.f,bUnlocked?Color:Theme.Detail,93.,true);
        }
        Pen.Type(Panel.Min+Offset(26,454),CityRewardStatus,13.f,Theme.Back,610.);
        return;
    }

    if (State == EState::Songs)
    {
        if (!RiftSelect || !RiftSelect->Active() || RiftSelect->Closing()) return;
        if (const auto Button = RiftSelect->ShortcutButton(View); Button.IsSet())
        {
            const FPosterInk Theme;
            const bool Hover = Button->IsInsideOrOn(Mouse);
            const FVector2D Center = Button->GetCenter();
            const auto Accent = Hover ? Theme.Back : Theme.Main;
            Pen.Type(Center-Offset(46.,0.),TEXT("J"),17.f,Accent,22.,true);
            Pen.Line(Center-Offset(28.,8.),Center+Offset(-28.,8.),Accent);
            Pen.Type(Center+Offset(19.,0.),TEXT("调试音谱"),Hover ? 17.f : 16.f,
                Hover ? Accent : Theme.Text,94.,true);
        }
        WallHUD->DrawNotice(View, *Message.Left(65));
        return;
    }
    // The transparent import page handles the same interaction plane for both eyes.
    if (State == EState::Custom) return;

    if (State == EState::ChartAuthor && Track)
    {
        const double Duration=Track->Seconds();
        const bool bRunning=bPreview && !bAudioDone;
        const bool bBoss=Playhead>=ChartWindow.BossStart;
        const bool bRecordable=bBoss || ChartWindow.IsMob(Playhead);
        const FJXWallChartLayout Layout(View);
        if(ChartTouch)
        {
            const int32 Side=ChartTouch->Owner>=0?ChartTouch->Owner:ChartTouch->Hover;
            Mouse=Side>=0?ChartTouch->Fingers[Side].Pixel:FVector2D(-1.,-1.);
        }
        else if(WallHUD->IsPaintingCues() && Hud.PlayerOwner && Mouse.X>=0. && Mouse.Y>=0.)
        {
            int32 PX=0,PY=0;
            Hud.PlayerOwner->GetViewportSize(PX,PY);
            const FJXWallChartLayout InputGrid(FVector2D(PX,PY));
            Mouse=Layout.Origin+(Mouse-InputGrid.Origin)*(Layout.Scale/InputGrid.Scale);
        }
        Pen.Panel(Layout.Panel(),29.,FLinearColor(.031f,.027f,.046f,.97f),FLinearColor(.006f,.007f,.014f,.955f));
        const FBox2D Timeline=Layout.Timeline(), Overview=Layout.Overview();
        const FPosterInk Theme;
        const auto Type=[&](FVector2D At,const FString& Text,float Size,FLinearColor Color,double Width,bool Center=false)
        {
            Pen.Type(At,Text,Size,Color,Width,Center);
        };
        // The live clock is the anchor. Changing precision or a dirty flag
        // cannot push the file controls out of their existing hit regions.
        Type(Layout.At(28,47),FString::Printf(TEXT("%.3f"),Playhead),35.f,Theme.Main,186.);
        Type(Layout.At(226,49),FString::Printf(TEXT("/ %.3f 秒"),Duration),13.f,Theme.Detail,146.);
        Type(Layout.At(390,47),(Song!=2?WorldLabel(Songs[Song]):PulsePreset==INDEX_NONE?FPaths::GetBaseFilename(LocalPath):FString(JXPulseLibrary::Songs[PulsePreset].Title))+(bPulseHard?TEXT("  困难模式"):TEXT("  普通模式")),16.f,Theme.Text,162.);
        FString Status=FString::Printf(TEXT("%d 拍"),CityRecordedMarks.Num());
        if(ChartWindow.FirstHand>=0)
        {
            const int32 Hands=Algo::CountIf(CityRecordedMarks,[this](const auto& Mark)
                {return Mark.Sample<=ChartWindow.LastHand;});
            Status+=FString::Printf(TEXT("    手怪 %d"),Hands);
        }
        Type(Layout.At(576,47),Status,13.f,Theme.Detail,159.);
        if(bCityRecorderDirty || bChartDraftOnly)
            Type(Layout.At(756,47),bCityRecorderDirty?TEXT("未保存"):TEXT("已存草稿"),13.f,Theme.Back,74.);
        const TCHAR* Labels[]={TEXT("防守"),TEXT("单拳 / 攻击"),TEXT("双拳 / 重击")};
        const FLinearColor Colors[]={GuardColor,Theme.Text,DoublePunchColor};

        using EButton=FJXWallChartLayout::EButton;
        const auto Button=[&](EButton Id,const TCHAR* Text,FLinearColor Color,float Points=13.f)
        {
            const FBox2D Box=Layout.Button(Id);
            const bool Hover=Box.IsInsideOrOn(Mouse);
            const bool Main=Id==EButton::Play;
            const auto Tint=Main?(Hover?Theme.Back:Theme.Main):
                (Hover?FLinearColor(.135f,.101f,.187f):FLinearColor(.044f,.040f,.059f));
            Pen.Panel(Box,9.,Tint,Tint);
            Type(Box.GetCenter(),Text,Points+(Hover?1.5f:0.f),Main?FLinearColor(.008f,.007f,.012f):
                Hover?Theme.Back:Color,Box.GetSize().X/S-8.,true);
        };
        Button(EButton::Play,bRunning?TEXT("暂停"):TEXT("播放"),Theme.Main,18.f);
        Button(EButton::Save,TEXT("保存"),Theme.Main,16.f);
        Button(EButton::Exit,PausedSong?TEXT("返回关卡"):TEXT("返回选曲"),Theme.Back,15.f);
        Button(EButton::Undo,TEXT("撤销"),ChartUndo.IsEmpty()?Theme.Detail:Theme.Text);
        Button(EButton::Restore,PausedSong?TEXT("恢复原谱"):bPulseHard?TEXT("恢复初始谱"):TEXT("恢复自动谱"),Theme.Text);
        const bool bCanDelete=CityRecordedMarks.IsValidIndex(ChartSelection) &&
            !ChartWindow.IsFixed(CityRecordedMarks[ChartSelection].Sample);
        Button(EButton::Delete,TEXT("删除选中"),bCanDelete?Theme.Back:Theme.Detail);
        Button(EButton::ZoomIn,TEXT("放大"),Theme.Text);
        Button(EButton::ZoomOut,TEXT("缩小"),Theme.Text);
        Button(EButton::Follow,bChartFollow?TEXT("跟随中"):TEXT("跟随播放"),bChartFollow?Theme.Main:Theme.Text);
        Button(EButton::AddBlock,TEXT("添加防守"),bBoss?Colors[0]:Theme.Detail,15.f);
        Button(EButton::AddAttack,TEXT("添加攻击"),bRecordable?Colors[1]:Theme.Detail,15.f);
        Button(EButton::AddHeavy,bBoss && Song<2?TEXT("添加重击"):TEXT("添加双拳"),bRecordable?Colors[2]:Theme.Detail,15.f);

        // Keep only the functional tracks, ticks and playhead. The overview's
        // thin top line is elapsed time, its lower line is the zoom window.
        const double OverviewWidth=Overview.GetSize().X;
        const double ProgressX=Overview.Min.X+OverviewWidth*FMath::Clamp(Playhead/Duration,0.,1.);
        const double WindowX=Overview.Min.X+OverviewWidth*ChartViewStart/Duration;
        const double WindowEndX=Overview.Min.X+OverviewWidth*(ChartViewStart+ChartViewLength)/Duration;
        FLinearColor Grid=Theme.Detail;
        Grid.A=.32f;
        Pen.Rect(FBox2D(Overview.Min,FVector2D(Overview.Max.X,Overview.Min.Y+2*S)),Grid);
        Pen.Rect(FBox2D(Overview.Min,FVector2D(ProgressX,Overview.Min.Y+2*S)),Theme.Main);
        Pen.Rect(FBox2D(FVector2D(WindowX,Overview.Max.Y-3*S),FVector2D(WindowEndX,Overview.Max.Y)),Theme.Main);
        // Use the same horizontal mapping as the editable diamonds.
        Type(Layout.At(28,175),TEXT("波形定位"),11.f,Theme.Detail,97.);
        const int32 Bins=FMath::Clamp(FMath::RoundToInt(Timeline.GetSize().X),256,1536);
        const double Pixels=Timeline.GetSize().X/Bins;
        const double BinsPerSecond=double(Track->Rate)/FMath::Max(1,Track->Hop);
        const double CenterY=Layout.At(0,175).Y;
        FLinearColor WaveInk=Theme.Main;
        WaveInk.A=.73f;
        for(int32 Column=0;Column<Bins;++Column)
        {
            const double Time=ChartViewStart+ChartViewLength*Column/Bins;
            const int32 First=FMath::FloorToInt(Time*BinsPerSecond);
            const int32 Stop=FMath::Min(Track->Levels.Num(),FMath::CeilToInt((Time+ChartViewLength/Bins)*BinsPerSecond));
            float Peak=0.f;
            for(int32 I=First;I<Stop;++I)Peak=FMath::Max(Peak,Track->Levels[I]);
            const double X=Timeline.Min.X+Column*Pixels;
            const double Height=S*FMath::Min(10.,double(Peak)*17.);
            if(Height>.1)Pen.Rect(FBox2D(FVector2D(X,CenterY-Height),FVector2D(X+Pixels,CenterY+Height)),WaveInk);
        }
        const double Interval=ChartViewLength<=6.?1.:ChartViewLength<=24.?2.:ChartViewLength<=60.?5.:10.;
        for(double At=FMath::CeilToDouble(ChartViewStart/Interval)*Interval;At<=ChartViewStart+ChartViewLength;At+=Interval)
        {
            const double X=Timeline.Min.X+Timeline.GetSize().X*(At-ChartViewStart)/ChartViewLength;
            Pen.Rect(FBox2D(FVector2D(X,Timeline.Min.Y),FVector2D(X+S,Timeline.Max.Y)),Grid);
            Type(FVector2D(X,Timeline.Max.Y)+Offset(0,10),TimeLabel(At),10.f,Theme.Detail,47.,true);
        }
        for(int32 Row=0;Row<3;++Row)
        {
            const double Y=Layout.LaneY(Row);
            Type(Layout.At(28,Y),Labels[Row],13.f,Colors[Row],97.);
            Pen.Rect(Layout.Box(137,Y-.5,815,1.2),Grid);
        }
        if(Playhead>=ChartViewStart && Playhead<=ChartViewStart+ChartViewLength)
        {
            const double X=Timeline.Min.X+Timeline.GetSize().X*(Playhead-ChartViewStart)/ChartViewLength;
            Pen.Line(FVector2D(X,CenterY-11*S),FVector2D(X,Timeline.Max.Y),Theme.Main,1.8f);
        }
        // The City entrance volley has no editable TSV row. Show only its perfect guard time.
        if(ChartWindow.EntranceGuard>=0.)
        {
            const double At=ChartWindow.EntranceGuard;
            const double X=Overview.Min.X+OverviewWidth*At/Duration;
            Pen.Line(FVector2D(X,Overview.Min.Y+5*S),FVector2D(X,Overview.Min.Y+9*S),Colors[0]);
            if(At>=ChartViewStart && At<=ChartViewStart+ChartViewLength)
            {
                const FVector2D Pixel(Timeline.Min.X+Timeline.GetSize().X*(At-ChartViewStart)/ChartViewLength,
                    Layout.At(0,Layout.LaneY(0)).Y);
                Pen.Diamond(Pixel,5.f,Colors[0]);
                Type(Pixel-Offset(0,23),TEXT("首防 · 固定"),10.f,Colors[0],85.,true);
            }
        }
        for(int32 MarkIndex=0;MarkIndex<CityRecordedMarks.Num();++MarkIndex)
        {
            const FCityRecordedMark& Mark=CityRecordedMarks[MarkIndex];
            const double Seconds=double(Mark.Sample)/Track->Rate;
            const int32 Lane=Mark.Lane();
            const double MiniX=Overview.Min.X+OverviewWidth*Seconds/Duration;
            Pen.Line(FVector2D(MiniX,Overview.Min.Y+(5.+6.*Lane)*S),FVector2D(MiniX,Overview.Min.Y+(9.+6.*Lane)*S),Colors[Lane]);
            const double Fraction=(Seconds-ChartViewStart)/ChartViewLength;
            if(Fraction<0. || Fraction>1.)continue;
            const FVector2D Pixel(Timeline.Min.X+Timeline.GetSize().X*Fraction,Layout.At(0,Layout.LaneY(Lane)).Y);
            Pen.Diamond(Pixel,MarkIndex==ChartSelection?8.f:5.f,Colors[Lane]);
            if(MarkIndex==ChartSelection)
            {
                Pen.Arc(Pixel,13.f,1.,Theme.Back,1.8f);
                Pen.Line(FVector2D(Pixel.X,CenterY-11*S),Pixel-Offset(0,13),Theme.Back,1.f);
            }
            if(bRunning && Playhead>=Seconds && Playhead-Seconds<.12)
                Pen.Arc(Pixel,17.f,1.,Colors[Lane],2.f);
            if(ChartWindow.IsFixed(Mark.Sample))
                Type(Pixel-Offset(0,23),Mark.Sample==ChartWindow.FirstHand?
                    TEXT("首拍 · 固定"):TEXT("末拍 · 固定"),10.f,Colors[Lane],85.,true);
        }
        const FString RangeHint=Song==2?
            FString::Printf(TEXT("小怪   %.3f 秒前     BOSS   %.3f 秒起     转场至少 %.1f 秒"),
                ChartWindow.BossStart,ChartWindow.BossStart,PulseTransitionSeconds):FString::Printf(TEXT("小怪   %.3f 至 %.3f 秒前          BOSS   %.3f 秒起"),
            ChartWindow.MobStart,ChartWindow.MobEnd,ChartWindow.BossStart);
        Type(Layout.At(28,394),RangeHint,11.f,Theme.Detail,558.);
        if(PLATFORM_ANDROID)
        {
            const TCHAR* Extra[]={TEXT("−5 ms"),TEXT("+5 ms"),TEXT("回听")};
            for(int32 I=0;I<3;++I)
            {
                const auto Box=FJXChartTouch::Extra(Layout,FJXChartTouch::Earlier+I);
                Type(Box.GetCenter(),Extra[I],15.f,Box.IsInsideOrOn(Mouse)?Theme.Back:Theme.Main,92.,true);
            }
        }
        else Type(Layout.At(659,394),TEXT("1 防守   2 单拳   3 双拳 / 重击    [ ] 微调 5 ms"),11.f,Theme.Detail,293.);
        const FBox2D Record=Layout.RecordPad();
        FString PadText=bBoss?TEXT("跟拍录制    防守 / 攻击"):TEXT("跟拍录制    单拳");
        if(PLATFORM_ANDROID)PadText=bBoss?TEXT("跟拍录制    左手防守 / 右手攻击"):TEXT("跟拍录制    单拳");
        if(!bRecordable)
            PadText=Playhead<ChartWindow.MobStart?
                FString::Printf(TEXT("%.3f 秒起录小怪拍"),ChartWindow.MobStart):
                FString::Printf(TEXT("%.3f 秒起录 BOSS 拍"),ChartWindow.BossStart);
        Type(Record.GetCenter(),PadText,15.f,Record.IsInsideOrOn(Mouse)?Theme.Back:Theme.Main,423.,true);
        Type(Layout.At(28,490),CityRecorderMessage,12.f,Theme.Text,687.);
        if(CityRecordedMarks.IsValidIndex(ChartSelection))
            Type(Layout.At(741,490),FString::Printf(TEXT("%.3f 秒   %s"),
                double(CityRecordedMarks[ChartSelection].Sample)/Track->Rate,PLATFORM_ANDROID?TEXT("已选中"):TEXT("J 回听选中拍")),12.f,Theme.Back,211.);
        if(ChartTouch)
            for(const auto& Finger:ChartTouch->Fingers)
                if(Finger.Inside)
                {
                    Pen.Diamond(Finger.Pixel,9.f,FLinearColor::Black,4.f);
                    Pen.Diamond(Finger.Pixel,9.f,Finger.Contact?DoublePunchColor:FLinearColor::White,2.f);
                }
        return;
    }

    // Audio gain is independent of interaction once the stage is playable.
    if (State == EState::Preroll || (State == EState::Loading && bRiftRound))
    {
        WallHUD->DrawNotice(View,TEXT(""));
        return;
    }
    const bool bBreach = IsBreachBattle();
    const bool bFixedBattle = IsCityPrototype();
    const bool bPulseBattle = IsPulseGroveStage();
    const bool bSharedCues = bFixedBattle || bPulseBattle;
    const bool bCityRewardStage = IsCityRewardStage();
    const double DrawPlatform = bBreach ? FPlatformTime::Seconds() : 0.;
    const double DamageAge = DrawPlatform - BreachDamageTime;
    if (bBreach)
    {
        const EJXDamageOverlay Style = bCityRewardStage ? EJXDamageOverlay::CitySmoke :
            IsAstralBossStage() ? EJXDamageOverlay::Lightning : EJXDamageOverlay::Prism;
        WallHUD->DrawDamageOverlay(Pen.Canvas, View, DamageAge, GetTypeHash(BreachDamageTime), Style);
    }

    using namespace JXWallCueLayout;
    const FVector2D StatusOrigin = bSharedCues ? FVector2D(W - 222.f * S, 18.f * S) : Offset(23, 18);
    const FBox2D StatusBox(StatusOrigin, StatusOrigin + (bSharedCues ? Offset(199,55) : Offset(313,84)));
    // Project the animated torso, not the gameplay proxy or the moving projectile origin.
    TOptional<FVector> Body;
    if (IsValid(Boss) && !Boss->IsHidden() && bSharedCues)
    {
        if (GetAstralBoss()) Body = AstralChestLocation();
        else
        {
            const USkeletalMeshComponent* Mesh = bPulseBattle ?
                Boss->FindComponentByClass<USkeletalMeshComponent>() : CityMageBody.Get();
            const FName Torso = bPulseBattle ? TEXT("spine_02") : TEXT("Chest");
            if (Mesh && Mesh->IsRegistered() && Mesh->IsVisible())
                Body = Mesh->DoesSocketExist(Torso) ? Mesh->GetSocketLocation(Torso) : Mesh->Bounds.Origin;
        }
    }
    FVector2D AnchorPixel = Middle;
    const bool bHasAnchor = IsValid(Boss) && !Boss->IsHidden() && Hud.PlayerOwner &&
        ProjectBossAnchor(*Hud.PlayerOwner, *Boss, View, AnchorPixel, Body, bSharedCues);
    // The final audio update can finish the round before the HUD gets its last render.
    const bool bAtResult = State == EState::Tail || State == EState::Results;
    const bool bFinalManualFrame = bWon && bAtResult && AstralFinalPhase==EAstralFinalPhase::None &&
        ManualBeats.IsValidIndex(NextManualBeatCenter) && Track && Playhead >= Track->Seconds();
    const bool bFatalManualFrame = (State == EState::CityDefeated || (!bWon && bAtResult)) && PlayerHP == 0 && Notes.IsValidIndex(BreachFlashCue) &&
        ManualBeats.IsValidIndex(NextManualBeatCenter) && ManualBeats[NextManualBeatCenter].Time <= BreachFlashTime;
    const bool bXR=WallHUD->IsPaintingCues();
    const auto RingTime=[&](double Target)
    {
        // Lock back to the audio clock before contact, even after a long frame.
        if(!bXR || RingFrameAt<0.)return Playhead;
        return FMath::Lerp(Playhead,RingClock,FMath::SmoothStep(0.,.10,Target-Playhead));
    };
    const bool bPulseOpening = bPulseBattle && !bPulsePlayerOpened;
    const bool bChairPhase = PulseChairs && Playhead < PulseChairs->Combat;
    const bool bPulseFreeBreak = bPulseBattle && Playhead < PulseFreeBreakSeconds &&
        (!PulseChairs || Playhead < PulseChairs->FirstChair-JXWallCueLayout::CountInSeconds);
    const bool bSwarmOpening = HasManualBreachOpening() && !IsBreachBossCombatOpen();
    const bool bOpening = State == EState::Playing && (bPulseOpening || bPulseFreeBreak || bSwarmOpening || bChairPhase);
    const float RimScale=bXR?JXXRInteraction::RingScale:1.f;
    const double BossLead=bXR?JXXRInteraction::BossLead:RingSeconds;
    if (bXR && !bOpening)
        AnchorPixel=KeepVisible(AnchorPixel,View,false,-2.,DrawPlatform,CueCenter,CueCenterAt,CueCenterKey);
    const FLayout Cues = bSharedCues ? PlaceOnBody(View, AnchorPixel, S, StatusBox) : Place(View, AnchorPixel, S, StatusBox);
    const float Padding = AstralOculus.IsValid() ? AstralOculus->CountdownStartPadding :
        GetDefault<AJXAstralOculusSwarm>()->CountdownStartPadding;
    const float RingStart = bXR ? (bOpening ? MobLimit : JXXRInteraction::BossOuterRatio)*H/S :
        StartRadius(View, S, bSharedCues && !bOpening ? Padding*1.20f : Padding);
    const FPainter CuePen{Hud, *WallHUD->WallCanvas(), Pen.Font, float(Cues.Scale)};
    const auto IncomingKind = [&](const FNote& Note)
    {
        if (!bFixedBattle) return EPromptKind::Guard;
        // A yellow can share its charge with a later red marker. The normal defense cue keeps its own timing.
        const int32 Source = Note.ManualResponseBeat != INDEX_NONE ? Note.ManualResponseBeat : Note.ManualBeat;
        if (ManualBeats.IsValidIndex(Source))
            return RecordedPromptKind(ManualBeats[Source].Lane);
        return Note.HasHeavyProjectile() ? EPromptKind::HeavyIncoming : EPromptKind::Guard;
    };
    const auto LogArrival = [&]()
    {
        const double Age = DrawPlatform - BreachFlashPlatform;
        if (!bBreach || Age < 0. || Age >= ArrivalFlashSeconds || !Notes.IsValidIndex(BreachFlashCue)) return;
        if (!bHasAnchor) return;
        const EPromptKind Kind = IncomingKind(Notes[BreachFlashCue]);
        const ELane Lane = LaneFor(Kind);
        const FVector2D Ring = Cues.Center(Lane);
        if (LastBreachDefenseRingLog != BreachFlashCue)
        {
            LastBreachDefenseRingLog = BreachFlashCue;
            UE_LOG(LogTemp, Display, TEXT("JX_BREACH defenseRing run=%u cue=%s target=%.6f frame=%.6f platform=%.6f blocked=%d world=0 edge=0 action=%s lane=%s x=%.2f y=%.2f rowX=%.2f rowY=%.2f scale=%.5f bodyX=%.2f bodyY=%.2f empowered=%d"),
                PlaybackRun, *Notes[BreachFlashCue].Id.ToString(), BreachFlashTime, FrameSongTime,
                FPlatformTime::Seconds(), bBreachFlashBlocked, PromptName(Kind), SlotName(Lane), Ring.X, Ring.Y,
                Cues.RowCenter.X, Cues.RowCenter.Y, Cues.Scale, AnchorPixel.X, AnchorPixel.Y, EmpoweredGuardCues.Contains(BreachFlashCue));
        }
    };

    const auto DrawAim = [&]()
    {
        if (!UsesGloveAim())
        {
            if (!bXR) Pen.Crosshair(Middle);
            return;
        }
        if (!GloveTracking || !Hud.PlayerOwner) return;
        for (int32 Side = 0; Side < 2; ++Side)
        {
            const TOptional<FVector> Point = GloveTracking->AimPoint(Side);
            FVector2D Pixel;
            if (Point && ProjectCue(*Hud.PlayerOwner,*Point,View,Pixel) &&
                Pixel.X >= 0. && Pixel.Y >= 0. && Pixel.X < W && Pixel.Y < H)
                Pen.Crosshair(Pixel);
        }
    };
    // The wrist UI owns results and all navigation. Never draw a second screen
    // or leave a clickable rectangle behind after the score has faded.
    if (State == EState::Results && !bFinalManualFrame && !bFatalManualFrame)
    {
        LogArrival();
        if (!bResultsPointer && !WristUI) DrawAim();
        return;
    }

    if (State == EState::Playing && AstralFinalPhase != EAstralFinalPhase::None)
    {
        WallHUD->DrawNotice(View, TEXT(""));
        return;
    }
    if (State == EState::CityDefeated && !bFatalManualFrame)
    {
        LogArrival();
        WallHUD->DrawNotice(View, TEXT("生命耗尽"));
        return;
    }
    if (State == EState::Paused || State == EState::Loading || (State == EState::Tail && !bFinalManualFrame && !bFatalManualFrame))
    {
        WallHUD->DrawNotice(View, State == EState::Paused ? TEXT("暂停") :
            State == EState::Loading ? TEXT("正在载入异世界") : TEXT(""));
        return;
    }

    const bool bNeedsBreach = bPulseBattle ? bPulseOpening : !bAstralPlayerOpened;
    double FirstTarget = -1.;
    EPromptKind FirstAction = EPromptKind::Punch;
    if (State == EState::Playing && Attacks == 0 && Blocks == 0 && Misses == 0)
    {
        if (bSwarmOpening)
        {
            // Prefer the actual first survivor of a late wall opening over the saved first mark.
            if (const auto* First = AstralOculus.IsValid() ? AstralOculus->FirstPlayableCue() : nullptr)
            {
                FirstTarget = First->Time;
                if (First->bDouble) FirstAction = EPromptKind::DoublePunch;
            }
            else if (bNeedsBreach && !AstralEyeBeats.IsEmpty())
            {
                FirstTarget = AstralEyeBeats[0].Time;
                if (AstralEyeBeats[0].bDouble) FirstAction = EPromptKind::DoublePunch;
            }
        }
        else if (bChairPhase && PulseChairs->FirstChair >= 0.)
        {
            FirstTarget = PulseChairs->FirstChair;
            if (Notes.IsValidIndex(PulseChairs->Skipped)) FirstAction=NoteKind(Notes[PulseChairs->Skipped]);
        }
        else if (bPulseBattle)
        {
            // The active plan excludes missed openings. Its order follows animation lead
            // time, so an earlier punch can follow a later guard in this list.
            for (int32 Cue : BreachPlanOrder)
            {
                const FNote& Note = Notes[Cue];
                if (FirstTarget >= 0. && BreachPlanStart(Note) > FirstTarget) break;
                const double Target = NoteBeat(Note);
                if (FirstTarget < 0. || Target < FirstTarget)
                {
                    FirstTarget = Target;
                    FirstAction = NoteKind(Note);
                }
            }
        }
    }
    if (State==EState::Playing && PulseChairs && bPulsePlayerOpened && PulseChairs->bAttached &&
        Playhead < PulseChairs->FirstBossBeat && BreachPlanOrder.Contains(PulseChairs->NumChairs))
    {
        FirstTarget=PulseChairs->FirstBossBeat;
        FirstAction=NoteKind(Notes[PulseChairs->NumChairs]);
    }
    const int32 CountIn = CountInStep(Playhead, FirstTarget);
    const bool bCountIn = CountIn > 0;
    const bool bFreeBreak = bOpening && (bPulseFreeBreak || Playhead < OpeningFreeBreakTime());
    const double PerfectAge = Playhead - PerfectNoticeTime;
    const bool bPerfectNotice = PerfectAge >= 0. && PerfectAge < PerfectFadeTimes.InSeconds + PerfectHoldSeconds;
    if (!bCountIn && State==EState::Playing) DrawAim();
    if(State==EState::Playing)
    {
        BWKit::FHUDPaint D(Hud,*WallHUD->WallCanvas(),View,bXR);
        CombatKit::PlaceStatus(D,H);
        if(bOpening && (bNeedsBreach || bFreeBreak) && !bCountIn)
        {
            CombatKit::Glyph(D,CombatKit::Crop(48+256*BWKit::LevelId(Song),426,248,116),
                             bXR?960.f:218.f,112,bXR?360:248,bXR?168:116,FLinearColor::White);
        }
        else
        {
            FString TrackName;
            if(Song<2 && Songs.IsValidIndex(Song))
            {
                TrackName=Songs[Song].Title;
                int32 Slash;
                if(TrackName.FindChar(TEXT('/'),Slash)) TrackName.LeftInline(Slash);
            }
            else if(PulsePreset>=0 && PulsePreset<UE_ARRAY_COUNT(JXPulseLibrary::Songs))
                TrackName=JXPulseLibrary::Songs[PulsePreset].Title;
            else TrackName=FPaths::GetBaseFilename(LocalPath);
            CombatKit::Status(D,Pen,TrackName,PlayerHP,bBreach?GetPlayerMaxHP():MaxPlayerHP,
                              Playhead,Track?Track->Seconds():0.,Score);
            if(!bBreach)
                D.Eng(FString::Printf(TEXT("BOSS   %d / %d"),BossHP,MaxBossHP),bXR?1792:1811,
                    bXR?173:160,bXR?26:19,BWKit::Lilac(),1);
        }
    }


    const auto& Guide=AttackGuide();
    const auto ActionCaption = [&](bool Guarding, bool Double)
    {
        if (State!=EState::Playing) return;
        const auto Kind=Guarding?FJXActionHints::Guard:Double?FJXActionHints::Pair:FJXActionHints::Single;
        if (ActionHints.Offer(Kind, Playhead))
            UE_LOG(LogTemp,Display,TEXT("JX_HINT song=%d run=%u kind=%s t=%.3f"),Song,PlaybackRun,
                Guarding?TEXT("guard"):Double?TEXT("pair"):TEXT("single"),Playhead);
    };
    // Exactly one message layer, painted over the rings in both mob and boss phases.
    const auto DrawPrompt = [&]()
    {
        if (State != EState::Playing) return;
        const float HintAlpha=ActionHints.Opacity(Playhead);
        if(HintAlpha>0.f)
        {
            const bool Guarding=ActionHints.Current==FJXActionHints::Guard;
            const bool Double=ActionHints.Current==FJXActionHints::Pair;
            Pen.Caption({W*.5,H*.758},Guarding?TEXT("防守"):Double?Guide.Pair:Guide.Single,
                bXR?36.f*JXXRInteraction::TextScale:28.f,HintAlpha,
                Guarding?GuardColor:Double?DoublePunchColor:SinglePunchColor);
        }
        if (!bCountIn)
        {
            const TCHAR* Notice = TEXT("");
            if (bPerfectNotice) Notice = PerfectText;
            else if (bOpening && bNeedsBreach) Notice = Guide.BreakWall;
            else if (bFreeBreak) Notice = TEXT("继续击碎墙面");
            else if (!bBreach && Playhead <= TutorialHoldUntil)
                Notice = bTutorialWallMarked ? Guide.BreakWall : TEXT("留意缺口，格挡来球");
            if (FirstTarget > Playhead && FirstTarget - Playhead < CountInSeconds + NoticeFadeTimes.OutSeconds)
                Notice = TEXT("");
            WallHUD->DrawNotice(View, Notice, PerfectStreak);
            return;
        }

        WallHUD->DrawNotice(View, nullptr);
        const double Progress = Playhead - (FirstTarget - CountIn);
        if (!WallHUD->DrawCountdownDigit(CountIn, Progress, Middle, 236.f * S * (bXR?JXXRInteraction::TextScale:1.f)))
        {
            const float Left = float(1. - Progress);
            const float Fade = FMath::SmoothStep(0.f, DigitFadeTimes.InSeconds, 1.f - Left)
                * FMath::SmoothStep(0.f, DigitFadeTimes.OutSeconds, Left);
            Pen.Caption(Middle, FString::FromInt(CountIn), 118.f, Fade, FPosterInk{}.Main);
        }
        if (SongBefore < FirstTarget - CountIn)
            UE_LOG(LogTemp, Display, TEXT("JX_COUNT_IN run=%u song=%d step=%d target=%.6f frame=%.6f kind=%s needsBreach=%d"),
                PlaybackRun, Song, CountIn, FirstTarget, Playhead, PromptName(FirstAction), bNeedsBreach);
    };
    if (bOpening)
    {
        const AJXAstralOculusSwarm* Swarm = AstralOculus.Get();
        if ((bCountIn || (!bNeedsBreach && !bFreeBreak)) && (Swarm || bChairPhase) && Hud.PlayerOwner)
        {
            FVector ViewEye;
            FRotator ViewRot;
            Hud.PlayerOwner->GetPlayerViewPoint(ViewEye, ViewRot);
            FJXAstralOculusPrompt Prompt;
            TArray<FJXAstralOculusPrompt> Following;
            if (bChairPhase ? GetPulseChairPrompt(Prompt, Following) : Swarm->GetPrompt(Playhead, Prompt, ViewEye, ViewRot.Vector(), &Following))
            {
                const FVector Right = ViewRot.RotateVector(FVector::RightVector);
                const auto ProjectRim = [&](const FVector& Location, float Radius, const FVector2D& Center)
                {
                    FVector2D Edge;
                    return ProjectCue(*Hud.PlayerOwner,Location + Right * Radius,View,Edge) ?
                        FMath::Clamp(float((Edge-Center).Length() / S)+6.f, 17.f, BodyRadius) : 31.f;
                };
                const auto PaintEye = [&](const FJXAstralOculusPrompt& Eye, bool bPrimary)
                {
                    FVector2D Pixel;
                    if (!ProjectCue(*Hud.PlayerOwner,Eye.Location,View,Pixel)) return;
                    if (!ShowMob(Pixel,View,bPrimary,bXR)) return;

                    const bool bThreat = Eye.State == EJXAstralOculusState::Windup || Eye.State == EJXAstralOculusState::Lunge;
                    const bool bConfirmed = Eye.State == EJXAstralOculusState::Dissolve;
                    if (bPrimary && !bConfirmed && !bFreeBreak && !bNeedsBreach)
                        ActionCaption(false,Eye.bDouble);
                    FLinearColor Color = bThreat ? Coral : PromptColor(Eye.bDouble ? EPromptKind::DoublePunch : EPromptKind::Punch);
                    Color.A = bConfirmed ? .24f : bPrimary ? (Eye.bDouble && !bThreat ? 1.f : .95f) : bThreat ? .54f : .26f;
                    const float Rim = RimScale*(bChairPhase ? BodyRadius : bXR ?
                        FMath::Clamp(ProjectRim(Eye.Location,Eye.Radius,Pixel),48.f,BodyRadius) :
                        ProjectRim(Eye.Location, Eye.Radius, Pixel));
                    float Outer=0.f;
                    if (Playhead >= Eye.CountdownStart && Eye.CountdownRemaining > 0.f && !bThreat)
                    {
                        FVector2D StopPixel;
                        const float StopRim = ProjectCue(*Hud.PlayerOwner,Eye.Target,View,StopPixel) ?
                            RimScale*ProjectRim(Eye.Target, Eye.StopRadius, StopPixel) : Rim;
                        const bool bFirstMob = FMath::IsNearlyEqual(Eye.CountdownStart, Eye.CueTime - CountInSeconds, .001);
                        const float StartRim = bFirstMob && !bXR ? StartRadius(View, S, Padding, true) : RingStart;
                        Outer = bChairPhase || bXR ? BeatRingRadius((bChairPhase||bXR)?Rim:StopRim, StartRim, RingTime(Eye.CueTime), Eye.CountdownStart, Eye.CueTime) :
                            FMath::Lerp(StopRim, StartRim, Eye.CountdownRemaining);
                    }
                    if (bXR)
                    {
                        const float Bound=FMath::Max(Rim,Outer)*S;
                        if (bPrimary) Pixel=KeepVisible(Pixel,View,true,Eye.CueTime,DrawPlatform,CueCenter,CueCenterAt,CueCenterKey);
                        else
                        {
                            const double Inset=FMath::Min(Pixel.Y-Bound-.228*H,.704*H-Pixel.Y-Bound);
                            Color.A*=float(FMath::SmoothStep(0.,16.,Inset));
                            if(Color.A<=.005f) return;
                        }
                    }
                    if (Outer>0.f && (bChairPhase || Outer>Rim+.5f))
                        Pen.ActionRing(Pixel, Outer, Color, bPrimary ? 2.6f : 1.65f);
                    Pen.ActionRing(Pixel, Rim, Color, bPrimary ? (Eye.bCanStrike ? 3.2f : 2.1f) : 1.55f);
                };
                for (const FJXAstralOculusPrompt& Eye : Following) PaintEye(Eye, false);
                PaintEye(Prompt, true);
            }
        }
        DrawPrompt();
        return;
    }
    if (bBreach && (bHasAnchor || !ManualBeats.IsEmpty()))
    {
        const FJXPunchTiming PunchTiming = GetPunchTiming();
        struct FPrompt
        {
            const FBreachVolley* Volley;
            double Target;
            double Preview;
            EPromptKind Kind;
            bool bSelected;
            int32 Cue;
            int32 Source = INDEX_NONE;
            bool bSafe = false;
            float EndRadius = 0.f;
            float Radius = 0.f;

            bool IsPunch() const { return Kind == EPromptKind::Punch || Kind == EPromptKind::DoublePunch; }
        };
        TArray<FPrompt, TInlineAllocator<6>> Lanes[3];
        // Keep chart lanes for scoring and diagnostics, but combine all torso cues
        // before selecting a single foreground action and its concentric previews.
        const auto QueueFor = [&](EPromptKind Kind) -> auto&
        {
            return Lanes[int32(bSharedCues ? ELane::Attack : LaneFor(Kind))];
        };
        const auto AddPrompt = [&](FPrompt Prompt)
        {
            if (bSharedCues)
            {
                Prompt.Preview = FMath::Max(0., Prompt.Target - BossLead);
                if (Playhead < Prompt.Preview) return;
            }
            Prompt.EndRadius = (bXR && bSharedCues ? JXXRInteraction::BossRingScale : RimScale)*
                (bSharedCues ? BodyRadius : Prompt.IsPunch() ? LegacyAttackRadius : LegacyDefenseRadius);
            const float Start = bSharedCues ? RingStart : RimScale*(Prompt.IsPunch() ? LegacyAttackStartRadius : LegacyDefenseStartRadius);
            Prompt.Radius = BeatRingRadius(Prompt.EndRadius, Start, RingTime(Prompt.Target), Prompt.Preview, Prompt.Target);
            QueueFor(Prompt.Kind).Add(Prompt);
        };
        const auto TransferIsSafe = [&](int32 Cue, const FBreachVolley* Volley)
        {
            return !HeavyTransferSources.Contains(Cue) &&
                (!Volley || Volley->bOpeningShot || Volley->bInterrupted || Volley->bResolved || Volley->bStopped);
        };
        TMap<int32, const FBreachVolley*, TInlineSetAllocator<8>> ActiveByCue;
        for (const FBreachVolley& Volley : BreachVolleys)
        {
            if (!Notes.IsValidIndex(Volley.Cue)) continue;
            const FNote& Note = Notes[Volley.Cue];
            const bool bAuthored = !Volley.bGuardCounterCore && ManualBeats.IsValidIndex(Note.ManualBeat);
            if (!Volley.bGuardCounterCore) ActiveByCue.Add(Volley.Cue, &Volley);
            if (Volley.bResolved || Volley.bInterrupted) continue;
            // A red mark still has its generated two-hand tell, and a blue mark may have a separate counter.
            if ((!bAuthored || ManualBeats[Note.ManualBeat].Lane != 1 || Note.ManualResponseBeat != INDEX_NONE) &&
                CanPreviewPunch(Volley))
            {
                // The chart determines the move. A change of projectile state cannot turn it into a single punch.
                const bool bDouble = !Volley.bGuardCounterCore && bSharedCues && Note.HasHeavyProjectile();
                const EPromptKind Kind = bDouble ? EPromptKind::DoublePunch : EPromptKind::Punch;
                const double Target = FixedSinglePunchTime(Volley);
                const double Preview = FixedSinglePunchPreviewStart(Volley);
                // A blue preview may overlap the current punch on a dense chart.
                const bool bSelected = BreachCoreCue == Volley.Cue && (bPulseBattle || !bBreachTargetVisible) && Playhead >= Volley.Warning;
                // A shared yellow is the first hand of this double. Its second hand stays playable
                // even while a simultaneous guard has the HUD focus.
                const bool bSharedDouble = bAuthored && bDouble && Note.ManualResponseBeat != INDEX_NONE;
                const double End = !bSelected && !bSharedDouble && !bPulseBattle ? Target : bSharedCues && !bDouble ?
                    FMath::Min(BreachAttackEnd(Volley), Target + PunchTiming.Late) : BreachAttackEnd(Volley);
                if (Playhead >= (bXR?Target-BossLead:Preview) && Playhead < End)
                {
                    const int32 Source = bSharedDouble ? Note.ManualBeat : INDEX_NONE;
                    const bool bDone = bDouble ? !IsHeavyCoreCharge(Volley) :
                        bPulseBattle && !Volley.bGuardCounterCore && ScoredShotNotes.Contains(Volley.Cue);
                    AddPrompt({&Volley, Target, Preview, Kind, bSelected, Volley.Cue, Source, bDone});
                }
            }
            const bool bPulseDefense = bPulseBattle && !Note.Attack && Volley.bGuardAimLocked;
            const bool bWallSafe = bPulseDefense && Volley.LockedWallFace != INDEX_NONE;
            if (!bAuthored && !Volley.bGuardCounterCore && !Volley.bOpeningShot &&
                (!Volley.bStopped || Volley.bAwaitingLateGuard || bWallSafe))
            {
                const bool bPending = Volley.bAwaitingLateGuard;
                const EPromptKind Kind = (Volley.bApproachGuard || bPending) ? EPromptKind::Guard : IncomingKind(Note);
                if (Kind == EPromptKind::HeavyIncoming) continue;
                const double Target = GuardPerfectCueTime(Volley.Arrival);
                const double Preview = bPending || bPulseDefense ? ReactionPreviewStart(Target) : Volley.BreachDefensePreview;
                const bool bSelected = bBreachTargetVisible && Volley.Cue == BreachDefenseCue;
                const double End = bPending ? GuardInputDeadline(Volley.Arrival) : (bSelected || bPulseDefense) ? Volley.Arrival : Target;
                if (Preview >= 0. && Playhead >= (bXR?Target-BossLead:Preview) && (bPending ? Playhead <= End : Playhead < End))
                {
                    AddPrompt({&Volley, Target, Preview, Kind, bSelected, Volley.Cue, INDEX_NONE, bWallSafe});
                }
            }
        }

        // Draw early warnings before the combat planner creates the volley.
        // The planner and the authored hit/guard timestamps remain untouched.
        if(bXR && bSharedCues && IsBreachBossCombatOpen())
        {
            for(int32 I=Algo::LowerBoundBy(Notes,Playhead,&FNote::Time);
                Notes.IsValidIndex(I) && Notes[I].Time<=Playhead+BossLead; ++I)
            {
                const FNote& N=Notes[I];
                if(N.Time-Playhead<=ReactionPreviewSeconds || ActiveByCue.Contains(I) ||
                    N.bHeavyOnly || I==BreachOpeningCue || (!bPulseBattle && !ManualBeats.IsEmpty()) ||
                    (N.Attack && !AllowsAstralBossPunch(I))) continue;
                const double Target=N.Attack?N.Time:GuardPerfectCueTime(N.Time);
                const EPromptKind Kind=N.Attack?(N.HasHeavyProjectile()?EPromptKind::DoublePunch:EPromptKind::Punch):EPromptKind::Guard;
                AddPrompt({nullptr,Target,Target-BossLead,Kind,false,I});
            }
        }

        // The original charge can finish before its musical marker. Keep the marker on its original beat
        // even after that volley is retired, without asking for a second defense on this beat.
        if (bFixedBattle && ManualBeats.IsEmpty())
        {
            for (int32 Cue = 0; Cue < Notes.Num(); ++Cue)
            {
                const FNote& Note = Notes[Cue];
                if (!Note.Attack || Note.Response <= Note.Time) continue;
                const FBreachVolley* Volley = ActiveByCue.FindRef(Cue);
                if (Volley && Volley->bApproachGuard) continue;
                const double Target = GuardPerfectCueTime(Note.Response);
                const double Preview = ReactionPreviewStart(Target);
                if (Playhead < Preview || Playhead > Target + GuardPerfectLead()) continue;
                AddPrompt({Volley, Target, Preview, EPromptKind::HeavyIncoming, true, Cue, INDEX_NONE, TransferIsSafe(Cue, Volley)});
            }
        }

        FManualFrameRange Range{};
        if (!ManualBeats.IsEmpty() && !bAwaitingPCM && (Playhead > 0. || LastPCMTime >= OutputLead() || bFinalManualFrame))
        {
            const double Through = bFatalManualFrame ? BreachFlashTime : Playhead;
            Range = ManualFrameRange(ManualBeats, Through, bFatalManualFrame ? 0. : bSharedCues ? BossLead : ReactionPreviewSeconds,
                FMath::Max(PunchTiming.Late, GuardPerfectLead()), NextManualBeatCenter);
            if (bFatalManualFrame) Range.First = NextManualBeatCenter;
            for (int32 I = Range.First; I < Range.PreviewEnd; ++I)
            {
                const FManualBeat& Beat = ManualBeats[I];
                const FNote& Note = Notes[Beat.Cue];
                if (bFixedBattle && Beat.Lane == 1 && Note.ManualResponseBeat != INDEX_NONE)
                {
                    // If the volley completed early or a long frame crossed its whole window,
                    // still present the saved beat once, at its original time.
                    if (AllowsAstralBossPunch(Beat.Cue) && I >= NextManualBeatCenter && !QueueFor(EPromptKind::DoublePunch).ContainsByPredicate(
                        [I](const FPrompt& Prompt) { return Prompt.Source == I; }))
                    {
                        const double Preview = ReactionPreviewStart(Beat.Time);
                        AddPrompt({nullptr, Beat.Time, Preview, EPromptKind::DoublePunch, false, Beat.Cue, I, !(bXR && Playhead<Beat.Time && !ActiveByCue.Contains(Beat.Cue))});
                    }
                    continue;
                }
                const FBreachVolley* Volley = ActiveByCue.FindRef(Beat.Cue);
                const bool bPending = Volley && Volley->bAwaitingLateGuard;
                const bool bApproachGuard = Beat.Lane == 2 && Volley && Volley->bApproachGuard;
                const EPromptKind Kind = (bApproachGuard || bPending) ? EPromptKind::Guard : RecordedPromptKind(Beat.Lane);
                const bool bAttack = Kind == EPromptKind::Punch;
                if (bAttack && !AllowsAstralBossPunch(Beat.Cue)) continue;
                const double End = bPending ? GuardInputDeadline(Volley->Arrival) : bAttack ? FMath::Min(Beat.Time + PunchTiming.Late,
                    Volley ? BreachAttackEnd(*Volley) : BreachAttackDeadline(Note)) : Beat.Time + GuardPerfectLead();
                if (I < NextManualBeatCenter && (bPending ? Playhead > End : Playhead >= End)) continue;
                const bool bPreplan=bXR && !Volley && Beat.Time>Playhead && I>=NextManualBeatCenter;
                const bool bSafe = !bPreplan && !bPending && (Kind == EPromptKind::HeavyIncoming
                    ? TransferIsSafe(Beat.Cue, Volley)
                    : !(Kind == EPromptKind::Guard && BreachFlashCue == Beat.Cue && !bBreachFlashBlocked) &&
                        (!Volley || Volley->bOpeningShot || Volley->bInterrupted || Volley->bResolved ||
                         (bAttack ? Volley->CityCoreScoredHands != 0 : Volley->bStopped || Volley->LockedWallFace != INDEX_NONE)));
                const double Preview = ReactionPreviewStart(Beat.Time);
                const bool bSelected = bAttack ? BreachCoreCue == Beat.Cue : Kind == EPromptKind::HeavyIncoming || BreachDefenseCue == Beat.Cue;
                AddPrompt({Volley, Beat.Time, Preview, Kind, bSelected, Beat.Cue, I, bSafe});
            }
        }

        for (ELane Lane : {ELane::Defense, ELane::Attack, ELane::Heavy})
        {
            auto& Prompts = Lanes[int32(Lane)];
            if (Prompts.IsEmpty()) continue;
            const FVector2D LaneCenter = Cues.Center(Lane);
            Prompts.Sort([](const FPrompt& Left, const FPrompt& Right)
            {
                if (Left.Target != Right.Target) return Left.Target < Right.Target;
                if (Left.bSafe != Right.bSafe) return !Left.bSafe;
                if (Left.IsPunch() != Right.IsPunch()) return Left.IsPunch();
                return Left.Cue < Right.Cue;
            });
            // A completed mark or charge-transfer tick must not hide the next actual input.
            int32 Primary = 0;
            if (bSharedCues)
            {
                int32 Active = INDEX_NONE;
                for (int32 I = 0; I < Prompts.Num(); ++I)
                {
                    const FPrompt& P = Prompts[I];
                    if (P.bSafe || P.Kind == EPromptKind::HeavyIncoming) continue;
                    if (Active == INDEX_NONE) Active = I;
                    const bool bWaitingForHand = P.Kind == EPromptKind::DoublePunch && P.Volley && P.Volley->CityCoreHands;
                    if (Playhead <= P.Target + .10 || bWaitingForHand) { Active = I; break; }
                }
                if (Active != INDEX_NONE) Primary = Active;
                else if (bXR && Prompts[0].bSafe) continue;
            }
            if (Prompts.IsValidIndex(Primary) && !Prompts[Primary].bSafe && Prompts[Primary].Kind!=EPromptKind::HeavyIncoming)
                ActionCaption(!Prompts[Primary].IsPunch(),Prompts[Primary].Kind==EPromptKind::DoublePunch);
            float LargestRadius = 0.f;
            for (const FPrompt& Prompt : Prompts) LargestRadius = FMath::Max(LargestRadius, Prompt.Radius);
            const float Separation = bSharedCues ? 0.f : FMath::Min(QueuedCueSeparation, (float(RingExtent) - 3.f - LargestRadius) / Prompts.Num());
            float InnerRadius = 0.f;
            for (int32 I = 0; I < Prompts.Num(); ++I)
            {
                FPrompt& Prompt = Prompts[I];
                const int32 Cue = Prompt.Cue;
                const float RawRadius = Prompt.Radius;
                const float Spaced = FMath::Max(RawRadius, InnerRadius + Separation);
                if (Prompt.Source == INDEX_NONE)
                    Prompt.Radius = Spaced;
                else if (I == 0 || Prompt.Target != Prompts[I-1].Target)
                {
                    // At the mark itself it must reach its own target even if another cue is still on screen.
                    const float Spread = float(FMath::Clamp((Prompt.Target - Playhead) / GuardPerfectWindow(), 0., 1.));
                    Prompt.Radius = FMath::Lerp(RawRadius, Spaced, Spread);
                }
                const TCHAR* LaneName = SlotName(LaneFor(Prompt.Kind));
                const bool bQueued = I != Primary || !Prompt.bSelected;
                TSet<int32>& FirstDraws = Prompt.IsPunch() ? DrawnAttackWarnings : DrawnGuardWarnings;
                if (Prompt.Source != INDEX_NONE ? Prompt.Source >= NextManualBeatPreview : !FirstDraws.Contains(Cue))
                {
                    if (Prompt.Source == INDEX_NONE) FirstDraws.Add(Cue);
                    UE_LOG(LogTemp,Display,TEXT("JX_REACTION firstDraw run=%u song=%d cue=%s kind=%s target=%.6f preview=%.6f firstFrame=%.6f lead=%.6f queued=%d lane=%s bodyX=%.2f bodyY=%.2f x=%.2f y=%.2f scale=%.4f viewW=%.0f viewH=%.0f action=%s rowX=%.2f rowY=%.2f transferred=%d empowered=%d radius=%.3f endRadius=%.3f"),
                        PlaybackRun, Song, *Notes[Cue].Id.ToString(), Prompt.Kind == EPromptKind::DoublePunch ? TEXT("double") : Prompt.IsPunch() ? TEXT("single") : PromptName(Prompt.Kind),
                        Prompt.Target, Prompt.Preview, Playhead, Prompt.Target - Playhead, bQueued, LaneName, AnchorPixel.X, AnchorPixel.Y,
                        LaneCenter.X, LaneCenter.Y, Cues.Scale, W, H, PromptName(Prompt.Kind), Cues.RowCenter.X, Cues.RowCenter.Y,
                        Prompt.Kind == EPromptKind::HeavyIncoming && HeavyTransferSources.Contains(Cue),
                        Prompt.Kind == EPromptKind::Guard && EmpoweredGuardCues.Contains(Cue),Prompt.Radius,Prompt.EndRadius);
                }
                TSet<int32>& Logged = Prompt.IsPunch() ? LoggedQueuedAttackRings : LoggedQueuedDefenseRings;
                if (bQueued && !Logged.Contains(Cue))
                {
                    Logged.Add(Cue);
                    UE_LOG(LogTemp,Display,TEXT("JX_FIXED queuedRing song=%d run=%u action=%s cue=%s target=%.6f preview=%.6f observed=%.6f rawRadius=%.3f radius=%.3f innerRadius=%.3f lane=%s"),
                        Song, PlaybackRun, PromptName(Prompt.Kind), *Notes[Cue].Id.ToString(),
                        Prompt.Target, Prompt.Preview, Playhead, RawRadius, Prompt.Radius, InnerRadius, LaneName);
                }
                InnerRadius = Prompt.Radius;
            }

            // Draw the foreground last so simultaneous actions never obscure the current ring.
            for (int32 Order = Prompts.Num() - 1; Order >= 0; --Order)
            {
                const int32 I = Order == 0 ? Primary : Order <= Primary ? Order - 1 : Order;
                const bool bPrimary = I == Primary;
                const FPrompt& Prompt = Prompts[I];
                if (bXR && !bPrimary && (Prompt.bSafe || Prompt.Target<=Prompts[Primary].Target)) continue;
                const TCHAR* LaneName = SlotName(LaneFor(Prompt.Kind));
                const FVector2D Center = LaneCenter;
                const double Error = Playhead - Prompt.Target;
                const bool bPerfect = Prompt.IsPunch() ? PunchTiming.Grade(Error) == EJXPunchGrade::Perfect
                    : FMath::Abs(Error) <= GuardPerfectWindow();
                const bool bTransferMark = Prompt.Kind == EPromptKind::HeavyIncoming;
                const bool bTransferred = bTransferMark && HeavyTransferSources.Contains(Prompt.Cue);
                const bool bEmpowered = Prompt.Kind == EPromptKind::Guard && EmpoweredGuardCues.Contains(Prompt.Cue);
                FLinearColor Color = PromptColor(Prompt.Kind);
                if (Prompt.bSafe) Color = FMath::Lerp(Color, Muted, .55f);
                if (!bPrimary) Color.A = bSharedCues ? .38f : .78f;
                // A transfer is a chart event only. Keep its timing below, without a HUD symbol.
                if (!bTransferMark && bSharedCues)
                {
                    if (bPrimary) CuePen.ActionRing(Center, Prompt.EndRadius, Color, bPerfect ? 3.2f : 2.1f);
                    if (Prompt.Radius > Prompt.EndRadius + .5f)
                        CuePen.ActionRing(Center, Prompt.Radius, Color, bPrimary ? 2.6f : 1.65f, bXR && !bOpening ? H : 0.f);
                }
                else if (!bTransferMark)
                {
                    if (I == 0 && Prompt.Radius > Prompt.EndRadius + .1f)
                        CuePen.CueArc(Center, Prompt.EndRadius, Color, 1.8f);
                    CuePen.CueArc(Center, Prompt.Radius, Color, bPerfect && I == 0 ? 4.f : I == 0 ? 2.8f : 2.2f);
                }
                if (Prompt.Source != INDEX_NONE)
                {
                    const FManualBeat& Mark = ManualBeats[Prompt.Source];
                    const auto TraceDraw = [&](const TCHAR* Phase)
                    {
                        const TCHAR* SourceLane = Mark.Lane == 0 ? TEXT("Block") : Mark.Lane == 1 ? TEXT("Punch") : TEXT("HeavyArrival");
                        UE_LOG(LogTemp,Display,TEXT("JX_MANUAL %s run=%u song=%d mark=%s sample=%lld lane=%s target=%.9f frame=%.9f safe=%d radius=%.3f endRadius=%.3f x=%.2f y=%.2f slot=%s action=%s rowX=%.2f rowY=%.2f scale=%.5f bodyX=%.2f bodyY=%.2f transferred=%d empowered=%d sharedDouble=%d"),
                            Phase, PlaybackRun, Song, *Mark.Id.ToString(), Mark.Sample, SourceLane, Mark.Time, Playhead,
                            Prompt.bSafe, Prompt.Radius, Prompt.EndRadius, Center.X, Center.Y, LaneName,
                            PromptName(Prompt.Kind), Cues.RowCenter.X, Cues.RowCenter.Y, Cues.Scale, AnchorPixel.X, AnchorPixel.Y,
                            bTransferred, bEmpowered, Prompt.Kind == EPromptKind::DoublePunch);
                    };
                    if (Prompt.Source >= NextManualBeatPreview) TraceDraw(TEXT("firstDraw"));
                    if (Prompt.Source >= NextManualBeatCenter && Prompt.Source < Range.CenterEnd) TraceDraw(TEXT("center"));
                    if (Prompt.Kind != EPromptKind::DoublePunch && Prompt.Source < NextManualBeatCenter) continue;
                }
                if (bTransferMark || !Prompt.bSelected || Error < 0.) continue;
                int32& LoggedBeat = Prompt.IsPunch() ? LastBreachRingLog : LastGuardPerfectRingLog;
                if (LoggedBeat == Prompt.Cue || !Prompt.Volley || (!Prompt.IsPunch() && !bPerfect)) continue;
                LoggedBeat = Prompt.Cue;
                const FNote& Note = Notes[Prompt.Cue];
                const FBreachVolley& Volley = *Prompt.Volley;
                if (!Prompt.IsPunch())
                {
                    UE_LOG(LogTemp,Display,TEXT("JX_GUARD blueRing run=%u cue=%s target=%.6f arrival=%.6f frame=%.6f platform=%.6f preview=%.6f lane=%s x=%.2f y=%.2f bodyX=%.2f bodyY=%.2f empowered=%d"),
                        PlaybackRun, *Note.Id.ToString(), Prompt.Target, Volley.Arrival, Playhead, FPlatformTime::Seconds(), Prompt.Preview,
                        LaneName, Center.X, Center.Y, AnchorPixel.X, AnchorPixel.Y, bEmpowered);
                }
                else if (bSharedCues && Prompt.Kind == EPromptKind::Punch)
                {
                    UE_LOG(LogTemp,Display,TEXT("JX_FIXED singleRing song=%d run=%u cue=%s target=%.6f preview=%.6f lead=%.6f frame=%.6f error=%.6f elapsed=%.6f platform=%.6f deadline=%.6f lane=%s x=%.2f y=%.2f bodyX=%.2f bodyY=%.2f"),
                        Song, PlaybackRun, *Note.Id.ToString(), Prompt.Target, Prompt.Preview, Prompt.Target - Prompt.Preview, Playhead, Error,
                        Playhead - Prompt.Preview, FPlatformTime::Seconds(), BreachAttackEnd(Volley), LaneName, Center.X, Center.Y, AnchorPixel.X, AnchorPixel.Y);
                }
                else
                {
                    UE_LOG(LogTemp,Display,TEXT("JX_V70 ring run=%u cue=%s target=%.6f frame=%.6f platform=%.6f face=%d lane=%s x=%.2f y=%.2f bodyX=%.2f bodyY=%.2f"),
                        PlaybackRun, *Note.Id.ToString(), Prompt.Target, Playhead, FPlatformTime::Seconds(), Volley.Face, LaneName,
                        Center.X, Center.Y, AnchorPixel.X, AnchorPixel.Y);
                }
            }
        }
        NextManualBeatPreview = FMath::Max(NextManualBeatPreview, Range.PreviewEnd);
        NextManualBeatCenter = FMath::Max(NextManualBeatCenter, Range.CenterEnd);
    }
    LogArrival();
    DrawPrompt();
    if (State == EState::Results)
    {
        return;
    }
    if (bHasAnchor && !bBreach && Notes.IsValidIndex(Index) && LastCue == Index)
    {
        const FNote& N = Notes[Index];
        if (N.Attack)
        {
            if (AllowsAstralBossPunch(Index))
            {
                const float Lead = FMath::Max(.001f, float(CueLead(Index)));
                const float T = FMath::Clamp(float((N.Time-Playhead)/Lead), 0.f, 1.f);
                const FVector2D Beat = Cues.Center(LaneFor(EPromptKind::Punch));
                ActionCaption(false,N.HasHeavyProjectile());
                CuePen.CueArc(Beat, LegacyAttackRadius, White, 1.8f);
                CuePen.CueArc(Beat, FMath::Lerp(LegacyAttackRadius, LegacyAttackStartRadius, T), White, 2.5f);
            }
        }
        else if (bIncomingThreat)
        {
            const FVector2D Beat = Cues.Center(LaneFor(EPromptKind::Guard));
            const double Preview = N.Time - CueLead(Index);
            ActionCaption(true,false);
            CuePen.CueArc(Beat, LegacyDefenseRadius, GuardColor, 1.8f);
            CuePen.CueArc(Beat, BeatRingRadius(LegacyDefenseRadius, LegacyDefenseStartRadius, RingTime(N.Time), Preview, N.Time), GuardColor, 2.5f);
        }
    }
}
