#include "JXRhythmBattle.h"

namespace
{
constexpr double PreciseWindowSeconds = 0.075;
constexpr double MinimumWarningSeconds = .35;

double ProgressBetween(double Time, double Start, double End)
{
    return End > Start ? FMath::Clamp((Time - Start) / (End - Start), 0.0, 1.0) : 0.0;
}
}

FJXRhythmChart FJXRhythmChart::ForWorld(EJXRhythmWorld World)
{
    using enum EJXRhythmSide;

    FJXRhythmChart Chart;
    Chart.InboundSpeedMultiplier = 1.25;
    switch (World)
    {
    case EJXRhythmWorld::City:
        Chart.EndBeat = 84.0;
        Chart.Phrases = {
            {{Left, 2., 7.5, 4.}, {Right, 10.5, 16., 4.}, .20, .24},
            {{Right, 18., 23., 4.}, {Center, 25.5, 30.5, 4.}, .20, .24},
            {{Center, 36.5, 42., 4.}, {Left, 43.5, 48., 4.}, .20, .24},
            {{Left, 50.5, 55.5, 4.}, {Right, 58.5, 64., 4.}, .20, .24},
            {{Right, 66., 71., 4.}, {Center, 74., 80., 4.}, .20, .24}
        };
        break;
    case EJXRhythmWorld::Grove:
        Chart.BeatsPerMinute = JXRhythmTempo::Grove;
        Chart.EndBeat = 80.0;
        Chart.Phrases = {
            {{Left, 2., 8., 4.}, {Center, 10., 14.5, 4.}, .20, .24},
            {{Center, 17.5, 23.5, 5.}, {Right, 27., 32., 3.}, .20, .24},
            {{Right, 36., 41., 3.}, {Left, 43., 48., 4.}, .20, .24},
            {{Left, 53., 58.5, 4.}, {Center, 60.5, 66., 4.}, .20, .24},
            {{Center, 68.5, 73., 5.}, {Right, 75., 78., 3.}, .20, .24}
        };
        break;
    case EJXRhythmWorld::Astral:
        Chart.BeatsPerMinute = JXRhythmTempo::Astral;
        Chart.EndBeat = 92.0;
        Chart.Phrases = {
            {{Center, 2.5, 8.5, 4.}, {Right, 10.5, 16., 4.}, .20, .24},
            {{Right, 19., 24.5, 4.}, {Left, 28., 34., 4.}, .20, .24},
            {{Left, 39., 45.5, 4.}, {Center, 46.5, 51., 4.}, .20, .24},
            {{Center, 54., 59., 4.}, {Right, 62.5, 68.5, 4.}, .20, .24},
            {{Right, 73.5, 79.5, 4.}, {Left, 82., 88., 4.}, .20, .24}
        };
        break;
    }
    return Chart;
}


