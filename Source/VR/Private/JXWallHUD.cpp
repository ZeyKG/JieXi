#include "JXWallConcert.h"
#include "JXXRInteraction.h"
#include "JXPulseLibrary.h"
#include "JXOpeningSession.h"
#include "WristUI/JXWristUI.h"
#include "JXTitleTouch.h"
#include "JXRiftSelect.h"
#include "JXAstralOculusSwarm.h"
#include "JXPulseChairs.h"
#include "JXGloveTracking.h"
#include "Engine/World.h"
#include "JXWallAudio.h"
#include "JXWallChartLayout.h"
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
#include "Engine/Texture2D.h"
#include "Fonts/SlateFontInfo.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Paths.h"

namespace JXWallHUD
{
const FLinearColor White = FLinearColor::White;
const FLinearColor Muted(.65f, .76f, .80f);
const FLinearColor Coral(1.f, .31f, .28f);
const FLinearColor DoublePunchColor = FLinearColor::FromSRGBColor(FColor(0xFF, 0xFD, 0x8D, 0xFF));
const FLinearColor GuardColor = FLinearColor::FromSRGBColor(FColor(0x79, 0xAC, 0xD6, 0xFF));
const FLinearColor ChargePink(1.f, .25f, .74f);
constexpr double ArrivalFlashSeconds = .28;

// Canvas paints after tonemapping. Keep light text on the room as well as
// the outdoor scenes, and reserve blue and coral for actions and emphasis.
struct FPosterInk
{
    FLinearColor Text = White;
    FLinearColor Main{.46f, .79f, 1.f};
    FLinearColor Back{1.f, .53f, .32f};
    FLinearColor Detail{.82f, .89f, 1.f};
};

struct FCaptionFade
{
    float InSeconds;
    float OutSeconds;
};
// Only the text eases in and out. The count-in atlas and judgement rings
// still follow the song clock and retain their original timing.
constexpr FCaptionFade NoticeFadeTimes{1.15f, 1.00f};
constexpr FCaptionFade PerfectFadeTimes{.15f, .48f};
constexpr FCaptionFade DigitFadeTimes{.43f, .45f};
constexpr double PerfectHoldSeconds = .58;
constexpr const TCHAR* PerfectText = TEXT("PERFECT");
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

FLinearColor PromptColor(EPromptKind Kind)
{
    switch (Kind)
    {
        case EPromptKind::Guard: return GuardColor;
        case EPromptKind::Punch: return White;
        case EPromptKind::DoublePunch: return DoublePunchColor;
        case EPromptKind::HeavyIncoming: return ChargePink;
    }
    checkNoEntry();
    return White;
}

// Project against the centre eye in the same coordinates as the compositor quad.
bool ProjectCue(APlayerController& PC, const FVector& Point, FVector2D View, FVector2D& Out)
{
    const auto* HUD=Cast<AJXWallHUD>(PC.GetHUD());
    if (!HUD || !HUD->IsPaintingCues()) return PC.ProjectWorldLocationToScreen(Point,Out,true);
    FVector Origin;
    FRotator Rotation;
    PC.GetPlayerViewPoint(Origin,Rotation);
    const FVector Ray=Rotation.UnrotateVector(Point-Origin);
    if (Ray.X<=.1) return false;
    Out=View*.5+FVector2D(Ray.Y,-Ray.Z)*(View.X/(Ray.X*AJXWallHUD::CuePlaneSpan));
    return !Out.ContainsNaN();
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

// The thin Aa strokes can cover less than a pixel at HUD sizes. Build up their
// coverage inside the same glyph batch, without changing advances or centering.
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
        Layers.Add({FVector2f(.65f, 0.f), DrawColor});
        Layers.Add({FVector2f(0.f, .65f), DrawColor});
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
        FGameTextItem Item(At, FText::FromString(Text), FSlateFontInfo(Font, Points * S), Color);
        Item.bCentreX = Center;
        Item.bCentreY = true;
        Item.Fit(Width * S);
        Item.bWriteCueAlpha=CastChecked<AJXWallHUD>(&Hud)->IsPaintingCues();
        Canvas.DrawItem(Item);
    }

