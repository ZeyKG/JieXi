#pragma once
#include "KitPaint.h"

// The untimed practice cards have their own physical finger targets. Use the
// same ink, measurements and glyphs without changing the 1440 x 880 hit plane.
namespace JXPoster
{
struct FPrint final : BWKit::FPaint
{
    using C=FLinearColor;
    using FPaint::FPaint;
    const C Ink=BWKit::White();
    const C Accent=BWKit::Lilac();
    const C Soft=BWKit::Gray();
    const C Muted=BWKit::White(.23f);
    void Panel(float X,float Y,float W,float H,float R,float Focus=0.f)const
    {
        Box(X,Y,W,H,R,BWKit::Color(0x10131D,.87f),BWKit::White(.27f+Focus*.24f),1.6f);
    }
    void Type(const FString& Text,float X,float Y,int Size,C Tint,float Align,float MaxWidth)const
    {
        Body(Text,X,Y,Size*.88f,Tint,Align,MaxWidth,Size>=46?70:32);
    }
    C Button(float X,float Y,float W,float H,bool Main,bool Focus,bool Down)const
    {
        const C Fill=Main?Accent:BWKit::White(.025f);
        Box(X,Y,W,H,34.f,Fill,Main?C::Transparent:BWKit::White(.38f),1.8f);
        Hot({X,Y,W,H},Focus?1.f:0.f,34,Down);
        const auto FG=Main?BWKit::Color(0x0A0810):Ink;
        const float Right=X+W-55,Mid=Y+H*.5f,Sign=Main?1.f:-1.f;
        Path({{Right-15*Sign,Mid},{Right+15*Sign,Mid}},FG,2.7f);
        Path({{Right+2*Sign,Mid-13},{Right+15*Sign,Mid},{Right+2*Sign,Mid+13}},FG,2.7f);
        return FG;
    }
};
}
