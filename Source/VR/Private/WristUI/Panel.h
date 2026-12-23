#pragma once
#include "PosterGrid.h"
#include "Widgets/SLeafWidget.h"

// Preserve both the return card and the two curved flanks' physical surfaces.
class SWristAction final : public SLeafWidget
{
public:
    enum class EAction { Return, Back, Start };
    SLATE_BEGIN_ARGS(SWristAction) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&,AJXWristUI* InOwner,EAction InAction)
    {
        Owner=InOwner;
        Action=InAction;
    }
    FVector2D ComputeDesiredSize(float) const override
    {
        return Action==EAction::Return?FVector2D(324,112):FVector2D(258,1200);
    }
    int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,FSlateWindowElementList& Out,
                  int32 Layer,const FWidgetStyle&,bool) const override
    {
        const auto* UI=Owner.Get();
        if(!UI)return Layer;
        JXPoster::FPrint Print(*UI,Geo,Out,Layer,UI->LightOnDark());
        const bool Deck=Action==EAction::Return;
        const bool Start=Action==EAction::Start;
        const float Weight=UI->ActionEmphasis(Deck,Start);
        const auto Color=FMath::Lerp(Start?Print.Blue:Print.Ink,Print.Hot,Weight);
        if(Deck)
        {
            Print.Type(TEXT("返回"),162,56-4*Weight,50,Color,.5,290);
        }
        else
        {
            const FString Caption=Start?TEXT("开始游戏"):TEXT("返回选曲");
            for(int32 I=0;I<4;++I)
                Print.Type(Caption.Mid(I,1),129,298+I*200,Start?101:89,Color,.5,204);
        }
        return Layer;
    }
private:
    TWeakObjectPtr<AJXWristUI> Owner;
    EAction Action=EAction::Return;
};

class SWristPanel final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SWristPanel) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&,AJXWristUI* P){Owner=P;}
    FVector2D ComputeDesiredSize(float) const override{return FVector2D(800,640);}

    // Coordinates in the 800 x 640 projection. Use identical rectangles for
    // the letters, the desktop ray and the approaching right index finger.
    static FIntRect Button(int Id,bool Lobby,bool FourRows,bool History)
    {
        if(Id>=8 && Id<=10)
        {
            const int X=22+(Id-8)*256;
            return FIntRect(X,12,X+244,120);
        }
        if(Lobby)return FIntRect(421,335,799,505);
        // Leave the lower edge clear of the bright wrist icons.
        if(Id<2)return FIntRect(34+166*Id,342,184+166*Id,History?422:452);
        if(Id==6)return History?FIntRect(34,422,350,508):FIntRect(34,452,350,560);
        if(Id==7)return FIntRect(34,508,350,594);
        const int Row=Id==2?0:Id==5?1:Id==3?2:3;
        const int Center=FourRows ? 187+117*Row : 207+150*(Row-1);
        return FIntRect(391,Center-56,777,Center+56);
    }
    static int Hit(FVector2D UV,bool Lobby,bool FourRows,bool History)
    {
        const FIntPoint Pixel(FMath::FloorToInt(UV.X),FMath::FloorToInt(UV.Y));
        for(int I=8;I<=10;++I)if(Button(I,Lobby,FourRows,History).Contains(Pixel))return I;
        for(int I=Lobby?4:0;I<(Lobby?5:History?8:7);++I)
        {
            if(I==2&&!FourRows)continue;
            if(Button(I,Lobby,FourRows,History).Contains(Pixel))return I;
        }
        return -1;
    }
    int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,FSlateWindowElementList& Out,
                  int32 L,const FWidgetStyle&,bool) const override
    {
        const auto* P=Owner.Get();
        if(!P)return L;
        JXPoster::FPrint Print(*P,Geo,Out,L,P->LightOnDark());
        using C=FLinearColor;
        const float T=P->Phase;
        auto Reveal=[T](C Color,float Y){Color.A*=FMath::SmoothStep(.08f,.42f,T-.52f*(1-Y/640.f));return Color;};
        if(P->bGuide)
        {
            const int32 Hands=int(P->bLeftValid)+int(P->bRightValid);
            Print.Type(TEXT("手部追踪"),52,117,49,Print.Ink,0.,677);
            Print.Type(FString::FromInt(Hands),43,323,193,Print.Blue,0.,187);
            Print.Type(TEXT("/ 2"),228,381,58,Print.Blue,0.,126);
            Print.Type(Hands==2?TEXT("双手已追踪"):Hands==1?(P->bLeftValid?TEXT("抬起右手"):TEXT("抬起左手")):
                TEXT("抬起双手"),413,297,52,Print.Ink,0.,353);
            if(Hands<2)Print.Type(TEXT("放下手柄"),414,397,36,Print.Soft,0.,344);
            return L;
        }
        const bool Lobby=P->bInLobby;
        const bool FourRows=P->CanPause()||P->CanTeach();
        auto Action=[&](int Id,const TCHAR* Text,int Size,C Base)
        {
            const FIntRect Box=Button(Id,Lobby,FourRows,P->CanTeach());
            const bool Center=Id<2 || Id>=6 || Lobby;
            const float Focus=P->WristFocus[Id];
            const float Y=Box.Min.Y+Box.Height()*.5f;
            const float X=Box.Min.X+(Center?Box.Width()*.5f:38.f);
            const float Aim=P->Hover==Id?1.f:0.f;
            const C Accent=FMath::Lerp(Base,Print.Hot,Aim);
            Print.Type(Text,X,Y-5*Focus,FMath::RoundToInt(Size*(1+.08f*Focus)),
                Reveal(Accent,Y),Center?.5:0.,Box.Width()-(Center?22:60));
        };
        const TCHAR* Modes[]={TEXT("流畅画质"),TEXT("推荐画质"),TEXT("清晰画质")};
        for(int32 I=0;I<3;++I)
        {
            const bool Selected=P->PictureQuality==I;
            Action(8+I,Modes[I],38,Selected?Print.Blue:Print.Ink);
            if(!Selected)continue;
            const float Mid=144.f+256.f*I;
            TArray<FVector2f> Points={FVector2f(Mid-60,110),FVector2f(Mid+60,110)};
            FSlateDrawElement::MakeLines(Out,++L,Geo.ToPaintGeometry(),Points,ESlateDrawEffect::None,
                Reveal(Print.Blue,110),true,4.f);
        }
        Print.Type(TEXT("音量"),52,175,40,Reveal(Print.Ink,175),0.,295);
        Print.Type(FString::FromInt(P->VolumeSteps*10),41,268,103,Reveal(Print.Blue,268),0.,231);
        Print.Type(TEXT("%"),346,284,45,Reveal(Print.Blue,284),1.,64);
        Action(0,TEXT("-"),73,Print.Ink);
        Action(1,TEXT("+"),73,Print.Ink);
        if(!Lobby && !P->InPractice())Action(6,TEXT("调试音谱"),41,Print.Blue);
        if(P->CanTeach())Action(7,TEXT("游玩记录"),41,Print.Ink);
        if(FourRows) Action(2,P->CanTeach()?TEXT("进入教学"):P->bSuspended?TEXT("已暂停"):TEXT("暂停"),46,Print.Ink);
        Action(5,P->bShowingResults?TEXT("重新开始"):TEXT("拳套印记"),46,Print.Ink);
        Action(3,P->InPractice()?TEXT("退出教学"):TEXT("返回现实"),46,Print.Ink);
        Action(4,P->bShowingResults?TEXT("继续探索"):TEXT("继续"),51,Print.Blue);
        return L;
    }
private:
    TWeakObjectPtr<AJXWristUI> Owner;
};

