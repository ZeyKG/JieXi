#include "JXRhythmStage.h"
#include "JXDesktopCharacter.h"
#include "JXPortal.h"
#include "JXSeamlessWorld.h"

#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/AudioComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "InputKeyEventArgs.h"
#include "Misc/CommandLine.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "TimerManager.h"
#include "UnrealClient.h"
#if WITH_EDITOR
#include "Containers/Ticker.h"
#include "Editor.h"
#endif

namespace
{
constexpr int32 GateCount = 3;
constexpr int32 LeftGate = 0;
constexpr int32 CityGate = 1;
constexpr int32 RightGate = 2;
constexpr float GazeSampleSeconds = 0.08f;
constexpr int32 ExpectedPhrases[GateCount] = {5, 5, 5};
constexpr double ExpectedTempos[GateCount] = {84.0, 96.0, 112.0};
struct FExpectedTurn
{
    int32 Gate;
    double Beat;
    double CueBeat;
    double ReferenceFlightBeats = 4.0;
};
constexpr FExpectedTurn ExpectedTurns[GateCount][5][2] = {
    {{{LeftGate, 8., 2.}, {CityGate, 14.5, 10.}}, {{CityGate, 23.5, 17.5, 5.}, {RightGate, 32., 27., 3.}},
        {{RightGate, 41., 36., 3.}, {LeftGate, 48., 43.}}, {{LeftGate, 58.5, 53.}, {CityGate, 66., 60.5}},
        {{CityGate, 73., 68.5, 5.}, {RightGate, 78., 75., 3.}}},
    {{{LeftGate, 7.5, 2.}, {RightGate, 16., 10.5}}, {{RightGate, 23., 18.}, {CityGate, 30.5, 25.5}},
        {{CityGate, 42., 36.5}, {LeftGate, 48., 43.5}}, {{LeftGate, 55.5, 50.5}, {RightGate, 64., 58.5}},
        {{RightGate, 71., 66.}, {CityGate, 80., 74.}}},
    {{{CityGate, 8.5, 2.5}, {RightGate, 16., 10.5}}, {{RightGate, 24.5, 19.}, {LeftGate, 34., 28.}},
        {{LeftGate, 45.5, 39.}, {CityGate, 51., 46.5}}, {{CityGate, 59., 54.}, {RightGate, 68.5, 62.5}},
        {{RightGate, 79.5, 73.5}, {LeftGate, 88., 82.}}}
};

struct FPortalMatchPair
{
    const TCHAR* Name;
    int32 Gate;
    double LateralCm;
    bool bFromDestination = false;
    double DepthCm = -115.;
};

constexpr FPortalMatchPair PortalMatchPairs[] = {
    {TEXT("01-left"), LeftGate, 0.},
    {TEXT("02-center"), CityGate, 0.},
    {TEXT("03-right"), RightGate, 0.},
    {TEXT("04-left-sidestep"), LeftGate, 25.},
    {TEXT("05-left-return"), LeftGate, 0., true, 65.},
    {TEXT("06-left-threshold"), LeftGate, 0., false, -8.},
};

enum class ERhythmSmokeStep : uint8
{
    WaitForStage,
    AwaitAuditionPlayback,
    AwaitAlternateAudition,
    AwaitAuditionEnd,
    AwaitKeyboardWalkReady,
    AwaitKeyboardCrossing,
    AwaitKeyboardWalkStop,
    AwaitFirstStrike,
    AwaitTrackingPause,
    AwaitTrackingRecovery,
    AwaitShellImpact,
    AwaitSecondStrike,
    AwaitCoreImpact,
    AwaitVictoryFeedback,
    AwaitInsideReturnToSelection,
    AwaitProbeConfirmPose,
    AwaitProbeFrozenFrame,
    AwaitProbeMiss,
    AwaitMiss,
    AwaitPortalMatchReady,
    AwaitPortalMatchPortal,
    AwaitPortalMatchReference,
};

struct FRhythmStageSmoke
{
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<AJXRhythmStage> Stage;
    TWeakObjectPtr<APawn> Pawn;
    FTimerHandle Timer;
    ERhythmSmokeStep Step = ERhythmSmokeStep::WaitForStage;
    const UStaticMeshComponent* Ball = nullptr;
    const UAudioComponent* Preview = nullptr;
    const USoundBase* SelectedSound = nullptr;
    int32 SelectedGate = CityGate;
    int32 TraversalGate = CityGate;
    int32 PoseProbeRound = 0;
    int32 BootPoseSamples = 0;
    FVector InitialPosition = FVector::ZeroVector;
    FVector Eye = FVector::ZeroVector;
    FVector BootForward = FVector::ForwardVector;
    FVector InitialGateCenters[GateCount] = {};
    FVector BattleGateCenters[GateCount] = {};
    double BattleGatePaths[GateCount] = {};
    FTransform PoseProbeFrame;
    FRotator PoseProbeView = FRotator::ZeroRotator;
    FVector PausedBallPosition = FVector::ZeroVector;
    double Deadline = 0.0;
    double NextWorldTime = 0.0;
    double PauseMusicTime = 0.0;
    double RecoveryStart = 0.0;
    double OutroTailSeconds = 0.0;
    double InboundObservedStart = -1.0;
    double LastWalkSampleTime = 0.0;
    double LastWalkMusicTime = 0.0;
    FVector WalkStart = FVector::ZeroVector;
    FVector LastWalkPosition = FVector::ZeroVector;
    FTransform WalkCameraRelative;
    FRotator WalkRotation = FRotator::ZeroRotator;
    FKey HeldKey;
    FTransform PawnBeforeMenu;
    FTransform CameraBeforeMenu;
    FRotator ViewBeforeMenu = FRotator::ZeroRotator;
    FString WalkCaptureDirectory;
    TArray<FString> WalkCaptureFiles;
    TWeakObjectPtr<AJXPortal> PortalMatchGate;
    FString PortalMatchDirectory;
    FString PendingPortalMatchFile;
    FMinimalViewInfo PortalMatchView;
    FTransform PortalMatchGateTransform;
    int32 PortalMatchPair = 0;
    int32 PortalMatchSavedFrames = 0;
    bool bPortalMatchHiddenAperture = false;
    int32 WalkPreviousCrossings = 0;
    bool bNativeWalkContinuous = true;
    bool bWalkingIntoDestination = false;
    bool bWalkGates = false;
    bool bFullInside = false;
    bool bCaptureWalk = false;
    bool bProbeConfirmPose = false;
    bool bPortalMatch = false;
    bool bGatePathsCaptured = false;
    bool bApproachCaptured = false;
    bool bExerciseCrossingsDone = false;
    bool bPassed = true;
    bool bSyntheticXRBoot = false;
    bool bTestedTrackingPause = false;
    bool bObservedFirstCue = false;
    uint8 HitGates = 0;
    bool bObservedSecondCue = false;
    bool bObservedThreeBossViews = false;

    void Check(bool bCondition, const TCHAR* Description)
    {
        bPassed &= bCondition;
        UE_LOG(LogTemp, Display, TEXT("JX_RHYTHM_STAGE %s %s"), bCondition ? TEXT("PASS") : TEXT("FAIL"), Description);
    }

    void Finish()
    {
        RestorePortalMatchAperture();
        UWorld* ActiveWorld = World.Get();
        if (ActiveWorld)
        {
            ReleaseHeldKey(*ActiveWorld);
            ActiveWorld->GetTimerManager().ClearTimer(Timer);
        }
        if (bCaptureWalk && bPassed)
        {
            bool bCapturedAllFrames = WalkCaptureFiles.Num() == 3;
            for (const FString& Filename : WalkCaptureFiles)
                bCapturedAllFrames &= IFileManager::Get().FileSize(*Filename) > 0;
            Check(bCapturedAllFrames, TEXT("native approach, entered and exited frames are present"));
        }
        if (bPortalMatch)
        {
            Check(PortalMatchSavedFrames == 2 * UE_ARRAY_COUNT(PortalMatchPairs),
                TEXT("all five same-camera portal and direct-reference PNG pairs are present"));
            UE_LOG(LogTemp, Display, TEXT("JX_PORTAL_MATCH RESULT %s frames=%d directory=%s"),
                bPassed ? TEXT("PASS") : TEXT("FAIL"), PortalMatchSavedFrames, *PortalMatchDirectory);
        }

        const uint8 Status = bPassed ? 0 : 1;
        UE_LOG(LogTemp, Display, TEXT("JX_RHYTHM_STAGE RESULT %s"), bPassed ? TEXT("PASS") : TEXT("FAIL"));
#if WITH_EDITOR
        if (ActiveWorld && ActiveWorld->WorldType == EWorldType::PIE && GEditor)
        {
            GEditor->RequestEndPlayMap();
            FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Status](float)
            {
                FPlatformMisc::RequestExitWithStatus(false, Status);
                return false;
            }), 1.0f);
            return;
        }
