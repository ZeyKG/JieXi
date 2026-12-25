// Isolated opt-in integration test for the persistent streamed-world lab.
// Start L_JX_SeamlessLab with -JXSeamlessFlowSmoke. It moves the actual
// desktop pawn across each portal plane; it does not fake switch completion.
#include "JXSeamlessWorld.h"
#include "JXDesktopCharacter.h"
#include "JXHealthComponent.h"
#include "JXPortal.h"
#include "Components/BoxComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "TimerManager.h"
#include "UnrealClient.h"
#if WITH_EDITOR
#include "Editor.h"
#include "Containers/Ticker.h"
#endif

namespace JXSeamlessFlowSmoke
{
    enum class EPhase { WaitInitial, CheckArrival, WaitClear, WaitEntry, WaitTransition };
#if PLATFORM_ANDROID
    bool CheckPanoramaPixels(UWorld& World, AJXPortal& Portal)
    {
        constexpr int32 Size = 256;
        constexpr int32 Inner = 44;
        if (!Portal.DoorVisual) return false;
        ASceneCapture2D* Camera = World.SpawnActor<ASceneCapture2D>();
        if (!Camera) return false;
        USceneCaptureComponent2D* Capture = Camera->GetCaptureComponent2D();
        UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(Camera);
        Target->ClearColor = FLinearColor::Black;
        Target->InitCustomFormat(Size, Size, PF_B8G8R8A8, false);
        Target->UpdateResourceImmediate(true);
        Capture->TextureTarget = Target;
        Capture->FOVAngle = 45.f;
        Capture->bCaptureEveryFrame = false;
        Capture->bCaptureOnMovement = false;
        Capture->CaptureSource = SCS_FinalColorLDR;
        Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
        Capture->ShowOnlyComponent(Portal.DoorVisual);

        const FVector Center = Portal.DoorVisual->Bounds.Origin;
        const FVector Facing = Portal.GetActorForwardVector().GetSafeNormal2D();
        const FVector Side = FVector::CrossProduct(FVector::UpVector, Facing);
        const FString Name = Portal.DestinationMap.GetAssetName();
        TArray<FColor> Pixels[2];
        TSet<uint32> Colors[2];
        bool bCaptured = true;
        for (int32 View = 0; View < 2; ++View)
        {
            const FVector Eye = Center + Facing * 240. + Side * (View == 0 ? 0. : 62.);
            Camera->SetActorLocationAndRotation(Eye, (Center - Eye).Rotation());
            Capture->CaptureScene();
            if (!Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels[View]) || Pixels[View].Num() != Size * Size)
            {
                bCaptured = false;
                break;
            }
            for (int32 Y = Inner; Y < Size - Inner; ++Y)
                for (int32 X = Inner; X < Size - Inner; ++X)
                {
                    const FColor Pixel = Pixels[View][Y * Size + X];
                    Colors[View].Add(((Pixel.R >> 3) << 10) | ((Pixel.G >> 3) << 5) | (Pixel.B >> 3));
                }
            const FString Path = FPaths::Combine(FPaths::ProjectLogDir(), FString::Printf(TEXT("JXPanorama-%s-%d.png"), *Name, View));
            TUniquePtr<FArchive> Image(IFileManager::Get().CreateFileWriter(*Path));
            if (Image) FImageUtils::ExportRenderTarget2DAsPNG(Target, *Image);
        }
        Camera->Destroy();
        int32 Changed = 0;
        if (bCaptured)
        {
            for (int32 Y = Inner; Y < Size - Inner; ++Y)
                for (int32 X = Inner; X < Size - Inner; ++X)
                {
                    const int32 Index = Y * Size + X;
                    const FColor A = Pixels[0][Index];
                    const FColor B = Pixels[1][Index];
                    if (FMath::Abs(A.R - B.R) + FMath::Abs(A.G - B.G) + FMath::Abs(A.B - B.B) >= 16) ++Changed;
                }
        }
        UE_LOG(LogTemp, Display, TEXT("JX_PANORAMA_PIXELS %s colors=%d/%d changed=%d"), *Name, Colors[0].Num(), Colors[1].Num(), Changed);
        return bCaptured && Colors[0].Num() >= 8 && Colors[1].Num() >= 8 && Changed >= 350;
    }
