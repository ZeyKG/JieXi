#pragma once
#include "JXWristUI.h"
#include "AttackGuide.h"
#include "RulesArc.h"
#include "KitMotion.h"
#include "Widgets/SLeafWidget.h"

namespace ArcView
{
    enum { Single, Double, Shield, Header, Controls, Back, Start, Practice, Count };
    struct FPart { const TCHAR* Name; int32 X,Y,W,H; };
    // Separate physical targets, with the original names, on one poster.
    inline constexpr FPart Parts[Count]={
        {TEXT("WBP_Spatial_01_Single"),174,264,416,416},
        {TEXT("WBP_Spatial_02_Double"),752,264,416,416},
        {TEXT("WBP_Spatial_03_Shield"),1330,264,416,416},
        {TEXT("WBP_Heading"),0,0,1920,1080},
        {TEXT("WBP_Controls"),392,852,1136,56},
        {TEXT("WBP_Back"),92,900,240,94},
        {TEXT("WBP_Spatial_Start"),1508,896,307,100},
        {TEXT("WBP_Practice"),793,900,335,96}
    };
    constexpr double Density=1.;
}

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
    bool Update(float Weight,float Now,bool bContact,const FJXAttackGuide* InAttack,bool bPending)
    {
        if(Part>=3 && Seconds>.86f && Now>.86f && Focus==Weight && bContact==bDown &&
            Attack==InAttack && bPreparing==bPending)return false;
        bPreparing=bPending;
        Attack=InAttack;
        bDown=bContact;
        Focus=Weight;
        Seconds=Now;
        return true;
    }
    FVector2D ComputeDesiredSize(float) const override
    {
        const auto& Face=ArcView::Parts[Part];
        return FVector2D(Face.W,Face.H);
    }
    int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,
        FSlateWindowElementList& Out,int32 L,const FWidgetStyle&,bool) const override
    {
        const auto* P=Owner.Get();
        if(!P)return L;
        using namespace BWKit;
        const auto& Face=ArcView::Parts[Part];
        FPaint D(*P,Geo,Out,L,Face.X,Face.Y);
        if(Part==ArcView::Header)
        {
            const auto& G=V2::Guide;
            if(Seconds>.77f)D.Art(G);
            else
            {
                D.Line(0,0,1920,1080,Color(0x090A12));
                V2::Reveal(D,G,0,0,1920,256,V2::Beat(Seconds,0,.255f));
                for(int I=0;I<3;++I)
                {
                    const int X=I==0?0:93+I*578;
                    V2::Reveal(D,G,X,256,I==1?578:671,634,V2::Beat(Seconds,.12f+I*.114f,.31f),V2::EEdge::Bottom);
                }
                V2::Reveal(D,G,0,890,1920,190,V2::Beat(Seconds,.47f,.29f),V2::EEdge::Bottom);
            }
#if PLATFORM_ANDROID
            D.Line(1304,796,468,66,Color(0x090A12));
            D.Body(TEXT("双手握拳，手背向外，拳心朝自己"),1538,832,23,
                V2::Paper(V2::Beat(Seconds,.36f,.16f)),.5f,454,55);
#endif
            // Kit 2 bakes the fist instructions into the flat poster. Replace just
            // the Chinese lines in those two columns, leaving rings and hit planes intact.
            if(Attack && !Attack->bFists)
            {
                for(int I=0;I<2;++I)
                {
                    const int X=382+578*I;
                    const float Age=Seconds-.12f-I*.114f;
                    D.BeginRun();
                    D.Line(X-150,656,300,76,Color(0x090A12));
                    D.Line(X-234,796,468,66,Color(0x090A12));
                    D.Body(I?Attack->Pair:Attack->Single,X,694,39,CueTone(I).CopyWithNewOpacity(V2::Beat(Age,.04f,.16f)),.5f,266,65);
                    D.Body(I?Attack->PairHint:Attack->SingleHint,X,832,23,V2::Paper(V2::Beat(Age,.015f,.16f)),.5f,454,55);
                }
            }
        }
        else if(Seconds<(Part<3?.115f+Part*.114f:.56f))return L;
        else if(Part==ArcView::Controls)
        {
            if(Focus>.001f)
                D.Body(TEXT("击碎墙面进入关卡   /   下蹲或侧身，闪避攻击"),960,880,24,Gray(Focus),.5,1080,65);
        }
        else if(Part==ArcView::Back)
        {
            D.Hot({94,902,230,86},Focus,0,bDown);
        }
        else if(Part==ArcView::Start)
        {
            // Replace only the baked label. Preserve the right-hand glyph and touch target.
            if(bPreparing)
            {
                D.Line(1514,902,206,88,V2::Lavender());
                D.Body(TEXT("准备中…"),1617,946,30,Color(0x090A12),.5f,188);
            }
            D.Hot({1512,900,299,92},Focus,0,bDown);
        }
        else if(Part==ArcView::Practice)
        {
            D.Box(799,906,320*V2::Beat(Seconds,.55f,.17f),79,0,Color(0x090A12),Lilac(.8f),1.6f);
            if(Seconds>.64f)D.Body(TEXT("进入练习"),959,946,23,White(),.5f,273);
            D.Hot({799,906,320,79},Focus,0,bDown);
        }
        else
        {
            const float T=.32f+.54f*(.5f+.5f*FMath::Sin(Seconds*3.6f-Part*.76f));
            const float R=107.f*(1.f+Focus*.046f)*V2::Beat(Seconds,.115f+Part*.114f,.25f);
            if(R<1)return L;
            D.CirclePair(382+578*Part,472,R,R*(1.40f-.40f*T),CueTone(Part));
        }
        if(Part==ArcView::Header)P->DrawPanelTouches(D);
        return L;
    }
private:
    TWeakObjectPtr<AJXWristUI> Owner;
    const FJXAttackGuide* Attack=nullptr;
    int32 Part=ArcView::Header;
    float Focus=0,Seconds=0;
    bool bDown=false,bPreparing=false;
};
