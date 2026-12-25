#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

// Pure DSP, independent of the editor, mixer and the chart/gameplay clock.
namespace JXMusicAnalysis
{
struct Prediction
{
    double Time;
    float Strength, Downbeat;
};

struct Event
{
    double Time = 0.;        // Seconds from PCM frame zero, including any intro silence.
    float Strength = 0.f;   // Local accent, [0,1].
    float Bass = 0.f;
    float Percussion = 0.f;
    float Bright = 0.f;
    float Density = 0.f;    // Local musical activity, [0,1].
    float Confidence = 0.f; // Pulse support and audibility, [0,1].
    double Period = 0.;     // Local quarter-note period in seconds.
    bool IsBeat = false;
    float Pulse = 0.f;    // Independent model support at this onset.
    float Downbeat = 0.f; // Bar-start evidence, never a hard four-beat assumption.
    float Vocal = 0.f;    // Syllable support from an isolated choir stem.
};

struct Result
{
    std::vector<Event> Onsets;
    std::vector<Event> Beats;
    std::vector<Event> Subdivisions; // Supported in-between accents, excludes primary beats.
    double BPM = 0.;
    float Confidence = 0.f;
    int DrumSections = 0;
    double GuardAnchor = -1.; // Optional authored re-entry from the source PCM.

    // Absolute level before onset normalization. Preserve quiet breakdowns even
    // when their note density and beat confidence match the louder sections.
    static constexpr double LevelStep = .125;
    std::vector<float> Levels;
};

// Only supported predictions may affect the PCM-derived pulse.
void Fuse(Result& Rhythm, const std::vector<Prediction>& Predictions);

// Interleaved signed PCM16. Frames is the frame count, not the sample count.
// Optional progress spans [0,1]. Store a negative value to cancel and discard the result.
Result Analyze(const std::int16_t* PCM, std::size_t Frames, int Rate, int Channels,
    std::atomic<float>* Progress = nullptr, float ProgressLimit=1.f);
}
