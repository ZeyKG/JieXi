#pragma once
#include "BWKitAtlas.h"
#include "KitSlices.inl"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "CanvasItem.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "../JXGameFont.h"

namespace BWKit
{
using FColorInk=FLinearColor;
inline FColorInk Color(uint32 Code,float A=1.f)
{
    return FLinearColor::FromSRGBColor(FColor(Code>>16,Code>>8,Code)).CopyWithNewOpacity(A);
}
inline FColorInk White(float A=1.f){return Color(0xF6F8FC,A);}
inline FColorInk Lilac(float A=1.f){return Color(0xBCAADB,A);}
inline FColorInk Gray(float A=1.f){return Color(0xC1C7CE,A);}
inline FColorInk ErrorInk(float A=1.f){return Color(0xFFBDAC,A);}
inline FColorInk Tone(int32 Level){return Color(Level==0?0x9ABDFF:Level==1?0xFE6D62:0xC3A5FF);}
inline FColorInk CueTone(int32 Kind){return Color(Kind==1?0xFFFD8D:Kind==2?0x79ACD6:0xFFFFFF);}
inline int32 LevelId(int32 Song) { return Song==1?0:Song==0?1:2; }
inline int32 TrackId(int32 Song,int32 Preset){return Song<2?LevelId(Song):Preset>=0&&Preset<3?2+Preset:5;}
inline FString Pad(int32 N) {return FString::Printf(TEXT("%02d"),N);}
inline FString Clock(double Sec)
{
    const int32 T=FMath::Max(0,FMath::FloorToInt(Sec));
    return FString::Printf(TEXT("%02d:%02d"),T/60,T%60);
}
inline FIntRect Bounds(FRegion R)
{
    return {FMath::RoundToInt(R.X),FMath::RoundToInt(R.Y),FMath::RoundToInt(R.X+R.W),FMath::RoundToInt(R.Y+R.H)};
}
inline FVector2f MinUV(const FSlice& A)
{
    const auto& B=Sheets[A.Sheet];
    return FVector2f(float(A.U)/B.W,float(A.V)/B.H);
}
inline FVector2f MaxUV(const FSlice& A)
{
    const auto& B=Sheets[A.Sheet];
    return FVector2f(float(A.U+A.W)/B.W,float(A.V+A.H)/B.H);
}

template<typename T>
inline void Envelope(const T& Pcm,TArray<float>& LocalEnvelope)
{
    LocalEnvelope.Reset();
    if(Pcm.IsEmpty())return;
    // Read at most 64 samples per column on import. Never scan a track on paint.
    constexpr int N=224;
    float Max=.001f;
    for(int I=0;I<N;++I)
    {
        const int32 A=int64(I)*Pcm.Num()/N,B=int64(I+1)*Pcm.Num()/N;
        float V=0.f;
        for(int J=A;J<B;J+=FMath::Max(1,(B-A)/64))V=FMath::Max(V,FMath::Abs(float(Pcm[J])));
        LocalEnvelope.Add(V);
        Max=FMath::Max(V,Max);
    }
    for(float& V:LocalEnvelope)V/=Max;
}

// Exact variable advances and cap-centres from geo()/eng()/led() in UI.js.
// The glyphs here are white masks for frequently changing ASCII and Pulse
// counters. Other strings go through the matching cooked Chinese typeface.
enum class EFamily { Linear, English, Dot };
template<class T>
struct TKitRun
{
    using C=FLinearColor;
    void Print(const FString& Text,float X,float Y,float H,C Tint,float Align=0.f,
               float Space=0.f,EFamily Face=EFamily::Linear,float Limit=4096.f)const
    {
        if(Text.IsEmpty()||H<=0.f||Tint.A<=0.f||Limit<=0.f)return;
        const bool D=Face==EFamily::Dot;
        const float Ratio=Face==EFamily::English?.91f:1.f;
        const FLetter* Table=D?LettersD:LettersR;
        const int32 Count=D?int32(UE_ARRAY_COUNT(LettersD)):int32(UE_ARRAY_COUNT(LettersR));
        TArray<const FLetter*,TInlineAllocator<40>> Run;
        float W=-Space;
        for(const TCHAR Char:Text)
        {
            const TCHAR Key=FChar::ToUpper(Char);
            const FLetter* Glyph=nullptr;
            for(int32 J=0;J<Count;++J)if(Key==Table[J].Value){Glyph=Table+J;break;}
            if(!Glyph)return;
            W+=Glyph->Advance*H/800.f*Ratio+Space;
            Run.Add(Glyph);
        }
        const float Fit=FMath::Min(1.f,Limit/FMath::Max(1.f,W));
        float Cursor=X-W*Align*Fit;
        const float SY=H/(D?168.f:56.f)*Fit,SX=Ratio*SY;
        auto& Dest=*static_cast<const T*>(this);
        Dest.BeginRun();
        for(const FLetter* G:Run)
        {
            const auto& A=G->Art;
            if(A.W)Dest.Quad(A,Cursor+(A.X-24)*SX,Y+(A.Y-122)*SY,A.W*SX,A.H*SY,Tint);
            Cursor+=(G->Advance*H/800.f*Ratio+Space)*Fit;
        }
    }
    void Eng(const FString& Text,float X,float Y,float H,C Tint,float Align=0.f,float Space=1.7f,float Limit=4096.f)const
    {
        Print(Text,X,Y,H,Tint,Align,Space,EFamily::English,Limit);
    }
    void Led(const FString& Text,float X,float Y,float H,C Tint,float Align=0.f,float Space=0.f,float Limit=4096.f)const
    {
        Print(Text,X,Y,H,Tint,Align,Space,EFamily::Dot,Limit);
    }
    void Art(const FSlice& A,float DX=0.f,float DY=0.f,C Tint=C::White)const
    {
        auto& Dest=*static_cast<const T*>(this);
        Dest.BeginRun();
        Dest.Quad(A,A.X+DX,A.Y+DY,A.W,A.H,Tint);
    }
    void Center(const FSlice& A,float X,float Y,float W,float H,C Tint=C::White)const
    {
        auto& Dest=*static_cast<const T*>(this);
        Dest.BeginRun();
        Dest.Quad(A,X-W*.5f,Y-H*.5f,W,H,Tint);
    }
    void Circle(float X,float Y,float R,int Part,C Tint)const
    {
        const auto& A=Cue[Part?1:0];
        const float K=R/140.f;
        auto& Dest=*static_cast<const T*>(this);
        Dest.BeginRun();
        Dest.Quad(A,X+(A.X-192)*K,Y+(A.Y-192)*K,A.W*K,A.H*K,Tint);
    }
    void CirclePair(float X,float Y,float R,float Outer,C Tint)const
    {
        Circle(X,Y,R,0,Tint);
        Circle(X,Y,Outer,1,Tint);
    }
    void Health(float X,float Y,int32 Now,int32 Max,float Scale)const
    {
        auto& Dest=*static_cast<const T*>(this);
        Dest.BeginRun();
        const float HP=Max?10.f*FMath::Clamp(float(Now)/Max,0.f,1.f):0.f;
        for(int I=0;I<10;++I)
            Dest.Quad(Life,X+(26*I+2)*Scale,Y-10*Scale,20*Scale,20*Scale,
                I<HP?White(.97f):C::White.CopyWithNewOpacity(.19f));
    }
};

struct FPaint : TKitRun<FPaint>
{
    UBWKitAtlas* Bank;
    const FGeometry& Geo;
    FSlateWindowElementList& Out;
    int32& Layer;
    float Left,Top,Zoom;
    FPaint(const UObject& Owner,const FGeometry& G,FSlateWindowElementList& O,int32& L,float X=0,float Y=0,float S=1)
        :Bank(Owner.GetWorld()->GetSubsystem<UBWKitAtlas>()),Geo(G),Out(O),Layer(L),Left(X),Top(Y),Zoom(S){}
    void BeginRun()const{++Layer;}
    FPaintGeometry At(float X,float Y,float W,float H)const
    {
        return Geo.ToPaintGeometry(FVector2f(W*Zoom,H*Zoom),FSlateLayoutTransform(FVector2f((X-Left)*Zoom,(Y-Top)*Zoom)));
    }
    void Quad(const FSlice& A,float X,float Y,float W,float H,C Tint,float Angle=0.f,FVector2f Pivot=FVector2f::ZeroVector)const
    {
        if(!Bank||W<=0||H<=0||Tint.A<=0)return;
        auto* Map=Bank->Resolve(A.Sheet);
        if(!Map)return;
        FSlateBrush B;
        B.DrawAs=ESlateBrushDrawType::Image;
        B.ImageType=ESlateBrushImageType::FullColor;
        B.SetResourceObject(Map);
        B.SetImageSize(FVector2f(A.W,A.H));
        B.SetUVRegion(FBox2f(MinUV(A),MaxUV(A)));
        if(Angle==0.f)
            FSlateDrawElement::MakeBox(Out,Layer,At(X,Y,W,H),&B,ESlateDrawEffect::NoPixelSnapping,Tint);
        else
            FSlateDrawElement::MakeRotatedBox(Out,Layer,At(X,Y,W,H),&B,ESlateDrawEffect::NoPixelSnapping,
                Angle,TOptional<FVector2f>(Pivot*Zoom),FSlateDrawElement::RelativeToElement,Tint);
    }
    void Box(float X,float Y,float W,float H,float R,C Fill,C Border=C::Transparent,float Stroke=1.f)const
    {
        if(W<=0||H<=0||(Fill.A<=0&&Border.A<=0))return;
        const FSlateRoundedBoxBrush B(C::White,R*Zoom,Border,Border.A>0.f?Stroke*Zoom:0.f);
        FSlateDrawElement::MakeBox(Out,++Layer,At(X,Y,W,H),&B,ESlateDrawEffect::NoPixelSnapping,Fill);
    }
    void Line(float X,float Y,float W,float H,C Tint)const
    {
        if(W<=0||H<=0||Tint.A<=0.f)return;
        FSlateDrawElement::MakeBox(Out,Layer,At(X,Y,W,H),FCoreStyle::Get().GetBrush("WhiteBrush"),
            ESlateDrawEffect::NoPixelSnapping,Tint);
    }
    void Path(TArray<FVector2f> Points,C Tint,float Width=1.5f)const
    {
        if(Tint.A<=0.f||Points.Num()<2)return;
        for(FVector2f& P:Points)P=(P-FVector2f(Left,Top))*Zoom;
        FSlateDrawElement::MakeLines(Out,++Layer,Geo.ToPaintGeometry(),MoveTemp(Points),
            ESlateDrawEffect::NoPixelSnapping,Tint,true,Width*Zoom);
    }
    // These are the complete btn() states from UI.js. The outline extends
    // outside the control, and only its pressed artwork contracts to 97.2%.
    // The interaction rectangle is always taken from the idle control.
    void Button(const FButtonArt& Skin,float Emphasis,bool bDown,float OffsetY=0.f,float Alpha=1.f)const
    {
        const FSlice& State=bDown?Skin.Pressed:Emphasis>.12f?Skin.Focused:Skin.Idle;
        Art(State,0,OffsetY,C::White.CopyWithNewOpacity(Alpha));
    }
    void Hot(FRegion R,float K,float Radius=26.f,bool Down=false)const
    {
        if(K<.01f)return;
        // A contact lights two short edge marks. Never draw the hit region itself.
        const float H=FMath::Min(36.f,R.H*.43f)*K,Y=R.Y+.5f*(R.H-H);
        const C Ink=Down?White():Lilac(K);
        BeginRun();
        for(float X:{R.X+1,R.X+R.W-4}) Line(X,Y,3,H,Ink);
    }
    void Credit(const FString& Text,float X,float Y,float Size,C Tint,float Align,float MaxWidth,float ExtraSpace=0.f)const
    {
        Body(Text,X,Y-Size*.029f,Size,Tint,Align,MaxWidth,
            FMath::RoundToInt(ExtraSpace*1000.f/FMath::Max(1.f,Size)),true);
    }
    // Only for genuinely variable strings (WAV paths, error text, user data).
    // All authored labels already carry their exact SVG outlines in the slices.
    void Body(const FString& Text,float X,float Y,float Height,C Tint,float Align,float MaxWidth,int32 LetterSpacingPermille=25,bool bCredit=false)const
    {
        if(Text.IsEmpty()||Tint.A<=0||MaxWidth<=0.f)return;
        UFont* Font=JXGameFont::Load();
        if(!Font)return;
        // Credits take the CSS font-size in source pixels. Body heights refer
        // to the actual 0.702-em drawing. Slate uses 96 DPI in the game.
        const float SizePt=Height*(bCredit?.75f:1.064f)*Zoom;
        FSlateFontInfo F(Font,FMath::Max(9.f,SizePt),bCredit?TEXT("Credit"):Height>=38.f?TEXT("Light"):TEXT("Regular"));
        F.LetterSpacing=LetterSpacingPermille;
        auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
        const FVector2f Size=FVector2f(Measure->Measure(Text,F));
        const float Fit=FMath::Min(1.f,MaxWidth*Zoom/FMath::Max(Size.X,1.f));
        FVector2f Position((X-Left)*Zoom-Size.X*Fit*Align,(Y-Top)*Zoom-Size.Y*Fit*.5f);
        FSlateDrawElement::MakeText(Out,++Layer,Geo.ToPaintGeometry(Size,FSlateLayoutTransform(Fit,Position)),
            Text,F,ESlateDrawEffect::None,Tint);
    }
    void Record(int32 Idx,float Time,float X=1420,float Y=318,float Radius=177,float Phase=20.f)const
    {
        const FSlice& A=Disc[FMath::Clamp(Idx-2,0,3)];
        const float K=Radius/177.f;
        const FVector2f Pivot((1420-A.X)*K,(318-A.Y)*K);
        BeginRun();
        Quad(A,X-Pivot.X,Y-Pivot.Y,A.W*K,A.H*K,C::White,FMath::DegreesToRadians(Time*60.f+Phase-20.f),Pivot);
    }
    void Wave(float X,float Y,float W,float H,int32 Track,float Fraction,int Count,C Lit,
              TConstArrayView<float> Samples={})const
    {
        BeginRun();
        const auto& Strip=Waves[FMath::Clamp(Track,0,4)];
        const float Step=W/Count;
        for(int32 I=0;I<Count;++I)
        {
            float V=Samples.Num()?Samples[I*Samples.Num()/Count]:Strip[I*UE_ARRAY_COUNT(Strip)/Count]*.01f;
            const float Size=FMath::Max(2.f,V*H);
            const C Ink=I<Fraction*Count?Lit.CopyWithNewOpacity(.92f):White(.35f);
            Line(X+(I+.235f)*Step,Y-Size*.5f,Step*.53f,Size,Ink);
        }
    }
    void Volume(int32 Steps,bool Paused)const
    {
        const float Ratio=FMath::Clamp(Steps/10.f,0.f,1.f);
        const float X=Paused?1206.f:1217.f,Y=Paused?586.f:549.f,W=Paused?353.f:338.f;
        Art(Paused?PauseSpeaker[Steps>0]:Steps?Speaker:Muted);
        BeginRun();
        for(int32 I=0;I<=60;++I)
        {
            const float K=I/60.f,Z=I%5?7:14;
            Line(X+K*W-1.125f,Y-Z,2.25f,Z*2,K<=Ratio?Lilac(.96f):White(.39f));
        }
        Center(VolumeHandle,X+Ratio*W,Y,12,48);
        Eng(FString::Printf(TEXT("%d%%"),Steps*10),Paused?1707:1667,Y,Paused?19:17,White(),1.f,Paused?1.f:.6f);
    }
    void Arc(float X,float Y,float R,float Fraction,C Tint)const
    {
        TArray<FVector2f> P;
        Fraction=FMath::Clamp(Fraction,0.f,1.f);
        const int N=FMath::Max(1,FMath::CeilToInt(Fraction*110.f));
        P.Reserve(N+1);
        for(int I=0;I<=N;++I)
        {
            const float T=FMath::DegreesToRadians(-90.f+359.f*Fraction*I/N);
            P.Emplace(X+R*FMath::Cos(T),Y+R*FMath::Sin(T));
        }
        const FVector2f End=P.Last();
        if(Fraction>0)Path(MoveTemp(P),Tint,6.f);
        Box(End.X-12,End.Y-12,24,24,12,Tint);
    }
};

struct FHUDPaint : TKitRun<FHUDPaint>
{
    UBWKitAtlas* Bank;
    UCanvas& Target;
    float Zoom;
    FVector2D Origin;
    bool bWriteAlpha;
    FHUDPaint(const UObject& Owner,UCanvas& InCanvas,FVector2D View,bool Write=false)
        :Bank(Owner.GetWorld()->GetSubsystem<UBWKitAtlas>()),Target(InCanvas),
         Zoom(FMath::Min(View.X/1920.,View.Y/1080.)),
         Origin((View-FVector2D(1920,1080)*Zoom)*.5),bWriteAlpha(Write){}
    void BeginRun()const{}
    void Quad(const FSlice& A,float X,float Y,float W,float H,C Tint)const
    {
        if(!Bank||W<=0||H<=0||Tint.A<=0)return;
        auto* Map=Bank->Resolve(A.Sheet);
        if(!Map||!Map->GetResource())return;
        FCanvasTileItem Item(Origin+FVector2D(X,Y)*Zoom,Map->GetResource(),FVector2D(W,H)*Zoom,
            FVector2D(MinUV(A)),FVector2D(MaxUV(A)),Tint);
        Item.BlendMode=bWriteAlpha?SE_BLEND_AlphaBlend:SE_BLEND_Translucent;
        Target.DrawItem(Item);
    }
    void Rule(float X,float Y,float W,float H,C Tint)const
    {
        if(W<=0||H<=0||Tint.A<=0)return;
        FCanvasTileItem Item(Origin+FVector2D(X,Y)*Zoom,FVector2D(W,H)*Zoom,Tint);
        Item.BlendMode=bWriteAlpha?SE_BLEND_AlphaBlend:SE_BLEND_Translucent;
        Target.DrawItem(Item);
    }
    void Title(float Alpha=1.f)const
    {
        if(Alpha<=0)return;
        // Follow the existing title clock in both directions. The logo, type
        // and reticle are separate layers on the original stereo canvas.
        Art(Opening,0,0,White(FMath::Min(1.f,Alpha*2.7f)));
        const auto Sweep=[&](FSlice Part,float Delay,float DX,bool Reverse=false)
        {
            const float T=FMath::Clamp((Alpha-Delay)*2.9f,0.f,1.f);
            if(T<=0)return;
            const int Width=FMath::CeilToInt(Part.W*T);
            if(Reverse){Part.X+=Part.W-Width;Part.U+=Part.W-Width;}
            Part.W=Width;
            Art(Part,DX*(1.f-T)*(1.f-T));
        };
        Sweep(TitleMark,.036f,-24.f);
        Sweep(TitleName,.15f,-95.f);
        Sweep(TitleSound,.44f,50.f,true);
        const float Lock=FMath::Clamp((Alpha-.37f)*2.65f,0.f,1.f);
        if(Lock>0)Center(FocusTarget,1245.5f,487.5f,259+148*(1-Lock),165+94*(1-Lock),White(Lock));
        const auto Cross=[&](float X,float Y,float R,float A)
        {
            Rule(X-R,Y-.5f,R*2,1,White(Alpha*A));
            Rule(X-.5f,Y-R,1,R*2,White(Alpha*A));
        };
        Cross(1775,118,8,.8f);
        Cross(159,322,5,.65f);Cross(646,322,5,.65f);
        Cross(159,678,5,.65f);Cross(646,678,5,.65f);
    }
    void Swipe(float Alpha,float Progress,bool InFilm=false)const
    {
        const auto Shade=C::White.CopyWithNewOpacity(Alpha);
        if(InFilm)
        {
            // The three original swipe strokes get one small left sweep.
            // Draw the progress rail in place and darken only this legend.
            Center(PulseShadow,309,903,552,216,Shade);
            Center(PulseShadow,309,903,506,174,Shade);
            FSlice Arrow=Skip,Words=Skip,Rail=Skip;
            Arrow.W=55;Arrow.H=50;
            Words.X+=Arrow.W; Words.U+=Arrow.W;Words.W-=Arrow.W;Words.H=Arrow.H;
            Rail.Y+=Arrow.H;Rail.V+=Arrow.H;Rail.H-=Arrow.H;
            Art(Arrow,-31*FMath::SmoothStep(.08f,.78f,Progress),0,Shade);
            Art(Words,0,0,Shade);
            Art(Rail,0,0,Shade);
        }
        else Art(Skip,0,0,Shade);
        const float Span=FMath::Clamp(Progress,0.f,1.f)*311;
        Rule(157,931.85f,Span,2.3f,Lilac(Alpha));
        Rule(153+Span,929,7,8,Lilac(Alpha));
    }
    void Combo(int32 Count,float Opacity,float Flash)const
    {
        if(Count<=0||Opacity<=0)return;
        const FString T=FString::Printf(TEXT("×%d"),Count);
        Led(T,1489,371,70,Color(0x44DAFF,.52f*Opacity),.5f,1.4f,450);
        Led(T,1483,370,70,Color(0xFA6E93,.74f*Opacity),.5f,1.4f,450);
        Led(T,1486,370,70,White(Opacity),.5f,1.4f,450);
        if(Flash>0)Art(Perfect,0,0,C::White.CopyWithNewOpacity(Flash));
    }
};
} // namespace BWKit
