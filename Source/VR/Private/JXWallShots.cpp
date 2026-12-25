#include "JXWallConcert.h"
#include "JXXRInteraction.h"
#include "JXPunchTiming.h"
#include "JXPulseWard.h"
#include "JXPulseChairs.h"
#include "JXThunderGlove.h"
#include "JXFireGlove.h"

#include "Algo/BinarySearch.h"
#include "CollisionShape.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "FistWave.h"
#include "JXWaterBolt.h"
#include "GameFramework/PlayerController.h"
#include "JXCityHandPhase.h"
#include "JXFractureRoom.h"
#include "Math/RotationMatrix.h"
#include "PhysicsEngine/BodySetup.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "StaticMeshResources.h"

namespace
{

struct FBossSurfaceSweep
{
    const FVector& From;
    const FVector& To;
    double Radius;
    FBox Bounds;
    double& BestFraction;
    FVector& Contact;

    template <typename FIndexAt, typename FVertexAt>
    bool SweepSection(uint32 First, uint32 TriangleCount, uint32 NumIndices, uint32 NumVertices,
        const FIndexAt& IndexAt, const FVertexAt& VertexAt, const FTransform& MeshToWorld,
        const FBox& LocalBounds) const
    {
        if (First > NumIndices || TriangleCount > (NumIndices - First) / 3) return false;
        bool bHit = false;
        const uint32 End = First + TriangleCount * 3;
        for (uint32 Index = First; Index < End; Index += 3)
        {
            const uint32 IA = IndexAt(Index), IB = IndexAt(Index + 1), IC = IndexAt(Index + 2);
            if (IA >= NumVertices || IB >= NumVertices || IC >= NumVertices) continue;
            const FVector A(VertexAt(IA)), B(VertexAt(IB)), C(VertexAt(IC));
            FBox TriangleBounds(ForceInit);
            TriangleBounds += A;
            TriangleBounds += B;
            TriangleBounds += C;
            if (!LocalBounds.Intersect(TriangleBounds)) continue;

            bHit |= UJXFractureRoom::SweepTriangle(From, To, Radius,
                MeshToWorld.TransformPosition(A), MeshToWorld.TransformPosition(B), MeshToWorld.TransformPosition(C),
                BestFraction, Contact);
        }
        return bHit;
    }

    bool SweepComplexBody(UMeshComponent& Component) const
    {
        // A cooked asset may strip render buffers. Only an actual triangle body can substitute.
        const UBodySetup* Body = Component.GetBodySetup();
        if (!Body || Body->TriMeshGeometries.Num() == 0 || Body->GetCollisionTraceFlag() == CTF_UseSimpleAsComplex) return false;
        FHitResult Hit;
        if (!Component.SweepComponent(Hit, From, To, FQuat::Identity,
            FCollisionShape::MakeSphere(static_cast<float>(Radius)), true) || Hit.Time >= BestFraction) return false;
        BestFraction = Hit.Time;
        Contact = Hit.ImpactPoint;
        return true;
    }

    bool SweepStatic(UStaticMeshComponent& Component) const
    {
        const UStaticMesh* Mesh = Component.GetStaticMesh();
        const FStaticMeshRenderData* RenderData = Mesh ? Mesh->GetRenderData() : nullptr;
        const FStaticMeshLODResources* LOD = RenderData ? RenderData->GetCurrentFirstLOD(0) : nullptr;
        const FIndexArrayView Indices = LOD ? LOD->IndexBuffer.GetArrayView() : FIndexArrayView();
        if (!LOD || Indices.Num() == 0 || !LOD->VertexBuffers.PositionVertexBuffer.GetVertexData() ||
            (!GIsEditor && !LOD->IndexBuffer.GetAllowCPUAccess())) return SweepComplexBody(Component);
        const FPositionVertexBuffer& Vertices = LOD->VertexBuffers.PositionVertexBuffer;
        const FTransform& MeshToWorld = Component.GetComponentTransform();
        const FBox LocalBounds = Bounds.InverseTransformBy(MeshToWorld);
        bool bHit = false;
        for (const FStaticMeshSection& Section : LOD->Sections)
        {
            bHit |= SweepSection(Section.FirstIndex, Section.NumTriangles, Indices.Num(), Vertices.GetNumVertices(),
                [&Indices](uint32 Index) { return Indices[Index]; },
                [&Vertices](uint32 Index) { return Vertices.VertexPosition(Index); }, MeshToWorld, LocalBounds);
        }
        return bHit;
    }

