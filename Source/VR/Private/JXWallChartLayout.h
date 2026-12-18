#pragma once

#include "CoreMinimal.h"

struct FJXWallChartLayout
{
    explicit FJXWallChartLayout(FVector2D View)
        : Scale(FMath::Clamp(FMath::Min(View.X/1120.,View.Y/630.),.05,2.2)),
          Origin((View-FVector2D(980.,522.)*Scale)*.5)
    {
    }

    FVector2D At(double X,double Y) const { return Origin+FVector2D(X,Y)*Scale; }
    FBox2D Box(double X,double Y,double W,double H) const { return {At(X,Y),At(X+W,Y+H)}; }
    FBox2D Panel() const { return Box(0,0,980,522); }
    FBox2D Overview() const { return Box(28,133,924,27); }
    FBox2D Timeline() const { return Box(137,187,815,173); }
    FBox2D RecordPad() const { return Box(28,407,434,47); }
    double LaneY(int32 Lane) const { return 215.+55.*Lane; }

    enum class EButton { Play, Save, Exit, Undo, Restore, Delete, ZoomIn, ZoomOut, Follow, AddBlock, AddAttack, AddHeavy, Count };
    FBox2D Button(EButton ButtonId) const
    {
        switch (ButtonId)
        {
        case EButton::Play: return Box(28,78,120,36);
        case EButton::Save: return Box(158,78,92,36);
        case EButton::Exit: return Box(836,30,116,34);
        case EButton::Undo: return Box(262,78,86,36);
        case EButton::Restore: return Box(360,78,124,36);
        case EButton::Delete: return Box(496,78,98,36);
        case EButton::ZoomIn: return Box(704,78,54,36);
        case EButton::ZoomOut: return Box(768,78,54,36);
        case EButton::Follow: return Box(834,78,118,36);
        case EButton::AddBlock: return Box(475,407,150,47);
        case EButton::AddAttack: return Box(637,407,150,47);
        case EButton::AddHeavy: return Box(799,407,153,47);
        default: return FBox2D(ForceInit);
        }
    }

    double Scale;
    FVector2D Origin;
};
