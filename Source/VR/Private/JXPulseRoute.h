#pragma once

#include "CoreMinimal.h"

class AActor;

// The mesh faces local +Y. These indices also address PulsePlaybackClips.
struct FJXPulseRoute
{
    enum EPose : int32 { Idle, Left, Right, Front, Back, HitFront, HitBack, HitLeft, HitRight, HitDown, DownIdle, PoseCount };
    static constexpr int32 NormalCount=6, HeavyCount=2;
    void Begin(const FTransform& Room, double StartTime, double LastPunch, TConstArrayView<double> LastWindows);
    FVector Start() const;
    void Fly(AActor& Boss, FVector Player, double Now, double Delta, double Focus);
    int32 Draw(bool bHeavy);
    static int32 HitSide(FVector Offset, FVector LeftAxis, FVector FrontAxis, FVector Travel, double SideMinimum);

    double SpeedScale=1., MotionTime=0., ReactionAt=-1., ReleasedAt=0.;
    int32 Locomotion=Idle, Reaction=INDEX_NONE, ReactionSerial=0;

private:
    FTransform Frame=FTransform::Identity;
    double Phase=0., StartAt=0., EndAt=0., LastSwitch=-1.;
    TArray<double> ReturnClock;
    static constexpr double ClockHz=60.;
    FRandomStream Random;
    TArray<int32> Deck[2];
    int32 Previous[2]={INDEX_NONE,INDEX_NONE};
    FVector Position(double Now) const;
};