    bool SweepSkinned(USkinnedMeshComponent& Component, TArray<FVector3f>* FrameVertices=nullptr) const
    {
        const USkinnedAsset* Asset = Component.GetSkinnedAsset();
        const FSkeletalMeshRenderData* RenderData = Asset ? Asset->GetResourceForRendering() : nullptr;
        if (!RenderData) return false;
        const int32 LODIndex = FMath::Max<int32>(Component.GetPredictedLODLevel(),
            FMath::Max(RenderData->CurrentFirstLODIdx, RenderData->PendingFirstLODIdx));
        if (!RenderData->LODRenderData.IsValidIndex(LODIndex)) return false;
        const FSkeletalMeshLODRenderData& LOD = RenderData->LODRenderData[LODIndex];
        const FRawStaticIndexBuffer16or32Interface* Indices = LOD.MultiSizeIndexContainer.GetIndexBuffer();
        const FSkinWeightVertexBuffer* Weights = Component.GetSkinWeightBuffer(LODIndex);
        const bool bHasCpuPoseData = Indices && Indices->Num() > 0 && Indices->GetResourceDataSize() > 0 &&
            LOD.StaticVertexBuffers.PositionVertexBuffer.GetVertexData() && Weights && Weights->GetNumVertices() >= LOD.GetNumVertices() &&
            Weights->GetDataVertexBuffer()->GetWeightData() && (!Weights->GetVariableBonesPerVertex() ||
                Weights->GetLookupVertexBuffer()->GetLookupData()) && !Component.GetBaseComponent()->GetComponentSpaceTransforms().IsEmpty();
        if (!bHasCpuPoseData)
        {
            // UE's skeletal component sweep otherwise accepts ordinary physics-asset bodies.
            const USkeletalMeshComponent* Skeletal = Cast<USkeletalMeshComponent>(&Component);
            return Skeletal && Skeletal->bEnablePerPolyCollision && SweepComplexBody(Component);
        }

        TArray<FVector3f> Scratch;
        TArray<FVector3f>& Vertices=FrameVertices ? *FrameVertices : Scratch;
        if (Vertices.IsEmpty())
        {
            TArray<FMatrix44f> Pose;
            Component.GetCurrentRefToLocalMatrices(Pose, LODIndex);
            if (Pose.IsEmpty()) return false;
            USkinnedMeshComponent::ComputeSkinnedPositions(&Component, Vertices, Pose, LOD, *Weights);
        }
        const FTransform& MeshToWorld = Component.GetComponentTransform();
        const FBox LocalBounds = Bounds.InverseTransformBy(MeshToWorld);
        const FSkeletalMeshLODInfo* LODInfo = Asset->GetLODInfo(LODIndex);
        bool bHit = false;
        for (int32 SectionIndex = 0; SectionIndex < LOD.RenderSections.Num(); ++SectionIndex)
        {
            const FSkelMeshRenderSection& Section = LOD.RenderSections[SectionIndex];
            if (!Section.IsValid()) continue;
            int32 MaterialIndex = Section.MaterialIndex;
            if (LODInfo && LODInfo->LODMaterialMap.IsValidIndex(SectionIndex) &&
                Asset->IsValidMaterialIndex(LODInfo->LODMaterialMap[SectionIndex]))
            {
                MaterialIndex = LODInfo->LODMaterialMap[SectionIndex];
            }
            if (!Component.IsMaterialSectionShown(MaterialIndex, LODIndex)) continue;
            bHit |= SweepSection(Section.BaseIndex, Section.NumTriangles, Indices->Num(), Vertices.Num(),
                [Indices](uint32 Index) { return Indices->Get(Index); },
                [&Vertices](uint32 Index) { return Vertices[Index]; }, MeshToWorld, LocalBounds);
        }
        return bHit;
    }
};

const UMeshComponent* SweepVisibleBoss(AActor* Boss, const FVector& From, const FVector& To, double Radius,
    double& BestFraction, FVector& Contact)
{
    if (!IsValid(Boss) || Boss->IsHidden()) return nullptr;
    FBox Broadphase(ForceInit);
    Broadphase += From;
    Broadphase += To;
    const FBossSurfaceSweep Sweep{From, To, Radius, Broadphase.ExpandBy(Radius), BestFraction, Contact};

    const UMeshComponent* HitComponent = nullptr;
    for (UMeshComponent* Component : TInlineComponentArray<UMeshComponent*>(Boss))
    {
        if (!Component->IsRegistered() || !Component->IsVisible() || Component->bHiddenInGame ||
            !Sweep.Bounds.Intersect(Component->Bounds.GetBox())) continue;
        if (UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Component))
        {
            if (Sweep.SweepStatic(*Static)) HitComponent = Static;
        }
        else if (USkinnedMeshComponent* Skinned = Cast<USkinnedMeshComponent>(Component))
        {
            if (Sweep.SweepSkinned(*Skinned)) HitComponent = Skinned;
        }
    }
    return HitComponent;
}
}

void AJXWallConcert::ResetProjectiles()
{
    bDesktopSpaceGuardHeld=bGuardPoseRaised=false;
    ClearOutgoingShots();
    ResetPlayerPresentation();
    bIncomingThreat = bIncomingBlockedAtCue = bReached = bInboundStruck = bOutboundStruck = false;
    bTutorialWallMarked = false;
    TutorialWallPoint = IncomingStop = IncomingWaypoint = FVector::ZeroVector;
    IncomingWaypointAlpha = 0.;
    ScoredShotNotes.Reset();
    ShotImpactTime = -100.;
    DissolveTime = -10.;
    if (InBall) InBall->SetVisibility(false);
    if (ImpactFlash) ImpactFlash->SetVisibility(false);
    if (ContactFlash) ContactFlash->SetVisibility(false);
}

void AJXWallConcert::ShowProjectileContact(const FVector& Point, const FVector& Direction)
{
    ContactTime = (State == EState::Results || State == EState::Practice) ? GetWorld()->GetTimeSeconds() : Playhead;
    ContactFlash->SetWorldLocation(Point - Direction.GetSafeNormal() * 2.);
    ContactFlash->SetWorldScale3D(FVector(.34));
    ContactFlash->SetVisibility(true);
}

bool AJXWallConcert::FireInDirection(FVector WorldDirection)
{
    return FireFromHandInDirection(WorldDirection,false);
}

bool AJXWallConcert::FireFromHandInDirection(FVector WorldDirection,bool bLeftHand)
{
    return FireShotAt(Playhead,WorldDirection,-1.,bLeftHand?0:1);
}

void AJXWallConcert::ClearOutgoingShots()
{
    if(ThunderGlove) ThunderGlove->ClearFlights();
    if(FireGlove) FireGlove->ClearFlights();
    ClearGuardRipples();
    for(const FOutgoingShot& Shot:OutgoingShots)
    {
        if(AFistWave* WaveVisual=Shot.FlightVisual.Get()) WaveVisual->Destroy();
        if(AJXWaterBolt* Tide=Shot.WaterFlight.Get()) Tide->ClearWater();
    }
    OutgoingShots.Reset();
    NextShotOrder=0;
    bShotActive=false;
}

