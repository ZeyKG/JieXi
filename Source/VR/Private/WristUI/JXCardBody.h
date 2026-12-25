#pragma once

#include "JXWristUI.h"
#include "Widgets/SLeafWidget.h"
#include "Components/WidgetComponent.h"
#include "KitPaint.h"
#include "Ink.h"

// The artwork lives in a 384 x 432 grab plane. The two prints and the four
// physical edges all descend from this one transform, even during a handoff.
namespace JXCard
{
using C=FLinearColor;
using V=FVector;
constexpr double Unit=398./464.;
constexpr double HalfWidth=199.5*Unit, HalfHeight=232.*Unit, Thickness=4.*Unit;
constexpr uint32 Accents[]={0xDCE5F9,0xC9B4FF,0xFFA674,0x76D5FA};
constexpr uint32 Grounds[]={0x32344C,0x392591,0x57172F,0x103365};

class SReverse final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SReverse){} SLATE_END_ARGS()
    void Construct(const FArguments&,AJXWristUI* UI,int32 Index){Owner=UI;Id=Index;}
    FVector2D ComputeDesiredSize(float)const override{return FVector2D(384,432);}
    int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,FSlateWindowElementList& Out,
                  int32 L,const FWidgetStyle&,bool)const override
    {
        const auto* UI=Owner.Get();
        if(!UI)return L;
        BWKit::FPaint D(*UI,Geo,Out,L,float(-192./Unit),float(-216./Unit),float(Unit));
        const C Base=BWKit::Color(Grounds[Id]),Metal=BWKit::Color(Accents[Id]);
        static const TCHAR* Names[]={TEXT("WIND"),TEXT("VOLT"),TEXT("FLARE"),TEXT("TIDE")};
        D.BeginRun();
        D.Line(-199.5f,-232,399,464,Base);
        D.Path({{-192,-224},{192,-224},{192,224},{-192,224},{-192,-224}},Metal.CopyWithNewOpacity(.78f),1.5f);
        D.Eng(Names[Id],0,-177,34,Metal,.5f,8,324);
        // Same eleven individually rotated wire outlines as cardBack().
        for(int32 I=0;I<11;++I)
        {
            const float Rad=FMath::DegreesToRadians(7.f*I);
            const float A=FMath::Cos(Rad),B=FMath::Sin(Rad);
            auto At=[&](float X,float Y){return FVector2f(X*A-(Y+4)*B,X*B+(Y+4)*A-4);};
            D.Path({At(0,-146),At(122,66),At(-122,66),At(0,-146)},Metal.CopyWithNewOpacity(.2f+.06f*I),1.5f);
        }
        // Recreate the split equalizer mark in the print's own coordinate
        // space, keeping the small diagonal gaps legible at oblique angles.
        const C White=BWKit::White();
        D.BeginRun();
        constexpr float K=73.f/770.f;
        auto Bar=[&](float X,float W,float Top,float Bottom)
        {
            D.Line((X-512)*K,(Top-512)*K-3,W*K,(Bottom-Top)*K,White);
        };
        Bar(144,83,427,530); Bar(246,89,325,535); Bar(354,91,213,514);
        Bar(467,92,127,539); Bar(581,91,213,518); Bar(691,88,325,540); Bar(799,82,426,518);
        Bar(145,126,517,613); Bar(288,98,535,723); Bar(406,86,491,833);
        Bar(515,101,541,897); Bar(637,104,504,723); Bar(763,118,519,613);
        D.Path({{-36,0},{-18,-6},{-18,-1},{0,-8},{0,1},{19,-6},{19,0},{36,-6}},Base,2.7f);
        D.Eng(TEXT("BETWEEN WORLDS"),0,182,16,White,.5f,.8f,273);
        return L;
    }
private:
    TWeakObjectPtr<AJXWristUI> Owner;
    int32 Id=0;
};

