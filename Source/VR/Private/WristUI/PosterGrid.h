#pragma once
#include "JXWristUI.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"

// Use the same ink weights on every transparent world surface. Colors are
// linear widget-render-target values, before the scene's exposure and tonemap.
namespace JXPoster
{
struct FPalette
{
    using C = FLinearColor;
    const C Ink=C::White;
    const C Blue=C(.26f,.73f,1.f);
    const C Soft=C(.85f,.93f,1.f);
    const C Hot=C(1.f,.49f,.19f);

    explicit FPalette(bool LightOnDark)
        : Blue(LightOnDark?C(.32f,.80f,1.f):C(.18f,.70f,1.f)),
          Hot(LightOnDark?C(1.f,.58f,.28f):C(1.f,.37f,.12f)) {}
};

// X is the chosen anchor on the text baseline box, Y is its vertical
// centre. Constrain the measured width before placing even long numbers.
struct FPrint : FPalette
{
    const AJXWristUI& UI;
    const FGeometry& Geo;
    FSlateWindowElementList& Out;
    int32& Layer;
    TSharedRef<FSlateFontMeasure> Measure;

    FPrint(const AJXWristUI& InUI,const FGeometry& InGeo,FSlateWindowElementList& Elements,
           int32& InLayer,bool LightOnDark)
        : FPalette(LightOnDark), UI(InUI), Geo(InGeo), Out(Elements), Layer(InLayer),
          Measure(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()) {}

    void Type(const FString& Text,double X,double Y,int32 Size,C Tint,double Align,double MaxW) const
    {
        if(Text.IsEmpty() || Tint.A<=0.f || MaxW<=0.)return;
        FSlateFontInfo Font=UI.LabelFont(Size);
        // Same-colour stroke weight keeps the thin display face legible
        // without a separate keyline, shadow, or dark edge in either eye.
        Font.OutlineSettings.OutlineSize=FMath::Clamp(Size/36,1,5);
        Font.OutlineSettings.OutlineColor=Tint.CopyWithNewOpacity(1.f);
        const FVector2D Bounds=Measure->Measure(Text,Font);
        const float Scale=FMath::Min(1.,MaxW/FMath::Max(1.,double(Bounds.X)));
        const FVector2f At(X-Bounds.X*Scale*Align,Y-Bounds.Y*.5*Scale);
        FSlateDrawElement::MakeText(Out,++Layer,Geo.ToPaintGeometry(FVector2f(Bounds),FSlateLayoutTransform(Scale,At)),
            Text,Font,ESlateDrawEffect::None,Tint);
    }
};
}

