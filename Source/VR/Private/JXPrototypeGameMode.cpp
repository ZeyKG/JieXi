#include "JXPrototypeGameMode.h"
#include "JXDesktopCharacter.h"
#include "JXTravelSubsystem.h"
#include "JXRealityWorldManager.h"
#include "JXAlignedWorld.h"
#include "JXOpenXR.h"
#include "JXRhythmStage.h"
#include "JXSeamlessWorld.h"
#include "JXXRCharacter.h"
#include "Engine/GameInstance.h"
#include "GameFramework/PlayerController.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"

void JXStartRealitySmoke(UWorld* World);
void JXStartLongThrowSmoke(UWorld* World);
void JXStartRealityVisualSmoke(UWorld* World);
void JXStartAlignedSmoke(UWorld* World);
void JXStartSeamlessFlowSmoke(UWorld* World);
void JXStartCoreSmoke(UWorld* World);
void JXStartCombatSmoke(UWorld* World);
void JXStartBodyAimSmoke(UWorld* World);
void JXStartRhythmStageSmoke(UWorld* World, AJXRhythmStage* Stage);

AJXPrototypeGameMode::AJXPrototypeGameMode()
{
    DefaultPawnClass = AJXDesktopCharacter::StaticClass();
    HUDClass = AJXPrototypeHUD::StaticClass();
}

void AJXPrototypeGameMode::BeginPlay()
{
    Super::BeginPlay();
    if (AJXRhythmStage::IsRhythmWorld(GetWorld()))
    {
#if PLATFORM_WINDOWS
        if (!FParse::Param(FCommandLine::Get(), TEXT("JXRhythmStageSmoke")) &&
            !FParse::Param(FCommandLine::Get(), TEXT("JXLegacyMusic")))
        {
            UGameplayStatics::OpenLevel(this, TEXT("/Game/BetweenWorlds/Maps/L_JX_WallRoom"));
            return;
        }
#endif
        RhythmStage = GetWorld()->SpawnActor<AJXRhythmStage>();
        UE_LOG(LogTemp, Display, TEXT("JX MUSIC ENTRY root=%s stage=%s"),
            *GetWorld()->GetOutermost()->GetName(), *GetNameSafe(RhythmStage));
        if (!RhythmStage) UE_LOG(LogTemp, Error, TEXT("JX music stage could not be created"));
        if (RhythmStage && FParse::Param(FCommandLine::Get(), TEXT("JXRhythmStageSmoke")))
            JXStartRhythmStageSmoke(GetWorld(), RhythmStage);
        return;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("JXRealitySmoke"))) JXStartRealitySmoke(GetWorld());
    if (FParse::Param(FCommandLine::Get(), TEXT("JXLongThrowSmoke"))) JXStartLongThrowSmoke(GetWorld());
    if (FParse::Param(FCommandLine::Get(), TEXT("JXRealityVisualSmoke"))) JXStartRealityVisualSmoke(GetWorld());
    if (FParse::Param(FCommandLine::Get(), TEXT("JXAlignedSmoke"))) JXStartAlignedSmoke(GetWorld());
    if (FParse::Param(FCommandLine::Get(), TEXT("JXSeamlessFlowSmoke"))) JXStartSeamlessFlowSmoke(GetWorld());
    if (FParse::Param(FCommandLine::Get(), TEXT("JXCoreSmoke"))) JXStartCoreSmoke(GetWorld());
    if (FParse::Param(FCommandLine::Get(), TEXT("JXCombatSmoke"))) JXStartCombatSmoke(GetWorld());
    if (FParse::Param(FCommandLine::Get(), TEXT("JXBodyAimSmoke"))) JXStartBodyAimSmoke(GetWorld());
}

void AJXPrototypeGameMode::RestartPlayer(AController* NewPlayer)
{
    Super::RestartPlayer(NewPlayer);
    if (AJXRhythmStage::IsRhythmWorld(GetWorld())) return;
    // The opt-in automation controls yaw itself; ignore physical mouse noise.
    if (IsValid(NewPlayer) && FParse::Param(FCommandLine::Get(), TEXT("JXAlignedSmoke"))) NewPlayer->SetIgnoreLookInput(true);
    UGameInstance* GameInstance = GetGameInstance();
    UJXTravelSubsystem* Travel = GameInstance ? GameInstance->GetSubsystem<UJXTravelSubsystem>() : nullptr;
    FRotator ArrivalRotation;
    FVector ArrivalLocation;
    if (IsValid(NewPlayer) && Travel && Travel->ConsumeArrivalLocation(ArrivalLocation))
    {
        if (APawn* Pawn = NewPlayer->GetPawn())
        {
            if (AJXDesktopCharacter* Desktop = Cast<AJXDesktopCharacter>(Pawn)) Desktop->bSuppressPortalUntilClear = true;
            Pawn->TeleportTo(ArrivalLocation, Pawn->GetActorRotation(), false, true);
        }
        else UE_LOG(LogTemp, Error, TEXT("JX aligned travel could not restore the player location: no pawn"));
    }
    if (IsValid(NewPlayer) && Travel && Travel->ConsumeArrivalRotation(ArrivalRotation))
    {
        NewPlayer->SetControlRotation(ArrivalRotation);
    }
}

