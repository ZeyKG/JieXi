#pragma once
#include "JXMusicAnalysis.h"
#include <sstream>
#include <locale>
#include <cmath>

namespace JXPulseScore
{
// JXP1 is an ordered transient map, not a finished chart. Both difficulties
// share the same frame origin, phrase boundary and calibrated timestamps.
inline bool Read(const char* Text, std::uint32_t PcmCrc, int Frames, JXMusicAnalysis::Result& Out)
{
    std::istringstream In(Text);
    In.imbue(std::locale::classic());
    std::string Tag;
    std::uint32_t Signature;
    int Length, Count;
    JXMusicAnalysis::Result Map;
    if (!(In >> Tag >> Signature >> Length >> Map.BPM >> Map.GuardAnchor >> Count) ||
        Tag!="JXP1" || Signature!=PcmCrc || Length!=Frames || Count<3 || Count>20000 ||
        !(Map.BPM>=45 && Map.BPM<=225 && Map.GuardAnchor>30 && Map.GuardAnchor<Frames/48000.-2)) return false;
    double Last=-1.;
    bool HasGuard=false;
    for (int I=0; I<Count; ++I)
    {
        JXMusicAnalysis::Event E;
        if (!(In >> E.Time >> E.IsBeat >> E.Strength >> E.Bass >> E.Percussion >> E.Bright >>
              E.Density >> E.Confidence >> E.Downbeat >> E.Vocal)) return false;
        if (!(E.Time>=0 && E.Time>Last && E.Time<Frames/48000.)) return false;
        for (float V : {E.Strength,E.Bass,E.Percussion,E.Bright,E.Density,E.Confidence,E.Downbeat,E.Vocal})
            if (!(V>=0 && V<=1)) return false;
        E.Period=60./Map.BPM;
        E.Pulse=E.IsBeat ? E.Confidence : 0.f;
        HasGuard |= E.IsBeat && E.Time==Map.GuardAnchor;
        (E.IsBeat ? Map.Beats : Map.Subdivisions).push_back(E);
        Last=E.Time;
    }
    if (!HasGuard || Map.Beats.size()<3 || In >> Tag) return false;
    Map.Confidence=1.f;
    Map.DrumSections=1;
    Out=std::move(Map);
    return true;
}
}
