#include "JXWallConcert.h"

#if !UE_BUILD_SHIPPING
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "InputKeyEventArgs.h"
#include "JXWallPlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
enum class EExpected { Miss, Good, Perfect };

struct FTimingCase
{
    const TCHAR* Label;
    bool bAttack;
    double PressOffset;
    double ReleaseOffset;
    double EarliestDispatchOffset;
    double Gap;
    EExpected Result;
    bool bDuplicate = false;
};

constexpr double PerfectEdge = .095;
constexpr double GoodEdge = .170;
constexpr double RegularGap = 1.45;
constexpr FTimingCase Cases[] = {
    {TEXT("guard-held-before-window"), false, -.300, .110, -.300, RegularGap, EExpected::Perfect},
    {TEXT("attack-minus-perfect-edge"), true, -PerfectEdge, -.080, -PerfectEdge, RegularGap, EExpected::Perfect},
    {TEXT("attack-plus-perfect-edge"), true, PerfectEdge, .120, PerfectEdge, RegularGap, EExpected::Perfect},
    {TEXT("guard-minus-perfect-edge"), false, -PerfectEdge, -.080, -PerfectEdge, RegularGap, EExpected::Perfect},
    {TEXT("guard-plus-perfect-edge"), false, PerfectEdge, .120, PerfectEdge, RegularGap, EExpected::Perfect},
    {TEXT("attack-minus-good-edge"), true, -GoodEdge, -.155, -GoodEdge, RegularGap, EExpected::Good},
    {TEXT("attack-plus-good-edge"), true, GoodEdge, .194, GoodEdge, RegularGap, EExpected::Good},
    {TEXT("guard-minus-good-edge"), false, -GoodEdge, -.155, -GoodEdge, RegularGap, EExpected::Good},
    {TEXT("guard-plus-good-edge"), false, GoodEdge, .194, GoodEdge, RegularGap, EExpected::Good},
    {TEXT("attack-before-window"), true, -.191, -.183, -.191, RegularGap, EExpected::Miss},
    {TEXT("guard-before-window-released"), false, -.191, -.183, -.191, RegularGap, EExpected::Miss},
    {TEXT("attack-after-window"), true, .191, .210, .191, RegularGap, EExpected::Miss},
    {TEXT("guard-after-window"), false, .191, .210, .191, RegularGap, EExpected::Miss},
    // Deliver the press in the first frame past the Good window, carrying an earlier edge timestamp.
    {TEXT("attack-late-delivery"), true, .120, .135, GoodEdge, RegularGap, EExpected::Good},
    {TEXT("guard-late-delivery"), false, .120, .135, GoodEdge, RegularGap, EExpected::Good},
    {TEXT("dense-attack-duplicate"), true, -.033, -.020, -.033, .48, EExpected::Perfect, true},
    {TEXT("dense-guard"), false, .115, .130, .115, .48, EExpected::Good},
    {TEXT("dense-attack"), true, .125, .140, .125, .48, EExpected::Good},
    {TEXT("dense-guard"), false, -.038, -.020, -.038, .48, EExpected::Perfect},
};

struct FTimingRun
{
    TWeakObjectPtr<AJXWallConcert> Owner;
    double WallStart = 0.0;
    double PreviousPlayhead = 0.0;
    double MaxFrameStep = 0.0;
    float FrameCap = 60.f;
    int32 TrialIndex = 0;
    int32 ExpectedBlocks = 0;
    int32 ExpectedAttacks = 0;
    int32 ExpectedMisses = 0;
    bool bStarted = false;
    bool bPressSent = false;
    bool bReleaseSent = false;
    bool bVerified = false;
    bool bPastBoundaryAttack = false;
    bool bPastBoundaryGuard = false;
};

const TCHAR* GradeText(EExpected Result, bool bAttack)
{
    if (Result == EExpected::Miss) return TEXT("MISS");
    if (Result == EExpected::Perfect) return bAttack ? TEXT("PERFECT") : TEXT("GUARD  /  PERFECT");
    return bAttack ? TEXT("GOOD") : TEXT("GUARD  /  GOOD");
}

