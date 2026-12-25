#pragma once
#include "JXPanelTouch.h"
#include "JXWallChartLayout.h"

// The world transform is the exact centre and basis used by the render mesh.
// Its uniform scale is engine units per centimetre. X points away from the user.
struct FJXChartTouch
{
    static constexpr int32 Width=1664, Height=936;
    static constexpr double Cm=JXPanelTouch::PanelWidthCm;
    static constexpr int32 Overview=100, Seek=101, Timeline=102, Record=103, Earlier=104, Later=105, Listen=106;
    static FVector2D Extent(){return FVector2D(Width,Height);}
    static FBox2D Extra(const FJXWallChartLayout& L,int32 Button)
    {
        return Button==Listen?L.Box(838,368,114,36):
            L.Box(Button==Earlier?620:729,368,102,36);
    }
    static int32 Hit(FVector2D Pixel)
    {
        const FJXWallChartLayout L(Extent());
        using EButton=FJXWallChartLayout::EButton;
        for(int32 I=0;I<int32(EButton::Count);++I) if(L.Button(EButton(I)).IsInsideOrOn(Pixel))return I;
        for(int32 I=Earlier;I<=Listen;++I) if(Extra(L,I).IsInsideOrOn(Pixel))return I;
        if(L.Overview().IsInsideOrOn(Pixel))return Overview;
        if(L.Box(137,164,815,23).IsInsideOrOn(Pixel))return Seek;
        if(L.Timeline().IsInsideOrOn(Pixel))return Timeline;
        return L.RecordPad().IsInsideOrOn(Pixel)?Record:INDEX_NONE;
    }

    struct FFinger
    {
        JXPanelTouch::FTouch Latch;
        FVector2D Pixel=FVector2D(-1.,-1.);
        bool Inside=false,Contact=false;
    } Fingers[2];
    int32 Owner=INDEX_NONE, Hover=INDEX_NONE;
    bool ByPinch=false;
    FVector2D Point=FVector2D(-1.,-1.);
    enum class EEvent { None, Down, Move, Up };
    EEvent Step(int32 Side,const FTransform& Board,FVector Eye,FVector Tip,double Gap,bool Valid,float Dt)
    {
        auto& F=Fingers[Side];
        const FVector O=Board.GetLocation();
        const double Scale=Board.GetScale3D().X;
        const auto Aim=Valid?JXPanelTouch::ProjectPanel((Eye-O)/Scale,(Tip-O)/Scale,
            FVector::ZeroVector,-Board.GetUnitAxis(EAxis::X)):JXPanelTouch::FProjection{};
        const FVector Local=Board.InverseTransformVectorNoScale(Aim.Point);
        F.Pixel=Extent()*.5+FVector2D(Local.Y,-Local.Z)*(Width/Cm);
        const int32 Target=Aim.Valid?Hit(F.Pixel):INDEX_NONE;
        const bool Pinch=Valid && JXPanelTouch::Pinched(Gap,F.Latch.IsPinching());
        const auto Action=F.Latch.Update(Target,Aim.DepthCm,Pinch,Valid,Dt);
        F.Inside=Aim.Valid && FJXWallChartLayout(Extent()).Panel().IsInsideOrOn(F.Pixel);
        F.Contact=Action.Contact;
        if(Owner==Side)
        {
            if(!Aim.Valid || Dt>.12f || (ByPinch?!Pinch:Aim.DepthCm>4.5))
            {
                Owner=INDEX_NONE;
                return EEvent::Up;
            }
            if(F.Inside)Point=F.Pixel;
            return EEvent::Move;
        }
        if(Owner!=INDEX_NONE)return EEvent::None;
        if(F.Inside && (Hover==INDEX_NONE || Action.Pressed))Hover=Side;
        if(!Action.Pressed)return EEvent::None;
        Owner=Side;
        ByPinch=Pinch;
        Point=F.Pixel;
        return EEvent::Down;
    }
};
