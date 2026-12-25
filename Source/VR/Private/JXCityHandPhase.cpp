#include "JXCityHandPhase.h"

#include "Animation/SkeletalMeshActor.h"
#include "BWBallEmitter.h"
#include "JXAstralOculusSwarm.h"
#include "JXFractureRoom.h"
#include "JXWallAudio.h"
#include "JXWallConcert.h"
#include "Components/AudioComponent.h"
#include "Components/LightComponentBase.h"
#include "Components/MeshComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/WidgetComponent.h"
#include "Engine/Level.h"
#include "Engine/PointLight.h"
#include "Engine/SkeletalMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Sound/SoundWave.h"

namespace
{
constexpr double CityMageHoverSeconds = 3.2;
constexpr double CityMageApproachSeconds = 3.65;
constexpr double CityMageLeaveOnsetSeconds = .38;
constexpr double CityMageLeaveEndSeconds = 2.70;
constexpr double CityMageCombatDistanceInHeights = 2.76;
constexpr double CityMageCombatNearLimitCm = 1400.;
constexpr double CityMageCombatFarLimitCm = 3300.;
constexpr double CityMagePatrolClearanceAboveLightCm = 64.;
constexpr double CityMagePatrolNearFraction = .30;
constexpr double CityMagePatrolFarFraction = .20;
constexpr double CityMagePatrolSideFraction = .32;
constexpr double CityMagePatrolRiseCm = 330.;
constexpr double CityMageApproachPeriod = 5.0;
constexpr double CityMagePatrolResumeSeconds = .18;
constexpr double CityMagePatrolBrakeSeconds = .13;
constexpr double CityLegacyBossTravelStart = .18;
const FName CityOpeningOpacity(TEXT("CityOpeningOpacity"));

double HeavySetDownProgress(double Alpha)
{
    // Ramp into cruise, accelerate into the last quarter, then brake over the final 135 ms of a 3 s move.
    struct FSpeedKey { double Time; double Speed; };
    constexpr FSpeedKey Keys[] = {{0., 0.}, {.35 / 3., 1.}, {.75, 1.}, {.955, 1.45}, {1., 0.}};
    double Distance = 0.;
    double TotalDistance = 0.;
    for (int32 Index = 1; Index < UE_ARRAY_COUNT(Keys); ++Index)
    {
        const FSpeedKey& Start = Keys[Index - 1];
        const FSpeedKey& End = Keys[Index];
        const double Duration = End.Time - Start.Time;
        const double Elapsed = FMath::Clamp(Alpha - Start.Time, 0., Duration);
        const double CurrentSpeed = FMath::Lerp(Start.Speed, End.Speed, Elapsed / Duration);
        Distance += (Start.Speed + CurrentSpeed) * .5 * Elapsed;
        TotalDistance += (Start.Speed + End.Speed) * .5 * Duration;
    }
    return Distance / TotalDistance;
}

const USkeletalMeshComponent* FindCityMagePresentationMesh(const ASkeletalMeshActor* Mage, const AActor& Boss)
{
    if (!IsValid(Mage) || Boss.GetAttachParentActor() != Mage) return nullptr;
    const USkeletalMeshComponent* Mesh = Mage->GetSkeletalMeshComponent();
    return Mesh && Mesh->GetSkeletalMeshAsset() ? Mesh : nullptr;
}

APointLight* FindCityMagePatrolLight(const ULevel& Level)
{
    static const FName PatrolAnchorTag(TEXT("JX_CityMagePatrolLight"));
    // PointLight4 in the level Outliner. The object name survives cooking without editor labels.
    static const FName PointLightObjectName(TEXT("PointLight_0"));
    APointLight* DefaultLight = nullptr;
    for (AActor* Actor : Level.Actors)
    {
        APointLight* Light = Cast<APointLight>(Actor);
        if (!IsValid(Light)) continue;
        if (Light->ActorHasTag(PatrolAnchorTag)) return Light;
        if (Light->GetFName() == PointLightObjectName) DefaultLight = Light;
    }
    return DefaultLight;
}
}

AJXCityHandActor::AJXCityHandActor()
{
    Hand = CreateDefaultSubobject<UPoseableMeshComponent>(TEXT("HandMesh"));
    SetRootComponent(Hand);
    Hand->SetMobility(EComponentMobility::Movable);
    Hand->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Hand->SetGenerateOverlapEvents(false);
    Hand->SetCanEverAffectNavigation(false);
    Hand->SetCastShadow(false);
    PrimaryActorTick.bCanEverTick = false;
}

AJXCityHandPhase::AJXCityHandPhase()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("CityHandPhase")));
    PrimaryActorTick.bCanEverTick = false;
}

void AJXCityHandPhase::EndPlay(const EEndPlayReason::Type Reason)
{
    StopOpeningSounds();
    for (const FOpeningActorState& Item : OpeningActorStates)
        if (AActor* Actor = Item.Actor.Get(); Actor && Item.bRevealWithSetDown)
            Actor->SetActorHiddenInGame(Item.bWasHidden);
    Super::EndPlay(Reason);
}

