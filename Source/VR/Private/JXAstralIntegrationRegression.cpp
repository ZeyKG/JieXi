#include "JXWallConcert.h"

#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/AnimSequence.h"
#include "B1DualGunActor.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/AudioComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"
#include "JXAstralEyeSky.h"
#include "JXFractureRoom.h"
#include "JXWallAudio.h"
#include "JXWallPlayerController.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "ProceduralMeshComponent.h"
#include "UnrealClient.h"

// Opt-in standalone acceptance run. All strikes go through the player's projectile system,
// all incoming threats through the live chart. Never modifies chart, health, room or audio time.
struct FJXAstralIntegrationRegression
{
    FString SkyCaptureBase;
    int32 SkyCaptureStage = 0;
    int32 SkyMotionFrame = 0;

    void SampleOpeningSky(AJXWallConcert& Concert)
    {
        if (SkyCaptureBase.IsEmpty() || SkyCaptureStage >= 3) return;
        AJXAstralEyeSky* Sky = Concert.AstralEyeSky.Get();
        auto* Material = Sky ? Cast<UMaterialInstanceDynamic>(Sky->SkyMesh->GetMaterial(0)) : nullptr;
        if (!Material) { Finish(false, TEXT("streamed opening sky or its material is missing")); return; }

        const double SongTime = Concert.Playhead;
        const double MotionStart = Concert.BreachOpeningBeat + 1.5;
        if (SkyMotionFrame < 48 && SongTime >= MotionStart + SkyMotionFrame / 12.)
        {
            const FString Path = FString::Printf(TEXT("%s_Frame_%03d.png"), *SkyCaptureBase, SkyMotionFrame++);
            FScreenshotRequest::RequestScreenshot(Path, false, false);
        }
        const double Start = Sky->FadeStartSeconds;
        const double Duration = Sky->FadeDurationSeconds;
        const double SampleTimes[] = {Concert.BreachOpeningBeat + 1., Start + Duration * .5, Start + Duration + .25};
        if (SongTime < SampleTimes[SkyCaptureStage]) return;

        const float Opacity = Material->K2_GetScalarParameterValue(TEXT("SkyOpacity"));
        const float Expected[] = {1.f, .5f, 0.f};
        const TCHAR* Names[] = {TEXT("Opening"), TEXT("Transition"), TEXT("Original")};
        const TCHAR* Stage = Names[SkyCaptureStage];
        UE_LOG(LogTemp, Display, TEXT("JX_ASTRAL_SKY_QA %s song=%.3f opacity=%.3f"), Stage, SongTime, Opacity);
        if (Sky->SkyMesh->bHiddenInGame != (SkyCaptureStage == 2) ||
            !FMath::IsNearlyEqual(Opacity, Expected[SkyCaptureStage], .08f))
        {
            Finish(false, FString::Printf(TEXT("unexpected sky opacity at %s"), Stage));
            return;
        }
        FScreenshotRequest::RequestScreenshot(SkyCaptureBase + TEXT("_") + Stage + TEXT(".png"), false, false);
        ++SkyCaptureStage;
    }

    FString GroundCaptureBase;
    bool bCapturedOpening = false, bCapturedLanding = false;
    FString PendingCapture;
    FRotator OriginalView;
    int32 CaptureFrames = 0;
    void CueCapture(AJXWallPlayerController& PC,const FString& File)
    {
        if (!PendingCapture.IsEmpty()) return;
        OriginalView = PC.GetControlRotation();
        PendingCapture = File;
        CaptureFrames = 0;
    }
    bool bGroundQA = false;
    bool bCadenceQA = false;
    bool bNearQA = false;
    bool bBulletQA = false;
    bool bBulletSmoke = false, bNoOpeningProjectile = false;
    FString BulletCaptureBase;
    FString DamageCaptureBase;
    TWeakObjectPtr<AJXWallConcert> DamageConcert;
    static constexpr int32 DamageFrameCount = 4;
    int32 DamageStage[2] = {};
    bool bDamageSmoke = false;
    double SampledDamageStart = -100.;
    int32 SampledDamageKind = INDEX_NONE, SampledDamageCue = INDEX_NONE;

    bool HasHeavyDamage(const AJXWallConcert& C, int32 Cue) const
    {
        const auto& Note = C.Notes[Cue];
        return Note.Attack || Note.bHeavyOnly || C.EmpoweredGuardCues.Contains(Cue);
    }

    void CaptureDamageFrame(FViewport* Viewport)
    {
        AJXWallConcert* C = DamageConcert.Get();
        if (!C || bFinished || !C->GetWorld() || !C->GetWorld()->GetGameViewport() ||
            C->GetWorld()->GetGameViewport()->Viewport != Viewport) return;
        if (SampledDamageStart != C->BreachDamageTime)
        {
            // A new impact can replace a flash before its clear frame. Retry that sequence.
            if (SampledDamageKind != INDEX_NONE && DamageStage[SampledDamageKind] < DamageFrameCount)
                DamageStage[SampledDamageKind] = 0;
            SampledDamageStart = C->BreachDamageTime;
            SampledDamageCue = C->BreachFlashCue;
            SampledDamageKind = INDEX_NONE;
            if (C->BreachFlashPlatform == SampledDamageStart && !C->bBreachFlashBlocked && C->Notes.IsValidIndex(SampledDamageCue))
                SampledDamageKind = int32(HasHeavyDamage(*C, SampledDamageCue));
        }
        if (SampledDamageKind == INDEX_NONE || FScreenshotRequest::IsScreenshotRequested()) return;
        int32& Stage = DamageStage[SampledDamageKind];
        const double Age = FPlatformTime::Seconds() - SampledDamageStart;
        static constexpr double Ages[DamageFrameCount]={.05,.18,.35,.55};
        static constexpr const TCHAR* Names[DamageFrameCount]={TEXT("050ms"),TEXT("180ms"),TEXT("350ms"),TEXT("550ms")};
        if (Stage >= DamageFrameCount || Age < Ages[Stage]) return;
        if (Age >= Ages[Stage]+.085)
        {
            Stage = 0;
            SampledDamageKind = INDEX_NONE;
            return;
        }
        const TCHAR* Kind = SampledDamageKind ? TEXT("Heavy") : TEXT("Normal");
        const TCHAR* Phase = Names[Stage];
        const FString Path = FString::Printf(TEXT("%s_%s_%s.png"), *DamageCaptureBase, Kind, Phase);
        // OnViewportRendered runs after HUD drawing and before ProcessScreenShots for this same viewport frame.
        UE_LOG(LogTemp,Display,TEXT("JX_DAMAGE_QA kind=%s phase=%s age=%.6f pcm=%.6f cue=%s hp=%d path=%s"),
            Kind,Phase,Age,C->Playhead,*C->Notes[SampledDamageCue].Id.ToString(),C->PlayerHP,*Path);
        FScreenshotRequest::RequestScreenshot(Path,false,false);
        ++Stage;
    }
    FRotator BulletCaptureView;
    int32 BulletCaptureRestore = 0;
    bool bCapturedSmall = false, bCapturedBig = false;
    bool bBulletOpening = false, bBulletFlightSmall = false, bBulletFlightBig = false;
    int32 BulletFrames = 0, BulletIssues = 0, BulletCleaned = 0;
    int32 MuzzleFrames = 0;
    float LatestChargeAge = 0.f;
    TMap<int32,TWeakObjectPtr<AActor>> LiveBulletVisuals;
    TSet<int32> SeenBulletVisuals;
    double SmallBulletScale = 0., BigBulletScale = 0.;

    void BulletIssue(const TCHAR* Cause,int32 Cue)
    {
        if (++BulletIssues <= 8)
            UE_LOG(LogTemp,Warning,TEXT("JX_BULLET_QA issue=%s cue=%d"),Cause,Cue);
    }

