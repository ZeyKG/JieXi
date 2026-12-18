#include "JXWallAudio.h"

#include "HAL/FileManager.h"
#include "Misc/ScopeRWLock.h"
#include "Sound/SoundGenerator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(JXWallAudio)

struct FJXWallRenderFrames
{
    TAtomic<int32> Frames{0};
};

namespace
{
uint16 Read16(const uint8* Bytes)
{
    return uint16(Bytes[0]) | (uint16(Bytes[1]) << 8);
}

uint32 Read32(const uint8* Bytes)
{
    return uint32(Read16(Bytes)) | (uint32(Read16(Bytes + 2)) << 16);
}

bool Fail(FString& Error, const TCHAR* Why)
{
    Error = Why;
    return false;
}

class FWallSoundGenerator final : public ISoundGenerator
{
public:
    FWallSoundGenerator(FJXWallTrackRef InTrack, double Start, TSharedPtr<FJXWallRenderFrames, ESPMode::ThreadSafe> InCounter, int32 InFadeFrames)
        : Track(MoveTemp(InTrack)), Counter(MoveTemp(InCounter)), FadeFrames(InFadeFrames)
    {
        const int32 Frames = Track->PCM.Num() / Track->Channels;
        Index = FMath::Clamp(FMath::RoundToInt(Start * Track->Rate), 0, Frames) * Track->Channels;
    }

    int32 OnGenerateAudio(float* Buffer, int32 Requested) override
    {
        const int32 Count = FMath::Min(Requested, Track->PCM.Num() - Index);
        for (int32 I = 0; I < Count; ++I)
            Buffer[I] = Track->PCM[Index + I] / 32768.f;
        // A sample-locked envelope leaves the source, analysis and chart clock untouched.
        // Both channels share a frame index, even across mixer block boundaries.
        if (FadeFrames > 0 && Index/Track->Channels < FadeFrames)
        {
            for (int32 I = 0; I < Count; ++I)
            {
                const int32 Frame = (Index+I)/Track->Channels;
                if (Frame >= FadeFrames) break;
                Buffer[I] *= FMath::SmoothStep(0.f,float(FadeFrames),float(Frame));
            }
        }
        Index += Count;
        if (Counter && Count > 0) Counter->Frames.Store(Index / Track->Channels);
        return Count;
    }

    bool IsFinished() const override { return Index >= Track->PCM.Num(); }
    int32 GetNumChannels() const override { return Track->Channels; }

private:
    FJXWallTrackRef Track;
    TSharedPtr<FJXWallRenderFrames, ESPMode::ThreadSafe> Counter;
    int32 Index = 0, FadeFrames = 0;
};

void MeasureOnsets(FJXWallTrack& Track)
{
    double PreviousBody = 0.;
    double PreviousEdge = 0.;
    int16 PreviousSample[2] = {};
    const int32 Step = Track.Hop * Track.Channels;
    Track.Onsets.Reserve(FMath::DivideAndRoundUp(Track.PCM.Num(), Step));
    Track.Levels.Reserve(Track.Onsets.Max());
    for (int32 Start = 0; Start < Track.PCM.Num(); Start += Step)
    {
        const int32 Stop = FMath::Min(Start + Step, Track.PCM.Num());
        double Body = 0.;
        double Edge = 0.;
        for (int32 I = Start; I < Stop; ++I)
        {
            const int32 Channel = I % Track.Channels;
            const int32 Value = Track.PCM[I];
            Body += FMath::Abs(Value);
            Edge += FMath::Abs(Value - int32(PreviousSample[Channel]));
            PreviousSample[Channel] = Value;
        }
        const double Samples = Stop - Start;
        Track.Levels.Add(float(Body / (Samples * 32768.)));
        Body = FMath::Loge(1. + Body / (Samples * 150.));
        Edge = FMath::Loge(1. + Edge / (Samples * 50.));
        Track.Onsets.Add(float(FMath::Max(0., Body - PreviousBody) + .7 * FMath::Max(0., Edge - PreviousEdge)));
        PreviousBody = Body;
        PreviousEdge = Edge;
    }
}
}

