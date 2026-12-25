#include "JXRhythmAudio.h"

#include "Math/RandomStream.h"
#include "Sound/SoundGenerator.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Audio.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(JXRhythmAudio)

namespace
{
    constexpr int32 PCMSampleRate = 24000;
    constexpr double SecondsPerBeat = 60.0 / JXRhythmAudio::BeatsPerMinute;
    using FAudioSamples = TSharedRef<const TArray<float>, ESPMode::ThreadSafe>;

    class FJXRhythmSoundGenerator final : public ISoundGenerator
    {
    public:
        FJXRhythmSoundGenerator(FAudioSamples InSamples, bool bInLoop, float StartSeconds)
            : Samples(MoveTemp(InSamples)), bLoop(bInLoop)
        {
            const int32 StartFrame = FMath::Max(0, FMath::RoundToInt(StartSeconds * PCMSampleRate));
            Position = bLoop ? StartFrame % Samples->Num() : FMath::Min(StartFrame, Samples->Num());
        }

        virtual int32 OnGenerateAudio(float* OutAudio, int32 NumSamples) override
        {
            int32 Written = 0;
            while (Written < NumSamples && !IsFinished())
            {
                const int32 Count = FMath::Min(NumSamples - Written, Samples->Num() - Position);
                FMemory::Memcpy(OutAudio + Written, Samples->GetData() + Position, Count * sizeof(float));
                Written += Count;
                Position += Count;
                if (bLoop && Position == Samples->Num())
                {
                    Position = 0;
                }
            }
            return Written;
        }

        virtual bool IsFinished() const override { return Position == Samples->Num(); }
        virtual int32 GetNumChannels() const override { return 1; }

    private:
        FAudioSamples Samples;
        bool bLoop;
        int32 Position = 0;
    };

    float Sine(float Phase)
    {
        return FMath::Sin(2.0f * PI * Phase);
    }

    float Envelope(float Time, float Length, float Attack = 0.004f, float Release = 0.018f)
    {
        return FMath::Min3(1.0f, Time / Attack, (Length - Time) / Release);
    }

    float NoteFrequency(int32 MidiNote)
    {
        return 440.0f * FMath::Pow(2.0f, (MidiNote - 69) / 12.0f);
    }

    template<typename VoiceType>
    void MixVoice(TArray<float>& Samples, double StartBeat, float Length, VoiceType Voice,
        double BeatSeconds = SecondsPerBeat)
    {
        const int32 Start = FMath::RoundToInt(StartBeat * BeatSeconds * PCMSampleRate);
        const int32 Count = FMath::Min(FMath::RoundToInt(Length * PCMSampleRate), Samples.Num() - Start);
        for (int32 Index = 0; Index < Count; ++Index)
        {
            const float Time = static_cast<float>(Index) / PCMSampleRate;
            Samples[Start + Index] += Voice(Time) * Envelope(Time, Length);
        }
    }

    void MixTone(TArray<float>& Samples, double StartBeat, int32 Note, float Length, float Volume,
        double BeatSeconds = SecondsPerBeat)
    {
        const float Frequency = NoteFrequency(Note);
        MixVoice(Samples, StartBeat, Length, [Frequency, Volume](float Time)
        {
            const float Phase = Frequency * Time;
            const float Overtones = 0.24f * Sine(2.0f * Phase) + 0.12f * Sine(3.0f * Phase);
            return Volume * FMath::Exp(-3.8f * Time) * (Sine(Phase) + Overtones);
        }, BeatSeconds);
    }

    bool IsArrivalBeat(const FJXRhythmChart& Chart, float Beat)
    {
        for (const FJXRhythmPhrase& Phrase : Chart.Phrases)
        {
            if (Beat == Phrase.First.ArrivalBeat || Beat == Phrase.Second.ArrivalBeat) return true;
        }
        return false;
    }