bool FJXRhythmBattle::Start(const FJXRhythmChart& Chart)
{
    Reset();
    if (!FMath::IsFinite(Chart.BeatsPerMinute) || Chart.BeatsPerMinute <= 0.0
        || !FMath::IsFinite(Chart.FirstBeatSeconds) || Chart.Phrases.IsEmpty()
        || !FMath::IsFinite(Chart.ReturnSeconds) || Chart.ReturnSeconds <= 0.0
        || !FMath::IsFinite(Chart.InboundSpeedMultiplier) || Chart.InboundSpeedMultiplier <= 0.0
        || !FMath::IsFinite(Chart.EndBeat))
        return false;

    const double BeatSeconds = 60.0 / Chart.BeatsPerMinute;
    const auto TimeTurn = [&Chart, BeatSeconds](const FJXRhythmTurn& Turn)
    {
        const double Cue = Chart.TimeAtBeat(Turn.CueBeat);
        const double Arrival = Chart.TimeAtBeat(Turn.ArrivalBeat);
        const double Speed = FJXRhythmChart::ReferencePathCm * Chart.InboundSpeedMultiplier
            / (Turn.ReferenceFlightBeats * BeatSeconds);
        const double Throw = FMath::Max(Cue + MinimumWarningSeconds,
            Arrival - Chart.GatePathCm[static_cast<int32>(Turn.Side)] / Speed);
        return FTimedTurn{Turn.Side, Cue, Throw, Arrival};
    };
    const auto IsValidTurn = [](const FTimedTurn& Turn, double StrikeEarly)
    {
        return static_cast<uint8>(Turn.Side) <= static_cast<uint8>(EJXRhythmSide::Right)
            && FMath::IsFinite(Turn.Cue) && FMath::IsFinite(Turn.Throw) && FMath::IsFinite(Turn.Arrival)
            && Turn.Cue >= 0.0 && Turn.Throw > Turn.Cue && Turn.Arrival > Turn.Throw
            && Turn.Arrival - StrikeEarly >= Turn.Throw;
    };

    TArray<FTimedPhrase> TimedPhrases;
    TimedPhrases.Reserve(Chart.Phrases.Num());
    double LastReturnEnd = -1.0;
    for (const FJXRhythmPhrase& Phrase : Chart.Phrases)
    {
        const auto HasValidFlight = [&Chart](const FJXRhythmTurn& Turn)
        {
            const int32 Gate = static_cast<int32>(Turn.Side);
            return Gate >= 0 && Gate < UE_ARRAY_COUNT(Chart.GatePathCm)
                && FMath::IsFinite(Chart.GatePathCm[Gate]) && Chart.GatePathCm[Gate] > 0.0
                && FMath::IsFinite(Turn.ReferenceFlightBeats) && Turn.ReferenceFlightBeats > 0.0;
        };
        if (!HasValidFlight(Phrase.First) || !HasValidFlight(Phrase.Second)) return false;

        const FTimedPhrase Timed = {TimeTurn(Phrase.First), TimeTurn(Phrase.Second),
            Phrase.StrikeEarlySeconds, Phrase.StrikeLateSeconds};
        const double ImpactGap = Timed.StrikeLate + Chart.ReturnSeconds;
        if (!FMath::IsFinite(Timed.StrikeEarly) || Timed.StrikeEarly < 0.0
            || !FMath::IsFinite(Timed.StrikeLate) || Timed.StrikeLate < 0.0
            || !IsValidTurn(Timed.First, Timed.StrikeEarly) || !IsValidTurn(Timed.Second, Timed.StrikeEarly)
            || Timed.First.Side == Timed.Second.Side || Timed.First.Cue <= LastReturnEnd
            || Timed.Second.Cue <= Timed.First.Arrival + ImpactGap)
            return false;

        LastReturnEnd = Timed.Second.Arrival + ImpactGap;
        TimedPhrases.Add(Timed);
    }

    if (Chart.TimeAtBeat(Chart.EndBeat) <= LastReturnEnd) return false;

    Phrases = MoveTemp(TimedPhrases);
    SecondsPerBeat = BeatSeconds;
    FirstBeatTime = Chart.FirstBeatSeconds;
    ReturnDuration = Chart.ReturnSeconds;
    Side = Phrases[0].First.Side;
    Enter(EJXRhythmPhase::CountIn, 0.0);
    return true;
}

void FJXRhythmBattle::Reset()
{
    *this = FJXRhythmBattle();
}

void FJXRhythmBattle::Update(double MusicTime, TArray<FJXRhythmEvent>& OutEvents)
{
    if (!FMath::IsFinite(MusicTime) || MusicTime < Time || Phase == EJXRhythmPhase::Idle)
        return;

    Time = MusicTime;
    for (;;)
    {
        switch (Phase)
        {
        case EJXRhythmPhase::CountIn:
        case EJXRhythmPhase::PhraseBreak:
        {
            const int32 NextIndex = PhraseIndex + (Phase == EJXRhythmPhase::PhraseBreak ? 1 : 0);
            const FTimedTurn& First = Phrases[NextIndex].First;
            if (Time < First.Cue) return;

            PhraseIndex = NextIndex;
            Side = First.Side;
            Emit(OutEvents, EJXRhythmEvent::FirstCue);
            Enter(EJXRhythmPhase::FirstLead, First.Cue);
            break;
        }
        case EJXRhythmPhase::FirstLead:
        case EJXRhythmPhase::SecondLead:
        {
            const double Throw = CurrentTurn().Throw;
            if (Time < Throw) return;

            const bool bFirst = Phase == EJXRhythmPhase::FirstLead;
            Emit(OutEvents, bFirst ? EJXRhythmEvent::FirstThrow : EJXRhythmEvent::SecondThrow);
            Enter(bFirst ? EJXRhythmPhase::FirstInbound : EJXRhythmPhase::SecondInbound, Throw);
            break;
        }
        case EJXRhythmPhase::FirstInbound:
        case EJXRhythmPhase::SecondInbound:
        {
            const double WindowEnd = CurrentTurn().Arrival + Phrases[PhraseIndex].StrikeLate;
            if (Time <= WindowEnd) return;

            Emit(OutEvents, EJXRhythmEvent::Miss);
            Enter(EJXRhythmPhase::Missed, WindowEnd);
            return;
        }
        case EJXRhythmPhase::FirstReturn:
            if (Time < PhaseStart + ReturnDuration) return;

            Emit(OutEvents, EJXRhythmEvent::ShellImpact);
            Enter(EJXRhythmPhase::BossTurn, PhaseStart + ReturnDuration);
            break;
        case EJXRhythmPhase::BossTurn:
        {
            const FTimedTurn& Second = Phrases[PhraseIndex].Second;
            if (Time < Second.Cue) return;

            Side = Second.Side;
            Emit(OutEvents, EJXRhythmEvent::SecondCue);
            Enter(EJXRhythmPhase::SecondLead, Second.Cue);
            break;
        }
        case EJXRhythmPhase::SecondReturn:
            if (Time < PhaseStart + ReturnDuration) return;

            Emit(OutEvents, EJXRhythmEvent::CoreImpact);
            ++CompletedPhrases;
            Enter(CompletedPhrases < Phrases.Num() ? EJXRhythmPhase::PhraseBreak : EJXRhythmPhase::Won,
                PhaseStart + ReturnDuration);
            break;
        default:
            return;
        }
    }
}