void UJXWallWave::Init(FJXWallTrackRef InTrack, bool bTrackRenderFrames, float FadeSeconds)
{
    Track = MoveTemp(InTrack);
    bObserveRenderFrames = bTrackRenderFrames;
    FadeFrames = FMath::RoundToInt(Track->Rate*FadeSeconds);
    NumChannels = Track->Channels;
    SetSampleRate(Track->Rate);
    SetNumFrames(Track->PCM.Num() / NumChannels);
    Duration = float(Track->Seconds());
    bLooping = false;
}

ISoundGeneratorPtr UJXWallWave::CreateSoundGenerator(const FSoundGeneratorInitParams& Params)
{
    if (!Track.IsValid()) return nullptr;
    TSharedPtr<FJXWallRenderFrames, ESPMode::ThreadSafe> Counter;
    if (bObserveRenderFrames)
    {
        Counter = MakeShared<FJXWallRenderFrames, ESPMode::ThreadSafe>();
        FWriteScopeLock Lock(RenderLock);
        RenderFrames = Counter;
    }
    return MakeShared<FWallSoundGenerator, ESPMode::ThreadSafe>(Track.ToSharedRef(), Params.StartTime, MoveTemp(Counter), FadeFrames);
}

bool UJXWallWave::ConfirmMixerCursor(double Seconds, bool bLargeJump, double Now)
{
    if (!bObserveRenderFrames) return !bLargeJump;
    FReadScopeLock Lock(RenderLock);
    if (!RenderFrames) return !bLargeJump;
    const double Submitted = double(RenderFrames->Frames.Load()) / Track->Rate;
    // A mixer source can briefly report a previous wave's cursor before initialization. Authorize a
    // batched jump only against samples already returned by this specific generator.
    const double Queue = Submitted - Seconds;
    const bool bWithinSubmission = Seconds > 0. && Queue >= -.002 && Queue < .35;
    if (bLargeJump && !bWithinSubmission) return false;
    if (bWithinSubmission)
    {
        if (CalibratedVoice != RenderFrames) LastMixerCursor = -1.;
        if (Seconds > LastMixerCursor)
        {
            BufferedSeconds = CalibratedVoice == RenderFrames ? FMath::Lerp(BufferedSeconds,FMath::Max(0.,Queue),.25) : FMath::Max(0.,Queue);
            CalibratedVoice = RenderFrames;
            LastMixerReport = Now;
            LastMixerCursor = Seconds;
            bFollowingGenerator = false;
        }
        if (bLargeJump && !bReportedLargeJump)
        {
            bReportedLargeJump = true;
            UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL audioCatchup mixer=%.6f submitted=%.6f queued=%.6f"),Seconds,Submitted,Queue);
        }
    }
    return true;
}

bool UJXWallWave::RecoverRenderedCursor(double LastPCM, double Now, double& OutSeconds)
{
    if (!bObserveRenderFrames || !CalibratedVoice || (!bFollowingGenerator && Now-LastMixerReport < .25)) return false;
    FReadScopeLock Lock(RenderLock);
    if (CalibratedVoice != RenderFrames) return false;
    const double Submitted = double(RenderFrames->Frames.Load()) / Track->Rate;
    OutSeconds = Submitted - BufferedSeconds;
    if (OutSeconds <= LastPCM) return false;
    bFollowingGenerator = true;
    if (!bReportedFallback)
    {
        bReportedFallback = true;
        UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL audioRenderFrames mixer=%.6f submitted=%.6f measuredQueue=%.6f"),LastPCM,Submitted,BufferedSeconds);
    }
    return true;
}

