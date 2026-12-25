#include "JXRhythmBattle.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

namespace
{
TArray<EJXRhythmEvent> EventTypes(const TArray<FJXRhythmEvent>& Events)
{
    TArray<EJXRhythmEvent> Types;
    for (const FJXRhythmEvent& Event : Events) Types.Add(Event.Type);
    return Types;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXRhythmTwoReturnsTest, "JieXi.Rhythm.Battle.TwoReturns",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXRhythmTwoReturnsTest::RunTest(const FString& Parameters)
{
    FJXRhythmBattle Battle;
    TArray<FJXRhythmEvent> Events;
    TestTrue(TEXT("The default exchange starts"), Battle.Start());
    TestTrue(TEXT("Round begins with a count-in"), Battle.GetPhase() == EJXRhythmPhase::CountIn);

    Battle.Update(1.25, Events);
    TestTrue(TEXT("The first lead cues the left gate"), Events.Num() == 1 && Events[0].Type == EJXRhythmEvent::FirstCue
        && Events[0].Side == EJXRhythmSide::Left && !Battle.IsBallVisible());
    Battle.Update(2.50, Events);
    TestTrue(TEXT("The first throw starts from its gate on beat 4 with armor closed"),
        Battle.GetSide() == EJXRhythmSide::Left && Battle.GetPhase() == EJXRhythmPhase::FirstInbound
        && Battle.IsBallVisible() && !Battle.IsCoreExposed());
    TestEqual(TEXT("The first strike point is on the downbeat"), Battle.GetArrivalTime(), 5.0);
    TestEqual(TEXT("The ball starts at the portal"), Battle.GetFlightAlpha(), 0.0);

    TestFalse(TEXT("Early swings are ignored"), Battle.TryStrike(4.80, Events));
    Battle.Update(4.90, Events);
    const double InboundAlpha = Battle.GetFlightAlpha();
    TestTrue(TEXT("The slightly early swing is accepted"), Battle.TryStrike(4.90, Events));
    TestTrue(TEXT("A timing offset is signed and the broad window still accepts it"),
        FMath::IsNearlyEqual(Battle.GetLastStrikeOffsetSeconds(), -.10) && !Battle.IsLastStrikePrecise());
    TestEqual(TEXT("The return starts at the current inbound position"), Battle.GetStrikeFlightAlpha(), InboundAlpha);
    TestTrue(TEXT("The ball returns through the door it came from"), Battle.GetSide() == EJXRhythmSide::Left
        && Battle.GetPhase() == EJXRhythmPhase::FirstReturn && Battle.IsBallVisible());
    TestFalse(TEXT("A second swipe during the same return is ignored"), Battle.TryStrike(4.91, Events));
    TestEqual(TEXT("The swing did not create a separate accent event"), Events.Num(), 2);

    Battle.Update(4.98, Events);
    TestTrue(TEXT("The fast return still has visible travel time"), Battle.GetPhase() == EJXRhythmPhase::FirstReturn
        && Battle.GetFlightAlpha() > 0.0 && Battle.GetFlightAlpha() < 1.0);
    Battle.Update(5.00, Events);
    TestTrue(TEXT("Shell takes the ball and turns to a different gate"), Battle.GetPhase() == EJXRhythmPhase::BossTurn
        && Battle.GetNextSide() == EJXRhythmSide::Right && !Battle.IsBallVisible() && !Battle.IsCoreExposed());

    Battle.Update(6.25, Events);
    TestTrue(TEXT("The second cue follows the boss turn"), Battle.GetSide() == EJXRhythmSide::Right
        && Battle.GetPhase() == EJXRhythmPhase::SecondLead && !Battle.IsBallVisible() && !Battle.IsCoreExposed());
    Battle.Update(7.50, Events);
    TestTrue(TEXT("The core opens as the ball reappears through the second gate"),
        Battle.GetPhase() == EJXRhythmPhase::SecondInbound && Battle.IsBallVisible() && Battle.IsCoreExposed());
    TestEqual(TEXT("The second strike point is on the downbeat"), Battle.GetArrivalTime(), 10.0);
    Battle.Update(10.0, Events);
    TestEqual(TEXT("The ball reaches the strike point on the downbeat"), Battle.GetFlightAlpha(), 1.0);
    TestTrue(TEXT("Second swing is accepted on the downbeat"), Battle.TryStrike(10.0, Events));
    TestTrue(TEXT("An on-beat hit earns precise timing"), Battle.IsLastStrikePrecise());
    TestTrue(TEXT("The core remains exposed during the second return"), Battle.GetPhase() == EJXRhythmPhase::SecondReturn
        && Battle.GetSide() == EJXRhythmSide::Right && Battle.IsCoreExposed());
    Battle.Update(10.10, Events);
    TestTrue(TEXT("Exactly two returns complete the exchange"), Battle.GetPhase() == EJXRhythmPhase::Won
        && Battle.GetCompletedPhraseCount() == 1 && !Battle.IsCoreExposed() && !Battle.IsBallVisible());
    Battle.Update(15.0, Events);
    const TArray<EJXRhythmEvent> Expected = {EJXRhythmEvent::FirstCue, EJXRhythmEvent::FirstThrow,
        EJXRhythmEvent::ShellImpact, EJXRhythmEvent::SecondCue, EJXRhythmEvent::SecondThrow, EJXRhythmEvent::CoreImpact};
    TestTrue(TEXT("Cues, throws and shared impacts each fire once in order"), EventTypes(Events) == Expected);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXRhythmRetryTest, "JieXi.Rhythm.Battle.MissAndRetry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXRhythmRetryTest::RunTest(const FString& Parameters)
{
    FJXRhythmBattle Battle;
    TArray<FJXRhythmEvent> Events;
    TestTrue(TEXT("Round starts before testing a miss"), Battle.Start());
    Battle.Update(5.20, Events);
    TestTrue(TEXT("The late boundary is inclusive"), Battle.CanStrike());
    TestFalse(TEXT("A clock sample older than the last update cannot hit"), Battle.TryStrike(5.19, Events));
    Battle.Update(16.0, Events);
    TestTrue(TEXT("A missed first strike ends the round even if the clock skips ahead"),
        Battle.GetPhase() == EJXRhythmPhase::Missed && !Battle.IsBallVisible());
    Battle.Update(17.0, Events);
    const TArray<EJXRhythmEvent> ExpectedMiss = {EJXRhythmEvent::FirstCue, EJXRhythmEvent::FirstThrow, EJXRhythmEvent::Miss};
    TestTrue(TEXT("A miss emits once and never cues the next gate"), EventTypes(Events) == ExpectedMiss);

    Events.Reset();
    TestTrue(TEXT("Retry restarts at the first beat"), Battle.Start());
    TestTrue(TEXT("An on-beat swing works after retry"), Battle.TryStrike(5.0, Events));
    Battle.Update(11.0, Events);
    TestTrue(TEXT("Missing the second ball closes the core without adding progress"),
        Battle.GetPhase() == EJXRhythmPhase::Missed && Battle.GetSide() == EJXRhythmSide::Right
        && !Battle.IsCoreExposed() && Battle.GetCompletedPhraseCount() == 0);
    const TArray<EJXRhythmEvent> ExpectedSecondMiss = {EJXRhythmEvent::FirstCue, EJXRhythmEvent::FirstThrow,
        EJXRhythmEvent::ShellImpact, EJXRhythmEvent::SecondCue, EJXRhythmEvent::SecondThrow, EJXRhythmEvent::Miss};
    TestTrue(TEXT("The second miss emits no core impact"), EventTypes(Events) == ExpectedSecondMiss);

    Battle.Reset();
    Events.Reset();
    Battle.Update(5.0, Events);
    TestTrue(TEXT("Leaving an encounter disarms all outstanding events"),
        Battle.GetPhase() == EJXRhythmPhase::Idle && Events.IsEmpty());

    FJXRhythmChart AlternateChart;
    AlternateChart.BeatsPerMinute = 120.0;
    AlternateChart.FirstBeatSeconds = 0.2;
    TestTrue(TEXT("A replacement track can specify its own BPM and downbeat"), Battle.Start(AlternateChart));
    TestEqual(TEXT("Beat times use the replacement track's tempo and offset"), Battle.GetArrivalTime(), 4.2);
    AlternateChart.Phrases[0].Second.CueBeat = 8.0;
    TestFalse(TEXT("A second cue must follow the latest legal first return"), Battle.Start(AlternateChart));
    TestTrue(TEXT("A rejected chart leaves the encounter idle"), Battle.GetPhase() == EJXRhythmPhase::Idle);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXRhythmWorldPhrasesTest, "JieXi.Rhythm.Battle.WorldPhrases",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXRhythmWorldPhrasesTest::RunTest(const FString& Parameters)
{
    using enum EJXRhythmSide;
    struct FExpectedStrike
    {
        EJXRhythmSide Side;
        double Beat;
    };
    struct FExpectedWorld
    {
        EJXRhythmWorld World;
        double BPM;
        TArray<FExpectedStrike> Strikes;
    };
    const FExpectedWorld Worlds[] = {
        {EJXRhythmWorld::City, 96., {{Left, 7.5}, {Right, 16.}, {Right, 23.}, {Center, 30.5}, {Center, 42.}, {Left, 48.},
            {Left, 55.5}, {Right, 64.}, {Right, 71.}, {Center, 80.}}},
        {EJXRhythmWorld::Grove, 84., {{Left, 8.}, {Center, 14.5}, {Center, 23.5}, {Right, 32.}, {Right, 41.}, {Left, 48.},
            {Left, 58.5}, {Center, 66.}, {Center, 73.}, {Right, 78.}}},
        {EJXRhythmWorld::Astral, 112., {{Center, 8.5}, {Right, 16.}, {Right, 24.5}, {Left, 34.}, {Left, 45.5}, {Center, 51.},
            {Center, 59.}, {Right, 68.5}, {Right, 79.5}, {Left, 88.}}}
    };
    for (const FExpectedWorld& Expected : Worlds)
    {
        const FJXRhythmChart Chart = FJXRhythmChart::ForWorld(Expected.World);
        TestEqual(TEXT("The theme time base matches the backing"), Chart.BeatsPerMinute, Expected.BPM);
        FJXRhythmBattle Battle;
        TArray<FJXRhythmEvent> Events;
        TestTrue(TEXT("The authored phrase order is valid"), Battle.Start(Chart));
        TestEqual(TEXT("The number of exchanges fits the theme"), Battle.GetPhraseCount(), Expected.Strikes.Num() / 2);
        int32 ImpactCount = 0;
        uint8 GateMask = 0;
        for (int32 Index = 0; Index < Expected.Strikes.Num(); ++Index)
        {
            const FExpectedStrike& Strike = Expected.Strikes[Index];
            const double Arrival = Strike.Beat * 60.0 / Expected.BPM;
            const bool bFirst = Index % 2 == 0;
            Battle.Update(Arrival, Events);
            TestTrue(TEXT("The active gate and beat match the score"),
                FMath::IsNearlyEqual(Battle.GetArrivalTime(), Arrival)
                && FMath::IsNearlyEqual(Battle.GetBeatPosition(), Strike.Beat)
                && Battle.GetSide() == Strike.Side && Battle.GetPhraseNumber() == Index / 2 + 1);
            TestEqual(TEXT("The core is exposed only on the second turn, independent of gate"), Battle.IsCoreExposed(), !bFirst);
            TestTrue(TEXT("The on-beat swing is accepted"), Battle.TryStrike(Arrival, Events));
            TestFalse(TEXT("Repeated swings during one flight create no extra impact"), Battle.TryStrike(Arrival + .02, Events));
            Battle.Update(Arrival + .10, Events);
            const EJXRhythmEvent Impact = bFirst ? EJXRhythmEvent::ShellImpact : EJXRhythmEvent::CoreImpact;
            TestTrue(TEXT("Each return emits its one shared accent at the original gate"), !Events.IsEmpty()
                && Events.Last().Type == Impact && Events.Last().Side == Strike.Side);
            const EJXRhythmPhase ExpectedPhase = bFirst ? EJXRhythmPhase::BossTurn
                : (Index + 1 == Expected.Strikes.Num() ? EJXRhythmPhase::Won : EJXRhythmPhase::PhraseBreak);
            TestTrue(TEXT("The second impact closes the core and advances the correct phrase"), Battle.GetPhase() == ExpectedPhase
                && !Battle.IsCoreExposed() && Battle.GetCompletedPhraseCount() == (Index + 1) / 2);
            for (const FJXRhythmEvent& Event : Events)
            {
                if (Event.Type == EJXRhythmEvent::ShellImpact || Event.Type == EJXRhythmEvent::CoreImpact) ++ImpactCount;
            }
            GateMask |= 1 << static_cast<uint8>(Strike.Side);
            Events.Reset();
        }
        TestEqual(TEXT("One shared accent per accepted strike"), ImpactCount, Expected.Strikes.Num());
        TestEqual(TEXT("Each song uses all three battle gates"), static_cast<int32>(GateMask), 7);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXRhythmLaterMissTest, "JieXi.Rhythm.Battle.LaterMissAndGateIdentity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXRhythmLaterMissTest::RunTest(const FString& Parameters)
{
    FJXRhythmChart Chart = FJXRhythmChart::ForWorld(EJXRhythmWorld::City);
    Chart.Phrases[1].First.Side = EJXRhythmSide::Left;
    FJXRhythmBattle Battle;
    TArray<FJXRhythmEvent> Events;
    TestTrue(TEXT("The chart permits a different starting gate for the next exchange"), Battle.Start(Chart));
    TestTrue(TEXT("The first exchange completes in two swings"),
        Battle.TryStrike(Chart.TimeAtBeat(7.5), Events) && Battle.TryStrike(Chart.TimeAtBeat(16.0), Events));
    Events.Reset();
    Battle.Update(30.0, Events);
    const TArray<EJXRhythmEvent> Expected = {EJXRhythmEvent::CoreImpact, EJXRhythmEvent::FirstCue,
        EJXRhythmEvent::FirstThrow, EJXRhythmEvent::Miss};
    TestTrue(TEXT("A delayed update preserves the first impact and stops at the next missed turn"),
        EventTypes(Events) == Expected && Battle.GetPhase() == EJXRhythmPhase::Missed
        && Battle.GetPhraseNumber() == 2 && Battle.GetCompletedPhraseCount() == 1);
    TestTrue(TEXT("Events retain their gate and exchange even when processed in one batch"),
        Events.Num() == 4 && Events[0].Side == EJXRhythmSide::Right && Events[0].PhraseNumber == 1
        && Events[1].Side == EJXRhythmSide::Left && Events[1].PhraseNumber == 2);
    TestTrue(TEXT("Retry resets progress to the first authored gate"), Battle.Start(Chart)
        && Battle.GetPhraseNumber() == 1 && Battle.GetCompletedPhraseCount() == 0
        && Battle.GetSide() == Chart.Phrases[0].First.Side);

    Chart.Phrases[1].First.CueBeat = Chart.Phrases[0].Second.ArrivalBeat;
    TestFalse(TEXT("Overlapping exchanges are rejected"), Battle.Start(Chart));
    Chart = FJXRhythmChart::ForWorld(EJXRhythmWorld::Grove);
    Chart.Phrases[0].Second.Side = Chart.Phrases[0].First.Side;
    TestFalse(TEXT("An exchange must change gate after the first strike"), Battle.Start(Chart));
    TestTrue(TEXT("Invalid progression clears the battle"), Battle.GetPhase() == EJXRhythmPhase::Idle
        && Battle.GetPhraseCount() == 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXRhythmInboundFlightTest, "JieXi.Rhythm.Battle.InboundFlight",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXRhythmInboundFlightTest::RunTest(const FString& Parameters)
{
    FJXRhythmChart Chart;
    FJXRhythmBattle Battle;
    TArray<FJXRhythmEvent> Events;
    TestTrue(TEXT("Baseline starts"), Battle.Start(Chart));
    const double OldThrow = Battle.GetThrowTime();
    const double Arrival = Battle.GetArrivalTime();
    Chart.InboundSpeedMultiplier = 1.25;
    TestTrue(TEXT("Speed setting keeps the chart valid"), Battle.Start(Chart));
    TestEqual(TEXT("Arrival stays fixed"), Battle.GetArrivalTime(), Arrival);
    TestEqual(TEXT("25 percent faster covers the same path in 80 percent of the old time"),
        Arrival - Battle.GetThrowTime(), (Arrival - OldThrow) * .8);
    Chart.GatePathCm[0] *= 1.1;
    TestTrue(TEXT("Edited aperture uses its actual flight distance"), Battle.Start(Chart));
    TestTrue(TEXT("Longer flight path is launched earlier at the same speed"),
        FMath::IsNearlyEqual(Arrival - Battle.GetThrowTime(), 2.2));
    Battle.Update(Arrival - .17, Events);
    TestFalse(TEXT("Early edge has not moved"), Battle.CanStrike());
    Battle.Update(Arrival + .20, Events);
    TestTrue(TEXT("Late edge has not moved"), Battle.CanStrike());
    return true;
}

#endif