    /** A musical cue embedded in the backing keeps the call tied to the chart. */
    void MixChartVoices(TArray<float>& Samples, const FJXRhythmChart& Chart, int32 Tonic, float Modulation,
        float CueLength, double BeatSeconds)
    {
        for (int32 Index = 0; Index < Chart.Phrases.Num(); ++Index)
        {
            const FJXRhythmPhrase& Phrase = Chart.Phrases[Index];
            const auto Cue = [&](double CueBeat, int32 Note, float Gain)
            {
                const float Frequency = NoteFrequency(Note);
                MixVoice(Samples, CueBeat, CueLength, [Frequency, Modulation, Gain](float Time)
                {
                    const float Phase = Frequency * Time;
                    const float Color = Modulation * Sine(2.0f * Phase) * FMath::Exp(-7.0f * Time);
                    return Gain * Sine(Phase + Color) * FMath::Min(1.f, Time / .045f) * FMath::Exp(-5.f * Time);
                }, BeatSeconds);
            };
            constexpr int32 GateIntervals[] = {-3, 0, 2};
            const int32 FirstNote = Tonic + GateIntervals[static_cast<int32>(Phrase.First.Side)];
            const int32 SecondNote = Tonic + 7 + GateIntervals[static_cast<int32>(Phrase.Second.Side)];
            Cue(Phrase.First.CueBeat, FirstNote, .10f);
            Cue(Phrase.Second.CueBeat, SecondNote, .12f);

            const bool bLastPhrase = Index == Chart.Phrases.Num() - 1;
            const float Cadence = static_cast<float>(Phrase.Second.ArrivalBeat + .45);
            const float CadenceLength = bLastPhrase ? .65f : .42f;
            for (const int32 Interval : {0, bLastPhrase ? 4 : 3, 7})
            {
                const float Frequency = NoteFrequency(Tonic + Interval);
                MixVoice(Samples, Cadence, CadenceLength, [Frequency](float Time)
                {
                    return .038f * Sine(Frequency * Time) * FMath::Min(1.f, Time / .12f) * FMath::Exp(-2.4f * Time);
                }, BeatSeconds);
            }
        }
    }

    /** This is a backing-track instrument, independent of the directional cue and the shared return sound. */
    void MixTargetPercussion(TArray<float>& Samples, const FJXRhythmChart& Chart, EJXRhythmWorld World)
    {
        const float DrumPitch[] = {171.f, 118.f, 246.f};
        const float Pitch = DrumPitch[static_cast<int32>(World)];
        const double BeatSeconds = 60.0 / Chart.BeatsPerMinute;
        for (const FJXRhythmPhrase& Phrase : Chart.Phrases)
        {
            const auto Accent = [&](const FJXRhythmTurn& Turn, bool bCore)
            {
                const float Gain = bCore ? .40f : .23f;
                const float Length = bCore ? .26f : .17f;
                MixVoice(Samples, Turn.ArrivalBeat, Length, [=](float Time)
                {
                    const float Sweep = Pitch * Time + .70f * (1.f - FMath::Exp(-42.f * Time));
                    const float Attack = .24f * Sine(3.07f * Sweep) * FMath::Exp(-39.f * Time);
                    const float Body = Sine(Sweep) * FMath::Exp(-12.f * Time);
                    return Gain * (Body + Attack);
                }, BeatSeconds);
            };
            Accent(Phrase.First, false);
            Accent(Phrase.Second, true);
        }
    }

    void MixFinalCadence(TArray<float>& Samples, const FJXRhythmChart& Chart, int32 Tonic)
    {
        const double BeatSeconds = 60.0 / Chart.BeatsPerMinute;
        const double LastBeat = Chart.Phrases.Last().Second.ArrivalBeat;
        const float Length = static_cast<float>((Chart.EndBeat - LastBeat - .82) * BeatSeconds);
        for (const int32 Interval : {0, 4, 7, 12})
        {
            const float Frequency = NoteFrequency(Tonic + Interval);
            MixVoice(Samples, LastBeat + .82, Length, [Frequency, Length](float Time)
            {
                const float Contour = FMath::Min(1.f, Time / .13f) * FMath::Square(1.f - Time / Length);
                return .055f * Contour * (Sine(Frequency * Time) + .20f * Sine(2.f * Frequency * Time));
            }, BeatSeconds);
        }
    }