ABWBallEmitter* AJXCityHandPhase::ResolveBoss(bool bWallBattle)
{
    if (IsValid(BossActor)) return BossActor;
    if (ABWBallEmitter* Existing = RuntimeMageCollision.Get()) return Existing;
    UWorld* World = GetWorld();
    if (!World || !World->IsGameWorld() || !IsValid(MageActor) || !MageCollisionClass ||
        MageActor->GetLevel() != GetLevel()) return nullptr;

    // A streamed level can be loaded but still have unregistered scene components.
    MageActor->GetRootComponent()->UpdateComponentToWorld();
    const FTransform WorldPose = MageCollisionTransform * MageActor->GetActorTransform();
    FActorSpawnParameters Params;
    Params.OverrideLevel = GetLevel();
    Params.ObjectFlags |= RF_Transient;
    Params.Name = TEXT("BP_JX_RealityEmitter_C_0");
    Params.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Required_ErrorAndReturnNull;
    Params.TransformScaleMethod = ESpawnActorScaleMethod::OverrideRootScale;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
#if WITH_EDITOR
    Params.bHideFromSceneOutliner = true;
#endif
    ABWBallEmitter* Proxy = World->SpawnActor<ABWBallEmitter>(MageCollisionClass, WorldPose, Params);
    if (!Proxy) return nullptr;

    if (!Proxy->AttachToActor(MageActor, FAttachmentTransformRules::KeepWorldTransform))
    {
        Proxy->Destroy();
        return nullptr;
    }
    Proxy->SetEmitterEnabled(false);
    Proxy->SetActorEnableCollision(false);
    if (!MageMuzzleParent.IsNone())
    {
        USceneComponent* Parent = nullptr;
        for (USceneComponent* Component : TInlineComponentArray<USceneComponent*>(Proxy))
            if (Component->GetFName() == MageMuzzleParent)
            {
                Parent = Component;
                break;
            }
        if (!Proxy->Muzzle || !Parent ||
            (!MageMuzzleSocket.IsNone() && !Parent->DoesSocketExist(MageMuzzleSocket)) ||
            !Proxy->Muzzle->AttachToComponent(Parent, FAttachmentTransformRules::KeepRelativeTransform, MageMuzzleSocket))
        {
            UE_LOG(LogTemp, Error, TEXT("JX City could not restore the collision template's muzzle attachment %s:%s."),
                *MageMuzzleParent.ToString(), *MageMuzzleSocket.ToString());
            Proxy->Destroy();
            return nullptr;
        }
        Proxy->Muzzle->SetRelativeTransform(MageMuzzleTransform);
    }
    if (bWallBattle)
    {
        Proxy->SetActorHiddenInGame(true);
        for (UMeshComponent* Mesh : TInlineComponentArray<UMeshComponent*>(Proxy))
        {
            if (Mesh->IsA<UWidgetComponent>()) continue;
            Mesh->SetRenderInMainPass(false);
            Mesh->SetRenderInDepthPass(false);
            Mesh->SetCastShadow(false);
        }
    }
    RuntimeMageCollision = Proxy;
    UE_LOG(LogTemp, Display, TEXT("JX_CITY collisionSource runtime=%s class=%s placement=%s location=%s"),
        *Proxy->GetName(), *Proxy->GetClass()->GetName(), *MageActor->GetName(), *Proxy->GetActorLocation().ToCompactString());
    return Proxy;
}

AJXAstralOculusSwarm* AJXCityHandPhase::Prepare(AActor& Boss, USceneComponent& Muzzle, int32 HandCount)
{
    ResetPhase(true);
    if (!HandMesh) return nullptr;
#if PLATFORM_ANDROID
    if(HandMesh->GetFName()==TEXT("SK_JX_HandLight") && HandMesh->GetLODNum()<3)
    {
        auto* Reduced=LoadObject<USkeletalMesh>(nullptr,TEXT("/Game/BetweenWorlds/MobileGeometry/Tempo/SK_JX_HandLight.SK_JX_HandLight"));
        if(Reduced && Reduced->GetSkeleton()==HandMesh->GetSkeleton() && Reduced->GetLODNum()==3)
        {
            for(AActor* Item:HandFormation)
                if(auto* Placed=Cast<AJXCityHandActor>(Item); IsValid(Placed) && Placed->Hand && Placed->Hand->GetSkinnedAsset()==HandMesh)
                    Placed->Hand->SetSkinnedAssetAndUpdate(Reduced);
            HandMesh=Reduced;
        }
    }
#endif
    MatchHandFormation(HandCount);
    PrepareOpeningActors(Boss);
    RuntimeBoss = &Boss;
    BossPose = Boss.GetActorTransform();
    FormationCenter = Muzzle.GetComponentLocation();
    Boss.SetActorHiddenInGame(true);
    if (const USkeletalMeshComponent* Mesh = FindCityMagePresentationMesh(MageActor, Boss))
    {
        bMagePresentation = true;
        AuthoredMagePose = Mesh->GetComponentTransform();
        const FBoxSphereBounds Bounds = Mesh->GetSkeletalMeshAsset()->GetBounds();
        MageBoundsOrigin = Bounds.Origin;
        MageBoundsHalfHeight = Bounds.BoxExtent.Z;
        MagePatrolLight = FindCityMagePatrolLight(*GetLevel());
        UE_LOG(LogTemp, Display, TEXT("JX_CITY_PHASE magePlacement location=%s rotation=%s scale=%s"),
            *AuthoredMagePose.GetLocation().ToCompactString(), *AuthoredMagePose.Rotator().ToCompactString(),
            *AuthoredMagePose.GetScale3D().ToCompactString());
        if (const APointLight* Light = MagePatrolLight.Get())
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_PHASE magePatrolLight actor=%s world=%s"),
                *Light->GetName(), *Light->GetActorLocation().ToCompactString());
    }

    for (AActor* Actor : HandFormation)
    {
        if (!IsValid(Actor)) continue;
        FHandState& State = HiddenHands.AddDefaulted_GetRef();
        State.Actor = Actor;
        State.bWasHidden = Actor->IsHidden();
        if (AJXCityHandActor* PlacedHand = Cast<AJXCityHandActor>(Actor))
        {
            UPoseableMeshComponent* Mesh = PlacedHand->Hand;
            State.Hand = Mesh;
            State.Pose = Mesh->GetComponentTransform();
            State.bWasVisible = Mesh->IsVisible();
            if (Mesh->GetSkinnedAsset() == HandMesh && State.Pose.GetScale3D().GetAbsMin() > .01)
                HandPlacements.Add({State.Pose,Mesh,PlacedHand->GameplaySizeReference});
        }
        else if (const USkeletalMeshComponent* Mesh = Actor->FindComponentByClass<USkeletalMeshComponent>();
            Mesh && Mesh->GetSkeletalMeshAsset() == HandMesh && Mesh->GetComponentScale().GetAbsMin() > .01)
            HandPlacements.Add({Mesh->GetComponentTransform(),nullptr,Mesh->GetComponentScale()});
        Actor->SetActorHiddenInGame(true);
    }

    for (AActor* Actor : RevealActors)
    {
        if (!IsValid(Actor) || Actor == &Boss || Actor == MageActor || HandFormation.Contains(Actor) ||
            Actor->FindComponentByClass<ULightComponentBase>()) continue;
        USceneComponent* Root = Actor->GetRootComponent();
        if (!Root) continue;
        FSceneActor& Item = Scenery.Add_GetRef({Actor, Actor->GetActorTransform(), Root->Mobility, Actor->IsHidden()});
        const FBox Bounds = Actor->GetComponentsBoundingBox(true);
        Item.TravelCm = Bounds.IsValid ? FMath::Clamp(Bounds.GetExtent().Z*.85,180.,780.) : 180.;
        Actor->SetActorHiddenInGame(true);
    }

    FActorSpawnParameters Spawn;
    Spawn.OverrideLevel = GetLevel();
    Spawn.ObjectFlags |= RF_Transient;
    AJXAstralOculusSwarm* Swarm = GetWorld()->SpawnActor<AJXAstralOculusSwarm>(GetActorLocation(), GetActorRotation(), Spawn);
    if (!Swarm) return nullptr;
    RuntimeSwarm = Swarm;
    UE_LOG(LogTemp,Display,TEXT("JX_CITY_PHASE prepared hands=%d scenery=%d center=%s"),
        HandPlacements.Num(), Scenery.Num(), *FormationCenter.ToString());
    return Swarm;
}

