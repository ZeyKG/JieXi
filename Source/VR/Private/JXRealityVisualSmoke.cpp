#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/TextureRenderTarget2D.h"
#include "EngineUtils.h"
#include "Components/SceneCaptureComponent2D.h"
#include "JXPortal.h"
#include "JXPortalPreview.h"
#include "JXDesktopCharacter.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "TimerManager.h"
#include "UnrealClient.h"

// Explicitly started only by -JXRealityVisualSmoke. This is a visual evidence
// capture, not an assertion that the displayed portal looks correct.
void JXStartRealityVisualSmoke(UWorld* World)
{
    if (!World || World->WorldType != EWorldType::Game)
    {
        UE_LOG(LogTemp, Error, TEXT("JX_VISUAL requires a dedicated standalone game session"));
        return;
    }

    const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ScreenShotDir());
    IFileManager::Get().MakeDirectory(*Directory, true);
    const FString Filename = FPaths::Combine(Directory,
        FString::Printf(TEXT("JXRealityVisualSmoke_%s.png"), *FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S"))));

    if (FParse::Param(FCommandLine::Get(), TEXT("JXReturnVisual")))
    {
        AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(UGameplayStatics::GetPlayerPawn(World, 0));
        APlayerController* Controller = Player ? Cast<APlayerController>(Player->GetController()) : nullptr;
        if (TActorIterator<AJXPortal> It{World}; It && Controller)
        {
            const FVector Forward = It->GetActorForwardVector();
            const FVector Center = It->GetActorLocation();
            Player->SetActorLocation(FVector(Center.X - Forward.X * 350.f, Center.Y - Forward.Y * 350.f, 96.f), false, nullptr, ETeleportType::TeleportPhysics);
            Controller->SetControlRotation(Forward.Rotation());
            Controller->SetIgnoreLookInput(true);
        }
    }

    // Give the scene capture and material shaders a few frames to settle.
    FTimerHandle ScreenshotTimer;
    World->GetTimerManager().SetTimer(ScreenshotTimer, [World, Filename, Directory]()
    {
        if (!GEngine || !GEngine->GameViewport)
        {
            UE_LOG(LogTemp, Error, TEXT("JX_VISUAL FAIL no game viewport"));
            FPlatformMisc::RequestExitWithStatus(false, 1);
            return;
        }
        int32 PortalCount = 0;
        int32 ReadyCount = 0;
        UTextureRenderTarget2D* SelectedTarget = nullptr;
        for (TActorIterator<AJXPortal> It(World); It; ++It)
        {
            AJXPortal* Portal = *It;
            if (!Portal->bRealityOverlayPortal && !Portal->bRequirePlaneCrossingForTravel) continue;
            ++PortalCount;
            TArray<USceneCaptureComponent2D*> Captures;
            Portal->GetComponents<USceneCaptureComponent2D>(Captures);
            UTextureRenderTarget2D* PortalTarget = nullptr;
            for (USceneCaptureComponent2D* Capture : Captures)
                if (Capture && Capture->TextureTarget) { PortalTarget = Capture->TextureTarget; break; }
            if (PortalTarget)
            {
                ++ReadyCount;
                if (!SelectedTarget || Portal->OverlayTheme == EJXPrototypeArea::City) SelectedTarget = PortalTarget;
            }
            UE_LOG(LogTemp, Display, TEXT("JX_VISUAL PREVIEW portal=%s enabled=%d material=%s captures=%d target=%s size=%dx%d"),
                *GetNameSafe(Portal), Portal->PortalPreview && Portal->PortalPreview->bPreviewEnabled ? 1 : 0,
                Portal->PortalPreview ? *GetNameSafe(Portal->PortalPreview->PreviewMaterial) : TEXT("None"),
                Captures.Num(), *GetNameSafe(PortalTarget), PortalTarget ? PortalTarget->SizeX : 0, PortalTarget ? PortalTarget->SizeY : 0);
        }
        UE_LOG(LogTemp, Display, TEXT("JX_VISUAL PREVIEW_SUMMARY portals=%d render_targets=%d"), PortalCount, ReadyCount);
        const FString RenderName = FPaths::GetBaseFilename(Filename) + TEXT("_PortalRT.png");
        const FString RenderPath = FPaths::Combine(Directory, RenderName);
        if (SelectedTarget) UKismetRenderingLibrary::ExportRenderTarget(World, SelectedTarget, Directory, RenderName);
        const bool bTargetWritten = IFileManager::Get().FileSize(*RenderPath) > 0;
        const bool bPreviewReady = PortalCount > 0 && PortalCount == ReadyCount && bTargetWritten;
        UE_LOG(LogTemp, Display, TEXT("JX_VISUAL RT_EXPORT %s %s"), bTargetWritten ? TEXT("PASS") : TEXT("FAIL"), *RenderPath);

        UE_LOG(LogTemp, Display, TEXT("JX_VISUAL SCREENSHOT_REQUEST %s"), *Filename);
        FScreenshotRequest::RequestScreenshot(Filename, false, false);

        FTimerHandle VerifyTimer;
        World->GetTimerManager().SetTimer(VerifyTimer, [Filename, bPreviewReady]()
        {
            const bool bWritten = IFileManager::Get().FileSize(*Filename) > 0;
            UE_LOG(LogTemp, Display, TEXT("JX_VISUAL %s %s"), bWritten && bPreviewReady ? TEXT("PASS") : TEXT("FAIL"), *Filename);
            FPlatformMisc::RequestExitWithStatus(false, bWritten && bPreviewReady ? 0 : 1);
        }, 2.0f, false);
    }, 2.0f, false);
}