    void KeepMusicHeadroom(TArray<float>& Samples)
    {
        float Peak = .68f;
        for (const float Sample : Samples) Peak = FMath::Max(Peak, FMath::Abs(Sample));
        const float Gain = .68f / Peak;
        for (float& Sample : Samples) Sample *= Gain;
    }

    FAudioSamples RenderCityTrack()
    {
        const FJXRhythmChart Chart = FJXRhythmChart::ForWorld(EJXRhythmWorld::City);
        const int32 BarRoots[] = {29, 29, 37, 36, 29, 32, 34, 36, 29, 29, 24, 29, 37, 36, 34, 36, 29, 32, 36, 37, 29};
        const int32 TrackBeats = static_cast<int32>(Chart.EndBeat);
        TSharedRef<TArray<float>, ESPMode::ThreadSafe> Samples = MakeShared<TArray<float>, ESPMode::ThreadSafe>();
        Samples->SetNumZeroed(FMath::RoundToInt(Chart.TimeAtBeat(Chart.EndBeat) * PCMSampleRate));
        FRandomStream Noise(3827);

        for (int32 Beat = 0; Beat < TrackBeats; ++Beat)
        {
            const bool bInterlude = Beat >= 32 && Beat < 40;
            const bool bOutro = Beat >= 80;
            const bool bArrival = IsArrivalBeat(Chart, static_cast<float>(Beat));
            const float KickGain = bArrival ? .08f : bInterlude ? .12f : bOutro ? .09f : .25f;
            MixVoice(*Samples, static_cast<float>(Beat), 0.19f, [KickGain](float Time)
            {
                const float Phase = 49.0f * Time + 1.8f * (1.0f - FMath::Exp(-55.0f * Time));
                return KickGain * FMath::Exp(-17.0f * Time) * Sine(Phase);
            });

            if (Beat % 2 == 1 && !bInterlude && !bOutro)
            {
                MixVoice(*Samples, static_cast<float>(Beat), 0.13f, [&Noise](float Time)
                {
                    const float Grit = Noise.FRandRange(-1.0f, 1.0f) * 0.13f;
                    return (Grit + 0.07f * Sine(164.0f * Time)) * FMath::Exp(-26.0f * Time);
                });
            }

            if (bInterlude || bOutro) continue;
            MixVoice(*Samples, Beat + 0.5f, 0.066f, [&Noise](float Time)
            {
                const float Metal = Sine(3611.0f * Time) * Sine(2761.0f * Time);
                return (0.045f * Metal + Noise.FRandRange(-0.05f, 0.05f)) * FMath::Exp(-55.0f * Time);
            });
        }

        for (int32 Bar = 0; Bar < UE_ARRAY_COUNT(BarRoots); ++Bar)
        {
            const float Beat = static_cast<float>(Bar * 4);
            const int32 Root = BarRoots[Bar];
            if (Bar == 8 || Bar == 9 || Bar == 20)
            {
                MixTone(*Samples, Beat, Root, .62f, .14f);
                MixTone(*Samples, Beat + 1.75f, Root + 19, .71f, .08f);
                MixTone(*Samples, Beat + 3.f, Root + 12, .34f, .075f);
                continue;
            }
            MixTone(*Samples, Beat, Root, 0.30f, 0.16f);
            MixTone(*Samples, Beat + 0.75f, Root + 12, 0.12f, 0.12f);
            MixTone(*Samples, Beat + 1.50f, Root, 0.21f, 0.16f);
            MixTone(*Samples, Beat + 2.25f, Root + 7, 0.18f, 0.12f);
            MixTone(*Samples, Beat + 3.00f, Root, 0.20f, 0.16f);
            MixTone(*Samples, Beat + 3.75f, Root + 12, 0.12f, 0.10f);

            const int32 Lead = Bar < 8 ? (Bar % 2 == 0 ? 65 : 68) : Root + 36;
            MixTone(*Samples, Beat + 0.50f, Lead, 0.23f, 0.088f);
            MixTone(*Samples, Beat + 1.25f, Lead + 7, 0.16f, 0.083f);
            MixTone(*Samples, Beat + 2.00f, Lead + 10, 0.38f, 0.078f);
            MixTone(*Samples, Beat + 3.25f, Lead + 5, 0.23f, 0.077f);
            if (Bar >= 8)
                MixTone(*Samples, Beat + 2.75f, Lead + 12, .17f, .045f);
        }

        MixChartVoices(*Samples, Chart, 53, .34f, .28f, SecondsPerBeat);
        MixTargetPercussion(*Samples, Chart, EJXRhythmWorld::City);
        MixFinalCadence(*Samples, Chart, 53);
        KeepMusicHeadroom(*Samples);
        return Samples;
    }

