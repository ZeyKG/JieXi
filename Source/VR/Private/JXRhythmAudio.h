#pragma once

#include "JXRhythmBattle.h"
#include "Sound/SoundWaveProcedural.h"
#include "JXRhythmAudio.generated.h"

UCLASS(Transient)
class UJXRhythmProceduralSound : public USoundWaveProcedural
{
    GENERATED_BODY()

public:
    void Initialize(const TSharedRef<const TArray<float>, ESPMode::ThreadSafe>& InSamples, bool bShouldLoop);
    virtual ISoundGeneratorPtr CreateSoundGenerator(const FSoundGeneratorInitParams& InParams) override;

private:
    TSharedPtr<const TArray<float>, ESPMode::ThreadSafe> Samples;
};

namespace JXRhythmAudio
{
    inline constexpr float BeatsPerMinute = JXRhythmTempo::City;
    inline constexpr float GroveBeatsPerMinute = JXRhythmTempo::Grove;
    inline constexpr float AstralBeatsPerMinute = JXRhythmTempo::Astral;

    USoundBase* CreateTemporaryCityTrack(UObject* Outer);
    USoundBase* CreateTemporaryGroveTrack(UObject* Outer);
    USoundBase* CreateTemporaryAstralTrack(UObject* Outer);
    USoundBase* CreateGateCue(UObject* Outer);
    USoundBase* CreateSharedAccent(UObject* Outer);
}