bool FJXRhythmBattle::TryStrike(double MusicTime, TArray<FJXRhythmEvent>& OutEvents)
{
    if (!FMath::IsFinite(MusicTime) || MusicTime < Time) return false;

    Update(MusicTime, OutEvents);
    if (!CanStrike()) return false;

    StrikeFlightAlpha = GetFlightAlpha();
    LastStrikeOffset = Time - CurrentTurn().Arrival;
    bLastStrikePrecise = FMath::Abs(LastStrikeOffset) <= PreciseWindowSeconds;
    Enter(Phase == EJXRhythmPhase::FirstInbound ? EJXRhythmPhase::FirstReturn : EJXRhythmPhase::SecondReturn, Time);
    return true;
}

EJXRhythmSide FJXRhythmBattle::GetNextSide() const
{
    if (Phrases.IsEmpty()) return Side;
    if (Phase == EJXRhythmPhase::PhraseBreak) return Phrases[PhraseIndex + 1].First.Side;
    return Phrases[PhraseIndex].Second.Side;
}

double FJXRhythmBattle::GetArrivalTime() const
{
    return Phrases.IsEmpty() ? 0.0 : CurrentTurn().Arrival;
}

double FJXRhythmBattle::GetThrowTime() const
{
    return Phrases.IsEmpty() ? 0.0 : CurrentTurn().Throw;
}

double FJXRhythmBattle::GetBeatPosition() const
{
    return SecondsPerBeat > 0.0 ? (Time - FirstBeatTime) / SecondsPerBeat : 0.0;
}

bool FJXRhythmBattle::CanStrike() const
{
    if (Phase != EJXRhythmPhase::FirstInbound && Phase != EJXRhythmPhase::SecondInbound) return false;
    const double Arrival = CurrentTurn().Arrival;
    const FTimedPhrase& Phrase = Phrases[PhraseIndex];
    return Time >= Arrival - Phrase.StrikeEarly && Time <= Arrival + Phrase.StrikeLate;
}

bool FJXRhythmBattle::IsBallVisible() const
{
    return Phase == EJXRhythmPhase::FirstInbound || Phase == EJXRhythmPhase::FirstReturn
        || Phase == EJXRhythmPhase::SecondInbound || Phase == EJXRhythmPhase::SecondReturn;
}

bool FJXRhythmBattle::IsCoreExposed() const
{
    return Phase == EJXRhythmPhase::SecondInbound || Phase == EJXRhythmPhase::SecondReturn;
}

double FJXRhythmBattle::GetFlightAlpha() const
{
    return IsBallVisible() ? GetPhaseAlpha() : 0.0;
}

double FJXRhythmBattle::GetPhaseAlpha() const
{
    if (Phrases.IsEmpty()) return 0.0;
    const FTimedTurn& Turn = CurrentTurn();
    switch (Phase)
    {
    case EJXRhythmPhase::CountIn:
        return ProgressBetween(Time, PhaseStart, Turn.Cue);
    case EJXRhythmPhase::BossTurn:
        return ProgressBetween(Time, PhaseStart, Phrases[PhraseIndex].Second.Cue);
    case EJXRhythmPhase::PhraseBreak:
        return ProgressBetween(Time, PhaseStart, Phrases[PhraseIndex + 1].First.Cue);
    case EJXRhythmPhase::FirstLead:
    case EJXRhythmPhase::SecondLead:
        return ProgressBetween(Time, PhaseStart, Turn.Throw);
    case EJXRhythmPhase::FirstInbound:
    case EJXRhythmPhase::SecondInbound:
        return ProgressBetween(Time, PhaseStart, Turn.Arrival);
    case EJXRhythmPhase::FirstReturn:
    case EJXRhythmPhase::SecondReturn:
        return ProgressBetween(Time, PhaseStart, PhaseStart + ReturnDuration);
    default:
        return 0.0;
    }
}

void FJXRhythmBattle::Enter(EJXRhythmPhase NextPhase, double StartTime)
{
    Phase = NextPhase;
    PhaseStart = StartTime;
}

void FJXRhythmBattle::Emit(TArray<FJXRhythmEvent>& Events, EJXRhythmEvent Event) const
{
    Events.Add({Event, Side, GetPhraseNumber()});
}

const FJXRhythmBattle::FTimedTurn& FJXRhythmBattle::CurrentTurn() const
{
    const FTimedPhrase& Phrase = Phrases[PhraseIndex];
    return Side == Phrase.First.Side ? Phrase.First : Phrase.Second;
}