    FAudioSamples RenderGroveTrack()
    {
        constexpr double BeatSeconds = 60.0 / JXRhythmAudio::GroveBeatsPerMinute;
        const FJXRhythmChart Chart = FJXRhythmChart::ForWorld(EJXRhythmWorld::Grove);
        const int32 BarRoots[] = {38, 34, 41, 36, 38, 34, 36, 41, 43, 38, 31, 38, 34, 36, 41, 43, 38, 33, 36, 38};
        TSharedRef<TArray<float>, ESPMode::ThreadSafe> Samples = MakeShared<TArray<float>, ESPMode::ThreadSafe>();
        Samples->SetNumZeroed(FMath::RoundToInt(Chart.TimeAtBeat(Chart.EndBeat) * PCMSampleRate));
        FRandomStream Noise(1418);

        for (int32 Bar = 0; Bar < UE_ARRAY_COUNT(BarRoots); ++Bar)
        {
            const float Beat = static_cast<float>(Bar * 4);
            const int32 Root = BarRoots[Bar];
            const auto Kick = [](float Time)
            {
                const float Phase = 44.0f * Time + 0.85f * (1.0f - FMath::Exp(-37.0f * Time));
                return 0.25f * Sine(Phase) * FMath::Exp(-11.0f * Time);
            };
            if (Bar == 8 || Bar == 9 || Bar == 19)
            {
                MixTone(*Samples, Beat, Root, .74f, .13f, BeatSeconds);
                MixTone(*Samples, Beat + .75f, Root + 31, 1.25f, .09f, BeatSeconds);
                MixTone(*Samples, Beat + 2.f, Root + 27, .92f, .06f, BeatSeconds);
                continue;
            }
            const float DownbeatGain = IsArrivalBeat(Chart, Beat) ? .4f : 1.f;
            MixVoice(*Samples, Beat, 0.23f, [Kick, DownbeatGain](float Time)
            {
                return Kick(Time) * DownbeatGain;
            }, BeatSeconds);
            MixVoice(*Samples, Beat + 2.75f, 0.20f, Kick, BeatSeconds);

            MixVoice(*Samples, Beat + 2.00f, 0.22f, [&Noise](float Time)
            {
                const float Body = 0.10f * Sine(181.0f * Time) * FMath::Exp(-16.0f * Time);
                return Body + Noise.FRandRange(-0.14f, 0.14f) * FMath::Exp(-23.0f * Time);
            }, BeatSeconds);
            MixVoice(*Samples, Beat + 3.50f, 0.09f, [](float Time)
            {
                return 0.10f * Sine(483.0f * Time) * Sine(233.0f * Time) * FMath::Exp(-42.0f * Time);
            }, BeatSeconds);

            MixTone(*Samples, Beat, Root, 0.42f, 0.14f, BeatSeconds);
            MixTone(*Samples, Beat + 1.50f, Root + 12, 0.23f, 0.11f, BeatSeconds);
            MixTone(*Samples, Beat + 2.75f, Root + 7, 0.30f, 0.12f, BeatSeconds);
            MixTone(*Samples, Beat + 0.75f, Root + 31, 0.50f, 0.088f, BeatSeconds);
            MixTone(*Samples, Beat + 1.50f, Root + 36, 0.69f, 0.073f, BeatSeconds);
            MixTone(*Samples, Beat + 2.50f, Root + 27, 0.58f, 0.061f, BeatSeconds);
            if (Bar >= 5)
            {
                const float Frequency = NoteFrequency(Root + 19);
                MixVoice(*Samples, Beat + .2f, 1.22f, [Frequency](float Time)
                {
                    const float Pulse = .72f + .28f * Sine(2.7f * Time);
                    return .062f * Pulse * Sine(Frequency * Time) * FMath::Min(1.f, Time / .32f);
                }, BeatSeconds);
            }
        }
        MixChartVoices(*Samples, Chart, 62, .14f, .55f, BeatSeconds);
        MixTargetPercussion(*Samples, Chart, EJXRhythmWorld::Grove);
        MixFinalCadence(*Samples, Chart, 62);
        KeepMusicHeadroom(*Samples);
        return Samples;
    }

