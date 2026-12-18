#pragma once
#include "Ink.h"

namespace JXArmSurface
{
using namespace WristArt;
// Distances from the wrist are centimetres along the fully lowerarm-weighted
// section of SK_JXArm. Angle zero is dorsal, pi is palmar.
inline V Point(double D,double Across,double Angle,double Lift=.066)
{
    static constexpr uint16 Radius[13][32]={
#include "ArmProfile.inl"
    };
    D=FMath::Clamp(D,2.,14.);
    const int I=FMath::Min(int(D)-2,11);
    const double Theta=Angle+Across/2.35;
    const double T=Theta*16./UE_DOUBLE_PI;
    const int K=FMath::FloorToInt(T);
    auto Row=[&](int N)
    {
        return FMath::Lerp(double(Radius[N][K&31]),double(Radius[N][(K+1)&31]),T-K);
    };
    const double R=.001*FMath::Lerp(Row(I),Row(I+1),D-I-2.)+Lift;
    return V(R*sin(Theta),-D,R*cos(Theta));
}

inline void Digits(Ink& Art,const FString& Value,double Start,double Angle,double Pitch,C Color)
{
    // Segment endpoints in local surface coordinates, positive across is down.
    constexpr uint8 Masks[]={63,6,91,79,102,109,125,7,127,111};
    for(int I=0;I<Value.Len();++I)
    {
        const double D=Start+I*Pitch;
        auto Line=[&](double X,double Y,double W,double H)
        {
            auto P=[&](double A,double B){return Point(D+A*Pitch,.99+B*Pitch,Angle);};
            Art.Face(P(X-W,Y-H),P(X-W,Y+H),P(X+W,Y+H),P(X+W,Y-H),Color);
        };
        if(Value[I]=='+'){Line(0,0,.34,.09);Line(0,0,.09,.39);continue;}
        if(Value[I]<'0'||Value[I]>'9')continue;
        const uint8 M=Masks[Value[I]-'0'];
        if(M&1) Line(0,-.56,.34,.073);
        if(M&2) Line(.30,-.28,.075,.252);
        if(M&4) Line(.30,.28,.075,.252);
        if(M&8) Line(0,.56,.34,.073);
        if(M&16)Line(-.30,.28,.075,.252);
        if(M&32)Line(-.30,-.28,.075,.252);
        if(M&64)Line(0,0,.34,.073);
    }
}
constexpr double RingD=5.45;
inline V Ring(double Along=0.,double Across=0.)
{
    return Point(RingD+Along,Across,UE_DOUBLE_PI);
}
}