// Converts a test's song timestamp to the same platform counter used by a native input event.
bool SendMouseEdge(AJXWallPlayerController& Controller, FKey Key, EInputEvent Type, double PlatformSeconds)
{
    if (!FMath::IsFinite(PlatformSeconds) || PlatformSeconds <= 0.0) return false;
#if PLATFORM_WINDOWS
    const double CounterSeconds = PlatformSeconds - FPlatformTime::GetSecondsTimeOffset();
    if (CounterSeconds <= 0.0) return false;
    const uint64 Timestamp = static_cast<uint64>(FMath::RoundToInt64(CounterSeconds / FPlatformTime::GetSecondsPerCycle64()));
#else
    const uint64 NowCycles = FPlatformTime::Cycles64();
    const double Now = FPlatformTime::Seconds();
    if (PlatformSeconds > Now) return false;
    const uint64 Timestamp = NowCycles - FPlatformTime::SecondsToCycles64(Now - PlatformSeconds);
#endif
    if (Timestamp == 0 || Timestamp > FPlatformTime::Cycles64()) return false;

    FInputKeyEventArgs Event = FInputKeyEventArgs::CreateSimulated(Key, Type, Type == IE_Released ? 0.f : 1.f);
    Event.EventTimestamp = Timestamp;
    Controller.InputKey(Event);
    return true;
}
}
#endif