    FAudioSamples RenderAstralTrack()
    {
        constexpr double BeatSeconds = 60.0 / JXRhythmAudio::AstralBeatsPerMinute;
        const FJXRhythmChart Chart = FJXRhythmChart::ForWorld(EJXRhythmWorld::Astral);
        const int32 BarRoots[] = {40, 43, 38, 45, 40, 43, 36, 38, 40, 35, 40, 47, 43, 41, 38, 45, 40, 47, 43, 38, 43, 47, 40};
        TSharedRef<TArray<float>, ESPMode::ThreadSafe> Samples = MakeShared<TArray<float>, ESPMode::ThreadSafe>();
        Samples->SetNumZeroed(FMath::RoundToInt(Chart.TimeAtBeat(Chart.EndBeat) * PCMSampleRate));
        FRandomStream Noise(8173);

        for (int32 Bar = 0; Bar < UE_ARRAY_COUNT(BarRoots); ++Bar)
        {
            const float Beat = static_cast<float>(Bar * 4);
            const int32 Root = BarRoots[Bar];
            const auto Kick = [](float Time)
            {
                const float Phase = 56.0f * Time + 1.03f * (1.0f - FMath::Exp(-48.0f * Time));
                return 0.20f * Sine(Phase) * FMath::Exp(-21.0f * Time);
            };
            if (Bar == 9 || Bar == 10 || Bar == 22)
            {
                MixTone(*Samples, Beat, Root, .54f, .10f, BeatSeconds);
                MixTone(*Samples, Beat + 1.25f, Root + 43, .49f, .095f, BeatSeconds);
                MixTone(*Samples, Beat + 3.f, Root + 36, .43f, .066f, BeatSeconds);
                continue;
            }
            for (const float Offset : {0.f, 1.50f})
            {
                const float KickGain = IsArrivalBeat(Chart, Beat + Offset) ? .45f : 1.f;
                MixVoice(*Samples, Beat + Offset, .15f, [Kick, KickGain](float Time)
                {
                    return Kick(Time) * KickGain;
                }, BeatSeconds);
            }
            MixVoice(*Samples, Beat + 2.75f, 0.15f, Kick, BeatSeconds);

            const auto Clap = [&Noise](float Time)
            {
                const float Spread = 0.70f + 0.30f * Sine(59.0f * Time);
                return Noise.FRandRange(-0.13f, 0.13f) * Spread * FMath::Exp(-28.0f * Time);
            };
            MixVoice(*Samples, Beat + 1.00f, 0.12f, Clap, BeatSeconds);
            MixVoice(*Samples, Beat + 3.00f, 0.12f, Clap, BeatSeconds);

            MixTone(*Samples, Beat, Root, 0.19f, 0.12f, BeatSeconds);
            MixTone(*Samples, Beat + 0.75f, Root + 12, 0.14f, 0.13f, BeatSeconds);
            MixTone(*Samples, Beat + 1.50f, Root, 0.19f, 0.13f, BeatSeconds);
            MixTone(*Samples, Beat + 2.75f, Root + 7, 0.15f, 0.13f, BeatSeconds);

            const auto Chime = [&Samples, &Chart, Beat](float Offset, int32 Note, float Volume)
            {
                if (IsArrivalBeat(Chart, Beat + Offset)) return;
                const float Frequency = NoteFrequency(Note);
                MixVoice(*Samples, Beat + Offset, 0.118f, [Frequency, Volume](float Time)
                {
                    const float Phase = Frequency * Time;
                    const float Modulation = 0.14f * Sine(2.0f * Phase) * FMath::Exp(-23.0f * Time);
                    return Volume * Sine(Phase + Modulation) * FMath::Exp(-8.5f * Time);
                }, BeatSeconds);
            };
            Chime(0.50f, Root + 31, 0.10f);
            Chime(1.25f, Root + 39, 0.10f);
            Chime(1.75f, Root + 36, 0.075f);
            Chime(2.25f, Root + 43, 0.10f);
            Chime(3.25f, Root + 39, 0.088f);
            Chime(3.75f, Root + 31, 0.081f);
            if (Bar >= 5)
            {
                Chime(.25f, Root + 43, .045f);
                Chime(2.5f, Root + 48, .050f);
            }
        }
        MixChartVoices(*Samples, Chart, 64, .45f, .23f, BeatSeconds);
        MixTargetPercussion(*Samples, Chart, EJXRhythmWorld::Astral);
        MixFinalCadence(*Samples, Chart, 64);
        KeepMusicHeadroom(*Samples);
        return Samples;
    }

