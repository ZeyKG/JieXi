#include "JXAlignedWorld.h"
#include "JXDesktopCharacter.h"
#include "JXPortal.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "TimerManager.h"
#if WITH_EDITOR
#include "Editor.h"
#include "Containers/Ticker.h"
#endif

namespace
{
    int32 Stage = 0;
    bool bPassed = true;
    FVector ExpectedArrival;
    void Check(bool bValue, const TCHAR* Message)
    {
        UE_LOG(LogTemp, Display, TEXT("JX_ALIGNED %s %s"), bValue ? TEXT("PASS") : TEXT("FAIL"), Message);
        bPassed &= bValue;
    }
    void Finish(UWorld* World)
    {
        UE_LOG(LogTemp, Display, TEXT("JX_ALIGNED RESULT %s"), bPassed ? TEXT("PASS") : TEXT("FAIL"));
#if WITH_EDITOR
        if (World && World->WorldType == EWorldType::PIE && GEditor)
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
}

void JXStartAlignedSmoke(UWorld* World)
{
    // No pointers are retained across level changes. Each world schedules its own steps.
    FTimerHandle Initial;
    World->GetTimerManager().SetTimer(Initial, [World]()
    {
        static const TCHAR* Names[] = { TEXT("L_JX_OutdoorReality"), TEXT("L_JX_OutdoorCity"), TEXT("L_JX_OutdoorReality"), TEXT("L_JX_OutdoorGrove"), TEXT("L_JX_OutdoorReality"), TEXT("L_JX_OutdoorAstral"), TEXT("L_JX_OutdoorReality") };
        if (Stage < 0 || Stage >= UE_ARRAY_COUNT(Names)) { Check(false, TEXT("invalid test stage")); Finish(World); return; }
        AJXDesktopCharacter* Player = Cast<AJXDesktopCharacter>(UGameplayStatics::GetPlayerPawn(World, 0));
        APlayerController* Controller = Player ? Cast<APlayerController>(Player->GetController()) : nullptr;
        Check(Controller && UGameplayStatics::GetCurrentLevelName(World, true) == Names[Stage], TEXT("expected independent level and player"));
        if (!Controller) { Finish(World); return; }
        if (Stage < 6)
        {
            const TWeakObjectPtr<UWorld> WeakWorld(World);
            const TWeakObjectPtr<AJXDesktopCharacter> TimeoutPlayer(Player);
            FTimerHandle Watchdog;
            World->GetTimerManager().SetTimer(Watchdog, [WeakWorld, TimeoutPlayer]()
            {
                if (UWorld* W = WeakWorld.Get())
                    if (AJXDesktopCharacter* P = TimeoutPlayer.Get())
                        if (P->GetWorld() == W) { Check(false, TEXT("map travel timed out")); Finish(W); }
            }, 10.f, false);
        }
        if (Stage > 0)
        {
            Check(FVector::Dist(Player->GetActorLocation(), ExpectedArrival) < 6.f, TEXT("player world position preserved through travel"));
            Check(FMath::Abs(FRotator::NormalizeAxis(Controller->GetControlRotation().Yaw - 37.f)) < 1.f, TEXT("view direction preserved"));
        }
        TArray<AJXPortal*> Portals;
        for (TActorIterator<AJXPortal> It(World); It; ++It) Portals.Add(*It);
        const bool bReality = Stage % 2 == 0;
        Check(Portals.Num() == (bReality ? 3 : 1), TEXT("only relevant portal actors are loaded"));
        if (Stage == 6 || !Portals.Num()) { Finish(World); return; }
        AJXPortal* Chosen = nullptr;
        if (bReality)
        {
            const TCHAR* Targets[] = {TEXT("L_JX_OutdoorCity"), TEXT("L_JX_OutdoorGrove"), TEXT("L_JX_OutdoorAstral")};
            for (AJXPortal* Portal : Portals)
                if (UWorld::RemovePIEPrefix(Portal->DestinationMap.ToSoftObjectPath().GetLongPackageName()).EndsWith(Targets[Stage / 2])) Chosen = Portal;
        }
        else Chosen = Portals[0];
        Check(Chosen && Chosen->bRequirePlaneCrossingForTravel && Chosen->bPreservePositionOnTravel, TEXT("portal uses plane crossing and aligned travel"));
        if (!Chosen) { Finish(World); return; }
        TWeakObjectPtr<AJXDesktopCharacter> WeakPlayer(Player);
        TWeakObjectPtr<AJXPortal> WeakPortal(Chosen);
        Controller->SetControlRotation(FRotator(0,37,0));
        const FVector Center = Chosen->GetActorLocation();
        const FVector Direction = Chosen->Trigger->GetForwardVector();
        const FVector FootLevel(Center.X, Center.Y, Player->GetActorLocation().Z);
        // Leave the doorway fully before approaching again, including after an aligned arrival.
        Player->SetActorLocation(FootLevel - Direction * 200.f, false, nullptr, ETeleportType::TeleportPhysics);
        FTimerHandle Approach;
        World->GetTimerManager().SetTimer(Approach, [World, WeakPlayer, WeakPortal, FootLevel, Direction]()
        {
            AJXDesktopCharacter* P = WeakPlayer.Get();
            AJXPortal* Portal = WeakPortal.Get();
            if (!P || !Portal) { Check(false, TEXT("portal and player remain valid")); Finish(World); return; }
            Check(!P->bSuppressPortalUntilClear, TEXT("arrival lock clears after leaving portal"));
            if (Stage == 3)
            {
                // Exercise the same method bound to R without requiring keyboard automation.
                ExpectedArrival = P->GetActorLocation();
                ++Stage;
                P->ReturnToHub();
                return;
            }
            P->SetActorLocation(FootLevel - Direction * 35.f, false, nullptr, ETeleportType::TeleportPhysics);
            FTimerHandle Cross;
            World->GetTimerManager().SetTimer(Cross, [WeakPlayer, FootLevel, Direction]()
            {
                if (AJXDesktopCharacter* P2 = WeakPlayer.Get())
                {
                    P2->SetActorLocation(FootLevel + Direction * 35.f, false, nullptr, ETeleportType::TeleportPhysics);
                    ExpectedArrival = P2->GetActorLocation();
                    ++Stage;
                }
            }, .25f, false);
        }, .5f, false);
    }, .8f, false);
}
