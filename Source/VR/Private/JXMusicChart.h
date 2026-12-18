#pragma once
#include "JXMusicAnalysis.h"

namespace JXMusicChart
{
enum class Action { Guard, Punch, Double, Chair, ChairDouble };
inline bool IsChair(Action Kind) { return Kind==Action::Chair || Kind==Action::ChairDouble; }
struct Cue
{
    double Time;
    Action Kind;
    std::uint32_t Variation;
    double Release = -1.;
};

struct Limits
{
    double Start = 18.10;
    double End = 0.;
    double Shift = 0.;
    double Gap = .49;
    double PunchTail = .72;
    double HeavyGap = 1.64;
    bool Hard = false;
};

void ScheduleReleases(const JXMusicAnalysis::Result& Music,const Limits& Window,std::vector<Cue>& Out);
std::vector<Cue> Arrange(const JXMusicAnalysis::Result& Music, const Limits& Window, std::uint32_t Signature);
}
