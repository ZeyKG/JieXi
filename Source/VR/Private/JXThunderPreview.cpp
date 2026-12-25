#include "JXWallConcert.h"

#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "AssetCompilingManager.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "JXThunderGlove.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "JXAstralOculusSwarm.h"
#include "JXCityHandPhase.h"
#include "JXFractureRoom.h"
#include "JXGloveTracking.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstanceController.h"
#include "ProceduralMeshComponent.h"
#include "UnrealClient.h"

// WallRoom -game -RenderOffscreen -NoHMD -JXThunderPreview [-JXThunderMovie] [-JXThunderWallPreview]
// -UserDir=<absolute JXThunder profile> with the unlocked Thunder glove equipped.
struct FJXThunderPreview
{
    using EState = AJXWallConcert::EState;
    static constexpr double Step = 1. / 30.;
    const bool bWalls = FParse::Param(FCommandLine::Get(), TEXT("JXThunderWallPreview"));
    const int32 Count = bWalls ? 195 : 309;
    const bool bMovie = FParse::Param(FCommandLine::Get(), TEXT("JXThunderMovie"));
    const double Started = FPlatformTime::Seconds();
    FString Output = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
    FString Pending;
    int32 Frame = -45, Captures = 0, Hits = 0;
    bool bLoading = false, bReady = false, bDone = false;
    float LastCharge[2] = {};
    int32 ChargeLoops[2] = {};
    FVector Target = FVector::ZeroVector;
    FVector ExpectedRay = FVector::ZeroVector;
    TWeakObjectPtr<UStaticMeshComponent> Dome;

    bool IsIsolated()
    {
        FString User;
        if (!FParse::Value(FCommandLine::Get(), TEXT("UserDir="), User) || FPaths::IsRelative(User)) return false;
        User = FPaths::ConvertRelativePathToFull(User);
        FPaths::NormalizeDirectoryName(User);
        FPaths::NormalizeDirectoryName(Output);
        return FPaths::GetCleanFilename(User).Contains(TEXT("JXThunder")) &&
            FPaths::IsSamePath(Output, User / TEXT("Saved")) &&
            !FPaths::IsSamePath(Output, FPaths::ProjectDir() / TEXT("Saved"));
    }

    void Finish(const TCHAR* Error = nullptr)
    {
        bDone = true;
        UE_LOG(LogTemp, Display, TEXT("JX_THUNDER_PREVIEW %s frame=%d images=%d %s"),
            Error ? TEXT("FAIL") : TEXT("PASS"), Frame, Captures, Error ? Error : *Output);
        FPlatformMisc::RequestExitWithStatus(false, Error ? 1 : 0);
    }

    static bool CheckTracking(const FVector& Eye)
    {
        FJXGloveTracking Tracking;
        using FHand = FJXGloveTracking::FHandSample;
        const FHand Left{Eye + FVector(26,-14,-18), FVector::UpVector};
        const FHand Right{Eye + FVector(26,14,-18), FVector::UpVector};
        Tracking.UpdateSamples(Eye, FRotator::ZeroRotator, .05f, Left, {});
        if (Tracking.bRaised) return false;
        Tracking.UpdateSamples(Eye, FRotator::ZeroRotator, .05f, {Left.Wrist, FVector::ForwardVector}, Right);
        if (Tracking.bRaised) return false;
        Tracking.UpdateSamples(Eye, FRotator::ZeroRotator, .05f, Left, Right);
        if (!Tracking.bRaised) return false;
        if (!Tracking.FistCenter[0].Equals(Left.Wrist + Left.Axis * 6., .01)) return false;
        FJXGloveTracking Scaled;
        const FVector Offset(1., -2., 12.);
        Scaled.UpdateSamples(Eye, FRotator::ZeroRotator, .05f, {Left.Wrist, Left.Axis, Offset}, Right, 200.);
        if (!Scaled.FistCenter[0].Equals(Left.Wrist + Offset, .01) ||
            !Scaled.FistCenter[1].Equals(Right.Wrist + Right.Axis * 12., .01)) return false;
        Tracking.UpdateSamples(Eye, FRotator(75,180,0), .1f, Left, Right);
        if (!Tracking.bRaised) return false;
        Tracking.UpdateSamples(Eye, FRotator(-75,90,0), .05f, {}, Right);
        if (!Tracking.bRaised) return false;
        Tracking.UpdateSamples(Eye, FRotator::ZeroRotator, .08f, {}, Right);
        return !Tracking.bRaised;
    }

