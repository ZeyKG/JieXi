#include "JXWallConcert.h"

#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"

DEFINE_LOG_CATEGORY_STATIC(LogJXVolleyAudio, Log, All);

namespace
{
double VolleyFalloff(double TravelCm)
{
    return FMath::Clamp(.22 * TravelCm, 350., 950.);
}

float VolleyVolume(const FVector& Position, const FVector& Listener, double Falloff)
{
    const double Distance = FMath::Max(0., FVector::Dist(Position, Listener) - 70.);
    return float(1.48 * (.08 + .92 / (1. + Distance / Falloff)));
}

float VolleyPitch(const USoundBase& Sound, double FlightSeconds)
{
    return FMath::Clamp(float(Sound.GetDuration() / FlightSeconds), .4f, 2.f);
}
}

UAudioComponent* AJXWallConcert::CreateBossVolleyAudio(USoundBase* Sound, const FVector& Position,
    float Volume, float Pitch, float StartOffset, float FadeIn)
{
    UAudioComponent* Voice = NewObject<UAudioComponent>(this, NAME_None, RF_Transient);
    Voice->bAutoActivate = false;
    Voice->bAutoDestroy = true;
    Voice->bStopWhenOwnerDestroyed = true;
    Voice->bAllowSpatialization = true;
    Voice->bOverrideAttenuation = true;
    // Use a common, explicit gain curve while letting the audio device pan the moving mono source.
    Voice->AttenuationOverrides.bAttenuate = false;
    Voice->AttenuationOverrides.bSpatialize = true;
    Voice->SetSound(Sound);
    Voice->SetWorldLocation(Position);
    Voice->SetPitchMultiplier(Pitch);
    Voice->SetVolumeMultiplier(Volume);
    AddInstanceComponent(Voice);
    Voice->RegisterComponent();
    Voice->FadeIn(FadeIn, 1.f, StartOffset);
    if (Voice->IsPlaying()) return Voice;
    if (IsValid(Voice)) Voice->DestroyComponent();
    return nullptr;
}

void AJXWallConcert::TickBossVolleyAudio()
{
    APlayerController* Player = GetWorld()->GetFirstPlayerController();
    if (!Player || !Songs.IsValidIndex(Song)) return;
    FVector Listener;
    FRotator Look;
    Player->GetPlayerViewPoint(Listener, Look);
    if (bBossVolleyAudioPaused) SetBossVolleyAudioPaused(false);

    USoundBase* Approach = Songs[Song].BossVolleyApproach;
    if (Approach)
    {
        const double SourceSeconds = Approach->GetDuration();
        for (FBreachVolley& Volley : BreachVolleys)
        {
            if (!Volley.bLaunched || Volley.bStopped || Volley.bResolved || Volley.bInterrupted || Volley.bAwaitingLateGuard) continue;
            const double End = Volley.LockedWallFace == INDEX_NONE ? Volley.Arrival : FMath::Min(Volley.LockedWallTime, Volley.Arrival);
            const double Flight = End - Volley.Fire;
            if (Flight <= 0. || Playhead >= End || Playhead < Volley.Fire) continue;

            const double Falloff = VolleyFalloff(FVector::Dist(Volley.Origin, Volley.Target));
            const float Volume = VolleyVolume(Volley.Previous, Listener, Falloff);
            if (UAudioComponent* Voice = Volley.BossApproachAudio.Get())
            {
                Voice->SetWorldLocation(Volley.Previous);
                Voice->SetVolumeMultiplier(Volume);
                continue;
            }
            if (Volley.bBossApproachStarted) continue;
            const float Pitch = VolleyPitch(*Approach, Flight);
            // If the mixer pitch limit is reached, delay the start or skip the earliest samples.
            // The audible swell still ends at the predicted physical contact.
            const double Offset = SourceSeconds - (End - Playhead) * Pitch;
            if (Offset < -.001 || SourceSeconds - Offset <= .004) continue;

            Volley.bBossApproachStarted = true;
            const float StartOffset = float(FMath::Max(0., Offset));
            Volley.BossApproachAudio = CreateBossVolleyAudio(Approach, Volley.Previous, Volume, Pitch, StartOffset, .008f);
            if (Volley.BossApproachAudio.IsValid())
                UE_LOG(LogJXVolleyAudio, Verbose, TEXT("JX_VOLLEY_SFX approach run=%u song=%d cue=%s asset=%s fire=%.6f time=%.6f end=%.6f travel=%.2f pitch=%.5f offset=%.5f volume=%.5f"),
                    PlaybackRun, Song, *Notes[Volley.Cue].Id.ToString(), *Approach->GetName(), Volley.Fire, Playhead, End,
                    FVector::Dist(Volley.Origin, Volley.Target), Pitch, StartOffset, Volume);
        }
    }

    BossPassSounds.RemoveAll([&](const FBossPassAudio& Pass)
    {
        UAudioComponent* Voice = Pass.Audio.Get();
        if (!Voice || !Voice->IsPlaying()) return true;
        const FVector Position = Pass.Origin + Pass.Velocity * FMath::Max(0., Playhead + PostAudioVisualSeconds - Pass.Start);
        Voice->SetWorldLocation(Position);
        Voice->SetVolumeMultiplier(VolleyVolume(Position, Listener, Pass.Falloff));
        return false;
    });
}

