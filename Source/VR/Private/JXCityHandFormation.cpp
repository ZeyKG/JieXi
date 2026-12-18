#include "JXCityHandPhase.h"

#include "Animation/SkeletalMeshActor.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#if WITH_EDITOR
#include "Editor.h"
#include "ScopedTransaction.h"
#endif

namespace
{
const FName ExtraHandTag(TEXT("JX_CityChartHand"));

// The existing hands form a rising arc between the player and the mage. Fill its gaps
// in the mage's horizontal frame, independent of the room transform and round seed.
FTransform FindHandGap(const AActor& Mage, const TArray<AJXCityHandActor*>& Hands, FVector& SizeReference)
{
    const FVector Origin=Mage.GetActorLocation();
    const FVector Front=Mage.GetActorForwardVector().GetSafeNormal2D();
    const FVector Side=FVector::CrossProduct(FVector::UpVector,Front);
    FRandomStream Random(45181+Hands.Num());
    double BestScore=-1.;
    FVector Best=Origin;
    const AJXCityHandActor* Model=nullptr;
    for(int32 Trial=0;Trial<64;++Trial)
    {
        const double Angle=Random.FRandRange(.12f,1.18f)*(Hands.Num()%2==0?1.:-1.);
        const double Depth=Random.FRandRange(155.f,445.f)+450.*FMath::Cos(Angle);
        const double Width=Random.FRandRange(285.f,505.f)*FMath::Sin(Angle);
        const double Height=635.-.51*Depth+Random.FRandRange(-120.f,105.f);
        const FVector Candidate=Origin+Front*Depth+Side*Width+FVector::UpVector*Height;
        double Nearest=TNumericLimits<double>::Max();
        const AJXCityHandActor* Neighbor=nullptr;
        for(const AJXCityHandActor* Hand:Hands)
        {
            const FVector Delta=Hand->GetActorLocation()-Candidate;
            const double Along=FVector::DotProduct(Delta,Front);
            // Avoid stacking palms along the player's line of sight.
            const double Distance=Delta.SizeSquared()-.65*Along*Along;
            if(Distance<Nearest){Nearest=Distance;Neighbor=Hand;}
        }
        if(Nearest>BestScore){BestScore=Nearest;Best=Candidate;Model=Neighbor;}
    }
    check(Model);
    SizeReference=Model->GameplaySizeReference;
    return FTransform(Model->GetActorQuat(),Best,Model->GetActorScale3D());
}

// Remove the most recent additions first. For a shorter chart, thin crowded areas
// while retaining a spread of the original outer and inner positions.
int32 HandToPark(const TArray<AJXCityHandActor*>& Hands)
{
    for(int32 I=Hands.Num()-1;I>=0;--I)
        if(Hands[I]->ActorHasTag(ExtraHandTag))return I;
    double Closest=TNumericLimits<double>::Max();
    int32 Result=Hands.Num()-1;
    for(int32 I=0;I<Hands.Num();++I)
        for(int32 J=I+1;J<Hands.Num();++J)
        {
            const double Distance=FVector::DistSquared(Hands[I]->GetActorLocation(),Hands[J]->GetActorLocation());
            if(Distance<Closest){Closest=Distance;Result=J;}
        }
    return Result;
}
}

