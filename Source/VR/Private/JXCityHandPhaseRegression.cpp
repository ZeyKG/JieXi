#include "JXWallConcert.h"

#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "JXCityCarThrow.h"
#include "FistWave.h"
#include "JXWaterBolt.h"
#include "JXFireGlove.h"
#include "ProceduralMeshComponent.h"
#include "HAL/IConsoleManager.h"
#include "GameFramework/HUD.h"
#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "BWBallEmitter.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/LightComponentBase.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "InputKeyEventArgs.h"
#include "JXAstralOculusSwarm.h"
#include "JXCityHandPhase.h"
#include "JXCityMageAnimInstance.h"
#include "JXFractureRoom.h"
#include "JXWallAudio.h"
#include "JXWallPlayerController.h"
#include "MageRuneWard.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstanceController.h"
#include "UnrealClient.h"
#include "VoidShieldComponent.h"
#include "JXWaterShield.h"
#include "Engine/StaticMesh.h"

struct FJXCityHandPhaseRegression
{
    static constexpr double FreeWallEndsAt = 25.;
    static constexpr double FirstHandBeat = 26.;
    static constexpr double FirstGuideAt = 23.;
    static constexpr double FirstGuardBeat = 131.864;
    static constexpr int32 OpeningFlightCount = 5;
    // The City1 TOP selection spans three folders in the production level.
    // Keep this fixture independent of the disposable reference map.
    static constexpr const TCHAR* ReferenceTopLabels[] = {
        TEXT("Cube"), TEXT("Cube2"), TEXT("Cube3"), TEXT("Cube4"), TEXT("Cube5"), TEXT("Cube6"), TEXT("Cube7"),
        TEXT("Cube8"), TEXT("Cube10"), TEXT("Cube11"), TEXT("Cube12"), TEXT("Cube13"), TEXT("Cube14"),
        TEXT("Cube15"), TEXT("Cube16"), TEXT("Cube17"), TEXT("Cube19"), TEXT("Cube20"), TEXT("Cube21"),
        TEXT("Cube22"), TEXT("Cube23"), TEXT("Cube24"), TEXT("Cube30"), TEXT("Cube31"), TEXT("Cube38"),
        TEXT("Cube39"), TEXT("Cube41"), TEXT("Cube42"), TEXT("Cube59"), TEXT("Cube60"), TEXT("Cube61"),
        TEXT("Cube62"), TEXT("Cube63"), TEXT("Cube64"), TEXT("Cube65"), TEXT("Cube66"), TEXT("Cube67"),
        TEXT("Cube72"), TEXT("Cube73"),
        TEXT("Fault | red voussoir 01"), TEXT("Fault | red voussoir 03"), TEXT("Fault | red voussoir 07"),
        TEXT("Fault | red voussoir 2"), TEXT("Fault | red voussoir 3"), TEXT("Fault | red voussoir 4"),
        TEXT("Fracture | clerestory remnant 06"), TEXT("Fracture | clerestory remnant 07"),
        TEXT("Fracture | clerestory remnant 10"), TEXT("Fracture | clerestory remnant 11"),
        TEXT("Fracture | clerestory remnant 12"), TEXT("Fracture | clerestory remnant 7"),
        TEXT("Fracture | clerestory remnant 8"), TEXT("Fracture | clerestory remnant 9"),
        TEXT("Lightwell | reveal 10.3"), TEXT("Lightwell | reveal 12.3"), TEXT("Lightwell | reveal 13.3"),
        TEXT("Lightwell | reveal 13.4"), TEXT("Lightwell | reveal 13.5"), TEXT("Lightwell | reveal 14.3"),
        TEXT("Lightwell | reveal 14.4"), TEXT("Suspended pier | 04"), TEXT("Suspended pier | 5"),
    };
    static constexpr int32 ReferenceTopCount = UE_ARRAY_COUNT(ReferenceTopLabels);

    enum class EAttempt { Clear, Opening, Single, Double, Miss };
    struct FAttempt
    {
        EAttempt Type = EAttempt::Clear;
        int32 HP = 0;
        int32 ScoreCount = 0;
        double FirstAt = -1.;
        double DuplicateAt = -1.;
        bool bCheckedDuplicate = false;
        bool bSentSecond = false;
        bool bWindup = false;
        bool bLunge = false;
        bool bSettled = false;
    };
    struct FRevealProbe
    {
        TWeakObjectPtr<AActor> Actor;
        FTransform Authored;
        bool bMoved = false;
    };
    struct FAuthoredHandProbe
    {
        FTransform Pose;
        TArray<UMaterialInterface*> Materials;
    };
    struct FOpeningFlightProbe
    {
        FVector LastPalm = FVector::ZeroVector;
        double LastTime = -1.;
        double PeakSpeed = 0.;
        int32 Samples = 0;
        bool bComplete = false;
    };
    struct FOpeningSceneryProbe
    {
        TWeakObjectPtr<AActor> Actor;
        FTransform OpeningPose;
        FTransform BossPose;
        double BeginsAt = 0.;
        double EndsAt = 0.;
        bool bRetires = false;
        bool bHeavySetDown = false;
        bool bRelativeToBossFlight = false;
        bool bRevealWithSetDown = false;
        bool bSawMotion = false;
        bool bSawRotation = false;
        double LastMotionSeconds = -1.;
        double LastTravel = 0.;
        double LaunchSpeed = 0.;
        double CruiseSpeed = 0.;
        double ContactApproachSpeed = 0.;
        double BrakeSpeed = TNumericLimits<double>::Max();

        void ObserveSetDownSpeed(double Seconds, double Travel)
        {
            if (LastMotionSeconds >= 0. && Seconds > LastMotionSeconds)
            {
                const double SampleTime = (Seconds + LastMotionSeconds) * .5;
                const double Speed = (Travel - LastTravel) / (Seconds - LastMotionSeconds);
                if (SampleTime > .06 && SampleTime < .16) LaunchSpeed = FMath::Max(LaunchSpeed, Speed);
                if (SampleTime > .8 && SampleTime < 1.9) CruiseSpeed = FMath::Max(CruiseSpeed, Speed);
                if (SampleTime > 2.68 && SampleTime < 2.85) ContactApproachSpeed = FMath::Max(ContactApproachSpeed, Speed);
                if (SampleTime > 2.93 && SampleTime < 3.) BrakeSpeed = FMath::Min(BrakeSpeed, Speed);
            }
            LastMotionSeconds = Seconds;
            LastTravel = Travel;
        }

        bool SawWeightedLanding() const
        {
            return LaunchSpeed > 0. && LaunchSpeed < .7 * CruiseSpeed && ContactApproachSpeed > 1.2 * CruiseSpeed &&
                BrakeSpeed >= 0. && BrakeSpeed < .65 * CruiseSpeed;
        }
    };
    struct FOpeningRuneProbe
    {
        TWeakObjectPtr<UMeshComponent> Mesh;
        int32 MaterialSlot = INDEX_NONE;
        double FadeStart = 0.;
        double FadeEnd = 0.;
        float PreviousOpacity = 1.f;
        bool bSawFade = false;

