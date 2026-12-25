#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "JXOpeningSession.generated.h"

class AJXWallConcert;
class AJXWallHUD;
class UAudioComponent;
class UFont;
class UMediaPlayer;
class UMediaSoundComponent;
class UMediaTexture;

// Use a fixed axis for each stroke so turning the head cannot fake a swipe.
struct FJXFilmSwipe
{
    FVector Start{}, Last{}, Right{};
    double StartTime=-1., LastTime=-1.;
    bool Sample(const FVector& Palm,const FVector& ViewRight,double Now,double UnitsPerMetre);
};

// One viewing per local game instance. The room owns both voices and drives the
// presentation once per frame. Neither voice participates in the chart clock.
UCLASS()
class UJXOpeningSession final : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    void Begin(AJXWallConcert& Room);
    void End();
    bool Blocking() const { return Phase != EPhase::Lobby; }
    bool Revealing() const { return Phase == EPhase::Reveal; }
    void Advance(float Dt, bool bSkip);
    bool SwipeToSkip(APlayerController& Viewer);
    void Draw(AJXWallHUD& Hud, FVector2D View) const;
    void SetLobby(bool bAudible, float Seconds);

private:
    enum class EPhase { Film, Skip, Reveal, Lobby };
    EPhase Phase = EPhase::Lobby;
    FJXFilmSwipe Swipes[2];
    bool bSeen = false;
    bool bEnded = false;
    bool bLobbyRequested = false;
    float Elapsed = 0.f;
    float Stall = 0.f;
    double Position = 0.;
    UPROPERTY(Transient) TObjectPtr<UFont> CaptionFont;
    UPROPERTY(Transient) TObjectPtr<UMediaPlayer> Player;
    UPROPERTY(Transient) TObjectPtr<UMediaTexture> Picture;
    UPROPERTY(Transient) TObjectPtr<UMediaSoundComponent> Soundtrack;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> Lobby;
    UFUNCTION() void OnFilmEnd();
    void ReleaseFilm();
    void Reveal(const TCHAR* Reason);
};