    const TCHAR* Prepare(AJXWallConcert& C, APlayerController& PC)
    {
        // Offline recording only. Don't record blank frames while compiling a new shader platform.
        FAssetCompilingManager::Get().FinishAllCompilation();
        if (!C.CityHandPhase.IsValid() || !C.AstralOculus.IsValid() || !C.Muzzle || !C.CityMageBody.IsValid() ||
            !C.PlayerHands[0] || !C.PlayerHands[1]) return TEXT("missing City or glove assets");
        if (C.CityCosmeticForStage() != AJXWallConcert::ECityCosmetic::Thunder)
            return TEXT("isolated profile must have Thunder unlocked and equipped");
        if (!CheckTracking(PC.PlayerCameraManager->GetCameraLocation())) return TEXT("tracking pose / loss hysteresis");
        C.StopAudio();
        C.bCityRewardsLoaded = false;
        C.bCityMageEntranceFXPlayed = true; // Keep the mage's entrance smoke off the comparison target.
        C.SetActorTickEnabled(false); // Drive the real presentation without live PCM, AI or input.
        PC.GetPawn()->SetActorTickEnabled(false);
        if (AHUD* HUD = PC.GetHUD()) HUD->bShowHUD = false;
        FApp::SetFixedDeltaTime(Step);
        FApp::SetUseFixedTimeStep(true);
        C.AstralEyeBeats = {{double(C.CityHandPhase->FirstHandBeat), true}};
        if (!bWalls)
        {
            if (!C.OpenAstralFirstBreach(0, C.Room->GetWallImpact(0)) || !C.AstralOculus->FirstPlayableCue())
                return TEXT("opening and double-punch hand");
            C.UpdateCityHandTransition(C.CityHandPhase->FirstHandBeat);
        }
        if (!IFileManager::Get().MakeDirectory(*(Output / TEXT("Frames")), true)) return TEXT("frame directory");
        bReady = true;
        return nullptr;
    }

    FRotator View(const FRotator& Front, const FVector& Eye) const
    {
        const auto Ramp = [this](int32 A, int32 B) { return FMath::SmoothStep(double(A), double(B), double(Frame)); };
        const double Pitch = (Target - Eye).Rotation().Pitch * Ramp(52,64) * (1. - Ramp(153,165)) +
            86. * (Ramp(239,253) - 2. * Ramp(256,276) + Ramp(279,292));
        return FRotator(Pitch, Front.Yaw + 360. * FMath::Clamp((Frame - 173) / 64., 0., 1.), 0.);
    }

    static bool CheckFist(UNiagaraComponent& FX)
    {
        // This test runs on the game thread at end of frame. Synchronize before reading particle counts.
        const auto Controller = FX.GetSystemInstanceController();
        if (!Controller || !Controller->IsValid()) return false;
        auto* System = Controller->GetSystemInstance_Unsafe();
        System->WaitForConcurrentTickAndFinalize();
        const auto Emitters = System->GetEmitters();
        if (Emitters.Num() != 3) return false;
        // The wrist follows a separate tracked transform outside Niagara.
        for (int32 I = 0; I < 3; ++I)
            if (Emitters[I]->GetNumParticles() != 1) return false;
        return true;
    }

