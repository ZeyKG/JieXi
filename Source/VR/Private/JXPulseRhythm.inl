#include "JXMusicChart.h"
#include "Misc/Crc.h"
#if WITH_JX_BEAT_MODEL
#include "JXBeatModel.h"
#include <algorithm>
#include "Misc/Paths.h"
#endif

void JXWallAudio::AnalyzePulse(FJXWallTrack& Track, std::atomic<float>* Progress)
{
    Track.Pulse = {};
    if (Track.Channels <= 0 || Track.Rate <= 0 || Track.PCM.IsEmpty()) return;
    Track.Pulse.Signature = FCrc::MemCrc32(Track.PCM.GetData(), Track.PCM.Num()*int32(sizeof(int16)));
    const int32 Frames=Track.PCM.Num()/Track.Channels;
    auto& Analysis=static_cast<JXMusicAnalysis::Result&>(Track.Pulse);
    Analysis=JXMusicAnalysis::Analyze(Track.PCM.GetData(),Frames,Track.Rate,Track.Channels,
        Progress,WITH_JX_BEAT_MODEL ? .14f : 1.f);
#if WITH_JX_BEAT_MODEL
    if (Analysis.Onsets.size()>=4 && (!Progress || Progress->load()>=0.f))
    {
        const FString Dll=FPaths::ConvertRelativePathToFull(FPaths::EnginePluginsDir()/
            TEXT("NNE/NNERuntimeORT/Binaries/ThirdParty/Onnxruntime/Win64/onnxruntime.dll"));
        const FString Folder=FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()/TEXT("External/JXBeatThis"));
        const FString Mel=Folder/TEXT("logmel.onnx"), Weights=Folder/TEXT("beat_this_small0.onnx");
        const auto Pulses=JXBeatModel::Detect(Track.PCM.GetData(),Frames,Track.Rate,Track.Channels,
            Progress,{*Dll,*Mel,*Weights});
        if (Progress && Progress->load()<0.f) { Track.Pulse={}; return; }
        JXMusicAnalysis::Fuse(Analysis,Pulses);
        const int32 Matched=int32(std::count_if(Analysis.Beats.begin(),Analysis.Beats.end(),
            [](const auto& B){return B.Pulse>0.f;}));
        UE_LOG(LogTemp,Display,TEXT("JX_PULSE beat model peaks=%d confirmed=%d total=%d"),
            int32(Pulses.size()),Matched,int32(Analysis.Beats.size()));
    }
    if (Progress)
    {
        float Prior=Progress->load();
        while (Prior>=0.f && !Progress->compare_exchange_weak(Prior,1.f)) {}
    }
#endif
}

bool JXWallAudio::PulseChart(const FJXWallTrack& Track, TOptional<double> OverrideOffset,
    TArray<FJXWallNote>& Out,TArray<double>& BeatTimes,double& OutOffset,FString& Error,
    const FJXWallChartLimits& Limits)
{
    Out.Reset();
    BeatTimes.Reset();
    Error.Reset();
    OutOffset = 0.;
    const auto& Music = Track.Pulse;
    const auto& Clock = Music.Beats.empty() ? Music.Onsets : Music.Beats;
    if (Clock.empty())
    {
        Error=TEXT("没有识别到清晰的节拍或起音，请选择节奏更明显的 WAV。");
        return false;
    }
    OutOffset = OverrideOffset.Get(Clock.front().Time);
    JXMusicChart::Limits Window;
    Window.Start = Limits.MinimumLead;
    Window.End = Track.Seconds()-Limits.EndMargin;
    Window.Shift = OutOffset-Clock.front().Time;
    Window.Hard = Limits.bHard;
    Window.Gap = Limits.MinimumCueGap;
    Window.PunchTail = Limits.PulseTail;
    Window.HeavyGap = Limits.HeavyGap;
    for (const auto& E : Clock)
        if (E.Time+Window.Shift >= 0. && E.Time+Window.Shift < Track.Seconds())
            BeatTimes.Add(E.Time+Window.Shift);
    for (const auto& Cue : JXMusicChart::Arrange(Music,Window,Music.Signature))
    {
        const bool bAttack = Cue.Kind!=JXMusicChart::Action::Guard;
        const bool bDouble = Cue.Kind==JXMusicChart::Action::Double || Cue.Kind==JXMusicChart::Action::ChairDouble;
        Out.Add({Cue.Time,bAttack,0,bDouble,Cue.Variation,Cue.Release,JXMusicChart::IsChair(Cue.Kind)});
    }
    if (Out.IsEmpty())
    {
        Error=TEXT("破墙准备后没有足够的节拍完成椅群、出场和终结，请换一首更长、节奏更明显的歌曲。");
        return false;
    }
    return true;
}