void AJXWallConcert::StopBossVolleyApproach(FBreachVolley& Volley, const TCHAR* Reason)
{
    UAudioComponent* Voice = Volley.BossApproachAudio.Get();
    Volley.BossApproachAudio.Reset();
    if (!Voice) return;
    if (IsActorBeingDestroyed() || bBossVolleyAudioPaused) Voice->Stop();
    else Voice->FadeOut(.008f, 0.f);
    if (Notes.IsValidIndex(Volley.Cue))
        UE_LOG(LogJXVolleyAudio, Verbose, TEXT("JX_VOLLEY_SFX stop run=%u song=%d cue=%s reason=%s time=%.6f physical=%.6f"),
            PlaybackRun, Song, *Notes[Volley.Cue].Id.ToString(), Reason, Playhead, Volley.LastSweep);
}

void AJXWallConcert::PlayBossVolleyPass(const FBreachVolley& Volley)
{
    APlayerController* Player = GetWorld()->GetFirstPlayerController();
    if (!Player || !Songs.IsValidIndex(Song)) return;
    const FJXRoomSong& Entry = Songs[Song];
    const double Flight = Volley.Arrival - Volley.Fire;
    if (!Entry.BossVolleyPass || !Entry.BossVolleyApproach || Flight <= 0.) return;

    FVector Listener;
    FRotator Look;
    Player->GetPlayerViewPoint(Listener, Look);
    const FVector Travel = Volley.Target - Volley.Origin;
    const double Falloff = VolleyFalloff(Travel.Size());
    const float Pitch = VolleyPitch(*Entry.BossVolleyApproach, Flight);
    const float Volume = VolleyVolume(Volley.Target, Listener, Falloff);
    if (UAudioComponent* Voice = CreateBossVolleyAudio(Entry.BossVolleyPass, Volley.Target, Volume, Pitch, 0.f, .005f))
    {
        const FVector Velocity = Travel / Flight;
        BossPassSounds.Add({Voice, Volley.Target, Velocity, Playhead + PostAudioVisualSeconds, Falloff});
        UE_LOG(LogJXVolleyAudio, Verbose, TEXT("JX_VOLLEY_SFX pass run=%u song=%d cue=%s asset=%s contact=%.6f time=%.6f pitch=%.5f volume=%.5f"),
            PlaybackRun, Song, *Notes[Volley.Cue].Id.ToString(), *Entry.BossVolleyPass->GetName(), Volley.Arrival, Playhead, Pitch, Volume);
    }
}

void AJXWallConcert::ClearBossPassAudio()
{
    for (const FBossPassAudio& Pass : BossPassSounds)
        if (UAudioComponent* Voice = Pass.Audio.Get()) Voice->Stop();
    BossPassSounds.Reset();
    bBossVolleyAudioPaused = false;
}

void AJXWallConcert::SetBossVolleyAudioPaused(bool bPaused)
{
    bBossVolleyAudioPaused = bPaused;
    for (const FBreachVolley& Volley : BreachVolleys)
        if (UAudioComponent* Voice = Volley.BossApproachAudio.Get()) Voice->SetPaused(bPaused);
    for (const FBossPassAudio& Pass : BossPassSounds)
        if (UAudioComponent* Voice = Pass.Audio.Get()) Voice->SetPaused(bPaused);
}