    const TCHAR* AdvanceWalls(AJXWallConcert& C, APlayerController& PC)
    {
        // Open the room with an actual shot, then hit a side wall, the ceiling and the floor.
        static constexpr int32 Fire[] = {12, 65, 105, 165};
        static constexpr int32 Side[] = {0, 1, 4, 5};
        C.Playhead = 5. + (Frame + 45) * Step;
        const auto Pan = [this](double A, double B) { return FMath::SmoothStep(A, B, double(Frame)); };
        const FRotator Look(63. * Pan(84,101) - 122. * Pan(125,160),
            C.RoomFrame.Rotator().Yaw + 116. * Pan(33,61), 0.);
        PC.SetControlRotation(Look);
        PC.PlayerCameraManager->UpdateCamera(0.f);
        if (Hits < UE_ARRAY_COUNT(Fire) && Frame == Fire[Hits])
        {
            if (!C.FireShotAt(C.Playhead, Look.Vector(), C.Playhead, Hits % 2) || !C.bShotActive)
                return TEXT("wall shot rejected");
            const auto& Shot = C.OutgoingShots[0];
            int32 Face;
            float Fraction;
            if (!Shot.bThunderFlight || Shot.FlightVisual.IsValid() ||
                !C.Room->SweepStructure(Shot.From, Shot.To, C.BallRadiusCm, Face, Target, Fraction) || Face != Side[Hits])
                return TEXT("wall shot did not target the expected surface");
            ExpectedRay = (FMath::Lerp(Shot.From, Shot.To, double(Fraction)) - Target).GetSafeNormal();
        }
        const bool bInFlight = C.bShotActive;
        C.TickOutgoing(C.Playhead);
        C.UpdatePlayerPresentation(PC, float(Step));
        if (!C.UsingThunder()) return TEXT("missing thunder renderer");
        C.ThunderGlove->Render(float(Step));
        if (C.Score || C.Attacks || C.ImpactFlash->IsVisible() || C.ContactFlash->IsVisible())
            return TEXT("structure hit scored or triggered a prototype flash");
        if (!bInFlight || C.bShotActive) return nullptr;
        int32 Base = 0, Overlay = 0, Arcs = 0;
        const FVector Point = Target + ExpectedRay * 2.;
        for (auto* FX : TInlineComponentArray<UNiagaraComponent*>(&C))
        {
            if (!FX->IsVisible() || !FX->IsActive() || !FX->GetAsset()) continue;
            const FString Name = FX->GetAsset()->GetName();
            if (!Name.StartsWith(TEXT("NS_ArcContact"))) continue;
            if (Name == TEXT("NS_ArcContact_0184")) ++Base;
            else if (Name == TEXT("NS_ArcContact")) ++Overlay;
            else return TEXT("unexpected structure contact layer");
            if (!FX->GetComponentLocation().Equals(Point, .1) || !FX->GetUpVector().Equals(ExpectedRay, .01) ||
                FX->GetCollisionEnabled() != ECollisionEnabled::NoCollision)
                return TEXT("wall contact misplaced or collidable");
        }
        for (auto* Mesh : TInlineComponentArray<UProceduralMeshComponent*>(&C))
            if (Mesh->IsVisible() && Mesh->GetMaterial(0) &&
                Mesh->GetMaterial(0)->GetMaterial()->GetFName() == TEXT("M_Arc_Discharge") &&
                Mesh->GetComponentLocation().Equals(Point, .1) && Mesh->GetComponentScale().Equals(FVector(.184), .001))
                ++Arcs;
        UE_LOG(LogTemp, Display, TEXT("JX_THUNDER_PREVIEW surface=%d frame=%d arcs=%d base=%d overlay=%d"),
            Side[Hits], Frame, Arcs, Base, Overlay);
        if (Base != 1 || Overlay != 1 || Arcs != 1) return TEXT("missing or duplicate structure hit");
        ++Hits;
        return nullptr;
    }

