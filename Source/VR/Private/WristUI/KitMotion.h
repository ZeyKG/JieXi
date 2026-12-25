#pragma once
#include "KitPaint.h"

// Presentation only. All times are local UI clocks, independent of music and hit judgement.
namespace BWKit::V2
{
inline FLinearColor Lavender(float A=1.f){return Color(0xB29AFF,A);}
inline FLinearColor Paper(float A=1.f){return Color(0xF5F6F1,A);}
// Art and hit testing share the 1920 x 1080 design grid. Reveal actual
// content in its own bounds, without masking the entire menu or MR world.
enum class EEdge { Left,Right,Top,Bottom };
inline float Beat(float Age,float Start,float Span)
{
    const float Tail=1.f-FMath::Clamp((Age-Start)/Span,0.f,1.f);
    return 1.f-Tail*Tail*Tail;
}
inline void Reveal(const FPaint& D,FSlice A,int X,int Y,int W,int H,float T,
                   EEdge Edge=EEdge::Left,float Travel=0.f)
{
    if(T<=0.f)return;
    const bool Vertical=Edge==EEdge::Top||Edge==EEdge::Bottom;
    const int32 Length=Vertical?H:W;
    const int32 Miss=Length-FMath::RoundToInt(T*Length);
    if(Miss>=Length)return;
    if(Edge==EEdge::Bottom)Y+=Miss;
    if(Edge==EEdge::Right)X+=Miss;
    if(Vertical)H-=Miss;else W-=Miss;
    A.U+=X-A.X; A.V+=Y-A.Y; A.W=W; A.H=H;
    const float Shift=Travel*(1.f-T);
    D.BeginRun();
    D.Quad(A,X+(Vertical?0.f:Shift),Y+(Vertical?Shift:0.f),W,H,FLinearColor::White);
}
inline void SplitTitle(const FPaint& D,FSlice A,int X,int Y,int W,int H,float Seconds,float Delay)
{
    const int MID=H*5/9;
    Reveal(D,A,X,Y,W,MID,Beat(Seconds,Delay,.24f),EEdge::Left,-64);
    Reveal(D,A,X,Y+MID,W,H-MID,Beat(Seconds,Delay+.05f,.225f),EEdge::Left,42);
}
inline void Stage(const FPaint& D,int Id,float Age)
{
    if(Age>=.70f){D.Art(Fixed[Id]);return;}
    const auto& Art=Fixed[Id];
    const auto& Scene=StageBackground[Id];
    const auto& Type=StageLetters[Id];
    D.BeginRun();
    D.Line(0,0,681*Beat(Age,0,.25f),819,Color(Id?0xB02148:0x5324EF));
    // The corridor opens outwards. The inverted city drops from its roof.
    for(int N=0;N<5;++N)
    {
        const int Left=681+1239*N/5;
        const float T=Beat(Age,.032f*(Id?N:FMath::Abs(N-2)),.355f);
        Reveal(D,Scene,Left,0,681+1239*(N+1)/5-Left,819,T,Id?EEdge::Top:EEdge::Bottom);
    }
    Reveal(D,Art,0,0,641,138,Beat(Age,.10f,.22f));
    Reveal(D,Art,1568,0,352,138,Beat(Age,.32f,.20f),EEdge::Right);
    Reveal(D,Art,1750,548,170,271,Beat(Age,.31f,.25f),EEdge::Bottom);
    SplitTitle(D,Type,40,138,1112,195,Age,.083f);
    SplitTitle(D,Type,40,333,1112,117,Age,.157f);
    SplitTitle(D,Type,40,450,1112,144,Age,.217f);
    Reveal(D,Art,0,608,681,185,Beat(Age,.34f,.25f),EEdge::Top);
    D.BeginRun();D.Line(0,819,1920,261*Beat(Age,.27f,.21f),Color(0x090A12));
    Reveal(D,Art,0,819,316,261,Beat(Age,.37f,.21f),EEdge::Left);
    Reveal(D,Art,1392,819,528,261,Beat(Age,.42f,.265f),EEdge::Right);
}
inline void Import(const FPaint& D,int Id,float Age)
{
    const auto& A=Read[Id];
    if(Age>.69f){D.Art(A);return;}
    D.BeginRun();D.Line(0,0,1920,1080,Color(0x090A12));
    Reveal(D,A,888,0,1032,823,Beat(Age,0,.35f),EEdge::Right);
    Reveal(D,A,0,0,888,203,Beat(Age,.05f,.27f));
    SplitTitle(D,A,0,203,888,168,Age,.10f);
    SplitTitle(D,A,0,371,888,136,Age,.17f);
    Reveal(D,A,0,507,888,316,Beat(Age,.26f,.28f),EEdge::Top);
    Reveal(D,A,0,823,1920,257,Beat(Age,.34f,.32f),EEdge::Bottom);
}
inline void Glitch(const FPaint& D,const FSlice& A,float Age,bool Leaving=false)
{
    const float F=Age/(Leaving?.46f:.62f);
    if(F>=1.f){if(!Leaving)D.Art(A);return;}
    if(F<0)return;
    const float T=Leaving?1.f-F:F;
    const int Step=int(F*19);
    const float Power=(1.f-T)*(.57f+.53f*float((Step*7)%11)/10);
    D.BeginRun();
    for(int J=0;J<9;++J)
    {
        const int Code=(Step*19+J*13+Step*J)%27;
        if(Code<6&&T<.38f)continue;
        const int Start=J*A.H/9;
        FSlice BandArt=A;BandArt.H=(J+1)*A.H/9-Start;BandArt.V+=Start;
        const float X=A.X+(Code-13)*Power*4.3f,Y=A.Y+Start;
        const float Opacity=FMath::Min(1.f,T*4);
        D.Quad(BandArt,X-48*Power,Y+4*Power,A.W,BandArt.H,Color(0xFF245B,Power*Opacity));
        D.Quad(BandArt,X+57*Power,Y-3*Power,A.W,BandArt.H,Color(0x44F8FF,Power*Opacity));
        D.Quad(BandArt,X,Y,A.W,BandArt.H,FLinearColor::White.CopyWithNewOpacity(Opacity));
    }
}
inline void Spin(const FPaint& D,const FSlice& Src,float X,float Y,float Scale,float Angle,float Alpha=1)
{
    const float W=Src.W*Scale,H=Src.H*Scale;
    D.BeginRun();
    D.Quad(Src,X-W*.5f,Y-H*.5f,W,H,FLinearColor::White.CopyWithNewOpacity(Alpha),Angle,FVector2f(W*.5f,H*.5f));
}
inline void Vinyl(const FPaint& D,int Pick,float Age,float Now,bool Playing,float Seconds,bool Imported=false)
{
    const int Id=FMath::Clamp(Pick,0,2);
    constexpr float TrackTempo[]={126.f,150.f,104.5f};
    const float T=FMath::Clamp(Age/.716f,0.f,1.f);
    const float K=Imported?.929f:.987f;
    const float Scale=K*(1.f+2.2f*FMath::Pow(1.f-T,4.f));
    const float X=FMath::Lerp(980.f,Imported?1417.f:1517.f,1.f-FMath::Pow(1.f-T,3.f));
    const float Y=Imported?471.f:412.f+96*(1.f-T);
    const float R=Playing?Seconds*TrackTempo[Id]*.0174533f:0;
    const float A=Now*.224f+R+(1-T)*5.6f;
    Spin(D,Imported?Local:Record[Id],X,Y,Scale,0);
    Spin(D,Field[Id*2],X,Y,Scale,A+.087f*FMath::Sin(Now*3));
    Spin(D,Field[Id*2+1],X,Y,Scale,A-.125f*FMath::Sin(Now*2.4f));
    if(!Imported)Spin(D,Label[Id],X,Y,Scale,R);
    if(T<.78f)
    {
        const float Fade=FMath::Clamp((.78f-T)*5,0.f,1.f);
        for(int J=0;J<3;J++)Spin(D,Band[J],X,Y,Scale,(J==1?-1.f:1.f)*(1-T)*(J+5),Fade);
        if(!Imported)Spin(D,Slug[Id],X,Y,Scale,0,Fade);
    }
    if(T>.53f)Spin(D,Listen[Playing],X,Y,Scale,0);
    if(Playing)D.Arc(X,Y,Scale*306.f,FMath::Clamp(Seconds/12.f,0.f,1.f),Lavender());
}
}