    FAudioSamples RenderGateCue()
    {
        constexpr float Length = .19f;
        TSharedRef<TArray<float>, ESPMode::ThreadSafe> Samples = MakeShared<TArray<float>, ESPMode::ThreadSafe>();
        Samples->SetNumZeroed(FMath::RoundToInt(Length * PCMSampleRate));
        // A soft rising cue leaves the low-end transient to the shared return accent.
        MixVoice(*Samples, 0.f, Length, [](float Time)
        {
            const float Phase = 705.f * Time + 340.f * Time * Time;
            const float Shape = FMath::SmoothStep(0.f, .041f, Time) * FMath::Exp(-8.f * Time);
            return .43f * Shape * (Sine(Phase) + .20f * Sine(2.01f * Phase));
        });
        return Samples;
    }

    FAudioSamples RenderSharedAccent()
    {
        constexpr float Length = 0.23f;
        TSharedRef<TArray<float>, ESPMode::ThreadSafe> Samples = MakeShared<TArray<float>, ESPMode::ThreadSafe>();
        Samples->SetNumZeroed(FMath::RoundToInt(Length * PCMSampleRate));
        FRandomStream Noise(5011);
        // One envelope fuses the low impact and the transient. The boss adds no second impact sound.
        MixVoice(*Samples, 0.0f, Length, [&Noise](float Time)
        {
            const float Body = Sine(53.0f * Time + 1.6f * (1.0f - FMath::Exp(-90.0f * Time)));
            const float Metal = Sine(741.0f * Time) * Sine(436.0f * Time);
            const float Edge = 0.15f * Metal + Noise.FRandRange(-0.19f, 0.19f);
            return 0.58f * Body * FMath::Exp(-18.0f * Time) + Edge * FMath::Exp(-45.0f * Time);
        });
        return Samples;
    }
}

void UJXRhythmProceduralSound::Initialize(const FAudioSamples& InSamples, bool bShouldLoop)
{
    Samples = InSamples;
    NumChannels = 1;
    SetSampleRate(PCMSampleRate);
    SetNumFrames(Samples->Num());
    Duration = static_cast<float>(Samples->Num()) / PCMSampleRate;
    bLooping = bShouldLoop;
}

ISoundGeneratorPtr UJXRhythmProceduralSound::CreateSoundGenerator(const FSoundGeneratorInitParams& InParams)
{
    if (!ensure(Samples.IsValid() && !Samples->IsEmpty()))
    {
        return nullptr;
    }
    return MakeShared<FJXRhythmSoundGenerator, ESPMode::ThreadSafe>(Samples.ToSharedRef(), IsLooping(), InParams.StartTime);
}

