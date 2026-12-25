#include "JXWallConcert.h"

#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"
#include "UObject/ConstructorHelpers.h"

namespace JXUIAudio
{
FJXUIClip LoadClip(const TCHAR* Suffix, float StartSeconds, float Volume)
{
    const FString Name = FString(TEXT("S_JX_UI_")) + Suffix;
    const FString Path = FString::Printf(TEXT("/Game/Audio/UI/JieXi/%s.%s"), *Name, *Name);
    ConstructorHelpers::FObjectFinder<USoundBase> Sound(*Path);
    FJXUIClip Clip;
    Clip.Sound = Sound.Object;
    Clip.StartSeconds = StartSeconds;
    Clip.Volume = Volume;
    return Clip;
}

void Release(TWeakObjectPtr<UAudioComponent>& Voice, float Seconds)
{
    if (UAudioComponent* Player = Voice.Get()) Player->FadeOut(Seconds, 0.f);
    Voice.Reset();
}
}

void AJXWallConcert::InitUIClips()
{
    using JXUIAudio::LoadClip;
    UIAccept = LoadClip(TEXT("Accept"), 0.f, .78f);
    UIBack = LoadClip(TEXT("Back"), .09f, .78f);
    UIClicks = {LoadClip(TEXT("Click_01"), 0.f, .95f), LoadClip(TEXT("Click_02"), .017f, 1.f)};
    UITurn = LoadClip(TEXT("Turn"), .06f, .62f);
    UIHovers = {LoadClip(TEXT("Hover_01"), .72f, .66f), LoadClip(TEXT("Hover_02"), .60f, .65f),
                LoadClip(TEXT("Hover_03"), 1.13f, .78f)};
}

// Three independent, auto-destroying 2D voices. Never share the Song component,
// playback delegates, song clock or random stream with the rhythm simulation.
void AJXWallConcert::PlayUIClip(TWeakObjectPtr<UAudioComponent>& Voice, const FJXUIClip& Clip,
    const TCHAR* Kind, float FadeIn)
{
    if (!GetWorld() || !GetWorld()->IsGameWorld() || GetNetMode()==NM_DedicatedServer) return;
    JXUIAudio::Release(Voice, .045f);
    const float Gain = UIVolume * Clip.Volume;
    if (!Clip.Sound || Gain <= 0.f) return;
    if (UAudioComponent* Player = UGameplayStatics::CreateSound2D(this, Clip.Sound, Gain))
    {
        Voice = Player;
        Player->SetUISound(true);
        if (FadeIn > 0.f) Player->FadeIn(FadeIn, 1.f, Clip.StartSeconds);
        else Player->Play(Clip.StartSeconds);
        UE_LOG(LogTemp, Log, TEXT("JX_UI_SFX play kind=%s asset=%s gain=%.3f offset=%.3f time=%.3f"),
            Kind, *Clip.Sound->GetName(), Gain, Clip.StartSeconds, GetWorld()->GetTimeSeconds());
    }
}

void AJXWallConcert::PlayUISound(EJXUISound Kind)
{
    switch (Kind)
    {
    case EJXUISound::Click:
        if (!UIClicks.IsEmpty())
            PlayUIClip(UIButtonVoice, UIClicks[UISoundRandom.RandHelper(UIClicks.Num())], TEXT("Click"));
        break;
    case EJXUISound::Accept:
        PlayUIClip(UIButtonVoice, UIAccept, TEXT("Accept"));
        break;
    case EJXUISound::Back:
        PlayUIClip(UIButtonVoice, UIBack, TEXT("Back"));
        break;
    }
}

void AJXWallConcert::SetUIButtonContact(FName ButtonId, EJXUISound Kind, bool bRightHand)
{
    const int32 Hand = bRightHand ? 1 : 0;
    if (ButtonContacts[Hand] == ButtonId) return;
    ButtonContacts[Hand] = ButtonId;
    if (ButtonId.IsNone()) return;
    SetUIIconHover(NAME_None, bRightHand);
    if (ButtonContacts[1-Hand] != ButtonId) PlayUISound(Kind);
}

void AJXWallConcert::SetUIIconHover(FName IconId, bool bRightHand)
{
    UpdateIconPointer(bRightHand ? 1 : 0, IconId);
}

void AJXWallConcert::UpdateIconPointer(int32 Pointer, FName IconId)
{
    if (IconPointers[Pointer] == IconId) return;
    IconPointers[Pointer] = IconId;
    for (int32 I = 0; I < UE_ARRAY_COUNT(IconPointers); ++I)
        if (I != Pointer && !IconPointers[I].IsNone() && (IconId.IsNone() || IconPointers[I] == IconId))
            return;
    if (IconId.IsNone()) JXUIAudio::Release(UIHoverVoice, .14f);
    else if (!UIHovers.IsEmpty())
        PlayUIClip(UIHoverVoice, UIHovers[UISoundRandom.RandHelper(UIHovers.Num())], TEXT("Hover"), .018f);
}

void AJXWallConcert::OnRiftTurn()
{
    UILastTurn = GetWorld()->GetTimeSeconds();
    // The synth has its own attack and decay. Re-arm only after a pause or a very long turn.
    if (UITurnBegan >= 0. && UILastTurn - UITurnBegan < 3.6) return;
    UITurnBegan = UILastTurn;
    PlayUIClip(UITurnVoice, UITurn, TEXT("Turn"), .014f);
}

void AJXWallConcert::StopRiftTurn()
{
    JXUIAudio::Release(UITurnVoice, .16f);
    UITurnBegan = UILastTurn = -1.;
}

void AJXWallConcert::OnRiftConfirm(int32 Entry)
{
    StopRiftTurn();
    // This is the commit edge. Loading the destination after the surge is silent.
    PlayUISound(Entry < 2 ? EJXUISound::Accept : EJXUISound::Click);
    if (Entry < 2 && UIButtonVoice.IsValid()) UIButtonVoice->FadeOut(.54f, 0.f);
}

void AJXWallConcert::ClearUIFocus()
{
    for (FName& Id : IconPointers) Id = NAME_None;
    for (float& Lift : CustomIconLift) Lift = 0.f;
    JXUIAudio::Release(UIHoverVoice, .10f);
    StopRiftTurn();
}

void AJXWallConcert::StopUIAudio()
{
    for (auto* Voice : {&UIButtonVoice, &UIHoverVoice, &UITurnVoice})
    {
        if (Voice->IsValid()) (*Voice)->Stop();
        Voice->Reset();
    }
    for (FName& Id : ButtonContacts) Id = NAME_None;
    ClearUIFocus();
}
