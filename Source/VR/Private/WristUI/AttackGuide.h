#pragma once
#include "CoreMinimal.h"

// Shared by the rule poster, untimed lesson and live cues. The original
// fist poster already contains the labels for wind and thunder.
struct FJXAttackGuide
{
    bool bFists;
    const TCHAR* Single;
    const TCHAR* Pair;
    const TCHAR* SingleHint;
    const TCHAR* PairHint;
    const TCHAR* BreakWall;
    const TCHAR* FollowUp;
    const TCHAR* Blocked;
    const TCHAR* Missed;
};