    void SampleBullet(AJXWallConcert& C,AJXWallPlayerController& PC)
    {
        if (!bBulletQA) return;
        bNoOpeningProjectile = C.IsAstralPhaseRound();
        if (BulletCaptureRestore > 0 && --BulletCaptureRestore == 0)
            PC.SetControlRotation(BulletCaptureView);

        for (const auto& Charge : C.AstralMuzzleFX)
        {
            const UNiagaraComponent* FX=Charge.Get();
            if (!FX) continue;
            ++MuzzleFrames;
            LatestChargeAge=FMath::Max(LatestChargeAge,FX->GetDesiredAge());
            if (!FX->GetAsset() || FX->GetAsset()!=C.AstralChargeSystem ||
                FX->GetDesiredAge()<0.f || FX->GetDesiredAge()>3.12f)
                BulletIssue(TEXT("incorrect_muzzle_phase"),INDEX_NONE);
        }
        TSet<int32> StillFlying;
        for (const auto& V : C.BreachVolleys)
        {
            if (!V.bLaunched || V.bResolved || V.bStopped || V.bInterrupted) continue;
            StillFlying.Add(V.Cue);
            AActor* Visual = V.AstralBoltVisual.Get();
            if (!Visual)
            {
                BulletIssue(TEXT("missing_active_visual"),V.Cue);
                continue;
            }
            LiveBulletVisuals.FindOrAdd(V.Cue) = Visual;
            ++BulletFrames;
            const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Visual->FindComponentByTag(UStaticMeshComponent::StaticClass(),TEXT("T1OpticalWake")));
            if (!Mesh || !Mesh->GetStaticMesh())
            {
                BulletIssue(TEXT("missing_mesh"),V.Cue);
                continue;
            }
            if (Visual->GetClass()->GetOutermost()->GetName() != TEXT("/Game/VFX/Bullet/Astral/BP_T1_HissBoltVisual") ||
                Mesh->GetStaticMesh()->GetOutermost()->GetName() != TEXT("/Game/VFX/Bullet/Astral/SM_T1_AstralEyeWake"))
                BulletIssue(TEXT("unexpected_asset"),V.Cue);
            const auto* Iris = Cast<UStaticMeshComponent>(Visual->FindComponentByTag(UStaticMeshComponent::StaticClass(),TEXT("T1Eye")));
            if (!Iris || !Iris->GetStaticMesh() || Iris->GetCollisionEnabled() != ECollisionEnabled::NoCollision ||
                Iris->GetStaticMesh()->GetOutermost()->GetName() != TEXT("/Game/BetweenWorlds/Art/AstralOculus/SM_AstralOculus_01"))
                BulletIssue(TEXT("unexpected_eye"),V.Cue);
            static const FName ExpectedMaterials[] = {TEXT("M_T1_PressureWake"),TEXT("M_T1_EyeHiss")};
            for (int32 Slot = 0; Slot < UE_ARRAY_COUNT(ExpectedMaterials); ++Slot)
            {
                const UMaterialInterface* SlotMaterial = Mesh->GetMaterial(Slot);
                if (!SlotMaterial || !SlotMaterial->GetMaterial() || SlotMaterial->GetMaterial()->GetFName() != ExpectedMaterials[Slot])
                    BulletIssue(TEXT("unexpected_material_slot"),V.Cue);
            }
            if (Mesh->GetCollisionEnabled() != ECollisionEnabled::NoCollision)
                BulletIssue(TEXT("mesh_collision_enabled"),V.Cue);
            if ((V.Ball.IsValid() && V.Ball->IsVisible()) || (V.Trail.IsValid() && V.Trail->IsVisible()))
                BulletIssue(TEXT("visible_legacy_projectile"),V.Cue);
            const FVector Direction = (V.Target-V.Origin).GetSafeNormal();
            const double Alignment = FVector::DotProduct(Direction,Visual->GetActorForwardVector());
            const double PositionError = FVector::Dist(V.WaterIntercept ? V.WaterIntercept->Display : V.Previous,Visual->GetActorLocation());
            if (PositionError > .02 || Alignment < .999)
                BulletIssue(TEXT("flight_transform_mismatch"),V.Cue);

            const double Age = V.LastSweep-V.Fire;
            const double Phase = FMath::Clamp(Age/FMath::Max(.001,V.Arrival-V.Fire),0.,1.);
            if (Phase < .12 || Phase > .78 || Visual->IsHidden()) continue;
            const auto& Data = Mesh->GetCustomPrimitiveData().Data;
            const float WakeStrength = Data.IsValidIndex(6) ? Data[6] : -1.f;
            if (WakeStrength <= 1.f) BulletIssue(TEXT("wake_idle_during_flight"),V.Cue);
            const double Scale = Visual->GetActorScale3D().GetAbsMax();
            const bool bBigVisual = V.bAstralBig || C.IsEmpoweredGuard(V);
            const UNiagaraComponent* Flight = V.AstralFlightFX.Get();
            if (bBigVisual != IsValid(Flight) || (Flight && (!Flight->GetAsset() || Flight->GetAsset()!=C.AstralFlightSystem ||
                Flight->GetAttachParent() != Visual->GetRootComponent() ||
                !FMath::IsNearlyEqual(Flight->GetDesiredAge(),float(3.12+2.43*Phase),.015f))))
                BulletIssue(TEXT("incorrect_heavy_flight_phase"),V.Cue);
            if (bBigVisual) BigBulletScale = FMath::Max(BigBulletScale,Scale);
            else SmallBulletScale = FMath::Max(SmallBulletScale,Scale);
            if (V.bOpeningShot) bBulletOpening = true;
            else if (bBigVisual) bBulletFlightBig = true;
            else bBulletFlightSmall = true;
            if (!SeenBulletVisuals.Contains(V.Cue))
            {
                SeenBulletVisuals.Add(V.Cue);
                UE_LOG(LogTemp,Display,TEXT("JX_BULLET_QA visual cue=%s motion=%s opening=%d scale=%.4f wake=%.4f errorCm=%.5f forward=%.6f"),
                    *C.Notes[V.Cue].Id.ToString(),V.bAstralBig?TEXT("Big"):TEXT("Small"),int32(V.bOpeningShot),
                    Scale,WakeStrength,PositionError,Alignment);
            }

            bool& Captured = bBigVisual ? bCapturedBig : bCapturedSmall;
            if (BulletCaptureBase.IsEmpty() || Captured || V.bOpeningShot || BulletCaptureRestore || FScreenshotRequest::IsScreenshotRequested())
                continue;
            FVector Eye;
            FRotator View;
            PC.GetPlayerViewPoint(Eye,View);
            const FVector Bearing = Visual->GetActorLocation()-Eye;
            const double Range = Bearing.Size();
            if (Range < 250. || Range > 950.) continue;
            BulletCaptureView = PC.GetControlRotation();
            PC.SetControlRotation(Bearing.Rotation());
            FScreenshotRequest::RequestScreenshot(BulletCaptureBase+(bBigVisual?TEXT("_big.png"):TEXT("_small.png")),false,false);
            BulletCaptureRestore = 2;
            Captured = true;
        }
        for (auto It = LiveBulletVisuals.CreateIterator(); It; ++It)
        {
            if (StillFlying.Contains(It.Key())) continue;
            if (It.Value().IsValid()) BulletIssue(TEXT("visual_survived_resolution"),It.Key());
            else ++BulletCleaned;
            It.RemoveCurrent();
        }
    }

    void ReportBulletQA(bool bWon) const
    {
        if (!bBulletQA) return;
        const bool bPassed = bWon && BulletFrames > 0 && BulletIssues == 0 && BulletCleaned > 0 &&
            (bNoOpeningProjectile || bBulletOpening) && bBulletFlightSmall && bBulletFlightBig && BigBulletScale > SmallBulletScale && LatestChargeAge>2.5f;
        UE_LOG(LogTemp,Display,TEXT("JX_BULLET_QA %s sampled=%d frames=%d issues=%d cleaned=%d opening=%d small=%d big=%d smallScale=%.4f bigScale=%.4f muzzleFrames=%d latestChargeAge=%.4f"),
            bPassed?TEXT("PASS"):TEXT("FAIL"),SeenBulletVisuals.Num(),BulletFrames,BulletIssues,BulletCleaned,
            int32(bBulletOpening),int32(bBulletFlightSmall),int32(bBulletFlightBig),SmallBulletScale,BigBulletScale,MuzzleFrames,LatestChargeAge);
    }

    double LastNearSample = -1.;
    TMap<int32,double> LoggedPlayerTargets;
    void SampleNear(AJXWallConcert& C, AB1DualGunActor& B)
    {
        const double T=C.Playhead;
        if(!bNearQA || T<=LastNearSample || C.bAudioDone)return;
        LastNearSample=T;
        for(const auto& V:C.BreachVolleys)
        {
            if(!C.CanPreviewPunch(V))continue;
            const int32 Key=2*V.Cue+int32(V.bGuardCounterCore);
            const double Target=C.FixedSinglePunchTime(V);
            const double* Prior=LoggedPlayerTargets.Find(Key);
            if(Prior && FMath::IsNearlyEqual(*Prior,Target))continue;
            LoggedPlayerTargets.Add(Key,Target);
            const auto& Note=C.Notes[V.Cue];
            UE_LOG(LogTemp,Display,TEXT("JX_NEAR_OPPORTUNITY observed=%.6f cue=%d counter=%d warning=%.6f preview=%.6f target=%.6f early=%.6f late=%.6f deadline=%.6f"),
                T,V.Cue,int32(V.bGuardCounterCore),V.Warning,C.FixedSinglePunchPreviewStart(V),Target,C.CueEarly(Note),C.CueLate(Note),C.BreachAttackEnd(V));
        }
        int32 Flights=0;
        for(const auto& S:C.OutgoingShots)
            if(S.bActive && S.bOnBeat && C.Notes.IsValidIndex(S.Cue))++Flights;
        FName Surface; int32 Kind; bool Air,Breach,Arrived;
        FVector Guide;
        if(!C.GetAstralGroundSample(Surface,Kind,Guide,Air,Breach,Arrived))return;
        const FVector P=B.GetActorLocation();
        const FVector Player=C.BreachBodyAnchor();
        const FVector Core=C.ChargeCore->GetComponentLocation();
        UE_LOG(LogTemp,Display,TEXT("JX_NEAR_FRAME t=%.6f x=%.3f y=%.3f z=%.3f gx=%.3f gy=%.3f gz=%.3f px=%.3f py=%.3f cue=%d visible=%d cx=%.3f cy=%.3f cz=%.3f flights=%d air=%d arrived=%d"),
            T,P.X,P.Y,P.Z,Guide.X,Guide.Y,Guide.Z,Player.X,Player.Y,C.BreachCoreCue,int32(C.ChargeCore->IsVisible()),
            Core.X,Core.Y,Core.Z,Flights,int32(Air),int32(Arrived));
    }
    double LastGroundSample = -1.;
    void SampleGround(AJXWallConcert& C, AB1DualGunActor& B, AJXWallPlayerController& PC)
    {
        if (!PendingCapture.IsEmpty())
        {
            FVector Eye; FRotator Look;
            PC.GetPlayerViewPoint(Eye,Look);
            PC.SetControlRotation((C.AstralChestLocation()-Eye).Rotation());
            if (++CaptureFrames == 4) FScreenshotRequest::RequestScreenshot(PendingCapture,false,false);
            if (CaptureFrames >= 7)
            {
                PC.SetControlRotation(OriginalView);
                PendingCapture.Reset();
            }
        }
        const double VisualTime = C.Playhead+C.PostAudioVisualSeconds;
        if (!bGroundQA || VisualTime-LastGroundSample < .079) return;
        LastGroundSample = VisualTime;
        FName Name;
        int32 Kind;
        FVector Guide, Left, Right;
        bool Air, Breach, Cube;
        if (!C.GetAstralGroundSample(Name,Kind,Guide,Air,Breach,Cube)) return;
        if (bCadenceQA && B.Body)
        {
            if (UAnimSingleNodeInstance* Playback = B.Body->GetSingleNodeInstance())
            {
                if (const UAnimSequence* Clip = Cast<UAnimSequence>(Playback->GetCurrentAsset()))
                    UE_LOG(LogTemp,Display,TEXT("JX_CADENCE_POSE t=%.6f clip=%s pos=%.6f length=%.6f state=%d"),
                        VisualTime,*Clip->GetName(),Playback->GetCurrentTime(),Clip->GetPlayLength(),int32(B.GetBossState()));
            }
        }
        B.GetPatrolFootSupportsWorld(FVector::UpVector,Left,Right);
        const FVector Contact=B.GetPatrolBodyLowWorld(FVector::UpVector);
        const FVector Root = B.GetActorLocation();
        UE_LOG(LogTemp,Display,TEXT("GROUND_QA_SAMPLE t=%.3f kind=%d name=%s air=%d breach=%d cube=%d root=(%.2f,%.2f,%.2f) left=(%.2f,%.2f,%.2f) right=(%.2f,%.2f,%.2f) guide=(%.2f,%.2f,%.2f) scale=%.3f pose=%d body=(%.2f,%.2f,%.2f) lift=%.3f"),
            VisualTime,Kind,*Name.ToString(),Air,Breach,Cube,Root.X,Root.Y,Root.Z,Left.X,Left.Y,Left.Z,Right.X,Right.Y,Right.Z,Guide.X,Guide.Y,Guide.Z,B.GetActorScale3D().Z,int32(B.GetBossState()),Contact.X,Contact.Y,Contact.Z,B.GetPatrolAuthoredLiftCm());
        if (!GroundCaptureBase.IsEmpty())
        {
            if (Breach && !Cube && !bCapturedOpening && Root.X < 4850.)
            {
                CueCapture(PC,GroundCaptureBase+TEXT("_run.png"));
                bCapturedOpening = true;
            }
            if (Kind == 1 && !Air && !bCapturedLanding)
            {
                CueCapture(PC,GroundCaptureBase+TEXT("_landing.png"));
                bCapturedLanding = true;
            }
        }
    }
    FString FinaleScreenshot;
    FString FinaleCaptureBase;
    TWeakObjectPtr<AJXWallConcert> FinaleConcert;
    bool bFinaleSmoke = false, bFramedFinale = false;
    bool bFinaleChargeQA = false;
    int32 FinaleStage = 0;
    static constexpr int32 FinaleStageCount = 8;

    void FrameFinale(AJXWallConcert& C, AB1DualGunActor& B, AJXWallPlayerController& PC)
    {
        if (bFramedFinale || FinaleCaptureBase.IsEmpty() || !PC.PlayerCameraManager) return;
        FVector Eye;
        FRotator View;
        PC.GetPlayerViewPoint(Eye,View);
        const FVector Feet = B.GetPatrolSupportWorld(FVector::UpVector);
        const FVector Aim = FMath::Lerp(C.AstralChestLocation(),Feet,.20);
        const double Height = FMath::Max(100., C.AstralHeadLocation().Z - Feet.Z + 20.);
        const double Distance = FVector::Dist(Eye,Aim);
        const float FOV = FMath::Clamp(float(FMath::RadiansToDegrees(2. * FMath::Atan(Height * (16./9.) / FMath::Max(1., Distance)))), 14.f, 88.f);
        PC.SetControlRotation((Aim-Eye).Rotation());
        PC.PlayerCameraManager->SetFOV(FOV);
        // Optional inspection view. Leave actual wall geometry, cover and damage checks intact.
        if (C.Room && FParse::Param(FCommandLine::Get(), TEXT("JXFloorCloseup")))
        {
            TArray<USceneComponent*> Children;
            C.Room->GetChildrenComponents(false, Children);
            for (USceneComponent* Child : Children)
                if (UProceduralMeshComponent* Wall = Cast<UProceduralMeshComponent>(Child))
                    PC.HiddenPrimitiveComponents.AddUnique(TWeakObjectPtr<UPrimitiveComponent>(Wall));
        }
        bFramedFinale = true;
        UE_LOG(LogTemp,Display,TEXT("JX_FINALE_QA playerView rangeCm=%.2f heightCm=%.2f fov=%.2f"),Distance,Height,FOV);
    }

    void SampleFinale(AJXWallConcert& C)
    {
        if (bFinished || FinaleStage == FinaleStageCount || (!FinaleCaptureBase.IsEmpty() && FScreenshotRequest::IsScreenshotRequested())) return;
        AB1DualGunActor* B = C.GetAstralBoss();
        if (!B) return;
        const bool bBefore = FinaleStage == 0;
        const double VisualTime = C.Playhead + C.PostAudioVisualSeconds;
        const double Age = bBefore ? -1. : VisualTime - C.AstralFinaleStart + C.AstralFinaleEntryAge;
        const double FadeAge = C.AstralFinaleFadeAt >= 0. ? VisualTime - C.AstralFinaleFadeAt : -1.;
        static const TCHAR* Names[] = {TEXT("Before"),TEXT("Impact"),TEXT("FirstHit"),TEXT("SecondHit"),TEXT("Fall"),TEXT("Fallen"),TEXT("Fade"),TEXT("Gone")};
        static_assert(UE_ARRAY_COUNT(Names) == FinaleStageCount);
        const bool bHitStart = C.AstralFinishingHand != INDEX_NONE;
        const double Ages[] = {0.,bHitStart ? 1.40 : .48,1.52,2.92,4.98};
        if (bBefore)
        {
            if (!bPlaying || C.Notes.IsEmpty() || C.Playhead < C.Notes.Last().Time - .36 ||
                C.AstralFinalPhase != AJXWallConcert::EAstralFinalPhase::None) return;
        }
        else if (C.AstralFinaleStart < 0. || (FinaleStage <= 4 && Age < Ages[FinaleStage]) ||
            (FinaleStage == 5 && FadeAge < .02) || (FinaleStage == 6 && FadeAge < .65) ||
            (FinaleStage == 7 && !B->IsHidden())) return;

        const auto* FX = C.AstralDeathFX.Get();
        const FName Action = B->GetActiveActionName();
        const float ClipTime = B->GetAttackTime();
        const bool bCorrectFX = FX && FX->GetAsset() && FX->GetAsset()->GetOutermost()->GetName() ==
            TEXT("/Game/VFX/Bullet/Astral/NS_T1_BossDeathThunder");
        const bool bCityFXVisible = C.CityEffectSlots.ContainsByPredicate([](const auto& Slot)
        {
            const UStaticMeshComponent* Mesh = Slot.Mesh.Get();
            return Mesh && Mesh->IsVisible();
        });
        const double FXAheadCm = FX ? FVector::DotProduct(FX->GetComponentLocation() - C.AstralChestLocation(),
            B->GetActorRightVector().GetSafeNormal2D()) : 0.;
        bool bCorrect = ((FinaleStage == 7) == B->IsHidden()) && !bCityFXVisible;
        if (bBefore) bCorrect &= !FX;
        if (FinaleStage >= 1 && FinaleStage <= 4)
        {
            const int32 ExpectedCue = bHitStart ? FMath::Max(1, FinaleStage-1) : FinaleStage-1;
            bCorrect &= bCorrectFX && FX->IsActive() && C.AstralFinaleCue == ExpectedCue;
            if (bHitStart && FinaleStage == 1)
                bCorrect &= C.AstralFinaleEntryAge == 1.40 && Age < 1.52 && Action == TEXT("Hit_hit_body_front_strong");
        }
        if (bFinaleChargeQA)
        {
            UAudioComponent* Charge = C.AstralFinaleVoices.IsEmpty() ? nullptr : C.AstralFinaleVoices[0].Get();
            const bool bChargePlaying = Charge && Charge->IsPlaying() && Charge->GetSound() == C.AstralFinaleChargeSound;
            const bool bExpected = FinaleStage > 0 && FinaleStage < FinaleStageCount-1;
            bCorrect &= bExpected ? bChargePlaying : C.AstralFinaleVoices.IsEmpty();
            UE_LOG(LogTemp,Display,TEXT("JX_FINALE_QA charge phase=%s age=%.5f playing=%d expected=%d"),
                Names[FinaleStage],Age,bChargePlaying,bExpected);
        }
        if (FinaleStage == 1) bCorrect &= FXAheadCm > 10. * B->GetActorScale3D().GetAbsMax();
        if (FinaleStage == 2 || FinaleStage == 3) bCorrect &= Action == TEXT("Hit_hit_body_front_strong") && ClipTime < .5f;
        if (FinaleStage == 4) bCorrect &= Action == TEXT("Dead_Dead4") && B->GetBossState() == EB1BossState::Dying;
        if (FinaleStage == 5 || FinaleStage == 6)
        {
            const UAnimSingleNodeInstance* Instance = B->Body ? B->Body->GetSingleNodeInstance() : nullptr;
            const float Pose = Instance ? Instance->GetCurrentTime() : -1.f;
            bCorrect &= B->GetBossState() == EB1BossState::Dead && FMath::IsNearlyEqual(Pose,1.30f,.003f);
            UE_LOG(LogTemp,Display,TEXT("JX_FINALE_QA settledPose=%.6f elapsed=%.6f"),Pose,ClipTime);
        }
        float Opacity = -1.f;
        if (FinaleStage == 6)
        {
            bCorrect &= C.AstralEntranceMIDs.Num() == 3;
            for (UMaterialInstanceDynamic* MID : C.AstralEntranceMIDs)
            {
                Opacity = MID ? MID->K2_GetScalarParameterValue(TEXT("EntranceVisibility")) : -1.f;
                bCorrect &= Opacity > .15f && Opacity < .85f;
            }
        }
        UE_LOG(LogTemp,Display,TEXT("JX_FINALE_QA phase=%s age=%.5f fadeAge=%.5f action=%s clip=%.4f state=%d fx=%d opacity=%.3f hidden=%d cityFX=%d aheadCm=%.2f ok=%d frame=%llu"),
            Names[FinaleStage],Age,FadeAge,*Action.ToString(),ClipTime,int(B->GetBossState()),bCorrectFX,Opacity,B->IsHidden(),
            bCityFXVisible,FXAheadCm,bCorrect,GFrameCounter);
        if (!bCorrect) { Finish(false,FString::Printf(TEXT("unexpected final presentation at %s"),Names[FinaleStage])); return; }
        if (!FinaleCaptureBase.IsEmpty())
            FScreenshotRequest::RequestScreenshot(FinaleCaptureBase + TEXT("_") + Names[FinaleStage] + TEXT(".png"),false,false);
        ++FinaleStage;
    }
    bool bScreenshotRequested = false;
    double Started = 0., LastProgress = -20., CoverShotAt = -100.;
    bool bPlayChart = false, bMissLast = false, bFinalAttempt = false, bFinalVerified = false;
    bool bAimAtChest = false;
    int32 ScoreBeforeLast = 0, HitsBeforeLast = 0;
    bool bRules = false, bFinished = false, bPlaying = false, bSawDying = false, bSawHit = false;
    bool bFall = false, bDown = false, bRise = false, bDodge = false;
    bool bMenu = false, bSelected = false, bWalk = false, bRun = false;
    TOptional<FVector> FirstFoot;
    double MaxTravel = 0.;
    int32 B1Left = 0, B1Right = 0, Small = 0, Big = 0, ShotsSent = 0;
    int32 DodgeTries = 0, LastHP = -1;
    int32 DodgeCue = INDEX_NONE, DamageCue = INDEX_NONE;
    double DodgeUntil = -1., DamageUntil = -1.;
    FKey Lean = EKeys::Q;
    TSet<int32> SeenReleases;
    TMap<int32,uint8> SentHands;
    TSet<FKey> Held;

    void Finish(bool Success, const FString& Detail)
    {
        if (bFinished) return;
        if (!DamageCaptureBase.IsEmpty() && (DamageStage[0] != DamageFrameCount || DamageStage[1] != DamageFrameCount))
        {
            UE_LOG(LogTemp,Error,TEXT("JX_DAMAGE_QA incomplete normal=%d/%d heavy=%d/%d"),
                DamageStage[0],DamageFrameCount,DamageStage[1],DamageFrameCount);
            Success = false;
        }
        bFinished = true;
        UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL_QA %s %s left=%d right=%d small=%d big=%d hitPose=%d fall=%d down=%d rise=%d dodge=%d lastVerified=%d dying=%d walk=%d run=%d travelCm=%.2f"),
            Success?TEXT("PASS"):TEXT("FAIL"),*Detail,B1Left,B1Right,Small,Big,bSawHit,bFall,bDown,bRise,bDodge,bFinalVerified,bSawDying,bWalk,bRun,MaxTravel);
        FPlatformMisc::RequestExitWithStatus(false, Success ? 0 : 1);
    }

    void Key(AJXWallPlayerController& PC, FKey K, bool bPressed)
    {
        if (Held.Contains(K) == bPressed) return;
        if (bPressed) Held.Add(K); else Held.Remove(K);
        PC.InputKey(FInputKeyEventArgs::CreateSimulated(K,bPressed?IE_Pressed:IE_Released,bPressed?1.f:0.f));
    }

    bool Shoot(AJXWallConcert& C, FVector Target, bool bLeft)
    {
        FVector Eye, Look;
        FVector From = C.ViewGuard(Eye,Look);
        From += FVector::CrossProduct(FVector::UpVector,Look).GetSafeNormal()*(bLeft?-8.:8.) - FVector::UpVector*7.;
        const bool Accepted = C.FireFromHandInDirection((Target-From).GetSafeNormal(),bLeft);
        ShotsSent += Accepted;
        return Accepted;
    }

    FString GuardCaptureBase;
    bool bGuardCloseUp = false;
    TWeakObjectPtr<AJXWallConcert> GuardConcert;
    double LastGuardFrame = -1.;
    double GuardShotTime = -1., RippleStart = -1.;
    int32 GuardScore = 0, GuardHP = 0, GuardAttacks = 0;
    bool bCapturedBefore = false, bCapturedWave = false, bWaveCleared = false;

    void CaptureGuardFrame(FViewport* Viewport)
    {
        auto* C = GuardConcert.Get();
        if (!C || GuardShotTime < 0. || bWaveCleared || !C->GetWorld()->GetGameViewport() ||
            C->GetWorld()->GetGameViewport()->Viewport != Viewport || FScreenshotRequest::IsScreenshotRequested()) return;
        if (C->Playhead-LastGuardFrame < 1./90.) return;
        LastGuardFrame = C->Playhead;
        const FString Frame = FString::Printf(TEXT("%s_Frame_%07d.bmp"), *GuardCaptureBase, FMath::RoundToInt(C->Playhead*1000.));
        FScreenshotRequest::RequestScreenshot(Frame,false,false);
    }

    void SampleGuardRipple(AJXWallConcert& C, AJXWallPlayerController& PC, AB1DualGunActor& B)
    {
        GuardConcert = &C;
        const double Now = C.Playhead;
        if (!C.IsBreachBossCombatOpen() || C.IsAstralApproachDefenseOnly()) return;
        if (Now > 115.) { Finish(false,TEXT("guard ripple or subsequent beat hit missing")); return; }
        if (C.BreachShield->IsVisible() || !C.GuardRippleMaterial || !C.GuardDischargeMaterial)
        { Finish(false,TEXT("legacy B1 shield visible or ripple material missing")); return; }
        bool bHasRipple = false;
        for (const auto& Slot : C.GuardRipples)
            bHasRipple |= Slot.Mesh.IsValid() && Slot.Mesh->IsVisible();
        FVector Eye, Forward;
        C.ViewGuard(Eye,Forward);
        const FVector Focus=C.AstralChestLocation();
        const double Height=FMath::Max(60.,2.*FVector::Dist(Focus,C.AstralHeadLocation()));
        PC.SetControlRotation((Focus-Eye).Rotation());
        if (bGuardCloseUp && PC.PlayerCameraManager)
        {
            PC.PlayerCameraManager->SetFOV(FMath::Clamp(float(FMath::RadiansToDegrees(
                2.*FMath::Atan(Height*2.15/FVector::Dist(Focus,Eye)))),3.f,75.f));
        }
        if (GuardShotTime >= 0. && !bWaveCleared)
        {
            if (bHasRipple && RippleStart < 0.)
            {
                RippleStart = Now;
                UE_LOG(LogTemp,Display,TEXT("JX_GUARD_QA contact pcm=%.4f coreOpen=%d hp=%d score=%d attacks=%d"),
                    Now,C.ChargeCore->IsVisible(),C.BossHP,C.Score,C.Attacks);
            }
            if (C.BossHP != GuardHP || C.Attacks != GuardAttacks || C.Score != GuardScore ||
                C.AstralFlinchStart >= GuardShotTime || (bHasRipple && (C.ImpactFlash->IsVisible() || C.ContactFlash->IsVisible())))
            { Finish(false,TEXT("offbeat B1 hit produced gameplay or generic impact feedback")); return; }
            if (bHasRipple && !bCapturedWave && Now-RippleStart >= .23)
            {
                for (const auto& Slot : C.GuardRipples)
                {
                    if (!Slot.Mesh.IsValid() || !Slot.Mesh->IsVisible()) continue;
                    const auto* Film=Slot.Mesh->GetProcMeshSection(0);
                    const auto* Arc=Slot.Mesh->GetProcMeshSection(1);
                    if (Slot.Mesh->GetAttachParent()!=B.Body || Slot.Mesh->GetAttachSocketName().IsNone() ||
                        !Film || Film->ProcVertexBuffer.IsEmpty() || !Arc || Arc->ProcVertexBuffer.IsEmpty())
                    { Finish(false,TEXT("missing bone attachment, pressure sheet or discharge geometry")); return; }
                    const FVector Anchor=Slot.Mesh->GetComponentLocation();
                    if (FVector::Dist(B.Body->GetSocketLocation(Slot.Mesh->GetAttachSocketName()),Anchor)>Height)
                    { Finish(false,TEXT("detached body impact")); return; }
                    FVector2D Screen;
                    PC.ProjectWorldLocationToScreen(Slot.Mesh->GetComponentLocation(),Screen);
                    UE_LOG(LogTemp,Display,TEXT("JX_GUARD_QA draw xy=%s radiusCm=%.2f age=%.3f"),
                        *Screen.ToString(),Slot.Mesh->Bounds.SphereRadius,Now-Slot.Start);
                }
                FScreenshotRequest::RequestScreenshot(GuardCaptureBase+TEXT("_Wave.bmp"),false,false);
                bCapturedWave = true;
            }
            if (RippleStart >= 0. && Now-RippleStart >= .69)
            {
                if (bHasRipple || !bCapturedWave) { Finish(false,TEXT("B1 ripple failed to expire")); return; }
                FScreenshotRequest::RequestScreenshot(GuardCaptureBase+TEXT("_Clear.png"),false,false);
                bWaveCleared = true;
            }
            else if (RippleStart < 0. && Now-GuardShotTime > .5) GuardShotTime = -1.; // Wall intercepted. Retry.
            return;
        }
        if (bWaveCleared && C.Attacks > GuardAttacks && C.Score > GuardScore)
        {
            Finish(!bHasRipple,TEXT("B1 offbeat contact, fade and on-beat scoring"));
            return;
        }
        for (const auto& V : C.BreachVolleys)
        {
            if (!C.CanPreviewPunch(V)) continue;
            const double Offset = Now-C.FixedSinglePunchTime(V);
            if (!bCapturedBefore && Offset < -.74)
            {
                FScreenshotRequest::RequestScreenshot(GuardCaptureBase+TEXT("_Before.png"),false,false);
                bCapturedBefore = true;
            }
            // The core now opens inside the early GOOD window. Send the body
            // probe before that window, and wait for the core for the scoring shot.
            if (bWaveCleared && (!C.ChargeCore->IsVisible() || V.Cue != C.BreachCoreCue)) continue;
            const auto Timing = C.GetPunchTiming();
            if (!bWaveCleared && Offset < -Timing.Early-.06 && Offset >= -Timing.Early-.46 && GuardShotTime < 0.)
            {
                if (C.BreachVolleys.ContainsByPredicate([&](const auto& Other)
                    { return C.CanPreviewPunch(Other) && Timing.Grade(Now-C.FixedSinglePunchTime(Other)) != EJXPunchGrade::Miss; }))
                    continue;
                if (bHasRipple)
                { Finish(false,TEXT("B1 ripple visible while idle")); return; }
                GuardScore=C.Score; GuardHP=C.BossHP; GuardAttacks=C.Attacks;
                const FVector Side=FVector::CrossProduct(FVector::UpVector,Focus-Eye).GetSafeNormal();
                const FVector Gap=Focus+Side*Height*1.65;
                AJXWallConcert::FAstralGuardHit Miss, Body;
                const FVector Torso=FMath::Lerp(Focus,B.Body->GetSocketLocation(TEXT("Hips")),.42);
                const FVector Target=bGuardCloseUp ? FMath::Lerp(Focus,C.AstralHeadLocation(),.38) : Torso;
                if (C.AstralBodyContact(Eye,Gap+(Gap-Eye).GetSafeNormal()*Height,C.BallRadiusCm,Miss) ||
                    !C.AstralBodyContact(Eye,Target,C.BallRadiusCm,Body) || Body.Bone.IsNone() ||
                    FMath::Abs(FMath::PointDistToSegment(Body.Point,Body.AxisA,Body.AxisB)-Body.Radius)>.05)
                { Finish(false,TEXT("body surface contact or empty-space rejection")); return; }
                if (Shoot(C,Target,true))
                {
                    GuardShotTime = Now;
                    UE_LOG(LogTemp,Display,TEXT("JX_GUARD_QA offbeat pcm=%.4f offset=%.4f"),Now,Offset);
                }
                return;
            }
            if (bWaveCleared && FMath::Abs(Offset) < .07 && !C.bShotActive)
                Shoot(C,C.ChargeCore->GetComponentLocation(),false);
        }
    }

    void Combat(AJXWallConcert& C, AJXWallPlayerController& PC, AB1DualGunActor& B)
    {
        const double Now = C.Playhead;
        if (C.IsAstralPhaseRound() && !C.bAstralPlayerOpened)
        {
            // Use the supported late wall opening to exercise the actual boss chart directly.
            if (Now >= C.ChartWindow.MobEnd && !C.bShotActive) C.FireInDirection(C.RoomFrame.GetUnitAxis(EAxis::X));
            return;
        }
        if (!GuardCaptureBase.IsEmpty()) { SampleGuardRipple(C,PC,B); return; }
        const auto State = B.GetBossState();
        if (!FirstFoot.IsSet()) FirstFoot = B.GetActorLocation();
        MaxTravel = FMath::Max(MaxTravel,FVector::Dist2D(FirstFoot.GetValue(),B.GetActorLocation()));
        bWalk |= State == EB1BossState::Walking;
        bRun |= State == EB1BossState::Running;
        bSawHit |= State == EB1BossState::Hit || C.AstralFlinchStart >= 0.;
        bFall |= State == EB1BossState::Falling;
        bDown |= State == EB1BossState::Downed;
        bRise |= State == EB1BossState::Rising;
        bDodge |= C.CityLastDodgeAwardedStart >= 0.;
        if (State == EB1BossState::Dead || State == EB1BossState::Dying)
        {
            Finish(false,TEXT("early death while PCM was active"));
            return;
        }
        if (LastHP != C.PlayerHP)
        {
            UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL_QA life time=%.3f previous=%d hp=%d"),Now,LastHP,C.PlayerHP);
            LastHP = C.PlayerHP;
        }
        const AJXWallConcert::FBreachVolley* Incoming = nullptr;
        for (const auto& V : C.BreachVolleys)
        {
            if (V.bAstralReleased && V.Cue == C.AstralAttackCue && !SeenReleases.Contains(V.Cue) && B.PerformanceSet)
            {
                const auto* A = B.PerformanceSet->Actions.FindByPredicate([&](const FB1PerformanceAction& X)
                    {return X.ActionName == C.AstralAttackName;});
                if (A && A->Phrase.Cues.Num() == 1)
                {
                    SeenReleases.Add(V.Cue);
                    const auto& Gun = A->Phrase.Cues[0];
                    B1Left += Gun.Hand == EB1GunHand::Left;
                    B1Right += Gun.Hand == EB1GunHand::Right;
                    Big += Gun.Motion == EB1GunMotion::Big;
                    Small += Gun.Motion == EB1GunMotion::Small;
                    if (Now - V.Fire < .03)
                    {
                        const FVector Hand = C.AstralMuzzleLocation(Gun.Hand);
                        const FVector Other = C.AstralMuzzleLocation(Gun.Hand == EB1GunHand::Left ? EB1GunHand::Right : EB1GunHand::Left);
                        UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL_QA physical cue=%s ownCm=%.3f otherCm=%.3f age=%.4f"),
                            *C.Notes[V.Cue].Id.ToString(),FVector::Dist(Hand,V.Origin),FVector::Dist(Other,V.Origin),Now-V.Fire);
                    }
                }
            }
            if (!V.bOpeningShot && !V.bStopped && !V.bInterrupted && !V.bResolved && !V.bGuardCounterCore &&
                !C.IsHeavyTransferCue(V) && V.bGuardAimLocked && V.LockedWallFace == INDEX_NONE &&
                V.Arrival >= Now && V.Arrival-Now < .34 && (!Incoming || V.Arrival < Incoming->Arrival))
                Incoming = &V;
        }
        if (DodgeCue != INDEX_NONE && Now > DodgeUntil)
        {
            Key(PC,Lean,false);
            Key(PC,EKeys::LeftShift,false);
            DodgeCue = INDEX_NONE;
        }
        bool bGuard = false;
        if (Incoming)
        {
            const double Remaining = Incoming->Arrival - Now;
            // First let one live projectile hit, then try timed physical dodges and guards.
            const bool bNeedsDamage = !DamageCaptureBase.IsEmpty() &&
                DamageStage[int32(HasHeavyDamage(C,Incoming->Cue))] == 0;
            if (!bPlayChart && (C.Misses == 0 || bNeedsDamage) && (DamageCue == INDEX_NONE || Now > DamageUntil))
            {
                DamageCue = Incoming->Cue;
                DamageUntil = Incoming->Arrival + .02;
            }
            if (Incoming->Cue != DamageCue)
            {
                if (!bPlayChart && !bDodge && Incoming->bHeadTarget && DodgeCue == INDEX_NONE && DodgeTries < 4 &&
                    Remaining < .215 && Remaining > .10 && C.PlayerHP > 3)
                {
                    DodgeCue = Incoming->Cue;
                    DodgeUntil = Incoming->Arrival + .04;
                    ++DodgeTries;
                    const double Side = FVector::DotProduct(Incoming->Target - C.BreachBodyAnchor(), C.RoomFrame.GetUnitAxis(EAxis::Y));
                    Lean = Side > 0. ? EKeys::Q : EKeys::E;
                    Key(PC,Lean,true);
                    Key(PC,EKeys::LeftShift,true);
                }
                bGuard = Incoming->Cue != DodgeCue && Remaining < .10;
            }
        }
        Key(PC,EKeys::SpaceBar,bGuard);
        for (const auto& V : C.BreachVolleys)
        {
            if (!C.CanPreviewPunch(V)) continue;
            const double Offset = Now - C.FixedSinglePunchTime(V);
            const bool bLast = V.Cue == C.Notes.Num()-1 && !V.bGuardCounterCore;
            if (bLast && bFinaleSmoke && Offset >= -.52) FrameFinale(C,B,PC);
            // The core can remain locked in world space while the chest moves.
            // Exercise a punch toward the visible cue without moving either target.
            const FVector Aim = bAimAtChest ? C.AstralChestLocation() : C.ChargeCore->GetComponentLocation();
            if (Offset >= -1.45 && Offset < -.42 && Now-CoverShotAt > .17)
            {
                // Use actual player shots to clear a blocked route before its scoring window opens.
                int32 Wall;
                float Fraction;
                FVector Contact,Eye,Look;
                const FVector From = C.ViewGuard(Eye,Look);
                if (C.Room->SweepStructure(From,Aim,C.BallRadiusCm,Wall,Contact,Fraction) && Shoot(C,Aim,true))
                    CoverShotAt = Now;
            }
            if (!C.ChargeCore->IsVisible()) continue;
            if (Offset < -.012 || Offset > .15) continue;
            if (bLast)
            {
                if (bFinalAttempt) continue;
                ScoreBeforeLast = C.Score;
                HitsBeforeLast = C.Attacks;
                bFinalAttempt = bMissLast ? C.FireInDirection(-C.RoomFrame.GetUnitAxis(EAxis::X)) :
                    Shoot(C,Aim,true);
                UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL_QA lastInput song=%.6f target=%.6f accepted=%d aimAway=%d"),
                    Now,C.Notes.Last().Time,bFinalAttempt,bMissLast);
                continue;
            }
            const bool bPaired = C.IsHeavyTransferCue(V);
            // Leave authored missed doubles for both pre-launch Big and in-flight transfers.
            if (!bPlayChart && bPaired && V.Cue % 3 == 1) continue;
            if (!bPlayChart && !bFall && C.Attacks % 3 == 2 && Now > 95. &&
                (bPaired || C.AstralSecondsUntilNextRelease(Now) < 3.55)) continue;
            auto& Hands = SentHands.FindOrAdd(V.Cue);
            if (!(Hands & 1) && Shoot(C,Aim,true)) Hands |= 1;
            if (bPaired && !(Hands & 2) && Offset >= .032 && Shoot(C,Aim,false)) Hands |= 2;
        }
    }

    void Tick()
    {
        if (bFinished) return;
        const double Real = FPlatformTime::Seconds();
        if (Real-Started > 280.) { Finish(false,TEXT("timeout waiting for the live round")); return; }
        if (!GEngine) return;
        for (const FWorldContext& W : GEngine->GetWorldContexts())
        {
            UWorld* World = W.World();
            if (!World || (World->WorldType != EWorldType::Game && World->WorldType != EWorldType::PIE) || !World->HasBegunPlay()) continue;
            auto* Mode = World->GetAuthGameMode<AJXWallMode>();
            auto* PC = Cast<AJXWallPlayerController>(World->GetFirstPlayerController());
            if (!Mode || !Mode->Concert || !PC) continue;
            AJXWallConcert& C = *Mode->Concert;
            if (bFinaleSmoke)
            {
                FinaleConcert = &C;
                if (FinaleCaptureBase.IsEmpty()) SampleFinale(C);
            }
            if (bMenu && !bSelected && C.State == AJXWallConcert::EState::Songs)
            {
                bSelected = true;
                UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL_QA WallRoom songs -> Two"));
                C.InputKey(EKeys::One);
            }
            if (!bRules && C.State == AJXWallConcert::EState::Rules)
            {
                if (!C.IsAstralBossStage() || (bMenu ? !bSelected : !World->URL.HasOption(TEXT("JXAstralEntry"))))
                { Finish(false,TEXT("incorrect rules or direct map entry")); return; }
                bRules = true;
                UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL_QA %s rules -> Enter"),bMenu?TEXT("menu"):TEXT("direct"));
                C.InputKey(EKeys::Enter);
            }
            if (!bRules) continue;
            if (C.State == AJXWallConcert::EState::CityDefeated) { Finish(false,TEXT("player defeated")); return; }
            if (C.State == AJXWallConcert::EState::Results)
            {
                SampleBullet(C,*PC);
                ReportBulletQA(C.bWon);
                if (bFinaleSmoke)
                {
                    if (bPlayChart)
                    {
                        int32 Punches=0, Doubles=0;
                        for (int32 I=0; I<C.Notes.Num(); ++I)
                        {
                            const auto& Note=C.Notes[I];
                            if (!Note.Attack || Note.bHeavyOnly || Note.ManualBeat==INDEX_NONE ||
                                !C.ManualBeats.IsValidIndex(Note.ManualBeat) || C.ManualBeats[Note.ManualBeat].Lane!=1) continue;
                            const bool bPaired=Note.ManualResponseBeat!=INDEX_NONE;
                            if (!C.ScoredShotNotes.Contains(I) || (bPaired && !C.CityDualHandInterruptCues.Contains(I)))
                            {
                                Finish(false,FString::Printf(TEXT("missing scored punch or interrupt at %s"),*Note.Id.ToString()));
                                return;
                            }
                            ++Punches;
                            if (bPaired) ++Doubles;
                        }
                        UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL_QA chart punches=%d doubles=%d"),Punches,Doubles);
                    }
                    const bool bPassed = C.bWon && C.PlayerHP > 0 && bFinalVerified && bSawDying && FinaleStage == FinaleStageCount;
                    if (bFramedFinale && PC->PlayerCameraManager) PC->PlayerCameraManager->UnlockFOV();
                    Finish(bPassed,FString::Printf(TEXT("physical finisher stages=%d/%d won=%d hp=%d"),FinaleStage,FinaleStageCount,C.bWon,C.PlayerHP));
                    return;
                }
                Finish(C.bWon && bPlaying && Small && Big && B1Left && B1Right && C.Blocks && C.Attacks && C.Misses &&
                    bSawHit && bFall && bDown && bRise && bDodge && bWalk && MaxTravel > 20. &&
                    bFinalVerified && bSawDying && C.PlayerHP > 0 && C.Playhead > 145.,
                    FString::Printf(TEXT("result pcm=%.6f hp=%d blocks=%d hit=%d misses=%d shots=%d"),C.Playhead,C.PlayerHP,C.Blocks,C.Attacks,C.Misses,ShotsSent));
                return;
            }
            if (C.State != AJXWallConcert::EState::Playing) continue;
            auto* B = C.GetAstralBoss();
            if (!B) { Finish(false,TEXT("missing streamed B1 performer")); return; }
            if (!bPlaying)
            {
                bPlaying = true;
                UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL_QA playing track=%.6f notes=%d marks=%d actor=%s"),
                    C.Track?C.Track->Seconds():0.,C.Notes.Num(),C.ManualBeats.Num(),*B->GetPathName());
            }
            SampleNear(C,*B);
            SampleGround(C,*B,*PC);
            SampleBullet(C,*PC);
            if (!DamageCaptureBase.IsEmpty()) DamageConcert = &C;
            const bool bDamageReady = DamageCaptureBase.IsEmpty() ||
                (DamageStage[0] == DamageFrameCount && DamageStage[1] == DamageFrameCount && C.Blocks > 0);
            if (bDamageSmoke && !DamageCaptureBase.IsEmpty() && bDamageReady)
            {
                Finish(C.PlayerHP > 0,FString::Printf(TEXT("normal and heavy damage captured hp=%d blocks=%d"),C.PlayerHP,C.Blocks));
                return;
            }
            if (bBulletSmoke && bBulletFlightSmall && bBulletFlightBig && LatestChargeAge > 2.5f &&
                bDamageReady && BulletCleaned >= 2 && (BulletCaptureBase.IsEmpty() || (bCapturedSmall && bCapturedBig && !BulletCaptureRestore)))
            {
                ReportBulletQA(true);
                Finish(BulletIssues == 0 && BigBulletScale > SmallBulletScale,TEXT("normal and heavy eye projectile smoke"));
                return;
            }
            SampleOpeningSky(C);
            if (C.Playhead-LastProgress >= 20.)
            {
                LastProgress = C.Playhead;
                UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL_QA progress pcm=%.3f hp=%d guard=%d hits=%d miss=%d"),
                    C.Playhead,C.PlayerHP,C.Blocks,C.Attacks,C.Misses);
            }
            if (C.AstralFinalPhase == AJXWallConcert::EAstralFinalPhase::Dying)
            {
                if (!bSawDying)
                {
                    const bool bScored = C.ScoredShotNotes.Contains(C.Notes.Num()-1);
                    bFinalVerified = bFinalAttempt && (bMissLast ?
                        (!bScored && C.Score == ScoreBeforeLast && C.Attacks == HitsBeforeLast && C.bAudioDone &&
                         C.AstralFinishingHand == INDEX_NONE) :
                        (bScored && C.Score > ScoreBeforeLast && C.Attacks == HitsBeforeLast+1 &&
                         C.AstralFinishingHand != INDEX_NONE && C.AstralFinaleStart < C.Notes.Last().Time + .75));
                    if (!bFinalVerified) { Finish(false,TEXT("last scored punch or automatic missed-note fallback mismatch")); return; }
                    if (!FinaleScreenshot.IsEmpty() && !bScreenshotRequested)
                    {
                        FScreenshotRequest::RequestScreenshot(FinaleScreenshot,false,false);
                        bScreenshotRequested = true;
                    }
                }
                bSawDying = true;
                return;
            }
            if (C.AstralFinalPhase != AJXWallConcert::EAstralFinalPhase::None) return;
            if (!C.bAwaitingPCM && !C.bAudioDone) Combat(C,*PC,*B);
            return;
        }
    }
};

