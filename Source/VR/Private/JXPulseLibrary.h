#pragma once
#include "CoreMinimal.h"
#include "Misc/Paths.h"

namespace JXPulseLibrary
{
struct FSong
{
    const TCHAR* Title;
    const TCHAR* Artist;
    const TCHAR* Duration;
    const TCHAR* Tempo;
};

inline constexpr FSong Songs[]={
    {TEXT("Rapture"),TEXT("STRLGHT"),TEXT("04:06"),TEXT("126")},
    {TEXT("Siren"),TEXT("STRLGHT"),TEXT("02:34"),TEXT("150")},
    {TEXT("HARDMAXX"),TEXT("Raccy"),TEXT("02:14"),TEXT("104.5")}
};

inline FString Wave(int32 Index)
{
    return FPaths::ProjectDir()/TEXT("External/PulseLibrary")/(FString(Songs[Index].Title)+TEXT(".wav"));
}
}
