#include "JXRealityWorldManager.h"
#include "JXPortal.h"
#include "JXDesktopCharacter.h"
#include "BWBallEmitter.h"
#include "BWEnergyBall.h"
#include "Components/BoxComponent.h"
#include "Components/LightComponent.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/PointLight.h"
#include "EngineUtils.h"
#include "Engine/World.h"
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
    struct FRealitySmokeState
    {
        TWeakObjectPtr<UWorld> World;
        TWeakObjectPtr<AJXRealityWorldManager> Manager;
        TWeakObjectPtr<AJXDesktopCharacter> Player;
        TWeakObjectPtr<AActor> Anchor;
        TWeakObjectPtr<ABWBallEmitter> RespawnEnemy;
        TArray<TWeakObjectPtr<AJXPortal>> Portals;
        FVector AnchorPosition = FVector::ZeroVector;
        FVector CrossingPosition = FVector::ZeroVector;
        int32 PortalIndex = 0;
        int32 Step = 0;
        bool bPassed = true;
        FTimerHandle Timer;
    };

    void Check(TSharedRef<FRealitySmokeState> State, bool bPassed, const FString& Message)
    {
        UE_LOG(LogTemp, Display, TEXT("JX_REALITY %s %s"), bPassed ? TEXT("PASS") : TEXT("FAIL"), *Message);
        State->bPassed &= bPassed;
    }

    void EndTest(TSharedRef<FRealitySmokeState> State)
    {
        UWorld* World = State->World.Get();
        UE_LOG(LogTemp, Display, TEXT("JX_REALITY RESULT %s"), State->bPassed ? TEXT("PASS") : TEXT("FAIL"));
        if (World) World->GetTimerManager().ClearTimer(State->Timer);
#if WITH_EDITOR
        if (World && World->WorldType == EWorldType::PIE && GEditor)
        {
            const bool bPassed = State->bPassed;
            GEditor->RequestEndPlayMap();
            FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([bPassed](float)
            {
                FPlatformMisc::RequestExitWithStatus(false, bPassed ? 0 : 1);
                return false;
            }), 2.f);
            return;
        }
#endif
        FPlatformMisc::RequestExitWithStatus(false, State->bPassed ? 0 : 1);
    }

    bool CheckGroups(UWorld* World, EJXPrototypeArea Area)
    {
        int32 Counts[3] = {0,0,0};
        int32 VolumeCounts[3] = {0,0,0};
        int32 LightCounts[3] = {0,0,0};
        const FName Tags[] = {TEXT("JX_City"), TEXT("JX_Grove"), TEXT("JX_Astral")};
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            for (int32 Index = 0; Index < 3; ++Index)
            {
                if (!It->ActorHasTag(Tags[Index])) continue;
                ++Counts[Index];
                const bool bExpectedActive = int32(Area) == Index + int32(EJXPrototypeArea::City);
                if (It->IsHidden() == bExpectedActive) return false;
                if (const APostProcessVolume* Volume = Cast<APostProcessVolume>(*It))
                {
                    ++VolumeCounts[Index];
                    if (bool(Volume->bEnabled) != bExpectedActive) return false;
                }
                TArray<ULightComponent*> Lights;
                It->GetComponents<ULightComponent>(Lights);
                for (ULightComponent* Light : Lights)
                {
                    if (!Light) continue;
                    ++LightCounts[Index];
                    if (Light->IsVisible() != bExpectedActive) return false;
                }
            }
        }
        for (int32 Index = 0; Index < 3; ++Index)
            if (Counts[Index] == 0 || VolumeCounts[Index] == 0 || LightCounts[Index] == 0) return false;
        return true;
    }
}