#endif
        FPlatformMisc::RequestExitWithStatus(false, Status);
    }

    void SetStep(ERhythmSmokeStep NextStep, double MaxSeconds)
    {
        Step = NextStep;
        Deadline = FPlatformTime::Seconds() + MaxSeconds;
    }

    void ReleaseHeldKey(UWorld& ActiveWorld)
    {
        if (!HeldKey.IsValid()) return;
        if (APlayerController* Controller = ActiveWorld.GetFirstPlayerController())
            Controller->InputKey(FInputKeyEventArgs::CreateSimulated(HeldKey, IE_Released, 0.f));
        HeldKey = FKey();
    }

    void SampleGate(AJXRhythmStage& ActiveStage, int32 Gate)
    {
        const FVector Direction = (ActiveStage.GetGateCenter(Gate) - Eye).GetSafeNormal();
        ActiveStage.UpdateGaze(Eye, Direction, GazeSampleSeconds);
    }

    void DwellAtGate(AJXRhythmStage& ActiveStage, int32 Gate)
    {
        for (int32 Sample = 0; Sample < 6; ++Sample)
        {
            SampleGate(ActiveStage, Gate);
        }
    }

    int32 AlternateGate() const
    {
        return (SelectedGate + 1) % GateCount;
    }

    void DriveCalibration(AJXRhythmStage& ActiveStage, APlayerController& Controller)
    {
        const TActorIterator<AJXSeamlessWorld> Streaming(ActiveStage.GetWorld());
        if (!Streaming || !Streaming->IsReady()) return;

        const double Now = ActiveStage.GetWorld()->GetTimeSeconds();
        if (Now < NextWorldTime) return;
        NextWorldTime = Now + 0.05;
        FRotator ViewRotation;
        Controller.GetPlayerViewPoint(Eye, ViewRotation);
        BootForward = ViewRotation.Vector();

        constexpr int32 NoHandSampleCount = 14;
        constexpr int32 MovingSampleCount = 8;
        const bool bHandsVisible = BootPoseSamples >= NoHandSampleCount;
        const bool bMoving = bHandsVisible && BootPoseSamples < NoHandSampleCount + MovingSampleCount;
        const double Yaw = bMoving ? (BootPoseSamples % 2 == 0 ? -18.0 : 18.0) : 0.0;
        // Sample gaze in the same order as the XR pawn. Only the right hand is visible during boot.
        ActiveStage.UpdateXRPose(Eye, BootForward.RotateAngleAxis(Yaw, FVector::UpVector), 0.08f);
        SamplePinches(ActiveStage, false, false, false, bHandsVisible);
        ++BootPoseSamples;
        if (BootPoseSamples == NoHandSampleCount)
        {
            Check(!ActiveStage.IsReady(), TEXT("calibration waits for a hand without controller tracking"));
        }
        if (BootPoseSamples == NoHandSampleCount + MovingSampleCount)
        {
            Check(!ActiveStage.IsReady(), TEXT("calibration waits until head yaw settles"));
        }
    }

    void ExerciseSelection(AJXRhythmStage& ActiveStage, APlayerController& Controller, APawn& PlayerPawn)
    {
        Pawn = &PlayerPawn;
        InitialPosition = PlayerPawn.GetActorLocation();
        FRotator ViewRotation;
        Controller.GetPlayerViewPoint(Eye, ViewRotation);
        BootForward = ViewRotation.Vector();
        for (int32 Gate = 0; Gate < GateCount; ++Gate)
        {
            InitialGateCenters[Gate] = ActiveStage.GetGateCenter(Gate);
        }
        if (bSyntheticXRBoot)
        {
            Check(BootPoseSamples > 22, TEXT("stable head and one open hand calibrate without a controller"));
            const FVector Forward = BootForward.GetSafeNormal2D();
            const FVector Right = FVector::CrossProduct(FVector::UpVector, Forward);
            Check(FVector::DotProduct(InitialGateCenters[LeftGate] - Eye, Right) < -10.0
                && FMath::Abs(FVector::DotProduct(InitialGateCenters[CityGate] - Eye, Right)) < 10.0
                && FVector::DotProduct(InitialGateCenters[RightGate] - Eye, Right) > 10.0,
                TEXT("three calibrated gates remain in left, center, and right order"));
        }

        Preview = ActiveStage.GetPreviewAudioComponent();
        if (bProbeConfirmPose)
        {
            PrepareConfirmPoseProbe(*ActiveStage.GetWorld());
            return;
        }
        if (bWalkGates)
            Check(!ActiveStage.CanDesktopWalk() && !ActiveStage.IsInRhythmDestination(),
                TEXT("song selection still uses the hub and does not activate walking"));
        bool bSweepStayedQuiet = Preview != nullptr;
        for (int32 Gate = 0; Gate < GateCount; ++Gate)
        {
            SampleGate(ActiveStage, Gate);
            bSweepStayedQuiet &= ActiveStage.GetPreviewIndex() == INDEX_NONE && Preview && !Preview->IsPlaying();
        }
        Check(bSweepStayedQuiet, TEXT("fast sweep of all three gates leaves preview and audio inactive"));
        ActiveStage.Confirm();
        Check(ActiveStage.GetSelectedIndex() == INDEX_NONE, TEXT("confirmation during a sweep does not select a world"));

        DwellAtGate(ActiveStage, SelectedGate);
        SelectedSound = Preview ? Preview->Sound.Get() : nullptr;
        if (bPortalMatch)
        {
            Check(ActiveStage.GetPreviewIndex() == SelectedGate,
                TEXT("target gate dwell opens the selected preview in the visual fixture"));
            NextWorldTime = ActiveStage.GetWorld()->GetTimeSeconds() + .2;
            SetStep(ERhythmSmokeStep::AwaitAuditionEnd, 15.0);
            return;
        }
        Check(ActiveStage.GetPreviewIndex() == SelectedGate && SelectedSound && Preview->IsPlaying(),
            TEXT("target gate dwell opens its preview and starts its audition"));
        if (bCaptureWalk)
        {
            // Keep the capture pass focused on the recorded world. The regular suite checks audition switching.
            NextWorldTime = ActiveStage.GetWorld()->GetTimeSeconds() + 3.6;
            SetStep(ERhythmSmokeStep::AwaitAuditionEnd, 15.0);
            return;
        }
        NextWorldTime = ActiveStage.GetWorld()->GetTimeSeconds() + 0.25;
        SetStep(ERhythmSmokeStep::AwaitAuditionPlayback, 15.0);
    }

    void ExerciseAuditionSwitch(AJXRhythmStage& ActiveStage)
    {
        Check(Preview && Preview->IsPlaying(), TEXT("audition continues across game frames"));
        SampleGate(ActiveStage, AlternateGate());
        Check(ActiveStage.GetPreviewIndex() == INDEX_NONE && Preview && !Preview->IsPlaying(),
            TEXT("leaving the target gate stops its audition before another can start"));

        DwellAtGate(ActiveStage, AlternateGate());
        Check(ActiveStage.GetPreviewIndex() == AlternateGate() && Preview && Preview->IsPlaying()
            && Preview->Sound && Preview->Sound.Get() != SelectedSound,
            TEXT("dwelling at a second gate starts its distinct track"));
        NextWorldTime = ActiveStage.GetWorld()->GetTimeSeconds() + 0.25;
        SetStep(ERhythmSmokeStep::AwaitAlternateAudition, 15.0);
    }

    void ResumeSelectedAudition(AJXRhythmStage& ActiveStage)
    {
        Check(Preview && Preview->IsPlaying() && Preview->Sound.Get() != SelectedSound,
            TEXT("the second gate's audition continues across game frames"));
        SampleGate(ActiveStage, SelectedGate);
        Check(ActiveStage.GetPreviewIndex() == INDEX_NONE && Preview && !Preview->IsPlaying(),
            TEXT("leaving the second gate stops its audition before restarting the first"));
        DwellAtGate(ActiveStage, SelectedGate);
        Check(Preview && ActiveStage.GetPreviewAudioComponent() == Preview && Preview->IsPlaying()
            && Preview->Sound.Get() == SelectedSound, TEXT("the target gate reuses the audition component and correct track"));
        NextWorldTime = ActiveStage.GetWorld()->GetTimeSeconds() + 3.6;
        SetStep(ERhythmSmokeStep::AwaitAuditionEnd, 15.0);
    }

    void StartEncounter(AJXRhythmStage& ActiveStage)
    {
        Check(Preview && !Preview->IsPlaying(), TEXT("short target audition ends without confirmation"));
        SampleGate(ActiveStage, AlternateGate());
        DwellAtGate(ActiveStage, SelectedGate);
        ActiveStage.SetTrackingRequiredForRound(!bPortalMatch);
        const APlayerController* Controller = ActiveStage.GetWorld()->GetFirstPlayerController();
        const AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(Pawn.Get());
        const FVector ConfirmedEye = Player && Player->Camera ? Player->Camera->GetComponentLocation() : Eye;
        const FVector ConfirmedHeading = Controller ? Controller->GetControlRotation().Vector() : BootForward;
        SamplePinches(ActiveStage, false, false, true, false);
        SamplePinches(ActiveStage, true, false, true, false);
        SamplePinches(ActiveStage, false, false, true, false);
        Check(ActiveStage.GetSelectedIndex() == SelectedGate && ActiveStage.GetPreviewIndex() == INDEX_NONE
            && Preview && !Preview->IsPlaying(), TEXT("releasing one pinch selects the target world and stops its audition"));

        Ball = ActiveStage.GetBall();
        Check(Ball != nullptr, TEXT("the encounter owns a persistent ball component"));
        CaptureBattleGatePlacement(ActiveStage, ConfirmedEye, ConfirmedHeading);
        if (bPortalMatch) SetStep(ERhythmSmokeStep::AwaitPortalMatchReady, 65.0);
        else SetStep(bWalkGates ? ERhythmSmokeStep::AwaitKeyboardWalkReady : ERhythmSmokeStep::AwaitFirstStrike, 65.0);
    }

    void CaptureBattleGatePlacement(const AJXRhythmStage& ActiveStage, const FVector& ExpectedEye, const FVector& ExpectedHeading)
    {
        const FVector Forward = ExpectedHeading.GetSafeNormal2D();
        const FVector Right = FVector::CrossProduct(FVector::UpVector, Forward);
        const FVector Directions[GateCount] = {-Right, Forward, Right};
        const FTransform Frame = ActiveStage.GetBattleFrame();
        const bool bFrameAnchored = FVector::Dist2D(Frame.GetLocation(), ExpectedEye) <= .5
            && Frame.GetLocation().Z < ExpectedEye.Z - 1.
            && Frame.GetRotation().Equals(Forward.Rotation().Quaternion(), .001);
        bool bExactCardinal = true;
        for (int32 Gate = 0; Gate < GateCount; ++Gate)
        {
            BattleGateCenters[Gate] = ActiveStage.GetGateCenter(Gate);
            const FVector Offset = BattleGateCenters[Gate] - ExpectedEye;
            bExactCardinal &= (FVector(Offset.X, Offset.Y, 0.) - Directions[Gate] * 140.).Size() <= .5;
        }
        UE_LOG(LogTemp, Display, TEXT("JX_RHYTHM_STAGE battle frame song=%d expected_eye=%s expected_yaw=%.2f ground=%s actual_yaw=%.2f"),
            SelectedGate, *ExpectedEye.ToCompactString(), Forward.Rotation().Yaw, *Frame.GetLocation().ToCompactString(),
            Frame.Rotator().Yaw);
        Check(bFrameAnchored && bExactCardinal,
            TEXT("battle anchors are exactly left, front and right at 140 cm from the confirmed floor and yaw"));
    }

    void CaptureGatePaths(const AJXRhythmStage& ActiveStage)
    {
        bool bPathsReady = true;
        for (int32 Gate = 0; Gate < GateCount; ++Gate)
        {
            BattleGatePaths[Gate] = ActiveStage.GetGatePathCm(static_cast<EJXRhythmSide>(Gate));
            bPathsReady &= FMath::IsFinite(BattleGatePaths[Gate]) && BattleGatePaths[Gate] > 0.0;
        }
        Check(bPathsReady, TEXT("the ready boss supplies all three chart route lengths"));
        bGatePathsCaptured = true;
    }

    void PrepareConfirmPoseProbe(UWorld& ActiveWorld)
    {
        APlayerController* Controller = ActiveWorld.GetFirstPlayerController();
        APawn* Player = Pawn.Get();
        if (!Controller || !Player)
        {
            Check(false, TEXT("pose probe has a live desktop pawn and view"));
            Finish();
            return;
        }

        const FVector Offset = PoseProbeRound == 0 ? FVector(62., -38., 0.) : FVector(-55., 71., 0.);
        Check(Player->SetActorLocation(InitialPosition + Offset, false, nullptr, ETeleportType::TeleportPhysics),
            TEXT("the pose fixture offsets its pawn before song confirmation"));
        PoseProbeView = FRotator(0., PoseProbeRound == 0 ? 47. : -63., 0.);
        Controller->SetControlRotation(PoseProbeView);
        NextWorldTime = ActiveWorld.GetTimeSeconds() + .1;
        SetStep(ERhythmSmokeStep::AwaitProbeConfirmPose, 5.);
    }

    void ConfirmPoseProbe(UWorld& ActiveWorld, AJXRhythmStage& ActiveStage)
    {
        APlayerController* Controller = ActiveWorld.GetFirstPlayerController();
        const AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(Pawn.Get());
        if (!Controller || !Player || !Player->Camera)
        {
            Check(false, TEXT("pose probe kept the original desktop pawn and view"));
            Finish();
            return;
        }

        Eye = Player->Camera->GetComponentLocation();
        Check(FVector::Dist2D(InitialPosition, Player->GetActorLocation()) > 50.
            && Controller->GetControlRotation().Equals(PoseProbeView, .1),
            TEXT("the actual desktop view has the requested nonzero yaw and horizontal offset"));
        DwellAtGate(ActiveStage, SelectedGate);
        SamplePinches(ActiveStage, false, false, true, false);
        SamplePinches(ActiveStage, true, false, true, false);
        SamplePinches(ActiveStage, false, false, true, false);
        Check(ActiveStage.GetSelectedIndex() == SelectedGate && Preview && !Preview->IsPlaying(),
            TEXT("the pose probe confirms its requested song from the offset desktop view"));
        Ball = ActiveStage.GetBall();
        CaptureBattleGatePlacement(ActiveStage, Eye, PoseProbeView.Vector());
        PoseProbeFrame = ActiveStage.GetBattleFrame();
        Controller->SetControlRotation(PoseProbeView + FRotator(0., 77., 0.));
        SetStep(ERhythmSmokeStep::AwaitProbeFrozenFrame, 60.);
    }

    bool AreBattleGatesFixed(const AJXRhythmStage& ActiveStage) const
    {
        for (int32 Gate = 0; Gate < GateCount; ++Gate)
            if (!BattleGateCenters[Gate].Equals(ActiveStage.GetGateCenter(Gate), .05)) return false;
        return true;
    }

    bool IsTimeToWalkIntoFlight(const AJXRhythmStage& ActiveStage) const
    {
        const AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(Pawn.Get());
        if (!Player) return true;
        const UCharacterMovementComponent* Movement = Player->GetCharacterMovement();
        if (!Movement) return true;

        const double Distance = FVector::Dist2D(Player->GetActorLocation(), BattleGateCenters[TraversalGate]) + 8.;
        const double Speed = FMath::Max(1., static_cast<double>(Movement->MaxWalkSpeed));
        const double Acceleration = FMath::Max(1., static_cast<double>(Movement->GetMaxAcceleration()));
        const double AccelerationDistance = FMath::Square(Speed) / (2. * Acceleration);
        const double TravelSeconds = Distance <= AccelerationDistance
            ? FMath::Sqrt(2. * Distance / Acceleration)
            : Speed / Acceleration + (Distance - AccelerationDistance) / Speed;
        const FJXRhythmBattle& Battle = ActiveStage.GetBattle();
        const double Throw = Battle.GetThrowTime();
        const double Flight = Battle.GetArrivalTime() - Throw;
        const double CrossingTime = Throw + FMath::Min(.30, Flight * .36);
        return ActiveStage.GetMusicTime() >= CrossingTime - TravelSeconds - .03;
    }

    void RequestWalkFrame(const TCHAR* Basename)
    {
        if (FScreenshotRequest::IsScreenshotRequested())
        {
            Check(false, TEXT("the previous native screenshot finished before the next crossing frame"));
            return;
        }
        if (WalkCaptureDirectory.IsEmpty())
        {
            WalkCaptureDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(),
                TEXT("ContinuousGatesQA/CityWalkFramesGame"), FGuid::NewGuid().ToString(EGuidFormats::Digits)));
            if (!IFileManager::Get().MakeDirectory(*WalkCaptureDirectory, true))
            {
                Check(false, TEXT("native screenshot folder can be created in project Saved"));
                return;
            }
        }

        const FString Filename = FPaths::Combine(WalkCaptureDirectory, Basename);
        WalkCaptureFiles.Add(Filename);
        FScreenshotRequest::RequestScreenshot(Filename, false, false);
        UE_LOG(LogTemp, Display, TEXT("JX_RHYTHM_STAGE native screenshot queued %s"), *Filename);
    }

    void StartKeyboardWalk(UWorld& ActiveWorld, AJXRhythmStage& ActiveStage, bool bEnter)
    {
        APlayerController* Controller = ActiveWorld.GetFirstPlayerController();
        const AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(Pawn.Get());
        if (!Controller || !Player || !Player->Camera)
        {
            Check(false, TEXT("native keyboard traversal has a controlled desktop pawn and camera"));
            Finish();
            return;
        }

        if (bEnter)
        {
            const FVector TowardGate = (BattleGateCenters[TraversalGate] - Eye).GetSafeNormal2D();
            WalkRotation = TowardGate.Rotation();
            Controller->SetControlRotation(WalkRotation);
        }
        bWalkingIntoDestination = bEnter;
        WalkCameraRelative = Player->Camera->GetRelativeTransform();
        WalkStart = LastWalkPosition = Player->GetActorLocation();
        LastWalkSampleTime = ActiveWorld.GetTimeSeconds();
        LastWalkMusicTime = ActiveStage.GetMusicTime();
        WalkPreviousCrossings = ActiveStage.GetGateCrossingCount();
        bNativeWalkContinuous = true;
        HeldKey = bEnter ? EKeys::W : EKeys::S;
        Controller->InputKey(FInputKeyEventArgs::CreateSimulated(HeldKey, IE_Pressed, 1.f));
        SetStep(ERhythmSmokeStep::AwaitKeyboardCrossing, 3.0);
    }

    void TestKeyboardCrossing(UWorld& ActiveWorld, AJXRhythmStage& ActiveStage)
    {
        APlayerController* Controller = ActiveWorld.GetFirstPlayerController();
        const AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(Pawn.Get());
        if (!Controller || !Player || !Player->Camera)
        {
            Check(false, TEXT("native keyboard traversal kept its desktop pawn and camera"));
            Finish();
            return;
        }

        const double Now = ActiveWorld.GetTimeSeconds();
        const double MusicTime = ActiveStage.GetMusicTime();
        const FVector Location = Player->GetActorLocation();
        const double LocomotionAllowance = Player->GetCharacterMovement()->MaxWalkSpeed
            * FMath::Max(Now - LastWalkSampleTime, .01) + 6.;
        bNativeWalkContinuous &= FVector::Dist(Location, LastWalkPosition) <= LocomotionAllowance
            && Controller->GetControlRotation().Equals(WalkRotation, .25)
            && Player->Camera->GetRelativeLocation().Equals(WalkCameraRelative.GetLocation(), .01)
            && MusicTime + .03 >= LastWalkMusicTime;
        LastWalkPosition = Location;
        LastWalkSampleTime = Now;
        LastWalkMusicTime = MusicTime;
        const double Displacement = FVector::Dist2D(WalkStart, Location);
        if (bCaptureWalk && bWalkingIntoDestination && !bApproachCaptured
            && !ActiveStage.IsInRhythmDestination() && Displacement >= 105.)
        {
            bApproachCaptured = true;
            RequestWalkFrame(TEXT("01-Approach.png"));
        }
        if (ActiveStage.IsInRhythmDestination() != bWalkingIntoDestination) return;

        ReleaseHeldKey(ActiveWorld);
        if (bCaptureWalk)
            RequestWalkFrame(bWalkingIntoDestination ? TEXT("02-Entered.png") : TEXT("03-Exited.png"));
        UE_LOG(LogTemp, Display, TEXT("JX_RHYTHM_STAGE keyboard song=%d gate=%d inside=%d walked=%.1fcm crossings=%d music=%.3f"),
            SelectedGate, TraversalGate, bWalkingIntoDestination, Displacement, ActiveStage.GetGateCrossingCount(), MusicTime);
        Check(bNativeWalkContinuous && Displacement > (bWalkingIntoDestination ? 120. : 8.)
            && Controller->GetPawn() == Player && ActiveStage.GetGateCrossingCount() == WalkPreviousCrossings + 1
            && ActiveStage.GetBall() == Ball && AreBattleGatesFixed(ActiveStage),
            bWalkingIntoDestination
                ? TEXT("native W input enters the world with continuous pawn, camera and music")
                : TEXT("native S input returns to the hub with continuous pawn, camera and music"));
        if (bWalkingIntoDestination)
        {
            Check(ActiveStage.GetBattle().GetPhase() == EJXRhythmPhase::FirstInbound
                && ActiveStage.GetBattle().IsBallVisible() && ActiveStage.GetStrikeCount() == 0
                && ActiveStage.GetAccentCount() == 0,
                TEXT("the native layer transition preserves a live inbound ball before the first strike"));
            TestFixedEyeHeading(*Controller, *Player, ActiveStage);
        }
        SetStep(ERhythmSmokeStep::AwaitKeyboardWalkStop, 2.0);
    }

    void TestFixedEyeHeading(const APlayerController& Controller, const AJXDesktopCharacter& Player, AJXRhythmStage& ActiveStage)
    {
        const FTransform PawnBefore = Player.GetActorTransform();
        const FTransform CameraBefore = Player.Camera->GetComponentTransform();
        const FRotator ViewBefore = Controller.GetControlRotation();
        const bool bInsideBefore = ActiveStage.IsInRhythmDestination();
        const int32 CrossingsBefore = ActiveStage.GetGateCrossingCount();
        const FVector Forward = Player.Camera->GetForwardVector().GetSafeNormal2D();
        constexpr double HeadAngles[] = {90., -90., 180., 0.};
        for (const double Angle : HeadAngles)
            ActiveStage.SampleDesktopTraversal(CameraBefore.GetLocation(), Forward.RotateAngleAxis(Angle, FVector::UpVector));

        Check(ActiveStage.GetGateCrossingCount() == CrossingsBefore && ActiveStage.IsInRhythmDestination() == bInsideBefore
            && Controller.GetPawn() == &Player && Player.GetActorTransform().Equals(PawnBefore, .01)
            && Player.Camera->GetComponentTransform().Equals(CameraBefore, .01)
            && Controller.GetControlRotation().Equals(ViewBefore, .01),
            bInsideBefore ? TEXT("heading-only samples at a fixed eye do not cross back from the destination")
                          : TEXT("heading-only samples at a fixed eye do not enter from the hub"));
    }

    void StartInsideReturnToSelection(UWorld& ActiveWorld, const AJXRhythmStage& ActiveStage)
    {
        APlayerController* Controller = ActiveWorld.GetFirstPlayerController();
        const AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(Pawn.Get());
        if (!Controller || !Player || !Player->Camera)
        {
            Check(false, TEXT("keyboard return has a controlled desktop pawn and camera"));
            Finish();
            return;
        }

        Check(ActiveStage.IsInRhythmDestination(), TEXT("keyboard return starts inside after the full victory outro"));
        PawnBeforeMenu = Player->GetActorTransform();
        CameraBeforeMenu = Player->Camera->GetComponentTransform();
        ViewBeforeMenu = Controller->GetControlRotation();
        HeldKey = EKeys::R;
        Controller->InputKey(FInputKeyEventArgs::CreateSimulated(HeldKey, IE_Pressed, 1.f));
        SetStep(ERhythmSmokeStep::AwaitInsideReturnToSelection, 5.);
    }

    void VerifyInsideReturnToSelection(UWorld& ActiveWorld, const AJXRhythmStage& ActiveStage)
    {
        if (ActiveStage.GetSelectedIndex() != INDEX_NONE) return;

        ReleaseHeldKey(ActiveWorld);
        const APlayerController* Controller = ActiveWorld.GetFirstPlayerController();
        const AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(Pawn.Get());
        Check(Controller && Player && Player->Camera && Controller->GetPawn() == Player
            && Player->GetActorTransform().Equals(PawnBeforeMenu, .01)
            && Player->Camera->GetComponentTransform().Equals(CameraBeforeMenu, .01)
            && Controller->GetControlRotation().Equals(ViewBeforeMenu, .01),
            TEXT("native R returns from inside without moving the player, camera or view"));
        Check(!ActiveStage.IsInRhythmDestination() && !ActiveStage.CanDesktopWalk()
            && ActiveStage.GetPreviewIndex() == INDEX_NONE && ActiveStage.GetBattle().GetPhase() == EJXRhythmPhase::Idle
            && ActiveStage.GetMusicTime() == 0. && ActiveStage.GetGateCrossingCount() == 2 * GateCount + 1
            && ActiveStage.GetBall() == Ball && Preview && !Preview->IsPlaying(),
            TEXT("native R restores quiet hub selection without a physical crossing or a replacement ball"));
        CheckGatePlacement(ActiveStage);
        Finish();
    }

    void SampleGatePath(AJXRhythmStage& ActiveStage, int32 Gate, bool bEnter, double OffCenter = 0.0)
    {
        const FVector Center = BattleGateCenters[Gate];
        const FVector Outward = (Center - Eye).GetSafeNormal2D();
        const FVector AlongFrame = FVector::CrossProduct(FVector::UpVector, Outward);
        const FVector PathCenter = FVector(Center.X, Center.Y, Eye.Z) + AlongFrame * OffCenter;
        const FVector WalkingDirection = Outward * (bEnter ? 1. : -1.);
        for (int32 StepDistance = -36; StepDistance <= 36; StepDistance += 12)
            ActiveStage.SampleDesktopTraversal(PathCenter + WalkingDirection * StepDistance, WalkingDirection);
    }

    void RestorePortalMatchAperture()
    {
        if (bPortalMatchHiddenAperture)
        {
            if (AJXPortal* Gate = PortalMatchGate.Get(); Gate && Gate->DoorVisual)
                Gate->DoorVisual->SetVisibility(true);
            bPortalMatchHiddenAperture = false;
        }
    }

    bool SetPortalMatchLayer(AJXRhythmStage& ActiveStage, const FPortalMatchPair& Pair,
        const FVector& ViewEye, const FVector& Forward, bool bDestination)
    {
        const int32 Before = ActiveStage.GetGateCrossingCount();
        const bool bNeedsCrossing = ActiveStage.IsInRhythmDestination() != bDestination;
        // A simulated tracking discontinuity over 75 cm re-seeds all door sensors without moving the camera.
        const FVector ResetEye = ViewEye + FVector(0., 0., 150.);
        ActiveStage.SampleDesktopTraversal(ResetEye, Forward);
        if (bNeedsCrossing)
        {
            SampleGatePath(ActiveStage, Pair.Gate, bDestination, Pair.LateralCm);
            ActiveStage.SampleDesktopTraversal(ResetEye, Forward);
        }
        ActiveStage.SampleDesktopTraversal(ViewEye, Forward);
        const bool bLayerChangedAsExpected = ActiveStage.IsInRhythmDestination() == bDestination
            && ActiveStage.GetGateCrossingCount() == Before + (bNeedsCrossing ? 1 : 0);
        Check(bLayerChangedAsExpected, TEXT("the visual fixture reaches the requested layer without an extra crossing"));
        return bLayerChangedAsExpected;
    }

    void PreparePortalMatchPair(UWorld& ActiveWorld, AJXRhythmStage& ActiveStage)
    {
        APlayerController* Controller = ActiveWorld.GetFirstPlayerController();
        AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(Pawn.Get());
        const FPortalMatchPair& Pair = PortalMatchPairs[PortalMatchPair];
        const FVector Center = ActiveStage.GetGateCenter(Pair.Gate);
        PortalMatchGate.Reset();
        for (TActorIterator<AJXPortal> It(&ActiveWorld); It; ++It)
        {
            if (!It->IsHidden() && It->DoorVisual && It->GetActorLocation().Equals(Center, .01))
            {
                PortalMatchGate = *It;
                break;
            }
        }
        AJXPortal* Gate = PortalMatchGate.Get();
        if (!Controller || !Controller->PlayerCameraManager || !Player || !Player->Camera
            || !Gate || !Gate->DoorVisual->IsVisible())
        {
            Check(false, TEXT("the visual fixture has a desktop viewport camera and visible battle aperture"));
            Finish();
            return;
        }

        const FVector Outward = (Center - ActiveStage.GetBattleFrame().GetLocation()).GetSafeNormal2D();
        const FVector Tangent = FVector::CrossProduct(FVector::UpVector, Outward);
        const FVector StartingEye = Player->Camera->GetComponentLocation();
        const FVector TargetEye = FVector(Center.X, Center.Y, StartingEye.Z) + Tangent * Pair.LateralCm
            + Outward * Pair.DepthCm;
        FRotator Heading = (Outward * (Pair.bFromDestination ? -1. : 1.)).Rotation();
        Heading.Pitch = -8.;
        Player->GetCharacterMovement()->StopMovementImmediately();
        const bool bEyePositioned = Player->SetActorLocation(Player->GetActorLocation() + TargetEye - StartingEye,
            false, nullptr, ETeleportType::TeleportPhysics);
        Controller->SetControlRotation(Heading);
        if (!bEyePositioned || !SetPortalMatchLayer(ActiveStage, Pair, TargetEye, Heading.Vector(), Pair.bFromDestination))
        {
            Check(false, TEXT("the visual fixture can position the camera and opening for its next pair"));
            Finish();
            return;
        }

        PortalMatchGateTransform = Gate->GetActorTransform();
        NextWorldTime = ActiveWorld.GetTimeSeconds() + .24;
        SetStep(ERhythmSmokeStep::AwaitPortalMatchPortal, 15.0);
    }

    void CapturePortalMatchFrame(UWorld& ActiveWorld, AJXRhythmStage& ActiveStage, bool bReference)
    {
        if (ActiveWorld.GetTimeSeconds() < NextWorldTime || FScreenshotRequest::IsScreenshotRequested()) return;
        const APlayerController* Controller = ActiveWorld.GetFirstPlayerController();
        constexpr double PoseTolerance = .001;
        AJXPortal* Gate = PortalMatchGate.Get();
        if (!Controller || !Controller->PlayerCameraManager || !Gate || !Gate->DoorVisual)
        {
            Check(false, TEXT("the camera and aperture survive until the screenshot"));
            Finish();
            return;
        }
        const FPortalMatchPair& Pair = PortalMatchPairs[PortalMatchPair];
        const FMinimalViewInfo& View = Controller->PlayerCameraManager->GetCameraCacheView();
        const FVector Outward = (Gate->GetActorLocation() - ActiveStage.GetBattleFrame().GetLocation()).GetSafeNormal2D();
        const double Depth = FVector::DotProduct(View.Location - Gate->GetActorLocation(), Outward);
        const double Lateral = FVector::DotProduct(View.Location - Gate->GetActorLocation(),
            FVector::CrossProduct(FVector::UpVector, Outward));
        const bool bDestination = Pair.bFromDestination != bReference;
        const bool bFrameIsReady = ActiveStage.IsInRhythmDestination() == bDestination
            && Gate->DoorVisual->IsVisible() != bReference && FMath::Abs(Depth - Pair.DepthCm) < .1
            && FMath::Abs(Lateral - Pair.LateralCm) < .1 && Gate->GetActorTransform().Equals(PortalMatchGateTransform, PoseTolerance);
        const bool bIdenticalView = !bReference || (View.Location.Equals(PortalMatchView.Location, PoseTolerance)
            && View.Rotation.Equals(PortalMatchView.Rotation, PoseTolerance)
            && FMath::IsNearlyEqual(View.FOV, PortalMatchView.FOV, .001f)
            && FMath::IsNearlyEqual(View.AspectRatio, PortalMatchView.AspectRatio, .001f));
        Check(bFrameIsReady && bIdenticalView,
            TEXT("the paired frames retain the same camera, FOV and doorway actor while switching world layers"));
        if (!bFrameIsReady || !bIdenticalView)
        {
            Finish();
            return;
        }
        if (!bReference) PortalMatchView = View;

        PendingPortalMatchFile = FPaths::Combine(PortalMatchDirectory, FString::Printf(TEXT("%s-%s.png"), Pair.Name,
            bReference ? TEXT("direct") : TEXT("portal")));
        if (IFileManager::Get().FileExists(*PendingPortalMatchFile))
        {
            UE_LOG(LogTemp, Error, TEXT("JX_PORTAL_MATCH use a fresh -UserDir; output exists: %s"), *PendingPortalMatchFile);
            Check(false, TEXT("the screenshot output path must be unused"));
            Finish();
            return;
        }
        UE_LOG(LogTemp, Display,
            TEXT("JX_PORTAL_MATCH shot=%s type=%s layer=%s song=%d battle_gate=%d frame=%s frame_pos=%s frame_rot=%s depth=%.2f lateral=%.2f eye=%s heading=%s fov=%.3f aspect=%.4f aperture=%d crossings=%d file=%s"),
            Pair.Name, bReference ? TEXT("direct") : TEXT("portal"), bDestination ? TEXT("destination") : TEXT("hub"),
            ActiveStage.GetSelectedIndex(), Pair.Gate, *Gate->GetName(), *Gate->GetActorLocation().ToCompactString(),
            *Gate->GetActorRotation().ToCompactString(), Depth, Lateral, *View.Location.ToCompactString(),
            *View.Rotation.ToCompactString(), View.FOV, View.AspectRatio, Gate->DoorVisual->IsVisible(),
            ActiveStage.GetGateCrossingCount(), *PendingPortalMatchFile);
        FScreenshotRequest::RequestScreenshot(PendingPortalMatchFile, false, false);
    }

    void ObservePortalMatchFrame(UWorld& ActiveWorld, AJXRhythmStage& ActiveStage, bool bReference)
    {
        if (PendingPortalMatchFile.IsEmpty())
        {
            CapturePortalMatchFrame(ActiveWorld, ActiveStage, bReference);
            return;
        }
        const int64 Bytes = IFileManager::Get().FileSize(*PendingPortalMatchFile);
        if (FScreenshotRequest::IsScreenshotRequested() || Bytes <= 0) return;
        UE_LOG(LogTemp, Display, TEXT("JX_PORTAL_MATCH saved bytes=%lld file=%s"), Bytes, *PendingPortalMatchFile);
        ++PortalMatchSavedFrames;
        PendingPortalMatchFile.Reset();

        if (bReference)
        {
            RestorePortalMatchAperture();
            if (++PortalMatchPair == UE_ARRAY_COUNT(PortalMatchPairs)) Finish();
            else PreparePortalMatchPair(ActiveWorld, ActiveStage);
            return;
        }

        AJXPortal* Gate = PortalMatchGate.Get();
        const FPortalMatchPair& Pair = PortalMatchPairs[PortalMatchPair];
        if (!Gate || !Gate->DoorVisual || !SetPortalMatchLayer(ActiveStage, Pair, PortalMatchView.Location,
            PortalMatchView.Rotation.Vector(), !Pair.bFromDestination))
        {
            Check(false, TEXT("the direct-reference layer is available at the unchanged camera pose"));
            Finish();
            return;
        }
        // The opposite-layer image on this surface would otherwise mask the direct-reference geometry.
        Gate->DoorVisual->SetVisibility(false);
        bPortalMatchHiddenAperture = true;
        NextWorldTime = ActiveWorld.GetTimeSeconds() + .24;
        SetStep(ERhythmSmokeStep::AwaitPortalMatchReference, 15.0);
    }

    void TestPoseCrossing(UWorld& ActiveWorld, AJXRhythmStage& ActiveStage, int32 Gate, bool bEnter, bool bExpected = true)
    {
        const APlayerController* Controller = ActiveWorld.GetFirstPlayerController();
        const AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(Pawn.Get());
        if (!Controller || !Player || !Player->Camera || !Ball)
        {
            Check(false, TEXT("synthetic traversal has a desktop pawn, camera and ball"));
            return;
        }

        const FTransform PlayerBefore = Player->GetActorTransform();
        const FTransform CameraBefore = Player->Camera->GetComponentTransform();
        const FRotator ControllerBefore = Controller->GetControlRotation();
        const FVector BallBefore = Ball->GetComponentLocation();
        const FJXRhythmBattle& Battle = ActiveStage.GetBattle();
        const EJXRhythmPhase PhaseBefore = Battle.GetPhase();
        const EJXRhythmSide TurnBefore = Battle.GetSide();
        const bool bInsideBefore = ActiveStage.IsInRhythmDestination();
        const int32 PhraseBefore = Battle.GetPhraseNumber();
        const int32 CompletedBefore = Battle.GetCompletedPhraseCount();
        const int32 StrikeBefore = ActiveStage.GetStrikeCount();
        const int32 CueBefore = ActiveStage.GetGateCueCount();
        const int32 AccentBefore = ActiveStage.GetAccentCount();
        const int32 CrossingsBefore = ActiveStage.GetGateCrossingCount();
        const double TimeBefore = ActiveStage.GetMusicTime();
        const double SongEnd = ActiveStage.GetRoundMusicEnd();

        SampleGatePath(ActiveStage, Gate, bEnter, bExpected ? 0. : 300.);
        UE_LOG(LogTemp, Display, TEXT("JX_RHYTHM_STAGE synthetic aperture gate=%d requested_inside=%d actual_inside=%d crossings=%d"),
            Gate, bEnter, ActiveStage.IsInRhythmDestination(), ActiveStage.GetGateCrossingCount());
        Check(ActiveStage.IsInRhythmDestination() == (bExpected ? bEnter : bInsideBefore)
            && ActiveStage.GetGateCrossingCount() == CrossingsBefore + (bExpected ? 1 : 0),
            bExpected ? TEXT("sampled aperture crossing switches between the hub and selected destination")
                      : TEXT("crossing outside the opening leaves the current world layer unchanged"));
        Check(Controller->GetPawn() == Player && Player->GetActorTransform().Equals(PlayerBefore, .01)
            && Player->Camera->GetComponentTransform().Equals(CameraBefore, .01)
            && Controller->GetControlRotation().Equals(ControllerBefore, .01) && AreBattleGatesFixed(ActiveStage),
            TEXT("world-layer switch leaves pawn, camera, view and portal anchors in place"));
        Check(ActiveStage.GetSelectedIndex() == SelectedGate && ActiveStage.GetBall() == Ball
            && Ball->GetComponentLocation().Equals(BallBefore, 1.) && Battle.GetPhase() == PhaseBefore
            && Battle.GetSide() == TurnBefore && Battle.GetPhraseNumber() == PhraseBefore
            && Battle.GetCompletedPhraseCount() == CompletedBefore && ActiveStage.GetStrikeCount() == StrikeBefore
            && ActiveStage.GetGateCueCount() == CueBefore && ActiveStage.GetAccentCount() == AccentBefore
            && ActiveStage.GetRoundMusicEnd() == SongEnd
            && ActiveStage.GetMusicTime() >= TimeBefore - .005 && ActiveStage.GetMusicTime() <= TimeBefore + .15,
            TEXT("world-layer switch keeps the live ball, active turn, song clock and round"));
    }

    void ExerciseSyntheticGateCrossings(UWorld& ActiveWorld, AJXRhythmStage& ActiveStage)
    {
        bExerciseCrossingsDone = true;
        Check(!ActiveStage.IsInRhythmDestination() && ActiveStage.GetBattle().GetPhraseNumber() == 1,
            TEXT("the crossing matrix starts on the hub side of the armed round"));
        const APlayerController* Controller = ActiveWorld.GetFirstPlayerController();
        const AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(Pawn.Get());
        if (Controller && Player && Player->Camera)
            TestFixedEyeHeading(*Controller, *Player, ActiveStage);
        TestPoseCrossing(ActiveWorld, ActiveStage, AlternateGate(), true, false);
        for (int32 Gate = 0; Gate < GateCount; ++Gate)
        {
            TestPoseCrossing(ActiveWorld, ActiveStage, Gate, true);
            TestPoseCrossing(ActiveWorld, ActiveStage, (Gate + 1) % GateCount, false);
        }
        Check(ActiveStage.GetGateCrossingCount() == 6 && !ActiveStage.IsInRhythmDestination(),
            TEXT("all three doors admit the player and each can return through a different door"));
    }

    void CheckStationary(UWorld& ActiveWorld)
    {
        const APlayerController* Controller = ActiveWorld.GetFirstPlayerController();
        const APawn* PlayerPawn = Controller ? Controller->GetPawn() : nullptr;
        Check(PlayerPawn && PlayerPawn == Pawn.Get() && PlayerPawn->GetActorLocation().Equals(InitialPosition, 1.0),
            TEXT("same pawn remains within 1 cm of the starting position"));
    }

    void CheckGatePlacement(const AJXRhythmStage& ActiveStage)
    {
        bool bGatesRemainCalibrated = true;
        for (int32 Gate = 0; Gate < GateCount; ++Gate)
        {
            bGatesRemainCalibrated &= ActiveStage.GetGateCenter(Gate).Equals(InitialGateCenters[Gate], 1.0);
        }
        Check(bGatesRemainCalibrated, TEXT("calibration keeps each gate in its original room position"));
    }

    bool IsAtArrival(const AJXRhythmStage& ActiveStage) const
    {
        const FJXRhythmBattle& Battle = ActiveStage.GetBattle();
        return Battle.CanStrike() && ActiveStage.GetMusicTime() >= Battle.GetArrivalTime() - 0.02;
    }

    void SamplePinches(AJXRhythmStage& ActiveStage, bool bLeft, bool bRight,
        bool bLeftTracked = true, bool bRightTracked = true)
    {
        const FVector Forward = BootForward.GetSafeNormal2D();
        const FVector Right = FVector::CrossProduct(FVector::UpVector, Forward);
        const FVector Rest = Eye + Forward * 44.0 - FVector(0., 0., 39.);
        const FVector Palms[2] = {Rest - Right * 21.0, Rest + Right * 21.0};
        const FVector Velocities[2] = {FVector::ZeroVector, FVector::ZeroVector};
        const bool Tracked[2] = {bLeftTracked, bRightTracked};
        const bool Pinching[2] = {bLeft, bRight};
        ActiveStage.UpdateHands(Palms, Velocities, Tracked, Pinching, 0.10f);
    }

    void SamplePalmStrike(AJXRhythmStage& ActiveStage, int32 Hand, bool bTracked = true,
        bool bPinched = false)
    {
        if (!Ball)
        {
            return;
        }
        const FVector BallPosition = Ball->GetComponentLocation();
        const FVector SwingDirection = ActiveStage.GetStrikeDirection();
        bool Tracked[2] = {};
        bool Pinching[2] = {};
        Tracked[Hand] = bTracked;
        Pinching[Hand] = bPinched;
        FVector Palms[2] = {FVector::ZeroVector, FVector::ZeroVector};
        FVector Velocities[2] = {FVector::ZeroVector, FVector::ZeroVector};
        Palms[Hand] = BallPosition - SwingDirection * 21.0;
        ActiveStage.UpdateHands(Palms, Velocities, Tracked, Pinching, 0.02f);
        Palms[Hand] = BallPosition + SwingDirection * 21.0;
        Velocities[Hand] = SwingDirection * 900.0;
        ActiveStage.UpdateHands(Palms, Velocities, Tracked, Pinching, 0.02f);
    }

    void ObserveInboundLaunch(const AJXRhythmStage& ActiveStage)
    {
        InboundObservedStart = ActiveStage.GetMusicTime();
        const FJXRhythmBattle& Battle = ActiveStage.GetBattle();
        const int32 Gate = static_cast<int32>(Battle.GetSide());
        if (Gate < 0 || Gate >= GateCount)
        {
            Check(false, TEXT("an inbound throw belongs to a battle gate"));
            return;
        }

        const FVector Center = ActiveStage.GetGateCenter(Gate);
        const FVector Outward = (Center - ActiveStage.GetBattleFrame().GetLocation()).GetSafeNormal2D();
        const FVector Release = ActiveStage.GetActiveFlightOrigin();
        const FVector Boss = ActiveStage.GetActiveFlightBossPosition();
        const double ReleaseDepth = FVector::DotProduct(Release - Center, Outward);
        const double BossDepth = FVector::DotProduct(Boss - Center, Outward);
        const double BossToRelease = FVector::Dist2D(Boss, Release);
        const bool bHasAperture = ActiveStage.HasActiveFlightAperture();
        const FVector Aperture = ActiveStage.GetActiveFlightAperture();
        UE_LOG(LogTemp, Display, TEXT("JX_RHYTHM_STAGE launch gate=%d phrase=%d inside=%d boss=%s origin=%s gate_depth=%.1f boss_depth=%.1f boss_offset_xy=%.1f aperture=%s"),
            Gate, Battle.GetPhraseNumber(), ActiveStage.IsInRhythmDestination(), *Boss.ToCompactString(),
            *Release.ToCompactString(), ReleaseDepth, BossDepth, BossToRelease,
            bHasAperture ? *Aperture.ToCompactString() : TEXT("none"));
        Check(ActiveStage.HasBoss() && ReleaseDepth > 35. && BossDepth > 50. && BossToRelease <= 65.
            && BossToRelease + 25. < FVector::Dist2D(Boss, Center),
            TEXT("the inbound ball starts near the active boss with separation from the aperture"));
        Check(bHasAperture == !ActiveStage.IsInRhythmDestination()
            && (!bHasAperture || (FMath::Abs(FVector::DotProduct(Aperture - Center, Outward)) <= 5.
                && FVector::Dist2D(Aperture, Center) <= 50.)),
            TEXT("an outside launch hands off at its portal plane and an inside launch uses a direct route"));
    }

    void CheckArrival(const AJXRhythmStage& ActiveStage, int32 Turn)
    {
        const FJXRhythmBattle& Battle = ActiveStage.GetBattle();
        const int32 Phrase = Battle.GetPhraseNumber();
        if (Phrase <= 0 || Phrase > ExpectedPhrases[SelectedGate])
        {
            Check(false, TEXT("arrival belongs to an authored phrase"));
            return;
        }
        const FExpectedTurn& Expected = ExpectedTurns[SelectedGate][Phrase - 1][Turn];
        const int32 Side = static_cast<int32>(Battle.GetSide());
        const double ExpectedTime = 60.0 * Expected.Beat / ExpectedTempos[SelectedGate];
        const double OldFlight = 60.0 * Expected.ReferenceFlightBeats / ExpectedTempos[SelectedGate];
        const double NewFlight = Battle.GetArrivalTime() - Battle.GetThrowTime();
        const double CalibratedPath = BattleGatePaths[Side];
        const double FlightAtIncreasedSpeed = OldFlight * CalibratedPath / (FJXRhythmChart::ReferencePathCm * 1.25);
        const double FlightAfterWarning = 60.0 * (Expected.Beat - Expected.CueBeat) / ExpectedTempos[SelectedGate] - .35;
        const double ExpectedFlight = FMath::Min(FlightAtIncreasedSpeed, FlightAfterWarning);
        UE_LOG(LogTemp, Display, TEXT("JX_RHYTHM_STAGE chart song=%d phrase=%d turn=%d side=%d beat=%.1f arrival=%.3f throw=%.3f oldFlight=%.3f newFlight=%.3f sampledFlight=%.3f path=%.2f"),
            SelectedGate, Phrase, Turn + 1, Side, Expected.Beat, Battle.GetArrivalTime(), Battle.GetThrowTime(),
            OldFlight, NewFlight, ActiveStage.GetMusicTime() - InboundObservedStart, CalibratedPath);
        Check(Side == Expected.Gate && FMath::IsNearlyEqual(Battle.GetArrivalTime(), ExpectedTime, .001),
            TEXT("arrival matches the authored gate and beat"));
        Check(FMath::IsNearlyEqual(NewFlight, ExpectedFlight, .004),
            TEXT("incoming flight uses the 25 percent speed increase and preserves the minimum warning"));
    }

    void CheckDirectionalCue(const AJXRhythmStage& ActiveStage, int32 Gate, int32 ExpectedCueCount)
    {
        const UAudioComponent* Cue = ActiveStage.GetGateCueAudioComponent();
        Check(ActiveStage.GetHighlightedGate() == Gate && ActiveStage.GetGateCueCount() == ExpectedCueCount
            && Cue && Cue->bAllowSpatialization && Cue->bOverrideAttenuation && Cue->AttenuationOverrides.bSpatialize
            && Cue->GetComponentLocation().Equals(ActiveStage.GetGateCenter(Gate), 1.0),
            TEXT("one highlighted gate receives its spatial cue on the authored turn"));
    }

    void BeginTrackingPause(AJXRhythmStage& ActiveStage)
    {
        bTestedTrackingPause = true;
        PausedBallPosition = Ball->GetComponentLocation();
        ActiveStage.LoseTracking();
        PauseMusicTime = ActiveStage.GetMusicTime();
        Check(ActiveStage.IsTrackingPaused(), TEXT("head loss pauses a live inbound phrase"));
        NextWorldTime = ActiveStage.GetWorld()->GetTimeSeconds() + 0.45;
        SetStep(ERhythmSmokeStep::AwaitTrackingPause, 10.0);
    }

    void ExerciseTrackingPause(AJXRhythmStage& ActiveStage)
    {
        ActiveStage.DesktopStrike();
        Check(ActiveStage.IsTrackingPaused() && FMath::IsNearlyEqual(ActiveStage.GetMusicTime(), PauseMusicTime, 0.04)
            && ActiveStage.GetStrikeCount() == 0 && ActiveStage.GetAccentCount() == 0
            && ActiveStage.GetBattle().GetPhase() == EJXRhythmPhase::FirstInbound
            && Ball->GetComponentLocation().Equals(PausedBallPosition, 10.0),
            TEXT("pause freezes beat, ball and actions during tracking loss"));
        RecoveryStart = ActiveStage.GetWorld()->GetTimeSeconds();
        NextWorldTime = RecoveryStart;
        SetStep(ERhythmSmokeStep::AwaitTrackingRecovery, 10.0);
    }

    void ExerciseTrackingRecovery(AJXRhythmStage& ActiveStage)
    {
        const double Now = ActiveStage.GetWorld()->GetTimeSeconds();
        if (Now < NextWorldTime) return;
        NextWorldTime = Now + 0.08;
        ActiveStage.UpdateXRPose(Eye, BootForward, 0.08f);
        const bool bClosed = Now - RecoveryStart < 0.32;
        SamplePinches(ActiveStage, false, bClosed, false, true);
        if (!ActiveStage.IsTrackingPaused())
        {
            Check(!bClosed && Now - RecoveryStart > 0.75 && ActiveStage.GetMusicTime() >= PauseMusicTime - 0.05
                && ActiveStage.GetBattle().GetPhase() == EJXRhythmPhase::FirstInbound
                && ActiveStage.GetBall() == Ball && ActiveStage.GetStrikeCount() == 0,
                TEXT("stable head and an open hand resume the same beat and ball"));
            SetStep(ERhythmSmokeStep::AwaitFirstStrike, 10.0);
        }
    }

    void Tick()
    {
        UWorld* ActiveWorld = World.Get();
        AJXRhythmStage* ActiveStage = Stage.Get();
        if (!ActiveWorld || !ActiveStage || FPlatformTime::Seconds() > Deadline)
        {
            UE_LOG(LogTemp, Display, TEXT("JX_RHYTHM_STAGE timeout or stage missing at step=%d music=%.3f phase=%d"),
                static_cast<int32>(Step), ActiveStage ? ActiveStage->GetMusicTime() : -1.0,
                ActiveStage ? static_cast<int32>(ActiveStage->GetBattle().GetPhase()) : -1);
            Check(false, TEXT("stage or phase watchdog expired"));
            Finish();
            return;
        }

        FJXRhythmBattle const& Battle = ActiveStage->GetBattle();
        const EJXRhythmPhase Phase = Battle.GetPhase();
        bObservedThreeBossViews |= ActiveStage->GetBossViewCount() == 3 && ActiveStage->HasBoss();
        if (!bGatePathsCaptured && Battle.GetPhraseCount() > 0 && ActiveStage->HasBoss())
            CaptureGatePaths(*ActiveStage);
        if (!bPortalMatch && Step != ERhythmSmokeStep::AwaitMiss && InboundObservedStart < 0.0
            && (Phase == EJXRhythmPhase::FirstInbound || Phase == EJXRhythmPhase::SecondInbound))
            ObserveInboundLaunch(*ActiveStage);
        switch (Step)
        {
        case ERhythmSmokeStep::WaitForStage:
            if (APlayerController* Controller = ActiveWorld->GetFirstPlayerController())
            {
                if (APawn* PlayerPawn = Controller->GetPawn())
                {
                    if (bSyntheticXRBoot && !ActiveStage->IsReady())
                        DriveCalibration(*ActiveStage, *Controller);
                    if (ActiveStage->IsReady())
                        ExerciseSelection(*ActiveStage, *Controller, *PlayerPawn);
                }
            }
            return;

        case ERhythmSmokeStep::AwaitAuditionPlayback:
            if (ActiveWorld->GetTimeSeconds() >= NextWorldTime)
            {
                ExerciseAuditionSwitch(*ActiveStage);
            }
            return;

        case ERhythmSmokeStep::AwaitAlternateAudition:
            if (ActiveWorld->GetTimeSeconds() >= NextWorldTime)
            {
                ResumeSelectedAudition(*ActiveStage);
            }
            return;

        case ERhythmSmokeStep::AwaitAuditionEnd:
            if (ActiveWorld->GetTimeSeconds() >= NextWorldTime)
            {
                StartEncounter(*ActiveStage);
            }
            return;

        case ERhythmSmokeStep::AwaitPortalMatchReady:
            // Finish an intentional miss before comparing the views so screenshot stalls cannot change the chart.
            if (Phase == EJXRhythmPhase::Missed && ActiveStage->CanDesktopWalk() && ActiveStage->GetBossViewCount() == GateCount)
            {
                PortalMatchDirectory = FPaths::ConvertRelativePathToFull(
                    FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("PortalMatchQA/Frames")));
                if (!IFileManager::Get().MakeDirectory(*PortalMatchDirectory, true))
                {
                    Check(false, TEXT("the portal-match screenshot directory can be created"));
                    Finish();
                    return;
                }
                PreparePortalMatchPair(*ActiveWorld, *ActiveStage);
            }
            return;

        case ERhythmSmokeStep::AwaitPortalMatchPortal:
            ObservePortalMatchFrame(*ActiveWorld, *ActiveStage, false);
            return;

        case ERhythmSmokeStep::AwaitPortalMatchReference:
            ObservePortalMatchFrame(*ActiveWorld, *ActiveStage, true);
            return;

        case ERhythmSmokeStep::AwaitKeyboardWalkReady:
            bObservedFirstCue |= Phase == EJXRhythmPhase::FirstLead;
            if (ActiveStage->CanDesktopWalk() && Battle.GetPhraseNumber() == 1)
            {
                if (!bExerciseCrossingsDone)
                {
                    ExerciseSyntheticGateCrossings(*ActiveWorld, *ActiveStage);
                    return;
                }
                if (IsTimeToWalkIntoFlight(*ActiveStage))
                    StartKeyboardWalk(*ActiveWorld, *ActiveStage, true);
            }
            return;

        case ERhythmSmokeStep::AwaitKeyboardCrossing:
            bObservedFirstCue |= Phase == EJXRhythmPhase::FirstLead;
            bObservedSecondCue |= Phase == EJXRhythmPhase::SecondLead;
            TestKeyboardCrossing(*ActiveWorld, *ActiveStage);
            return;

        case ERhythmSmokeStep::AwaitKeyboardWalkStop:
            bObservedFirstCue |= Phase == EJXRhythmPhase::FirstLead;
            bObservedSecondCue |= Phase == EJXRhythmPhase::SecondLead;
            if (const APawn* Player = Pawn.Get(); Player && Player->GetVelocity().Size2D() <= 1.)
            {
                if (!bWalkingIntoDestination || bFullInside) InitialPosition = Player->GetActorLocation();
                SetStep(bWalkingIntoDestination ? ERhythmSmokeStep::AwaitFirstStrike
                                               : ERhythmSmokeStep::AwaitSecondStrike, 12.);
            }
            return;

        case ERhythmSmokeStep::AwaitFirstStrike:
            bObservedFirstCue |= Phase == EJXRhythmPhase::FirstLead;
            if (!bTestedTrackingPause && Phase == EJXRhythmPhase::FirstInbound && Ball
                && Battle.GetFlightAlpha() >= 0.3 && Battle.GetFlightAlpha() < 0.65)
            {
                Check(Battle.GetPhraseCount() == ExpectedPhrases[SelectedGate],
                    TEXT("world uses its full authored phrase count"));
                BeginTrackingPause(*ActiveStage);
                return;
            }
            if (Phase == EJXRhythmPhase::FirstInbound && IsAtArrival(*ActiveStage))
            {
                const int32 Gate = static_cast<int32>(Battle.GetSide());
                const int32 CompletedHits = 2 * (Battle.GetPhraseNumber() - 1);
                Check(bObservedFirstCue && !Battle.IsCoreExposed() && ActiveStage->GetBall() == Ball,
                    TEXT("the first gate cues before delivering the ball with the armor closed"));
                CheckArrival(*ActiveStage, 0);
                CheckDirectionalCue(*ActiveStage, Gate, CompletedHits + 1);
                if (bFullInside)
                    Check(ActiveStage->IsInRhythmDestination() && ActiveStage->GetGateCrossingCount() == 2 * GateCount + 1,
                        TEXT("the first palm of this exchange hits from the destination side"));
                if (CompletedHits == 0)
                {
                    Check(ActiveStage->IsInRhythmDestination() == bWalkGates,
                        bWalkGates ? TEXT("the first strike is reachable on the destination side")
                                   : TEXT("the first strike is reachable while remaining in the hub"));
                    SamplePalmStrike(*ActiveStage, 1, false);
                    SamplePalmStrike(*ActiveStage, 1, true, true);
                    Check(ActiveStage->GetStrikeCount() == 0,
                        TEXT("untracked and pinched swings cannot hit a ready ball"));
                }
                SamplePalmStrike(*ActiveStage, 1);
                Check(ActiveStage->GetStrikeCount() == CompletedHits + 1,
                    TEXT("the first sampled open palm hits without relying on desktop strike input"));
                ActiveStage->DesktopStrike();
                Check(Battle.GetPhase() == EJXRhythmPhase::FirstReturn && static_cast<int32>(Battle.GetSide()) == Gate
                    && ActiveStage->GetStrikeCount() == CompletedHits + 1 && ActiveStage->GetAccentCount() == CompletedHits,
                    TEXT("first palm returns through its portal and ignores a duplicate swing before the shared accent"));
                HitGates |= 1 << Gate;
                InboundObservedStart = -1.0;
                SetStep(ERhythmSmokeStep::AwaitShellImpact, 4.0);
            }
            return;

        case ERhythmSmokeStep::AwaitTrackingPause:
            if (ActiveWorld->GetTimeSeconds() >= NextWorldTime) ExerciseTrackingPause(*ActiveStage);
            return;

        case ERhythmSmokeStep::AwaitTrackingRecovery:
            ExerciseTrackingRecovery(*ActiveStage);
            return;

        case ERhythmSmokeStep::AwaitShellImpact:
            if (Phase == EJXRhythmPhase::BossTurn)
            {
                const UAudioComponent* Accent = ActiveStage->GetAccentAudioComponent();
                Check(ActiveStage->GetAccentCount() == 2 * Battle.GetPhraseNumber() - 1 && Accent && Accent->IsPlaying()
                    && ActiveStage->GetBall() == Ball && !Battle.IsCoreExposed() && Battle.GetNextSide() != Battle.GetSide()
                    && Battle.GetCompletedPhraseCount() == Battle.GetPhraseNumber() - 1,
                    TEXT("boss shell catches the same ball, emits one accent and changes gate before the second return"));
                Check(ActiveStage->GetHighlightedGate() == static_cast<int32>(Battle.GetNextSide())
                    && ActiveStage->GetGateCueCount() == 2 * Battle.GetPhraseNumber() - 1,
                    TEXT("the next gate alone prelights during the carry without an extra cue or impact"));
                if (bWalkGates && !bFullInside && Battle.GetPhraseNumber() == 1)
                    StartKeyboardWalk(*ActiveWorld, *ActiveStage, false);
                else SetStep(ERhythmSmokeStep::AwaitSecondStrike, 12.0);
            }
            return;

        case ERhythmSmokeStep::AwaitSecondStrike:
            bObservedSecondCue |= Phase == EJXRhythmPhase::SecondLead;
            if (Phase == EJXRhythmPhase::SecondInbound && IsAtArrival(*ActiveStage))
            {
                const int32 Gate = static_cast<int32>(Battle.GetSide());
                const int32 HitsInPhrase = 2 * Battle.GetPhraseNumber();
                Check(bObservedSecondCue && Battle.IsCoreExposed() && ActiveStage->GetBall() == Ball,
                    TEXT("the second gate cues and returns the same ball while exposing the core"));
                if (bFullInside)
                    Check(ActiveStage->IsInRhythmDestination() && ActiveStage->GetGateCrossingCount() == 2 * GateCount + 1,
                        TEXT("the second palm of this exchange hits from the destination side"));
                else if (HitsInPhrase == 2)
                    Check(!ActiveStage->IsInRhythmDestination(),
                        TEXT("the second strike is reachable on the original hub side"));
                CheckArrival(*ActiveStage, 1);
                CheckDirectionalCue(*ActiveStage, Gate, HitsInPhrase);
                SamplePalmStrike(*ActiveStage, 0);
                Check(Battle.GetPhase() == EJXRhythmPhase::SecondReturn && static_cast<int32>(Battle.GetSide()) == Gate
                    && ActiveStage->GetStrikeCount() == HitsInPhrase && ActiveStage->GetAccentCount() == HitsInPhrase - 1,
                    TEXT("second palm returns through its portal before its one shared accent"));
                HitGates |= 1 << Gate;
                InboundObservedStart = -1.0;
                SetStep(ERhythmSmokeStep::AwaitCoreImpact, 4.0);
            }
            return;

        case ERhythmSmokeStep::AwaitCoreImpact:
            if (Phase == EJXRhythmPhase::PhraseBreak || Phase == EJXRhythmPhase::Won)
            {
                const UAudioComponent* Accent = ActiveStage->GetAccentAudioComponent();
                Check(ActiveStage->GetAccentCount() == 2 * Battle.GetPhraseNumber() && Accent && Accent->IsPlaying()
                    && ActiveStage->GetBall() == Ball && Battle.GetCompletedPhraseCount() == Battle.GetPhraseNumber(),
                    TEXT("second return breaks the core once and adds one completed exchange"));
                if (Phase == EJXRhythmPhase::PhraseBreak)
                {
                    Check(Battle.GetPhraseNumber() < Battle.GetPhraseCount() && !Battle.IsBallVisible()
                        && !Battle.IsCoreExposed(), TEXT("surviving boss closes its core and waits for the next exchange"));
                    bObservedFirstCue = bObservedSecondCue = false;
                    SetStep(ERhythmSmokeStep::AwaitFirstStrike, 20.0);
                    return;
                }
                Check(Battle.GetCompletedPhraseCount() == ExpectedPhrases[SelectedGate] && bTestedTrackingPause
                    && HitGates == (1 << GateCount) - 1, TEXT("victory follows the complete chart and restored tracking"));
                Check(bObservedThreeBossViews, TEXT("three battle views target the selected world and its boss"));
                Check(AreBattleGatesFixed(*ActiveStage), TEXT("the three battle anchors stay fixed through the final impact"));
                if (bFullInside)
                    Check(ActiveStage->IsInRhythmDestination() && ActiveStage->GetGateCrossingCount() == 2 * GateCount + 1
                        && ActiveStage->GetStrikeCount() == 2 * ExpectedPhrases[SelectedGate],
                        TEXT("one native entry completes the whole song from inside"));
                else
                    Check(ActiveStage->GetGateCrossingCount() == (bWalkGates ? 8 : 0)
                        && !ActiveStage->IsInRhythmDestination(),
                        bWalkGates ? TEXT("eight crossings never reset combat or required a world-side restart")
                                   : TEXT("the full song is winnable without crossing a gate"));
                CheckStationary(*ActiveWorld);
                OutroTailSeconds = ActiveStage->GetRoundMusicEnd() - ActiveStage->GetMusicTime();
                Check(OutroTailSeconds > .8, TEXT("victory keeps the music alive for the composed outro"));
                NextWorldTime = ActiveWorld->GetTimeSeconds();
                SetStep(ERhythmSmokeStep::AwaitVictoryFeedback, 6.0);
            }
            return;

        case ERhythmSmokeStep::AwaitVictoryFeedback:
            if (ActiveStage->GetMusicTime() == 0.0)
            {
                Check(ActiveWorld->GetTimeSeconds() - NextWorldTime >= OutroTailSeconds - .15,
                    TEXT("the music completes its authored outro before stopping"));
                if (bFullInside)
                {
                    StartInsideReturnToSelection(*ActiveWorld, *ActiveStage);
                    return;
                }
                ActiveStage->Confirm();
                Check(ActiveStage->GetSelectedIndex() == SelectedGate && Battle.GetPhase() == EJXRhythmPhase::CountIn
                    && ActiveStage->GetMusicTime() < 0.5 && ActiveStage->GetAccentCount() == 0
                    && ActiveStage->GetStrikeCount() == 0 && ActiveStage->GetGateCueCount() == 0,
                    TEXT("confirmation after victory restarts the chart and cues in place"));
                SetStep(ERhythmSmokeStep::AwaitMiss, 38.0);
            }
            return;

        case ERhythmSmokeStep::AwaitInsideReturnToSelection:
            VerifyInsideReturnToSelection(*ActiveWorld, *ActiveStage);
            return;

        case ERhythmSmokeStep::AwaitProbeConfirmPose:
            if (ActiveWorld->GetTimeSeconds() >= NextWorldTime) ConfirmPoseProbe(*ActiveWorld, *ActiveStage);
            return;

        case ERhythmSmokeStep::AwaitProbeFrozenFrame:
            if (Phase != EJXRhythmPhase::Idle)
            {
                Check(ActiveStage->GetBattleFrame().Equals(PoseProbeFrame, .01) && AreBattleGatesFixed(*ActiveStage),
                    TEXT("turning after each confirmation keeps its frozen battle frame and three gates"));
                if (PoseProbeRound == 0) SetStep(ERhythmSmokeStep::AwaitProbeMiss, 12.);
                else
                {
                    ActiveStage->ReturnToSelection();
                    CheckGatePlacement(*ActiveStage);
                    Finish();
                }
            }
            return;

        case ERhythmSmokeStep::AwaitProbeMiss:
            if (Phase == EJXRhythmPhase::Missed)
            {
                Check(InboundObservedStart >= 0.0 && ActiveStage->GetStrikeCount() == 0,
                    TEXT("the offset pose probe observes a live boss throw before the deliberate miss"));
                ActiveStage->Confirm();
                Check(ActiveStage->GetSelectedIndex() == SelectedGate && Battle.GetPhase() == EJXRhythmPhase::CountIn
                    && ActiveStage->GetBattleFrame().Equals(PoseProbeFrame, .01) && AreBattleGatesFixed(*ActiveStage),
                    TEXT("retry keeps the existing arena even after the player turns"));
                ActiveStage->ReturnToSelection();
                CheckGatePlacement(*ActiveStage);
                SelectedGate = AlternateGate();
                ++PoseProbeRound;
                bGatePathsCaptured = false;
                InboundObservedStart = -1.0;
                PrepareConfirmPoseProbe(*ActiveWorld);
            }
            return;

        case ERhythmSmokeStep::AwaitMiss:
            if (Battle.GetPhraseNumber() == 1 && IsAtArrival(*ActiveStage))
                ActiveStage->DesktopStrike();
            if (Phase == EJXRhythmPhase::Missed)
            {
                const int32 FirstGate = ExpectedTurns[SelectedGate][0][0].Gate;
                const int32 MissedGate = ExpectedTurns[SelectedGate][1][0].Gate;
                Check(Battle.GetPhraseNumber() == 2 && Battle.GetCompletedPhraseCount() == 1 &&
                    static_cast<int32>(Battle.GetSide()) == MissedGate &&
                    ActiveStage->GetAccentCount() == 2 && ActiveStage->GetStrikeCount() == 2,
                    TEXT("a later miss preserves completed progress and emits no false accent or extra turn"));
                ActiveStage->Confirm();
                Check(ActiveStage->GetSelectedIndex() == SelectedGate && Battle.GetPhase() == EJXRhythmPhase::CountIn
                    && ActiveStage->GetMusicTime() < 0.5 && ActiveStage->GetBall() == Ball
                    && Battle.GetCompletedPhraseCount() == 0 && Battle.GetPhraseNumber() == 1
                    && static_cast<int32>(Battle.GetSide()) == FirstGate,
                    TEXT("confirmation after a later miss restarts the music and first route with the same ball"));
                for (int32 Sample = 0; Sample < 6; ++Sample)
                {
                    SamplePinches(*ActiveStage, true, true);
                }
                SamplePinches(*ActiveStage, false, false);
                Check(ActiveStage->GetSelectedIndex() == INDEX_NONE && ActiveStage->GetPreviewIndex() == INDEX_NONE
                    && Battle.GetPhase() == EJXRhythmPhase::Idle && Preview && !Preview->IsPlaying()
                    && !ActiveStage->IsInRhythmDestination() && !ActiveStage->CanDesktopWalk(),
                    TEXT("holding both pinches resets battle and restores quiet world selection"));
                CheckStationary(*ActiveWorld);
                CheckGatePlacement(*ActiveStage);
                Finish();
            }
            return;
        }
    }
};
}