bool AJXWallConcert::FireShotAt(double Stamp,const FVector& Direction,double RawStamp,int32 Hand)
{
    if(WristCapturesInput() || (State==EState::Practice&&!PracticeAllowsPunch()))return false;
    const bool bExploring = State == EState::Results || State == EState::Practice;
    if((State!=EState::Playing && !bExploring) || Hand<0 || Hand>=2 || !Room ||
        !FMath::IsFinite(Stamp) || Direction.ContainsNaN()) return false;
    if(!bExploring && AstralFinalPhase!=EAstralFinalPhase::None)return false;
    if(bExploring) Stamp=RawStamp=GetWorld()->GetTimeSeconds();
    if(RawStamp<0.) RawStamp=Stamp;
    if(!FMath::IsFinite(RawStamp) || (!bExploring && bAudioDone && RawStamp>=Playhead)) return false;
    if(bDesktopSpaceGuardHeld || bGuardPoseRaised || (!bExploring && bGuard && AstralGuardTapEnd>=0. && RawStamp<AstralGuardTapEnd)) return false;
    FVector Forward=Direction.GetSafeNormal();
    if(Forward.IsNearlyZero() || !GetWorld()->GetFirstPlayerController()) return false;
    FVector Eye,Look;
    const FVector HandReach = ViewGuard(Eye,Look);
    PlayerPunchAge[Hand]=0.f;
    if(UsingThunder()) ThunderGlove->Discharge(Hand,GloveOrigin(Hand,HandReach),Forward);
    if (!bExploring && (TryPulseChairPunch(Stamp,Hand,Eye,Forward) || TryAstralEyePunch(Stamp,Hand,Eye,Forward)))
    {
        // These contacts bypass FOutgoingShot. Play just the expanding rings at
        // the hand without a second sweep, travelling core or impact at the enemy.
        if(WaterBoltClass)
            if(auto* Release=LaunchWaterCast(GloveOrigin(Hand,HandReach),Forward,Hand))
                Release->EndDrivenFlight();
        return true;
    }
    const bool bFixed=IsCityPrototype();
    const bool bPulseGrove=IsPulseGroveStage();
    const bool bAstralOpening = HasManualBreachOpening() && (!bAstralBossReady || IsAstralApproachDefenseOnly());
    const bool bPulseOpening = bPulseGrove && !IsBreachBossCombatOpen();
    int32 Slot=OutgoingShots.IndexOfByPredicate([](const FOutgoingShot& Item){return !Item.bActive;});
    if(Slot==INDEX_NONE) Slot=OutgoingShots.AddDefaulted();
    FOutgoingShot& Shot=OutgoingShots[Slot];

    FVector SpawnPoint=HandReach;
    if(bFixed || bPulseGrove || bExploring)
    {
        const FVector Side=FVector::CrossProduct(FVector::UpVector,Look).GetSafeNormal();
        SpawnPoint+=Side*(Hand==0?-8.:8.)-FVector::UpVector*7.;
    }
    int32 Wall;
    FVector Contact;
    float Fraction;
    if(Room->SweepStructure(Eye,SpawnPoint,BallRadiusCm,Wall,Contact,Fraction))
        SpawnPoint=FMath::Lerp(Eye,SpawnPoint,FMath::Max(0.,double(Fraction)-.2/FVector::Dist(Eye,SpawnPoint)));

    double Speed=FMath::Max(100.,double(PlayerShotSpeedCmPerSecond));
    double Range=FMath::Max(1.,double(PlayerShotRangeCm));
    if (bExploring)
    {
        // A punch from one side of a larger measured room can reach the opposite wall.
        Range = FMath::Max(Range, 2. * Room->HalfSizeCm.Size() + Room->HeightCm);
    }
    else if ((bAstralOpening && !bAstralBossReady) || bPulseOpening)
    {
        // Keep the air punch readable near the player. The long-range boss
        // speed would remove it from the opening view in a few frames.
        Speed = FMath::Min(Speed, 2600.);
        Range = Room->MeasuredFaces ? FMath::Max(Range, 2.*Room->HalfSizeCm.Size()+Room->HeightCm) :
            FMath::Min(Range, 650.);
    }
    else if (const AJXCityHandPhase* Phase = CityHandPhase.Get();
        Muzzle && Phase && Phase->HasMagePresentation() && IsBreachBossCombatOpen())
    {
        const double DistanceToBoss = FVector::Dist(SpawnPoint, Muzzle->GetComponentLocation());
        // The farther City route still leaves time for contact inside the authored punch window.
        Speed = FMath::Max(Speed, DistanceToBoss / .22);
        Range = FMath::Max(Range, DistanceToBoss + 450.);
    }
    else if (GetAstralBoss() || (bPulseGrove && Muzzle))
    {
        const FVector BossTarget=bPulseGrove?Muzzle->GetComponentLocation():AstralChestLocation();
        const double DistanceToBoss=FVector::Dist(SpawnPoint,BossTarget);
        // Preserve the counter timing window at arena distances. Direction and wall/body sweeps stay physical.
        Speed=FMath::Max(Speed,DistanceToBoss/.145);
        Range=FMath::Max(Range,DistanceToBoss+450.);
    }
    Shot.Position=Shot.From=SpawnPoint;
    Shot.To=SpawnPoint+Forward*Range;
    Shot.Spawn=bExploring ? Stamp : FMath::Min(Playhead,RawStamp);
    Shot.Duration=Range/Speed;
    Shot.Raw=RawStamp;
    Shot.Calibrated=Stamp;
    Shot.Order=NextShotOrder++;
    Shot.Hand=Hand;
    Shot.Cue=INDEX_NONE;
    Shot.bOnBeat=Shot.bPerfect=Shot.bPlayedPunchSound=false;
    Shot.bActive=bShotActive=true;
    bOutboundStruck=false;

    if(bExploring)
    {
        SpawnPlayerFlight(Shot,Forward);
        if(State==EState::Practice) PracticePunch(Hand,Forward);
        return true;
    }

    const FJXPunchTiming Timing = GetPunchTiming();
    const double EarlySearch = Timing.Early + FJXPunchTiming::Tolerance;
    const double LateSearch = Timing.Late + FJXPunchTiming::Tolerance;
    double Closest=TNumericLimits<double>::Max();
    int32 BestClaim=MAX_int32;
    const auto JudgeInput=[&](int32 CueIndex,double Reference,const FBreachVolley* Volley)
    {
        const FNote& Note=Notes[CueIndex];
        const double Error=Stamp-Reference;
        const EJXPunchGrade Grade = Timing.Grade(Error);
        if(Grade==EJXPunchGrade::Miss)return;
        const double Distance=FMath::Abs(Error);
        int32 Claim=0;
        if(Volley && !Volley->bGuardCounterCore && (bPulseGrove ||
            (ManualBeats.IsValidIndex(Note.ManualBeat) && ManualBeats[Note.ManualBeat].Lane==1)))
        {
            if(ScoredShotNotes.Contains(CueIndex))return;
            uint8 Hands=Volley->CityCoreScoredHands;
            for(const FOutgoingShot& Pending:OutgoingShots)
                if(&Pending!=&Shot && Pending.bActive && Pending.bOnBeat && Pending.Cue==CueIndex)
                    Hands|=static_cast<uint8>(1u<<Pending.Hand);
            if (Hands!=0)
            {
                // In Astral a pending opposite hand may still be in flight. Let the
                // nearer beat win against a fresh single in the overlapping early window.
                const bool bOtherHand=(bPulseGrove?Note.HasHeavyProjectile():Note.ManualResponseBeat!=INDEX_NONE) && !(Hands&(1u<<Hand));
                Claim = bOtherHand ? (UsesGuardTap() ? 0 : 1) : 2;
            }
        }
        if(Claim>BestClaim || (Claim==BestClaim && Distance>=Closest))return;
        BestClaim=Claim;
        Closest=Distance;
        Shot.Cue=CueIndex;
        Shot.bOnBeat=true;
        Shot.bPerfect=Grade==EJXPunchGrade::Perfect;
    };
#if PLATFORM_ANDROID
    // A second hand may legitimately arrive beyond the single-note late
    // window. Bind that input to one unfinished pair, before searching singles.
    if(!bAstralOpening && !bPulseOpening)
    {
        for(const FBreachVolley& Pair:BreachVolleys)
        {
            if(!JXXRInteraction::CanFinishPair(Pair.CityCoreHands,Hand,Pair.FirstPairInput,Stamp) ||
                !CanPreviewPunch(Pair) || !IsHeavyTransferCue(Pair) ||
                RawStamp>=BreachAttackEnd(Pair) || (Pair.CityCoreScoredHands&(1u<<Hand))) continue;
            if(OutgoingShots.ContainsByPredicate([&](const FOutgoingShot& Pending){
                return &Pending!=&Shot && Pending.bActive && Pending.bOnBeat && Pending.Cue==Pair.Cue && Pending.Hand==Hand;
            })) continue;
            const double Error=Stamp-Notes[Pair.Cue].Time;
            // A distinct, closer beat in its perfect window wins over a stale pair.
            if(Notes.IsValidIndex(Pair.Cue+1) && Notes[Pair.Cue+1].Attack &&
                FMath::Abs(Stamp-Notes[Pair.Cue+1].Time)<FMath::Min(Timing.Perfect,FMath::Abs(Error))) continue;
            BestClaim=-1;
            Shot.Cue=Pair.Cue;
            Shot.bOnBeat=true;
            Shot.bPerfect=Timing.Grade(Error)==EJXPunchGrade::Perfect;
            break;
        }
    }
#endif
    for(int32 I=Algo::LowerBoundBy(Notes,Stamp-LateSearch,&FNote::Time);
        !bAstralOpening && !bPulseOpening && Notes.IsValidIndex(I) && Notes[I].Time<=Stamp+EarlySearch;++I)
    {
        const FNote& Note=Notes[I];
        if(!Note.Attack || (bFixed && Note.bHeavyOnly) || !AllowsAstralBossPunch(I)) continue;
        const FBreachVolley* Volley=nullptr;
        if(bPulseGrove || (bFixed && ManualBeats.IsValidIndex(Note.ManualBeat)))
        {
            Volley=BreachVolleys.FindByPredicate([I](const FBreachVolley& Item)
                {return Item.Cue==I && !Item.bGuardCounterCore;});
            if(!Volley || RawStamp>=BreachAttackEnd(*Volley) || !CanPreviewPunch(*Volley))continue;
        }
        JudgeInput(I,Note.Time,Volley);
    }
    for(const FBreachVolley& Volley:BreachVolleys)
        if(!bAstralOpening && !bPulseOpening && (bFixed || bPulseGrove) && Volley.bGuardCounterCore && !Volley.bResolved && !Volley.bInterrupted &&
            Volley.Cue==BreachCoreCue && Notes.IsValidIndex(Volley.Cue) && RawStamp>=Volley.Warning && RawStamp<Volley.Fire)
            JudgeInput(Volley.Cue,FixedSinglePunchTime(Volley),&Volley);

#if PLATFORM_ANDROID
    // An authored closing note may sit after generated response entries.
    // Check the current active cue directly if the range scan did not bind it.
    if(!Shot.bOnBeat && !bAstralOpening && !bPulseOpening && (bFixed || bPulseGrove) && Notes.IsValidIndex(BreachCoreCue))
        for(const FBreachVolley& Active:BreachVolleys)
            if(Active.Cue==BreachCoreCue && !Active.bGuardCounterCore && RawStamp>=Active.Warning &&
                RawStamp<BreachAttackEnd(Active) && CanPreviewPunch(Active))
                JudgeInput(Active.Cue,Notes[Active.Cue].Time,&Active);
    // Input is head-directed on device. Guide only an already graded attack
    // toward the same animated torso used by the HUD, before spawning its FX.
    if (Shot.bOnBeat && IsBreachBossCombatOpen() && IsValid(Boss) && !Boss->IsHidden())
    {
        const USkeletalMeshComponent* Mesh=bPulseGrove?
            Boss->FindComponentByClass<USkeletalMeshComponent>():CityMageBody.Get();
        const FName Torso=bPulseGrove?TEXT("spine_02"):TEXT("Chest");
        if (GetAstralBoss() || (Mesh && Mesh->IsRegistered() && Mesh->IsVisible()))
        {
            const FVector Target=GetAstralBoss()?AstralChestLocation():
                Mesh->DoesSocketExist(Torso)?Mesh->GetSocketLocation(Torso):Mesh->Bounds.Origin;
            // Accept either the animated body or the matching visible beat core.
            // Keep the shot in the physical collision path, even on assisted hits.
            const FVector ContactPoint=ChargeCore && ChargeCore->IsVisible() && BreachCoreCue==Shot.Cue ?
                ChargeCore->GetComponentLocation() : Target;
            if (JXXRInteraction::AcceptsBossAim(Forward,Target-Eye,ContactPoint-Eye))
            {
                Forward=(ContactPoint-SpawnPoint).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER,Forward);
                // A valid follow-up must have time to reach the moving target.
                // On dense charts shorten only the flight, never move a note.
                for(const FBreachVolley& Active:BreachVolleys)
                {
                    if(Active.Cue!=Shot.Cue || Active.bGuardCounterCore || !Active.CityCoreHands ||
                        !IsHeavyTransferCue(Active) || !CanPreviewPunch(Active)) continue;
                    const double Available=FMath::Max(.012,BreachAttackEnd(Active)-Shot.Spawn-.012);
                    const double Distance=FVector::Distance(SpawnPoint,ContactPoint);
                    if(Distance>1.) Shot.Duration=FMath::Min(Shot.Duration,Available*Range/Distance);
                    break;
                }
            }
            Shot.To=SpawnPoint+Forward*Range;
        }
    }