void AJXCityHandPhase::PrepareOpeningActors(const AActor& Boss)
{
    if (OpeningActors.IsEmpty() || !OpeningActorStates.IsEmpty()) return;

    GetRootComponent()->UpdateComponentToWorld();
    const FTransform PhasePose = GetActorTransform();
    const double BossFlightStart = FindCityMagePresentationMesh(MageActor, Boss)
        ? GetMageEntranceFlightStartTime()
        : FMath::Lerp(double(LastHandBeat), double(FirstBossAttack), CityLegacyBossTravelStart);
    TSet<AActor*> PreparedActors;
    int32 NumRetiringActors = 0;
    int32 NumFadeMaterials = 0;
    for (const FJXCityOpeningActor& Entry : OpeningActors)
    {
        AActor* Actor = Entry.Actor.Get();
        const double TimeOrigin = Entry.bRelativeToBossFlight ? BossFlightStart : 0.;
        const double StartSeconds = TimeOrigin + Entry.StartSeconds;
        const double EndSeconds = TimeOrigin + Entry.EndSeconds;
        if (!IsValid(Actor) || Actor == this || Actor->GetLevel() != GetLevel() || Actor == &Boss ||
            Actor == MageActor || HandFormation.Contains(Actor) || RevealActors.Contains(Actor) || PreparedActors.Contains(Actor) ||
            !Actor->GetRootComponent() || !Entry.StartPose.IsValid() || !Entry.EndPose.IsValid() ||
            !FMath::IsFinite(StartSeconds) || !FMath::IsFinite(EndSeconds) || !FMath::IsFinite(Entry.DecalFadeSeconds) ||
            Entry.StartSeconds < 0.f || EndSeconds <= StartSeconds)
        {
            UE_LOG(LogTemp, Warning, TEXT("JX_CITY_OPENING skipped invalid or already assigned actor=%s"), *GetNameSafe(Actor));
            continue;
        }

        PreparedActors.Add(Actor);
        USceneComponent* Root = Actor->GetRootComponent();
        Root->UpdateComponentToWorld();
        FOpeningActorState& Item = OpeningActorStates.AddDefaulted_GetRef();
        Item.Actor = Actor;
        Item.OriginalPose = Actor->GetActorTransform().GetRelativeTransform(PhasePose);
        Item.StartPose = Entry.StartPose;
        Item.EndPose = Entry.EndPose;
        Item.StartSeconds = StartSeconds;
        Item.EndSeconds = EndSeconds;
        Item.FadeStartSeconds = FMath::Max(0., Item.EndSeconds - FMath::Max(0.f, Entry.DecalFadeSeconds));
        Item.bRevealWithSetDown = Entry.bRevealWithSetDown;
        Item.bHeavySetDown = Entry.bHeavySetDown && !Item.bRevealWithSetDown;
        Item.bRetireAfterEnd = Entry.bRetireAfterEnd && !Item.bRevealWithSetDown;
        if (Item.bRevealWithSetDown)
        {
            Item.bWasHidden = Actor->IsHidden();
            Actor->SetActorHiddenInGame(true);
        }

        // Setting the root movable also affects all of its attached components.
        TArray<USceneComponent*> Descendants;
        Root->GetChildrenComponents(true, Descendants);
        Item.Mobilities.Add({Root, Root->Mobility});
        for (USceneComponent* Child : Descendants)
            if (IsValid(Child)) Item.Mobilities.Add({Child, Child->Mobility});
        Root->SetMobility(EComponentMobility::Movable);
        Actor->SetActorTransform(Item.StartPose * PhasePose, false, nullptr, ETeleportType::TeleportPhysics);
        if (!Item.bRetireAfterEnd) continue;
        ++NumRetiringActors;
        if (Item.FadeStartSeconds >= Item.EndSeconds) continue;

        // The baked rune layer fades on the moving mesh through a scalar parameter.
        for (UMeshComponent* Mesh : TInlineComponentArray<UMeshComponent*>(Actor))
        {
            for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
            {
                UMaterialInterface* Original = Mesh->GetMaterial(Slot);
                float Opacity = 0.f;
                if (Original && Original->GetScalarParameterValue(FMaterialParameterInfo(CityOpeningOpacity), Opacity))
                {
                    if (UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Original, Mesh))
                    {
                        Mesh->SetMaterial(Slot, Material);
                        Item.Fades.Add({Mesh, Original, Material, Slot, Opacity});
                    }
                }
            }
        }
        NumFadeMaterials += Item.Fades.Num();
    }
    PrepareOpeningSetDownSounds();
    ActiveOpeningActors = OpeningActorStates.Num();
    UE_LOG(LogTemp, Display, TEXT("JX_CITY_OPENING prepared actors=%d retiring=%d fadeMaterials=%d"),
        ActiveOpeningActors, NumRetiringActors, NumFadeMaterials);
}

void AJXCityHandPhase::SetCarHoverDeadline(const AActor* Car, double Deadline)
{
    // Only compress the runtime rise. Keep both keyed transforms and the editor timing intact for retries.
    for (FOpeningActorState& Item : OpeningActorStates)
        if (Item.Actor.Get() == Car && Deadline > Item.StartSeconds)
            Item.EndSeconds = FMath::Min(double(Item.EndSeconds), Deadline);
}