#endif
    struct FState
    {
        TWeakObjectPtr<UWorld> World;
        TWeakObjectPtr<AJXSeamlessWorld> Manager;
        TWeakObjectPtr<AJXDesktopCharacter> Player;
        TWeakObjectPtr<APlayerController> Controller;
        TWeakObjectPtr<AJXPortal> Door;
        FTimerHandle Timer;
        EPhase Phase = EPhase::WaitInitial;
        int32 Stage = 0;
        bool bPassed = true;
        bool bStationary = false;
        bool bTestedXRRecovery = false;
        double Started = 0.0, PhaseStarted = 0.0, NotBefore = 0.0;
        FVector Foot = FVector::ZeroVector, Direction = FVector::ForwardVector;
        FVector ExpectedPosition = FVector::ZeroVector;
        const TCHAR* Names[9] = {TEXT("Reality"),TEXT("City"),TEXT("Reality"),TEXT("City"),TEXT("Reality"),TEXT("Grove"),TEXT("Reality"),TEXT("Astral"),TEXT("Reality")};

        void Check(bool Value, const TCHAR* Description)
        {
            bPassed &= Value;
            UE_LOG(LogTemp, Display, TEXT("JX_SEAMLESSFLOW %s stage=%d %s"), Value ? TEXT("PASS") : TEXT("FAIL"), Stage, Description);
        }

        void Finish()
        {
            UWorld* W = World.Get();
            if (W) W->GetTimerManager().ClearTimer(Timer);
            UE_LOG(LogTemp, Display, TEXT("JX_SEAMLESSFLOW RESULT %s"), bPassed ? TEXT("PASS") : TEXT("FAIL"));
#if WITH_EDITOR
            if (W && W->WorldType == EWorldType::PIE && GEditor)
            {
                GEditor->RequestEndPlayMap();
                const bool bResult = bPassed;
                FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([bResult](float)
                {
                    FPlatformMisc::RequestExitWithStatus(false, bResult ? 0 : 1);
                    return false;
                }), 2.f);
                return;
            }
#endif
            FPlatformMisc::RequestExitWithStatus(false, bPassed ? 0 : 1);
        }

        void Fail(const TCHAR* Reason) { Check(false, Reason); Finish(); }

        FString ActivePackage() const
        {
            return Manager.IsValid() ? UWorld::RemovePIEPrefix(Manager->GetActiveMap().ToSoftObjectPath().GetLongPackageName()) : FString();
        }

        bool IsExpectedMap() const { return ActivePackage().EndsWith(FString(TEXT("L_JX_Outdoor")) + Names[Stage]); }

        void SetPhase(EPhase NewPhase, double Delay = 0.0)
        {
            Phase = NewPhase;
            PhaseStarted = FPlatformTime::Seconds();
            NotBefore = PhaseStarted + Delay;
        }

        void Tick()
        {
            UWorld* W = World.Get();
            if (!W) { Fail(TEXT("persistent world was destroyed")); return; }
            const double Now = FPlatformTime::Seconds();
            if (Now - Started > 150.0 || (Phase != EPhase::WaitInitial && Now - PhaseStarted > 15.0))
            { Fail(TEXT("watchdog: flow or transition timed out")); return; }
            if (Now < NotBefore) return;

            if (Phase == EPhase::WaitInitial)
            {
                if (TActorIterator<AJXSeamlessWorld> It{W}; It) Manager = *It;
                if (!Manager.IsValid()) return;
                if (Manager->State == EJXSeamlessWorldState::Failed) { Fail(TEXT("manager prewarm failed")); return; }
                AJXDesktopCharacter* P = Cast<AJXDesktopCharacter>(UGameplayStatics::GetPlayerPawn(W, 0));
                APlayerController* PC = P ? Cast<APlayerController>(P->GetController()) : nullptr;
                if (!Manager->IsReady() || !P || !PC) return;
                Player = P; Controller = PC;
#if PLATFORM_ANDROID
                if (FParse::Param(FCommandLine::Get(), TEXT("JXPortalPanoramaPixels")))
                {
                    int32 Tested = 0;
                    for (TActorIterator<AJXPortal> It(W); It; ++It)
                    {
                        if (!It->GetLevel()->bIsVisible) continue;
                        ++Tested;
                        Check(CheckPanoramaPixels(*W, **It), TEXT("portal pixels contain detail and change with viewpoint"));
                    }
                    Check(Tested == 3, TEXT("all three portal materials captured"));
                    Finish();
                    return;
                }
#endif
                PC->SetIgnoreLookInput(true); PC->SetIgnoreMoveInput(true);
                if (bStationary) P->GetCharacterMovement()->DisableMovement();
                Check(P->GetLevel() == W->PersistentLevel, TEXT("pawn belongs to persistent root level"));
                SetPhase(EPhase::CheckArrival, .3);
                return;
            }

            AJXDesktopCharacter* P = Player.Get();
            APlayerController* PC = Controller.Get();
            AJXSeamlessWorld* M = Manager.Get();
            if (!P || !PC || !M || P->GetController() != PC || PC->GetPawn() != P)
            { Fail(TEXT("original persistent pawn or controller was replaced")); return; }
            if (M->State == EJXSeamlessWorldState::Failed) { Fail(TEXT("manager entered failed state")); return; }

            if (Phase == EPhase::WaitTransition)
            {
                if (!M->IsReady() || !IsExpectedMap()) return;
                UE_LOG(LogTemp, Display, TEXT("JX_SEAMLESSFLOW position expected=%s actual=%s delta=%.2f"), *ExpectedPosition.ToString(), *P->GetActorLocation().ToString(), FVector::Dist(P->GetActorLocation(), ExpectedPosition));
                const FVector Difference = P->GetActorLocation() - ExpectedPosition;
                if (bStationary) Check(Difference.IsNearlyZero(.01f), TEXT("stationary player position retained"));
                else Check(FVector2D(Difference.X, Difference.Y).Size() < 1.f && FMath::Abs(Difference.Z) < 7.f,
                    TEXT("horizontal position retained; vertical settling less than 7 cm"));
                Check(FMath::Abs(FRotator::NormalizeAxis(PC->GetControlRotation().Yaw - 37.f)) < 1.f, TEXT("view yaw retained after switch"));
                if (bTestedXRRecovery && (Stage == 2 || Stage == 3))
                    Check(!P->IsCombatPaused() && !P->Shield->bInvulnerable &&
                        FMath::IsNearlyEqual(P->Shield->CurrentHealth, P->Shield->MaxHealth),
                        Stage == 2 ? TEXT("successful XR return clears pending retry and restores shield") :
                        TEXT("next XR theme starts with combat active"));
                if (!bStationary && Stage != 6)
                    Check(P->bSuppressPortalUntilClear, TEXT("arrival suppression remains set in doorway"));
                SetPhase(EPhase::CheckArrival, .3);
                return;
            }

            if (Phase == EPhase::CheckArrival)
            {
                if (!M->IsReady() || !IsExpectedMap()) { Fail(TEXT("unexpected active level")); return; }
                if (bStationary && P->UsesTrackedXR() && Stage == 1)
                {
                    if (!bTestedXRRecovery)
                    {
                        bTestedXRRecovery = true;
                        P->RecoverySeconds = .15f;
                        P->Shield->ProtectFor(0.f);
                        UGameplayStatics::ApplyDamage(P, P->Shield->MaxHealth, nullptr, nullptr, nullptr);
                        Check(P->RecoveryState == EJXRecoveryState::Recovering, TEXT("shield depletion enters XR recovery"));
                        SetPhase(EPhase::CheckArrival, .4);
                        return;
                    }
                    if (P->RecoveryState == EJXRecoveryState::Recovering) return;
                    Check(P->RecoveryState == EJXRecoveryState::AwaitingRetry,
                        TEXT("return to reality while XR encounter is awaiting explicit retry"));
                }
                Check(P == Player.Get() && PC == Controller.Get(), TEXT("same pawn and controller still active"));
                TArray<AJXPortal*> Portals;
                for (TActorIterator<AJXPortal> It(W); It; ++It)
                {
                    ULevel* Level = It->GetLevel();
                    if (Level && Level->bIsVisible && !Level->bIsBeingRemoved) Portals.Add(*It);
                }
                const bool bReality = Stage % 2 == 0;
                Check(Portals.Num() == (bReality ? 3 : 1), TEXT("only active world's portal actors are visible"));
                if (Stage == 8) { Finish(); return; }
                AJXPortal* Selected = nullptr;
                if (bReality)
                {
                    const TCHAR* Target = Stage <= 2 ? TEXT("L_JX_OutdoorCity") : (Stage == 4 ? TEXT("L_JX_OutdoorGrove") : TEXT("L_JX_OutdoorAstral"));
                    for (AJXPortal* Candidate : Portals)
                        if (UWorld::RemovePIEPrefix(Candidate->DestinationMap.ToSoftObjectPath().GetLongPackageName()).EndsWith(Target)) Selected = Candidate;
                }
                else if (Portals.Num() == 1) Selected = Portals[0];
                if (!Selected || !Selected->Trigger) { Fail(TEXT("expected portal missing")); return; }
                if (bStationary)
                {
                    ExpectedPosition = P->GetActorLocation();
                    PC->SetControlRotation(FRotator(0.f, 37.f, 0.f));
                    if (!M->RequestSwitch(PC, Selected->DestinationMap)) { Fail(TEXT("stationary portal request rejected")); return; }
                    ++Stage;
                    SetPhase(EPhase::WaitTransition);
                    return;
                }
                Door = Selected;
                Direction = Selected->Trigger->GetForwardVector();
                const FVector Center = Selected->GetActorLocation();
                Foot = FVector(Center.X, Center.Y, P->GetActorLocation().Z);
                PC->SetControlRotation(FRotator(0.f, 37.f, 0.f));
                P->SetActorLocation(Foot - Direction * 200.f, false, nullptr, ETeleportType::TeleportPhysics);
                SetPhase(EPhase::WaitClear, .4);
                return;
            }

            if (Phase == EPhase::WaitClear)
            {
                AJXPortal* Portal = Door.Get();
                if (!Portal || !Portal->Trigger) { Fail(TEXT("portal disappeared before crossing")); return; }
                Check(!Portal->Trigger->IsOverlappingActor(P) && !P->bSuppressPortalUntilClear, TEXT("leaving doorway clears arrival lock"));
                if (Stage == 5)
                {
                    // Exercise the same function as keyboard R, not fabricated input.
                    ExpectedPosition = P->GetActorLocation();
                    ++Stage; SetPhase(EPhase::WaitTransition);
                    P->ReturnToHub();
                    return;
                }
                P->SetActorLocation(Foot - Direction * 35.f, false, nullptr, ETeleportType::TeleportPhysics);
                SetPhase(EPhase::WaitEntry, .3);
                return;
            }

            if (Phase == EPhase::WaitEntry)
            {
                AJXPortal* Portal = Door.Get();
                if (!Portal || !Portal->Trigger) { Fail(TEXT("portal disappeared inside trigger")); return; }
                Check(Portal->Trigger->IsOverlappingActor(P), TEXT("pawn entered actual portal trigger"));
                P->SetActorLocation(Foot + Direction * 35.f, false, nullptr, ETeleportType::TeleportPhysics);
                ExpectedPosition = P->GetActorLocation();
                ++Stage; SetPhase(EPhase::WaitTransition);
            }
        }
    };
}

void JXStartSeamlessFlowSmoke(UWorld* World)
{
    using namespace JXSeamlessFlowSmoke;
    if (!World || (World->WorldType != EWorldType::Game && World->WorldType != EWorldType::PIE))
    {
        UE_LOG(LogTemp, Error, TEXT("JX_SEAMLESSFLOW FAIL requires PIE or standalone game world"));
        FPlatformMisc::RequestExitWithStatus(false, 1);
        return;
    }
    TSharedRef<FState> State = MakeShared<FState>();
    State->World = World;
    State->bStationary = FParse::Param(FCommandLine::Get(), TEXT("JXStationary"));
    State->Started = State->PhaseStarted = FPlatformTime::Seconds();
    World->GetTimerManager().SetTimer(State->Timer, [State]() { State->Tick(); }, .05f, true, .1f);
    UE_LOG(LogTemp, Display, TEXT("JX_SEAMLESSFLOW START waiting for persistent manager prewarm"));
}