    const TCHAR* Advance(AJXWallConcert& C, APlayerController& PC)
    {
        if (bWalls) return AdvanceWalls(C, PC);
        auto* Phase = C.CityHandPhase.Get();
        if (!Phase || !C.AstralOculus.IsValid()) return TEXT("City unloaded");
        if (Frame < 50)
        {
            // Compress only the approach. From the first punch onward use the actual double window.
            C.Playhead = double(Phase->FirstHandBeat) + (Frame - 28) * Step * (Frame < 28 ? 3. : 1.);
            if (Frame >= 0) C.AdvanceAstralEyes();
        }
        else if (Frame <= 64)
        {
            if (Frame == 50) C.AstralOculus->Reset();
            C.Playhead = FMath::Lerp(Phase->GetMageEntranceFlightStartTime(), Phase->GetMageEntranceArriveTime(),
                (Frame - 50) / 14.);
            C.UpdateCityHandTransition(C.Playhead);
            // Aim at the animated torso, not the enemy's projectile spawn point.
            Target = C.CityMageBody->GetSocketLocation(TEXT("Chest"));
            Target += (PC.PlayerCameraManager->GetCameraLocation() - Target).GetSafeNormal() * 110.;
        }
        else C.Playhead += Step;

        const FRotator Look = View(C.RoomFrame.Rotator(), PC.PlayerCameraManager->GetCameraLocation());
        PC.SetControlRotation(Look);
        PC.PlayerCameraManager->UpdateCamera(0.f);
        FVector Eye;
        FRotator Actual;
        PC.GetPlayerViewPoint(Eye, Actual);
        if (Frame >= 0 && !Look.Equals(Actual, .1)) return TEXT("camera did not follow control rotation");
        if (Frame == 28 || Frame == 38)
        {
            FJXAstralOculusPrompt Hand;
            if (!C.AstralOculus->GetPrompt(C.Playhead, Hand) || !Hand.bDouble || !Hand.bCanStrike ||
                !C.FireShotAt(C.Playhead, Hand.Location - Eye, C.Playhead, Frame == 28 ? 0 : 1) || C.bShotActive)
                return TEXT("double-punch contact");
        }
        if (Frame == 66 || Frame == 96 || Frame == 126)
        {
            // Use combat flight speed. Stop at the target without running the score/ward branches.
            TGuardValue<bool> Combat(C.bAstralBossReady, true);
            if (!C.FireShotAt(C.Playhead, Target - Eye, C.Playhead, Hits % 2) || !C.bShotActive)
                return TEXT("launch rejected");
            auto& Shot = C.OutgoingShots[0];
            if (!Shot.bThunderFlight || Shot.FlightVisual.IsValid())
                return TEXT("thunder flight missing or default wave overlapping");
            if (C.PlayerPunchAge[Shot.Hand] > .01f || C.PlayerPunchAge[1 - Shot.Hand] < .25f)
                return TEXT("independent punch recovery");
            Shot.Duration *= FVector::Distance(Shot.From, Target) / FVector::Distance(Shot.From, Shot.To);
            Shot.To = Target;
        }
        if (C.bShotActive)
        {
            C.TickOutgoing(C.Playhead);
            const auto& Shot = C.OutgoingShots[0];
            if (!Shot.bActive)
            {
                if (!Shot.Position.Equals(Target, 1.)) return TEXT("wall interrupted preview");
                C.PlayCityMageHit(C.Playhead, Target, Target - Shot.From, false);
                // Side-by-side comparison at exactly the same distance in the same City scene.
                TGuardValue<int32> Song(C.Song, Hits);
                TGuardValue<TWeakObjectPtr<AJXCityHandPhase>> Stage(C.CityHandPhase, Hits == 0 ? Phase : nullptr);
                if (!C.UsingThunder() || !C.PlayPlayerBossImpact(Target, Target - Shot.From)) return TEXT("boss impact");
                UE_LOG(LogTemp, Display, TEXT("JX_THUNDER_PREVIEW impact stage=%d frame=%d"), Hits + 1, Frame);
                ++Hits;
            }
        }
        if (Frame == 155 || Frame == 294) C.SetGuardPose(Frame == 155);
        C.UpdatePlayerPresentation(PC, float(Step));
        if (C.ThunderGlove) C.ThunderGlove->Render(float(Step));
        if (Frame >= 0)
        {
            int32 Fists = 0, Projectiles = 0, Sleeves = 0;
            const int32 Expected = Frame == 28 ? 104 : Frame == 38 ? 184 :
                Frame == 73 ? 1520 : (Frame == 103 || Frame == 133) ? 760 : 0;
            UNiagaraComponent* Sparks = nullptr;
            TArray<FTransform,TInlineAllocator<2>> ContactOverlays;
            bool bCharged[2] = {};
            for (UNiagaraComponent* FX : TInlineComponentArray<UNiagaraComponent*>(&C))
            {
                if (!FX->IsVisible() || !FX->IsActive() || !FX->GetAsset()) continue;
                const FName Name = FX->GetAsset()->GetFName();
                if (Name == TEXT("NS_YS1_Wrist") || Name == TEXT("NS_ThunderCharge_B2_1"))
                    return TEXT("old hand effect still visible");
                if (Name == TEXT("NS_YS1_Fist"))
                {
                    ++Fists;
                    const int32 Side = FX->GetFName() == TEXT("ThunderFistLeft") ? 0 : 1;
                    bCharged[Side] = true;
                    if ((Frame == 28 && Side == 0) || (Frame == 38 && Side == 1))
                        return TEXT("firing hand did not extinguish");
                    const FVector Local = C.PlayerHands[Side]->GetComponentTransform().InverseTransformPosition(FX->GetComponentLocation());
                    if (!Local.Equals(FVector(0.,6.615,-1.5),.05)) return TEXT("charge moved off fist");
                    if (!CheckFist(*FX)) return TEXT("missing or overlapping B2_1 volume layers");
                    const float Age = FX->GetDesiredAge();
                    if (Age < 1.31f || Age > 5.17f) return TEXT("charge left the visible range");
                    if (Frame >= 165 && !FMath::IsNearlyEqual(FX->GetSystemInstanceController()->GetAge(), LastCharge[Side], .02f))
                        return TEXT("charge playback fell behind the requested frame");
                    if (Frame >= 165 && Age < LastCharge[Side])
                    {
                        if (Age < 3.85f) return TEXT("returned to initial flash while idle");
                        ++ChargeLoops[Side];
                    }
                    LastCharge[Side] = Age;
                }
                if (Name == TEXT("NS_ThunderImpact_B2_2"))
                    return TEXT("old thunder projectile still active");
                if (Expected && Name == FName(*FString::Printf(TEXT("NS_ArcContact_%04d"),Expected)))
                    Sparks = FX;
                if (Name.ToString().StartsWith(TEXT("NS_ArcContact_Burst_")))
                    return TEXT("removed radial explosion still active");
                if (Name == TEXT("NS_ArcContact") || Name == TEXT("NS_ArcContact_6000"))
                {
                    if (Frame < 28 || C.bShotActive || Frame >= 159)
                        return TEXT("contact overlay appeared outside a monster hit");
                    const TCHAR* OverlayPath = Frame < 66
                        ? TEXT("/Game/VFX/NatureTheory/ElectricArc/T3_1/Niagara/NS_ArcContact.NS_ArcContact")
                        : TEXT("/Game/VFX/YS1/T31/NS_ArcContact_6000.NS_ArcContact_6000");
                    if (FX->GetAsset()->GetPathName()!=OverlayPath)
                        return TEXT("incorrect small enemy or boss contact overlay");
                    if (FX->GetCollisionEnabled()!=ECollisionEnabled::NoCollision)
                        return TEXT("contact overlay has collision");
                    ContactOverlays.Add(FX->GetComponentTransform());
                }
            }
            if (Expected && (!Sparks || !Sparks->GetComponentScale().Equals(FVector::OneVector,.001)))
                return TEXT("T3_1 contact particles missing or scaled twice");
            // The first contact may still be fading while the second hand connects.
            if (Expected && !ContactOverlays.ContainsByPredicate([Sparks](const FTransform& Pose)
                { return Pose.Equals(Sparks->GetComponentTransform(),.001); }))
                return TEXT("NS_ArcContact overlay missing or out of sync with base contact");
            bool bImpact = false, bBridge = false;
            for (auto* Mesh : TInlineComponentArray<UProceduralMeshComponent*>(&C))
            {
                if (!Mesh->IsVisible() || !Mesh->GetMaterial(0)) continue;
                const FName MaterialName = Mesh->GetMaterial(0)->GetMaterial()->GetFName();
                if (Frame >= 155 && Frame <= 166 && MaterialName == TEXT("M_B1_BodyGuardFilm"))
                    return TEXT("guard raise emitted a ripple before contact");
                if (MaterialName != TEXT("M_Arc_Discharge")) continue;
                const auto* Part = Mesh->GetProcMeshSection(0);
                if (!Part || Part->ProcVertexBuffer.IsEmpty() || Mesh->GetCollisionEnabled()!=ECollisionEnabled::NoCollision)
                    return TEXT("invalid T3_1 geometry or collision");
                if (Frame >= 159) return TEXT("T3_1 failed to fade out");
                if (C.bShotActive && Mesh->GetComponentLocation().Equals(C.OutgoingShots[0].Position,.1))
                {
                    const auto& Shot = C.OutgoingShots[0];
                    const FVector Palm = C.PlayerHands[Shot.Hand]->GetComponentTransform().TransformPosition(FVector(0.,6.615,-1.5));
                    const FProcMeshVertex* Root = Part->ProcVertexBuffer.FindByPredicate([](const FProcMeshVertex& V)
                    {
                        return V.UV0.X == .5 && V.UV0.Y == 0.;
                    });
                    if (!Root || FVector::Distance(Mesh->GetComponentTransform().TransformPosition(Root->Position),Palm)>8.5)
                        return TEXT("T3_1 discharge detached from punching hand");
                    ++Projectiles;
                }
                if (Sparks && Mesh->GetComponentLocation().Equals(Sparks->GetComponentLocation(),.1))
                {
                    bImpact |= Mesh->GetComponentScale().Equals(FVector(Expected*.001),.001);
                    bBridge |= Mesh->GetComponentScale().Equals(FVector::OneVector,.001);
                }
            }
            if (Expected && (!bImpact || (Expected < 200 && !bBridge)))
                return TEXT("T3_1 lost contact scale or short arc to close enemy");
            if ((Frame == 28 || Frame == 38) && Fists != 1) return TEXT("independent discharge");
            if ((Frame == 0 || Frame == 61 || Frame >= 165) && Fists != 2) return TEXT("missing fist charge");
            for (UStaticMeshComponent* Mesh : TInlineComponentArray<UStaticMeshComponent*>(&C))
            {
                if (Mesh->IsVisible() && Mesh->GetStaticMesh() && Mesh->GetStaticMesh()->GetFName() == TEXT("SM_B21_ArcShell"))
                    return TEXT("fine arc overlay still visible");
                if (!Mesh->IsVisible() || !Mesh->GetStaticMesh() || Mesh->GetStaticMesh()->GetFName() != TEXT("SM_YS1_Gauntlet"))
                    continue;
                ++Sleeves;
                const int32 Side = Mesh->GetFName() == TEXT("ThunderWrapLeft") ? 0 : 1;
                if (!bCharged[Side] || !Mesh->GetComponentLocation().Equals(C.PlayerHands[Side]->GetComponentLocation(), .05) ||
                    !Mesh->GetForwardVector().Equals(C.PlayerForearmAxis[Side], .01) ||
                    Mesh->GetCollisionEnabled() != ECollisionEnabled::NoCollision)
                    return TEXT("wrist wrap lost its pose or discharge timing");
            }
            if (Sleeves != Fists) return TEXT("wrist and fist visibility mismatch");
            if (Frame == Count - 1 && (ChargeLoops[0] < 2 || ChargeLoops[1] < 2)) return TEXT("charge did not sustain");
            if (Projectiles != int32(C.bShotActive)) return TEXT("T3_1 no longer follows the flight");
        }
        if (Frame < 155) C.TickCityMagePresentation();
        if (Frame == 0 && (!C.UsingThunder() || !C.PlayerHands[0]->IsVisible() || !C.PlayerHands[1]->IsVisible()))
            return TEXT("thunder renderer or fists missing");
        if (Frame == 165)
            for (UStaticMeshComponent* Mesh : TInlineComponentArray<UStaticMeshComponent*>(&C))
                if (Mesh->GetFName() == TEXT("ThunderDome")) Dome = Mesh;
        if (Frame >= 165 && Frame < 294)
        {
            for (int32 Side = 0; Side < 2; ++Side)
                if (C.PlayerForearmAxis[Side].Z < .98)
                    return TEXT("forearms no longer vertical during camera turn");
            if (C.PlayerBraceAlpha < .99f || !Dome.IsValid() || !Dome->IsVisible() || !Dome->GetStaticMesh() ||
                !Dome->GetComponentLocation().Equals(Eye - FVector::UpVector * 55., 1.) ||
                Dome->GetComponentScale().GetAbsMin() * 50. < 164. ||
                Dome->GetCollisionEnabled() != ECollisionEnabled::NoCollision)
                return TEXT("guard sphere lost placement, coverage or visual-only state");
            if (!ExpectedRay.IsZero())
            {
                bool bAligned = false;
                for (UProceduralMeshComponent* Mesh : TInlineComponentArray<UProceduralMeshComponent*>(&C))
                {
                    if (!Mesh->IsVisible() || Mesh->GetNumSections() != 2 || !Mesh->IsMeshSectionVisible(1) ||
                        !Mesh->GetMaterial(0) || !Mesh->GetMaterial(1) ||
                        Mesh->GetMaterial(0)->GetMaterial()->GetFName() != TEXT("M_B1_BodyGuardFilm") ||
                        Mesh->GetMaterial(1)->GetMaterial()->GetFName() != TEXT("M_B1_BodyGuardDischarge")) continue;
                    const FVector Point = Mesh->GetComponentLocation();
                    if ((Point-Eye).GetSafeNormal().Equals(ExpectedRay,.01) &&
                        FMath::IsNearlyEqual(FVector::Distance(Point,Dome->GetComponentLocation()),165.,.1) &&
                        Mesh->GetCollisionEnabled() == ECollisionEnabled::NoCollision) bAligned = true;
                }
                if (!bAligned) return TEXT("Astral shield missing or off target");
                ExpectedRay = FVector::ZeroVector;
            }
            if (Frame == 166 || Frame == 205 || Frame == 254 || Frame == 277)
            {
                ExpectedRay = Actual.Vector();
                if (!C.PlayPlayerGuardContact(Eye + ExpectedRay * 125.)) return TEXT("shield contact");
            }
        }
        if (Frame == Count - 1 && (Hits != 3 || C.PlayerBraceAlpha > .01f || C.bGuardPoseRaised))
            return TEXT("missing impacts or guard release");
        return nullptr;
    }