void AJXCityHandPhase::UpdateOpeningActors(double SongTime)
{
    if (!ActiveOpeningActors) return;
    const FTransform PhasePose = GetActorTransform();
    for (FOpeningActorState& Item : OpeningActorStates)
    {
        if (Item.bFinished || SongTime < Item.StartSeconds) continue;
        AActor* Actor = Item.Actor.Get();
        if (!Actor)
        {
            Item.bFinished = true;
            --ActiveOpeningActors;
            continue;
        }
#if PLATFORM_ANDROID
        // Settle background stairs once. Keep cars, fades and transition
        // pieces animated because gameplay reads their exact transforms.
        if(!Item.bRetireAfterEnd && !Item.bRevealWithSetDown && !Item.bHeavySetDown)
        {
            const auto* Prop=Cast<UStaticMeshComponent>(Actor->GetRootComponent());
            if(Prop && Prop->GetStaticMesh() && Prop->GetStaticMesh()->GetName().StartsWith(TEXT("SM_Brutalist_01_Stairs")))
            {
                Actor->SetActorTransform(Item.EndPose*PhasePose,false,nullptr,ETeleportType::TeleportPhysics);
                Item.bStarted=Item.bFinished=true;
                --ActiveOpeningActors;
                continue;
            }
        }
#endif
        const bool bStarting = !Item.bStarted;
        if (bStarting)
        {
            Item.bStarted = true;
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_OPENING start actor=%s song=%.3f scheduled=%.3f location=%s"),
                *Actor->GetName(), SongTime, Item.StartSeconds, *Actor->GetActorLocation().ToCompactString());
        }

        const double Progress = Item.bHeavySetDown || Item.bRevealWithSetDown
            ? HeavySetDownProgress((SongTime - Item.StartSeconds) / (Item.EndSeconds - Item.StartSeconds))
            : FMath::SmoothStep(Item.StartSeconds, Item.EndSeconds, SongTime);
        const bool bAtEnd = SongTime >= Item.EndSeconds;
        FTransform Pose;
        Pose.Blend(Item.StartPose, Item.EndPose, float(Progress));
        Actor->SetActorTransform((bAtEnd ? Item.EndPose : Pose) * PhasePose, false, nullptr, ETeleportType::TeleportPhysics);
        if (bStarting && Item.bRevealWithSetDown) Actor->SetActorHiddenInGame(false);
        if (SongTime >= Item.FadeStartSeconds && !Item.Fades.IsEmpty())
        {
            const float Opacity = float(1. - FMath::SmoothStep(Item.FadeStartSeconds, Item.EndSeconds, SongTime));
            for (const FOpeningFade& Fade : Item.Fades)
                if (UMaterialInstanceDynamic* Material = Fade.Material.Get())
                    Material->SetScalarParameterValue(CityOpeningOpacity, Fade.AuthoredOpacity * Opacity);
        }
        if (!bAtEnd) continue;

        Item.bFinished = true;
        --ActiveOpeningActors;
        if (Item.bRetireAfterEnd)
        {
            // Keep the level reference for retry while removing this actor's scene resources and ticks.
            Item.bWasHidden = Actor->IsHidden();
            Item.bWasTicking = Actor->IsActorTickEnabled();
            Item.bHadRegisteredComponents = Actor->HasActorRegisteredAllComponents();
            Actor->SetActorHiddenInGame(true);
            Actor->SetActorTickEnabled(false);
            Actor->UnregisterAllComponents();
        }
        else RestoreOpeningMobility(Item);
        UE_LOG(LogTemp, Display, TEXT("JX_CITY_OPENING end actor=%s song=%.3f scheduled=%.3f retired=%d location=%s"),
            *Actor->GetName(), SongTime, Item.EndSeconds, Item.bRetireAfterEnd, *Actor->GetActorLocation().ToCompactString());
    }
    UpdateOpeningSetDownSounds(SongTime);
}

void AJXCityHandPhase::PrepareOpeningSetDownSounds()
{
    for (const FOpeningActorState& Item : OpeningActorStates)
    {
        if (!Item.bHeavySetDown || OpeningSetDownGroups.ContainsByPredicate([&Item](const FOpeningSetDownGroup& Group)
            { return Group.StartSeconds == Item.StartSeconds && Group.EndSeconds == Item.EndSeconds; })) continue;
        FOpeningSetDownGroup& Group = OpeningSetDownGroups.AddDefaulted_GetRef();
        Group.StartSeconds = Item.StartSeconds;
        Group.EndSeconds = Item.EndSeconds;
    }
    if (OpeningSetDownGroups.IsEmpty()) return;
    OpeningSetDownGroups.Sort([](const FOpeningSetDownGroup& A, const FOpeningSetDownGroup& B)
    {
        return A.StartSeconds == B.StartSeconds ? A.EndSeconds < B.EndSeconds : A.StartSeconds < B.StartSeconds;
    });

    TArray<USoundWave*> MoveSounds;
    for (USoundWave* Sound : OpeningSetDownMoveSounds)
        if (IsValid(Sound)) MoveSounds.AddUnique(Sound);
    for (int32 Index = MoveSounds.Num() - 1; Index > 0; --Index)
        MoveSounds.Swap(Index, FMath::RandRange(0, Index));

    for (int32 Index = 0; Index < OpeningSetDownGroups.Num(); ++Index)
    {
        FOpeningSetDownGroup& Group = OpeningSetDownGroups[Index];
        if (MoveSounds.IsValidIndex(Index)) Group.MoveSound = MoveSounds[Index];
        if (OpeningSetDownHitSounds.IsValidIndex(Index)) Group.HitSound = OpeningSetDownHitSounds[Index].Get();
    }
    UE_LOG(LogTemp, Display, TEXT("JX_CITY_SETDOWN prepared groups=%d moveSounds=%d hitSounds=%d"),
        OpeningSetDownGroups.Num(), MoveSounds.Num(), OpeningSetDownHitSounds.Num());
}