bool JXWallAudio::Load(const FString& Path, FJXWallTrack& Out, FString& Error, bool bAnalyze)
{
    Error.Reset();
    TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path));
    if (!Reader) return Fail(Error, TEXT("Cannot open this local WAV file."));
    const int64 FileSize = Reader->TotalSize();
    if (FileSize < 44) return Fail(Error, TEXT("The WAV header is missing or incomplete."));
    if (FileSize > 256ll * 1024 * 1024) return Fail(Error, TEXT("Choose a WAV of at most 256 MiB."));
    TArray<uint8> Bytes;
    Bytes.SetNumUninitialized(int32(FileSize));
    Reader->Serialize(Bytes.GetData(), FileSize);
    if (Reader->IsError()) return Fail(Error, TEXT("The WAV file could not be read completely."));
    const uint8* B = Bytes.GetData();
    if (FMemory::Memcmp(B, "RIFF", 4) || FMemory::Memcmp(B + 8, "WAVE", 4))
        return Fail(Error, TEXT("Choose a little-endian RIFF/WAVE file."));
    const int64 End = int64(Read32(B + 4)) + 8;
    if (End > FileSize || End < 44) return Fail(Error, TEXT("Invalid RIFF size."));

    const uint8* Fmt = nullptr;
    const uint8* Data = nullptr;
    int64 DataSize = 0;
    int64 FmtSize = 0;
    for (int64 P = 12; P < End; )
    {
        if (End - P < 8) return Fail(Error, TEXT("Truncated WAV chunk header."));
        const int64 N = Read32(B + P + 4);
        const int64 Next = P + 8 + N + (N & 1);
        if (Next > End) return Fail(Error, TEXT("WAV chunk exceeds the declared file bounds."));
        if (!FMemory::Memcmp(B + P, "fmt ", 4))
        {
            if (Fmt) return Fail(Error, TEXT("Duplicate format chunk."));
            Fmt = B + P + 8;
            FmtSize = N;
        }
        else if (!FMemory::Memcmp(B + P, "data", 4))
        {
            if (Data) return Fail(Error, TEXT("Duplicate sample chunk."));
            Data = B + P + 8;
            DataSize = N;
        }
        P = Next;
    }
    if (!Fmt || FmtSize < 16 || !Data || !DataSize) return Fail(Error, TEXT("Missing WAV format or samples."));
    uint32 Encoding = Read16(Fmt);
    const int32 Channels = Read16(Fmt + 2);
    const int32 Rate = int32(Read32(Fmt + 4));
    const int32 Bits = Read16(Fmt + 14);
    if (Encoding == 0xfffe)
    {
        constexpr uint8 GuidTail[12] = {0, 0, 0x10, 0, 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71};
        if (FmtSize < 40 || Read16(Fmt + 16) < 22 || 18ll + Read16(Fmt + 16) > FmtSize
            || Read16(Fmt + 18) != Bits || FMemory::Memcmp(Fmt + 28, GuidTail, sizeof(GuidTail)))
            return Fail(Error, TEXT("Unsupported extensible WAV encoding."));
        Encoding = Read32(Fmt + 24);
    }
    const bool PCM = Encoding == 1 && (Bits == 16 || Bits == 24 || Bits == 32);
    const bool Float = Encoding == 3 && Bits == 32;
    if ((!PCM && !Float) || (Channels != 1 && Channels != 2) || Rate < 8000 || Rate > 192000)
        return Fail(Error, TEXT("Use mono/stereo PCM 16/24/32 or IEEE float32 at 8-192 kHz."));
    const int32 Width = Bits / 8;
    const int32 Block = Channels * Width;
    if (Read16(Fmt + 12) != Block || Read32(Fmt + 8) != uint32(Rate * Block) || DataSize % Block)
        return Fail(Error, TEXT("Invalid WAV sample alignment."));
    if (DataSize / Block < int64(Rate) * 4) return Fail(Error, TEXT("Choose a track of at least four seconds."));

    FJXWallTrack Temp;
    Temp.Rate = Rate;
    Temp.Channels = Channels;
    Temp.Hop = FMath::Max(1, Rate / 100);
    Temp.PCM.SetNumUninitialized(int32(DataSize / Width));
    for (int32 I = 0; I < Temp.PCM.Num(); ++I)
    {
        const uint8* P = Data + int64(I) * Width;
        if (Float)
        {
            float V;
            FMemory::Memcpy(&V, P, 4);
            if (!FMath::IsFinite(V)) return Fail(Error, TEXT("Invalid float audio sample."));
            Temp.PCM[I] = int16(FMath::Clamp(FMath::RoundToInt(FMath::Clamp(V, -1.f, 1.f) * 32768.f), -32768, 32767));
        }
        else
        {
            Temp.PCM[I] = int16(Read16(P + Width - 2));
        }
    }
    Bytes.Empty();
    if (bAnalyze) MeasureOnsets(Temp);
    Out = MoveTemp(Temp);
    return true;
}