UClass* AJXPrototypeGameMode::GetDefaultPawnClassForController_Implementation(AController* InController)
{
    if (AJXRhythmStage::IsRhythmWorld(GetWorld()))
    {
        const bool bTrackedXR = (PLATFORM_ANDROID || JXOpenXR::IsHeadsetAvailable()) &&
            !FParse::Param(FCommandLine::Get(), TEXT("JXRhythmStageSmoke"));
        return bTrackedXR ? AJXXRCharacter::StaticClass() : AJXDesktopCharacter::StaticClass();
    }
    if ((PLATFORM_ANDROID || JXOpenXR::IsHeadsetAvailable()) && TActorIterator<AJXSeamlessWorld>(GetWorld()) &&
        !FParse::Param(FCommandLine::Get(), TEXT("JXRhythmStageSmoke")))
        return AJXXRCharacter::StaticClass();
    return Super::GetDefaultPawnClassForController_Implementation(InController);
}

void AJXPrototypeHUD::DrawHUD()
{
    Super::DrawHUD();
    if (!Canvas || !GEngine) return;
    if (const AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(GetOwningPawn()))
        if (Player->UsesTrackedXR()) return;
    if (AJXRhythmStage::IsRhythmWorld(GetWorld()))
    {
        const AJXRhythmStage* Stage = AJXRhythmStage::Find(GetWorld());
        DrawText(TEXT("WASD walk   |   Mouse look   |   E confirm or retry   |   Space / LMB strike   |   R songs   |   P pause"),
            FLinearColor::White, 24.f, 24.f, GEngine->GetSmallFont(), 1.2f, false);
        const FString Prompt = Stage ? Stage->GetDesktopPrompt() : TEXT("Music stage failed to initialize");
        const FLinearColor PromptColor = Stage && Stage->GetBattle().CanStrike()
            ? FLinearColor(1.f, .91f, .52f) : FLinearColor(.84f, .92f, 1.f);
        DrawText(Prompt, PromptColor, 24.f, 52.f, GEngine->GetMediumFont(), 1.15f, false);
        DrawText(TEXT("+"), FLinearColor::White, Canvas->ClipX * .5f, Canvas->ClipY * .5f, GEngine->GetMediumFont(), 1.f, false);
        return;
    }
    const bool bInRealityRoom = GetWorld() && bool(TActorIterator<AJXRealityWorldManager>(GetWorld()));
    const bool bInAlignedWorld = GetWorld() && bool(TActorIterator<AJXAlignedWorld>(GetWorld()));
    DrawText(bInRealityRoom ? TEXT("WASD move | Mouse look | LMB catch / release to throw | R reset room") : TEXT("WASD move | Mouse look | LMB catch / release to throw | R return to reality"), FLinearColor::White, 24.f, 24.f, GEngine->GetSmallFont(), 1.2f, false);
    DrawText(bInAlignedWorld ? TEXT("Walk through a doorway. Hold F near a core to stabilize and carry it.") : bInRealityRoom ? TEXT("Walk through a frame to change the room; cross back to return.") : TEXT("Walk into a portal. Catch when the orb reaches the virtual hand in front of you."), FLinearColor::White, 24.f, 48.f, GEngine->GetSmallFont(), 1.1f, false);
    DrawText(TEXT("+"), FLinearColor::White, Canvas->ClipX * .5f, Canvas->ClipY * .5f, GEngine->GetMediumFont(), 1.f, false);
    if (const AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(GetOwningPawn()))
        if (Player->IsCombatPaused())
            DrawText(Player->RecoveryState == EJXRecoveryState::Recovering ? TEXT("Shield recovering. Stay where you are.") : TEXT("Ready when you are: press E to continue."),
                FLinearColor(.5f,.9f,1.f),24.f,85.f,GEngine->GetSmallFont(),1.2f,false);
}