void AJXCityHandPhase::UpdateOpeningSetDownSounds(double SongTime)
{
    for (int32 Index = 0; Index < OpeningSetDownGroups.Num(); ++Index)
    {
        FOpeningSetDownGroup& Group = OpeningSetDownGroups[Index];
        if (SongTime >= Group.EndSeconds)
        {
            if (Group.bHitPlayed) continue;
            Group.bHitPlayed = true;
            if (UAudioComponent* Audio = Group.MoveAudio.Get()) Audio->Stop();
            if (USoundWave* Sound = Group.HitSound.Get())
            {
                Group.HitAudio = UGameplayStatics::SpawnSound2D(this, Sound);
                if (Group.HitAudio.IsValid())
                    UE_LOG(LogTemp, Display, TEXT("JX_CITY_SETDOWN hit group=%d song=%.3f scheduled=%.3f sound=%s"),
                        Index + 1, SongTime, Group.EndSeconds, *Sound->GetName());
            }
        }
        else if (SongTime >= Group.StartSeconds && !Group.bMoveStarted)
        {
            Group.bMoveStarted = true;
            if (USoundWave* Sound = Group.MoveSound.Get())
            {
                const float Offset = float(SongTime - Group.StartSeconds);
                if (Offset >= Sound->GetDuration()) continue;
                Group.MoveAudio = UGameplayStatics::SpawnSound2D(this, Sound, 1.f, 1.f, Offset);
                if (Group.MoveAudio.IsValid())
                    UE_LOG(LogTemp, Display, TEXT("JX_CITY_SETDOWN move group=%d song=%.3f scheduled=%.3f sound=%s"),
                        Index + 1, SongTime, Group.StartSeconds, *Sound->GetName());
            }
        }
    }
}

void AJXCityHandPhase::SetOpeningAudioPaused(bool bPaused)
{
    for (const FOpeningSetDownGroup& Group : OpeningSetDownGroups)
    {
        if (!Group.bHitPlayed)
            if (UAudioComponent* Audio = Group.MoveAudio.Get()) Audio->SetPaused(bPaused);
        if (UAudioComponent* Audio = Group.HitAudio.Get()) Audio->SetPaused(bPaused);
    }
}

void AJXCityHandPhase::StopOpeningSounds()
{
    for (const FOpeningSetDownGroup& Group : OpeningSetDownGroups)
    {
        if (UAudioComponent* Audio = Group.MoveAudio.Get()) Audio->Stop();
        if (UAudioComponent* Audio = Group.HitAudio.Get()) Audio->Stop();
    }
    OpeningSetDownGroups.Reset();
}

void AJXCityHandPhase::RestoreOpeningMobility(const FOpeningActorState& Item)
{
    for (const FOpeningMobility& Mobility : Item.Mobilities)
        if (USceneComponent* Component = Mobility.Component.Get()) Component->SetMobility(Mobility.Value);
}

void AJXCityHandPhase::ResetOpeningActors()
{
    StopOpeningSounds();
    const FTransform PhasePose = GetActorTransform();
    for (const FOpeningActorState& Item : OpeningActorStates)
    {
        if (AActor* Actor = Item.Actor.Get())
        {
            const FTransform OriginalPose = Item.OriginalPose * PhasePose;
            if (USceneComponent* Root = Actor->GetRootComponent(); Root && !Actor->GetActorTransform().Equals(OriginalPose))
            {
                Root->SetMobility(EComponentMobility::Movable);
                Actor->SetActorTransform(OriginalPose, false, nullptr, ETeleportType::TeleportPhysics);
            }
            if (Item.bRevealWithSetDown) Actor->SetActorHiddenInGame(Item.bWasHidden);
        }
        RestoreOpeningMobility(Item);
        for (const FOpeningFade& Fade : Item.Fades)
            if (UMeshComponent* Mesh = Fade.Mesh.Get()) Mesh->SetMaterial(Fade.Slot, Fade.Original.Get());
        if (AActor* Actor = Item.Actor.Get(); Actor && Item.bFinished && Item.bRetireAfterEnd)
        {
            Actor->SetActorHiddenInGame(Item.bWasHidden);
            if (Item.bHadRegisteredComponents) Actor->RegisterAllComponents();
            Actor->SetActorTickEnabled(Item.bWasTicking);
        }
    }
    OpeningActorStates.Reset();
    ActiveOpeningActors = 0;
}

void AJXCityHandPhase::Reset()
{
    ResetPhase(false);
}

void AJXCityHandPhase::ResetPhase(bool bKeepOpeningActors)
{
    if (!bKeepOpeningActors) ResetOpeningActors();
    if (AJXAstralOculusSwarm* Swarm = RuntimeSwarm.Get())
    {
        Swarm->Reset();
        Swarm->Destroy();
    }
    RuntimeSwarm.Reset();
    for (const FHandState& Item : HiddenHands)
    {
        if (UPoseableMeshComponent* Mesh = Item.Hand.Get())
        {
            Mesh->SetWorldTransform(Item.Pose,false,nullptr,ETeleportType::TeleportPhysics);
            Mesh->SetVisibility(Item.bWasVisible);
        }
        if (AActor* Actor = Item.Actor.Get()) Actor->SetActorHiddenInGame(Item.bWasHidden);
    }
    for (const FSceneActor& Item : Scenery)
    {
        if (AActor* Actor = Item.Actor.Get())
        {
            if (!Actor->GetActorTransform().Equals(Item.Pose))
            {
                Actor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
                Actor->SetActorTransform(Item.Pose, false, nullptr, ETeleportType::TeleportPhysics);
            }
            Actor->GetRootComponent()->SetMobility(Item.Mobility);
            Actor->SetActorHiddenInGame(Item.bWasHidden);
        }
    }
    if (AActor* Boss = RuntimeBoss.Get())
    {
        Boss->SetActorTransform(BossPose, false, nullptr, ETeleportType::TeleportPhysics);
        Boss->SetActorHiddenInGame(true);
    }
    RuntimeBoss.Reset();
    HiddenHands.Reset();
    Scenery.Reset();
    HandPlacements.Reset();
    bMagePresentation = false;
    bMageArrivalLogged = false;
    MagePatrolLight.Reset();
    MageEntranceStation.Reset();
    MagePatrolTime = MagePatrolLastUpdate = -1.;
    MagePatrolResumeTime = 0.;
    bMagePatrolHeld = false;
    bBossRevealed = false;
    bEntranceComplete = false;
}

ASkeletalMeshActor* AJXCityHandPhase::GetMagePlacement() const
{
    return MageActor.Get();
}

double AJXCityHandPhase::GetMageEntranceArriveTime() const
{
    const double Interval = double(FirstBossAttack) - double(LastHandBeat);
    return double(FirstBossAttack) - FMath::Min(CityMageHoverSeconds, Interval * .40);
}

double AJXCityHandPhase::GetMageEntranceFlightStartTime() const
{
    return FMath::Max(double(LastHandBeat), GetMageEntranceArriveTime() - CityMageApproachSeconds);
}