#endif
    SpawnPlayerFlight(Shot,Forward);
    const FString Cue=Notes.IsValidIndex(Shot.Cue)?Notes[Shot.Cue].Id.ToString():TEXT("none");
    if(bFixed || bPulseGrove)
    {
        // All three songs know the punch grade on input. Physical contact
        // still decides scoring, interrupts, impact effects and the finale.
        if(Shot.bOnBeat && IsBreachBossCombatOpen())
        {
            PlayPunchHitSound(Shot.bPerfect,RawStamp);
            Shot.bPlayedPunchSound=true;
        }
        if (!FireGlove && !Shot.bThunderFlight && !Shot.WaterFlight.IsValid() && !Shot.FlightVisual.IsValid())
            PlayCityFistEffect(Hand==0,GloveOrigin(Hand,SpawnPoint),Forward);
        UE_LOG(LogTemp,Display,TEXT("%s shot run=%u hand=%d cue=%s raw=%.6f calibrated=%.6f spawn=%.6f slot=%d from=%s dir=%s"),
            bPulseGrove?TEXT("JX_PULSE"):TEXT("JX_CITY"),PlaybackRun,Hand,*Cue,RawStamp,Stamp,Shot.Spawn,Slot,*SpawnPoint.ToString(),*Forward.ToString());
    }
    else
    {
        const double Target=Notes.IsValidIndex(Shot.Cue)?Notes[Shot.Cue].Time:-1.;
        UE_LOG(LogTemp,Display,TEXT("JX_V70 shot run=%u cue=%s raw=%.6f calibrated=%.6f target=%.6f error=%.6f spawn=%.6f slot=%d frame=%.6f beat=%d perfect=%d from=%s dir=%s"),
            PlaybackRun,*Cue,RawStamp,Stamp,Target,Shot.bOnBeat?Stamp-Target:0.,Shot.Spawn,Slot,FrameSongTime,Shot.bOnBeat,Shot.bPerfect,*SpawnPoint.ToString(),*Forward.ToString());
    }
    return true;
}