/** Opt-in editor/game smoke; ordinary play does not call this function. */
void JXStartRealitySmoke(UWorld* World)
{
    TSharedRef<FRealitySmokeState> S = MakeShared<FRealitySmokeState>();
    S->World = World;
    FTimerDelegate Step = FTimerDelegate::CreateLambda([S]()
    {
        UWorld* W = S->World.Get();
        if (!W) return;
        if (S->Step == 0)
        {
            S->Player = Cast<AJXDesktopCharacter>(UGameplayStatics::GetPlayerPawn(W, 0));
            if (TActorIterator<AJXRealityWorldManager> It{W}; It) S->Manager = *It;
            for (TActorIterator<AActor> It(W); It; ++It) if (It->ActorHasTag(TEXT("JX_RoomAnchor"))) { S->Anchor = *It; break; }
            for (TActorIterator<AJXPortal> It(W); It; ++It) if (It->bRealityOverlayPortal) S->Portals.Add(*It);
            Check(S, S->Player.IsValid() && S->Manager.IsValid() && S->Anchor.IsValid() && S->Portals.Num() == 3, TEXT("player, stable room anchor, manager and three placed portals exist"));
            if (!S->Player.IsValid() || !S->Manager.IsValid() || !S->Anchor.IsValid() || S->Portals.Num() != 3) { EndTest(S); return; }
            S->AnchorPosition = S->Anchor->GetActorLocation();
            Check(S, S->Manager->CurrentTheme == EJXPrototypeArea::Hub && CheckGroups(W, EJXPrototypeArea::Hub), TEXT("initial room has no active themed actors"));
            S->Step = 1;
            return;
        }
        AJXDesktopCharacter* P = S->Player.Get();
        AJXRealityWorldManager* M = S->Manager.Get();
        AActor* Anchor = S->Anchor.Get();
        if (!P || !M || !Anchor || P->GetWorld() != W) { Check(S, false, TEXT("room objects and world stay alive")); EndTest(S); return; }
        if (S->Step == 6)
        {
            for (TActorIterator<ABWBallEmitter> It(W); It; ++It)
                if (It->ActorHasTag(TEXT("JX_City"))) { S->RespawnEnemy = *It; break; }
            ABWBallEmitter* Enemy = S->RespawnEnemy.Get();
            if (!Enemy) { Check(S, false, TEXT("city enemy available for respawn test")); EndTest(S); return; }
            M->SetTheme(EJXPrototypeArea::City);
            Enemy->Health = 1.f;
            Enemy->bRespawnAfterDefeat = true;
            Enemy->RespawnDelay = 0.1f;
            UGameplayStatics::ApplyDamage(Enemy, 1.f, nullptr, P, nullptr);
            Check(S, Enemy->Health <= 0.f, TEXT("enemy defeated before leaving its theme"));
            M->SetTheme(EJXPrototypeArea::Grove);
            S->Step = 7;
            return;
        }
        if (S->Step == 7)
        {
            ABWBallEmitter* Enemy = S->RespawnEnemy.Get();
            if (!Enemy) { Check(S, false, TEXT("defeated enemy remains available")); EndTest(S); return; }
            Check(S, Enemy->Health > 0.f && !Enemy->bThemeActive, TEXT("enemy respawn remains outside the active theme"));
            int32 Before = 0;
            for (TActorIterator<ABWEnergyBall> It(W); It; ++It) if (It->GetOwner() == Enemy) ++Before;
            Enemy->Fire();
            int32 After = 0;
            for (TActorIterator<ABWEnergyBall> It(W); It; ++It) if (It->GetOwner() == Enemy) ++After;
            Check(S, Before == After, TEXT("inactive theme enemy cannot fire after respawn"));
            M->SetTheme(EJXPrototypeArea::City);
            Enemy->Fire();
            int32 ActiveCount = 0;
            for (TActorIterator<ABWEnergyBall> It(W); It; ++It) if (It->GetOwner() == Enemy) ++ActiveCount;
            Check(S, Enemy->bThemeActive && ActiveCount > After, TEXT("enemy can fire after its theme is restored"));

            // An isolated temporary manager checks that an intentionally disabled light
            // remains disabled when its theme is activated. It never changes map assets.
            APointLight* TestLight = W->SpawnActor<APointLight>(APointLight::StaticClass(), FVector(0,0,500), FRotator::ZeroRotator);
            if (TestLight)
            {
                TestLight->Tags.Add(TEXT("JX_SmokeHiddenCity"));
                ULightComponent* Light = TestLight->GetLightComponent();
                Light->SetVisibility(false);
                const FTransform Transform = FTransform::Identity;
                AJXRealityWorldManager* TestManager = W->SpawnActorDeferred<AJXRealityWorldManager>(AJXRealityWorldManager::StaticClass(), Transform);
                if (TestManager)
                {
                    TestManager->CityActorTag = TEXT("JX_SmokeHiddenCity");
                    TestManager->GroveActorTag = TEXT("JX_SmokeHiddenGrove");
                    TestManager->AstralActorTag = TEXT("JX_SmokeHiddenAstral");
                    TestManager->bClearBallsOnThemeChange = false;
                    TestManager->FinishSpawning(Transform);
                    TestManager->SetTheme(EJXPrototypeArea::City);
                    Check(S, !Light->GetVisibleFlag(), TEXT("originally disabled light stays disabled"));
                    TestManager->Destroy();
                }
                else Check(S, false, TEXT("temporary light test manager spawned"));
                TestLight->Destroy();
            }
            else Check(S, false, TEXT("temporary light test actor spawned"));
            EndTest(S);
            return;
        }
        AJXPortal* Portal = S->Portals.IsValidIndex(S->PortalIndex) ? S->Portals[S->PortalIndex].Get() : nullptr;
        if (!Portal) { Check(S, false, TEXT("portal remains available")); EndTest(S); return; }
        const FVector Center = Portal->Trigger->GetComponentLocation();
        const FVector Forward = Portal->Trigger->GetForwardVector();
        const FVector FloorCenter(Center.X, Center.Y, 96.f);
        if (S->Step == 1)
        {
            P->SetActorLocation(FloorCenter - Forward * 150.f, false, nullptr, ETeleportType::TeleportPhysics);
            S->Step = 2;
        }
        else if (S->Step == 2)
        {
            P->SetActorLocation(FloorCenter - Forward * 35.f, false, nullptr, ETeleportType::TeleportPhysics);
            S->Step = 3;
        }
        else if (S->Step == 3)
        {
            P->SetActorLocation(FloorCenter + Forward * 35.f, false, nullptr, ETeleportType::TeleportPhysics);
            S->CrossingPosition = P->GetActorLocation();
            S->Step = 4;
        }
        else if (S->Step == 4)
        {
            Check(S, M->CurrentTheme == Portal->OverlayTheme && CheckGroups(W, Portal->OverlayTheme), TEXT("crossing activates only the corresponding world group, lights and post process"));
            Check(S, FVector::Dist2D(P->GetActorLocation(), S->CrossingPosition) < 2.f && FVector::Dist(Anchor->GetActorLocation(), S->AnchorPosition) < 0.1f, TEXT("crossing retains player position and original room object"));
            if (S->PortalIndex == 2) P->ReturnToHub();
            else P->SetActorLocation(FloorCenter - Forward * 35.f, false, nullptr, ETeleportType::TeleportPhysics);
            S->Step = 5;
        }
        else if (S->Step == 5)
        {
            Check(S, M->CurrentTheme == EJXPrototypeArea::Hub && CheckGroups(W, EJXPrototypeArea::Hub), S->PortalIndex == 2 ? TEXT("R path restores the reality room") : TEXT("crossing back restores the reality room"));
            if (S->PortalIndex == 2) Check(S, FVector::Dist2D(P->GetActorLocation(), S->CrossingPosition) < 2.f, TEXT("R path does not teleport the player"));
            if (S->PortalIndex == 2) { S->Step = 6; return; }
            ++S->PortalIndex;
            S->Step = 1;
        }
    });
    World->GetTimerManager().SetTimer(S->Timer, Step, 0.25f, true, 1.f);
}