        bool ReadOpacity(float& OutOpacity) const
        {
            const UMeshComponent* Component = Mesh.Get();
            const auto* Material = Component ? Cast<UMaterialInstanceDynamic>(Component->GetMaterial(MaterialSlot)) : nullptr;
            return Material && Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("CityOpeningOpacity")), OutOpacity);
        }
    };

    double StartedAt = 0., SelectionAt = -1., RulesAt = -1., BreachClick = -1.;
    double GuideAt = -1., FirstBossVisibleAt = -1., FirstFireAt = -1., GuardAt = -1.;
    double LastFreeFrame = -1., FirstCountdown = -1., FirstArrival = -1.;
    int32 StartingHP = 0;
    int32 InterludeHP = 0;
    int32 OpeningSkySceneryCount = 0;
    TOptional<FRotator> StartingAim;
    TOptional<FVector> EntranceStart;
    TOptional<FVector> MageHoverPosition;
    TWeakObjectPtr<UStaticMeshComponent> FirstBall;
    TWeakObjectPtr<AJXWallConcert> DamageConcert;
    double HandDamageAt = -100.;
    double LastPlannedMissBeat = -100.;
    uint32 LastDamageSeed = 0;
    int32 PlannedHandMisses = 0;
    int32 ConfirmedHandHits = 0;
    int32 NextDamageFrame = 0;
    TWeakObjectPtr<AActor> EditedHand;
    FVector EditedHandScale = FVector::ZeroVector;
    FVector FirstBallOrigin = FVector::ZeroVector;
    FString CaptureBase;
    TSet<FName> Captures;
    TMap<double, FAttempt> Inputs;
    TMap<TWeakObjectPtr<ULightComponentBase>, float> Lights;
    TMap<const UPoseableMeshComponent*, FAuthoredHandProbe> AuthoredHands;
    TArray<FRevealProbe> DelayedActors;
    TArray<FOpeningSceneryProbe> OpeningScenery;
    TArray<FOpeningRuneProbe> OpeningRunes;
    uint32 OpeningFirstRun = 0;
    bool bCheckOpeningScenery = false;
    bool bOpeningScenerySettled = false;
    bool bOpeningRunesVerified = false;
    bool bTopSequenceVerified = false;
    bool bOpeningGameplayVerified = false;
    bool bOpeningRetry = false;
    FOpeningFlightProbe OpeningFlights[OpeningFlightCount];
    int32 CompletedOpeningFlights = 0;
    bool bFinished = false, bConfigured = false, bOpened = false, bIntroClear = false;
    bool bFirstGuide = false, bRingShrank = false, bSawOrdinaryFormation = false, bLayersVerified = false;
    bool bSawFlight = false, bPalmOpened = false, bFirstContact = false, bAuthoredAssetsVerified = false;
    bool bSingle = false, bDouble = false, bDissolved = false;
    bool bFinalHand = false, bFinalContact = false, bTransitionQuiet = false, bBackdropReady = false;
    bool bGuardRaised = false, bGuardReleaseSent = false, bBossMoved = false, bProjectileTravelled = false;
    bool bUsePlacementFixture = false;
    bool bMageAuthoredPoseChecked = false;
    bool bDamageStylesQA = false;
    bool bCheckEntranceChart = false;
    bool bCheckGuardPresentation = false;
    bool bSimulatePCM = false;
    double SimulatedPCMStart = -1.;
    double GuardPreviewAt = -1., GuardPreviewReleaseAt = -1.;
    FVector GuardIdleHands[2] = {};
    float GuardProofPitch = 0.f;
    bool bCheckMagePresentation = false;
    bool bVerifiedNormalCoreApproach = false;
    bool bCheckMageCharge = false;
    bool bCheckCarThrow = false;
    bool bCarSeek = false;
    bool bCarWarning = false;
    int32 CarFlightSamples = 0, HeavyFlightSamples = 0;
    int32 NearCarSamples = 0, NearTorsoSamples = 0;
    double LowestCarPitch = 90.;
    double LowestCarViewPitch = 90.;
    double MaxCarErrorCm = 0.;
    int32 InitialRefractionBlur = INDEX_NONE;
    bool bChargeTestClearPath = false;
    bool bChargeTestLeft = false, bChargeTestRight = false;
    bool bChargeRecoilSeen = false, bChargeFlyingHandoffSeen = false;
    bool bChargeScheduledReleaseSeen = false;
    double ChargeFirstClickAt = -1.;
    TOptional<FQuat> ChargeStartFacing;
    int32 ChargeHeldGuard = INDEX_NONE;
    double ChargeProofHeldAt = -1.;
    FVector ChargeProofHeldPosition = FVector::ZeroVector;
    FBox ChargeProofPatrolBounds{ForceInit};
    int32 MageFrontPasses = 0;
    bool bMageInFront = false;
    double MageWardTestAt = -1.;
    double MageFallTestAt = -1.;
    bool bMageDescentVerified = false;
    double MageStartHeight = 0.;
    FString SoulCaptureDirectory;
    TWeakObjectPtr<AJXWallConcert> SoulCaptureConcert;
    double SoulCaptureStartedAt = -1.;
    double SoulLastFrame = -1.;
    double SoulLandedAt = -1.;
    int32 SoulFinalCue = INDEX_NONE;
    int32 SoulAttacksBefore = 0;
    int32 SoulFrameCount = 0;
    bool bSoulPunchSent = false;
    bool bSoulEffectSeen = false;
    bool bSoulFallingSeen = false;
    bool bSoulCloseup = false;
    static constexpr int32 DamageFrameCount = 4;
    static constexpr int32 ExtendedDamageFrameCount = 6;

    int32 DamageFramesPerHit() const { return bDamageStylesQA ? ExtendedDamageFrameCount : DamageFrameCount; }

    static FName DamageCaptureName(int32 Hit, const TCHAR* Stage)
    {
        return Hit==2 ? FName(*FString::Printf(TEXT("Damage2_%s"),Stage)) :
            FName(*FString::Printf(TEXT("Damage_%s"),Stage));
    }

    bool Expect(bool bCondition, const FString& Detail)
    {
        if (!bCondition) Finish(false, Detail);
        return bCondition;
    }

    void Finish(bool bPass, const FString& Detail)
    {
        if (bFinished) return;
        bFinished = true;
        UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA %s %s"), bPass ? TEXT("PASS") : TEXT("FAIL"), *Detail);
        FPlatformMisc::RequestExitWithStatus(false, bPass ? 0 : 1);
    }

    bool Capture(FName Name)
    {
        if (CaptureBase.IsEmpty() || Captures.Contains(Name) || FScreenshotRequest::IsScreenshotRequested()) return false;
        Captures.Add(Name);
        FScreenshotRequest::RequestScreenshot(CaptureBase+TEXT("_")+Name.ToString()+TEXT(".png"),false,false);
        return true;
    }

    bool VerifyGuardSphere(const AJXWallConcert& C, AJXWallPlayerController& PC,
        const FVector& Eye, int32 Width, int32 Height)
    {
        const auto* Film=C.WaterShield.Get();
        const FVector Centre=Film?Film->GetActorLocation():C.PlayerShieldFX->GetComponentLocation();
        const FVector Forward=Film?Film->Facing():C.PlayerShieldFX->GetForwardVector();
        const auto Surface=[&](FVector2D UV)
        {
            return Film?Film->SurfacePoint(UV):C.PlayerShieldFX->SurfacePoint(UV);
        };
        const double Radius = FVector::Dist(Centre, Surface(FVector2D::ZeroVector));
        const double Side = FVector::Dist(Centre, Surface(FVector2D(1., 0.)));
        const double Top = FVector::Dist(Centre, Surface(FVector2D(0., 1.)));
        const FVector CameraOffset = Eye - Centre;
        const APawn* Pawn = PC.GetPawn();
        if (!Expect(Pawn && Radius > 0. && FMath::IsNearlyEqual(Radius, Side, .1) && FMath::IsNearlyEqual(Radius, Top, .1) &&
            CameraOffset.Size() < Radius && FVector::Dist(Pawn->GetActorLocation(), Centre) < Radius,
            TEXT("the player and their camera must be inside the same spherical shield"))) return false;

        double ForwardMargin = 1.;
        for (const double X : {0.5, Width - 0.5})
        {
            for (const double Y : {0.5, Height - 0.5})
            {
                FVector RayOrigin, Ray;
                if (!Expect(PC.DeprojectScreenPositionToWorld(X, Y, RayOrigin, Ray),
                    TEXT("the gameplay viewport corner could not be deprojected"))) return false;
                const double Along = FVector::DotProduct(CameraOffset, Ray);
                const double Distance = -Along + FMath::Sqrt(Along * Along + Radius * Radius - CameraOffset.SizeSquared());
                const FVector SurfaceNormal = (CameraOffset + Ray * Distance) / Radius;
                // The donor shader draws the far intersection only on its forward hemisphere.
                ForwardMargin = FMath::Min(ForwardMargin, FVector::DotProduct(Forward, SurfaceNormal));
            }
        }
        if (!Expect(ForwardMargin > 0., TEXT("the donor shield must cover all four gameplay viewport corner rays"))) return false;
        UE_LOG(LogTemp, Display, TEXT("JX_CITY_GUARD_SPHERE viewport=%dx%d pitch=%.2f radius=%.2f cornerMargin=%.3f"),
            Width, Height, PC.GetControlRotation().Pitch, Radius, ForwardMargin);
        return true;
    }

    void ObserveGuardPresentation(AJXWallConcert& C, AJXWallPlayerController& PC)
    {
        if (C.Playhead < .25) return;
        // The song starts the preview. Once Space is down, both shields and the
        // hands animate in world seconds. Fixed-step PCM can run ahead of them.
        const double Now = C.GetWorld()->GetTimeSeconds();
        if (!Expect(C.PlayerHands[0] && C.PlayerHands[1] && C.PlayerHands[0]->DoesSocketExist(TEXT("upperarm_r")) && C.PlayerHands[1]->DoesSocketExist(TEXT("upperarm_r")) && C.PlayerShieldFX,
            TEXT("the skinned fists, forearms or shield were missing"))) return;
        if (!Expect(!C.bGuard && !C.IsBreachBossCombatOpen() && C.Blocks == 0,
            TEXT("the opening Space preview altered the City combat guard"))) return;
        if (GuardPreviewAt < 0.)
        {
            if (!FMath::IsNearlyZero(GuardProofPitch) && !FMath::IsNearlyEqual(PC.GetControlRotation().Pitch, double(GuardProofPitch), .05))
            {
                FRotator View = PC.GetControlRotation();
                View.Pitch = GuardProofPitch;
                PC.SetControlRotation(View);
                return;
            }
            for (int32 Side = 0; Side < 2; ++Side) GuardIdleHands[Side] = C.PlayerHands[Side]->GetComponentLocation();
            GuardPreviewAt = Now;
            Capture(TEXT("GuardIdle"));
            Key(PC, EKeys::SpaceBar, IE_Pressed);
            return;
        }
        if (GuardPreviewReleaseAt >= 0.)
        {
            if (Now < GuardPreviewReleaseAt + .30) return;
            const bool bReleased = !PC.IsInputKeyDown(EKeys::SpaceBar) && !C.PlayerShieldFX->IsGuarding() && C.PlayerShieldFX->GetLift() < .02f &&
                (!C.WaterShield.IsValid() || (!C.WaterShield->IsGuarding() && C.WaterShield->Lift < .02f && C.WaterShield->IsHidden())) &&
                C.PlayerHands[0]->GetComponentLocation().Equals(GuardIdleHands[0], .5) &&
                C.PlayerHands[1]->GetComponentLocation().Equals(GuardIdleHands[1], .5);
            Finish(bReleased, bReleased ? TEXT("opening Space raised the full donor guard and both hands returned on release; no block awarded") :
                TEXT("the shield or either fist did not return after releasing Space"));
            return;
        }
        if (Now < GuardPreviewAt + .28) return;
        FVector Eye;
        FRotator View;
        PC.GetPlayerViewPoint(Eye, View);
        const FVector ViewUp = View.RotateVector(FVector::UpVector);
        int32 Width = 0, Height = 0;
        PC.GetViewportSize(Width, Height);
        for (int32 Side = 0; Side < 2; ++Side)
        {
            const USkeletalMeshComponent& FistView = *C.PlayerHands[Side];
            const FVector Rise = FistView.GetComponentLocation() - GuardIdleHands[Side];
            FVector2D Pixel;
            const bool bProjected = PC.ProjectWorldLocationToScreen(FistView.GetComponentTransform().TransformPosition(FVector(0.,6.615,-1.5)), Pixel, true);
            if (!Expect(FistView.IsVisible() && FistView.GetSkeletalMeshAsset() && FVector::DotProduct(Rise, ViewUp) >= 8. &&
                FVector::DotProduct(FistView.GetRightVector(), ViewUp) >= .75 &&
                FVector::DotProduct(C.PlayerForearmAxis[Side], ViewUp) > .5 &&
                bProjected && Pixel.Y > 0. && Pixel.Y < Height && (Side == 0 ? Pixel.X > 0. && Pixel.X < Width*.5 :
                    Pixel.X > Width*.5 && Pixel.X < Width), TEXT("both fists must lift into the guard pose within the camera"))) return;
        }
        const float Lift = C.WaterShield.IsValid() ? C.WaterShield->Lift : C.PlayerShieldFX->GetLift();
        if (!Expect(PC.IsInputKeyDown(EKeys::SpaceBar) && C.HasRaisedPlayerShield() &&
            Lift > .95f && (!C.WaterBoltClass || C.WaterShield.IsValid()),
            FString::Printf(TEXT("Space did not fully raise the noncolliding shield (elapsed=%.3f lift=%.3f water=%d)"),
                Now - GuardPreviewAt, Lift, int32(C.WaterShield.IsValid())))) return;
        if (!Captures.Contains(TEXT("GuardRaised")) && !VerifyGuardSphere(C, PC, Eye, Width, Height)) return;
        if (Capture(TEXT("GuardRaised")) || FScreenshotRequest::IsScreenshotRequested()) return;
        GuardPreviewReleaseAt = Now;
        Key(PC, EKeys::SpaceBar, IE_Released);
    }

    bool VerifyMagePresentation(AJXWallConcert& C, AJXWallPlayerController& PC)
    {
        if (!bCheckMagePresentation) return true;
        auto* Body = C.CityMageBody.Get();
        if (!Expect(Body && Body->GetAnimInstance() && C.CityMageDown,
            TEXT("City mage, ward or pose instance was missing"))) return false;
        if (MageWardTestAt < 0.)
        {
            const AActor* Placement = C.Boss ? C.Boss->GetAttachParentActor() : nullptr;
            if (!Expect(Placement && Placement->ActorHasTag(TEXT("JX_CityMagePlacement")) &&
                Body->GetAnimInstance()->IsA<UJXCityMageAnimInstance>() &&
                C.CityMageFlightClips.Num() == 8 && C.CityMageHitClips.Num() == 5,
                TEXT("City mage did not use the placed start or the complete gallery pose set"))) return false;
            const FVector Center = Body->Bounds.Origin;
            FVector Eye;
            FRotator Look;
            PC.GetPlayerViewPoint(Eye, Look);
            const FVector ShieldSurface = Center + (Eye - Center).GetSafeNormal() * Body->Bounds.BoxExtent.GetMin();
            if (!Expect(C.PlayCityMageShieldImpact(ShieldSurface), TEXT("City ward rejected a preview impact"))) return false;
            C.TickCityMagePresentation();
            const AMageRuneWard* Ward = C.CityMageWard.Get();
            if (!Expect(Ward && Ward->IsSurfaceVisible() && !Ward->GetActorEnableCollision() &&
                Ward->GetSurfaceBounds().GetBox().IsInsideOrOn(Body->Bounds.GetBox().Min) &&
                Ward->GetSurfaceBounds().GetBox().IsInsideOrOn(Body->Bounds.GetBox().Max),
                TEXT("City ward does not surround the full posed boss"))) return false;
            PC.SetControlRotation((Center - Eye).Rotation());
            C.UpdateCityMageStaff(*Body, true, .8);
            const UNiagaraComponent* Staff = C.CityMageStaffFX.Get();
            const FVector PalmCenter = (Body->GetSocketLocation(TEXT("Hand_L")) + Body->GetSocketLocation(TEXT("Hand_R"))) * .5;
            if (!Expect(Staff && Staff->GetAsset() == C.CityMageStaffSystem && Staff->GetComponentLocation().Equals(PalmCenter, .1),
                TEXT("Wizard Staff was missing or not anchored between the mage's hands"))) return false;
            C.UpdateCityMageStaff(*Body, false, 0.);
            MageWardTestAt = C.Playhead;
            return false;
        }
        if (MageFallTestAt < 0.)
        {
            if (C.Playhead - MageWardTestAt >= .10) Capture(TEXT("MageWard"));
            if (C.Playhead - MageWardTestAt < .22) return false;
            const FBox Local = Body->CalcBounds(FTransform::Identity).GetBox();
            const FTransform BodyToWorld = Body->GetComponentTransform();
            const FVector Frontal = -Body->GetForwardVector();
            C.PlayCityMageHit(C.Playhead, BodyToWorld.TransformPosition(Local.GetCenter() - FVector(0, Local.GetExtent().Y, 0)), Frontal, false);
            if (!Expect(GetNameSafe(C.CityMageHitPose.Get()) == TEXT("attacked_Flying_Left"),
                TEXT("A strike to the left side did not use the left hit pose"))) return false;
            C.PlayCityMageHit(C.Playhead, BodyToWorld.TransformPosition(Local.GetCenter() + FVector(0, Local.GetExtent().Y, 0)), Frontal, false);
            if (!Expect(GetNameSafe(C.CityMageHitPose.Get()) == TEXT("attacked_Flying_Right"),
                TEXT("A strike to the right side did not use the right hit pose"))) return false;
            MageStartHeight = Body->GetComponentLocation().Z;
            MageFallTestAt = C.Playhead;
            C.StartCityMageDefeat(C.Playhead + .1);
            return false;
        }
        if (!Expect(C.CityMageDeathFX.IsValid() && C.CityMageDeathFX->GetAsset() == C.CityMageDeathSystem,
            TEXT("City defeat did not play Attack of Spirits"))) return false;
        if (!Expect(C.Playhead - MageFallTestAt < 8., TEXT("City defeat did not complete its descent in time"))) return false;
        if (C.CityMageDefeatStage != AJXWallConcert::ECityMageDefeatStage::Landed)
        {
            if (C.CityMageDefeatElapsed >= 3. && C.CityMageDefeatElapsed < 5.)
            {
                const double Height = Body->GetComponentLocation().Z;
                bMageDescentVerified = Height < MageStartHeight && Height > C.CityMageLandingPoint.Z &&
                    C.CityMageDeathFX->GetAttachParent() == Body && C.CityMageDeathFX->GetAttachSocketName() == TEXT("Chest");
                Capture(TEXT("MageBurst"));
            }
            else if (C.CityMageDefeatElapsed < 1.) Capture(TEXT("MageAirborne"));
            return false;
        }
        if (!Expect(bMageDescentVerified && C.CityMageDefeatElapsed >= 5.84 &&
            FMath::IsNearlyEqual(Body->GetComponentLocation().Z, C.CityMageLandingPoint.Z, .1),
            TEXT("City mage missed the spirits landing or its moving target"))) return false;
        if (C.CityMageFallElapsed < C.CityMageDown->GetPlayLength() - .03) return false;
        if (Capture(TEXT("MageLanded"))) return false;
        UE_LOG(LogTemp, Display, TEXT("JX_CITY_MAGE_QA PASS ward=full hits=left/right airborne=%.2f fall=%.1f"),
            C.CityMageDefeatElapsed, MageStartHeight - Body->GetComponentLocation().Z);
        return true;
    }

    void CaptureHandDamage(FViewport* Viewport)
    {
        const AJXWallConcert* C=DamageConcert.Get();
        if (bFinished || NextDamageFrame>=DamageFramesPerHit() || !C || !C->GetWorld() || !C->GetWorld()->GetGameViewport() ||
            C->GetWorld()->GetGameViewport()->Viewport!=Viewport || C->BreachDamageTime!=HandDamageAt) return;
        static constexpr double Ages[ExtendedDamageFrameCount]={.05,.18,.35,.55,.78,.98};
        static constexpr const TCHAR* Names[ExtendedDamageFrameCount]={TEXT("050ms"),TEXT("180ms"),TEXT("350ms"),TEXT("550ms"),TEXT("780ms"),TEXT("980ms")};
        const double Age=FPlatformTime::Seconds()-HandDamageAt;
        if (Age<Ages[NextDamageFrame]) return;
        if (!Expect(Age<Ages[NextDamageFrame]+.085,TEXT("missed one of the City viewport damage sample windows"))) return;
        const FName Frame=DamageCaptureName(ConfirmedHandHits,Names[NextDamageFrame]);
        if (!Capture(Frame)) return;
        UE_LOG(LogTemp,Display,TEXT("JX_CITY_DAMAGE_QA frame=%s age=%.4f pcm=%.4f hp=%d hit=%d seed=%u"),
            *Frame.ToString(),Age,C->Playhead,C->PlayerHP,ConfirmedHandHits,LastDamageSeed);
        ++NextDamageFrame;
    }

    static void Key(AJXWallPlayerController& PC, const FKey& Control, EInputEvent Edge)
    {
        PC.InputKey(FInputKeyEventArgs::CreateSimulated(Control, Edge, Edge==IE_Pressed ? 1.f : 0.f));
    }

    static void Click(AJXWallPlayerController& PC, const FKey& Control)
    {
        Key(PC,Control,IE_Pressed);
        Key(PC,Control,IE_Released);
    }

    static bool AimAndPunch(AJXWallPlayerController& PC, const FVector& Target, bool bLeft)
    {
        FVector Eye;
        FRotator View;
        PC.GetPlayerViewPoint(Eye,View);
        const FVector Direction=(Target-Eye).GetSafeNormal();
        if (Direction.IsNearlyZero()) return false;
        if (FVector::DotProduct(Direction,View.Vector())<.9995)
        {
            PC.SetControlRotation(Direction.Rotation());
            return false;
        }
        Click(PC,bLeft ? EKeys::LeftMouseButton : EKeys::RightMouseButton);
        return true;
    }

    static bool UsesAuthoredMaterials(const UPoseableMeshComponent& Mesh, const FAuthoredHandProbe& Probe)
    {
        if (Mesh.GetNumMaterials()!=Probe.Materials.Num()) return false;
        for (int32 Slot=0; Slot<Probe.Materials.Num(); ++Slot)
            if (Mesh.GetMaterial(Slot)!=Probe.Materials[Slot]) return false;
        return true;
    }

    void EditPlacementFixture(AJXCityHandPhase& Phase)
    {
        for (AActor* Actor : Phase.HandFormation)
        {
            if (!IsValid(Actor)) continue;
            auto* Hand=Actor->FindComponentByClass<UPoseableMeshComponent>();
            if (!IsValid(Hand) || Hand->GetSkinnedAsset()!=Phase.HandMesh.Get() || Hand->GetComponentScale().GetAbsMin()<=.01)
                continue;
            // The streamed actor's component-to-world cache may still be identity
            // before registration. Edit the saved root transform in that interval.
            FTransform Pose=Hand->GetRelativeTransform();
            if (Pose.GetLocation().X<1000. || Pose.GetScale3D().GetAbsMin()<=.01) continue;
            Pose.AddToTranslation(FVector(24.,-18.,11.));
            Pose.ConcatenateRotation(FRotator(7.,-14.,5.).Quaternion());
            Pose.NormalizeRotation();
            Pose.SetScale3D(Pose.GetScale3D()*FVector(1.20,.83,1.10));
            Hand->SetRelativeTransform(Pose,false,nullptr,ETeleportType::TeleportPhysics);
            EditedHand=Actor;
            EditedHandScale=Pose.GetScale3D();
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA edit_fixture actor=%s beforePrepare=1 location=%s scale=%s"),
                *Actor->GetName(),*Pose.GetLocation().ToString(),*EditedHandScale.ToString());
            return;
        }
    }

    bool ObserveAuthoredOpeningScenery(AJXWallConcert& C, const AJXCityHandPhase& Phase)
    {
        struct FFlightCube
        {
            FString Label;
            FVector Delta;
            float Start;
            float End;
        };
        static const TArray<FFlightCube> FlightCubes = {
            {TEXT("Cube_005"), FVector(0., -1500., 0.), 0.f, 9.f},
            {TEXT("Cube_004"), FVector(0., 1500., 0.), 0.f, 9.f},
            {TEXT("Cube_003"), FVector(0., 0., 2500.), 0.f, 15.f},
            {TEXT("Cube25"), FVector(0., -1000., 0.), 3.f, 9.f},
            {TEXT("Cube9"), FVector(0., 1000., 0.), 3.f, 9.f},
        };
        TSet<FString> VerifiedFlightCubes;
        TSet<FString> MissingStairs;
        for (int32 Index = 15; Index <= 24; ++Index)
            MissingStairs.Add(FString::Printf(TEXT("SM_Brutalist_01_Stairs_C%d"), Index));
        TSet<FString> MissingTop;
        for (const TCHAR* Label : ReferenceTopLabels) MissingTop.Add(Label);
        TArray<TPair<double, double>> TopSchedule;
        int32 FlightBackdropCount = 0;
        bool bFlightBackdropTopVerified = false;
        const double FlightStart = Phase.GetMageEntranceFlightStartTime();
        const FTransform& LevelTransform = C.Stream->LevelTransform;
        int32 Cars = 0, EarlyRise = 0, FlyingColumns = 0, LateLower = 0;
        int32 RotatingCars = 0, DecalPillars = 0;
        int32 SetDownCounts[3] = {};
        for (const FJXCityOpeningActor& Entry : Phase.OpeningActors)
        {
            AActor* Actor = Entry.Actor.Get();
            const FTransform OpeningPose = Entry.StartPose * Phase.GetActorTransform();
            const FTransform BossPose = Entry.EndPose * Phase.GetActorTransform();
            const bool bStairRise = !Entry.bRelativeToBossFlight && Entry.StartSeconds == 0.f && Entry.EndSeconds == 88.f;
            if (!Expect(IsValid(Actor) && Actor->GetLevel() == Phase.GetLevel() && Actor->IsHidden() == Entry.bRevealWithSetDown &&
                Actor->GetActorTransform().Equals(OpeningPose, .1) &&
                (bStairRise || Entry.bRelativeToBossFlight || Entry.bHeavySetDown || Entry.bRevealWithSetDown || Entry.EndSeconds == 132.f),
                TEXT("a City opening prop did not begin at its saved variant pose in the main level"))) return false;

            const bool bRises = BossPose.GetLocation().Z > OpeningPose.GetLocation().Z;
            if (bStairRise)
            {
                const FVector Start = LevelTransform.InverseTransformPosition(OpeningPose.GetLocation());
                const FVector Delta = LevelTransform.InverseTransformVector(BossPose.GetLocation() - OpeningPose.GetLocation());
                if (!Expect(MissingStairs.Remove(Actor->GetActorLabel(false)) == 1 &&
                    !Entry.bRetireAfterEnd && !Entry.bRevealWithSetDown && !Entry.bHeavySetDown && Entry.DecalFadeSeconds == 0.f &&
                    FMath::IsNearlyEqual(Start.Z, -631.63546, .01) && Delta.Equals(FVector(0., 0., 393.), .01) &&
                    OpeningPose.GetScale3D().Equals(BossPose.GetScale3D(), .001) &&
                    OpeningPose.GetRotation().AngularDistance(BossPose.GetRotation()) < .001,
                    FString::Printf(TEXT("Incorrect City stair rise for %s"), *Actor->GetActorLabel(false)))) return false;
            }
            else if (Entry.bRevealWithSetDown)
            {
                const FVector Delta = LevelTransform.InverseTransformVector(BossPose.GetLocation() - OpeningPose.GetLocation());
                if (!Expect(MissingTop.Remove(Actor->GetActorLabel(false)) == 1 &&
                    !Entry.bRelativeToBossFlight && !Entry.bHeavySetDown && !Entry.bRetireAfterEnd && Entry.DecalFadeSeconds == 0.f &&
                    Delta.Equals(FVector(0., 0., -800.), .1) && FMath::IsNearlyEqual(Entry.EndSeconds - Entry.StartSeconds, 2.5f, .0001f) &&
                    OpeningPose.GetScale3D().Equals(BossPose.GetScale3D(), .001) &&
                    OpeningPose.GetRotation().AngularDistance(BossPose.GetRotation()) < .001,
                    FString::Printf(TEXT("%s does not have its own silent TOP reveal and vertical drop"), *Actor->GetActorLabel(false)))) return false;
                FVector Origin, Extent;
                Actor->GetActorBounds(false, Origin, Extent);
                const double SavedBoundsCenterZ = LevelTransform.InverseTransformPosition(
                    Origin + BossPose.GetLocation() - OpeningPose.GetLocation()).Z;
                TopSchedule.Emplace(Entry.StartSeconds, SavedBoundsCenterZ);
            }
            else if (Entry.bRelativeToBossFlight)
            {
                const FVector Delta = LevelTransform.InverseTransformVector(BossPose.GetLocation() - OpeningPose.GetLocation());
                const FString& Label = Actor->GetActorLabel(false);
                if (!Expect(!Entry.bHeavySetDown && Entry.DecalFadeSeconds == 0.f &&
                    OpeningPose.GetScale3D().Equals(BossPose.GetScale3D(), .001) &&
                    OpeningPose.GetRotation().AngularDistance(BossPose.GetRotation()) < .001,
                    TEXT("Boss flight scenery must keep its original scale and orientation"))) return false;
                if (Entry.bRetireAfterEnd)
                {
                    const FFlightCube* Cube = FlightCubes.FindByPredicate([&Label](const FFlightCube& Expected)
                        { return Expected.Label == Label; });
                    if (!Expect(Cube && !VerifiedFlightCubes.Contains(Label) && Delta.Equals(Cube->Delta, .1) &&
                        Entry.StartSeconds == Cube->Start && Entry.EndSeconds == Cube->End,
                        FString::Printf(TEXT("%s has the wrong Boss flight displacement or timing"), *Label))) return false;
                    VerifiedFlightCubes.Add(Label);
                }
                else
                {
                    if (!Expect(Actor->GetFolderPath() == TEXT("W1") && Delta.Equals(FVector(0., 0., 3687.2669949218753), .1) &&
                        Entry.StartSeconds == 0.f && Entry.EndSeconds == 9.f,
                        FString::Printf(TEXT("%s has the wrong W1 rise or flight interval"), *Label))) return false;
                    ++FlightBackdropCount;
                    if (Label == TEXT("Archivolt_CoursedReveal"))
                    {
                        FVector Origin, Extent;
                        Actor->GetActorBounds(false, Origin, Extent);
                        const double InitialTopZ = LevelTransform.InverseTransformPosition(Origin + FVector::UpVector * Extent.Z).Z;
                        bFlightBackdropTopVerified = Expect(FMath::IsNearlyEqual(InitialTopZ, -1000., .2),
                            TEXT("Archivolt_CoursedReveal geometry did not begin at top Z=-1000 cm"));
                        if (!bFlightBackdropTopVerified) return false;
                    }
                }
            }
            else if (Entry.bHeavySetDown)
            {
                const int32 Group = FMath::RoundToInt((Entry.StartSeconds - 118.f) / 3.f);
                const double Height = OpeningPose.GetLocation().Z - BossPose.GetLocation().Z;
                if (!Expect(Group >= 0 && Group < 3 && Entry.StartSeconds == 118.f + 3.f * Group &&
                    Entry.EndSeconds == Entry.StartSeconds + 3.f && !Entry.bRetireAfterEnd && Entry.DecalFadeSeconds == 0.f &&
                    FMath::IsNearlyEqual(Height, 2383., .1), TEXT("a TOP_MOVE building has the wrong descent or interval"))) return false;
                ++SetDownCounts[Group];
            }
            else if (Entry.bRetireAfterEnd)
            {
                ++FlyingColumns;
                const double StartZ = LevelTransform.InverseTransformPosition(OpeningPose.GetLocation()).Z;
                const double EndZ = LevelTransform.InverseTransformPosition(BossPose.GetLocation()).Z;
                if (!Expect(Entry.StartSeconds == 88.f && FMath::IsNearlyEqual(StartZ, 5576., .2) &&
                    FMath::IsNearlyEqual(EndZ, 18500., .2), TEXT("a City Z2 column has incorrect authored travel"))) return false;
            }
            else if (Entry.StartSeconds == 88.f && bRises) ++EarlyRise;
            else if (Entry.StartSeconds == 121.f && bRises)
            {
                ++Cars;
                if (OpeningPose.GetRotation().AngularDistance(BossPose.GetRotation()) > .003) ++RotatingCars;
            }
            else if (Entry.StartSeconds == 121.f && BossPose.GetLocation().Z < OpeningPose.GetLocation().Z) ++LateLower;
            else if (!Expect(false, FString::Printf(TEXT("unrecognized City opening travel: %s"), *Actor->GetActorLabel(false)))) return false;

            if (Entry.DecalFadeSeconds > 0.f)
            {
                ++DecalPillars;
                const int32 CountBefore = OpeningRunes.Num();
                for (UMeshComponent* Mesh : TInlineComponentArray<UMeshComponent*>(Actor))
                {
                    for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
                    {
                        FOpeningRuneProbe Probe{Mesh, Slot, Entry.EndSeconds - Entry.DecalFadeSeconds, Entry.EndSeconds};
                        float Opacity = 0.f;
                        if (!Probe.ReadOpacity(Opacity)) continue;
                        if (!Expect(Mesh->IsRegistered() && Mesh->IsVisible() && FMath::IsNearlyEqual(Opacity, 1.f),
                            TEXT("a City rune pillar did not begin fully visible"))) return false;
                        OpeningRunes.Add(Probe);
                    }
                }
                if (!Expect(OpeningRunes.Num() == CountBefore + 1, TEXT("a City rune pillar is missing its baked rune material"))) return false;
            }
            const double TimeOffset = Entry.bRelativeToBossFlight ? FlightStart : 0.;
            OpeningScenery.Add({Actor, OpeningPose, BossPose, TimeOffset + Entry.StartSeconds, TimeOffset + Entry.EndSeconds,
                Entry.bRetireAfterEnd, Entry.bHeavySetDown, Entry.bRelativeToBossFlight, Entry.bRevealWithSetDown});
        }
        if (!Expect(MissingStairs.IsEmpty(), TEXT("City must raise both stair banks C15-C24 from 0 to 88 seconds"))) return false;
        int32 FixedCount = 0;
        for (AActor* Fixed : Phase.GetLevel()->Actors)
        {
            if (!IsValid(Fixed) || !Fixed->ActorHasTag(TEXT("JX_CitySettled"))) continue;
            ++FixedCount;
            MissingTop.Remove(Fixed->GetActorLabel(false));
            if (!Expect(!Fixed->IsHidden() && Fixed->GetRootComponent() && Fixed->GetRootComponent()->IsVisible() &&
                !Phase.OpeningActors.ContainsByPredicate([Fixed](const FJXCityOpeningActor& Item)
                    { return Item.Actor.Get() == Fixed; }), TEXT("a settled City building is hidden or animated"))) return false;
        }
        if (!Expect(FixedCount == 98 && MissingTop.IsEmpty() && TopSchedule.IsEmpty() && Phase.OpeningActors.Num()==28,
            TEXT("City requires all fixed towers, overhead buildings and raised wards at start"))) return false;
        if (!Expect(Phase.HasMagePresentation() && VerifiedFlightCubes.Num() == FlightCubes.Num() && FlightBackdropCount == 6 &&
            bFlightBackdropTopVerified && FMath::IsNearlyEqual(FlightStart, 125.15, .001),
            TEXT("City needs five flight-driven cubes and all six W1 actors anchored to the authored Mage flight"))) return false;
        if (!Expect(Cars == 7 && RotatingCars > 0 && EarlyRise == 0 && FlyingColumns == 0 && LateLower == 0 && DecalPillars == 0,
            FString::Printf(TEXT("City opening actor groups are incomplete: cars=%d rotating=%d Z1=%d Z2=%d Z3=%d runePillars=%d"),
                Cars, RotatingCars, EarlyRise, FlyingColumns, LateLower, DecalPillars))) return false;
        if (!Expect(SetDownCounts[0] + SetDownCounts[1] + SetDownCounts[2] == 0,
            TEXT("City overhead buildings must remain settled"))) return false;
        const bool bHasProjectedRunes = Phase.GetLevel()->Actors.ContainsByPredicate([](const AActor* Actor)
        {
            return IsValid(Actor) && Actor->ActorHasTag(TEXT("JX_CityPillarRune"));
        });
        if (!Expect(!bHasProjectedRunes && Phase.GetHandPlacements().Num() == C.AstralEyeBeats.Num(),
            TEXT("City opening must omit retired rune pillars and match the active hand chart"))) return false;
        UE_LOG(LogTemp, Display, TEXT("JX_CITY_VARIANT_QA opening cars=%d rotating=%d Z1=%d Z2=%d Z3=%d runePillars=%d projectedRunes=0 hands=%d"),
            Cars, RotatingCars, EarlyRise, FlyingColumns, LateLower, DecalPillars, Phase.GetHandPlacements().Num());
        UE_LOG(LogTemp, Display, TEXT("JX_CITY_SETDOWN_QA authored group1=%d group2=%d group3=%d"),
            SetDownCounts[0], SetDownCounts[1], SetDownCounts[2]);
        UE_LOG(LogTemp, Display, TEXT("JX_CITY_BOSS_SCENERY_QA authored anchor=%.3f cubes=%d W1=%d archivoltTop=-1000.0"),
            FlightStart, VerifiedFlightCubes.Num(), FlightBackdropCount);
        UE_LOG(LogTemp, Display, TEXT("JX_CITY_TOP_SEQUENCE_QA authored hidden=%d first=68.000 finish=121.000"), TopSchedule.Num());
        OpeningFirstRun = C.PlaybackRun;
        return true;
    }

    void ObserveOpeningSceneryMotion(double Now)
    {
        if (bOpeningScenerySettled) return;
        int32 Settled = 0, TopSettled = 0;
        for (FOpeningSceneryProbe& Probe : OpeningScenery)
        {
            AActor* Actor = Probe.Actor.Get();
            if (!Expect(IsValid(Actor), TEXT("a City opening prop no longer exists for retry"))) return;
            const FTransform Actual = Actor->GetActorTransform();
            const double TotalRotation = Probe.OpeningPose.GetRotation().AngularDistance(Probe.BossPose.GetRotation());
            const FVector Start = Probe.OpeningPose.GetLocation();
            const FVector Delta = Probe.BossPose.GetLocation() - Start;
            const double Travel = FVector::DotProduct(Actual.GetLocation() - Start, Delta) / Delta.SizeSquared();
            if (Probe.bRevealWithSetDown)
            {
                if (Actor->IsHidden() != (Now < Probe.BeginsAt) || Travel > 1.00005 ||
                    Travel + .00005 < Probe.LastTravel || !Actual.GetLocation().Equals(Start + Delta * Travel, .2))
                {
                    Finish(false, FString::Printf(TEXT("TOP actor %s revealed outside its gate or drifted from its drop at %.3f"),
                        *Actor->GetActorLabel(false), Now));
                    return;
                }
                Probe.LastTravel = Travel;
            }
            const bool bStairRise = Probe.BeginsAt == 0. && Probe.EndsAt == 88.;
            if (bStairRise || Probe.bRelativeToBossFlight)
            {
                const double Alpha = FMath::SmoothStep(Probe.BeginsAt, Probe.EndsAt, Now);
                if (!Actual.GetLocation().Equals(Start + Delta * Alpha, .2) ||
                    (bStairRise && (Actor->IsHidden() || !Actual.GetRotation().Equals(Probe.OpeningPose.GetRotation(), .001) ||
                        !Actual.GetScale3D().Equals(Probe.OpeningPose.GetScale3D(), .001))))
                {
                    Finish(false, FString::Printf(TEXT("City scenery %s is not on its synchronized path at %.3f"),
                        *Actor->GetActorLabel(false), Now));
                    return;
                }
                if (bStairRise || Now < Probe.EndsAt - .03)
                    for (const UPrimitiveComponent* Part : TInlineComponentArray<UPrimitiveComponent*>(Actor))
                        if (!Expect(Part->IsRegistered(), TEXT("City scenery unexpectedly lost a render component"))) return;
            }
            if (Probe.bHeavySetDown && Now >= Probe.BeginsAt && Now <= Probe.EndsAt + .03)
            {
                if (!Expect(Travel <= 1.00005 && Travel + .00005 >= Probe.LastTravel,
                    TEXT("a TOP_MOVE building reversed or overshot before settling"))) return;
                Probe.ObserveSetDownSpeed(Now - Probe.BeginsAt, Travel);
            }
            if (Now < Probe.BeginsAt - .03)
            {
                if (!Expect(Actual.Equals(Probe.OpeningPose, .1), TEXT("a City opening prop moved before its gate"))) return;
            }
            else if (Now > Probe.BeginsAt + .5 && Now < Probe.EndsAt - .5)
            {
                Probe.bSawMotion |= !Actor->IsHidden() && Travel > .03 && Travel < .97;
                Probe.bSawRotation |= Actual.GetRotation().AngularDistance(Probe.OpeningPose.GetRotation()) > .03 * TotalRotation &&
                    Actual.GetRotation().AngularDistance(Probe.BossPose.GetRotation()) > .03 * TotalRotation;
            }
            else if (Now > Probe.EndsAt + .03)
            {
                if (!Probe.bSawMotion || (TotalRotation > .003 && !Probe.bSawRotation) ||
                    Actor->IsHidden() != Probe.bRetires || !Actual.Equals(Probe.BossPose, .1))
                {
                    Finish(false, FString::Printf(TEXT("City prop %s did not animate and settle in its final state"), *Actor->GetActorLabel(false)));
                    return;
                }
                if (Probe.bHeavySetDown && !Probe.SawWeightedLanding())
                {
                    Finish(false, FString::Printf(TEXT("TOP_MOVE %s did not demonstrate the weighted stop: launch=%.3f cruise=%.3f approach=%.3f brake=%.3f"),
                        *Actor->GetActorLabel(false), Probe.LaunchSpeed, Probe.CruiseSpeed, Probe.ContactApproachSpeed, Probe.BrakeSpeed));
                    return;
                }
                if (Probe.bRetires)
                    for (const UPrimitiveComponent* Part : TInlineComponentArray<UPrimitiveComponent*>(Actor))
                        if (!Expect(!Part->IsRegistered(), TEXT("a retired City prop still has a registered render component"))) return;
                if (Probe.bRevealWithSetDown)
                {
                    for (const UPrimitiveComponent* Part : TInlineComponentArray<UPrimitiveComponent*>(Actor))
                        if (!Expect(Part->IsRegistered(), TEXT("a landed TOP actor lost a render component"))) return;
                    ++TopSettled;
                }
                ++Settled;
            }
        }
        if (Now >= 44. && Now < 45.) Capture(TEXT("StairsMidRise"));
        if (Now >= 88. && Now < 89.) Capture(TEXT("StairsSettled"));
        if (Now > 70. && Now < 71.) Capture(TEXT("TopSequenceEarly"));
        if (Now > 90. && Now < 92.) Capture(TEXT("OpeningEarlyRise"));
        if (Now > 119.5 && Now < 120.) Capture(TEXT("TopMoveDescent"));
        if (Now > 124. && Now < 126.) Capture(TEXT("OpeningLateMotion"));
        if (Now > 132.1 && Now < 133.) Capture(TEXT("OpeningBossState"));
        if (!bTopSequenceVerified && TopSettled == ReferenceTopCount)
        {
            bTopSequenceVerified = true;
            Capture(TEXT("TopSequenceSettled"));
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_TOP_SEQUENCE_QA landed visible=%d pcm=%.3f"), TopSettled, Now);
        }
        if (!bOpeningScenerySettled && Settled == OpeningScenery.Num())
        {
            bOpeningScenerySettled = true;
            Capture(TEXT("BossFlightScenerySettled"));
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_VARIANT_QA settled pcm=%.3f actors=%d"), Now, Settled);
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_SETDOWN_QA overhead and raised buildings stay static"));
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_BOSS_SCENERY_QA synchronized W1 rise and all five render retirements pcm=%.3f"), Now);
        }
    }

    void ObserveOpeningRunes(double Now)
    {
        if (bOpeningRunesVerified) return;
        int32 Retired = 0;
        for (FOpeningRuneProbe& Probe : OpeningRunes)
        {
            float Opacity = 0.f;
            if (Now < Probe.FadeStart - .03)
            {
                if (!Expect(Probe.ReadOpacity(Opacity) && FMath::IsNearlyEqual(Opacity, 1.f, .02f),
                    TEXT("a baked City rune faded before its start time"))) return;
            }
            else if (Now >= Probe.FadeStart && Now < Probe.FadeEnd - .03)
            {
                if (!Expect(Probe.ReadOpacity(Opacity) && Probe.Mesh->IsRegistered() && Opacity <= Probe.PreviousOpacity + .02f,
                    TEXT("City rune opacity did not fade gradually while visible"))) return;
                Probe.bSawFade |= Opacity > .1f && Opacity < .9f;
                Probe.PreviousOpacity = Opacity;
                if (Opacity > .30f && Opacity < .70f) Capture(TEXT("OpeningRunesMidFade"));
            }
            else if (Now > Probe.FadeEnd + .03)
            {
                if (!Expect(Probe.bSawFade && Probe.PreviousOpacity < .12f && Probe.Mesh.IsValid() && !Probe.Mesh->IsRegistered(),
                    TEXT("a baked City rune did not fade out and unregister with its pillar"))) return;
                ++Retired;
            }
        }
        if (Retired == OpeningRunes.Num())
        {
            bOpeningRunesVerified = true;
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_VARIANT_QA rune fade and render retirement pcm=%.3f pillars=%d"), Now, Retired);
        }
    }

    void ObserveOpeningRetry(AJXWallConcert& C, AJXWallPlayerController& PC, double PlatformNow)
    {
        if (C.State == AJXWallConcert::EState::Paused)
        {
            Click(PC, EKeys::Enter);
            return;
        }
        if (C.State == AJXWallConcert::EState::Rules)
        {
            Click(PC, EKeys::Enter);
            return;
        }
        if (C.State != AJXWallConcert::EState::Playing || C.PlaybackRun == OpeningFirstRun) return;
        if (bSimulatePCM && SimulatedPCMStart < 0.)
        {
            C.StopAudio();
            SimulatedPCMStart = PlatformNow - C.Playhead;
            C.LastPCMTime = C.Playhead + C.OutputLead();
            C.LastAudioUpdate = PlatformNow;
        }
        if (C.bAwaitingPCM) return;
        const AJXCityHandPhase* Phase = C.CityHandPhase.Get();
        if (!Expect(Phase && C.Playhead < 2. && C.PlayerHP == StartingHP && C.Boss && C.Boss->IsHidden(),
            TEXT("retry did not return to the start of City"))) return;
        for (const FOpeningSceneryProbe& Probe : OpeningScenery)
        {
            const AActor* Actor = Probe.Actor.Get();
            if (!Expect(Actor && Actor->IsHidden() == Probe.bRevealWithSetDown && Actor->GetActorTransform().Equals(Probe.OpeningPose, .1),
                TEXT("retry did not restore an opening prop"))) return;
        }
        for (const auto& Pair : AuthoredHands)
        {
            const UPoseableMeshComponent* Hand = Pair.Key;
            if (!Expect(IsValid(Hand) && Hand->GetComponentTransform().Equals(Pair.Value.Pose, .1) && UsesAuthoredMaterials(*Hand, Pair.Value),
                TEXT("retry did not restore an authored City hand or its materials"))) return;
        }
        for (const FOpeningRuneProbe& Probe : OpeningRunes)
        {
            float Opacity = 0.f;
            if (!Expect(Probe.ReadOpacity(Opacity) && Probe.Mesh->IsRegistered() && FMath::IsNearlyEqual(Opacity, 1.f),
                TEXT("retry did not restore the baked City rune visibility and render components"))) return;
        }
        UE_LOG(LogTemp, Display, TEXT("JX_CITY_VARIANT_QA retry pcm=%.3f actors=%d hands=%d runePillars=%d"),
            C.Playhead, OpeningScenery.Num(), AuthoredHands.Num(), OpeningRunes.Num());
        UE_LOG(LogTemp, Display, TEXT("JX_CITY_TOP_SEQUENCE_QA retry kept the static TOP layout"));
        Finish(true, TEXT("City opening transition, original hand combat, Boss first block, and retry passed"));
    }

    bool ObserveStage(AJXWallConcert& C, AJXWallPlayerController& PC, AJXCityHandPhase& Phase)
    {
        if (!Expect(C.Track && C.Track->Rate==48000 && FMath::IsNearlyEqual(C.Track->Seconds(),197.75,.015) &&
            FMath::IsNearlyEqual(double(Phase.LastHandBeat),108.,.001) &&
            FMath::IsNearlyEqual(double(Phase.FirstBossAttack),130.034,.001),
            TEXT("City did not enter the saved hand/Boss timeline on the 197.75s PCM track"))) return false;
        const auto* Entrance=C.Notes.FindByPredicate([](const auto& Note){return Note.Id==AJXWallConcert::CityEntranceCueName();});
        if (!Expect(Entrance && !Entrance->Attack && FMath::IsNearlyEqual(C.ChartWindow.EntranceGuard,FirstGuardBeat,1.e-8) &&
            Entrance->DefenseBeat==C.ChartWindow.EntranceGuard &&
            FMath::IsNearlyEqual(C.GuardPerfectCueTime(Entrance->Time),C.ChartWindow.EntranceGuard,1.e-8),
            TEXT("City's fixed guard and the playable entrance cue must both land at 131.864 s"))) return false;
        if (!Expect(IsValid(C.Boss.Get()) && C.Boss.Get()==Phase.ResolveBoss(true) && C.Boss->IsHidden() && Phase.GetHandPlacements().Num()>=18,
            TEXT("City opened without the expected encounter proxy or authored hand templates"))) return false;
        if (bUsePlacementFixture)
        {
            const auto* Edited=EditedHand.IsValid() ? EditedHand->FindComponentByClass<UPoseableMeshComponent>() : nullptr;
            if (!Expect(Edited && Edited->GetComponentScale().Equals(EditedHandScale,.005),
                TEXT("the test hand transform change did not reach the streamed round before preparation"))) return false;
        }
        StartingHP=C.PlayerHP;
        StartingAim=PC.GetControlRotation();
        for (AActor* Actor : Phase.HandFormation)
        {
            if (!IsValid(Actor)) continue;
            const auto* Hand=Actor->FindComponentByClass<UPoseableMeshComponent>();
            if (!IsValid(Hand) || Hand->GetSkinnedAsset()!=Phase.HandMesh.Get() || Hand->GetComponentScale().GetAbsMin()<=.01)
                continue;
            const FTransform Pose=Hand->GetComponentTransform();
            if (!Expect(Phase.GetHandPlacements().ContainsByPredicate([&Pose](const FJXCityHandPlacement& Saved)
                { return Saved.Pose.Equals(Pose,.005); }),TEXT("City omitted a placed hand component transform from the game formation"))) return false;
            FAuthoredHandProbe& Probe=AuthoredHands.Add(Hand);
            Probe.Pose=Pose;
            for (int32 Slot=0; Slot<Hand->GetNumMaterials(); ++Slot) Probe.Materials.Add(Hand->GetMaterial(Slot));
        }
        if (!Expect(AuthoredHands.Num()==Phase.GetHandPlacements().Num() && AuthoredHands.Num()==C.AstralEyeBeats.Num(),
            TEXT("City source formation did not expose all placed skinned components for direct gameplay use"))) return false;
        if (bCheckOpeningScenery && !ObserveAuthoredOpeningScenery(C, Phase)) return false;
        for (AActor* Actor : Phase.RevealActors)
            if (IsValid(Actor)) DelayedActors.Add({Actor,Actor->GetActorTransform()});
        const bool bHasFlightBackdrop = Phase.OpeningActors.ContainsByPredicate([](const FJXCityOpeningActor& Entry)
            { return Entry.bRelativeToBossFlight && !Entry.bRetireAfterEnd && IsValid(Entry.Actor.Get()); });
        for (AActor* Actor : Phase.GetLevel()->Actors)
        {
            if (!IsValid(Actor) || Actor==C.Boss.Get()) continue;
            for (ULightComponentBase* Light : TInlineComponentArray<ULightComponentBase*>(Actor))
                if (Light->Intensity>UE_SMALL_NUMBER) Lights.Add(Light,Light->Intensity);
            if (Actor->IsHidden()) continue;
            for (const UStaticMeshComponent* Mesh : TInlineComponentArray<UStaticMeshComponent*>(Actor))
            {
                if (Mesh->GetStaticMesh() && Mesh->IsVisible() && !Mesh->bHiddenInGame && Mesh->bRenderInMainPass)
                {
                    ++OpeningSkySceneryCount;
                    break;
                }
            }
        }
        if (!Expect((bHasFlightBackdrop || !DelayedActors.IsEmpty()) && OpeningSkySceneryCount>DelayedActors.Num() && !Lights.IsEmpty(),
            TEXT("City opening did not retain the surrounding scenery and lights while reserving transition pieces"))) return false;
        UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA settings song=0 pcmLength=%.3f lastHand=%.3f bossAttack=%.3f authoredHands=%d visibleScenery=%d delayed=%d lights=%d"),
            C.Track->Seconds(),double(Phase.LastHandBeat),double(Phase.FirstBossAttack),Phase.GetHandPlacements().Num(),
            OpeningSkySceneryCount,DelayedActors.Num(),Lights.Num());
        return true;
    }

    void ObserveOpening(AJXWallConcert& C, AJXWallPlayerController& PC, AJXAstralOculusSwarm& Swarm)
    {
        const double Now=C.Playhead;
        if (!bOpened)
        {
            if (BreachClick >= 0.)
            {
                if (!Expect(!C.ContactFlash->IsVisible(), TEXT("Opening punch showed the prototype contact sphere"))) return;
                for (const auto& Shot : C.OutgoingShots)
                {
                    if (!Shot.bActive) continue;
                    const auto* Wave = Shot.FlightVisual.Get();
                    const AJXWaterBolt* Tide = Shot.WaterFlight.Get();
                    const FVector WaterPosition=Shot.Position+Shot.VisualOffset*
                        (1.-FMath::SmoothStep(0.,FMath::Min(.065,Shot.Duration),Tide?double(Tide->TravelAge):0.));
                    bool bAligned = C.WaterBoltClass
                        ? Tide && !Wave && Tide->bTravelling && !Tide->GetActorEnableCollision() && Tide->WaterCenter.Equals(WaterPosition, .01)
                        : Wave && !Tide && !Wave->GetActorEnableCollision() && Wave->GetActorLocation().Equals(Shot.Position, .01);
                    if (C.FireGlove)
                    {
                        // The meteor simulates at the launch point. Its streak follows the
                        // visual position until the hand offset rejoins the physical sweep.
                        const auto* Flight = C.FireGlove->Flights.Find(Shot.Order);
                        const auto* Streak = Flight ? Flight->Lines.Get() : nullptr;
                        const auto* Meteor = Flight ? Flight->Meteor.Get() : nullptr;
                        bAligned = !Wave && !Tide && Streak && Meteor && Streak->IsVisible() &&
                            Streak->GetCollisionEnabled() == ECollisionEnabled::NoCollision &&
                            Meteor->GetComponentLocation().Equals(Shot.From + Shot.VisualOffset, .01) &&
                            (Now - Shot.Spawn < .065 || Streak->GetComponentLocation().Equals(Shot.Position, .01));
                    }
                    if (!Expect(bAligned, TEXT("Opening punch lost its visual or diverged from the sweep"))) return;
                    if (Now > BreachClick + .035) Capture(TEXT("PlayerPunch"));
                }
            }
            if (!C.bAstralPlayerOpened)
            {
                if (!Expect(C.Room->GetStruckShardCount()==0,TEXT("City wall opened before the player's first punch"))) return;
                if (Now>.26 && Now<.72) Capture(TEXT("Intact"));
                if (Now>=.82 && BreachClick<0.)
                {
                    BreachClick=Now;
                    Click(PC,EKeys::LeftMouseButton);
                }
                if (BreachClick>=0. && Now>BreachClick+1.7) Finish(false,TEXT("City's standard left mouse did not break the first wall"));
            }
            else
            {
                int32 Total,OpenCount,Largest,Unsupported;
                C.Room->GetAstralFractureTopology(Total,OpenCount,Largest,Unsupported);
                bOpened=Expect(BreachClick>=0. && C.Room->GetOpenFraction(0)>.22f && C.Room->GetOpenFraction(1)>0.f &&
                    C.Room->GetOpenFraction(3)>0.f && C.Room->GetOpenFraction(4)>0.f && C.Room->GetOpenFraction(2)<.001f &&
                    OpenCount==1 && Largest==C.Room->GetStruckShardCount() && Unsupported==0,
                    TEXT("City's first hit did not uncover one supported front/side/roof breach"));
                if (!bOpened) return;
                UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA wall pcm=%.3f triangles=%d opened=%d unsupported=%d"),Now,Total,Largest,Unsupported);
                Capture(TEXT("WallBreach"));
            }
        }
        if (Now<FreeWallEndsAt)
        {
            FJXAstralOculusPrompt Prompt;
            TArray<FJXAstralOculusPrompt> Following;
            const bool bVisible=Swarm.GetPrompt(Now,Prompt,FVector::ZeroVector,FVector::ZeroVector,&Following);
            const bool bGuideOnly=Now<FirstGuideAt ? !bVisible :
                bVisible && !Prompt.bCanStrike && Prompt.CueTime==FirstHandBeat && Following.IsEmpty();
            if (!Expect(bGuideOnly && C.Attacks==0 && C.Blocks==0 && C.Misses==0 && C.PlayerHP==StartingHP,
                FString::Printf(TEXT("Unexpected City preview or scoring during free break at %.3f"),Now))) return;
            LastFreeFrame=Now;
            if (Now>22.2 && Now<22.8) Capture(TEXT("FreeWall"));
        }
        else if (!bIntroClear)
        {
            bIntroClear=Expect(LastFreeFrame>FreeWallEndsAt-.25,TEXT("City's free-wall stage was not sampled up to 25s"));
            if (bIntroClear) UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA free_wall lastFrame=%.3f"),LastFreeFrame);
        }
    }

    void ObserveOpeningFlights(const AJXAstralOculusSwarm& Swarm, double Now)
    {
        if (CompletedOpeningFlights == OpeningFlightCount) return;
        const double FullApproach = FMath::Clamp(double(Swarm.ApproachSeconds),1.,8.);
        for (int32 Index=0; Index<FMath::Min(OpeningFlightCount,Swarm.Eyes.Num()); ++Index)
        {
            FOpeningFlightProbe& Probe=OpeningFlights[Index];
            const auto& Hand=Swarm.Eyes[Index];
            if (Probe.bComplete || Hand.State==EJXAstralOculusState::Formation) continue;
            const double Duration=Hand.Cue.Time-Hand.LaunchTime;
            if (!Expect(FMath::IsNearlyEqual(Duration,FullApproach,.001),
                FString::Printf(TEXT("City hand %d flew in %.3fs, expected %.3fs"),Index,Duration,FullApproach))) return;
            if (Hand.State==EJXAstralOculusState::Preview)
            {
                const double Step=Now-Probe.LastTime;
                if (Probe.LastTime>=0. && Step>UE_DOUBLE_SMALL_NUMBER)
                    Probe.PeakSpeed=FMath::Max(Probe.PeakSpeed,FVector::Dist(Hand.LastPosition,Probe.LastPalm)/Step);
                Probe.LastPalm=Hand.LastPosition;
                Probe.LastTime=Now;
                ++Probe.Samples;
                continue;
            }
            const double Path=FVector::Dist(Hand.LaunchOrigin,Hand.Target);
            if (!Expect(Probe.Samples>=20 && Path>1. && Probe.PeakSpeed>Path/Duration &&
                Probe.PeakSpeed<=2.20*Path/Duration,
                FString::Printf(TEXT("City hand %d had uneven or unobserved travel: samples=%d, path=%.1fcm, peak=%.1fcm/s"),
                    Index,Probe.Samples,Path,Probe.PeakSpeed))) return;
            Probe.bComplete=true;
            ++CompletedOpeningFlights;
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA opening_flight id=%d from=%.4f beat=%.4f duration=%.3f pathCm=%.1f peakCmPerS=%.1f samples=%d"),
                Index,Hand.LaunchTime,Hand.Cue.Time,Duration,Path,Probe.PeakSpeed,Probe.Samples);
        }
    }

    void ObserveFirstHand(AJXWallConcert& C, AJXWallPlayerController& PC, AJXAstralOculusSwarm& Swarm)
    {
        if (Swarm.Eyes.IsEmpty()) return;
        const double Now=C.Playhead;
        ObserveOpeningFlights(Swarm,Now);
        if (bFinished) return;
        const auto& First=Swarm.Eyes[0];
        if (!bLayersVerified)
        {
            if (!Expect(FMath::IsNearlyEqual(First.Cue.Time,FirstHandBeat,.001) && !First.Cue.bDouble &&
                FMath::IsNearlyEqual(First.PreviewTime,FirstGuideAt,.001),
                TEXT("City first single must count in from 23s and land at 26s"))) return;
            int32 PreviousLayer=0;
            double PreviousRadius=TNumericLimits<double>::Max();
            for (const auto& Hand : Swarm.Eyes)
            {
                const double Radius=FVector::Dist2D(Hand.AuthoredPose.GetLocation(),Swarm.CityFormationCenter);
                if (!Expect(Hand.FormationLayer>=PreviousLayer && Radius<=PreviousRadius+.05,
                    TEXT("City did not assign the real hand placements from the outer shell inward"))) return;
                PreviousLayer=Hand.FormationLayer;
                PreviousRadius=Radius;
            }
            const double Outer=FVector::Dist2D(First.AuthoredPose.GetLocation(),Swarm.CityFormationCenter);
            bLayersVerified=Expect(First.FormationLayer==0 && PreviousLayer==2 && Outer>PreviousRadius+50.,
                TEXT("City's hand layout did not provide distinct outer and inner layers"));
            if (!bLayersVerified) return;
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA layers outer=%.1f inner=%.1f hands=%d"),Outer,PreviousRadius,Swarm.Eyes.Num());
        }
        const auto* LiveHand=Cast<UPoseableMeshComponent>(First.Mesh.Get());
        if (!bAuthoredAssetsVerified && First.State==EJXAstralOculusState::Formation && Now>Swarm.OpenedAt+3.)
        {
            int32 Borrowed=0;
            for (const auto& Entry : Swarm.Eyes)
            {
                const auto* Mesh=Cast<UPoseableMeshComponent>(Entry.Mesh.Get());
                const auto* Source=AuthoredHands.Find(Mesh);
                if (!Source) continue;
                if (!Expect(Entry.AuthoredPose.Equals(Source->Pose,.005) && Mesh->GetComponentTransform().Equals(Source->Pose,.035) &&
                    UsesAuthoredMaterials(*Mesh,*Source),TEXT("a directly placed City hand changed its editable formation pose or material slots"))) return;
                ++Borrowed;
            }
            bAuthoredAssetsVerified=Expect(AuthoredHands.Contains(LiveHand) && Borrowed==AuthoredHands.Num(),
                TEXT("City gameplay replaced or skipped editable placed hands instead of using their preview components"));
            if (!bAuthoredAssetsVerified) return;
            const auto* Iris=LiveHand->GetMaterial(1);
            const auto* Body=LiveHand->GetMaterial(2);
            const auto* Sclera=LiveHand->GetMaterial(3);
            if (!Expect(LiveHand->GetNumMaterials()==4 && LiveHand->GetMaterial(0) && Iris && Body && Sclera &&
                Iris->GetName()==TEXT("M_CityHand_Iris_Ember") && Sclera->GetName()==TEXT("M_CityHand_Sclera") &&
                Body->GetPathName()==TEXT("/Game/Model/Hand/M_CastHand_Concrete.M_CastHand_Concrete"),
                TEXT("City preview lost its original concrete hand, glowing iris or triangle frame"))) return;
            UE_LOG(LogTemp,Display,TEXT("JX_CITY_HAND_QA authored_hands exact=%d first=%s materialSlots=%d iris=%s body=%s sclera=%s"),
                Borrowed,*GetNameSafe(LiveHand->GetOwner()),LiveHand->GetNumMaterials(),*Iris->GetName(),*Body->GetName(),*Sclera->GetName());
            Capture(TEXT("AuthoredHands"));
        }
        if (First.State==EJXAstralOculusState::Formation && LiveHand && LiveHand->IsVisible()) bSawOrdinaryFormation=true;
        FVector Camera;
        FRotator Heading;
        PC.GetPlayerViewPoint(Camera,Heading);
        FJXAstralOculusPrompt Prompt;
        if (Swarm.GetPrompt(Now,Prompt,Camera,Heading.Vector()) && FMath::IsNearlyEqual(Prompt.CueTime,First.Cue.Time))
        {
            if (!bFirstGuide)
            {
                bFirstGuide=Expect(Now>=FirstGuideAt && Now<FirstGuideAt+.12 &&
                    FMath::IsNearlyEqual(Prompt.CueTime,FirstHandBeat,.001) &&
                    FMath::IsNearlyEqual(Prompt.PreviewStart,FirstGuideAt,.001) &&
                    Prompt.CountdownRemaining>.95f && !Prompt.bCanStrike,
                    TEXT("City's first shrink ring was not live at 23s with the exact 26s target"));
                if (!bFirstGuide) return;
                GuideAt=Now;
                FirstCountdown=Prompt.CountdownRemaining;
                UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA first_guide pcm=%.3f beat=%.3f preview=%.3f flight=%.3f"),
                    Now,Prompt.CueTime,Prompt.PreviewStart,Prompt.FlightStart);
            }
            bRingShrank|=FirstCountdown-Prompt.CountdownRemaining>.25;
            const double Remaining=FMath::Max(0.,FirstHandBeat-Now);
            if (!Expect(FMath::IsNearlyEqual(double(Prompt.CountdownRemaining),Remaining/3.,.001),
                TEXT("City count-in drifted from the first hand's three-second lead"))) return;
            if (Now>GuideAt+.12 && Now<GuideAt+.45) Capture(TEXT("Count3"));
            if (Now>GuideAt+1.28 && Now<GuideAt+1.75) Capture(TEXT("Count2"));
            if (Now>GuideAt+2.15 && Now<GuideAt+2.45) Capture(TEXT("Count1"));
            if (Now>GuideAt+2.55 && Now<GuideAt+2.90) Capture(TEXT("HandOuterRing"));
        }
        if (First.State==EJXAstralOculusState::Preview && Now<First.Cue.Time-.20 &&
            FVector::Dist(First.LaunchOrigin,First.LastPosition)>12. && FVector::Dist(First.Target,First.LastPosition)>25.)
        {
            bSawFlight=true;
            if (Now>First.LaunchTime+.35) Capture(TEXT("HandFlight"));
        }
        if (First.State==EJXAstralOculusState::Ready && Now>=First.Cue.Time && First.LastPosition.Equals(First.Target,.25) &&
            First.PalmReveal>=.78 && First.LastCurl<.55 && LiveHand &&
            LiveHand->GetComponentTransform().TransformPosition(Swarm.CityPalmLocal).Equals(First.Target,.35))
        {
            if (!bPalmOpened)
            {
                const auto* Source=AuthoredHands.Find(LiveHand);
                if (!Expect(Now<FirstHandBeat+.12 && Source && UsesAuthoredMaterials(*LiveHand,*Source),
                    TEXT("first City hand did not stop and open at 26s with its placed preview materials"))) return;
                UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA first_open pcm=%.3f beat=%.3f reveal=%.3f curl=%.3f"),
                    Now,First.Cue.Time,First.PalmReveal,First.LastCurl);
            }
            bPalmOpened=true;
            Capture(TEXT("HandReady"));
        }
    }

    void JudgeHands(AJXWallConcert& C, AJXWallPlayerController& PC, AJXAstralOculusSwarm& Swarm, double End)
    {
        const double Now=C.Playhead;
        ObserveFirstHand(C,PC,Swarm);
        if (bFinished) return;
        for (const auto& Hand : Swarm.Eyes)
        {
            const double Beat=Hand.Cue.Time;
            if (FMath::IsNearlyEqual(Beat,End,.001) && Hand.State==EJXAstralOculusState::Ready && Now>=End-.02)
            {
                if (!bFinalHand)
                    UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA final_ready pcm=%.3f beat=%.3f"),Now,Beat);
                bFinalHand=true;
                Capture(TEXT("FinalHand"));
            }
            FAttempt* Try=Inputs.Find(Beat);
            if (!Try) continue;
            if (Hand.State==EJXAstralOculusState::Dissolve && Try->FirstAt>=0.)
            {
                bDissolved|=Hand.Mesh.IsValid() && Hand.Mesh->IsVisible() && Now>Hand.StateTime+.08 &&
                    FVector::DotProduct(Hand.LastPosition-Hand.LaunchOrigin,Swarm.InitialForward)>4.;
                if (!Try->bSettled)
                {
                    Try->bSettled=true;
                    if (Try->Type==EAttempt::Opening)
                    {
                        bFirstContact=Expect(Try->FirstAt<=FirstHandBeat+.10 && Hand.Hands==2 && C.Attacks>Try->ScoreCount,
                            TEXT("City's first true mouse hit did not score at the 26s opening"));
                        if (!bFirstContact) return;
                        UE_LOG(LogTemp,Display,TEXT("JX_CITY_HAND_QA first_hit pcm=%.3f beat=%.3f score=%d"),
                            Try->FirstAt,Beat,C.Score);
                    }
                    if (Try->Type==EAttempt::Single)
                    {
                        bSingle=Expect(Try->FirstAt>=Beat+.28 && Try->FirstAt<=Beat+.40 && Hand.Hands==2 && C.Attacks>Try->ScoreCount,
                            TEXT("City right-hand punch did not score in the later timing window"));
                        if (!bSingle) return;
                        UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA single beat=%.3f late=%.3f score=%d"),Beat,Try->FirstAt-Beat,C.Score);
                        Capture(TEXT("SingleHit"));
                    }
                    if (Try->Type==EAttempt::Double)
                    {
                        bDouble=Expect(Try->bCheckedDuplicate && Hand.Hands==3 && C.Attacks>Try->ScoreCount,
                            TEXT("City double punch did not require the opposite hand"));
                        if (!bDouble) return;
                        UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA double beat=%.3f score=%d"),Beat,C.Score);
                        Capture(TEXT("DoubleHit"));
                    }
                    if (FMath::IsNearlyEqual(Beat,End,.001))
                    {
                        bFinalContact=Expect(Try->FirstAt>=Beat+.28 && Try->FirstAt<=Beat+.40 && C.Attacks>Try->ScoreCount,
                            TEXT("City final hand did not use the shared late window after the scene transition"));
                        if (!bFinalContact) return;
                        UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA final_hit pcm=%.3f beat=%.3f"),Now,Beat);
                    }
                }
            }
            if (Try->Type!=EAttempt::Miss || Try->bSettled) continue;
            if (!Try->bWindup && Hand.State==EJXAstralOculusState::Windup && FVector::Dist(Hand.LastPosition,Hand.Target)>18.)
            {
                Try->bWindup=true;
                Try->HP=C.PlayerHP;
            }
            Try->bLunge|=Hand.State==EJXAstralOculusState::Lunge;
            if (Hand.State==EJXAstralOculusState::Lunge && C.PlayerHP==Try->HP && Hand.StateTime+.60<Now)
                Capture(DamageCaptureName(ConfirmedHandHits+1,TEXT("Before")));
            if ((Try->bLunge && C.PlayerHP<Try->HP) || Now>Beat+2.6)
            {
                Try->bSettled=true;
                if (!Expect(C.PlayerHP==Try->HP-1 && Try->bWindup && Try->bLunge,
                    TEXT("one deliberately missed hand did not wind up, lunge, and take one HP"))) return;
                const uint32 DamageSeed=GetTypeHash(C.BreachDamageTime);
                if (bDamageStylesQA && ConfirmedHandHits>0 && !Expect(NextDamageFrame==DamageFramesPerHit() && DamageSeed!=LastDamageSeed,
                    TEXT("the second City hit interrupted the first recorded impact or reused its visual seed"))) return;
                ++ConfirmedHandHits;
                UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA missed beat=%.3f hp=%d->%d"),Beat,Try->HP,C.PlayerHP);
                if (!CaptureBase.IsEmpty())
                {
                    if (!Expect(FPlatformTime::Seconds()-C.BreachDamageTime<.085,
                        TEXT("City's real one-HP hand hit did not trigger the shared wall damage clock"))) return;
                    DamageConcert=&C;
                    HandDamageAt=C.BreachDamageTime;
                    LastDamageSeed=DamageSeed;
                    NextDamageFrame=0;
                }
            }
        }

        if (Now>End+.40) return;
        for (const auto& Hand : Swarm.Eyes)
        {
            const double Beat=Hand.Cue.Time;
            if (Hand.State!=EJXAstralOculusState::Ready || Now<Beat || Beat>End+.001) continue;
            FAttempt* Try=Inputs.Find(Beat);
            if (!Try)
            {
                if (Now>Beat+.12) continue;
                FAttempt New;
                New.HP=C.PlayerHP;
                New.ScoreCount=C.Attacks;
                const bool bIsolated=!Swarm.Eyes.ContainsByPredicate([Beat](const auto& Other)
                    { return Other.Cue.Time>Beat && Other.Cue.Time<Beat+.83; });
                if (FMath::IsNearlyEqual(Beat,FirstHandBeat,.001)) New.Type=EAttempt::Opening;
                else if (Beat<End-4. && bIsolated)
                {
                    if (Hand.Cue.bDouble && !bDouble) New.Type=EAttempt::Double;
                    if (!Hand.Cue.bDouble && !bSingle) New.Type=EAttempt::Single;
                    else if (!Hand.Cue.bDouble && PlannedHandMisses<(bDamageStylesQA ? 2 : 1) && Beat-LastPlannedMissBeat>=1.2)
                    {
                        New.Type=EAttempt::Miss;
                        ++PlannedHandMisses;
                        LastPlannedMissBeat=Beat;
                    }
                }
                Try=&Inputs.Add(Beat,New);
            }
            if (Try->bSettled || Try->Type==EAttempt::Miss) continue;
            if (Try->FirstAt<0.)
            {
                if ((Try->Type==EAttempt::Single || FMath::IsNearlyEqual(Beat,End,.001)) && Now<Beat+.30) continue;
                if (AimAndPunch(PC,Hand.Target,Try->Type!=EAttempt::Single && Try->Type!=EAttempt::Opening)) Try->FirstAt=Now;
                return;
            }
            if (!Hand.Cue.bDouble || Try->bSentSecond || Hand.Hands!=1) continue;
            if (Try->Type==EAttempt::Double)
            {
                if (Try->DuplicateAt<0.)
                {
                    if (Now>=Try->FirstAt+.075 && AimAndPunch(PC,Hand.Target,true)) Try->DuplicateAt=Now;
                    return;
                }
                if (Now<Try->DuplicateAt+.04) continue;
                Try->bCheckedDuplicate=Hand.Hands==1 && C.Attacks==Try->ScoreCount;
            }
            else if (Now<Try->FirstAt+.065) continue;
            Try->bSentSecond=AimAndPunch(PC,Hand.Target,false);
            return;
        }
    }

    void ObserveTransition(AJXWallConcert& C, AJXCityHandPhase& Phase)
    {
        const double Now=C.Playhead;
        if (bCheckOpeningScenery)
        {
            ObserveOpeningSceneryMotion(Now);
            if (!bFinished) ObserveOpeningRunes(Now);
            if (bFinished) return;
        }
        const double Begin=Phase.LastHandBeat;
        const double End=Phase.FirstBossAttack;
        if (Now<Begin) InterludeHP=C.PlayerHP;
        else if (Now<End-.03 && !Expect(C.PlayerHP==InterludeHP,TEXT("a hand dealt damage during the City's interlude"))) return;
        for (const auto& Light : Lights)
            if (!Expect(Light.Key.IsValid() && FMath::IsNearlyEqual(Light.Key->Intensity,Light.Value,.015f),
                TEXT("City transition changed an authored environment light"))) return;
        int32 Visible=0, Moved=0;
        for (FRevealProbe& Probe : DelayedActors)
        {
            AActor* Actor=Probe.Actor.Get();
            if (!Expect(IsValid(Actor),TEXT("a curated transition actor disappeared from the streamed City"))) return;
            if (Now<Begin-.03 && !Expect(Actor->IsHidden(),TEXT("a transition-only City actor was visible before the last hand beat"))) return;
            if (Actor->IsHidden()) continue;
            ++Visible;
            Probe.bMoved|=!Probe.Authored.Equals(Actor->GetActorTransform(),.8);
            Moved+=Probe.bMoved;
            if (Now>End+.02 && !Expect(Probe.Authored.Equals(Actor->GetActorTransform(),.7),
                FString::Printf(TEXT("City scenery did not recover its saved placement: %s"),*Actor->GetName()))) return;
        }
        if (DelayedActors.IsEmpty() && Now > Phase.GetMageEntranceFlightStartTime())
        {
            for (const FJXCityOpeningActor& Entry : Phase.OpeningActors)
            {
                const AActor* Actor = Entry.Actor.Get();
                if (!Entry.bRelativeToBossFlight || Entry.bRetireAfterEnd || !IsValid(Actor) || Actor->IsHidden()) continue;
                ++Visible;
                if (!Actor->GetActorTransform().Equals(Entry.StartPose * Phase.GetActorTransform(), .8)) ++Moved;
            }
        }
        if (Now>Begin+3. && Now<End-1. && Moved>0) Capture(TEXT("CityTransition"));
        if (Now<Begin-.03 && !Expect(C.Boss->IsHidden(),TEXT("City Boss collision activated before the hand phase ended"))) return;
        if (Phase.HasMagePresentation())
        {
            const USkeletalMeshComponent* Body = C.CityMageBody.Get();
            const USkeletalMeshComponent* Authored = Phase.GetMagePlacement()->GetSkeletalMeshComponent();
            if (Now > .2 && Now < Phase.GetMageEntranceFlightStartTime() - .03)
            {
                if (!Expect(Body && Body->IsVisible() && Authored &&
                    Body->GetComponentTransform().Equals(Authored->GetComponentTransform(), .02),
                    TEXT("City mage left the editor-authored visible pose before its flight"))) return;
                if (!bMageAuthoredPoseChecked)
                {
                    bMageAuthoredPoseChecked = true;
                    UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA authored_mage_visible pcm=%.3f"), Now);
                }
            }
            if (Now >= Phase.GetMageEntranceArriveTime() + .10 && Now < End - .10)
            {
                const FVector MuzzlePosition = C.Muzzle->GetComponentLocation();
                if (!MageHoverPosition.IsSet()) MageHoverPosition = MuzzlePosition;
                if (!Expect(Body && Body->IsVisible() && Authored &&
                    Body->GetComponentScale().Equals(Authored->GetComponentScale(), .02) &&
                    MuzzlePosition.Equals(MageHoverPosition.GetValue(), 1.) &&
                    FVector::Dist2D(MuzzlePosition, C.RoomFrame.GetLocation()) >= Phase.GetMageCombatDistanceCm(C.RoomFrame) - 3.,
                    TEXT("City mage hover was too near, drifted, or changed the editor-authored scale"))) return;
                if (bCheckMagePresentation && !Expect(C.CityMageEntranceFX.IsValid() &&
                    C.CityMageEntranceFX->GetAsset() == C.CityMageEntranceSystem,
                    TEXT("City mage did not play Scary Dreams during its entrance hold"))) return;
                if (bCheckMagePresentation && Now > Phase.GetMageEntranceArriveTime() + 1.55 && !Captures.Contains(TEXT("MageEntrance")))
                {
                    if (auto* PC = Cast<AJXWallPlayerController>(C.GetWorld()->GetFirstPlayerController()))
                    {
                        FVector Eye;
                        FRotator Look;
                        PC->GetPlayerViewPoint(Eye, Look);
                        PC->SetControlRotation((Body->Bounds.Origin - Eye).Rotation());
                    }
                    Capture(TEXT("MageEntrance"));
                }
            }
        }
        if (!C.Boss->IsHidden() && FirstBossVisibleAt<0.)
        {
            FirstBossVisibleAt=Now;
            EntranceStart=C.Muzzle->GetComponentLocation();
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA boss_reveal pcm=%.3f actor=%s"),Now,*C.Boss->GetName());
        }
        if (EntranceStart.IsSet() && FVector::Dist(C.Muzzle->GetComponentLocation(),EntranceStart.GetValue())>240.)
            bBossMoved=true;
        if (Now>Begin+.75 && Now<End-.10)
        {
            FJXAstralOculusPrompt Prompt;
            if (const auto* Swarm=C.AstralOculus.Get())
                if (!Expect(!Swarm->GetPrompt(Now,Prompt),TEXT("a hand combat prompt leaked into the City transition"))) return;
            bTransitionQuiet=true;
            if (Now>End-2. && FirstBossVisibleAt>=0.) Capture(TEXT("BossRevealed"));
        }
        if (!bBackdropReady && Now>End+.045)
        {
            const bool bMageEntranceVerified = !Phase.HasMagePresentation() || (bMageAuthoredPoseChecked && MageHoverPosition.IsSet());
            const bool bVisibleBackdrop = DelayedActors.IsEmpty() ? Visible > 0 : Visible == DelayedActors.Num();
            bBackdropReady=Expect(bVisibleBackdrop && Moved>0 && Phase.IsBossRevealed() && FirstBossVisibleAt>=Begin-.03 && bBossMoved && bMageEntranceVerified,
                TEXT("City environment or Boss had not completed its reveal by the first cast"));
            if (bBackdropReady && Phase.HasMagePresentation())
            {
                const FVector AxisScale = C.RoomFrame.GetScale3D().GetAbs();
                const FVector Station = MageHoverPosition.GetValue();
                const double StationDepth = C.RoomFrame.InverseTransformPosition(Station).X * AxisScale.X;
                const TOptional<FVector> LightLocation = Phase.GetMagePatrolLightLocation();
                if (!Expect(LightLocation.IsSet(), TEXT("City mage could not find PointLight4 in its level"))) return;
                const FVector Light = LightLocation.GetValue();
                const FVector LightInRoom = C.RoomFrame.InverseTransformPosition(Light) * AxisScale;
                const double DesignWidth = Phase.GetMageCombatDistanceCm(C.RoomFrame);
                const double SafeFront = C.RoomFrame.InverseTransformPosition(
                    C.ExteriorBreachPosition(FVector(C.Room->HalfSizeCm.X, 0., C.Room->HeightCm * .60))).X;
                FBox PatrolBounds(ForceInit);
                bool bNearPlayer = false;
                int32 FrontPasses = 0;
                for (int32 Sample = 0; Sample <= 90; ++Sample)
                {
                    const FVector Point = Phase.GetMagePatrolPoint(End + Sample * .25, C.RoomFrame, SafeFront);
                    const FVector Local = C.RoomFrame.InverseTransformPosition(Point) * AxisScale;
                    PatrolBounds += Local;
                    if (!bNearPlayer && Local.X < LightInRoom.X - .24 * DesignWidth && FMath::Abs(Local.Y - LightInRoom.Y) < 150.)
                    {
                        bNearPlayer = true;
                        ++FrontPasses;
                    }
                    if (Local.X >= LightInRoom.X) bNearPlayer = false;
                }
                const FVector Travel = PatrolBounds.GetSize();
                const double FlightSeconds = Phase.GetMageEntranceArriveTime() - Phase.GetMageEntranceFlightStartTime();
                bBackdropReady = Expect(FMath::IsNearlyEqual(FlightSeconds, 3.65, .02) &&
                    StationDepth >= DesignWidth - 3. && FVector::Dist2D(Station, Light) <= 3. &&
                    PatrolBounds.Min.Z > LightInRoom.Z + 64. &&
                    FrontPasses >= 3 && Travel.X >= .48 * DesignWidth && Travel.Y >= .60 * DesignWidth && Travel.Z >= 310. &&
                    PatrolBounds.Min.X >= SafeFront * AxisScale.X - .02,
                    TEXT("City mage did not hover above PointLight4 and patrol across three axes"));
                if (bBackdropReady)
                    UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA mageDepth flight=%.3f stationCm=%.2f aboveLightCm=%.2f depthCm=%.2f sideCm=%.2f riseCm=%.2f"),
                        FlightSeconds, StationDepth, Station.Z - Light.Z, Travel.X, Travel.Y, Travel.Z);
            }
            if (bBackdropReady)
                UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA scenery pcm=%.3f initial=%d revealed=%d moved=%d lights=%d"),
                    Now,OpeningSkySceneryCount,Visible,Moved,Lights.Num());
        }
    }

    static int32 LiveParticles(UNiagaraComponent* FX, FName Emitter)
    {
        if (!FX || !FX->GetAsset()) return -1;
        const auto Controller = FX->GetSystemInstanceController();
        const auto* System = Controller ? Controller->GetSystemInstance_Unsafe() : nullptr;
        const int32 I = FX->GetAsset()->GetEmitterHandles().IndexOfByPredicate(
            [Emitter](const FNiagaraEmitterHandle& H){ return H.GetName() == Emitter; });
        return System && System->GetEmitters().IsValidIndex(I) ? System->GetEmitterParameters(I).EmitterNumParticles : -1;
    }

    bool CheckVehicleTiming(AJXWallConcert& C)
    {
        for (const auto& V : C.BreachVolleys)
        {
            const auto* Car = V.CityMageNormalCore.Get();
            if (!Car || !V.bLaunched || V.bStopped || V.bResolved ||
                V.LastSweep <= V.Fire || V.LastSweep >= V.Arrival) continue;
            const double Progress = (V.LastSweep - V.Fire) / JXCarThrow::FlightSeconds;
            const FTransform Pose = JXCarThrow::Center(*Car);
            const FVector Expected = V.WaterIntercept ? V.WaterIntercept->Display : FMath::Lerp(V.Origin, V.CarDisplayTarget, Progress);
            const double Error = FVector::Distance(Pose.GetLocation(), Expected);
            if (!Expect(V.Ball.IsValid() && V.Ball->GetComponentLocation().Equals(FMath::Lerp(V.Origin, V.Target, Progress), .1) &&
                Pose.GetScale3D().Equals(V.CarRelease.GetScale3D(), .001) && Car->IsVisible() == V.Ball->IsVisible(),
                TEXT("A car changed release scale, lost visibility or altered its gameplay sweep"))) return false;
            if (V.Arrival - V.LastSweep < .14 && Car->IsVisible())
            {
                FVector Eye, Forward;
                C.ViewGuard(Eye, Forward);
                const FVector ToCar = Pose.GetLocation() - Eye;
                const bool bTorso = V.Target.Z < Eye.Z - 20.;
                ++NearCarSamples;
                if (bTorso) ++NearTorsoSamples;
                LowestCarPitch = FMath::Min(LowestCarPitch, ToCar.Rotation().Pitch);
                LowestCarViewPitch = FMath::Min(LowestCarViewPitch, Forward.Rotation().UnrotateVector(ToCar).Rotation().Pitch);
                const bool bClear = V.WaterIntercept && C.WaterShield.IsValid()
                    ? FVector::Distance(Pose.GetLocation(), C.WaterShield->GetActorLocation()) + .1 >=
                        Car->GetStaticMesh()->GetBounds().SphereRadius * Pose.GetScale3D().GetAbsMax() + C.WaterShield->SphereRadius
                    : Car->Bounds.SphereRadius < .60 * ToCar.Size();
                if (!Expect(LowestCarPitch > -12. && bClear,
                    FString::Printf(TEXT("Car too low or close cue=%d pitch=%.2f distance=%.2f radius=%.2f"),
                        V.Cue, ToCar.Rotation().Pitch, ToCar.Size(), Car->Bounds.SphereRadius))) return false;
                if (V.Arrival - V.LastSweep < .065)
                {
                    if (C.IsEmpoweredGuard(V)) Capture(TEXT("CarHeavyNear"));
                    else if (bTorso) Capture(TEXT("CarTorsoNear"));
                }
            }
            MaxCarErrorCm = FMath::Max(MaxCarErrorCm, Error);
            ++CarFlightSamples;
            if (C.IsEmpoweredGuard(V)) ++HeavyFlightSamples;
            if (!Expect(FMath::IsNearlyEqual(V.Arrival - V.Fire, 1.60, .00001) &&
                FMath::IsNearlyEqual(V.Arrival - C.Notes[V.Cue].Time, 0., .00001) && Error < .1,
                FString::Printf(TEXT("Car deviated from its constant-speed route cue=%d duration=%.6f errorCm=%.4f"),
                    V.Cue, V.Arrival - V.Fire, Error))) return false;
        }
        return true;
    }

    void ObserveBoss(AJXWallConcert& C, AJXWallPlayerController& PC, double StartsAt)
    {
        if (bOpeningGameplayVerified) return;
        const double Now=C.Playhead;
        const double FirstImpact = C.ChartWindow.EntranceGuard + C.GuardPerfectLead();
        const double FirstRelease = C.CityCars ? JXCarThrow::FireTime(FirstImpact) : StartsAt;
        const auto* Launched=C.BreachVolleys.FindByPredicate([](const auto& Volley){return Volley.bLaunched;});
        if (Launched && FirstFireAt<0.)
        {
            if (!Expect(FMath::IsNearlyEqual(Launched->Fire,FirstRelease,.004) &&
                FMath::IsNearlyEqual(Launched->Arrival, FirstImpact, .004) &&
                Now>=FirstRelease-.008 && Now<=FirstRelease+.12 &&
                Launched->Ball.IsValid() && !C.Boss->IsHidden(),
                FString::Printf(TEXT("City's first release is off schedule: expected=%.4f fire=%.4f observed=%.4f"),FirstRelease,Launched->Fire,Now))) return;
            if (bCheckMagePresentation && !Expect(Launched->CityMageNormalProjectile.IsValid() &&
                Launched->CityMageNormalProjectile->GetAsset() == C.CityMageNormalProjectileSystem && !C.CityMageEntranceFX.IsValid(),
                TEXT("City threw a car without the donor smoke or before the entrance effect ended"))) return;
            if (bCheckCarThrow)
            {
                if (!Expect(Launched->CityCarFlames.Num() == 3, TEXT("Missing vehicle flame patches"))) return;
                for (const auto& Part : Launched->CityCarFlames)
                {
                    const int32 Count = LiveParticles(Part.Get(), TEXT("Color_Smoke_SubUV"));
                    if (!Expect(Count > 0 && Part->GetAsset() == C.CityCarFireSystem &&
                        Part->GetAttachParent() == Launched->CityMageNormalCore.Get() && LiveParticles(Part.Get(), TEXT("Core")) == -1,
                        TEXT("Vehicle fire missing, detached or still contains the projectile core"))) return;
                    UE_LOG(LogTemp, Display, TEXT("JX_THROW fire=%s particles=%d location=%s"), *GetNameSafe(Part->GetAsset()),
                        Count, *Part->GetComponentLocation().ToCompactString());
                }
            }
            if (const AJXCityHandPhase* Phase = C.CityHandPhase.Get(); Phase && Phase->HasMagePresentation())
            {
                const auto* Body = C.CityMageBody.Get();
                if (!Expect(Phase->IsMagePatrolHeld() && Body && Body->DoesSocketExist(TEXT("Hand_R")) &&
                    Launched->CityMageNormalCore.IsValid() && Launched->Origin.Equals(Launched->CarRelease.GetLocation(), .1) &&
                    FVector::Dist(Launched->Origin, C.Muzzle->GetComponentLocation()) > 500.,
                    TEXT("City's first throw did not launch from a separate telekinetically lifted vehicle"))) return;
            }
            FirstFireAt=Now;
            FirstArrival=Launched->Arrival;
            FirstBall=Launched->Ball;
            FirstBallOrigin=FirstBall->GetComponentLocation();
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA first_boss_fire authored=%.3f observed=%.3f arrival=%.3f ball=%s"),
                Launched->Fire,Now,Launched->Arrival,*GetNameSafe(Launched->Ball.Get()));
            Capture(TEXT("FirstBossProjectile"));
        }
        if (FirstFireAt<0.)
        {
            if (Now>FirstRelease+.5) Finish(false,TEXT("City's first projectile never launched"));
            return;
        }
        if (MageHoverPosition.IsSet() && Now < FirstRelease + .54 &&
            !Expect(C.CityHandPhase->IsMagePatrolHeld() && C.Muzzle->GetComponentLocation().Equals(MageHoverPosition.GetValue(), 1.),
                TEXT("City resumed patrol before its first cast finished"))) return;
        if (FirstBall.IsValid() && FVector::Dist(FirstBallOrigin,FirstBall->GetComponentLocation())>35.) bProjectileTravelled=true;
        if (bCheckEntranceChart && Now>=FirstGuardBeat-.75 && Now<FirstGuardBeat) Capture(TEXT("EntranceRing"));
        if (GuardAt<0. && Now>=(bCheckEntranceChart ? FirstGuardBeat : FirstFireAt+.28))
        {
            GuardAt=Now;
            Key(PC,EKeys::SpaceBar,IE_Pressed);
        }
        if (GuardAt>=0. && !bGuardReleaseSent)
        {
            bGuardRaised|=C.bGuard && C.PlayerHands[0] && C.PlayerHands[0]->IsVisible() &&
                C.PlayerHands[1] && C.PlayerHands[1]->IsVisible() && C.HasRaisedPlayerShield();
            if (bCheckMagePresentation && Now > FirstArrival - .32 && Now < FirstArrival && FirstBall.IsValid())
                Capture(TEXT("GuardNearProjectile"));
            if (bCheckMagePresentation && FirstBall.IsValid() && Now < FirstArrival)
            {
                const auto* Volley = C.BreachVolleys.FindByPredicate([this](const auto& Item) { return Item.Ball.Get() == FirstBall.Get(); });
                const auto* Core = Volley ? Volley->CityMageNormalCore.Get() : nullptr;
                if (Now > FirstFireAt + .48 && Now < FirstArrival - .58 && Core && Core->IsVisible())
                    Capture(TEXT("NormalProjectileCore"));
                if (Now > FirstArrival - .12 && Now < FirstArrival - .015)
                {
                    FVector Eye, Forward;
                    C.ViewGuard(Eye, Forward);
                    const double Distance = Core ? FVector::Dist(JXCarThrow::Center(*Core).GetLocation(), Eye) : 0.;
                    if (!Expect(Core && Core->IsVisible() && Core->GetStaticMesh() &&
                        Core->GetStaticMesh()->GetFName() == TEXT("SM_Sedan_01a") && Core->GetCollisionEnabled() == ECollisionEnabled::NoCollision &&
                        Core->GetComponentScale().Equals(Volley->CarRelease.GetScale3D(), .001) && Core->Bounds.SphereRadius < .60 * Distance,
                        TEXT("The car shrank or came too close to the camera during guard"))) return;
                    if (!bVerifiedNormalCoreApproach)
                        UE_LOG(LogTemp, Display, TEXT("JX_CITY_CORE_QA core=%s material=%s distanceCm=%.2f radiusCm=%.2f"),
                            *GetNameSafe(Core->GetStaticMesh()), *GetNameSafe(Core->GetMaterial(0)), Distance, Core->Bounds.SphereRadius);
                    bVerifiedNormalCoreApproach = true;
                    Capture(TEXT("NormalProjectileCoreClose"));
                }
            }
            if (Now>FMath::Max(GuardAt+.33,FirstArrival+.10))
            {
                bGuardReleaseSent=true;
                Key(PC,EKeys::SpaceBar,IE_Released);
            }
        }
        if (GuardAt<0. || Now<FMath::Max(GuardAt+.63,FirstArrival+.34)) return;
        if (!SoulCaptureDirectory.IsEmpty() && !bCheckMageCharge)
        {
            SeekToFinalCityPunch(C);
            return;
        }
        if (bCheckMagePresentation && !Expect(bVerifiedNormalCoreApproach, TEXT("Car was not checked on approach"))) return;
        if (bCheckMageCharge)
        {
            ObserveMageCharge(C, PC);
            return;
        }
        if (!VerifyMagePresentation(C, PC)) return;
        const bool bDamageCaptured=CaptureBase.IsEmpty() || NextDamageFrame==DamageFramesPerHit();
        const bool bMiss=ConfirmedHandHits>0;
        const bool bPassed = bOpened && bIntroClear && bFirstGuide && bRingShrank && bSawOrdinaryFormation && bLayersVerified && bSawFlight && bPalmOpened && bAuthoredAssetsVerified &&
            bFirstContact && bSingle && bDouble && bMiss && bDissolved && bFinalHand && bFinalContact && bTransitionQuiet && bBackdropReady &&
            bProjectileTravelled && bGuardRaised && bGuardReleaseSent && !C.bGuard && bDamageCaptured &&
            CompletedOpeningFlights==OpeningFlightCount;
        const FString Summary = FString::Printf(TEXT("pcm=%.3f wall=%d free=%d guide=%d ring=%d formation=%d layers=%d flight=%d palm=%d authoredHands=%d firstHit=%d single=%d double=%d miss=%d dissolve=%d finalReady=%d finalHit=%d quiet=%d scenery=%d firstFire=%.3f projectileTravel=%d guard=%d damageFrames=%d"),
                Now,bOpened,bIntroClear,bFirstGuide,bRingShrank,bSawOrdinaryFormation,bLayersVerified,bSawFlight,bPalmOpened,bAuthoredAssetsVerified,bFirstContact,bSingle,bDouble,bMiss,
                bDissolved,bFinalHand,bFinalContact,bTransitionQuiet,bBackdropReady,FirstFireAt,bProjectileTravelled,bGuardRaised && !C.bGuard,NextDamageFrame);
        if (!bPassed || !bCheckOpeningScenery)
        {
            Finish(bPassed, Summary);
            return;
        }
        if (!Expect(bOpeningRunesVerified, TEXT("City runes did not retire around the first Boss volley"))) return;
        UE_LOG(LogTemp, Display, TEXT("JX_CITY_VARIANT_QA gameplay %s"), *Summary);
        bOpeningGameplayVerified = true;
    }

    void SeekToFinalCityPunch(AJXWallConcert& C)
    {
        int32 FinalPlan = INDEX_NONE;
        int32 FinalCue = INDEX_NONE;
        for (int32 Plan = 0; Plan < C.BreachPlanOrder.Num(); ++Plan)
        {
            const int32 Cue = C.BreachPlanOrder[Plan];
            if (!C.Notes.IsValidIndex(Cue)) continue;
            if (C.Notes.IsValidIndex(FinalCue) && C.Notes[Cue].Time <= C.Notes[FinalCue].Time) continue;
            FinalPlan = Plan;
            FinalCue = Cue;
        }
        if (!Expect(C.Notes.IsValidIndex(FinalCue) && FinalPlan != INDEX_NONE &&
            C.Notes[FinalCue].Attack && !C.Notes[FinalCue].bHeavyOnly && C.CityMageBody.IsValid(),
            TEXT("the current City chart does not end in an authored Boss punch"))) return;
        for (auto& Volley : C.BreachVolleys) Volley.bResolved = true;
        const auto& Final = C.Notes[FinalCue];
        const double SeekTo = FMath::Min(C.BreachPlanStart(Final) - .10, Final.Time - 1.58);
        SimulatedPCMStart = FPlatformTime::Seconds() - SeekTo;
        C.BreachNextPlan = FinalPlan;
        SoulFinalCue = FinalCue;
        SoulAttacksBefore = C.Attacks;
        SoulCaptureConcert = &C;
        UE_LOG(LogTemp, Display, TEXT("JX_CITY_SOUL_QA capture seek %.4f -> %.4f finalCue=%s beat=%.7f; earlier volleys skipped after normal entrance and first guard"),
            C.Playhead, SeekTo, *Final.Id.ToString(), Final.Time);
    }

    void CaptureSoulFrame(FViewport* Viewport)
    {
        const AJXWallConcert* C = SoulCaptureConcert.Get();
        if (bFinished || SoulCaptureStartedAt < 0. || !C || !C->GetWorld()->GetGameViewport() ||
            C->GetWorld()->GetGameViewport()->Viewport != Viewport || FScreenshotRequest::IsScreenshotRequested()) return;
        const double Age = FPlatformTime::Seconds() - SoulCaptureStartedAt;
        if (Age - SoulLastFrame < .028) return;
        const FString File = FPaths::Combine(SoulCaptureDirectory, FString::Printf(TEXT("frame_%07d.png"),
            FMath::RoundToInt(Age * 1000.)));
        FScreenshotRequest::RequestScreenshot(File, false, false);
        SoulLastFrame = Age;
        ++SoulFrameCount;
    }

    void ObserveFinalCityPunch(AJXWallConcert& C, AJXWallPlayerController& PC, double PlatformNow)
    {
        const auto& Final = C.Notes[SoulFinalCue];
        if (C.Playhead < Final.Time - 1.54) return;
        auto* Body = C.CityMageBody.Get();
        if (!Expect(Body != nullptr, TEXT("the City mage disappeared before the recorded final punch"))) return;
        if (SoulCaptureStartedAt < 0.) SoulCaptureStartedAt = PlatformNow;
        using EDefeat = AJXWallConcert::ECityMageDefeatStage;
        if (C.CityMageDefeatStage == EDefeat::None)
        {
            if (!Expect(C.Playhead < Final.Time + .72, TEXT("the real final controller punch did not defeat the City mage"))) return;
            FVector Eye;
            FRotator View;
            PC.GetPlayerViewPoint(Eye, View);
            const bool bTargetReady = C.BreachCoreCue == SoulFinalCue && C.ChargeCore->IsVisible();
            const FVector Target = bTargetReady ? C.ChargeCore->GetComponentLocation() : Body->Bounds.Origin;
            PC.SetControlRotation((Target - Eye).Rotation());
            if (bSoulPunchSent || !bTargetReady || C.Playhead < Final.Time - .055) return;

            FVector Direction;
            const FVector Reach = C.ViewGuard(Eye, Direction);
            const FVector Side = FVector::CrossProduct(FVector::UpVector, Direction).GetSafeNormal();
            const FVector From = Reach - Side * 8. - FVector::UpVector * 7.;
            const FVector To = From + Direction * (FVector::Dist(From, Target) + 30.);
            int32 ClearedLayers = 0;
            for (; ClearedLayers < 5; ++ClearedLayers)
            {
                int32 Face;
                FVector Point;
                float Fraction;
                if (!C.Room->SweepStructure(From, To, C.BallRadiusCm, Face, Point, Fraction)) break;
                C.Room->StrikeSegment(From, To, C.BallRadiusCm + 8.f, Face, Point, true);
            }
            bSoulPunchSent = true;
            Click(PC, EKeys::LeftMouseButton);
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_SOUL_QA final left mouse cue=%s now=%.7f clearedWallLayers=%d"),
                *Final.Id.ToString(), C.Playhead, ClearedLayers);
            return;
        }

        if (!Expect(bSoulPunchSent && C.Attacks > SoulAttacksBefore && C.ScoredShotNotes.Contains(SoulFinalCue),
            TEXT("the recorded defeat did not come from the real rhythm-scored final punch"))) return;
        const UNiagaraComponent* Effect = C.CityMageDeathFX.Get();
        if (!bSoulEffectSeen)
        {
            if (!Expect(C.CityMageDefeatStage == EDefeat::Falling && Effect &&
                Effect->GetAsset() == C.CityMageDeathSystem && Effect->IsActive(),
                TEXT("The final impact did not start the down animation and spirits together"))) return;
            if (C.FireGlove)
            {
                const bool bHot = C.FireGlove->Bursts.ContainsByPredicate([](const auto& B)
                    { return B.HeatRadius > 0.f && B.Sparks.IsValid() && B.Age < .05f; });
                if (!Expect(bHot, TEXT("The final fire punch had no local heat burst"))) return;
            }
            bSoulEffectSeen = true;
            if (bSoulCloseup)
            {
                const FVector Centre = C.CityMageLandingPoint;
                const FVector Forward = C.RoomFrame.GetUnitAxis(EAxis::X);
                const FVector Side = C.RoomFrame.GetUnitAxis(EAxis::Y);
                const FVector At = bCheckCarThrow ? C.RoomFrame.TransformPosition(FVector(470., 0., 875.)) :
                    Centre - Forward * 1790. - Side * 640. + FVector::UpVector * 920.;
                const FVector LookAt = bCheckCarThrow ? Centre + FVector::UpVector * 575. :
                    FMath::Lerp(Centre, Effect->GetComponentLocation(), .51);
                if (auto* Camera = C.GetWorld()->SpawnActor<ACameraActor>(At, (LookAt - At).Rotation()))
                {
                    Camera->GetCameraComponent()->SetFieldOfView(bCheckCarThrow ? 104.f : 85.f);
                    if (bCheckCarThrow && PC.GetHUD()) PC.GetHUD()->bShowHUD = false;
                    PC.SetViewTarget(Camera);
                }
            }
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_SOUL_QA final hit verified framesAge=%.3f pcm=%.7f effect=%s origin=%s"),
                PlatformNow - SoulCaptureStartedAt, C.Playhead, *GetNameSafe(Effect->GetAsset()), *Effect->GetComponentLocation().ToCompactString());
        }
        bSoulFallingSeen |= C.CityMageDefeatStage == EDefeat::Falling;
        if (C.Track && C.Playhead >= C.Track->Seconds() && C.State == AJXWallConcert::EState::Playing)
            C.bAudioDone = true;
        const FTransform Chest = Body->GetSocketTransform(TEXT("Chest"));
        if (!Expect(Effect && Effect->GetAsset() && Effect->GetAsset()->GetName() == TEXT("NS_JX_Attack_of_Spirits_Red") &&
            Effect->GetComponentLocation().Equals(Chest.TransformPosition(FVector(0., 0., 12.)), 1.),
            TEXT("Spirits lost the animated chest"))) return;
        if (C.CityMageDefeatElapsed >= 5.4 && C.CityMageDefeatElapsed < 6.2)
        {
            const auto Controller = Effect->GetSystemInstanceController();
            const auto* Instance = Controller ? Controller->GetSystemInstance_Unsafe() : nullptr;
            const auto& Handles = Effect->GetAsset()->GetEmitterHandles();
            const auto Count = [Instance, &Handles](FName Name)
            {
                const int32 I = Handles.IndexOfByPredicate([Name](const auto& H){ return H.GetName() == Name; });
                return Instance && Instance->GetEmitters().IsValidIndex(I) ? Instance->GetEmitterParameters(I).EmitterNumParticles : -1;
            };
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_SOUL_QA descent=%.4f fx=%.4f spirits=%d flares=%d chest=%s base=%.2f clip=%.3f"),
                C.CityMageDefeatElapsed, Instance ? Instance->GetAge() : -1.f, Count(TEXT("Spirits")), Count(TEXT("Flare_Line")),
                *Chest.GetLocation().ToCompactString(), Body->GetComponentLocation().Z, C.CityMageFallElapsed);
        }
        if (C.CityMageDefeatStage == EDefeat::Landed && SoulLandedAt < 0.)
        {
            if (bCheckCarThrow && !Expect(C.CityCars && C.CityCars->bDropped && C.CityCars->Slots.Num() == 7 &&
                !C.CityCars->Slots.ContainsByPredicate([](const auto& Slot){return !Slot.Car.IsValid() || Slot.RefillAt >= 0.;}),
                TEXT("Seven completely replenished vehicles should start falling together at landing"))) return;
            if (!Expect(FMath::IsNearlyEqual(Body->GetComponentLocation().Z, C.CityMageLandingPoint.Z, .1) &&
                FVector::Dist2D(Chest.GetLocation(), C.CityMageLandingPoint) < 40. &&
                C.State == AJXWallConcert::EState::Results, TEXT("Final impact missed the platform during results"))) return;
            SoulLandedAt = PlatformNow;
        }
        if (!Expect(PlatformNow - SoulCaptureStartedAt < 11., TEXT("the recorded City mage burst and landing timed out"))) return;
        if (bCheckCarThrow && InitialRefractionBlur != INDEX_NONE && C.CityMageDefeatElapsed > 7.)
        {
            const auto* Blur = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Refraction.Blur"));
            if (!Expect(Blur && Blur->GetInt() == InitialRefractionBlur, TEXT("Refraction override survived the finale"))) return;
        }
        if (SoulLandedAt >= 0. && PlatformNow - SoulLandedAt >= (C.CityCars ? 3.12 : 1.75) && !FScreenshotRequest::IsScreenshotRequested())
            Finish(bSoulEffectSeen && bSoulFallingSeen && SoulFrameCount >= 65 &&
                (!C.CityCars || (C.CityCars->bDropped && C.CityCars->bCleared)),
                FString::Printf(TEXT("final City rhythm punch recorded frames=%d authoredEffect=%d falling=%d landing=1"),
                    SoulFrameCount, bSoulEffectSeen, bSoulFallingSeen));
    }

    void ObserveMageCharge(AJXWallConcert& C, AJXWallPlayerController& PC)
    {
        using EMotion = AJXWallConcert::ECityMageChargeMotion;
        const auto* Body = C.CityMageBody.Get();
        const auto* Staff = C.CityMageStaffFX.Get();
        if (!Expect(Body && C.CityMageStaffSystem && C.Muzzle && C.ChargeCore, TEXT("City charge proof needs the Boss, Staff energy and combat targets"))) return;
        const double Now = C.Playhead;
        const FVector AxisScale = C.RoomFrame.GetScale3D().GetAbs();
        const FVector Position = C.RoomFrame.InverseTransformPosition(C.Muzzle->GetComponentLocation()) * AxisScale;
        ChargeProofPatrolBounds += Position;
        if (const auto Light = C.CityHandPhase->GetMagePatrolLightLocation(); Light.IsSet())
        {
            const FVector Anchor = C.RoomFrame.InverseTransformPosition(Light.GetValue()) * AxisScale;
            if (Position.X >= Anchor.X) bMageInFront = false;
            if (!bMageInFront && Position.X < Anchor.X * .78 && FMath::Abs(Position.Y - Anchor.Y) < 220.)
            {
                bMageInFront = true;
                ++MageFrontPasses;
                UE_LOG(LogTemp, Display, TEXT("JX_CITY_PATROL_QA approach=%d song=%.3f position=%s"),
                    MageFrontPasses, Now, *Position.ToCompactString());
                Capture(*FString::Printf(TEXT("MageFront%d"), MageFrontPasses));
            }
        }
        // Chart edits may re-number this cue or use a generated double rather than a shared punch.
        const int32 Cue = C.Notes.IndexOfByPredicate([](const auto& Note)
            { return Note.Attack && !Note.bHeavyOnly && Note.HasHeavyProjectile(); });
        if (!Expect(C.Notes.IsValidIndex(Cue), TEXT("The first authored City charge is missing"))) return;
        const double Beat = C.Notes[Cue].Time;
        FVector Eye;
        FRotator View;
        PC.GetPlayerViewPoint(Eye, View);
        const bool bAimingPunch = Now > Beat - .48 && Now < Beat + .18;
        const FVector LookAt = bAimingPunch ? C.ChargeCore->GetComponentLocation() : Body->Bounds.Origin;
        PC.SetControlRotation((LookAt - Eye).Rotation());
        if (!bChargeTestClearPath && Now > Beat - .32 && Now < Beat - .12)
        {
            // Keep the real corridor/first-guard checks above. Widen the opening
            // along both fists here so the charge case exercises contacts, not a wall miss.
            FVector ViewEye, Direction;
            const FVector Reach = C.ViewGuard(ViewEye, Direction);
            const FVector Side = FVector::CrossProduct(FVector::UpVector, Direction).GetSafeNormal();
            for (int32 Hand = 0; Hand < 2; ++Hand)
            {
                const FVector From = Reach + Side * (Hand == 0 ? -8. : 8.) - FVector::UpVector * 7.;
                const FVector To = From + Direction * (FVector::Dist(From, LookAt) + 30.);
                for (int32 Layer = 0; Layer < 5; ++Layer)
                {
                    int32 Face;
                    FVector Point;
                    C.Room->StrikeSegment(From, To, C.BallRadiusCm + 8.f, Face, Point, true);
                    if (Face == INDEX_NONE) break;
                }
            }
            bChargeTestClearPath = true;
        }

        const bool bGuardDue = !bAimingPunch && C.BreachVolleys.ContainsByPredicate([Now](const auto& Volley)
        {
            return Volley.bLaunched && !Volley.bResolved && !Volley.bStopped &&
                Now >= Volley.Arrival - .17 && Now <= Volley.Arrival + .07;
        });
        if (bGuardDue != PC.IsInputKeyDown(EKeys::SpaceBar))
            Key(PC, EKeys::SpaceBar, bGuardDue ? IE_Pressed : IE_Released);

        // On dense manual charts an unclaimed neighbour takes priority over the
        // second hand of a shared double. Click both inside its exclusive window.
        double FirstClick = Beat - .065;
        if (C.Notes[Cue].ManualResponseBeat != INDEX_NONE && C.Notes.IsValidIndex(Cue + 1) &&
            C.Notes[Cue + 1].Attack && !C.Notes[Cue + 1].bHeavyOnly)
        {
            const double NextOpen = C.Notes[Cue + 1].Time - C.GetPunchTiming().Early;
            FirstClick = FMath::Clamp(NextOpen - .12, Beat - .24, FirstClick);
        }
        if (!bChargeTestLeft && Now >= FirstClick && Now < Beat + .12)
        {
            if (!Expect(C.ChargeCore->IsVisible() && C.IsCityMageChargeHoldingPosition() &&
                Staff && Staff->GetAsset() == C.CityMageStaffSystem && Staff->IsActive() && Staff->IsVisible() &&
                C.CityMageChargeShell.IsValid() && C.CityMageChargeShell->IsVisible() &&
                C.CityMageChargeShell->GetStaticMesh() == C.CityMageNormalCoreMesh,
                TEXT("The first charge was not stationary with visible gallery Staff energy"))) return;
            ChargeStartFacing = Body->GetComponentQuat();
            Capture(TEXT("ChargeWindup"));
            Click(PC, EKeys::LeftMouseButton);
            ChargeFirstClickAt = Now;
            bChargeTestLeft = true;
        }
        if (bChargeTestLeft && !bChargeTestRight && Now > ChargeFirstClickAt + .055)
        {
            Click(PC, EKeys::RightMouseButton);
            bChargeTestRight = true;
        }

        const double MotionAge = Now - C.CityMageChargeMotionAt;
        if (C.CityMageChargeMotion == EMotion::Interrupted && MotionAge >= .12 && MotionAge < .24)
        {
            if (!Expect(C.CityDualHandInterruptCues.Contains(Cue) && !C.HeavyTransferSources.Contains(Cue) &&
                !C.bCityMageStaffPlaying && ChargeStartFacing.IsSet() &&
                FMath::RadiansToDegrees(ChargeStartFacing.GetValue().AngularDistance(Body->GetComponentQuat())) > 10.,
                TEXT("A successful two-hand interrupt did not break the core and visibly recoil"))) return;
            bChargeRecoilSeen = true;
            Capture(TEXT("ChargeInterrupted"));
        }
        if (Now > Beat + .78 && !Expect(bChargeRecoilSeen, TEXT("The normal mouse presses did not show the successful interrupt"))) return;
        bChargeFlyingHandoffSeen |= C.CityMageChargeMotion == EMotion::Release && C.bCityMageReleaseToFlyingBall;

        if (ChargeHeldGuard == INDEX_NONE && MotionAge > .8 && !C.CityMageStoredCharges.IsEmpty())
        {
            for (const auto& Charge : C.CityMageStoredCharges)
                if (Now >= Charge.Value + .16)
                {
                    ChargeHeldGuard = Charge.Key;
                    ChargeProofHeldAt = Now;
                    ChargeProofHeldPosition = C.Muzzle->GetComponentLocation();
                    Capture(TEXT("ChargeHeld"));
                    break;
                }
        }
        if (ChargeHeldGuard != INDEX_NONE && C.CityMageStoredCharges.Contains(ChargeHeldGuard))
        {
            if (!Expect(Staff && Staff->GetAsset() == C.CityMageStaffSystem && Staff->IsVisible() && Staff->IsActive() &&
                C.IsCityMageChargeHoldingPosition() &&
                C.Muzzle->GetComponentLocation().Equals(ChargeProofHeldPosition, 1.),
                TEXT("Missed interrupt did not keep its visible core and the same hover position"))) return;
        }
        else if (!bChargeScheduledReleaseSeen && ChargeHeldGuard != INDEX_NONE &&
            C.CityMageChargeMotion == EMotion::Release && !C.bCityMageReleaseToFlyingBall)
        {
            const auto* Released = C.BreachVolleys.FindByPredicate([this](const auto& Volley)
                { return Volley.Cue == ChargeHeldGuard && !Volley.bGuardCounterCore; });
            if (!Expect(Released && Released->bLaunched && C.IsEmpoweredGuard(*Released) &&
                FMath::IsNearlyEqual(C.CityMageChargeMotionAt, Released->Fire, .002),
                TEXT("Held energy did not release straight into the promoted scheduled volley"))) return;
            if (!Expect(Released->CityMageProjectileStaff.IsValid() && Released->CityMageNormalCore.IsValid() &&
                Released->CityMageProjectileStaff->GetAsset() == C.CityCarStaffSystem &&
                Released->CityMageProjectileStaff->GetAttachParent() == Released->CityMageNormalCore.Get(),
                TEXT("The promoted vehicle did not carry the enlarged Staff"))) return;
            if (MotionAge < .20) return;
            if (bCheckCarThrow)
            {
                UNiagaraComponent* StaffFX = Released->CityMageProjectileStaff.Get();
                const int32 Refraction = LiveParticles(StaffFX, TEXT("Reflaction"));
                if (!Expect(StaffFX->GetAsset()->GetEmitterHandles().Num() == 10 && Refraction > 0 &&
                    Released->CityCarFlames.Num() == 3, TEXT("Staff lost refraction, original layers or car fire"))) return;
                const auto* AA = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod"));
                const auto* Blur = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Refraction.Blur"));
                if (AA && AA->GetInt() == 3 && !Expect(Blur && Blur->GetInt() == 0, TEXT("MSAA staff blur override missing"))) return;
                UE_LOG(LogTemp, Display, TEXT("JX_THROW staff=%s emitters=10 liveRefraction=%d"), *GetNameSafe(StaffFX->GetAsset()), Refraction);
            }
            if (Capture(TEXT("ChargeRelease")) || FScreenshotRequest::IsScreenshotRequested()) return;
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_CHARGE_QA PASS interrupted=%d held=%.3f fire=%.3f arrival=%.3f inFlightHandoff=%d"),
                Cue, C.CityMageChargeMotionAt - ChargeProofHeldAt, Released->Fire, Released->Arrival, bChargeFlyingHandoffSeen);
            bChargeScheduledReleaseSeen = true;
        }
        if (Now > (SoulCaptureDirectory.IsEmpty() ? 192. : 192.75))
        {
            const FVector Span = ChargeProofPatrolBounds.GetSize();
            const FVector Min = ChargeProofPatrolBounds.Min, Max = ChargeProofPatrolBounds.Max;
            const TOptional<FVector> LightLocation = C.CityHandPhase->GetMagePatrolLightLocation();
            if (!Expect(LightLocation.IsSet(), TEXT("City mage could not find its patrol light"))) return;
            const FVector LightInRoom = C.RoomFrame.InverseTransformPosition(LightLocation.GetValue()) *
                C.RoomFrame.GetScale3D().GetAbs();
            const bool bWidePatrol = MageFrontPasses >= 2 && Min.Y < LightInRoom.Y - 100. && Max.Y > LightInRoom.Y + 300. &&
                Min.X < LightInRoom.X - 150. && Max.X > LightInRoom.X + 150. &&
                Min.Z > LightInRoom.Z + 64. && Span.X > 470. && Span.Z > 180.;
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_PATROL_QA light=%s min=%s max=%s span=%s wide=%d"),
                *LightInRoom.ToCompactString(), *Min.ToCompactString(), *Max.ToCompactString(), *Span.ToCompactString(), bWidePatrol);
            const bool bAllCars = C.CityCars && C.CityCars->Slots.Num() == 7 &&
                !C.CityCars->Casts.ContainsByPredicate([Now](const auto& Cast){ return Cast.Fire < Now && !Cast.bReleased; });
            if (bCheckCarThrow)
            {
                if (!Expect(CarFlightSamples > HeavyFlightSamples && HeavyFlightSamples > 0, TEXT("Missing normal or heavy flight samples"))) return;
                if (!Expect(NearCarSamples > 0, TEXT("No close vehicle frames sampled"))) return;
                UE_LOG(LogTemp, Display, TEXT("JX_THROW constant samples=%d heavy=%d maxErrorCm=%.6f close=%d torso=%d lowestPitch=%.2f lowestViewPitch=%.2f"),
                    CarFlightSamples, HeavyFlightSamples, MaxCarErrorCm, NearCarSamples, NearTorsoSamples, LowestCarPitch, LowestCarViewPitch);
            }
            if (!SoulCaptureDirectory.IsEmpty())
            {
                if (!Expect(bChargeScheduledReleaseSeen && bAllCars && bWidePatrol,
                    TEXT("Failed vehicle, charge or patrol validation before final punch"))) return;
                for (int32 I = 0; I < C.Notes.Num(); ++I)
                    if (C.Notes[I].Attack && !C.Notes[I].bHeavyOnly &&
                        (SoulFinalCue == INDEX_NONE || C.Notes[I].Time > C.Notes[SoulFinalCue].Time))
                        SoulFinalCue = I;
                if (!Expect(SoulFinalCue != INDEX_NONE, TEXT("Missing final City punch"))) return;
                SoulAttacksBefore = C.Attacks;
                SoulCaptureConcert = &C;
                return;
            }
            Finish(bChargeScheduledReleaseSeen && bAllCars && bWidePatrol, FString::Printf(
                TEXT("authored charge and live patrol through %.3f: scheduledRelease=%d inFlightHandoff=%d widePatrol=%d"),
                Now, bChargeScheduledReleaseSeen, bChargeFlyingHandoffSeen, bWidePatrol));
        }
    }

    void Tick()
    {
        if (bFinished || !GEngine) return;
        const double PlatformNow=FPlatformTime::Seconds();
        if (PlatformNow-StartedAt>(bCheckMageCharge || bCheckOpeningScenery ? 235. : 196.))
        {
            Finish(false,TEXT("City game did not follow the live audio clock to the first Boss attack"));
            return;
        }
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
        {
            UWorld* World=Context.World();
            if (!World || (World->WorldType!=EWorldType::Game && World->WorldType!=EWorldType::PIE) || !World->HasBegunPlay()) continue;
            auto* Mode=World->GetAuthGameMode<AJXWallMode>();
            auto* PC=Cast<AJXWallPlayerController>(World->GetFirstPlayerController());
            if (!Mode || !Mode->Concert || !PC) continue;
            AJXWallConcert& C=*Mode->Concert;
            if (bOpeningRetry)
            {
                ObserveOpeningRetry(C,*PC,PlatformNow);
                return;
            }
            if (bCheckEntranceChart && SelectionAt<0.)
            {
                if (C.State==AJXWallConcert::EState::Songs)
                {
                    C.OpenChartRecorder(0);
                    if (!Expect(C.State==AJXWallConcert::EState::ChartAuthor &&
                        FMath::IsNearlyEqual(C.ChartWindow.EntranceGuard,FirstGuardBeat,1.e-8) &&
                        !C.ChartWindow.Accepts(FirstGuardBeat,0),TEXT("Recorder lost the fixed City entrance guard"))) return;
                    C.SeekChartRecorder(FirstGuardBeat,false);
                    Capture(TEXT("EntranceChart"));
                    return;
                }
                if (C.State==AJXWallConcert::EState::ChartAuthor)
                {
                    if (FScreenshotRequest::IsScreenshotRequested()) return;
                    C.ChartRecorderKey(EKeys::T);
                }
            }
            if (C.State==AJXWallConcert::EState::Songs && SelectionAt<0.)
            {
                SelectionAt=PlatformNow;
                Click(*PC,EKeys::Two);
            }
            if (C.State==AJXWallConcert::EState::Rules && RulesAt<0.)
            {
                if (!Expect(C.Song==0,TEXT("keyboard selection did not select FAITHLESS / City"))) return;
                RulesAt=PlatformNow;
                Click(*PC,EKeys::Enter);
            }
            if (PlatformNow-StartedAt>28. && !bConfigured &&
                (C.State==AJXWallConcert::EState::Songs || C.State==AJXWallConcert::EState::Rules))
            {
                Finish(false,FString::Printf(TEXT("City did not enter gameplay via keyboard: %s"),*C.Message));
                return;
            }
            if (C.State==AJXWallConcert::EState::CityDefeated)
            {
                Finish(false,TEXT("player was defeated before the City phase proof completed"));
                return;
            }
            if (bConfigured && C.State==AJXWallConcert::EState::Songs)
            {
                Finish(false,FString::Printf(TEXT("City returned to song selection after starting at %.3f: %s"),C.Playhead,*C.Message));
                return;
            }
            if (bUsePlacementFixture && C.State==AJXWallConcert::EState::Loading && !EditedHand.IsValid())
                if (AJXCityHandPhase* Phase=C.CityHandPhase.Get()) EditPlacementFixture(*Phase);
            if (bSimulatePCM && C.State==AJXWallConcert::EState::Playing && C.Song==0)
            {
                // Run the real streamed fight and input path on a steady cursor when the
                // offscreen Windows audio device does not deliver reliable PCM callbacks.
                if (SimulatedPCMStart < 0.)
                {
                    C.StopAudio();
                    SimulatedPCMStart = PlatformNow - C.Playhead;
                    UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA using test PCM cursor for offline presentation"));
                }
                C.LastPCMTime = PlatformNow - SimulatedPCMStart + C.OutputLead();
                C.LastAudioUpdate = PlatformNow;
            }
            if (SoulFinalCue != INDEX_NONE)
            {
                ObserveFinalCityPunch(C, *PC, PlatformNow);
                return;
            }
            if (C.State!=AJXWallConcert::EState::Playing || C.bAwaitingPCM || C.Song!=0) continue;
            AJXCityHandPhase* Phase=C.CityHandPhase.Get();
            AJXAstralOculusSwarm* Swarm=C.AstralOculus.Get();
            if (!Expect(IsValid(Phase) && IsValid(Swarm),TEXT("City hand phase or runtime swarm is missing"))) return;
            if (bCheckGuardPresentation)
            {
                ObserveGuardPresentation(C,*PC);
                return;
            }
            if (!bConfigured)
            {
                bConfigured=ObserveStage(C,*PC,*Phase);
                if (!bConfigured) return;
            }
            if (bCheckCarThrow && bOpened)
            {
                if (!bCarSeek)
                {
                    bCarSeek = true;
                    if (const auto* Blur = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Refraction.Blur")))
                        InitialRefractionBlur = Blur->GetInt();
                    SimulatedPCMStart = PlatformNow - (Phase->FirstBossAttack - 12.);
                    C.PlayerHP = 100;
                    return;
                }
                if (!Expect(C.CityCars && C.CityCars->Slots.Num() == 7 && !C.CityCars->Casts.IsEmpty(),
                    TEXT("Could not resolve the seven City opening cars"))) return;
                const auto& First = C.CityCars->Casts[0];
                const double Age = C.Playhead - First.Fire + JXCarThrow::Release;
                if (!CheckVehicleTiming(C)) return;
                if (Age > .10 && Age < 1.99)
                {
                    const auto& Slot = C.CityCars->Slots[0];
                    if (!Expect(Slot.Car.IsValid() && First.Smoke.IsValid() && First.Smoke->IsActive() &&
                        JXCarThrow::Center(*Slot.Car.Get()).Equals(Slot.Anchor, .1),
                        TEXT("First throw did not hold stationary with smoke on the authored anchor"))) return;
                    bCarWarning = true;
                    if (Age > 1.) Capture(TEXT("CarSmoke"));
                }
                if (Age > 2.70 && Age < 2.86) Capture(TEXT("CarLift"));
                if (Age > 3.21 && Age < 3.29) Capture(TEXT("CarDraw"));
                if (Age > JXCarThrow::Release - .03 && !Expect(bCarWarning, TEXT("Missed car warning"))) return;
                ObserveBoss(C,*PC,Phase->FirstBossAttack);
                return;
            }
            ObserveOpening(C,*PC,*Swarm);
            if (!bFinished && bOpened && C.Playhead<FreeWallEndsAt) ObserveFirstHand(C,*PC,*Swarm);
            if (!bFinished && bOpened && C.Playhead>=FreeWallEndsAt && C.Playhead<=Phase->LastHandBeat+.66)
                JudgeHands(C,*PC,*Swarm,Phase->LastHandBeat);
            if (bDamageStylesQA && !bFinished && ConfirmedHandHits==2 && NextDamageFrame==DamageFramesPerHit() &&
                bFirstContact && bSingle && bDouble && CompletedOpeningFlights==OpeningFlightCount && !FScreenshotRequest::IsScreenshotRequested())
            {
                if (!Expect(C.PlayerHP==StartingHP-2,TEXT("the two focused City impacts did not take exactly two health"))) return;
                Finish(true,FString::Printf(TEXT("damage styles pcm=%.3f hits=%d framesPerHit=%d hp=%d"),
                        C.Playhead,ConfirmedHandHits,NextDamageFrame,C.PlayerHP));
                return;
            }
            if (C.Playhead>Phase->LastHandBeat+.66 && StartingAim.IsSet())
            {
                PC->SetControlRotation(StartingAim.GetValue());
                StartingAim.Reset();
            }
            if (!bFinished) ObserveTransition(C,*Phase);
            if (!bFinished) ObserveBoss(C,*PC,Phase->FirstBossAttack);
            if (!bFinished && bOpeningGameplayVerified && bOpeningScenerySettled && !FScreenshotRequest::IsScreenshotRequested())
            {
                bOpeningRetry = true;
                SimulatedPCMStart = -1.;
                Click(*PC, EKeys::P);
            }
            return;
        }
    }
};

