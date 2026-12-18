#pragma once

#include "JXWristUI.h"
#include "RulesArc.h"
#include "PosterGrid.h"
#include "Widgets/SLeafWidget.h"

namespace ArcView
{
    enum { Single, Double, Shield, Header, Controls, Back, Start, Practice, Count };
    struct FPart { const TCHAR* Name; int32 W,H; };
    // Keep the original component names, physical dimensions and hit surfaces.
    inline constexpr FPart Parts[Count]={
        {TEXT("WBP_Spatial_01_Single"),RuleLayout::Width,RuleLayout::Height},
        {TEXT("WBP_Spatial_02_Double"),RuleLayout::Width,RuleLayout::Height},
        {TEXT("WBP_Spatial_03_Shield"),RuleLayout::Width,RuleLayout::Height},
        {TEXT("WBP_Heading"),1840,108}, {TEXT("WBP_Controls"),1800,78},
        {TEXT("WBP_Back"),172,800}, {TEXT("WBP_Spatial_Start"),172,800},
        {TEXT("WBP_Practice"),496,134}
    };
    constexpr double Density=1.5;
    constexpr double SignX=249.,SignY=133.,SignSize=174.;
}

// The header and dodge tip follow the cylinder. Each column leaves a clear
// volume beside its number for the rotating relief, including its side faces.
class SRulePoster final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SRulePoster) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&,AJXWristUI* InOwner,int32 InPart)
    {
        Owner=InOwner;
        Part=InPart;
    }
    bool SetFocusWeight(float Next)
    {
        if(Weight==Next)return false;
        Weight=Next;
        Invalidate(EInvalidateWidgetReason::Paint);
        return true;
    }
    FVector2D ComputeDesiredSize(float) const override
    {
        const auto& Face=ArcView::Parts[Part];
        return FVector2D(Face.W,Face.H)*ArcView::Density;
    }
    int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,
        FSlateWindowElementList& Out,int32 L,const FWidgetStyle&,bool) const override
    {
        const auto* P=Owner.Get();
        if(!P)return L;
        JXPoster::FPrint Print(*P,Geo,Out,L,P->LightOnDark());
        constexpr double K=ArcView::Density;
        auto Type=[&](const TCHAR* Copy,double X,double Y,int32 Size,FLinearColor Color,double Align,double Width)
        {
            Print.Type(Copy,K*X,K*Y,FMath::RoundToInt(K*Size),Color,Align,K*Width);
        };
        if(Part==ArcView::Header)
        {
            Type(TEXT("游戏规则"),78,54,60,Print.Ink,0.,422);
            Type(TEXT("可以任意打破房间中的墙体"),1762,54,44,Print.Soft,1.,1120);
        }
        else if(Part==ArcView::Controls)
        {
            Type(TEXT("下蹲或侧身，闪避攻击"),900,39,43,Print.Soft,.5,1580);
        }
        else if(Part==ArcView::Practice)
        {
            const auto& Slot=ArcView::Parts[Part];
            Type(TEXT("进入教学"),Slot.W*.5,Slot.H*.5,63,FMath::Lerp(Print.Blue,Print.Hot,Weight),.5,Slot.W-48.);
        }
        else
        {
            struct FMove { const TCHAR* Number; const TCHAR* Name; const TCHAR* Cue; const TCHAR* Gesture; };
            static constexpr FMove Moves[]={
                {TEXT("01"),TEXT("单拳"),TEXT("白圈"),TEXT("任一手出拳")},
                {TEXT("02"),TEXT("双拳"),TEXT("黄圈"),TEXT("左右各一拳")},
                {TEXT("03"),TEXT("防御"),TEXT("蓝圈"),TEXT("双手合拢举盾")}
            };
            const FMove& Move=Moves[Part];
            Type(Move.Number,17,133,85,FMath::Lerp(Print.Blue,Print.Hot,Weight),0.,126);
            Type(Move.Name,25,302,55,Print.Ink,0.,157);
            const FLinearColor Cue=Part==ArcView::Single?FLinearColor::White:
                Part==ArcView::Double?FLinearColor(1.f,.98f,.26f):FLinearColor(.44f,1.f,.94f);
            Type(Move.Cue,335,302,39,Cue,1.,132);
            Type(Move.Gesture,25,388,40,Print.Ink,0.,310);
            if(Part==ArcView::Double)
                Type(TEXT("顺序不限"),25,449,38,Print.Soft,0.,310);
        }
        return L;
    }
private:
    TWeakObjectPtr<AJXWristUI> Owner;
    int32 Part=0;
    float Weight=0.f;
};