    void Caption(FVector2D Center, const FString& Text, float Points, float Opacity, FLinearColor Color = White) const
    {
        // The overlapping strokes in FGameTextItem otherwise reach near-white halfway through a fade.
        // Compensate for their combined coverage while keeping the fully visible glyph unchanged.
        const float LayerAlpha = Opacity / FMath::Lerp(3.f, 1.f, Opacity);
        Color.A *= LayerAlpha;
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
        Arc(Center, Radius, 1., FLinearColor(.012f,.020f,.033f,Color.A*.86f), Weight + 2.4f);
        Arc(Center, Radius, 1., Color, Weight);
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
                const float Opacity=BossPlane>0.f ? JXXRInteraction::BossRimVisibility(Mid.X/BossPlane,Mid.Y/BossPlane) : 1.f;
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

FString TimeLabel(double Seconds)
{
    const int32 Whole = FMath::Max(0, FMath::FloorToInt(Seconds));
    return FString::Printf(TEXT("%d:%02d"), Whole / 60, Whole % 60);
}

FString WorldLabel(const FJXRoomSong& Entry)
{
    const FString Map = Entry.World.GetAssetName();
    if (Map == TEXT("L_JX_OutdoorCity")) return TEXT("倒悬之城");
    if (Map == TEXT("wyr") || Map == TEXT("L_JX_OutdoorGrove")) return TEXT("脉冲深庭");
    if (Map == TEXT("L_JX_OutdoorAstral")) return TEXT("天体回廊");
    return Map;
}
}

bool AJXWallHUD::DrawOpeningPrint(UCanvas& Target, FVector2D Center, float Width, float Age, float ReleaseTime)
{
    // Only the title screen needs this texture. Direct stage entries skip the load.
    if (!bTriedOpeningPrint)
    {
        bTriedOpeningPrint = true;
        if (UMaterialInterface* Print = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Game/BetweenWorlds/UI/Title/M_JX_OpeningPrint.M_JX_OpeningPrint")))
            OpeningPrint = UMaterialInstanceDynamic::Create(Print, this);
    }
    if (!OpeningPrint) return false;
    static const FName AgeParam(TEXT("TitleAge")), ExitParam(TEXT("ReleaseTime"));
    OpeningPrint->SetScalarParameterValue(AgeParam, Age);
    OpeningPrint->SetScalarParameterValue(ExitParam, ReleaseTime);
    Target.K2_DrawMaterial(OpeningPrint, (Center - FVector2D(Width * .5, Width * .25)).RoundToVector(),
        FVector2D(Width, Width * .5f), FVector2D::ZeroVector);
    return true;
}

bool AJXWallHUD::DrawCountdownDigit(int32 Digit, double Progress, FVector2D Center, float Size)
{
    if (Digit < 1 || Digit > UE_ARRAY_COUNT(CountdownAtlases)) return false;
    UTexture2D* Atlas = CountdownAtlases[Digit - 1].Get();
    if (!IsValid(Atlas) || !Atlas->GetResource()) return false;

    // One second per digit, top-left first. Leave the four unused cells out of playback.
    constexpr int32 Grid = 8;
    constexpr int32 Frames = 60;
    const int32 Width = Atlas->GetSizeX();
    if (Width < Grid || Width != Atlas->GetSizeY() || Width % Grid != 0) return false;
    const int32 Frame = FMath::Clamp(FMath::FloorToInt32(Progress * Frames), 0, Frames - 1);

    // Clamp bilinear taps to the current cell. Opacity and the dissolve are baked into RGBA.
    constexpr float Step = 1.f / Grid;
    const float Inset = .5f / Width;
    const float Span = Step - 2.f * Inset;
    DrawTexture(Atlas, Center.X - Size * .5f, Center.Y - Size * .5f, Size, Size,
        (Frame % Grid) * Step + Inset, (Frame / Grid) * Step + Inset, Span, Span,
        FLinearColor::White, BLEND_Translucent);
    return true;
}

void AJXWallHUD::DrawNotice(FVector2D View, const TCHAR* Target, int32 Streak)
{
    // nullptr clears a previous screen immediately. An empty string fades the last line out.
    const double Now = GetWorld()->GetRealTimeSeconds();
    const float Dt = float(FMath::Clamp(Now - LastNoticeFrame, 0., .07));
    LastNoticeFrame = Now;
    if (!Target)
    {
        NoticeFade = 0.f;
        ActiveNotice.Reset();
        return;
    }
    if (Streak<=0 && ActiveNotice==JXWallHUD::PerfectText)
    {
        NoticeFade=0.f;
        ActiveNotice.Reset();
    }
    if (ActiveNotice.IsEmpty()) ActiveNotice = Target;
    if (ActiveNotice.IsEmpty()) return;
    const bool bLeaving = ActiveNotice != Target;
    const auto& Fade = ActiveNotice == JXWallHUD::PerfectText ? JXWallHUD::PerfectFadeTimes : JXWallHUD::NoticeFadeTimes;
    // A full tutorial fade would consume the entire PERFECT display window.
    const float OutSeconds = bLeaving && FCString::Strcmp(Target, JXWallHUD::PerfectText) == 0 ? .18f : Fade.OutSeconds;
    NoticeFade = FMath::Clamp(NoticeFade + (bLeaving ? -Dt / OutSeconds : Dt / Fade.InSeconds), 0.f, 1.f);
    if (NoticeFade <= 0.f)
    {
        ActiveNotice = Target;
        return;
    }
    const JXWallHUD::FPainter Pen{*this, *WallCanvas(), ConcertFont.Get(), JXWallHUD::LayoutScale(View)*(IsPaintingCues()?JXXRInteraction::TextScale:1.f)};
    const JXWallHUD::FPosterInk Theme;
    const bool Perfect = ActiveNotice == JXWallHUD::PerfectText;
    const bool Caution = ActiveNotice == TEXT("生命耗尽");
    const FLinearColor Color = Perfect ? Theme.Main : Caution ? Theme.Back : Theme.Text;
    const FVector2D Center(View.X*.5, View.Y*(IsPaintingCues() ? .798 : .89));
    const float Alpha=FMath::SmoothStep(0.f,1.f,NoticeFade);
    if (!Perfect)
    {
        Pen.Caption(Center,ActiveNotice,22.f,Alpha,Color);
        return;
    }
    if (!bLeaving) NoticeStreak=Streak;
    const FString Count=FString::FromInt(NoticeStreak);
    const double S=Pen.S;
    const double HalfDigits=14.*Count.Len();
    Pen.Caption(Center-FVector2D((20.+HalfDigits)*S,0.),ActiveNotice,29.f,Alpha,Color);
    Pen.Caption(Center+FVector2D((98.-HalfDigits)*S,0.),TEXT("×"),25.f,Alpha,Color);
    const FVector2D Digits=Center+FVector2D(116.*S,0.);
    // A crisp core and two separated colour channels. No oscillating brightness.
    const float Strength=FMath::Clamp((NoticeStreak-1)/11.f,0.f,1.f);
    if (Strength>0.f)
    {
        const FVector2D Shift=FVector2D(3.8,.6)*(S*Strength);
        Pen.Caption(Digits-Shift,Count,32.f,Alpha*.78f,FLinearColor(1.f,.08f,.29f));
        Pen.Caption(Digits+Shift,Count,32.f,Alpha*.78f,FLinearColor(.04f,.85f,1.f));
    }
    Pen.Caption(Digits,Count,32.f,Alpha,Theme.Text);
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
    const float S = LayoutScale(View);
    const FPainter Pen{Hud, *WallHUD->WallCanvas(), HudFont(*WallHUD), S};
    if (IsTitleShowing())
    {
        Hud.DrawRect(FLinearColor::Black, 0.f, 0.f, W, H);
        const auto Paint = [&](UCanvas& Target, FVector2D Extent)
        {
            const bool bPanel = &Target != WallHUD->WallCanvas();
            const float Unit = LayoutScale(Extent);
            const FPainter Print{Hud, Target, Pen.Font, Unit};
            const float Width = 2.f * FMath::RoundToFloat(.5f * FMath::Min(Extent.X * 1.04, Extent.Y * .99));
            const FVector2D Center(Extent.X * .5, Extent.Y * .438);
            if (!WallHUD->DrawOpeningPrint(Target, Center, Width, TitleElapsed, TitleExitElapsed))
            {
                const float Fade = FMath::SmoothStep(.05f, 1.f, TitleElapsed)
                    * (1.f - FMath::SmoothStep(0.f, .8f, TitleExitElapsed));
                Print.Caption(Center - FVector2D(0., Width * .046), TEXT("界隙"), 164.f, Fade);
                Print.Caption(Center + FVector2D(0., Width * .15), TEXT("BETWEEN WORLDS"), 32.f, Fade);
            }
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
                // The black quad obscures the hands. Give the player a short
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
        const FVector2D Top = RulesPanel(View).Min;
        const auto Type = [&](double X, double Y, const FString& Text, float Size, FLinearColor Color, double Width)
        {
            Pen.Type(Top + Offset(X,Y),Text,Size,Color,Width);
        };
        Type(24,35,TEXT("游戏规则"),28.f,Theme.Text,178.);
        Type(238,35,TEXT("可以任意打破房间中的墙体"),16.f,Theme.Detail,405.);
        const double Phase = FMath::Fmod(FPlatformTime::Seconds(),3.4);
        const float Remaining = float(FMath::Clamp(1.-Phase/JXWallCueLayout::RingSeconds,0.,1.));
        const TCHAR* Actions[] = {TEXT("单拳"), TEXT("双拳"), TEXT("防守")};
        const TCHAR* Gestures[] = {TEXT("任一手出拳"), TEXT("左右各一拳"), TEXT("双拳抬起，前臂竖直")};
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
        if(PausedSong)Hud.DrawRect(FLinearColor(.008f,.012f,.022f,.62f),0,0,View.X,View.Y);
        const double Duration=Track->Seconds();
        const bool bRunning=bPreview && !bAudioDone;
        const bool bBoss=Playhead>=ChartWindow.BossStart;
        const bool bRecordable=bBoss || ChartWindow.IsMob(Playhead);
        const FJXWallChartLayout Layout(View);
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
        const FLinearColor Colors[]={Theme.Main,Theme.Text,Theme.Back};

        using EButton=FJXWallChartLayout::EButton;
        const auto Button=[&](EButton Id,const TCHAR* Text,FLinearColor Color,float Points=13.f)
        {
            const FBox2D Box=Layout.Button(Id);
            const bool Hover=Box.IsInsideOrOn(Mouse);
            Type(Box.GetCenter(),Text,Points+(Hover?1.5f:0.f),Hover?Theme.Back:Color,Box.GetSize().X/S-6.,true);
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
        Type(Layout.At(659,394),TEXT("1 防守   2 单拳   3 双拳 / 重击    [ ] 微调 5 ms"),11.f,Theme.Detail,293.);
        const FBox2D Record=Layout.RecordPad();
        FString PadText=bBoss?TEXT("跟拍录制    防守 / 攻击"):TEXT("跟拍录制    单拳");
        if(!bRecordable)
            PadText=Playhead<ChartWindow.MobStart?
                FString::Printf(TEXT("%.3f 秒起录小怪拍"),ChartWindow.MobStart):
                FString::Printf(TEXT("%.3f 秒起录 BOSS 拍"),ChartWindow.BossStart);
        Type(Record.GetCenter(),PadText,15.f,Record.IsInsideOrOn(Mouse)?Theme.Back:Theme.Main,423.,true);
        Type(Layout.At(28,490),CityRecorderMessage,12.f,Theme.Text,687.);
        if(CityRecordedMarks.IsValidIndex(ChartSelection))
            Type(Layout.At(741,490),FString::Printf(TEXT("%.3f 秒   J 回听选中拍"),
                double(CityRecordedMarks[ChartSelection].Sample)/Track->Rate),12.f,Theme.Back,211.);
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
    // A moving clamp based on the shrinking rim made stationary cues drift.
    // Keep the entire warning clear of the two caption bands. Filter the
    // projected centre only, resetting immediately on a new mob or a seek.
    const float RimScale=bXR?JXXRInteraction::RingScale:1.f;
    const double BossLead=bXR?JXXRInteraction::BossLead:RingSeconds;
    const auto KeepVisible=[&](FVector2D P, double Limit, double Key)
    {
        const FVector2D Mid=View*.5;
        const double Horizontal=bOpening ? Limit : JXXRInteraction::BossOuterRatio;
        const double MaxX=FMath::Max(0.,.55*View.X/AJXWallHUD::CuePlaneSpan-Horizontal*H);
        P.X=FMath::Clamp(P.X,Mid.X-MaxX,Mid.X+MaxX);
        P.Y=FMath::Clamp(P.Y,(.228+Limit)*H,(.704-Limit)*H);
        const double Dt=DrawPlatform-CueCenterAt;
        if (Key!=CueCenterKey || Dt<0. || Dt>.12 || CueCenterAt<0.)
            CueCenter=P;
        else
        {
            const FVector2D OffsetPx=P-CueCenter;
            const double ErrorPx=OffsetPx.Size();
            const double Fast=FMath::SmoothStep(3.,40.,ErrorPx);
            const double Alpha=1.-FMath::Exp(-Dt*FMath::Lerp(21.,104.,Fast));
            if(ErrorPx>.45) CueCenter+=OffsetPx*Alpha;
        }
        CueCenterKey=Key;
        CueCenterAt=DrawPlatform;
        return CueCenter;
    };
    constexpr float MobLimit=.18f;
    if (bXR && !bOpening) AnchorPixel=KeepVisible(AnchorPixel,JXXRInteraction::BossAnchorInset,-2.);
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
    if (!bCountIn && State == EState::Playing)
    {
        DrawAim();
        const FPosterInk Theme;
        if (bXR)
        {
            const int32 MaxLife = bBreach ? GetPlayerMaxHP() : MaxPlayerHP;
            const int32 Elapsed = FMath::Max(0,int32(Playhead));
            Pen.Caption({W*.5,H*.195}, FString::Printf(TEXT("生命  %d / %d       %d:%02d       得分  %d"),
                PlayerHP, MaxLife, Elapsed/60, Elapsed%60, Score), 24.f*JXXRInteraction::TextScale, .98f, PlayerHP<=1?Theme.Back:Theme.Text);
        }
        else if(!WristUI)
        {
            const int32 MaxLife = bBreach ? GetPlayerMaxHP() : MaxPlayerHP;
            Pen.Type(StatusOrigin+Offset(6,12),FString::Printf(TEXT("生命    %d / %d"),PlayerHP,MaxLife),
                12.f,PlayerHP<=1?Theme.Back:Theme.Text,183.);
            Pen.Type(StatusOrigin+Offset(6,40),FString::FromInt(Score),22.f,Theme.Main,183.);
        }
        if (!bBreach)
        {
            Pen.Type(FVector2D(W-210*S,36*S),TEXT("BOSS"),13.f,Theme.Text,62.);
            Pen.Type(FVector2D(W-134*S,36*S),FString::Printf(TEXT("%d / %d"),BossHP,MaxBossHP),
                16.f,Theme.Main,115.);
        }
    }

    const auto ActionCaption = [&](bool Guarding, bool Double)
    {
        if (!bXR || bCountIn || State!=EState::Playing) return;
        Pen.Caption({W*.5,H*.737},Guarding?TEXT("防守"):Double?TEXT("双拳"):TEXT("单拳"),
            25.f*JXXRInteraction::TextScale,1.f,Guarding?FLinearColor(.43f,.74f,1.f):Double?DoublePunchColor:White);
    };
    // Exactly one message layer, painted over the rings in both mob and boss phases.
    const auto DrawPrompt = [&]()
    {
        if (State != EState::Playing) return;
        if (!bCountIn)
        {
            const TCHAR* Notice = TEXT("");
            if (bPerfectNotice) Notice = PerfectText;
            else if (bOpening && bNeedsBreach) Notice = TEXT("击碎正面的墙");
            else if (bFreeBreak) Notice = TEXT("自由破墙");
            else if (!bBreach && Playhead <= TutorialHoldUntil)
                Notice = bTutorialWallMarked ? TEXT("击碎正面的墙") : TEXT("留意缺口，格挡来球");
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
                    if (!(bXR && bPrimary) && (Pixel.X < 0. || Pixel.X > W || Pixel.Y < 0. || Pixel.Y > H)) return;

                    const bool bThreat = Eye.State == EJXAstralOculusState::Windup || Eye.State == EJXAstralOculusState::Lunge;
                    const bool bConfirmed = Eye.State == EJXAstralOculusState::Dissolve;
                    if (bPrimary && !bConfirmed && !bFreeBreak && !bNeedsBreach)
                        ActionCaption(false,Eye.bDouble);
                    FLinearColor Color = bThreat ? Coral : Eye.bDouble ? DoublePunchColor : White;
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
                        if (bPrimary) Pixel=KeepVisible(Pixel,MobLimit,Eye.CueTime);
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
                CuePen.CueArc(Beat, LegacyAttackRadius, White, 1.8f);
                CuePen.CueArc(Beat, FMath::Lerp(LegacyAttackRadius, LegacyAttackStartRadius, T), White, 2.5f);
            }
        }
        else if (bIncomingThreat)
        {
            const FVector2D Beat = Cues.Center(LaneFor(EPromptKind::Guard));
            const double Preview = N.Time - CueLead(Index);
            CuePen.CueArc(Beat, LegacyDefenseRadius, GuardColor, 1.8f);
            CuePen.CueArc(Beat, BeatRingRadius(LegacyDefenseRadius, LegacyDefenseStartRadius, RingTime(N.Time), Preview, N.Time), GuardColor, 2.5f);
        }
    }
}