void JXStartRhythmStageSmoke(UWorld* World, AJXRhythmStage* Stage)
{
    check(World && Stage);
    TSharedRef<FRhythmStageSmoke> State = MakeShared<FRhythmStageSmoke>();
    State->World = World;
    State->Stage = Stage;
    FParse::Value(FCommandLine::Get(), TEXT("JXRhythmSmokeGate="), State->SelectedGate);
    State->TraversalGate = State->SelectedGate;
    FParse::Value(FCommandLine::Get(), TEXT("JXRhythmSmokeTraverseGate="), State->TraversalGate);
    State->bSyntheticXRBoot = FParse::Param(FCommandLine::Get(), TEXT("JXRhythmSmokeXRBoot"));
    State->bWalkGates = FParse::Param(FCommandLine::Get(), TEXT("JXRhythmSmokeWalkGates"));
    State->bFullInside = FParse::Param(FCommandLine::Get(), TEXT("JXRhythmSmokeFullInside"));
    State->bCaptureWalk = FParse::Param(FCommandLine::Get(), TEXT("JXRhythmSmokeCaptureWalk"));
    State->bProbeConfirmPose = FParse::Param(FCommandLine::Get(), TEXT("JXRhythmSmokeConfirmPose"));
    State->bPortalMatch = FParse::Param(FCommandLine::Get(), TEXT("JXRhythmSmokePortalMatch"));
    if (State->SelectedGate < 0 || State->SelectedGate >= GateCount || State->TraversalGate < 0 || State->TraversalGate >= GateCount)
    {
        State->Check(false, TEXT("JXRhythmSmokeGate and JXRhythmSmokeTraverseGate must be 0, 1 or 2"));
        State->Finish();
        return;
    }
    if ((!State->bWalkGates && (State->bFullInside || State->bCaptureWalk)) || (State->bFullInside && State->bCaptureWalk))
    {
        State->Check(false, TEXT("FullInside and CaptureWalk are separate variants of JXRhythmSmokeWalkGates"));
        State->Finish();
        return;
    }
    if (State->bProbeConfirmPose && State->bWalkGates)
    {
        State->Check(false, TEXT("ConfirmPose runs separately from the native walking fixture"));
        State->Finish();
        return;
    }
    if (State->bPortalMatch && (State->bWalkGates || State->bProbeConfirmPose
        || FParse::Param(FCommandLine::Get(), TEXT("NullRHI"))))
    {
        State->Check(false, TEXT("JXRhythmSmokePortalMatch requires a rendered viewport with no other smoke variant"));
        State->Finish();
        return;
    }
    State->SetStep(ERhythmSmokeStep::WaitForStage, 90.0);
    FTimerManagerTimerParameters TimerParameters;
    TimerParameters.bLoop = true;
    TimerParameters.bMaxOncePerFrame = true;
    TimerParameters.FirstDelay = 0.1f;
    World->GetTimerManager().SetTimer(State->Timer, [State]()
    {
        const TSharedRef<FRhythmStageSmoke> ActiveState = State;
        ActiveState->Tick();
    }, 0.01f, TimerParameters);
    UE_LOG(LogTemp, Display, TEXT("JX_RHYTHM_STAGE START waiting for selection gates target=%d traverse=%d traversal_gate=%d full_inside=%d capture_walk=%d confirm_pose=%d portal_match=%d"),
        State->SelectedGate, State->bWalkGates, State->TraversalGate, State->bFullInside, State->bCaptureWalk,
        State->bProbeConfirmPose, State->bPortalMatch);
}
