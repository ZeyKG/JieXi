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
    // JXPulse 7 x 9 mask, with each dot fitted to the forearm surface.
    constexpr uint8 Rows[][9]={
        {0x3E,0x63,0x63,0x63,0x63,0x63,0x63,0x63,0x3E},
        {0x0C,0x1C,0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3F},
        {0x3E,0x63,0x03,0x03,0x0E,0x38,0x60,0x60,0x7F},
        {0x3E,0x63,0x03,0x03,0x1E,0x03,0x03,0x63,0x3E},
        {0x06,0x0E,0x1E,0x36,0x66,0x66,0x7F,0x06,0x06},
        {0x7F,0x60,0x60,0x7E,0x03,0x03,0x03,0x63,0x3E},
        {0x1E,0x30,0x60,0x60,0x7E,0x63,0x63,0x63,0x3E},
        {0x7F,0x03,0x03,0x06,0x0C,0x18,0x18,0x18,0x18},
        {0x3E,0x63,0x63,0x63,0x3E,0x63,0x63,0x63,0x3E},
        {0x3E,0x63,0x63,0x63,0x3F,0x03,0x03,0x06,0x3C},
        {0x0,0x08,0x08,0x08,0x7F,0x08,0x08,0x08,0x0}
    };
    for(int I=0;I<Value.Len();++I)
    {
        const int Digit=Value[I]=='+'?10:Value[I]-'0';
        if(Digit<0||Digit>10)continue;
        const double Step=Pitch/8.4;
        for(int Row=0;Row<9;++Row)
        for(int Col=0;Col<7;++Col)
        {
            if(!(Rows[Digit][Row]&(0x40>>Col)))continue;
            const double Along=Start+I*Pitch+(Col-3)*Step,Across=1.+(Row-4)*Step;
            auto Dot=[&](int K)
            {
                const double T=K*(UE_DOUBLE_PI/8.);
                return Point(Along+FMath::Cos(T)*Step*.455,Across+FMath::Sin(T)*Step*.455,Angle);
            };
            for(int K=0;K<3;++K)Art.Face(Dot(0),Dot(7-2*K),Dot(6-2*K),Dot(5-2*K),Color);
        }
    }
}
constexpr double RingD=5.45;
inline V Ring(double Along=0.,double Across=0.)
{
    return Point(RingD+Along,Across,UE_DOUBLE_PI);
}
}