USoundBase* JXRhythmAudio::CreateTemporaryCityTrack(UObject* Outer)
{
    static const FAudioSamples Samples = RenderCityTrack();
    UJXRhythmProceduralSound* Sound = NewObject<UJXRhythmProceduralSound>(Outer);
    Sound->Initialize(Samples, false);
    return Sound;
}

USoundBase* JXRhythmAudio::CreateTemporaryGroveTrack(UObject* Outer)
{
    static const FAudioSamples Samples = RenderGroveTrack();
    UJXRhythmProceduralSound* Sound = NewObject<UJXRhythmProceduralSound>(Outer);
    Sound->Initialize(Samples, false);
    return Sound;
}

USoundBase* JXRhythmAudio::CreateTemporaryAstralTrack(UObject* Outer)
{
    static const FAudioSamples Samples = RenderAstralTrack();
    UJXRhythmProceduralSound* Sound = NewObject<UJXRhythmProceduralSound>(Outer);
    Sound->Initialize(Samples, false);
    return Sound;
}

USoundBase* JXRhythmAudio::CreateGateCue(UObject* Outer)
{
    static const FAudioSamples Samples = RenderGateCue();
    UJXRhythmProceduralSound* Sound = NewObject<UJXRhythmProceduralSound>(Outer);
    Sound->Initialize(Samples, false);
    return Sound;
}

