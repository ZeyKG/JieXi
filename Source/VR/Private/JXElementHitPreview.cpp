#include "JXWallConcert.h"

#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "Components/SkeletalMeshComponent.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "JXAstralOculusSwarm.h"
#include "JXFireGlove.h"
#include "JXPulseLibrary.h"
#include "JXWallAudio.h"
#include "TimerManager.h"

// An opt-in, disposable PIE round. No global overrides, save writes or chart edits.
struct FJXElementHitPreview
{
    using FConcert=AJXWallConcert;
    using EState=FConcert::EState;
    using ESkin=FConcert::ECityCosmetic;

    // Use the next actual launched projectile, including its ordinary wall and damage checks.
    static void Guard(FConcert& C, uint32 Run, double Until)
    {
        if(C.State!=EState::Playing || Run!=C.PlaybackRun || C.Playhead>Until || C.bGuard) return;
        for(const auto& V:C.BreachVolleys)
        {
            if(!V.bLaunched || !V.bGuardAimLocked || V.bResolved || V.bStopped || V.bInterrupted ||
                V.bOpeningShot || V.bGuardCounterCore || V.LockedWallFace!=INDEX_NONE || V.Arrival<C.Playhead) continue;
            const double Blue=C.GuardPerfectCueTime(V.Arrival);
            if(C.Playhead<Blue-.015 || C.Playhead>Blue+.04) continue;
            C.SetGuardPose(true);
            UE_LOG(LogTemp,Display,TEXT("JX_HIT_PREVIEW guard song=%d press=%.4f blue=%.4f arrival=%.4f"),
                C.Song,C.Playhead,Blue,V.Arrival);
            FTimerHandle Release;
            C.GetWorldTimerManager().SetTimer(Release,FTimerDelegate::CreateWeakLambda(&C,[&C,Run]()
            {
                if(C.PlaybackRun==Run) C.SetGuardPose(false);
            }),.75f,false);
            return;
        }
        C.GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(&C,[&C,Run,Until]()
        {
            Guard(C,Run,Until);
        }));
    }

    static void RunCommand(const TArray<FString>& Args)
    {
        UWorld* World=GEditor?GEditor->PlayWorld.Get():nullptr;
        APlayerController* PC=World?World->GetFirstPlayerController():nullptr;
        if(!PC || !PC->GetPawn() || World->WorldType!=EWorldType::PIE || World->GetNetMode()!=NM_Standalone ||
            !World->GetMapName().EndsWith(TEXT("L_JX_WallRoom")) || Args.IsEmpty()) return;
        TActorIterator<FConcert> It(World);
        if(!It) return;
        FConcert& C=**It;
        const FString& Action=Args[0];
        if(Action==TEXT("Gate") && Args.Num()==2 && C.State==EState::Songs && !C.IsOpeningPlaying())
        {
            int32 Stage;
            if(!LexTryParseString(Stage,*Args[1]) || Stage<0 || Stage>2 || C.bCityRewardsDirty)return;
            C.bSimulatedRun=true;
            C.ActivateRiftEntry(Stage,true);
            return;
        }
        if(Action==TEXT("Start") && Args.Num()==2 && C.State==EState::Songs && !C.IsOpeningPlaying())
        {
            int32 Stage;
            if(!LexTryParseString(Stage,*Args[1]) || Stage<0 || Stage>2 || C.bCityRewardsDirty) return;
            C.bSimulatedRun=true;
            if(Stage==2)
            {
                C.PulsePreset=0;
                C.LocalPath=JXPulseLibrary::Wave(0);
            }
            if(C.SelectTrack(Stage)) C.Start();
            else UE_LOG(LogTemp,Warning,TEXT("JX_HIT_PREVIEW load failed %s"),*C.Message);
            return;
        }
        if(!C.bSimulatedRun || C.State!=EState::Playing || !C.Track) return;
        UE_LOG(LogTemp,Display,TEXT("JX_HIT_PREVIEW %s song=%d t=%.4f combat=%d"),*Action,C.Song,C.Playhead,C.IsBreachBossCombatOpen());
        if(Action==TEXT("Seek") && Args.Num()==2 && !C.bAstralPlayerOpened && !C.bPulsePlayerOpened)
        {
            double At;
            if(LexTryParseString(At,*Args[1]) && At>C.Playhead && At<C.Track->Seconds())
                C.PlayAudio(false,At);
            return;
        }
        if(Action==TEXT("Fire") || Action==TEXT("Water"))
        {
            const ESkin Skin=Action==TEXT("Fire")?ESkin::Fire:ESkin::Wind;
            if(C.IsCityCosmeticUnlocked(Skin) && Skin!=C.CityRewards.Equipped)
            {
                C.CityRewards.Equipped=Skin;
                C.RefreshWristGloves();
            }
            return;
        }
        if(Action==TEXT("Guard"))
        {
            Guard(C,C.PlaybackRun,C.Playhead+12.);
            return;
        }
        // Only the presentation is sampled. Do not award a hit or mutate the enemy.
        if(!C.FireGlove) return;
        FVector Eye;
        FRotator Look;
        PC->GetPlayerViewPoint(Eye,Look);
        if((Action==TEXT("Boss") || Action==TEXT("Aim")) && IsValid(C.Boss) && !C.Boss->IsHidden())
        {
            FVector Point;
            if(C.GetAstralBoss()) Point=C.AstralChestLocation();
            else
            {
                auto* Body=C.IsPulseGroveStage()?C.Boss->FindComponentByClass<USkeletalMeshComponent>():C.CityMageBody.Get();
                if(!Body) return;
                const FName Chest=C.IsPulseGroveStage()?TEXT("spine_02"):TEXT("Chest");
                Point=Body->DoesSocketExist(Chest)?Body->GetSocketLocation(Chest):Body->Bounds.Origin;
            }
            PC->SetControlRotation((Point-Eye).Rotation());
            if(Action==TEXT("Aim")) return;
            C.FireGlove->ImpactFlight(Point,float(FVector::Dist(Eye,Point)),true,false);
            UE_LOG(LogTemp,Display,TEXT("JX_HIT_PREVIEW boss contact %s"),*Point.ToString());
        }
        if(Action==TEXT("Small"))
        {
            FJXAstralOculusPrompt P;
            TArray<FJXAstralOculusPrompt> Next;
            if(C.IsPulseGroveStage()?C.GetPulseChairPrompt(P,Next):
                C.AstralOculus.IsValid() && C.AstralOculus->GetPrompt(C.Playhead,P,Eye,Look.Vector()))
            {
                PC->SetControlRotation((P.Location-Eye).Rotation());
                C.PlayPlayerSmallEnemyImpact(P.Location,(P.Location-Eye).GetSafeNormal(),1,false);
                UE_LOG(LogTemp,Display,TEXT("JX_HIT_PREVIEW small contact %s beat=%.4f"),*P.Location.ToString(),P.CueTime);
            }
        }
    }
};

static FAutoConsoleCommand JXHitPreview(TEXT("JX.HitPreview"),
    TEXT("Standalone WallRoom PIE. Start 0|1|2 from the song menu. Seek <seconds> before first breach. Fire, Water, Aim, Small, Boss, Guard. End PIE to reset."),
    FConsoleCommandWithArgsDelegate::CreateStatic(&FJXElementHitPreview::RunCommand));
#endif
