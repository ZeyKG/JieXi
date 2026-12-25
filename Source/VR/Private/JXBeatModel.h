#pragma once
#include "JXMusicAnalysis.h"

namespace JXBeatModel
{
struct Paths
{
    const wchar_t* Runtime;
    const wchar_t* Frontend;
    const wchar_t* Network;
};
std::vector<JXMusicAnalysis::Prediction> Detect(const std::int16_t* PCM, std::size_t Frames,
    int Rate, int Channels, std::atomic<float>* Progress, const Paths& Files);
}