namespace
{
const FDelegateHandle RegisterAstralIntegrationQA = FCoreDelegates::OnFEngineLoopInitComplete.AddLambda([]
{
    if (!FParse::Param(FCommandLine::Get(),TEXT("JXAstralIntegrationQA"))) return;
    static FJXAstralIntegrationRegression Test;
    FParse::Value(FCommandLine::Get(),TEXT("JXAstralCapture="),Test.FinaleScreenshot);
    FParse::Value(FCommandLine::Get(),TEXT("JXAstralFinaleCapture="),Test.FinaleCaptureBase);
    Test.bFinaleChargeQA = FParse::Param(FCommandLine::Get(),TEXT("JXAstralFinaleChargeQA"));
    Test.bPlayChart = FParse::Param(FCommandLine::Get(),TEXT("JXAstralPlayChart"));
    Test.bAimAtChest = FParse::Param(FCommandLine::Get(),TEXT("JXAstralAimChest"));
    Test.bMissLast = FParse::Param(FCommandLine::Get(),TEXT("JXAstralMissLast"));
    Test.bFinaleSmoke = Test.bPlayChart || Test.bMissLast || Test.bFinaleChargeQA || !Test.FinaleCaptureBase.IsEmpty() ||
        FParse::Param(FCommandLine::Get(),TEXT("JXAstralFinaleSmoke"));
    if (!Test.FinaleCaptureBase.IsEmpty())
        UGameViewportClient::OnViewportRendered().AddLambda([](FViewport* Viewport)
        {
            AJXWallConcert* C = Test.FinaleConcert.Get();
            if (C && C->GetWorld() && C->GetWorld()->GetGameViewport() && C->GetWorld()->GetGameViewport()->Viewport == Viewport)
                Test.SampleFinale(*C);
        });
    FParse::Value(FCommandLine::Get(),TEXT("JXAstralSkyCapture="),Test.SkyCaptureBase);
    if (FParse::Value(FCommandLine::Get(),TEXT("JXB1GuardCapture="),Test.GuardCaptureBase))
    {
        Test.bGuardCloseUp = FParse::Param(FCommandLine::Get(),TEXT("JXB1GuardCloseUp"));
        UGameViewportClient::OnViewportRendered().AddLambda([](FViewport* Viewport){Test.CaptureGuardFrame(Viewport);});
    }
    Test.Started = FPlatformTime::Seconds();
    FParse::Value(FCommandLine::Get(),TEXT("JXAstralGroundCapture="),Test.GroundCaptureBase);
    Test.bGroundQA = FParse::Param(FCommandLine::Get(),TEXT("JXAstralGroundQA"));
    Test.bNearQA = FParse::Param(FCommandLine::Get(),TEXT("JXAstralNearQA"));
    Test.bBulletQA = FParse::Param(FCommandLine::Get(),TEXT("JXAstralBulletQA"));
    Test.bBulletSmoke = FParse::Param(FCommandLine::Get(),TEXT("JXAstralBulletSmoke"));
    Test.bDamageSmoke = FParse::Param(FCommandLine::Get(),TEXT("JXAstralDamageSmoke"));
    FParse::Value(FCommandLine::Get(),TEXT("JXAstralBulletCapture="),Test.BulletCaptureBase);
    if (FParse::Value(FCommandLine::Get(),TEXT("JXAstralDamageCapture="),Test.DamageCaptureBase) && !Test.DamageCaptureBase.IsEmpty())
        UGameViewportClient::OnViewportRendered().AddLambda([](FViewport* Viewport){Test.CaptureDamageFrame(Viewport);});
    Test.bCadenceQA = FParse::Param(FCommandLine::Get(),TEXT("JXAstralCadenceQA"));
    Test.bMenu = FParse::Param(FCommandLine::Get(),TEXT("JXAstralMenuQA"));
    FApp::SetUnfocusedVolumeMultiplier(1.f);
    UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL_QA armed"));
    FCoreDelegates::OnEndFrame.AddLambda([]{Test.Tick();});
});
}
#endif