void AJXCityHandPhase::MatchHandFormation(int32 HandCount)
{
    UWorld* World=GetWorld();
    if(!World || !HandMesh || !IsValid(MageActor) || HandCount<2)return;
    const bool bEditor=World->WorldType==EWorldType::Editor;
    TArray<AJXCityHandActor*> Active,Spare;
    TSet<AJXCityHandActor*> Seen;
    const auto Collect=[&](AActor* Actor,bool bActive)
    {
        AJXCityHandActor* Hand=Cast<AJXCityHandActor>(Actor);
        if(!IsValid(Hand) || Hand->GetLevel()!=GetLevel() || Seen.Contains(Hand) ||
            !Hand->Hand || Hand->Hand->GetSkinnedAsset()!=HandMesh)return;
        Seen.Add(Hand);
        if(bActive && Hand->GetActorScale3D().GetAbsMin()>.01)Active.Add(Hand);
        else Spare.Add(Hand);
    };
    for(AActor* Actor:HandFormation)Collect(Actor,true);
    for(AActor* Actor:ReserveHands)Collect(Actor,false);
    if(Active.IsEmpty() || Seen.Num()!=HandFormation.Num()+ReserveHands.Num())
    {
        UE_LOG(LogTemp,Warning,TEXT("JX_CITY_HAND invalid or duplicate formation references, leaving placements intact"));
        return;
    }
    if(Active.Num()==HandCount && HandFormation.Num()==HandCount)return;
#if WITH_EDITOR
    FScopedTransaction Transaction(NSLOCTEXT("JXCity","ChartHands","同步倒悬之城手怪"),bEditor);
    if(bEditor)Modify();
#endif
    const auto SetActive=[bEditor](AJXCityHandActor& Actor,bool bActive)
    {
#if WITH_EDITOR
        if(bEditor)
        {
            Actor.Modify();
            Actor.Hand->Modify();
            Actor.SetFolderPath(bActive?FName(TEXT("Gameplay/City Hands")):FName(TEXT("Gameplay/City Hand Reserve")));
            Actor.SetIsTemporarilyHiddenInEditor(!bActive);
        }
#endif
        Actor.SetActorHiddenInGame(!bActive);
        Actor.Hand->SetVisibility(bActive);
    };
    while(Active.Num()>HandCount)
    {
        const int32 I=HandToPark(Active);
        Spare.Add(Active[I]);
        Active.RemoveAt(I);
    }
    while(Active.Num()<HandCount)
    {
        AJXCityHandActor* Hand=Spare.IsEmpty()?nullptr:Spare.Pop(EAllowShrinking::No);
        if(!Hand || Hand->GetActorScale3D().GetAbsMin()<=.01)
        {
            FVector Reference;
            const FTransform Pose=FindHandGap(*MageActor,Active,Reference);
            if(!Hand)
            {
                FActorSpawnParameters Params;
                Params.OverrideLevel=GetLevel();
                Params.ObjectFlags=bEditor?RF_Transactional:RF_Transient;
                Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                Hand=World->SpawnActor<AJXCityHandActor>(AJXCityHandActor::StaticClass(),Pose,Params);
                if(!Hand)break;
#if WITH_EDITOR
                if(bEditor)Hand->SetActorLabel(FString::Printf(TEXT("SK_CastHand_GarnetEye_Chart_%03d"),Active.Num()+1));
#endif
            }
            else
            {
                if(bEditor){Hand->Modify();Hand->Hand->Modify();}
                Hand->SetActorTransform(Pose);
            }
            Hand->Tags.AddUnique(ExtraHandTag);
            Hand->GameplaySizeReference=Reference;
            Hand->Hand->SetSkinnedAssetAndUpdate(HandMesh);
            for(int32 Slot=0;Slot<HandMaterials.Num();++Slot)
                if(HandMaterials[Slot])Hand->Hand->SetMaterial(Slot,HandMaterials[Slot]);
        }
        SetActive(*Hand,true);
        Active.Add(Hand);
    }
    for(AJXCityHandActor* Hand:Spare)
        if(!ReserveHands.Contains(Hand))SetActive(*Hand,false);
    HandFormation.Reset();
    ReserveHands.Reset();
    for(AJXCityHandActor* Hand:Active)HandFormation.Add(Hand);
    for(AJXCityHandActor* Hand:Spare)ReserveHands.Add(Hand);
#if WITH_EDITOR
    if(bEditor)
    {
        MarkPackageDirty();
        if(GEditor && !IsRunningCommandlet())GEditor->RedrawLevelEditingViewports();
    }
#endif
    UE_LOG(LogTemp,Display,TEXT("JX_CITY_HAND sync editor=%d target=%d active=%d reserve=%d"),
        bEditor,HandCount,HandFormation.Num(),ReserveHands.Num());
}