USoundBase* JXRhythmAudio::CreateSharedAccent(UObject* Outer)
{
    static const FAudioSamples Samples = RenderSharedAccent();
    UJXRhythmProceduralSound* Sound = NewObject<UJXRhythmProceduralSound>(Outer);
    Sound->Initialize(Samples, false);
    return Sound;
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXRhythmAudioSourceTest, "JieXi.Rhythm.Audio.SourceSamples",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXRhythmAudioSourceTest::RunTest(const FString& Parameters)
{
    const struct
    {
        const TCHAR* Name;
        USoundBase* (*Create)(UObject*);
    } Sources[] = {
        {TEXT("Foundry Relay"), &JXRhythmAudio::CreateTemporaryCityTrack},
        {TEXT("Copper Current"), &JXRhythmAudio::CreateTemporaryGroveTrack},
        {TEXT("Orbital Echo"), &JXRhythmAudio::CreateTemporaryAstralTrack},
        {TEXT("Directional gate cue"), &JXRhythmAudio::CreateGateCue},
        {TEXT("Shared impact"), &JXRhythmAudio::CreateSharedAccent}
    };

    const FSoundGeneratorInitParams Params{};
    TArray<float> Samples;
    Samples.SetNumUninitialized(3072);
    for (const auto& Source : Sources)
    {
        auto* Sound = CastChecked<UJXRhythmProceduralSound>(Source.Create(GetTransientPackage()));
        const ISoundGeneratorPtr Generator = Sound->CreateSoundGenerator(Params);
        if (!TestTrue(FString::Printf(TEXT("%s creates an audio generator"), Source.Name), Generator.IsValid()))
            continue;

        const int32 Written = Generator->GetNextBuffer(Samples.GetData(), Samples.Num());
        float Peak = 0.f;
        for (int32 Index = 0; Index < Written; ++Index)
            Peak = FMath::Max(Peak, FMath::Abs(Samples[Index]));
        TestTrue(FString::Printf(TEXT("%s generates non-silent bounded mono samples (peak %.3f)"), Source.Name, Peak),
            Generator->GetNumChannels() == 1 && Written > 0 && Peak > .05f && Peak < 1.f);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXRhythmScoreSyncTest, "JieXi.Rhythm.Audio.ScoreSync",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXRhythmScoreSyncTest::RunTest(const FString& Parameters)
{
    const struct FTrack
    {
        EJXRhythmWorld World;
        const TCHAR* Name;
        FAudioSamples (*Render)();
        double EndBeat;
    } Tracks[] = {
        {EJXRhythmWorld::City, TEXT("Foundry-Relay"), &RenderCityTrack, 84.0},
        {EJXRhythmWorld::Grove, TEXT("Copper-Current"), &RenderGroveTrack, 80.0},
        {EJXRhythmWorld::Astral, TEXT("Orbital-Echo"), &RenderAstralTrack, 92.0}
    };

    for (const FTrack& Track : Tracks)
    {
        const FJXRhythmChart Chart = FJXRhythmChart::ForWorld(Track.World);
        const FAudioSamples Samples = Track.Render();
        const int32 Frames = FMath::RoundToInt(Chart.TimeAtBeat(Track.EndBeat) * PCMSampleRate);
        TestEqual(TEXT("The composed audio ends at the authored beat"), Samples->Num(), Frames);
        TArray<float> TargetStem;
        TargetStem.SetNumZeroed(Frames);
        MixTargetPercussion(TargetStem, Chart, Track.World);

        float HighestPeak = 0.f;
        for (const float Sample : *Samples)
            HighestPeak = FMath::Max(HighestPeak, FMath::Abs(Sample));
        TestTrue(TEXT("The combined rendered source has headroom"), HighestPeak > .05f && HighestPeak <= .681f);
        float OutroPeak = 0.f;
        for (int32 Frame = Frames - PCMSampleRate / 2; Frame < Frames - PCMSampleRate / 6; ++Frame)
            OutroPeak = FMath::Max(OutroPeak, FMath::Abs((*Samples)[Frame]));
        TestTrue(TEXT("The closing half-second includes an audible-length harmonic decay"), OutroPeak > .0005f);

        for (const FJXRhythmPhrase& Phrase : Chart.Phrases)
        {
            int32 Role = 0;
            float FirstPeak = 0.f;
            for (const FJXRhythmTurn& Turn : {Phrase.First, Phrase.Second})
            {
                const int32 Frame = FMath::RoundToInt(Chart.TimeAtBeat(Turn.ArrivalBeat) * PCMSampleRate);
                TestTrue(TEXT("Score percussion starts on the target sample with a smooth attack"),
                    TargetStem[Frame - 1] == 0.f && TargetStem[Frame] == 0.f
                    && FMath::Abs(TargetStem[Frame + 1]) > 0.000001f);
                float Peak = 0.f;
                for (int32 Sample = Frame; Sample < Frame + PCMSampleRate / 20; ++Sample)
                    Peak = FMath::Max(Peak, FMath::Abs(TargetStem[Sample]));
                if (Role == 0)
                    FirstPeak = Peak;
                else
                    TestTrue(TEXT("Core beat's composed accent is stronger than the first beat"), Peak > 1.5f * FirstPeak);

                UE_LOG(LogTemp, Display, TEXT("JX_SCORE_AUDIO track=%s role=%d beat=%.2f sec=%.6f sample=%d firstSignal=%d stemPeak=%.4f frames=%d"),
                    Track.Name, ++Role, Turn.ArrivalBeat, Chart.TimeAtBeat(Turn.ArrivalBeat), Frame, Frame + 1, Peak, Frames);
            }
        }

        if (FParse::Param(FCommandLine::Get(), TEXT("JXRhythmExportScoreWav")))
        {
            TArray<int16> Pcm;
            Pcm.Reserve(Samples->Num());
            for (const float Sample : *Samples)
                Pcm.Add(static_cast<int16>(FMath::RoundToInt(Sample * 32767.f)));
            TArray<uint8> Wav;
            SerializeWaveFile(Wav, reinterpret_cast<const uint8*>(Pcm.GetData()), Pcm.Num() * sizeof(int16), 1, PCMSampleRate);
            const FString Directory = FPaths::Combine(FPaths::ProjectDir(), TEXT("Saved/TempoQA/Audio"));
            IFileManager::Get().MakeDirectory(*Directory, true);
            const FString Path = Directory / (FString(Track.Name) + TEXT(".wav"));
            TestTrue(TEXT("Wrote the actual generated PCM score WAV"), FFileHelper::SaveArrayToFile(Wav, *Path));
            UE_LOG(LogTemp, Display, TEXT("JX_SCORE_AUDIO exported %s"), *FPaths::ConvertRelativePathToFull(Path));
        }
    }
    return true;
}

#endif