namespace
{
const FDelegateHandle RegisterCityHandQA=FCoreDelegates::OnFEngineLoopInitComplete.AddLambda([]
{
    if (!FParse::Param(FCommandLine::Get(),TEXT("JXCityHandPhaseQA"))) return;
    static FJXCityHandPhaseRegression Proof;
    FParse::Value(FCommandLine::Get(),TEXT("JXCityHandCapture="),Proof.CaptureBase);
    FParse::Value(FCommandLine::Get(),TEXT("JXCitySoulCapture="),Proof.SoulCaptureDirectory);
    Proof.bSoulCloseup=FParse::Param(FCommandLine::Get(),TEXT("JXCitySoulCloseup"));
    Proof.bDamageStylesQA=FParse::Param(FCommandLine::Get(),TEXT("JXCityDamageStylesQA"));
    Proof.bCheckEntranceChart=FParse::Param(FCommandLine::Get(),TEXT("JXCityEntranceChartQA"));
    Proof.bCheckGuardPresentation=FParse::Param(FCommandLine::Get(),TEXT("JXCityGuardPresentationQA"));
    FParse::Value(FCommandLine::Get(),TEXT("JXCityGuardPitch="),Proof.GuardProofPitch);
    Proof.bCheckCarThrow=FParse::Param(FCommandLine::Get(),TEXT("JXCityCarThrowQA"));
    Proof.bSimulatePCM=Proof.bCheckCarThrow || !Proof.SoulCaptureDirectory.IsEmpty() || FParse::Param(FCommandLine::Get(),TEXT("JXCityHandSyntheticClock"));
    Proof.bCheckMagePresentation=FParse::Param(FCommandLine::Get(),TEXT("JXCityMagePresentationQA"));
    Proof.bCheckMageCharge=FParse::Param(FCommandLine::Get(),TEXT("JXCityMageChargeQA"));
    Proof.bCheckOpeningScenery=FParse::Param(FCommandLine::Get(),TEXT("JXCityVariantTransitionQA"));
    if (Proof.bDamageStylesQA && Proof.CaptureBase.IsEmpty())
    {
        Proof.Finish(false,TEXT("the focused City damage proof needs a screenshot path"));
        return;
    }
    if (!Proof.CaptureBase.IsEmpty())
        UGameViewportClient::OnViewportRendered().AddLambda([](FViewport* Viewport){Proof.CaptureHandDamage(Viewport);});
    if (!Proof.SoulCaptureDirectory.IsEmpty())
    {
        IFileManager::Get().MakeDirectory(*Proof.SoulCaptureDirectory, true);
        UGameViewportClient::OnViewportRendered().AddLambda([](FViewport* Viewport){Proof.CaptureSoulFrame(Viewport);});
    }
    Proof.bUsePlacementFixture=FParse::Param(FCommandLine::Get(),TEXT("JXCityHandPlacementFixture"));
    Proof.StartedAt=FPlatformTime::Seconds();
    FApp::SetUnfocusedVolumeMultiplier(1.f);
    UE_LOG(LogTemp, Display, TEXT("JX_CITY_HAND_QA armed live audio and desktop controller"));
    FCoreDelegates::OnEndFrame.AddLambda([] { Proof.Tick(); });
});
}
#endif