bool AJXWallConcert::IsLastScoredPunch(int32 Cue) const
{
    return ScoredShotNotes.Contains(Cue) && IsLastBreachEvent(Cue);
}

bool AJXWallConcert::IsLastBreachEvent(int32 Cue) const
{
    // City appends its entrance guard out of time order. Compare song times, not indices.
    if (!Notes.IsValidIndex(Cue)) return false;
    const FNote& Hit = Notes[Cue];
    return !Notes.ContainsByPredicate([&Hit](const FNote& Note) { return Note.Time > Hit.Time; }) &&
        !BreachVolleys.ContainsByPredicate([](const FBreachVolley& Volley)
        { return !Volley.bResolved && !Volley.bInterrupted && !Volley.bStopped; });
}

void AJXWallConcert::TickOutgoing(double VisualTime)
{
    const bool bExploring = State == EState::Results || State == EState::Practice;
    if(ContactFlash->IsVisible())
    {
        const double Fade=FMath::Clamp(((bExploring ? VisualTime : Playhead)-ContactTime)/.23,0.,1.);
        ContactFlash->SetWorldScale3D(FVector(.34*(1.-Fade)));
        if(Fade>=1.)ContactFlash->SetVisibility(false);
    }
    if(ImpactFlash->IsVisible())
    {
        const double T=FMath::Clamp((VisualTime-ShotImpactTime)/.19,0.,1.);
        ImpactFlash->SetWorldScale3D(FVector(.55*(1.-T)));
        if(T>=1.) ImpactFlash->SetVisibility(false);
    }
    UpdateGuardRipples(VisualTime);
    if (PulseWard && PulseCombatReady())
        PulseWard->Update(VisualTime,PulseChairs->Hub->GetComponentLocation(),PulseOptics.Get());
    if(!bShotActive) return;
    const bool bFixed=IsCityPrototype();
    const bool bCity=bFixed && Song==0;
    const bool bBreach=IsBreachBattle();
    const bool bAstral=GetAstralBoss()!=nullptr;
    const bool bPulseGrove=IsPulseGroveStage();
    struct FContact
    {
        int32 Slot=INDEX_NONE,Wall=INDEX_NONE;
        double Time=TNumericLimits<double>::Max();
        FVector Previous=FVector::ZeroVector,End=FVector::ZeroVector,Center=FVector::ZeroVector,Point=FVector::ZeroVector;
        const UMeshComponent* Surface=nullptr;
        bool bBoss=false;
        bool bBodyContact=false;
        bool bMageVisualOnly=false;
        bool bWardContact=false;
        FAstralGuardHit GuardHit;
    };

    const auto Advance=[&](const FOutgoingShot& Shot)
    {
        return FMath::Lerp(Shot.From,Shot.To,FMath::Clamp((VisualTime-Shot.Spawn)/Shot.Duration,0.,1.));
    };
    // Rechecks after another projectile resolves can change the active cue,
    // but the mage mesh, its pose and each flight are fixed for this tick.
    struct FMageSweep
    {
        int32 Slot;
        double Fraction;
        FVector Point;
    };
    TArray<FMageSweep,TInlineAllocator<2>> MageSweeps;
    TArray<FVector3f> MageVertices;
    const auto FindContact=[&](int32 Slot)
    {
        FContact Hit;
        const FOutgoingShot& Shot=OutgoingShots[Slot];
        if(!Shot.bActive) return Hit;
        Hit.Previous=Shot.Position;
        Hit.End=Advance(Shot);
        if(FVector::DotProduct(Hit.End-Hit.Previous,Shot.To-Shot.From)<=UE_DOUBLE_SMALL_NUMBER) return Hit;

        float WallFraction=1.f;
        FVector WallPoint;
        const bool bWall=Room->SweepStructure(Hit.Previous,Hit.End,BallRadiusCm,Hit.Wall,WallPoint,WallFraction);
        double BossFraction=bWall?WallFraction:2.;
        FVector BossPoint;
        const FBreachVolley* Charge=bExploring ? nullptr : BreachVolleys.FindByPredicate([&](const FBreachVolley& Volley)
        {
            return Volley.Cue==BreachCoreCue && !Volley.bLaunched &&
                !Volley.bInterrupted && !Volley.bResolved;
        });
        const bool bExposed=(bFixed || bPulseGrove) && Charge && ChargeCore->IsVisible();
        // Only a fist already bound at launch can follow its scored twin.
        // ScoredShotNotes prevents newly launched fists from claiming the beat.
        const bool bFollowup=bCity && Shot.bOnBeat && ScoredShotNotes.Contains(Shot.Cue);
        const UMeshComponent* Surface=nullptr;
        bool bBodyContact=false;
        if(!bExploring && IsBreachBossCombatOpen() &&
            (bAstral || (IsValid(Boss) && !Boss->IsHidden())))
        {
            FBox Bounds(ForceInit);
            Bounds+=Hit.Previous;
            Bounds+=Hit.End;
            const FBossSurfaceSweep Sweep{Hit.Previous,Hit.End,BallRadiusCm,Bounds.ExpandBy(BallRadiusCm),BossFraction,BossPoint};
            const auto Test=[&](UStaticMeshComponent* Candidate)
            {
                if(Candidate->IsVisible() && Sweep.Bounds.Intersect(Candidate->Bounds.GetBox()) && Sweep.SweepStatic(*Candidate))
                    Surface=Candidate;
            };
            if (bPulseGrove && !Shot.bOnBeat && PulseWard)
            {
                // Only the off-beat flight meets this shell. Keep the earlier
                // wall fraction as the limit and defer effects until selection.
                if (PulseWard->Sweep(Hit.Previous,Hit.End,BallRadiusCm,BossFraction,BossPoint))
                {
                    Surface=PulseWard->Shell.Get();
                    Hit.bWardContact=true;
                }
            }
            else if(bAstral)
            {
                const bool bGuarded=!Shot.bOnBeat && AstralFinalPhase==EAstralFinalPhase::None;
                if(bExposed && Shot.bOnBeat && AstralFinalPhase==EAstralFinalPhase::None)
                    Test(ChargeCore);
                FAstralGuardHit BodyHit;
                BodyHit.Fraction=BossFraction;
                if(AstralBodyContact(Hit.Previous,Hit.End,BallRadiusCm,BodyHit))
                {
                    BossFraction=BodyHit.Fraction;
                    BossPoint=BodyHit.Point;
                    Surface=nullptr;
                    if(bGuarded) Hit.GuardHit=BodyHit;
                    else bBodyContact=true;
                }
            }
            else if(bExposed || bFollowup)
            {
                if (bExposed) Test(ChargeCore);
                else Test(BreachShield);
                if(bPulseGrove)
                    if(const UMeshComponent* BodySurface=SweepVisibleBoss(Boss,Hit.Previous,Hit.End,BallRadiusCm,BossFraction,BossPoint))
                        Surface=BodySurface;
                const FVector CorePoint=ChargeCore->GetComponentLocation();
                const FVector Face=(CorePoint-BreachBodyAnchor()).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER,RoomFrame.GetUnitAxis(EAxis::X));
                const FTransform BodyFrame(FRotationMatrix::MakeFromXZ(Face,FVector::UpVector).ToQuat(),CorePoint);
                const FVector Extent=BossBodyHalfExtentCm.BoundToBox(FVector(15.),FVector(300.));
                // The front of the proxy is behind the core's surface, so the sphere can earn its bonus before a body hit.
                const FBox Body(FVector(BallRadiusCm,-Extent.Y,-Extent.Z),FVector(2.*Extent.X+BallRadiusCm,Extent.Y,Extent.Z));
                FVector LocalContact,LocalNormal;
                float Fraction=1.f;
                if(FMath::LineExtentBoxIntersection(Body,BodyFrame.InverseTransformPosition(Hit.Previous),
                    BodyFrame.InverseTransformPosition(Hit.End),FVector(BallRadiusCm),LocalContact,LocalNormal,Fraction) &&
                    double(Fraction)<BossFraction-1.e-6)
                {
                    BossFraction=Fraction;
                    BossPoint=BodyFrame.TransformPosition(LocalContact-LocalNormal*BallRadiusCm);
                    Surface=nullptr;
                    bBodyContact=true;
                }
                // The rendered mage is much larger than the scoring proxy. Only
                // after an unobstructed flight ends without a gameplay hit, test
                // the actual posed triangles once. Never consume the cue for this.
                if (bCity && Shot.bOnBeat && (Shot.Cue == BreachCoreCue || bFollowup) && !bWall &&
                    !Surface && !bBodyContact && VisualTime >= Shot.Spawn + Shot.Duration)
                {
                    USkeletalMeshComponent* Mage = CityMageBody.Get();
                    FBox Path(ForceInit);
                    Path += Shot.From;
                    Path += Hit.End;
                    if (Mage && Mage->IsRegistered() && Mage->IsVisible() &&
                        Path.ExpandBy(BallRadiusCm).Intersect(Mage->Bounds.GetBox()))
                    {
                        FMageSweep* Cached=MageSweeps.FindByPredicate([Slot](const FMageSweep& Item)
                            {return Item.Slot==Slot;});
                        if (!Cached)
                        {
                            Cached=&MageSweeps.Add_GetRef({Slot,2.,FVector::ZeroVector});
                            const FBossSurfaceSweep Art{Shot.From,Hit.End,BallRadiusCm,
                                Path.ExpandBy(BallRadiusCm),Cached->Fraction,Cached->Point};
                            if (!Art.SweepSkinned(*Mage,&MageVertices)) Cached->Fraction=2.;
                        }
                        if (Cached->Fraction<=1.)
                        {
                            BossFraction=Cached->Fraction;
                            BossPoint=Cached->Point;
                            Hit.bMageVisualOnly = true;
                            Hit.Previous = Shot.From;
                            Surface = Mage;
                        }
                    }
                }
            }
            else
            {
                Surface=SweepVisibleBoss(Boss,Hit.Previous,Hit.End,BallRadiusCm,BossFraction,BossPoint);
                if(bBreach)
                {
                    Test(BreachShield);
                    if(!bFixed && Notes.IsValidIndex(BreachCoreCue))Test(ChargeCore);
                }
            }
            // The off-beat guard follows the scale of the displayed mage. Valid
            // rhythm shots still use the authored core and existing body contact.
            if (bCity && !Shot.bOnBeat && SweepCityMageWard(Hit.Previous, Hit.End, BallRadiusCm, BossFraction, BossPoint))
            {
                Surface = BreachShield;
                bBodyContact = false;
            }
        }

        const bool bBoss=(Surface || bBodyContact || Hit.GuardHit.Fraction<=1.) && (!bWall || BossFraction<WallFraction-1.e-6);
        if(!bBoss && !bWall) return Hit;
        Hit.Slot=Slot;
        Hit.bBoss=bBoss;
        Hit.Surface=bBoss?Surface:nullptr;
        Hit.bBodyContact=bBoss && bBodyContact;
        Hit.Point=bBoss?BossPoint:WallPoint;
        Hit.Center=FMath::Lerp(Hit.Previous,Hit.End,bBoss?BossFraction:double(WallFraction));
        Hit.Time=Shot.Spawn+Shot.Duration*FVector::Dist(Shot.From,Hit.Center)/FVector::Dist(Shot.From,Shot.To);
        return Hit;
    };

    // Re-sweep remaining flights after each physical contact: it may remove a wall or close the core.
    // Equal-time shots are applied in launch order, including after a shot slot has been reused.
    for(;;)
    {
        FContact Hit;
        for(int32 Slot=0;Slot<OutgoingShots.Num();++Slot)
        {
            const FContact Candidate=FindContact(Slot);
            if(Candidate.Slot==INDEX_NONE) continue;
            if(Hit.Slot==INDEX_NONE || Candidate.Time<Hit.Time ||
                (Candidate.Time==Hit.Time && OutgoingShots[Candidate.Slot].Order<OutgoingShots[Hit.Slot].Order))
                Hit=Candidate;
        }
        if(Hit.Slot==INDEX_NONE) break;
        FOutgoingShot& Shot=OutgoingShots[Hit.Slot];
        Shot.bActive=false;
        Shot.Position=Hit.Center;
        if(Shot.bThunderFlight && ThunderGlove)
            ThunderGlove->Advance(Shot.Order,Hit.Center,true);
        // The guard and fracture branches own their gameplay responses.
        const bool bThunderContact=Shot.bThunderFlight && UsingThunder();
        const bool bFireContact=FireGlove.IsValid();
        if(bFireContact)
        {
            FireGlove->Advance(Shot.Order,Hit.Center,true);
            const float Distance=float(FVector::Distance(Shot.From,Hit.Point));
            const bool bBlocked=Hit.bWardContact || Hit.GuardHit.Fraction<=1. || Hit.Surface==BreachShield;
            FireGlove->ImpactFlight(Hit.Point,Distance,Hit.bBoss,bBlocked);
        }
        const TWeakObjectPtr<AJXWaterBolt> WaterHit=Shot.WaterFlight;
        const bool bWaterContact=WaterHit.IsValid();
        if(AJXWaterBolt* Tide=WaterHit.Get())
        {
            Shot.WaterFlight.Reset();
            Tide->AdvanceDrivenFlight(Hit.Center,float(Hit.Time-Shot.Spawn));
            if(!Hit.bBoss)
            {
                // Structure contact always gets just the original T5.1 surface spray.
                const FVector Normal=(Hit.Center-Hit.Point).GetSafeNormal(UE_SMALL_NUMBER,(Shot.From-Shot.To).GetSafeNormal());
                const double Radius=FMath::Clamp(FVector::Distance(Shot.From,Hit.Point)*.241,22.,179.);
                Tide->SplashAt(Hit.Point,Normal,float(Radius),false);
                UE_LOG(LogTemp,Verbose,TEXT("JX_WATER splash song=%d hand=%d boss=0 at=%s normal=%s radius=%.1f"),
                    Song,Shot.Hand,*Hit.Point.ToString(),*Normal.ToString(),Radius);
            }
            else if(Hit.GuardHit.Fraction<=1. || Hit.bWardContact)
            {
                // These guards return early. Their own shields still react.
                Tide->EndDrivenFlight();
                UE_LOG(LogTemp,Verbose,TEXT("JX_WATER noHit song=%d hand=%d beat=%d guard=1"),Song,Shot.Hand,Shot.bOnBeat);
            }
        }
        if(bThunderContact)
        {
            if(Hit.bBoss)
            {
                TGuardValue<double> ContactTimeForFX(ShotImpactTime,Hit.Time);
                PlayPlayerBossImpact(Hit.Point,Hit.End-Hit.Previous);
            }
            else
            {
                // Use the full close-range hit, tangent to the surface even at grazing angles.
                const FVector Normal=(Hit.Center-Hit.Point).GetSafeNormal(UE_SMALL_NUMBER,(Hit.Previous-Hit.End).GetSafeNormal());
                SpawnPlayerImpact(FTransform(Normal.Rotation(),Hit.Point+Normal*2.,FVector(.184)),true);
            }
        }
        if(AFistWave* WaveVisual=Shot.FlightVisual.Get())
        {
            WaveVisual->AdvanceDrivenFlight(Hit.Center,float(Hit.Time-Shot.Spawn));
            WaveVisual->EndDrivenFlight();
        }
        if (bExploring)
        {
            if(State==EState::Practice && RoundFront() && Room->GetStruckShardCount()==0)
            {
                const FIntPoint Released=Room->OpenAstralBreach(Hit.Wall,Hit.Point,BreachPatrolSeed,true);
                if(Released.X+Released.Y>0)PlayWallBreakSound(Hit.Time);
                continue;
            }
            int32 Wall = Hit.Wall;
            FVector Point = Hit.Point;
            if (Room->StrikeSegment(Hit.Previous, Hit.End, BallRadiusCm, Wall, Point))
                PlayWallBreakSound(Hit.Time);
            continue;
        }
        if(Hit.GuardHit.Fraction<=1.)
        {
            // A frame hitch can sweep over the entire flight. Give the visible wave
            // its full lifetime from the frame that actually presents the contact.
            PlayGuardRipple(Hit.GuardHit,VisualTime);
            UpdateGuardRipples(VisualTime);
            continue;
        }
        ShotImpactTime=Hit.Time;
        if (Hit.bWardContact && Hit.Surface && PulseWard)
        {
            OnBreachShieldHit();
            PulseWard->Impact(Hit.Point,PulseOptics.Get());
            continue;
        }
        if(Hit.Surface || Hit.bBodyContact)
        {
            ImpactFlash->SetWorldLocation(Hit.Point);
            ImpactFlash->SetWorldScale3D(FVector(.55));
            ImpactFlash->SetVisibility(!bPulseGrove && !bThunderContact && !bWaterContact && !bFireContact);
            const int32 AttacksBefore=Attacks;
            if(bFixed)
            {
                UE_LOG(LogTemp,Display,TEXT("JX_CITY impact run=%u hand=%d contact=%.6f frame=%.6f mesh=%s at=%s"),
                    PlaybackRun,Shot.Hand,Hit.Time,VisualTime,Hit.bBodyContact?TEXT("BossBodyBounds"):*Hit.Surface->GetName(),*Hit.Point.ToString());
            }
            else
            {
                UE_LOG(LogTemp,Display,TEXT("JX_V64 shot boss surface song=%.6f note=%d at=%s mesh=%s skinned=%d"),
                    VisualTime,Shot.Cue,*Hit.Point.ToString(),Hit.Surface?*Hit.Surface->GetName():TEXT("BossBodyBounds"),
                    Hit.Surface && Hit.Surface->IsA<USkinnedMeshComponent>());
            }
            // Evaluate before OnBreachCoreHit consumes a cue. A late fist may
            // reach the next exposed core after its own window has expired.
            const bool bMageWindow = bCity && Shot.bOnBeat && Notes.IsValidIndex(Shot.Cue) &&
                (ScoredShotNotes.Contains(Shot.Cue) || BreachVolleys.ContainsByPredicate([&](const FBreachVolley& V)
                {
                    return V.Cue==Shot.Cue && !V.bInterrupted && !V.bLaunched && !V.bResolved && !V.bOpeningShot &&
                        Hit.Time>=V.Warning && Hit.Time<BreachAttackEnd(V) && (Notes[Shot.Cue].Attack || V.bGuardCounterCore);
                }));
            if(!bBreach) OnPhysicalBossHit(Shot,Shot.Cue);
            else if(bAstral && Hit.bBodyContact && !ChargeCore->IsVisible()) OnBreachShieldHit();
            else if(bPulseGrove && ChargeCore->IsVisible() && Hit.Surface!=BreachShield)
                OnBreachCoreHit(Hit.Time,Shot,Hit.Surface==ChargeCore);
            else if(Hit.bBodyContact || Hit.Surface==ChargeCore) OnBreachCoreHit(Hit.Time,Shot,!Hit.bBodyContact);
            else if(!Hit.bMageVisualOnly) OnBreachShieldHit();

            // Two fists can already be in flight when the first one spends the beat.
            // Animate each graded body/core contact once, independently of the score.
            // A blocked shot, missed beat or wall contact cannot request a mage reaction.
            const bool bScored = Attacks > AttacksBefore;
            const bool bMageHit = (bMageWindow || (bCity && bScored && Shot.bOnBeat && Notes.IsValidIndex(Shot.Cue))) &&
                (Hit.bBodyContact || Hit.Surface == ChargeCore || Hit.bMageVisualOnly);
            if(AJXWaterBolt* Tide=WaterHit.Get())
            {
                if(bMageHit || (Shot.bOnBeat && bScored))
                {
                    const FVector Normal=(Hit.Center-Hit.Point).GetSafeNormal(UE_SMALL_NUMBER,(Shot.From-Shot.To).GetSafeNormal());
                    const double Radius=FMath::Clamp(FVector::Distance(Shot.From,Hit.Point)*.085,25.,425.);
                    Tide->SplashAt(Hit.Point,Normal,float(Radius),true);
                    UE_LOG(LogTemp,Verbose,TEXT("JX_WATER splash song=%d hand=%d boss=1 at=%s normal=%s radius=%.1f"),
                        Song,Shot.Hand,*Hit.Point.ToString(),*Normal.ToString(),Radius);
                }
                else
                {
                    Tide->EndDrivenFlight();
                    UE_LOG(LogTemp,Verbose,TEXT("JX_WATER noHit song=%d hand=%d beat=%d guard=%d"),
                        Song,Shot.Hand,Shot.bOnBeat,Hit.Surface==BreachShield);
                }
            }
            if(bScored || bMageHit)
            {
                if (bPulseGrove && Shot.bOnBeat && Notes.IsValidIndex(Shot.Cue) && Shot.Cue!=Notes.Num()-1)
                    PlayPulseHit(Hit.Point,Hit.End-Hit.Previous,Hit.bBodyContact || Hit.Surface==ChargeCore);
                if (bMageHit)
                {
                    // A valid last single can touch the robe outside the scoring proxy.
                    // Start the finale on that frame without spending the cue or awarding points.
                    const FNote& Note = Notes[Shot.Cue];
                    const bool bMeshSingle = Hit.bMageVisualOnly && Note.Attack && !Note.HasHeavyProjectile();
                    if ((bScored && IsLastScoredPunch(Shot.Cue)) || (bMeshSingle && IsLastBreachEvent(Shot.Cue)))
                        StartCityMageDefeat(VisualTime);
                    if (CityMageDefeatStage == ECityMageDefeatStage::None)
                        PlayCityMageHit(VisualTime, Hit.Point, Hit.End - Hit.Previous, Note.HasHeavyProjectile());
                }
                if(!bThunderContact && !bWaterContact && !bFireContact && PlayPlayerBossImpact(Hit.Point,Hit.End-Hit.Previous))
                {
                    ImpactFlash->SetVisibility(false);
                }
            }
            else if(bCity && (!Shot.bOnBeat || Hit.Surface==BreachShield) && PlayCityMageShieldImpact(Hit.Point))
            {
                ImpactFlash->SetVisibility(false);
            }
        }
        else if(bPulseGrove && !bPulsePlayerOpened)
        {
            const FIntPoint Pieces=Room->OpenAstralBreach(Hit.Wall,Hit.Point,BreachPatrolSeed,true);
            if(Pieces.X+Pieces.Y>0)
            {
                bPulsePlayerOpened=true;
                OnPulseBreach(Hit.Time);
                // Keep the music in sync and wait for a cue that can still show its full warning.
                if(Hit.Time>0.)
                {
                    BreachPlanOrder.RemoveAll([this,&Hit](int32 Cue)
                    {
                        return BreachPlanStart(Notes[Cue]) < Hit.Time;
                    });
                }
                PlayWallBreakSound(Hit.Time);
                UE_LOG(LogTemp,Display,TEXT("JX_PULSE playerBreach run=%u time=%.6f side=%d wall=%d roof=%d planned=%d"),
                    PlaybackRun,Hit.Time,Hit.Wall,Pieces.X,Pieces.Y,BreachPlanOrder.Num());
            }
        }
        else if(bFixed)
        {
            int32 Wall=Hit.Wall;
            FVector Point=Hit.Point;
            // The opening punch owns the first break so a rear impact cannot
            // leave an isolated hole before the continuous front opening.
            const bool bBroken = HasManualBreachOpening() && !bAstralPlayerOpened
                ? OpenAstralFirstBreach(Wall,Point)
                : Room->StrikeSegment(Hit.Previous,Hit.End,BallRadiusCm,Wall,Point);
            if (bBroken) PlayWallBreakSound(Hit.Time);
            UE_LOG(LogTemp,Display,TEXT("JX_CITY shot wall run=%u hand=%d contact=%.6f side=%d points=0 at=%s"),
                PlaybackRun,Shot.Hand,Hit.Time,Wall,*Point.ToString());
        }
        else
        {
            StrikeStructure(Hit.Previous,Hit.End,true,Shot.Cue);
            UE_LOG(LogTemp,Display,TEXT("JX_V70 shot wall run=%u songTime=%.6f side=%d points=0 at=%s"),
                PlaybackRun,VisualTime,Hit.Wall,*Hit.Point.ToString());
        }
        if(State!=EState::Playing) return;
    }

    bShotActive=false;
    for(FOutgoingShot& Shot:OutgoingShots)
    {
        if(!Shot.bActive) continue;
        const FVector Position=Advance(Shot);
        // Rejoin the original path within 65 ms. No change to collision or judgement.
        const FVector VisualPosition=Position+Shot.VisualOffset*
            (1.-FMath::SmoothStep(0.,FMath::Min(.065,Shot.Duration),VisualTime-Shot.Spawn));
        if(FireGlove) FireGlove->Advance(Shot.Order,VisualPosition,VisualTime>=Shot.Spawn+Shot.Duration);
        AFistWave* WaveVisual=Shot.FlightVisual.Get();
        if(Shot.bThunderFlight && ThunderGlove)
            ThunderGlove->Advance(Shot.Order,VisualPosition,VisualTime>=Shot.Spawn+Shot.Duration);
        if(FVector::DotProduct(Position-Shot.Position,Shot.To-Shot.From)>0.)
        {
            if(bQA && !bFixed)
            {
                int32 ThroughSide;
                FVector ThroughPoint;
                if(Room->TraceWallSegment(Shot.Position,Position,ThroughSide,ThroughPoint))++QAThrough;
            }
            Shot.Position=Position;
            if(AJXWaterBolt* Tide=Shot.WaterFlight.Get())
                Tide->AdvanceDrivenFlight(VisualPosition,float(FMath::Clamp(VisualTime-Shot.Spawn,0.,Shot.Duration)));
            if(WaveVisual) WaveVisual->AdvanceDrivenFlight(VisualPosition,float(FMath::Clamp(VisualTime-Shot.Spawn,0.,Shot.Duration)));
        }
        if(VisualTime>=Shot.Spawn+Shot.Duration)
        {
            Shot.bActive=false;
            if(AJXWaterBolt* Tide=Shot.WaterFlight.Get())
            {
                Tide->EndDrivenFlight();
                Shot.WaterFlight.Reset();
            }
            if(WaveVisual)
            {
                WaveVisual->EndDrivenFlight();
            }
            if(!bExploring && bFixed)
            {
                UE_LOG(LogTemp,Display,TEXT("JX_CITY shot miss run=%u hand=%d contact=%.6f points=0"),PlaybackRun,Shot.Hand,VisualTime);
            }
            else if(!bExploring)
            {
                UE_LOG(LogTemp,Display,TEXT("JX_V70 shot miss run=%u songTime=%.6f points=0 calibrated=%.6f"),PlaybackRun,VisualTime,Shot.Calibrated);
            }
        }
        else
        {
            bShotActive=true;
        }
    }
}
