#pragma once

#include "CoreMinimal.h"
#include "Sound/SoundWaveProcedural.h"
#include "JXMusicAnalysis.h"
#include "JXWallAudio.generated.h"

struct FJXPulseRhythm : JXMusicAnalysis::Result
{
    uint32 Signature = 0;
};

struct FJXWallTrack
{
    TArray<int16> PCM;
    TArray<float> Onsets;
    TArray<float> Levels;
    FJXPulseRhythm Pulse;
    int32 Rate = 0;
    int32 Channels = 0;
    int32 Hop = 0;

    double Seconds() const { return Rate && Channels ? double(PCM.Num()) / (Rate * Channels) : 0.; }
};

using FJXWallTrackRef = TSharedRef<const FJXWallTrack, ESPMode::ThreadSafe>;
struct FJXWallRenderFrames;

struct FJXWallNote
{
    double Time;
    bool bAttack;
    int32 Wall;
    bool bDoublePunch = false;
    uint32 PulseVariation = 0;
    double PulseRelease = -1.;
    bool bPulseChair = false;
};

struct FJXWallChartLimits
{
    double MinimumLead = 1.4;
    double MinimumCueGap = 1.35;
    double MinimumAttackGap = 1.35;
    double EndMargin = .28;
    double OpeningCueGap = 2.95;
    bool bHard = false;
    double PulseTail = .72, HeavyGap = 1.64;
};

namespace JXWallAudio
{
    bool Load(const FString& Path, FJXWallTrack& Out, FString& Error, bool bAnalyze = true);
    void AnalyzePulse(FJXWallTrack& Track, std::atomic<float>* Progress = nullptr);
    bool PulseChart(const FJXWallTrack& Track, TOptional<double> OverrideOffset,
        TArray<FJXWallNote>& Out, TArray<double>& BeatTimes, double& OutOffset, FString& Error,
        const FJXWallChartLimits& Limits);
    bool Chart(const FJXWallTrack& Track, double BPM, TOptional<double> OverrideOffset,
        TArray<FJXWallNote>& Out, double& OutOffset, float& Confidence, FString& Error,
        const FJXWallChartLimits& Limits = {});
}

UCLASS(Transient)
class UJXWallWave : public USoundWaveProcedural
{
    GENERATED_BODY()
public:
    void Init(FJXWallTrackRef InTrack, bool bTrackRenderFrames = false, float FadeSeconds = 0.f);
    virtual ISoundGeneratorPtr CreateSoundGenerator(const FSoundGeneratorInitParams& Params) override;
    bool ConfirmMixerCursor(double Seconds, bool bLargeJump, double Now);
    bool RecoverRenderedCursor(double LastPCM, double Now, double& OutSeconds);
    bool IsFollowingRenderFrames() const { return bFollowingGenerator; }

private:
    TSharedPtr<const FJXWallTrack, ESPMode::ThreadSafe> Track;
    int32 FadeFrames = 0;
    bool bObserveRenderFrames = false;
    FRWLock RenderLock;
    TSharedPtr<FJXWallRenderFrames, ESPMode::ThreadSafe> RenderFrames;
    TSharedPtr<FJXWallRenderFrames, ESPMode::ThreadSafe> CalibratedVoice;
    double BufferedSeconds = 0., LastMixerReport = 0., LastMixerCursor = -1.;
    bool bFollowingGenerator = false, bReportedLargeJump = false, bReportedFallback = false;
};