struct FBody
{
    // Actor-owned components. The card Slate widget holds only weak handles.
    TWeakObjectPtr<UProceduralMeshComponent> Edge;
    TWeakObjectPtr<UWidgetComponent> Reverse;
    FQuat RelativeToHand=FQuat::Identity;
    double Yaw=0.,Pitch=0.;
    FVector2D PrevMouse=FVector2D::ZeroVector;
    V TurnAnchor=V::ZeroVector;
    bool Turning=false;
    void Assemble(AJXWristUI* Owner,UWidgetComponent* Tile,UMaterialInterface* Ink,int32 Id)
    {
        const FString Key=Tile->GetName();
        Tile->SetTwoSided(false);
        auto* Rim=NewObject<UProceduralMeshComponent>(Owner,FName(*(Key+TEXT("Edge"))));
        Rim->SetupAttachment(Tile);
        Rim->SetMaterial(0,Ink);
        Rim->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Rim->SetCanEverAffectNavigation(false);
        Rim->SetCastShadow(false);
        Rim->SetVisibility(false);
        Rim->RegisterComponent();

        const C Accent=BWKit::Color(Accents[Id]);
        constexpr uint32 CoreTint[]={0x96A5C6,0x9679FF,0xF85231,0x4081FF};
        const C Core=BWKit::Color(CoreTint[Id]);
        WristArt::Ink Mesh;
        const V Corner[]={{0,-HalfWidth,HalfHeight},{0,HalfWidth,HalfHeight},
                          {0,HalfWidth,-HalfHeight},{0,-HalfWidth,-HalfHeight}};
        // Two narrow metallic lips separated by a dyed core. No spine or
        // baked-in perspective. The print's little grab tabs overhang the rim.
        for(int I=0;I<4;++I)
        {
            const V A=Corner[I],B=Corner[(I+1)%4];
            auto Strip=[&](double From,double To,C Start,C End)
            {
                const V X=V::ForwardVector*(-From*Thickness);
                const V Y=V::ForwardVector*(-To*Thickness);
                Mesh.Quad(A+X,B+X,B+Y,A+Y,Start,End);
            };
            Strip(0.,.24,C::White,Accent);
            Strip(.24,.80,Accent,Core);
            Strip(.80,1.,Core,Accent);
        }
        Mesh.Draw(Rim);
        Edge=Rim;

        auto* Back=NewObject<UWidgetComponent>(Owner,FName(*(Key+TEXT("Reverse"))));
        Back->SetupAttachment(Tile);
        Back->SetRelativeLocationAndRotation(V(-Thickness,0,0),FRotator(0,180,0));
        Back->SetDrawSize(Tile->GetDrawSize());
        Back->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Back->SetCanEverAffectNavigation(false);
        Back->SetCastShadow(false);
        Back->SetBlendMode(EWidgetBlendMode::Transparent);
        Back->SetBackgroundColor(C::Transparent);
        Back->SetTickableWhenPaused(true);
        Back->SetTwoSided(false);
        Back->SetVisibility(false);
        Back->RegisterComponent();
        Back->SetSlateWidget(SNew(SReverse,Owner,Id));
        Back->SetManuallyRedraw(true);
        Back->RequestRedraw();
        Reverse=Back;
    }

    void Display(UWidgetComponent& Tile,const V& Eye,bool Show) const
    {
        auto* Back=Reverse.Get();
        auto* Rim=Edge.Get();
        if(!Back||!Rim)return;
        const int32 Priority=Tile.TranslucencySortPriority;
        if(Back->TranslucencySortPriority!=Priority)Back->SetTranslucentSortPriority(Priority);
        if(Rim->TranslucencySortPriority!=Priority-1)Rim->SetTranslucentSortPriority(Priority-1);
        Rim->SetVisibility(Show);
#if PLATFORM_WINDOWS
        // The Windows compositor is two-sided and supports eight planes.
        // Cull by each print's actual world plane, so only one surface per
        // card enters the pass. At grazing angles only the solid rim remains.
        const V Normal=Tile.GetForwardVector();
        Tile.SetVisibility(Show && ((Eye-Tile.GetComponentLocation())|Normal)>0.);
        Back->SetVisibility(Show && ((Eye-Back->GetComponentLocation())|Normal)<0.);
#else
        // Mobile world widgets use single-sided materials. Hardware culling
        // keeps the two eyes independent when the card turns edge-on.
        Tile.SetVisibility(Show);
        Back->SetVisibility(Show);
#endif
    }
};
}