double AJXCityHandPhase::GetMageEntranceTravelAlpha(double SongTime) const
{
    return FMath::SmoothStep(GetMageEntranceFlightStartTime(), GetMageEntranceArriveTime(), SongTime);
}

double AJXCityHandPhase::GetMageEntranceDepartureAlpha(double SongTime) const
{
    return FMath::SmoothStep(double(FirstBossAttack) + CityMageLeaveOnsetSeconds, double(FirstBossAttack) + CityMageLeaveEndSeconds, SongTime);
}

double AJXCityHandPhase::GetMageCombatDistanceCm(const FTransform& RoomTransform) const
{
    const USkeletalMeshComponent* Mesh = IsValid(MageActor) ? MageActor->GetSkeletalMeshComponent() : nullptr;
    if (!Mesh || !Mesh->GetSkeletalMeshAsset()) return 0.;
    // Planning starts before Prepare caches the streamed actors. The authored light
    // owns the station even when the artist changes the mage's scale independently.
    const APointLight* Light = MagePatrolLight.Get();
    if (!Light && !bMagePresentation && GetLevel()) Light = FindCityMagePatrolLight(*GetLevel());
    if (Light)
        return FMath::Max(0., FVector::DotProduct(Light->GetActorLocation() - RoomTransform.GetLocation(),
            RoomTransform.GetUnitAxis(EAxis::X)));
    const double Height = 2. * Mesh->GetSkeletalMeshAsset()->GetBounds().BoxExtent.Z * FMath::Abs(Mesh->GetComponentScale().Z);
    return FMath::Clamp(Height * CityMageCombatDistanceInHeights, CityMageCombatNearLimitCm, CityMageCombatFarLimitCm);
}

FVector AJXCityHandPhase::GetMagePatrolTravelBound(const FTransform& RoomTransform) const
{
    const double Depth = GetMageCombatDistanceCm(RoomTransform);
    if (Depth <= 0.) return FVector::ZeroVector;
    const double Span = FMath::Min(Depth, CityMageCombatFarLimitCm);
    return FVector(Depth + CityMagePatrolFarFraction * Span, CityMagePatrolSideFraction * Span,
        .48 * Depth + CityMagePatrolRiseCm);
}

TOptional<FVector> AJXCityHandPhase::GetMagePatrolLightLocation() const
{
    if (const APointLight* Light = MagePatrolLight.Get()) return Light->GetActorLocation();
    return {};
}

FVector AJXCityHandPhase::FitMageCombatPoint(FVector RoomPosition, const FTransform& RoomTransform) const
{
    if (!bMagePresentation) return RoomPosition;
    const FVector RoomScale = RoomTransform.GetScale3D().GetAbs().ComponentMax(FVector(.01));
    const double HalfHeight = MageBoundsHalfHeight * FMath::Abs(AuthoredMagePose.GetScale3D().Z);
    if (const TOptional<FVector> LightLocation = GetMagePatrolLightLocation(); LightLocation.IsSet())
    {
        RoomPosition = RoomTransform.InverseTransformPosition(LightLocation.GetValue() +
            FVector::UpVector * (HalfHeight + CityMagePatrolClearanceAboveLightCm));
    }
    else
    {
        RoomPosition.X = FMath::Max(RoomPosition.X, GetMageCombatDistanceCm(RoomTransform) / RoomScale.X);
    }
    RoomPosition.Z = FMath::Max(RoomPosition.Z, (HalfHeight + 92.) / RoomScale.Z);
    return RoomPosition;
}

bool AJXCityHandPhase::TryGetMageEntranceMuzzle(double SongTime, FVector& Out) const
{
    if (!MageEntranceStation.IsSet() || SongTime < GetMageEntranceFlightStartTime()) return false;
    Out = FMath::Lerp(FormationCenter, MageEntranceStation.GetValue(), GetMageEntranceTravelAlpha(SongTime));
    return true;
}

FVector AJXCityHandPhase::GetMagePatrolPoint(double SongTime, const FTransform& RoomTransform, double MinimumForward) const
{
    const FVector Station = MageEntranceStation.IsSet() ? MageEntranceStation.GetValue() : FormationCenter;
    const FVector Start = RoomTransform.InverseTransformPosition(Station);
    const FVector Scale = RoomTransform.GetScale3D().GetAbs().ComponentMax(FVector(.01));
    const double SinceFirstAttack = FMath::Max(0., SongTime - double(FirstBossAttack));
    // Only unheld patrol time advances. Pass the centre line on each approach,
    // then sweep out to alternating sides on the way back to the light.
    const double WidthCm = FMath::Clamp(Start.X * Scale.X, 0., CityMageCombatFarLimitCm);
    const double Near = FMath::Max(MinimumForward, Start.X - CityMagePatrolNearFraction * WidthCm / Scale.X);
    const double Far = FMath::Max(Near, Start.X + CityMagePatrolFarFraction * WidthCm / Scale.X);
    const double Phase = UE_DOUBLE_PI * SinceFirstAttack / CityMageApproachPeriod;
    const double Lateral = FMath::Cos(Phase);
    const double Forward = FMath::Lerp(Near, Far, FMath::Square(Lateral));
    const double Side = CityMagePatrolSideFraction * WidthCm / Scale.Y * Lateral;
    const double Rise = .5 * CityMagePatrolRiseCm / Scale.Z * (1. + FMath::Cos(2. * Phase));
    return RoomTransform.TransformPosition(FVector(Forward, Start.Y + Side, Start.Z + Rise));
}

void AJXCityHandPhase::AdvanceMagePatrol(double SongTime, double SecondsUntilHold)
{
    // Input events may update the same chart frame at an earlier timestamp.
    // Advance the flight clock only once over each portion of the song.
    const double PreviousTime = FMath::Max(MagePatrolLastUpdate, double(FirstBossAttack));
    if (SongTime < PreviousTime) return;
    if (MagePatrolLastUpdate < 0.) MagePatrolTime = FirstBossAttack;
    MagePatrolLastUpdate = SongTime;
    bMagePatrolHeld = SecondsUntilHold <= 0.;
    if (bMagePatrolHeld)
    {
        MagePatrolResumeTime = 0.;
        return;
    }

    const double Delta = SongTime - PreviousTime;
    const double PreviousResume = MagePatrolResumeTime;
    MagePatrolResumeTime = FMath::Min(PreviousResume + Delta, CityMagePatrolResumeSeconds);
    const double StartRate = FMath::SmoothStep(0., CityMagePatrolResumeSeconds, PreviousResume) *
        FMath::SmoothStep(0., CityMagePatrolBrakeSeconds, SecondsUntilHold + Delta);
    const double EndRate = FMath::SmoothStep(0., CityMagePatrolResumeSeconds, MagePatrolResumeTime) *
        FMath::SmoothStep(0., CityMagePatrolBrakeSeconds, SecondsUntilHold);
    MagePatrolTime += Delta * .5 * (StartRate + EndRate);
}

