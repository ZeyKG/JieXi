#pragma once

#include "CoreMinimal.h"

enum class EJXRhythmPhase : uint8
{
    Idle,
    CountIn,
    FirstLead,
    FirstInbound,
    FirstReturn,
    BossTurn,
    SecondLead,
    SecondInbound,
    SecondReturn,
    PhraseBreak,
    Won,
    Missed
};

enum class EJXRhythmSide : uint8
{
    Left,
    Center,
    Right
};

enum class EJXRhythmEvent : uint8
{
    FirstCue,
    FirstThrow,
    ShellImpact,
    SecondCue,
    SecondThrow,
    CoreImpact,
    Miss
};

struct FJXRhythmEvent
{
    EJXRhythmEvent Type;
    EJXRhythmSide Side;
    int32 PhraseNumber;
};

enum class EJXRhythmWorld : uint8
{
    City,
    Grove,
    Astral
};

namespace JXRhythmTempo
{
    inline constexpr float City = 96.0f;
    inline constexpr float Grove = 84.0f;
    inline constexpr float Astral = 112.0f;
}

struct FJXRhythmTurn
{
    EJXRhythmSide Side;
    double CueBeat;
    double ArrivalBeat;
    double ReferenceFlightBeats;
};

struct FJXRhythmPhrase
{
    FJXRhythmTurn First = {EJXRhythmSide::Left, 2.0, 8.0, 4.0};
    FJXRhythmTurn Second = {EJXRhythmSide::Right, 10.0, 16.0, 4.0};
    double StrikeEarlySeconds = 0.16;
    double StrikeLateSeconds = 0.20;
};

struct FJXRhythmChart
{
    double BeatsPerMinute = JXRhythmTempo::City;
    double FirstBeatSeconds = 0.0;
    double ReturnSeconds = 0.09;
    double EndBeat = 20.0;
    double InboundSpeedMultiplier = 1.0;
    static constexpr double ReferencePathCm = 226.0;
    double GatePathCm[3] = {ReferencePathCm, ReferencePathCm, ReferencePathCm};
    TArray<FJXRhythmPhrase> Phrases = {FJXRhythmPhrase()};

    double TimeAtBeat(double Beat) const { return FirstBeatSeconds + Beat * (60.0 / BeatsPerMinute); }

    static VR_API FJXRhythmChart ForWorld(EJXRhythmWorld World);
};

/** Single-player timing and phase transitions. The caller supplies elapsed music time in seconds. */
class VR_API FJXRhythmBattle
{
public:
    /** Starts a new round at music time zero. An invalid chart leaves the round idle. */
    bool Start(const FJXRhythmChart& Chart = FJXRhythmChart());
    void Reset();

    /** Appends each newly crossed event once, in chronological order. */
    void Update(double MusicTime, TArray<FJXRhythmEvent>& OutEvents);

    /** Call after a palm crosses the ball. Accepted swings immediately start a return flight. */
    bool TryStrike(double MusicTime, TArray<FJXRhythmEvent>& OutEvents);

    EJXRhythmPhase GetPhase() const { return Phase; }
    EJXRhythmSide GetSide() const { return Side; }
    EJXRhythmSide GetNextSide() const;
    /** One-based phrase number. A break retains the phrase that just finished. */
    int32 GetPhraseNumber() const { return Phrases.IsEmpty() ? 0 : PhraseIndex + 1; }
    int32 GetPhraseCount() const { return Phrases.Num(); }
    int32 GetCompletedPhraseCount() const { return CompletedPhrases; }
    double GetBeatPosition() const;
    double GetArrivalTime() const;
    double GetThrowTime() const;
    double GetPhaseElapsedSeconds() const { return FMath::Max(0.0, Time - PhaseStart); }
    double GetLastStrikeOffsetSeconds() const { return LastStrikeOffset; }
    bool IsLastStrikePrecise() const { return bLastStrikePrecise; }
    bool CanStrike() const;
    bool IsBallVisible() const;
    bool IsCoreExposed() const;

    /** Inbound progress runs from the portal to the strike point. Return progress runs toward the same portal. */
    double GetFlightAlpha() const;
    double GetStrikeFlightAlpha() const { return StrikeFlightAlpha; }
    double GetPhaseAlpha() const;

private:
    struct FTimedTurn
    {
        EJXRhythmSide Side;
        double Cue;
        double Throw;
        double Arrival;
    };

    struct FTimedPhrase
    {
        FTimedTurn First;
        FTimedTurn Second;
        double StrikeEarly;
        double StrikeLate;
    };

    void Enter(EJXRhythmPhase NextPhase, double StartTime);
    void Emit(TArray<FJXRhythmEvent>& Events, EJXRhythmEvent Event) const;
    const FTimedTurn& CurrentTurn() const;

    TArray<FTimedPhrase> Phrases;
    int32 PhraseIndex = 0;
    int32 CompletedPhrases = 0;
    double SecondsPerBeat = 0.0;
    double FirstBeatTime = 0.0;
    double ReturnDuration = 0.0;
    double Time = 0.0;
    double PhaseStart = 0.0;
    double StrikeFlightAlpha = 0.0;
    double LastStrikeOffset = 0.0;
    bool bLastStrikePrecise = false;
    EJXRhythmPhase Phase = EJXRhythmPhase::Idle;
    EJXRhythmSide Side = EJXRhythmSide::Left;
};