namespace
{
double DetectPhase(const FJXWallTrack& Track, double Period, float& Confidence)
{
    constexpr int32 Bins = 96;
    double Histogram[Bins] = {};
    const double HopSeconds = double(Track.Hop) / Track.Rate;
    TArray<double> PeakTimes;
    for (int32 I = 0; I + 1 < Track.Onsets.Num(); ++I)
    {
        const double Strength = Track.Onsets[I];
        if (Strength < .025 || (I > 0 && Strength < Track.Onsets[I - 1]) || Strength <= Track.Onsets[I + 1]) continue;
        const double Time = I * HopSeconds;
        const int32 Bin = FMath::RoundToInt(FMath::Fmod(Time, Period) / Period * Bins) % Bins;
        Histogram[Bin] += FMath::Min(6., Strength * Strength);
        PeakTimes.Add(Time);
    }
    const int32 Radius = FMath::Clamp(FMath::RoundToInt(.026 / Period * Bins), 2, 10);
    double Smooth[Bins] = {};
    double Total = 0.;
    int32 Best = 0;
    for (int32 I = 0; I < Bins; ++I)
    {
        for (int32 K = -Radius; K <= Radius; ++K)
            Smooth[I] += Histogram[(I + K + Bins) % Bins] * (1. - FMath::Abs(K) / double(Radius + 1));
        Total += Smooth[I];
        if (Smooth[I] > Smooth[Best]) Best = I;
    }
    if (Total <= UE_SMALL_NUMBER)
    {
        Confidence = 0.f;
        return 0.;
    }
    double Alternative = 0.;
    for (int32 Delta = Bins / 6; Delta <= Bins - Bins / 6; ++Delta)
        Alternative = FMath::Max(Alternative, Smooth[(Best + Delta) % Bins]);
    const double Peak = Smooth[Best];
    const double Phase = Best * Period / Bins;
    const double PhaseTolerance = (Radius + 1) * Period / Bins;
    int32 SupportingBeats = 0;
    int32 PreviousBeat = MIN_int32;
    for (const double Time : PeakTimes)
    {
        const int32 Beat = FMath::RoundToInt((Time - Phase) / Period);
        if (Beat != PreviousBeat && FMath::Abs(Time - (Phase + Beat * Period)) <= PhaseTolerance)
        {
            ++SupportingBeats;
            PreviousBeat = Beat;
        }
    }
    Confidence = float(FMath::Clamp((1. - Total / (Bins * Peak)) * (1. - Alternative / Peak), 0., 1.));
    Confidence *= FMath::Clamp((SupportingBeats - 2) / 2.f, 0.f, 1.f);
    return Phase;
}
}