double AJXCityHandPhase::GetMagePatrolTime(double SongTime) const
{
    if (MagePatrolLastUpdate < 0. || SongTime < FirstBossAttack) return SongTime;
    // While planted, timestamped input and upcoming launches use the held point.
    // Otherwise the planner can extrapolate until the live release supplies its origin.
    return MagePatrolTime + (bMagePatrolHeld ? 0. : FMath::Max(0., SongTime - MagePatrolLastUpdate));
}

bool AJXCityHandPhase::TryGetMagePresentationTransform(double SongTime, const AActor& Boss, const USceneComponent& Muzzle, FTransform& Out) const
{
    if (!bMagePresentation) return false;
    Out = AuthoredMagePose;
    if (SongTime <= GetMageEntranceFlightStartTime() || !MageEntranceStation.IsSet()) return true;

    const double Travel = GetMageEntranceTravelAlpha(SongTime);
    // The old collision fit shrinks the proxy around its own pivot. Blend its
    // center offset out of the visible route without changing the authored art scale.
    const FVector ArtCenter = AuthoredMagePose.TransformPosition(MageBoundsOrigin);
    const FVector Center = Muzzle.GetComponentLocation() + (ArtCenter - FormationCenter) * (1. - Travel);
    const FQuat Facing = Boss.GetActorQuat();
    Out.SetRotation(Facing);
    Out.SetLocation(Center - Out.TransformVector(MageBoundsOrigin));
    return true;
}

void AJXCityHandPhase::Update(double SongTime, AActor& Boss, USceneComponent& Muzzle, FVector EntranceTarget, FVector Player)
{
    if (bEntranceComplete || SongTime < LastHandBeat) return;
    const double Duration = FirstBossAttack - LastHandBeat;
    const double Elapsed = SongTime - LastHandBeat;
    const double Phase = Elapsed / Duration;
    for (int32 Index = 0; Index < Scenery.Num(); ++Index)
    {
        FSceneActor& Item = Scenery[Index];
        AActor* Actor = Item.Actor.Get();
        if (!Actor || Item.bSettled) continue;
        const double Start = .03 + .32 * Index / FMath::Max(1, Scenery.Num() - 1);
        if (Phase < Start) continue;
        if (Actor->IsHidden()) Actor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
        const double Alpha = FMath::SmoothStep(Start,Start+.26,Phase);
        Actor->SetActorLocation(Item.Pose.GetLocation()-FVector::UpVector*Item.TravelCm*(1.-Alpha),false,nullptr,ETeleportType::TeleportPhysics);
        Actor->SetActorHiddenInGame(false);
        if (Alpha >= 1.)
        {
            Actor->GetRootComponent()->SetMobility(Item.Mobility);
            Item.bSettled = true;
        }
    }

    const double RevealStart = FMath::Min(.68,Duration*.12);
    if (Elapsed >= RevealStart && !bBossRevealed)
    {
        bBossRevealed = true;
        Boss.SetActorHiddenInGame(false);
        UE_LOG(LogTemp,Display,TEXT("JX_CITY_PHASE bossReveal song=%.3f"),SongTime);
    }
    if (bMagePresentation)
    {
        if (SongTime < GetMageEntranceFlightStartTime()) return;
        if (!MageEntranceStation.IsSet())
        {
            MageEntranceStation = EntranceTarget;
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_PHASE mageFlight song=%.3f arrive=%.3f distance=%.1f"),
                SongTime, GetMageEntranceArriveTime(), FVector::Distance(FormationCenter, EntranceTarget));
        }
        FVector Center;
        if (!TryGetMageEntranceMuzzle(SongTime, Center)) return;
        const double TurnEnd = GetMageEntranceFlightStartTime() + FMath::Min(.62, (GetMageEntranceArriveTime() - GetMageEntranceFlightStartTime()) * .40);
        const double Turn = FMath::SmoothStep(GetMageEntranceFlightStartTime(), TurnEnd, SongTime);
        const double ApproachPitch = FMath::Clamp((MageEntranceStation.GetValue() - FormationCenter).Rotation().Pitch, -36., 22.);
        const double LevelOut = FMath::SmoothStep(.62, 1., GetMageEntranceTravelAlpha(SongTime));
        const FQuat Facing = FRotator(ApproachPitch * (1. - LevelOut), (Player - Center).Rotation().Yaw, 0.).Quaternion();
        Boss.SetActorRotation(FQuat::Slerp(AuthoredMagePose.GetRotation(), Facing, Turn));
        Boss.AddActorWorldOffset(Center - Muzzle.GetComponentLocation());
        if (SongTime >= GetMageEntranceArriveTime() && !bMageArrivalLogged)
        {
            bMageArrivalLogged = true;
            UE_LOG(LogTemp, Display, TEXT("JX_CITY_PHASE mageHover song=%.3f holdUntil=%.3f position=%s"),
                SongTime, FirstBossAttack, *Center.ToCompactString());
        }
        bEntranceComplete = SongTime >= FirstBossAttack;
        return;
    }
    if (Elapsed < RevealStart) return;
    const double Forward = FMath::SmoothStep(CityLegacyBossTravelStart,1.,Phase);
    FVector Center = FMath::Lerp(FormationCenter,EntranceTarget,Forward);
    Center.Z += 870. * FMath::Sin(PI * Forward) + 22. * FMath::Sin(Elapsed * 1.8) * (1.-Forward);
    const double Scale = FMath::Lerp(.66,1.,FMath::SmoothStep(RevealStart,Duration*.31,Elapsed));
    const FQuat Facing = FRotator(0.,(Player-Center).Rotation().Yaw,0.).Quaternion();
    Boss.SetActorRotation(FQuat::Slerp(BossPose.GetRotation(),Facing,FMath::SmoothStep(.025,.46,Phase)));
    Boss.SetActorScale3D(BossPose.GetScale3D()*Scale);
    Boss.AddActorWorldOffset(Center-Muzzle.GetComponentLocation());
    bEntranceComplete = SongTime >= FirstBossAttack;
}