    void Tick()
    {
        if (bDone || !GEngine) return;
        if (FPlatformTime::Seconds() - Started > 480.) return Finish(TEXT("timeout"));
        if (FScreenshotRequest::IsScreenshotRequested()) return;
        if (!Pending.IsEmpty())
        {
            if (IFileManager::Get().FileSize(*Pending) <= 0) return Finish(TEXT("missing PNG"));
            Pending.Reset();
            ++Captures;
        }
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
        {
            UWorld* World = Context.World();
            if (!World || World->WorldType != EWorldType::Game || !World->HasBegunPlay()) continue;
            AJXWallMode* Mode = World->GetAuthGameMode<AJXWallMode>();
            APlayerController* PC = World->GetFirstPlayerController();
            if (!Mode || !Mode->Concert || !PC || !PC->PlayerCameraManager || !PC->GetPawn()) continue;
            int32 Width, Height;
            PC->GetViewportSize(Width, Height);
            if (Width <= 0 || Height <= 0) continue;
            AJXWallConcert& C = *Mode->Concert;
            if (Frame == Count)
            {
                if (bWalls) return Finish(Hits == 4 && C.bAstralPlayerOpened ? nullptr : TEXT("incomplete room hits"));
                if (!Dome.IsValid() || Dome->IsVisible()) return Finish(TEXT("dome stayed up after release"));
                TGuardValue<AJXWallConcert::ECityCosmetic> Glove(C.CityRewards.Equipped, AJXWallConcert::ECityCosmetic::Default);
                C.UpdatePlayerPresentation(*PC, float(Step));
                if (C.UsingThunder() || C.ThunderGlove->bActive ||
                    !C.PlayerAirWrap || C.PlayerHands[0]->GetOverlayMaterial()!=C.PlayerAirWrap.Get() ||
                    !C.PlayerGlints[0] || !C.PlayerGlints[0]->IsVisible() || !C.PlayerHands[1]->IsVisible() ||
                    C.PlayerHands[0]->GetMaterial(0)->GetFName()!=TEXT("M_JXSkin"))
                    return Finish(TEXT("default glove restoration"));
                return Finish();
            }
            if (!bLoading)
            {
                if (!C.SelectTrack(0)) return Finish(*C.Message);
                C.Start();
                bLoading = true;
                return;
            }
            if (C.State == EState::Loading) return;
            if (C.State != EState::Playing) return Finish(*C.Message);
            if (!bReady)
                if (const TCHAR* Error = Prepare(C, *PC)) return Finish(Error);
            if (const TCHAR* Error = Advance(C, *PC)) return Finish(Error);
            static constexpr int32 Keys[] = {0,25,29,33,39,44,65,67,69,74,79,85,97,99,104,110,127,134,140,
                156,165,168,189,205,208,221,237,253,256,276,279,293,297,308};
            if (Frame >= 0 && (bMovie || MakeArrayView(Keys).Contains(Frame)))
            {
                Pending = Output / TEXT("Frames") / FString::Printf(TEXT("Thunder_%04d.png"), Frame);
                FScreenshotRequest::RequestScreenshot(Pending, false, false);
            }
            ++Frame;
            return;
        }
    }
};

namespace
{
const FDelegateHandle RegisterThunderPreview = FCoreDelegates::OnFEngineLoopInitComplete.AddLambda([]
{
    const TCHAR* Cmd = FCommandLine::Get();
    if (!FParse::Param(Cmd, TEXT("JXThunderPreview")) || !FParse::Param(Cmd, TEXT("game")) ||
        !FParse::Param(Cmd, TEXT("RenderOffscreen"))) return;
    static FJXThunderPreview Preview;
    if (!Preview.IsIsolated()) return Preview.Finish(TEXT("requires an absolute -UserDir ending in a JXThunder profile"));
    FCoreDelegates::OnEndFrame.AddLambda([] { Preview.Tick(); });
});
}
#endif