bool JXWallAudio::Chart(const FJXWallTrack& Track, double BPM, TOptional<double> OverrideOffset,
    TArray<FJXWallNote>& Out, double& OutOffset, float& Confidence, FString& Error,
    const FJXWallChartLimits& Limits)
{
    Error.Reset();
    Out.Reset();
    OutOffset = 0.;
    Confidence = 0.f;
    if (!FMath::IsFinite(BPM) || BPM < 30. || BPM > 300.) return Fail(Error, TEXT("BPM must be between 30 and 300."));
    const double End = Track.Seconds();
    if (End < 4. || Track.Hop <= 0 || Track.Onsets.IsEmpty() || Track.Levels.Num() != Track.Onsets.Num())
        return Fail(Error, TEXT("Analyze a valid WAV first."));
    if (OverrideOffset.IsSet() && (!FMath::IsFinite(*OverrideOffset) || *OverrideOffset < -4. || *OverrideOffset > End - 1.))
        return Fail(Error, TEXT("The first-beat position is outside the song."));
    if (!FMath::IsFinite(Limits.MinimumLead) || !FMath::IsFinite(Limits.MinimumCueGap)
        || !FMath::IsFinite(Limits.MinimumAttackGap) || !FMath::IsFinite(Limits.EndMargin))
        return Fail(Error, TEXT("The chart timing settings are invalid."));

    const double Period = 60. / BPM;
    const double HopSeconds = double(Track.Hop) / Track.Rate;
    const int32 FirstSound = Track.Levels.IndexOfByPredicate([](float Energy) { return Energy > .001f; });
    if (FirstSound == INDEX_NONE) return Fail(Error, TEXT("The WAV is silent or too quiet to chart."));
    const double FirstSecond = FirstSound * HopSeconds;
    const double Phase = DetectPhase(Track, Period, Confidence);
    double Offset = FirstSecond;
    // A phase with weak repeated evidence is only a starting point for manual alignment.
    if (Confidence >= .18f)
    {
        const int32 OpeningBeat = FMath::RoundToInt((FirstSecond - Phase) / Period);
        Offset = Phase + OpeningBeat * Period;
        if (Offset < 0.) Offset = Phase;
    }
    Offset = OverrideOffset.Get(Offset);
    OutOffset = Offset;

    const double FirstTarget = FMath::Max(1.4, Limits.MinimumLead);
    const double LastTarget = End - FMath::Max(.28, Limits.EndMargin);
    const double CueGap = FMath::Max(1.35, Limits.MinimumCueGap);
    const double AttackGap = FMath::Max(CueGap, Limits.MinimumAttackGap);
    if (FirstTarget > LastTarget) return Fail(Error, TEXT("The song ends before its first playable cue."));

    TArray<FJXWallNote> Notes;
    double PreviousAttack = -TNumericLimits<double>::Max();
    const int32 FirstBeat = FMath::Max(0, FMath::CeilToInt((FirstTarget - Offset) / Period));
    const int32 Search = FMath::Max(1, FMath::RoundToInt(FMath::Min(.038, Period * .08) / HopSeconds));
    for (int32 Beat = FirstBeat; Offset + Beat * Period <= LastTarget; )
    {
        const double First = Offset + Beat * Period;
        const int32 FirstIndex = FMath::Clamp(FMath::RoundToInt(First / HopSeconds), 0, Track.Levels.Num() - 1);
        const int32 GroupSize = Track.Levels[FirstIndex] > .12f ? 3 : 5;
        double Best = -1.;
        double Chosen = -1.;
        for (int32 Half = 0; Half < GroupSize * 2; ++Half)
        {
            const double Target = First + Half * Period * .5;
            if (Target > LastTarget || (!Notes.IsEmpty() && Target - Notes.Last().Time < CueGap)) continue;
            const int32 Block = FMath::RoundToInt(Target / HopSeconds);
            float Onset = 0.f;
            float Energy = 0.f;
            for (int32 I = FMath::Max(0, Block - Search); I <= FMath::Min(Block + Search, Track.Onsets.Num() - 1); ++I)
            {
                Onset = FMath::Max(Onset, Track.Onsets[I]);
                Energy = FMath::Max(Energy, Track.Levels[I]);
            }
            if (Energy < .001f) continue;
            const double Score = Onset + .20 * Energy + (Half % 2 == 0 ? .015 : 0.);
            if (Score > Best) { Best = Score; Chosen = Target; }
        }
        if (Chosen >= 0.)
        {
            const int32 Index = Notes.Num();
            const bool bAttack = (Index % 3 == 2 || (Index % 6 == 4 && Best > .35))
                && Chosen - PreviousAttack >= AttackGap;
            if (bAttack) PreviousAttack = Chosen;
            constexpr int32 Walls[] = {0, 1, 3, 0, 2, 1, 0, 3};
            Notes.Add({Chosen, bAttack, Walls[Index % UE_ARRAY_COUNT(Walls)]});
        }
        Beat += GroupSize;
    }
    if (Notes.IsEmpty()) return Fail(Error, TEXT("No audible chart targets after the lead-in. Adjust the first beat."));
    if (Notes.Num() == 1) return Fail(Error, TEXT("Too little audible material for both attack and defense."));
    if (Notes.Num() == 2) Notes.Last().bAttack = true;
    Out = MoveTemp(Notes);
    return true;
}

#include "JXPulseRhythm.inl"