void AJXWallConcert::RunTimingQA()
{
#if !UE_BUILD_SHIPPING
    if (!bTimingQA) return;
    static FTimingRun Run;
    const double Now = FPlatformTime::Seconds();
    if (Run.Owner.Get() != this)
    {
        Run = {};
        Run.Owner = this;
        Run.WallStart = Now;
        FParse::Value(FCommandLine::Get(), TEXT("JXWallTimingQAFPS="), Run.FrameCap);
        if (!FMath::IsFinite(Run.FrameCap) || Run.FrameCap < 8.f || Run.FrameCap > 120.f) Run.FrameCap = 60.f;
        if (IConsoleVariable* MaxFPS = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS")))
        {
            MaxFPS->Set(Run.FrameCap, ECVF_SetByCode);
        }
    }

    const auto Fail = [](const TCHAR* Reason)
    {
        UE_LOG(LogTemp, Error, TEXT("JX_V62_TIMING RESULT FAIL %s"), Reason);
        FPlatformMisc::RequestExitWithStatus(false, 1);
    };

    if (Now - Run.WallStart > 60.0)
    {
        Fail(TEXT("timed input fixture did not finish"));
        return;
    }

    AJXWallPlayerController* Controller = Cast<AJXWallPlayerController>(GetWorld()->GetFirstPlayerController());
    if (!Controller) return;

    if (!Run.bStarted)
    {
        if (State != EState::Songs || !SelectTrack(0))
        {
            Fail(TEXT("could not open City through the normal song selection"));
            return;
        }
        if (!FMath::IsNearlyEqual(double(PerfectSeconds), PerfectEdge, .000001) ||
            !FMath::IsNearlyEqual(double(GoodSeconds), GoodEdge, .000001))
        {
            Fail(TEXT("expected 95ms Perfect and 170ms Good authored windows"));
            return;
        }

        // Keep the real track, room and playback clock. Only the authored note list is replaced.
        Notes.Reset(UE_ARRAY_COUNT(Cases));
        double Target = 2.40;
        for (int32 CaseIndex = 0; CaseIndex < UE_ARRAY_COUNT(Cases); ++CaseIndex)
        {
            const FTimingCase& Trial = Cases[CaseIndex];
            Notes.Add({Target, Trial.bAttack, CaseIndex % 4, 0.f, .5f});
            Target += Trial.Gap;
        }
        Run.bStarted = true;
        UE_LOG(LogTemp, Display, TEXT("JX_V62_TIMING fixture City notes=%d fps=%.1f lastTarget=%.3f"),
            Notes.Num(), Run.FrameCap, Notes.Last().Time);
        Start();
        return;
    }

    if (State == EState::Loading) return;
    Run.MaxFrameStep = FMath::Max(Run.MaxFrameStep, Playhead - Run.PreviousPlayhead);
    Run.PreviousPlayhead = Playhead;

    if (Run.TrialIndex == UE_ARRAY_COUNT(Cases))
    {
        if (State != EState::Tail && State != EState::Results) return;
        const bool bPass = Run.bPastBoundaryAttack && Run.bPastBoundaryGuard &&
            Blocks == Run.ExpectedBlocks && Attacks == Run.ExpectedAttacks && Misses == Run.ExpectedMisses;
        UE_LOG(LogTemp, Display, TEXT("JX_V62_TIMING RESULT %s fps=%.1f maxFrameStepMs=%.2f notes=%d blocks=%d attacks=%d misses=%d lateAttack=%d lateGuard=%d"),
            bPass ? TEXT("PASS") : TEXT("FAIL"), Run.FrameCap, Run.MaxFrameStep * 1000., Run.TrialIndex,
            Blocks, Attacks, Misses, Run.bPastBoundaryAttack, Run.bPastBoundaryGuard);
        FPlatformMisc::RequestExitWithStatus(false, bPass ? 0 : 1);
        return;
    }

    const FTimingCase& Trial = Cases[Run.TrialIndex];
    const double Target = Notes[Run.TrialIndex].Time;
    const FKey Key = Trial.bAttack ? EKeys::RightMouseButton : EKeys::LeftMouseButton;
    const double Press = Target + Trial.PressOffset;
    const double Release = Target + Trial.ReleaseOffset;

    if (!Run.bPressSent && Playhead > Target + Trial.EarliestDispatchOffset)
    {
        const double PlatformPress = PlatformTimeForSongStamp(Press);
        const int32 QueuedBefore = MouseEdges.Num();
        if (!SendMouseEdge(*Controller, Key, IE_Pressed, PlatformPress)) return;
        Run.bPressSent = true;
        if (Trial.bDuplicate)
        {
            SendMouseEdge(*Controller, Key, IE_DoubleClick, PlatformPress);
            SendMouseEdge(*Controller, Key, IE_Repeat, PlatformPress);
            if (MouseEdges.Num() != QueuedBefore + 1)
            {
                Fail(TEXT("one physical press added multiple edges"));
                return;
            }
        }
        if (Trial.EarliestDispatchOffset == GoodEdge && Trial.PressOffset < GoodEdge)
        {
            if (Trial.bAttack) Run.bPastBoundaryAttack = Playhead > Target + GoodSeconds;
            else Run.bPastBoundaryGuard = Playhead > Target + GoodSeconds;
        }
        UE_LOG(LogTemp, Display, TEXT("JX_V62_TIMING input case=%s target=%.6f press=%.6f offsetMs=%+.3f observed=%.6f delayMs=%.3f"),
            Trial.Label, Target, Press, (Press - Target) * 1000., Playhead, (Playhead - Press) * 1000.);
    }

    if (Run.bPressSent && !Run.bReleaseSent && Playhead > Release)
    {
        if (!SendMouseEdge(*Controller, Key, IE_Released, PlatformTimeForSongStamp(Release))) return;
        Run.bReleaseSent = true;
    }

    if (!Run.bVerified && Index > Run.TrialIndex)
    {
        if (Trial.Result == EExpected::Miss) ++Run.ExpectedMisses;
        else if (Trial.bAttack) ++Run.ExpectedAttacks;
        else ++Run.ExpectedBlocks;

        const TCHAR* Expected = GradeText(Trial.Result, Trial.bAttack);
        const bool bMatches = Index == Run.TrialIndex + 1 && Feedback == Expected &&
            Blocks == Run.ExpectedBlocks && Attacks == Run.ExpectedAttacks && Misses == Run.ExpectedMisses;
        UE_LOG(LogTemp, Display, TEXT("JX_V62_TIMING verdict case=%s target=%.6f press=%.6f expected=%s actual=%s blocks=%d attacks=%d misses=%d"),
            Trial.Label, Target, Press, Expected, *Feedback, Blocks, Attacks, Misses);
        if (!bMatches)
        {
            Fail(TEXT("unexpected grade, missing note or duplicate score"));
            return;
        }
        Run.bVerified = true;
    }

    if (Run.bPressSent && Run.bReleaseSent && Run.bVerified)
    {
        ++Run.TrialIndex;
        Run.bPressSent = Run.bReleaseSent = Run.bVerified = false;
    }
#endif
}
