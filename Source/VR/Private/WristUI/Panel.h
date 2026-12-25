#pragma once
#include "KitMotion.h"
#include "Components/WidgetComponent.h"
#include "Widgets/SLeafWidget.h"

class SWristAction final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SWristAction) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&,AJXWristUI* P){Owner=P;}
    FVector2D ComputeDesiredSize(float)const override{return FVector2D(254,98);}
    int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,FSlateWindowElementList& Out,
                  int32 Layer,const FWidgetStyle&,bool)const override
    {
        if(const auto* UI=Owner.Get())
        {
            BWKit::FPaint D(*UI,Geo,Out,Layer);
            const float K=UI->ActionEmphasis(true,false);
            D.Center(BWKit::V2::DeckReturn,127,49,185,48,
                FLinearColor::White+(BWKit::Lilac()-FLinearColor::White)*K);
            if(K>.01f)D.Line(34.5f,82,185*K,3,BWKit::Lilac());
        }
        return Layer;
    }
private:
    TWeakObjectPtr<AJXWristUI> Owner;
};

class SWristPanel final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SWristPanel) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&,AJXWristUI* P){Owner=P;}
    FVector2D ComputeDesiredSize(float) const override{return FVector2D(1920,1080);}

    // Use the same authored rectangles for projected fingers and mouse reach.
    // Both halves of the volume scale retain the game's 10% step controls.
    static BWKit::FRegion Zone(int Id,const AJXWristUI& P)
    {
        using namespace BWKit::Zones;
        if(P.QuickParent.IsSet())
        {
            if(Id==0||Id==1)return {752.f+476.f*Id,385,168,120};
            if(Id>=8&&Id<=10)return {752.f+222.f*(Id-8),550,200,110};
            return {524,728,872,132};
        }
        const bool Pause=P.bSuspended,After=P.bShowingResults;
        const float Offset=Pause?222:After?202:0;
        if(Id>=8&&Id<=10)return {170.f+134*(Id-8),541+Offset,121,66};
        if(Id==12)return Pause||After?BWKit::FRegion{100,148,881,121}:BWKit::FRegion{884,60,729,132};
        if(Id==6){auto R=WristChart_action;R.Y+=Offset;return R;}
        if(Id==7){auto R=WristHistory_action;R.Y+=Offset;return R;}
        if(Id==11)return {134,572,299,68};
        if(Id<2)
        {
            if(After)return {170.f+196*Id,740+Offset,196,84};
            return Pause?BWKit::FRegion{1190.f+202*Id,531,202,84}:BWKit::FRegion{1082.f+262*Id,363,262,84};
        }
        if(After)return {1038.f,395.f+(Id==5?0.f:Id==3?288.f:144.f),661,120};
        if(Pause)
        {
            if(Id==5)return {1042,771,314,80};
            if(Id==3)return {1379,771,314,80};
            return {1042,659,651,86};
        }
        if(Id==5)return {1338,468,385,83};
        if(Id==3)return {123,907,263,88};
        if(Id==2||Id==13)return {936,468,375,83};
        return {1658,90,90,80};
    }
    static FIntRect Button(int Id,const AJXWristUI& P){return BWKit::Bounds(Zone(Id,P));}
    static bool Active(int Id,const AJXWristUI& P)
    {
        if(P.QuickParent.IsSet())return Id==0||Id==1||Id==4||(Id>=8&&Id<=10);
        if(Id==4||Id==12)return true;
        if(Id>=8 && Id<=10)return P.bKitOptions;
        if(P.bInLobby)return Id==13;
        if(Id==0||Id==1)return !P.bShowingResults||P.bKitOptions;
        if(Id==6)return P.bKitOptions&&!P.InPractice();
        if(Id==7)return P.bKitOptions&&P.CanTeach();
        if(Id==11)return P.bShowingResults;
        if(Id==2)return !P.bSuspended&&!P.bShowingResults&&(P.CanPause()||P.CanTeach());
        if(Id==13)return !P.bSuspended&&!P.bShowingResults&&!P.CanPause()&&!P.CanTeach();
        return Id==3||Id==5;
    }
    static int Hit(FVector2D UV,const AJXWristUI& P)
    {
        const FIntPoint Pt(FMath::FloorToInt(UV.X),FMath::FloorToInt(UV.Y));
        for(int I=0;I<UE_ARRAY_COUNT(P.WristFocus);++I)
            if(Active(I,P)&&Button(I,P).Contains(Pt))return I;
        return INDEX_NONE;
    }

    int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,FSlateWindowElementList& Out,
                  int32 L,const FWidgetStyle&,bool) const override
    {
        const auto* P=Owner.Get();
        if(!P)return L;
        using namespace BWKit;
        FPaint D(*P,Geo,Out,L);
        if(P->QuickParent.IsSet())
        {
            // Only non-navigating settings can sit above another page. The
            // three quality buttons use the original normal/hover/press art.
            const auto Ink=Color(0x090A12);
            D.Box(470,192,980,735,0,Ink);
            D.Box(470,192,980,132,0,Color(0x5126ED));
            D.Body(TEXT("设置"),524,258,44,White(),0,340);
            D.Eng(TEXT("SETTINGS"),1396,258,31,White(),1);
            D.Body(TEXT("音量"),524,445,35,White(),0,202);
            D.Body(FString::Printf(TEXT("%d%%"),P->VolumeSteps*10),1074,445,40,White(),.5f,235);
            D.Center(QualityLabel,601,605,154,45);
            for(int Id : {0,1,4,8,9,10})
            {
                const auto R=Zone(Id,*P);
                const float X=R.X+.5f*R.W,Y=R.Y+.5f*R.H;
                const bool Over=P->Hover==Id,Down=P->PanelContact==Id;
                if(Id>=8)
                {
                    const auto& Art=Buttons::Quality[(Id-8)*2+(Id-8==P->PictureQuality)];
                    D.Center(Down?Art.Pressed:Over?Art.Focused:Art.Idle,X,Y,R.W,R.H);
                    continue;
                }
                D.Box(R.X,R.Y,R.W,R.H,0,Down?White():Id==4?V2::Lavender():Color(0x28243E),Lilac(),2.f);
                const auto Tint=Id==4||Down?Ink:White();
                if(Id==4)D.Body(TEXT("返回"),X,Y,40,Tint,.5f,R.W);
                else
                {
                    D.Line(X-23,Y-3,46,6,Tint);
                    if(Id==1)D.Line(X-3,Y-23,6,46,Tint);
                }
                if(Over)D.Hot(R,1.f,1.f,Down);
            }
            P->DrawPanelTouches(D);
            return L;
        }
        if(P->bGuide)
        {
            const int Hands=int(P->bLeftValid)+int(P->bRightValid);
            V2::Reveal(D,Tracking,605,284,710,512,V2::Beat(P->FocusTime,0,.24f),V2::EEdge::Bottom);
            if(P->FocusTime<.16f)return L;
            D.Led(FString::FromInt(Hands),680,608,114,Lilac());
            D.Eng(TEXT("/ 2"),801,646,27,White(.76f));
            D.Art(Hands==2?TrackBoth:Hands==1?(P->bLeftValid?TrackRight:TrackLeft):TrackRaise);
            if(Hands<2)D.Art(TrackRelease);
            return L;
        }

        const bool After=P->bShowingResults,Pause=P->bSuspended;
        const int Level=P->KitLevel,Song=P->KitTrack;
        bool Styled[UE_ARRAY_COUNT(P->WristFocus)]={};
        auto ActionArt=[&](int32 Id,const FButtonArt& Art,float Offset=0.f)
        {
            Styled[Id]=true;
            D.Button(Art,P->Hover==Id?1.f:P->WristFocus[Id],P->PanelContact==Id,Offset);
        };
        const float Position=P->KitDuration>0?FMath::Clamp(P->KitTime/P->KitDuration,0.f,1.f):0.f;
        // Keep the left legend readable even in bright passthrough. This
        // is part of the panel and never dims the whole headset viewport.
        const auto Veil=FLinearColor::White.CopyWithNewOpacity(Pause?.88f:.73f);
        if(!After&&!Pause)D.Center(PulseShadow,332,Pause?309:239,1110,Pause?1130:898,Veil);
        if(!Pause && !P->bInLobby && P->bLeftValid && P->Phase>.77f)
        {
            // Intersect the ray through the real dorsal switch with the menu.
            // No photographic hands, placeholder badges or head-locked icons.
            const auto& W=P->Menu->GetComponentTransform();
            const FVector A=W.InverseTransformPosition(P->Eye->GetComponentLocation());
            const FVector B=W.InverseTransformPosition(P->Dial),V=B-A;
            if(V.X<-.1 && A.X>0.)
            {
                const FVector Q=A-V*(A.X/V.X);
                const FVector2f Target(After?1052:926,After?542:593);
                const FVector2f Bend(After?935:905,Target.Y);
                FVector2f Point(960-Q.Y,540-Q.Z);
                if(Point.X>0&&Point.X<Target.X&&Point.Y>0&&Point.Y<1080)
                {
                    Point+=(Bend-Point).GetSafeNormal()*40;
                    D.Path({Point,Bend,Target},White(After?.70f:.63f),After?1.35f:1.7f);
                    D.Box(Point.X-5,Point.Y-5,10,10,5,Lilac());
                    if(!After)D.Box(Target.X-3,Target.Y-3,6,6,3,Lilac());
                }
            }
        }
        const TCHAR* Levels[]={TEXT("天体回廊"),TEXT("倒悬之城"),TEXT("自由选曲")};
        const TCHAR* Songs[]={TEXT("Chrome Dreams"),TEXT("FAITHLESS"),TEXT("Rapture"),TEXT("Siren"),TEXT("HARDMAXX")};
        const FString Name=Song>=0&&Song<5?FString(Songs[Song]):P->KitName;
        auto VolumeLine=[&](float X,float Y,float W)
        {
            const float Len=W-262.f,T=P->VolumeSteps*.1f,S=X+148.f,SliderX=S+Len*T;
            D.BeginRun();D.Line(S,Y-3,Len,6,Gray(.47f));D.Line(S,Y-3,Len*T,6,V2::Lavender());
            D.Line(SliderX-10,Y-19,20,38,Color(0xCDBDFF));D.Line(SliderX-2,Y-10,4,20,Color(0x090A12));
            D.Credit(FString::Printf(TEXT("%d%%"),P->VolumeSteps*10),X+W,Y,29,White(),1,102);
        };
        const float A=P->Phase;
        if(After)
        {
            const auto& Art=V2::After[Level];
            if(A>=1.f)D.Art(Art);
            else
            {
                V2::Reveal(D,Art,100,148,881,121,V2::Beat(A,0,.41f));
                V2::Reveal(D,Art,100,269,881,633,V2::Beat(A,.11f,.56f),V2::EEdge::Top);
                V2::Reveal(D,Art,981,148,776,229,V2::Beat(A,.08f,.48f),V2::EEdge::Right);
                for(int I=0;I<3;++I)
                    V2::Reveal(D,Art,981,377+144*I,776,I==2?237:144,V2::Beat(A,.23f+.136f*I,.445f));
            }
        }
        else if(Pause)
        {
            V2::Reveal(D,V2::Pause,100,148,881,475,V2::Beat(A,0,.49f),V2::EEdge::Top);
            if(!P->bKitOptions&&A>.4f)D.Credit(Name,148,636,32,White(),0,750);
            auto Body=V2::PauseBody;
            Body.X=981;Body.Y=148;
            V2::Reveal(D,Body,981,148,776,497,V2::Beat(A,.08f,.48f),V2::EEdge::Right);
            V2::Reveal(D,Body,981,645,776,115,V2::Beat(A,.41f,.37f));
            V2::Reveal(D,Body,981,760,776,142,V2::Beat(A,.52f,.42f));
            if(A<.44f)return L;
            D.Body(Levels[Level],1038,245,39,White(),0,242);
            D.Body(P->bKitHard?TEXT("困难模式"):TEXT("普通模式"),1692,246,21,Color(0xC5DCFF),1,236);
            D.Wave(1043,371,650,102*V2::Beat(A,.44f,.44f),Song,Position,114,V2::Lavender(),P->KitEnvelope);
            D.Credit(Clock(P->KitTime),1042,460,25,White(),0,207);
            D.Credit(Clock(FMath::RoundToInt(P->KitDuration)),1692,460,25,White(),1,207);
            VolumeLine(1043,573,650);
        }
        else
        {
            auto Wrist=V2::Wrist;
            Wrist.X=884;Wrist.Y=60;
            V2::Reveal(D,Wrist,884,60,891,132,V2::Beat(A,0,.43f));
            V2::Reveal(D,Wrist,884,192,891,401,V2::Beat(A,.16f,.58f),V2::EEdge::Top);
            const auto& Imprint=V2::WristName[FMath::Clamp(P->EquippedImprint,0,3)];
            V2::Reveal(D,Imprint,Imprint.X,Imprint.Y,Imprint.W,Imprint.H,V2::Beat(A,.16f,.50f),V2::EEdge::Right);
            if(A<.34f)return L;
            D.Body(Levels[Level],935,248,27,White(),0,167);
            D.Credit(Name,1117,250,26,Color(0xC5DCFF),0,298);
            D.Health(1509,249,P->Lives,P->MaxLives,.883f);
            D.Wave(939,312,775,72*V2::Beat(A,.34f,.43f),Song,Position,126,V2::Lavender(),P->KitEnvelope);
            if(A<.47f)return L;
            VolumeLine(936,405,786);
            if(P->CanTeach())
            {
                D.Box(936,468,375,83,0,V2::Lavender());
                D.Body(TEXT("战斗教学"),1123,509,24,Color(0x090A12),.5f,305);
            }
            else if(A>.51f)D.Art(V2::WristPause[!P->CanPause()||P->bInLobby],884,60);
            if(!P->bInLobby)V2::Reveal(D,V2::Home,123,907,263,88,V2::Beat(A,.46f,.39f));
            else D.Box(1336,466,390,88,0,Color(0x090A12));
        }
        // Options that have no equivalent in the 14 / 15 / 17 plates share
        // a side tray. It is open on the original pre-game settings screen.
        if(P->bKitOptions&&A>.56f)
        {
            const float Offset=Pause?222:After?202:0;
            D.Box(132,440+Offset,466,After?392:P->CanTeach()?396:293,0,Color(0x11111B,.86f),White(.31f),1.2f);
            D.Art(QualityLabel,0,Offset);
            for(int I=0;I<3;++I)ActionArt(8+I,Buttons::Quality[I*2+(I==P->PictureQuality)],Offset);
            if(!P->bInLobby&&!P->InPractice())ActionArt(6,Buttons::WristChart,Offset);
            if(P->CanTeach())ActionArt(7,Buttons::WristHistory,Offset);
            if(After)
            {
                D.Body(TEXT("音量"),172,782+Offset,22,White(),0,90);
                const float K=P->VolumeSteps*.1f;
                D.BeginRun();
                for(int I=0;I<=36;++I)D.Line(269+I*5.2f,771+Offset,2,22,I<=K*36?Lilac():Gray(.33f));
                D.Eng(FString::Printf(TEXT("%d%%"),P->VolumeSteps*10),552,782+Offset,15,White(),1);
            }
        }
        for(int I=0;I<UE_ARRAY_COUNT(P->WristFocus);++I)
        {
            if(Styled[I]||!Active(I,*P))continue;
            const float F=P->Hover==I?1.f:P->WristFocus[I];
            if(F>.005f)D.Hot(Zone(I,*P),F,1.f,P->PanelContact==I);
        }
        P->DrawPanelTouches(D);
        return L;
    }
private:
    TWeakObjectPtr<AJXWristUI> Owner;
};