bool AJXWallConcert::HasManualBreachOpening() const
{
    return IsAstralPhaseRound() || CityHandPhase.IsValid();
}

bool AJXWallConcert::IsBreachBossCombatOpen() const
{
    if (IsPulseGroveStage()) return bPulsePlayerOpened && PulseCombatReady();
    return !HasManualBreachOpening() || (bAstralPlayerOpened && bAstralBossReady && !IsAstralApproachDefenseOnly());
}

FName AJXWallConcert::CityEntranceCueName()
{
    static const FName Cue(TEXT("CityBossEntrance"));
    return Cue;
}

double AJXWallConcert::OpeningFreeBreakTime() const
{
    if (const AJXCityHandPhase* Phase = CityHandPhase.Get()) return Phase->FreeBreakUntil;
    return AstralFreeBreakSeconds;
}

bool AJXWallConcert::SetCityChartTiming(const AJXCityHandPhase& Phase)
{
    // Snap the scene's float to a PCM sample once. The recorder and combat share
    // the guard beat, while guard calibration determines the later contact time.
    const double EntranceGuard=FMath::RoundToDouble((double(Phase.FirstBossAttack)+CityEntranceGuardOffset)*Track->Rate)/Track->Rate;
    const double RegularBossStart=FMath::RoundToDouble((EntranceGuard+GuardPerfectLead()+.30)*Track->Rate)/Track->Rate;
    if (!FMath::IsFinite(Phase.FreeBreakUntil) || !FMath::IsFinite(Phase.FirstHandBeat) ||
        !FMath::IsFinite(Phase.LastHandBeat) || !FMath::IsFinite(Phase.FirstBossAttack) ||
        Phase.FreeBreakUntil < 0. || Phase.FirstHandBeat < Phase.FreeBreakUntil + .25 ||
        Phase.LastHandBeat < Phase.FirstHandBeat + 3. || Phase.FirstBossAttack < Phase.LastHandBeat + 3. ||
        Track->Seconds() <= RegularBossStart)
    {
        Message = TEXT("City 的手怪与 Boss 时间轴超出曲目范围。");
        return false;
    }
    // The two scene beats have their own response windows. Their TSV mirrors never spawn extra hands.
    ChartWindow={Phase.FirstEditableHandBeat(),Phase.HandBeatCutoff(),RegularBossStart,
        FMath::RoundToInt64(double(Phase.FirstHandBeat)*Track->Rate),
        FMath::RoundToInt64(double(Phase.LastHandBeat)*Track->Rate),EntranceGuard};
    return true;
}

bool AJXWallConcert::SetupCityHandChart()
{
    const AJXCityHandPhase& Phase = *CityHandPhase.Get();
    if (!SetCityChartTiming(Phase)) return false;
    AstralTransitionTime = Phase.LastHandBeat;
    AstralEyeBeats.Reset();
    TGuardValue<bool> Partition(bPartitionCityHandChart,true);
    if (!ReadFixedChart()) return false;
    if (ManualBeats.IsEmpty())
    {
        for (const FNote& Note : Notes)
            if (Note.Attack && !Note.bHeavyOnly && ChartWindow.IsMob(Note.Time))
                AstralEyeBeats.Add({Note.Time,Note.Response>Note.Time});
        Notes.RemoveAll([this](const FNote& Note){return Note.Time<ChartWindow.BossStart;});
    }

    // The scene starts on the 1:48 marker even when the editable chart's closest
    // authored mark varies by a few samples or is assigned to the old guard lane.
    AstralEyeBeats.Insert({Phase.FirstHandBeat,false},0);
    AstralEyeBeats.Add({AstralTransitionTime,false});
    FNote Opening{};
    Opening.Id=CityEntranceCueName();
    Opening.Wall=INDEX_NONE;
    Opening.DefenseBeat=ChartWindow.EntranceGuard;
    Opening.Time=Opening.DefenseBeat+GuardPerfectLead();
    Opening.Lead=1.65;
    Notes.Add(Opening);
    ResetBreach();
    UE_LOG(LogTemp,Display,TEXT("JX_CITY_PHASE chart free=%.3f firstHand=%.3f lastHand=%.3f combatStart=%.3f firstArrival=%.3f hands=%d bossNotes=%d"),
        Phase.FreeBreakUntil,Phase.FirstHandBeat,AstralTransitionTime,Phase.FirstBossAttack,Opening.Time,AstralEyeBeats.Num(),Notes.Num());
    return true;
}

void AJXWallConcert::UpdateCityHandTransition(double SongTime)
{
    AJXCityHandPhase* Phase = CityHandPhase.Get();
    if (!Phase) return;
    Phase->UpdateOpeningActors(SongTime);
    if (!Boss || !Muzzle || SongTime < Phase->LastHandBeat || bAstralBossReady) return;
    if (!bAstralTransitionStarted)
    {
        bAstralTransitionStarted = true;
        UE_LOG(LogTemp,Display,TEXT("JX_CITY_PHASE sceneStart song=%.3f"),SongTime);
    }
    const FVector Player = BreachBodyAnchor();
    FVector EntranceTarget;
    if (Phase->HasMagePresentation())
    {
        const double HalfWidth = Room->HalfSizeCm.Y;
        const double Side = FMath::Clamp(RoomFrame.InverseTransformPosition(Player).Y, -.25 * HalfWidth, .25 * HalfWidth);
        const double Height = FMath::Min(double(DesktopEyeHeight) + 12., Room->HeightCm * .73);
        EntranceTarget = ExteriorBreachPosition(Phase->FitMageCombatPoint(
            FVector(Room->HalfSizeCm.X + 102., Side, Height), RoomFrame));
    }
    else EntranceTarget = BreachPatrolPosition(Phase->FirstBossAttack);
    Phase->Update(SongTime,*Boss,*Muzzle,EntranceTarget,Player);
    if (SongTime < Phase->FirstBossAttack) return;
    bAstralBossReady = true;
    UE_LOG(LogTemp,Display,TEXT("JX_CITY_PHASE bossCombat song=%.3f scheduled=%.3f"),SongTime,Phase->FirstBossAttack);
}
