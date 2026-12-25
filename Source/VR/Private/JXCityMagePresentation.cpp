#include "JXWallConcert.h"

#include "Algo/Count.h"
#include "JXCityTrial.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "CollisionQueryParams.h"
#include "Components/MaterialBillboardComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/WidgetComponent.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "JXCityHandPhase.h"
#include "JXCityCarThrow.h"
#include "JXWallAudio.h"
#include "Curves/CurveFloat.h"
#include "JXCityMageAnimInstance.h"
#include "JXFractureRoom.h"
#include "MageRuneWard.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RotationMatrix.h"
#include "Misc/Paths.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "UObject/UObjectGlobals.h"

namespace
{
constexpr double FlyingAttackReleasePose = .20;
constexpr double UltimateGatherPose = 1.25;
constexpr double UltimateHeldPose = 2.15;
constexpr double UltimatePushPose = 4.00;
constexpr double UltimateReleasePose = 4.333;
constexpr double UltimateReleaseLead = .22;
constexpr double UltimateFlightTransferPush = .17;
constexpr double UltimateRecoverSeconds = .62;
constexpr double UltimateInterruptSeconds = .54;
constexpr double UltimateDisperseSeconds = .32;
constexpr double HitPoseDuration = .48;
constexpr double WardPaddingCm = 13.;
constexpr double ChargedCoreRadiusCm = 43.;
// Gallery sim cache at 60 Hz: last Spirits particle at tick 350, death flare at 351.
constexpr double SpiritImpactAge = 351. / 60.;
// down_Flying hits the floor before the secondary bounce and settling poses.
constexpr double DownContactPose = .60;
const FName SpiritTargetBone(TEXT("Chest"));

enum ECityMageHitDirection : int32
{
    MageHitFront,
    MageHitStrongFront,
    MageHitBack,
    MageHitLeft,
    MageHitRight
};

FVector CityMagePalmCenter(const USkeletalMeshComponent& Body)
{
    return (Body.GetSocketLocation(TEXT("Hand_L")) + Body.GetSocketLocation(TEXT("Hand_R"))) * .5;
}

template <typename T>
T* LoadCityMageAsset(const TCHAR* Package)
{
    const FString PackageName(Package);
    const FString ObjectPath = PackageName + TEXT(".") + FPaths::GetCleanFilename(PackageName);
    return LoadObject<T>(nullptr, *ObjectPath);
}

void SetCosmeticComponentDefaults(UPrimitiveComponent& Component, USceneComponent& Parent)
{
    Component.SetupAttachment(&Parent);
    Component.SetMobility(EComponentMobility::Movable);
    Component.SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Component.SetGenerateOverlapEvents(false);
    Component.SetCanEverAffectNavigation(false);
    Component.SetCastShadow(false);
    Component.SetVisibility(false);
}

template <typename T>
void DestroyCityMageComponent(AActor& Owner, TWeakObjectPtr<T>& Component)
{
    if (T* Part = Component.Get())
    {
        Owner.RemoveInstanceComponent(Part);
        Part->DestroyComponent();
    }
    Component.Reset();
}

UNiagaraComponent* CreateCityMageFX(AActor& Owner, USceneComponent& Parent, UNiagaraSystem& System)
{
    auto* FX = NewObject<UNiagaraComponent>(&Owner, NAME_None, RF_Transient);
    SetCosmeticComponentDefaults(*FX, Parent);
    FX->SetAbsolute(true, true, true);
    FX->SetAutoActivate(false);
    FX->SetAsset(&System);
    Owner.AddInstanceComponent(FX);
    FX->RegisterComponent();
    return FX;
}

FBox MagePoseBounds(const USkeletalMeshComponent& Body)
{
    FBox Box = Body.CalcBounds(FTransform::Identity).GetBox();
    const TArray<FTransform>& Bones = Body.GetComponentSpaceTransforms();
    for (int32 BoneIndex = 1; BoneIndex < Bones.Num(); ++BoneIndex)
        Box += Bones[BoneIndex].GetTranslation();
    if (!Box.IsValid && Body.GetSkeletalMeshAsset()) Box = Body.GetSkeletalMeshAsset()->GetBounds().GetBox();
    return Box;
}

}

double JXCarThrow::SurfaceHeight(const ULevel* Level, const FVector& Position, double FallbackZ)
{
    if (!Level) return FallbackZ;
    double BestZ = -TNumericLimits<double>::Max();
    static const FName LandingSurface(TEXT("JX_CityLandingSurface"));
    const FVector Bottom(Position.X, Position.Y, FallbackZ - 10000.);
    for (const AActor* Actor : Level->Actors)
    {
        if (!IsValid(Actor) || Actor->IsHidden()) continue;
        const bool bMarked = Actor->ActorHasTag(LandingSurface);
        for (UStaticMeshComponent* Part : TInlineComponentArray<UStaticMeshComponent*>(Actor))
        {
            const UStaticMesh* Mesh = Part->GetStaticMesh();
            if (!Mesh || !Part->IsVisible() || Part->bHiddenInGame || !Part->bRenderInMainPass) continue;
            const FString MeshName = Mesh->GetName();
            if (!bMarked && !MeshName.Contains(TEXT("ground")) && !MeshName.Contains(TEXT("floor")) &&
                !MeshName.Contains(TEXT("stair")) && !MeshName.Contains(TEXT("pavement")) &&
                !MeshName.Contains(TEXT("road"))) continue;
            const FBox Bounds = Part->Bounds.GetBox();
            if (!Bounds.IsInsideOrOnXY(Position) || Bounds.Min.Z > Position.Z || Bounds.Max.Z < BestZ) continue;
            FHitResult Contact;
            if (Part->LineTraceComponent(Contact, Position, Bottom, FCollisionQueryParams(SCENE_QUERY_STAT(JXCityMageLanding), true)) &&
                Contact.ImpactNormal.Z > .55)
            {
                BestZ = FMath::Max(BestZ, Contact.ImpactPoint.Z);
                continue;
            }
            // Streamed City scenery disables collisions during play. Sample the local top face of the authored platform.
            const FTransform Transform = Part->GetComponentTransform();
            const FVector Normal = Transform.GetUnitAxis(EAxis::Z) * FMath::Sign(Transform.GetScale3D().Z);
            if (FMath::Abs(Normal.Z) <= .85) continue;
            const FBox Local = Mesh->GetBoundingBox();
            const double Top = Normal.Z > 0. ? Local.Max.Z : Local.Min.Z;
            const FVector Surface = Transform.TransformPosition(FVector(0., 0., Top));
            const double Height = Surface.Z - (Normal.X * (Position.X - Surface.X) + Normal.Y * (Position.Y - Surface.Y)) / Normal.Z;
            const FVector LocalFoot = Transform.InverseTransformPosition(FVector(Position.X, Position.Y, Height));
            if (Height <= Position.Z && Local.IsInsideOrOnXY(LocalFoot))
                BestZ = FMath::Max(BestZ, Height);
        }
    }
    return BestZ == -TNumericLimits<double>::Max() ? FallbackZ : BestZ;
}

namespace
{
const UStaticMeshComponent* FindCityMageLandingFloor(const ULevel* Level)
{
    if (!Level) return nullptr;
    static const FName FloorObjectName(TEXT("StaticMeshActor_252"));
    static const FName FloorMeshName(TEXT("SM_Brutalist_01_Floor_A"));
    for (const AActor* Actor : Level->Actors)
    {
        const AStaticMeshActor* Floor = Cast<AStaticMeshActor>(Actor);
        if (!IsValid(Floor)) continue;
        bool bCorrectFloor = Floor->GetFName() == FloorObjectName;
#if WITH_EDITOR
        bCorrectFloor |= Floor->GetActorLabel() == TEXT("SM_Brutalist_01_Floor_A33");
#endif
        const UStaticMeshComponent* Surface = Floor->GetStaticMeshComponent();
        if (bCorrectFloor && Surface && Surface->GetStaticMesh() &&
            Surface->GetStaticMesh()->GetFName() == FloorMeshName)
            return Surface;
    }
    return nullptr;
}
}

void AJXWallConcert::LoadCityMageAssets()
{
    // Preserve the established mobile mage, including its original silhouette.
    CityMageBodyAsset = (PLATFORM_ANDROID || JXCityTrial::Enabled()) ? LoadCityMageAsset<USkeletalMesh>(
        TEXT("/Game/BetweenWorlds/MobileGeometry/Tempo/SK_Magician")) : nullptr;
    if (!CityMageBodyAsset)
    {
        CityMageBodyAsset = LoadCityMageAsset<USkeletalMesh>(
            TEXT("/Game/BOSS/B2/MageMotionStudio/Character/SK_Magician"));
    }
    const auto LoadClip = [this](const TCHAR* Package)
    {
        UAnimSequence* Clip = LoadCityMageAsset<UAnimSequence>(Package);
        return Clip && CityMageBodyAsset && Clip->GetSkeleton() == CityMageBodyAsset->GetSkeleton() && !Clip->IsValidAdditive()
            ? Clip : nullptr;
    };
    const auto LoadFlightClip = [&LoadClip](const TCHAR* Name)
    {
        const FString Path = FString(TEXT("/Game/BOSS/B2/MageMotionStudio/Character/Animations/FlyingMageAnimSet/")) + Name;
        return LoadClip(*Path);
    };
    CityMageIdle = LoadClip(TEXT("/Game/BOSS/B2/MageMotionStudio/FlyingMage/Animations/InPlace/idle"));
    CityMageFlightClips = {
        LoadFlightClip(TEXT("move_Flying_front")), LoadFlightClip(TEXT("move_Flying_frontR45")),
        LoadFlightClip(TEXT("move_Flying_right")), LoadFlightClip(TEXT("move_Flying_backR45")),
        LoadFlightClip(TEXT("move_Flying_back")), LoadFlightClip(TEXT("move_Flying_backL45")),
        LoadFlightClip(TEXT("move_Flying_left")), LoadFlightClip(TEXT("move_Flying_frontL45"))
    };
    CityMageHitClips = {
        LoadFlightClip(TEXT("attacked_Flying_Front")), LoadFlightClip(TEXT("attacked_Flying_Front_strong")),
        LoadFlightClip(TEXT("attacked_Flying_Back")), LoadFlightClip(TEXT("attacked_Flying_Left")),
        LoadFlightClip(TEXT("attacked_Flying_Right"))
    };
    CityMageCast = LoadFlightClip(TEXT("attack_FlyingAtk02"));
    CityMageHeavyCast = LoadClip(TEXT("/Game/BOSS/B2/MageMotionStudio/FlyingMage/Animations/InPlace/attack5"));
    CityMageDown = LoadFlightClip(TEXT("down_Flying"));
    CityMageWardClass = LoadClass<AMageRuneWard>(nullptr,
        TEXT("/Game/BOSS/B2/MageMotionStudio/Effects/BP_RuneShieldFX.BP_RuneShieldFX_C"));
    CityMageNormalProjectileSystem = LoadObject<UNiagaraSystem>(nullptr, JXCarThrow::SmokePath);
    CityThrowTiming = LoadObject<UCurveFloat>(nullptr, JXCarThrow::TimingPath);
    CityMageNormalCoreMesh = LoadCityMageAsset<UStaticMesh>(
        TEXT("/Game/BOSS/B2/MageMotionStudio/Dark_Element_Spell_VFX/Meshes/SM_7"));
    CityMageNormalCoreMaterial = LoadCityMageAsset<UMaterialInterface>(
        TEXT("/Game/BOSS/B2/MageMotionStudio/Dark_Element_Spell_VFX/Material/MI_Hole_Inst_2"));
    CityMageEntranceSystem = LoadCityMageAsset<UNiagaraSystem>(
        TEXT("/Game/BOSS/B2/MageMotionStudio/Dark_Element_Spell_VFX/VFX/Scary_Dreams/NS_Scary_Dreams"));
    CityMageDeathSystem = LoadCityMageAsset<UNiagaraSystem>(
        TEXT("/Game/BOSS/B2/MageMotionStudio/Dark_Element_Spell_VFX/VFX/Attack_of_Spirits/NS_JX_Attack_of_Spirits_Red"));
    CityMageStaffSystem = LoadObject<UNiagaraSystem>(nullptr, JXCarThrow::StaffPath);
#if PLATFORM_ANDROID
    // Only the two car systems use the red LDR response. Do not tint the
    // shared staff, the boss, the HUD, or an unrelated yellow double cue.
    CityCarStaffSystem = LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/BetweenWorlds/MobileGeometry/RedCars/NS_JX_CarStaffFull_LDR.NS_JX_CarStaffFull_LDR"));
    CityCarFireSystem = LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/BetweenWorlds/MobileGeometry/RedCars/NS_JX_CarFire_LDR.NS_JX_CarFire_LDR"));
    UE_LOG(LogTemp,Display,TEXT("JX_CAR_LDR %s %s"),*GetNameSafe(CityCarStaffSystem),*GetNameSafe(CityCarFireSystem));
#endif
    if(!CityCarStaffSystem) CityCarStaffSystem = LoadObject<UNiagaraSystem>(nullptr, JXCarThrow::CarStaffPath);
    if(!CityCarFireSystem) CityCarFireSystem = LoadObject<UNiagaraSystem>(nullptr, JXCarThrow::FirePath);
    const TArray<UNiagaraSystem*, TInlineAllocator<6>> Effects{
        CityMageNormalProjectileSystem.Get(), CityMageEntranceSystem.Get(), CityMageDeathSystem.Get(),
        CityMageStaffSystem.Get(), CityCarStaffSystem.Get(), CityCarFireSystem.Get()};
    for (UNiagaraSystem* Effect : Effects)
    {
        if (!Effect) continue;
#if WITH_EDITOR
        Effect->RequestCompile(false);
#endif
    }
    // Editor play can compile delivered Niagara scripts on first use. Complete that work
    // during level preparation so the burst cannot stall the audio-driven chart in combat.
    for (UNiagaraSystem* Effect : Effects)
    {
        if (!Effect) continue;
#if WITH_EDITOR
        Effect->WaitForCompilationComplete(false, false);
#endif
        Effect->PrecacheAssetPSOs();
    }
    CityMageOrbShell = LoadCityMageAsset<UMaterialInterface>(
        TEXT("/Game/BOSS/B2/MageMotionStudio/FlyingMage/NormalAttack/M_OrbShell"));
    CityMageOrbLight = LoadCityMageAsset<UMaterialInterface>(
        TEXT("/Game/BOSS/B2/MageMotionStudio/FlyingMage/NormalAttack/M_OrbLight"));
    CityMageUltimateSurface = LoadCityMageAsset<UMaterialInterface>(
        TEXT("/Game/BOSS/B2/MageMotionStudio/FlyingMage/NormalAttack/M_UltimateFlux"));
}

void AJXWallConcert::PrepareCityMagePresentation()
{
    if (Song != 0 || !CityHandPhase.IsValid() || !Room || !Boss || !Muzzle) return;
    // The editor animation data modules must be initialized before loading the delivered sequences.
    if (!CityMageBodyAsset) LoadCityMageAssets();
    if (!CityMageBodyAsset) return;

    FBox ProxyBounds(ForceInit);
    for (UMeshComponent* Proxy : TInlineComponentArray<UMeshComponent*>(Boss))
    {
        if (Proxy->IsA<UWidgetComponent>() || !Proxy->IsVisible() || !Proxy->IsRegistered() ||
            Proxy->Bounds.SphereRadius <= 1.) continue;
        ProxyBounds += Proxy->Bounds.GetBox();
        CityMageProxyMeshStates.Add({Proxy, bool(Proxy->bRenderInMainPass), bool(Proxy->bRenderInDepthPass), bool(Proxy->CastShadow)});
        // Keep the original visibility flag and mesh data for authored patrol and shot sweeps.
        Proxy->SetRenderInMainPass(false);
        Proxy->SetRenderInDepthPass(false);
        Proxy->SetCastShadow(false);
    }

    auto* Body = NewObject<USkeletalMeshComponent>(this, NAME_None, RF_Transient);
    SetCosmeticComponentDefaults(*Body, *Room);
    Body->SetSkeletalMeshAsset(CityMageBodyAsset);
    // The selected body shares the skeleton, sockets and clips with the source.
    if (PLATFORM_ANDROID || JXCityTrial::Enabled())
    {
        if (Body->GetNumLODs() >= 3) Body->OverrideMinLOD(2);
        UE_LOG(LogTemp,Display,TEXT("JX_ARENA mage=%s lods=%d"),*CityMageBodyAsset->GetPathName(),Body->GetNumLODs());
#if !UE_BUILD_SHIPPING
        const auto* Data = CityMageBodyAsset->GetResourceForRendering();
        if (Data && Data->LODRenderData.IsValidIndex(2))
            UE_LOG(LogTemp,Display,TEXT("JX_GEOMETRY mageLOD2 triangles=%d vertices=%u"),
                Data->LODRenderData[2].GetTotalFaces(), uint32(Data->LODRenderData[2].GetNumVertices()));
#endif
    }
    if (UMaterialInterface* Corona = LoadCityMageAsset<UMaterialInterface>(
        TEXT("/Game/BOSS/B2/MageMotionStudio/Character/Materials/City/MI_JX_CityCoronaSharp")))
        Body->SetMaterialByName(TEXT("M_CrimsonCorona"), Corona);
    Body->SetLightingChannels(true, true, false);
    Body->SetAnimInstanceClass(UJXCityMageAnimInstance::StaticClass());
    Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    AddInstanceComponent(Body);
    Body->RegisterComponent();
    Body->AddTickPrerequisiteActor(this);
    Body->SetComponentTickEnabled(false);
    CityMageBody = Body;
    if (CityHandPhase->HasMagePresentation())
    {
        CityCars = MakeShared<FJXCityCarFleet>();
        CityCars->Init(*CityHandPhase, CityThrowTiming, CityMageNormalProjectileSystem, CityCarFireSystem);
        if (CityCars->Slots.IsEmpty()) CityCars.Reset();
        else
        {
            // Marking starts before attack gameplay opens, so use the chart directly.
            for (int32 Cue = 0; Cue < Notes.Num(); ++Cue)
            {
                const FNote& Note = Notes[Cue];
                if (Note.Attack || Note.HasHeavyProjectile() || (Track && Note.Time > Track->Seconds())) continue;
                CityCars->Add(Cue, JXCarThrow::FireTime(Note.Time));
            }
            CityCars->Casts.Sort([](const auto& A, const auto& B){ return A.Fire < B.Fire; });
            if (!CityCars->Casts.IsEmpty())
                CityHandPhase->SetCarHoverDeadline(CityCars->Slots[0].Source->GetOwner(),
                    CityCars->Casts[0].Fire - JXCarThrow::Release - .05);
        }
    }
    if (const ASkeletalMeshActor* Placement = CityHandPhase->GetMagePlacement())
    {
#if PLATFORM_ANDROID
        // This level actor only supplies a placement and the first pose. The
        // concert's separate mesh owns all gameplay animation, including hits.
        Placement->GetSkeletalMeshComponent()->SetComponentTickEnabled(false);
        Placement->GetSkeletalMeshComponent()->SetVisibility(false,false);
#endif
        const FSingleAnimationPlayData& Authored = Placement->GetSkeletalMeshComponent()->AnimationData;
        UAnimSequence* Pose = Cast<UAnimSequence>(Authored.AnimToPlay);
        if (Pose && Pose->GetSkeleton() == CityMageBodyAsset->GetSkeleton() && !Pose->IsValidAdditive())
        {
            CityMageInitialPose = Pose;
            CityMageInitialPoseSeconds = FMath::Clamp(double(Authored.SavedPosition), 0., double(Pose->GetPlayLength()));
        }
    }
    const FBoxSphereBounds BodyBounds = CityMageBodyAsset->GetBounds();
    CityMageMeshCenter = BodyBounds.Origin;
    CityMageProxyBaseScale = FMath::Max(UE_DOUBLE_SMALL_NUMBER, Boss->GetActorScale3D().GetAbsMax());
    if (ProxyBounds.IsValid)
        CityMageBodyScale = ProxyBounds.GetSize().Z / FMath::Max(1., BodyBounds.BoxExtent.Z * 2.);

    if (CityMageWardClass)
    {
        FActorSpawnParameters Params;
        Params.Owner = this;
        Params.bDeferConstruction = true;
        Params.ObjectFlags |= RF_Transient;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        if (auto* Ward = GetWorld()->SpawnActor<AMageRuneWard>(CityMageWardClass, FTransform::Identity, Params))
        {
            Ward->ConfigureAsVisualOnly();
            Ward->FinishSpawning(FTransform::Identity);
            Ward->SetActorEnableCollision(false);
            CityMageWard = Ward;
            BreachShield->SetRenderInMainPass(false);
            BreachShield->SetRenderInDepthPass(false);
        }
    }
    if (CityMageOrbLight && CityMageOrbShell && InBall->GetStaticMesh())
    {
        auto* Shell = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient);
        SetCosmeticComponentDefaults(*Shell, *Room);
        Shell->SetStaticMesh(InBall->GetStaticMesh());
        AddInstanceComponent(Shell);
        Shell->RegisterComponent();
        CityMageChargeShell = Shell;

        auto* Glow = NewObject<UMaterialBillboardComponent>(this, NAME_None, RF_Transient);
        SetCosmeticComponentDefaults(*Glow, *Room);
        Glow->SetTranslucentSortPriority(2);
        CityMageChargeGlowMID = UMaterialInstanceDynamic::Create(CityMageOrbLight, Glow);
        Glow->AddElement(CityMageChargeGlowMID.Get(), nullptr, false, 14.f, 14.f, nullptr);
        AddInstanceComponent(Glow);
        Glow->RegisterComponent();
        CityMageChargeGlow = Glow;
    }
    const ASkeletalMeshActor* Placement = CityHandPhase->GetMagePlacement();
    const FVector PresentationScale = Placement ? Placement->GetSkeletalMeshComponent()->GetComponentScale() : FVector(CityMageBodyScale);
    UE_LOG(LogTemp, Display, TEXT("JX_CITY mageReady boss=%s mesh=%s scale=%s ward=%s normal=%s ultimate=%s fall=%s flight=%d hits=%d"),
        *GetNameSafe(Boss), *GetNameSafe(CityMageBodyAsset.Get()), *PresentationScale.ToCompactString(), *GetNameSafe(CityMageWardClass.Get()),
        *GetNameSafe(CityMageCast.Get()), *GetNameSafe(CityMageHeavyCast.Get()), *GetNameSafe(CityMageDown.Get()),
        Algo::CountIf(CityMageFlightClips, [](const auto& Clip){ return Clip != nullptr; }),
        Algo::CountIf(CityMageHitClips, [](const auto& Clip){ return Clip != nullptr; }));
    UE_LOG(LogTemp, Display, TEXT("JX_CITY mageEffects projectile=%s entrance=%s death=%s staff=%s initialPose=%s"),
        *GetNameSafe(CityMageNormalProjectileSystem.Get()), *GetNameSafe(CityMageEntranceSystem.Get()),
        *GetNameSafe(CityMageDeathSystem.Get()), *GetNameSafe(CityMageStaffSystem.Get()), *GetNameSafe(CityMageInitialPose.Get()));
}

void AJXWallConcert::ResetCityMagePresentation()
{
    if (CityCars && CityCars->bRefracting) JXCarThrow::SetSharpRefraction(*this, false);
    if (CityCars) CityCars->Reset();
    CityCars.Reset();
    for (const FCityMageProxyRenderState& StateBefore : CityMageProxyMeshStates)
        if (UMeshComponent* Proxy = StateBefore.Mesh.Get())
        {
            Proxy->SetRenderInMainPass(StateBefore.bMainPass);
            Proxy->SetRenderInDepthPass(StateBefore.bDepthPass);
            Proxy->SetCastShadow(StateBefore.bShadow);
        }
    CityMageProxyMeshStates.Reset();
    DestroyCityMageComponent(*this, CityMageChargeGlow);
    DestroyCityMageComponent(*this, CityMageChargeShell);
    DestroyCityMageComponent(*this, CityMageEntranceFX);
    if (const UNiagaraComponent* FX = CityMageDeathFX.Get()) JXCarThrow::SetSharpRefraction(*FX, false);
    DestroyCityMageComponent(*this, CityMageDeathFX);
    DestroyCityMageComponent(*this, CityMageStaffFX);
    DestroyCityMageComponent(*this, CityMageBody);
    if (AMageRuneWard* Ward = CityMageWard.Get())
    {
        Ward->Destroy();
        BreachShield->SetRenderInMainPass(true);
        BreachShield->SetRenderInDepthPass(true);
    }
    CityMageWard.Reset();
    CityMageInitialPose = nullptr;
    CityMageInitialPoseSeconds = 0.;
    CityMageHitPose.Reset();
    CityMageChargeGlowMID.Reset();
    CityMageChargeShellMID.Reset();
    CityMageStoredCharges.Reset();
    CityMageChargeMotion = ECityMageChargeMotion::None;
    CityMageChargeMotionAt = 0.;
    CityMageReleaseGuardCue = INDEX_NONE;
    bCityMageReleaseToFlyingBall = false;
    bCityMageChargeHeavy = false;
    bCityMageEntranceFXPlayed = false;
    bCityMageEntranceFXWindingDown = false;
    bCityMageStaffPlaying = false;
    CityMageBodyScale = 1.;
    CityMageProxyBaseScale = 1.;
    CityMageLastMoveAt = -1.;
    CityMageFlightSpeed = FVector::ZeroVector;
    CityMageHitAt = -100.;
    CityMageDefeatStage = ECityMageDefeatStage::None;
    CityMageDefeatElapsed = 0.;
    CityMageFallElapsed = 0.;
    CityMageHitSerial = 0;
}

bool AJXWallConcert::PlayCityMageShieldImpact(const FVector& Point)
{
    AMageRuneWard* Ward = CityMageWard.Get();
    const USkeletalMeshComponent* Body = CityMageBody.Get();
    if (!Ward || !Body) return false;
    UpdateCityMageWard(*Body);
    Ward->RegisterImpact(Point);
    return true;
}

bool AJXWallConcert::SweepCityMageWard(const FVector& From, const FVector& To, double BallRadius,
    double& Fraction, FVector& Point) const
{
    const AMageRuneWard* Ward = CityMageWard.Get();
    if (!Ward || !CityMageBody.IsValid()) return false;
    const FTransform Transform = Ward->GetActorTransform();
    const FVector Radii = (Transform.GetScale3D().GetAbs() * AMageRuneWard::Radius + FVector(BallRadius)).ComponentMax(FVector(1.));
    const FVector Start = Transform.InverseTransformPositionNoScale(From) / Radii;
    const FVector End = Transform.InverseTransformPositionNoScale(To) / Radii;
    const FVector Delta = End - Start;
    const double DistanceSquared = Delta.SizeSquared();
    if (DistanceSquared <= UE_DOUBLE_SMALL_NUMBER) return false;
    const double Along = FVector::DotProduct(Start, Delta);
    const double Outside = Start.SizeSquared() - 1.;
    const double Discriminant = Along * Along - DistanceSquared * Outside;
    if (Discriminant < 0.) return false;
    const double Enter = Outside <= 0. ? 0. : (-Along - FMath::Sqrt(Discriminant)) / DistanceSquared;
    if (Enter < 0. || Enter > 1. || Enter >= Fraction - 1.e-6) return false;
    Fraction = Enter;
    Point = FMath::Lerp(From, To, Enter);
    return true;
}

void AJXWallConcert::PlayCityMageHit(double SongSeconds,const FVector& Point,const FVector& Incoming,bool bStrong)
{
    const USkeletalMeshComponent* Body = CityMageBody.Get();
    if (!Body || !Muzzle || !Boss) return;
    const FBox BodyBounds = Body->CalcBounds(FTransform::Identity).GetBox();
    const FVector LocalPoint = Body->GetComponentTransform().InverseTransformPosition(Point) - BodyBounds.GetCenter();
    const double Side = LocalPoint.Y / FMath::Max(1., BodyBounds.GetExtent().Y);
    const FVector Fallback = (Point - Muzzle->GetComponentLocation()).GetSafeNormal();
    const FVector AttackSide = Body->GetComponentQuat().UnrotateVector((-Incoming).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, Fallback));
    ECityMageHitDirection Direction = MageHitFront;
    if (FMath::Abs(Side) >= .30)
        Direction = Side < 0. ? MageHitLeft : MageHitRight;
    else if (FMath::Abs(AttackSide.Y) > FMath::Abs(AttackSide.X))
        Direction = AttackSide.Y < 0. ? MageHitLeft : MageHitRight;
    else if (AttackSide.X < 0.)
        Direction = MageHitBack;
    else if (bStrong)
        Direction = MageHitStrongFront;
    UAnimSequence* Hit = CityMageHitClips.IsValidIndex(Direction) ? CityMageHitClips[Direction].Get() : nullptr;
    if (!Hit)
    {
        // A missing directional clip must not swallow an otherwise valid hit.
        for (const auto& Clip : CityMageHitClips)
            if (Clip) { Hit = Clip.Get(); break; }
    }
    if (Hit)
    {
        CityMageHitPose = Hit;
        CityMageHitAt = SongSeconds;
        ++CityMageHitSerial;
        UE_LOG(LogTemp, Verbose, TEXT("JX_CITY mageHit pose=%s at=%.6f"), *GetNameSafe(CityMageHitPose.Get()), SongSeconds);
    }
}

void AJXWallConcert::StartCityMageDefeat(double SongSeconds)
{
    USkeletalMeshComponent* Body = CityMageBody.Get();
    if (!Body || !CityMageDown || CityMageDefeatStage != ECityMageDefeatStage::None) return;

    CityMageDefeatStage = ECityMageDefeatStage::Falling;
    CityMageFallPose = Body->GetComponentTransform();
    const ULevel* Level = Stream ? Stream->GetLoadedLevel() : nullptr;
    const UStaticMeshComponent* Surface = FindCityMageLandingFloor(Level);
    if (Surface)
    {
        const FTransform& Transform = Surface->GetComponentTransform();
        const FBox Local = Surface->GetStaticMesh()->GetBoundingBox();
        FVector Top = Local.GetCenter();
        Top.Z = Transform.TransformVector(FVector::UpVector).Z >= 0. ? Local.Max.Z : Local.Min.Z;
        CityMageLandingPoint = Transform.TransformPosition(Top);
    }
    else
    {
        CityMageLandingPoint = CityMageFallPose.GetLocation();
        CityMageLandingPoint.Z = JXCarThrow::SurfaceHeight(Level, CityMageLandingPoint, RoomFrame.GetLocation().Z);
    }

    if (CityMageDeathSystem)
    {
        // Follow the chest without inheriting skeletal roll or the mage's authored scale.
        auto* FX = CreateCityMageFX(*this, *Body, *CityMageDeathSystem);
        FX->SetAbsolute(false, true, true);
        FX->AttachToComponent(Body, FAttachmentTransformRules::SnapToTargetNotIncludingScale, SpiritTargetBone);
        // Chest +Z points through the front of the robe, even as the mage rolls onto its back.
        FX->SetRelativeLocation(FVector(0., 0., 12.));
        FX->SetWorldRotation(FQuat::Identity);
        FX->SetWorldScale3D(FVector::OneVector);
        FX->SetVariableFloat(TEXT("User.SpawnRate"), 6.f);
        FX->SetVariableFloat(TEXT("User.Lifetime"), 3.f);
        FX->SetVariableFloat(TEXT("User.Loop Duration"), 3.f);
        FX->SetForceSolo(true);
        FX->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
        FX->AddTickPrerequisiteComponent(Body);
        FX->SetVisibility(true);
        FX->Activate(true);
        CityMageDeathFX = FX;
    }
    UE_LOG(LogTemp, Display, TEXT("JX_CITY mageDeathFX asset=%s floor=%s time=%.3f start=%s landing=%s"),
        *GetNameSafe(CityMageDeathSystem.Get()), *GetNameSafe(Surface ? Surface->GetOwner() : nullptr),
        SongSeconds, *CityMageFallPose.GetLocation().ToCompactString(), *CityMageLandingPoint.ToCompactString());
}

void AJXWallConcert::UpdateCityMageDefeat(USkeletalMeshComponent& Body, double FrameDelta)
{
    // The song can end during the descent. Keep the clip and smoke on one pause-aware clock.
    const double PreviousAge = CityMageDefeatElapsed;
    CityMageDefeatElapsed += FrameDelta;
    if (UNiagaraComponent* FX = CityMageDeathFX.Get())
    {
        FX->SetPaused(State == EState::Paused);
        FX->SetDesiredAge(float(CityMageDefeatElapsed));
        if (PreviousAge < 2.4 && CityMageDefeatElapsed >= 2.4) JXCarThrow::SetSharpRefraction(*FX, true);
        if (PreviousAge < 6.6 && CityMageDefeatElapsed >= 6.6) JXCarThrow::SetSharpRefraction(*FX, false);
    }
    const double Progress = FMath::Min(CityMageDefeatElapsed / SpiritImpactAge, 1.);
    const double AfterImpact = FMath::Max(0., CityMageDefeatElapsed - SpiritImpactAge);
    // The down clip starts with the spirits and reaches its floor pose at the final flare.
    const double Length = CityMageDown->GetPlayLength();
    const double Contact = FMath::Min(DownContactPose, Length);
    CityMageFallElapsed = FMath::Min(Length, Contact * (.65 * Progress + .35 * FMath::Pow(Progress, 5.)) + AfterImpact);
    if (Progress >= 1.) CityMageDefeatStage = ECityMageDefeatStage::Landed;

    // down_Flying rolls the chest backwards by over half a metre in mesh space.
    // Centre it over A33 and put the clip's ground plane on the top face.
    FTransform Falling = CityMageFallPose;
    const FVector Chest = Falling.TransformVector(Body.GetSocketTransform(SpiritTargetBone, RTS_Component).GetLocation());
    const FVector Target = CityMageLandingPoint - FVector(Chest.X, Chest.Y, 0.);
    const FVector Start = Falling.GetLocation();
    FVector FallLocation = FMath::Lerp(Start, Target, FMath::SmoothStep(0., 1., Progress));
    FallLocation.Z = FMath::Lerp(Start.Z, Target.Z, Progress * Progress);
    Falling.SetLocation(FallLocation);
    Body.SetWorldTransform(Falling);
}

void AJXWallConcert::UpdateCityMageWard(const USkeletalMeshComponent& Body)
{
    AMageRuneWard* Ward = CityMageWard.Get();
    if (!Ward) return;
    // The authored effect contains its ripple, distortion and splash. Fit its surface in
    // the current pose's frame, with clearance for the shield's inward hit deformation.
    const FBox PoseBox = MagePoseBounds(Body);
    const FTransform BodyTransform = Body.GetComponentTransform();
    const FVector Center = PoseBox.GetCenter();
    const FVector Radii = PoseBox.GetExtent().ComponentMax(FVector(5.));
    double Reach = 1.;
    for (const FTransform& Bone : Body.GetComponentSpaceTransforms())
        Reach = FMath::Max(Reach, ((Bone.GetTranslation() - Center) / Radii).Size());
    const FVector WorldRadii = Radii * (1.10 * Reach) * BodyTransform.GetScale3D().GetAbs() + FVector(WardPaddingCm);
    Ward->SetActorTransform(FTransform(BodyTransform.GetRotation(), BodyTransform.TransformPosition(Center),
        WorldRadii / AMageRuneWard::Radius));
    Ward->SetVisualTime(Playhead);
}

void AJXWallConcert::UpdateCityMageEntranceFX(const USkeletalMeshComponent& Body)
{
    const AJXCityHandPhase* Phase = CityHandPhase.Get();
    if (!Phase || !Phase->HasMagePresentation() || !CityMageEntranceSystem) return;
    const double Arrival = Phase->GetMageEntranceArriveTime();
    const double Attack = Phase->FirstBossAttack;
    if (!bCityMageEntranceFXPlayed && Playhead >= Arrival && Playhead < Attack && (State == EState::Playing || State == EState::Paused))
    {
        const FBox Box = Body.Bounds.GetBox();
        auto* FX = CreateCityMageFX(*this, *Room, *CityMageEntranceSystem);
        const double Height = Box.GetSize().Z;
        const float EffectScale = float(FMath::Max(.15, Height / 780.));
        FX->SetWorldLocation(Box.GetCenter() - FVector::UpVector * Height * .26);
        FX->SetWorldScale3D(FVector(EffectScale));
        FX->SetVariableFloat(TEXT("User.Loop Duration Middle"), 1.00f);
        FX->SetVariableFloat(TEXT("User.Loop Duration Skulls"), 1.25f);
        FX->SetVariableFloat(TEXT("User.Skull Lifetime"), 1.55f);
        FX->SetVariableFloat(TEXT("User.Skull Spawn"), 5.f);
        FX->SetVariableFloat(TEXT("User.Skull Vortex Speed"), 850.f * EffectScale);
        FX->SetVisibility(true);
        FX->Activate(true);
        CityMageEntranceFX = FX;
        bCityMageEntranceFXPlayed = true;
        UE_LOG(LogTemp, Display, TEXT("JX_CITY mageEntranceFX asset=%s time=%.3f scale=%.3f"),
            *GetNameSafe(CityMageEntranceSystem.Get()), Playhead, FX->GetComponentScale().X);
    }
    if (UNiagaraComponent* FX = CityMageEntranceFX.Get())
    {
        FX->SetPaused(State == EState::Paused);
        // End emission while the mage holds position, so the authored smoke and skulls can fade.
        if (!bCityMageEntranceFXWindingDown && Playhead >= FMath::Lerp(Arrival, Attack, .61))
        {
            FX->Deactivate();
            bCityMageEntranceFXWindingDown = true;
        }
        if (Playhead >= Attack - .10)
            DestroyCityMageComponent(*this, CityMageEntranceFX);
    }
}

void AJXWallConcert::UpdateCityMageStaff(const USkeletalMeshComponent& Body, bool bCharging, double Charge)
{
    static const FName LeftHand(TEXT("Hand_L"));
    static const FName RightHand(TEXT("Hand_R"));
    if (!bCharging || !CityMageStaffSystem || !Body.DoesSocketExist(LeftHand) || !Body.DoesSocketExist(RightHand))
    {
        if (bCityMageStaffPlaying && CityMageStaffFX.IsValid()) CityMageStaffFX->Deactivate();
        bCityMageStaffPlaying = false;
        return;
    }
    auto* FX = CityMageStaffFX.Get();
    if (!FX)
    {
        FX = CreateCityMageFX(*this, *Room, *CityMageStaffSystem);
        CityMageStaffFX = FX;
    }
    const FVector PalmL = Body.GetSocketLocation(LeftHand);
    const FVector PalmR = Body.GetSocketLocation(RightHand);
    const double PalmSpacing = FVector::Distance(PalmL, PalmR);
    const double BodySize = FMath::Clamp(Body.GetComponentScale().GetAbsMax() / 8., .35, 2.5);
    const double Size = BodySize * FMath::Lerp(.80, 1.55, FMath::SmoothStep(0., 1., Charge)) *
        FMath::Clamp(PalmSpacing / (95. * BodySize), .83, 1.15);
    FX->SetWorldTransform(FTransform(FRotator(0., Body.GetComponentRotation().Yaw, 0.),
        (PalmL + PalmR) * .5, FVector(Size)));
    FX->SetPaused(State == EState::Paused);
    if (!bCityMageStaffPlaying)
    {
        FX->SetVisibility(true);
        FX->Activate(true);
        FX->AdvanceSimulationByTime(.32f, 1.f / 60.f);
        bCityMageStaffPlaying = true;
        UE_LOG(LogTemp, Display, TEXT("JX_CITY mageStaffFX asset=%s time=%.3f scale=%.3f"),
            *GetNameSafe(CityMageStaffSystem.Get()), Playhead, Size);
    }
}

double AJXWallConcert::CityMageChargeStart(const FBreachVolley& Volley) const
{
    return FMath::Max(Volley.Warning, Notes[Volley.Cue].Time - .98);
}

double AJXWallConcert::CityMageNormalCastLead(const FBreachVolley& Volley) const
{
    const bool bEntrance = Notes[Volley.Cue].Id == CityEntranceCueName();
    return bEntrance ? .34 : FMath::Clamp(Volley.Fire - Volley.Warning, .05, .25);
}

double AJXWallConcert::CityMageNormalCastRecovery(const FBreachVolley& Volley) const
{
    return Notes[Volley.Cue].Id == CityEntranceCueName() ? .60 : .32;
}

const AJXWallConcert::FBreachVolley* AJXWallConcert::FindCityMageChargeCue() const
{
    const FBreachVolley* Active = nullptr;
    double NearestDeadline = TNumericLimits<double>::Max();
    for (const FBreachVolley& Volley : BreachVolleys)
    {
        if (Volley.bInterrupted || Volley.bResolved || !IsHeavyTransferCue(Volley) || !IsHeavyCoreCharge(Volley) ||
            Playhead < CityMageChargeStart(Volley)) continue;
        const double Deadline = BreachAttackEnd(Volley);
        if (Playhead < Deadline && Deadline < NearestDeadline)
        {
            Active = &Volley;
            NearestDeadline = Deadline;
        }
    }
    return Active;
}

bool AJXWallConcert::IsCityMageChargeHoldingPosition() const
{
    if (!CityMageBody.IsValid() || CityMageDefeatStage != ECityMageDefeatStage::None) return false;
    const double MotionAge = Playhead - CityMageChargeMotionAt;
    return (CityMageChargeMotion == ECityMageChargeMotion::Interrupted && MotionAge < UltimateInterruptSeconds) ||
        (CityMageChargeMotion == ECityMageChargeMotion::Release &&
            MotionAge < .28 + (bCityMageReleaseToFlyingBall ? UltimateFlightTransferPush : 0.)) ||
        (CityMageChargeMotion == ECityMageChargeMotion::Disperse && MotionAge < UltimateDisperseSeconds) ||
        !CityMageStoredCharges.IsEmpty() || FindCityMageChargeCue() != nullptr;
}

void AJXWallConcert::PlayCityMageChargeInterrupt(int32 Cue, double StrikeTime, const FVector& Contact)
{
    const int32 Combo = CityDualHandInterruptCues.Num();
    if (const USkeletalMeshComponent* Body = CityMageBody.Get())
    {
        CityMageChargeMotion = ECityMageChargeMotion::Interrupted;
        CityMageChargeMotionAt = StrikeTime;
        const double BurstSize = FMath::Clamp(Body->GetComponentScale().GetAbsMax() * .55, 1., 5.);
        PlayCityInterruptEffect(CityMagePalmCenter(*Body), Combo, BurstSize);
        UE_LOG(LogTemp, Display, TEXT("JX_CITY mageCharge interrupted cue=%d time=%.3f"), Cue, StrikeTime);
    }
    else
        PlayCityInterruptEffect(Contact, Combo);
}

void AJXWallConcert::TransferCityMageCharge(int32 SourceCue, int32 GuardCue, double Deadline, const FBreachVolley* Target)
{
    if (!CityMageBody.IsValid()) return;
    if (GuardCue == INDEX_NONE)
    {
        if (CityMageStoredCharges.IsEmpty())
        {
            CityMageChargeMotion = ECityMageChargeMotion::Disperse;
            CityMageChargeMotionAt = Deadline;
        }
        return;
    }
    if (Target && Target->bLaunched)
    {
        ReleaseCityMageCharge(*Target, Deadline, true);
        return;
    }
    if (!CityMageStoredCharges.Contains(GuardCue))
    {
        CityMageStoredCharges.Add(GuardCue, Deadline);
        UE_LOG(LogTemp, Display, TEXT("JX_CITY mageCharge held source=%d guard=%d time=%.3f"), SourceCue, GuardCue, Deadline);
    }
}

void AJXWallConcert::ReleaseCityMageCharge(const FBreachVolley& Volley, double ReleaseTime, bool bInFlight)
{
    CityMageStoredCharges.Remove(Volley.Cue);
    CityMageChargeMotion = ECityMageChargeMotion::Release;
    CityMageChargeMotionAt = ReleaseTime;
    CityMageReleaseGuardCue = Volley.Cue;
    bCityMageReleaseToFlyingBall = bInFlight;
    // A dense chart can require the destination to leave before the interrupt window closes.
    // Show the handoff at that decision without spawning or relaunching a second ball.
    if (bInFlight)
        if (const USkeletalMeshComponent* Body = CityMageBody.Get())
        {
            const FVector Point = CityMagePalmCenter(*Body);
            const UStaticMeshComponent* Ball = Volley.Ball.Get();
            const FVector TowardBall = ((Ball ? Ball->GetComponentLocation() : Volley.Target) - Point)
                .GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, Body->GetForwardVector());
            PrepareCityEffects();
            EmitCityEffect(Point, TowardBall, TowardBall * 385., FVector(1.30, .12, .12),
                .22, FLinearColor(1.f, .18f, .035f), .92f, true);
        }
    UE_LOG(LogTemp, Display, TEXT("JX_CITY mageCharge release guard=%d time=%.3f arrival=%.3f inFlight=%d"),
        Volley.Cue, ReleaseTime, Volley.Arrival, bInFlight);
}

FVector AJXWallConcert::CityMagePalmLaunch(const FBreachVolley& Volley, const FVector& LaunchCenter) const
{
    const USkeletalMeshComponent* Body = CityMageBody.Get();
    if (!Body || !Body->IsVisible() || !Muzzle || !Body->DoesSocketExist(TEXT("Hand_R"))) return LaunchCenter;
    const bool bTwoHands = IsEmpoweredGuard(Volley) && Body->DoesSocketExist(TEXT("Hand_L"));
    const FVector Palm = bTwoHands ? CityMagePalmCenter(*Body) : Body->GetSocketLocation(TEXT("Hand_R"));
    // Use the rendered pose and the current patrol center. The flow of the physical
    // sweep and the authored arrival time are independent of the launch socket.
    return Palm + (LaunchCenter - Muzzle->GetComponentLocation());
}

void AJXWallConcert::UpdateCityMageChargeCore(const USkeletalMeshComponent& Body, double Energy, bool bUltimate)
{
    UMaterialBillboardComponent* Glow = CityMageChargeGlow.Get();
    UStaticMeshComponent* Shell = CityMageChargeShell.Get();
    if (!Glow || !Shell) return;
    const FName Hand = bUltimate ? TEXT("Hand_L") : TEXT("Hand_R");
    const bool bPhysicalCore = bUltimate && CityMageNormalCoreMesh && CityMageNormalCoreMaterial;
    const bool bVisible = Energy > .015 && Body.DoesSocketExist(Hand);
    Glow->SetVisibility(bVisible && !bPhysicalCore);
    Shell->SetVisibility(bVisible);
    if (!bVisible) return;

    const FVector Point = bUltimate ? CityMagePalmCenter(Body) : Body.GetSocketLocation(Hand);
    const double BodySize = FMath::Clamp(Body.GetComponentScale().GetAbsMax() / 8., .45, 2.5);
    const double Pulse = bUltimate ? 1. + .06 * FMath::Sin(Playhead * 11.) : 1.;
    const double Size = BodySize * Pulse * FMath::Lerp(.26, 1., Energy);
    if (bPhysicalCore)
    {
        if (Shell->GetStaticMesh() != CityMageNormalCoreMesh)
        {
            Shell->SetStaticMesh(CityMageNormalCoreMesh);
            Shell->SetMaterial(0, CityMageNormalCoreMaterial);
            CityMageChargeShellMID.Reset();
        }
        Shell->SetWorldLocationAndRotation(Point, Body.GetComponentQuat());
        Shell->SetWorldScale3D(FVector(ChargedCoreRadiusCm * Size / CityMageNormalCoreMesh->GetBounds().SphereRadius));
        return;
    }
    if (Shell->GetStaticMesh() != InBall->GetStaticMesh())
        Shell->SetStaticMesh(InBall->GetStaticMesh());
    Shell->SetWorldLocation(Point);
    Glow->SetWorldLocation(Point);
    Glow->SetWorldScale3D(FVector(Size * (bUltimate ? 3.6 : .8)));
    Shell->SetWorldScale3D(FVector(Size * (bUltimate ? .82 : .16)));
    if (!CityMageChargeShellMID.IsValid() || bCityMageChargeHeavy != bUltimate)
    {
        CityMageChargeShellMID = Shell->CreateDynamicMaterialInstance(0, bUltimate && CityMageUltimateSurface ? CityMageUltimateSurface : CityMageOrbShell);
        bCityMageChargeHeavy = bUltimate;
    }
    const float Frame = bUltimate ? float(FMath::Fmod(28. + 24. * Playhead, 64.)) : float(28. * Energy);
    if (UMaterialInstanceDynamic* GlowMaterial = CityMageChargeGlowMID.Get())
    {
        GlowMaterial->SetScalarParameterValue(TEXT("Frame"), Frame);
        GlowMaterial->SetScalarParameterValue(TEXT("Focus"), Energy);
        GlowMaterial->SetScalarParameterValue(TEXT("Opacity"), Energy);
    }
    if (UMaterialInstanceDynamic* ShellMaterial = CityMageChargeShellMID.Get())
    {
        ShellMaterial->SetScalarParameterValue(TEXT("Frame"), Frame);
        ShellMaterial->SetScalarParameterValue(TEXT("SpinAngle"), float(Playhead * 5.));
        ShellMaterial->SetScalarParameterValue(TEXT("Opacity"), Energy);
        ShellMaterial->SetScalarParameterValue(TEXT("Energy"), Energy);
        ShellMaterial->SetScalarParameterValue(TEXT("Focus"), Energy);
    }
}

void AJXWallConcert::TickCityMagePresentation()
{
    USkeletalMeshComponent* Body = CityMageBody.Get();
    if (!Body || !Boss || !Muzzle) return;
    const AJXCityHandPhase* Phase = CityHandPhase.Get();
    const bool bAuthored = Phase && Phase->HasMagePresentation();
    const bool bStaged = bAuthored && Playhead <= Phase->GetMageEntranceFlightStartTime();
    const bool bEntranceFlying = bAuthored && !bStaged && Playhead < Phase->GetMageEntranceArriveTime();
    const bool bEntranceHover = bAuthored && Playhead >= Phase->GetMageEntranceArriveTime() && Playhead <= Phase->FirstBossAttack;
    const bool bDefeated = CityMageDefeatStage != ECityMageDefeatStage::None;
    const bool bVisible = bDefeated || bAuthored || !Boss->IsHidden();
    if (Body->IsVisible() != bVisible)
    {
        Body->SetVisibility(bVisible);
        Body->SetComponentTickEnabled(bVisible);
    }
#if PLATFORM_ANDROID
    // Sample the immutable opening pose once, resume before the first flight.
    if (bVisible)
    {
        const bool bAnimate=!bStaged || bDefeated || Playhead<.25 ||
            Playhead>Phase->GetMageEntranceFlightStartTime()-.25;
        if (Body->IsComponentTickEnabled()!=bAnimate) Body->SetComponentTickEnabled(bAnimate);
    }
#endif
    if (!bVisible)
    {
        UpdateCityMageWard(*Body);
        UpdateCityMageStaff(*Body, false, 0.);
        if (UMaterialBillboardComponent* Glow = CityMageChargeGlow.Get()) Glow->SetVisibility(false);
        if (UStaticMeshComponent* Shell = CityMageChargeShell.Get()) Shell->SetVisibility(false);
        return;
    }
    // The model follows the gameplay proxy. Its animation never drives movement or projectile origins.
    const FVector MuzzlePosition = Muzzle->GetComponentLocation();
    const double FrameDelta = State == EState::Paused ? 0. : GetWorld()->GetDeltaSeconds();
    const double MotionAge = FMath::Max(0., Playhead - CityMageChargeMotionAt);
    const double PushAfterTransfer = bCityMageReleaseToFlyingBall ? UltimateFlightTransferPush : 0.;
    const bool bChargeInterrupted = CityMageChargeMotion == ECityMageChargeMotion::Interrupted && MotionAge < UltimateInterruptSeconds;
    const bool bChargeReleased = CityMageChargeMotion == ECityMageChargeMotion::Release &&
        MotionAge < PushAfterTransfer + UltimateRecoverSeconds;
    const bool bChargeDispersing = CityMageChargeMotion == ECityMageChargeMotion::Disperse && MotionAge < UltimateDisperseSeconds;
    if (bDefeated)
        UpdateCityMageDefeat(*Body, FrameDelta);
    else
    {
        FTransform Transform;
        if (!bAuthored || !Phase->TryGetMagePresentationTransform(Playhead, *Boss, *Muzzle, Transform))
        {
            const FQuat Facing = Boss->GetActorQuat();
            const double RenderScale = CityMageBodyScale * Boss->GetActorScale3D().GetAbsMax() / CityMageProxyBaseScale;
            const FVector Location = MuzzlePosition - Facing.RotateVector(CityMageMeshCenter * RenderScale);
            Transform = FTransform(Facing, Location, FVector(RenderScale));
        }
        if (bChargeInterrupted)
        {
            const double Lean = FMath::SmoothStep(0., .12, MotionAge) * (1. - FMath::SmoothStep(.17, UltimateInterruptSeconds, MotionAge));
            const FVector Center = Transform.TransformPosition(CityMageMeshCenter);
            Transform.SetRotation(Transform.GetRotation() * FRotator(17. * Lean, 0., 0.).Quaternion());
            Transform.AddToTranslation(Center - Transform.TransformPosition(CityMageMeshCenter));
        }
        Body->SetWorldTransform(Transform);
    }
    UpdateCityMageWard(*Body);
    UpdateCityMageEntranceFX(*Body);
    FJXCityMageThrowPose Hands[2];
    Hands[1].bLeft = true;
    if (CityCars && (State != EState::Results || bDefeated))
    {
        CityCars->Update(*this, Playhead, Body->GetComponentTransform(), BreachBodyAnchor(),
            CityMageDefeatElapsed - SpiritImpactAge, Hands);
        if (bDefeated) Hands[0].Weight = Hands[1].Weight = 0.f;
    }
    const FQuat Facing = Body->GetComponentQuat();
    const FVector ArtCenter = Body->GetComponentTransform().TransformPosition(CityMageMeshCenter);
    if (!bDefeated && Playhead > CityMageLastMoveAt)
    {
        if (CityMageLastMoveAt >= 0.)
        {
            const double Elapsed = Playhead - CityMageLastMoveAt;
            const FVector ObservedVelocity = Facing.UnrotateVector(ArtCenter - CityMageLastLocation) / Elapsed;
            CityMageFlightSpeed = FMath::VInterpTo(CityMageFlightSpeed, ObservedVelocity, Elapsed, 5.);
        }
        CityMageLastMoveAt = Playhead;
        CityMageLastLocation = ArtCenter;
    }
    TArray<FJXCityMagePoseSample, TInlineAllocator<4>> PoseFrame;
    double CoreEnergy = 0., StaffEnergy = 0.;
    bool bHeavyCore = false;
    double LocomotionWeight = 0.;
    const double HitAge = Playhead + PostAudioVisualSeconds - CityMageHitAt;
    // The fleet has already advanced. Only the bone transforms yield to recoil.
    const double RecoilWeight = !bDefeated && CityMageHitPose.IsValid() && HitAge>=0. && HitAge<HitPoseDuration
        ? 1.-FMath::SmoothStep(.19, HitPoseDuration, HitAge) : 0.;
    if (bDefeated)
    {
        PoseFrame.Add({CityMageDown.Get(), CityMageFallElapsed, 1.f, INDEX_NONE});
    }
    else if (bStaged)
    {
        if (CityMageInitialPose) PoseFrame.Add({CityMageInitialPose.Get(), CityMageInitialPoseSeconds, 1.f});
    }
    else
    {
        LocomotionWeight = 1.;
        const FBreachVolley* Windup = FindCityMageChargeCue();
        const FBreachVolley* StoredVolley = nullptr;
        double HeldSince = TNumericLimits<double>::Max();
        for (auto It = CityMageStoredCharges.CreateIterator(); It; ++It)
        {
            const FBreachVolley* Volley = BreachVolleys.FindByPredicate([Cue = It.Key()](const FBreachVolley& Candidate)
                { return Candidate.Cue == Cue && !Candidate.bGuardCounterCore; });
            if (!Notes.IsValidIndex(It.Key()) || Playhead > Notes[It.Key()].Time + .36 ||
                (Volley && (Volley->bStopped || Volley->bResolved || Volley->bInterrupted || Volley->bLaunched)))
            {
                It.RemoveCurrent();
                continue;
            }
            if (It.Value() >= HeldSince) continue;
            HeldSince = It.Value();
            StoredVolley = Volley;
        }
        constexpr int32 HeavyHoldMotion = -2;
        constexpr int32 HeavyPushMotion = -3;
        const double HoldPose = UltimateHeldPose + .06 * FMath::Sin(Playhead * 4.);
        const auto AddPose = [&PoseFrame, &LocomotionWeight](UAnimSequence* Clip, double Seconds, double Weight, int32 Motion)
        {
            if (!Clip || Weight <= .001) return;
            PoseFrame.Add({Clip, FMath::Clamp(Seconds, 0., double(Clip->GetPlayLength())), float(Weight), Motion});
            LocomotionWeight = FMath::Max(0., LocomotionWeight - Weight);
        };
        if (bChargeInterrupted && CityMageHitClips.IsValidIndex(MageHitStrongFront))
        {
            UAnimSequence* Recoil = CityMageHitClips[MageHitStrongFront].Get();
            const double Progress = MotionAge / UltimateInterruptSeconds;
            if (Recoil) AddPose(Recoil, Recoil->GetPlayLength() * Progress,
                1. - FMath::SmoothStep(.66, 1., Progress), -4);
        }
        else if (bChargeReleased && CityMageHeavyCast)
        {
            if (MotionAge < PushAfterTransfer)
            {
                const double Push = FMath::SmoothStep(0., PushAfterTransfer, MotionAge);
                AddPose(CityMageHeavyCast.Get(), HoldPose, 1. - Push, HeavyHoldMotion);
                AddPose(CityMageHeavyCast.Get(), FMath::Lerp(UltimatePushPose, UltimateReleasePose, Push), Push, HeavyPushMotion);
                bHeavyCore = true;
                CoreEnergy = 1. - Push;
            }
            else
            {
                const double Recover = FMath::Clamp((MotionAge - PushAfterTransfer) / UltimateRecoverSeconds, 0., 1.);
                AddPose(CityMageHeavyCast.Get(), FMath::Lerp(UltimateReleasePose, double(CityMageHeavyCast->GetPlayLength()), Recover),
                    1. - FMath::SmoothStep(.42, 1., Recover), HeavyPushMotion);
            }
        }
        else if (CityMageHeavyCast && !CityMageStoredCharges.IsEmpty())
        {
            const double UntilRelease = StoredVolley ? StoredVolley->Fire - Playhead : UltimateReleaseLead;
            const double Push = 1. - FMath::SmoothStep(0., UltimateReleaseLead, UntilRelease);
            AddPose(CityMageHeavyCast.Get(), HoldPose, 1. - Push, HeavyHoldMotion);
            AddPose(CityMageHeavyCast.Get(), FMath::Lerp(UltimatePushPose, UltimateReleasePose, Push), Push, HeavyPushMotion);
            bHeavyCore = true;
            CoreEnergy = 1.;
        }
        else if (Windup && CityMageHeavyCast)
        {
            const double Start = CityMageChargeStart(*Windup);
            const double Deadline = BreachAttackEnd(*Windup);
            const double Gather = FMath::SmoothStep(Start, FMath::Min(Start + .72, Deadline), Playhead);
            AddPose(CityMageHeavyCast.Get(), FMath::Lerp(UltimateGatherPose, HoldPose, Gather),
                FMath::SmoothStep(0., .28, Playhead - Start), HeavyHoldMotion);
            bHeavyCore = true;
            CoreEnergy = .85 * FMath::SmoothStep(.27, 1., Gather);
            StaffEnergy = FMath::SmoothStep(0., 1., Gather);
        }
        else if (bChargeDispersing && CityMageHeavyCast)
        {
            CoreEnergy = 1. - FMath::SmoothStep(0., UltimateDisperseSeconds, MotionAge);
            bHeavyCore = true;
            AddPose(CityMageHeavyCast.Get(), HoldPose, CoreEnergy, HeavyHoldMotion);
        }
        else if (CityMageCast && !CityCars)
        {
            double BestOffset = TNumericLimits<double>::Max();
            FJXCityMagePoseSample AttackPose;
            if (bEntranceHover && Playhead >= Phase->FirstBossAttack - .34 && Playhead < Phase->FirstBossAttack)
            {
                const double Age = Playhead - (Phase->FirstBossAttack - .34);
                const int32 Cue = Notes.IndexOfByPredicate([](const FNote& Note) { return Note.Id == CityEntranceCueName(); });
                const double Fraction = FMath::Clamp(Age / .34, 0., 1.);
                AddPose(CityMageCast.Get(), FlyingAttackReleasePose * Fraction, FMath::SmoothStep(0., .11, Age), Cue);
            }
            for (const FBreachVolley& Volley : BreachVolleys)
            {
                if (Volley.bResolved || Volley.bInterrupted || Volley.bStopped || Volley.bGuardCounterCore ||
                    IsHeavyTransferCue(Volley) || IsEmpoweredGuard(Volley)) continue;
                const double WindupSeconds = CityMageNormalCastLead(Volley);
                const double Recovery = CityMageNormalCastRecovery(Volley);
                const double Until = Volley.Fire - Playhead;
                if (Until > WindupSeconds || Until <= -Recovery || FMath::Abs(Until) >= BestOffset) continue;
                BestOffset = FMath::Abs(Until);
                const double Charge = FMath::Clamp(1. - Until / WindupSeconds, 0., 1.);
                const double Sample = Until >= 0. ? FlyingAttackReleasePose * Charge :
                    FMath::Lerp(FlyingAttackReleasePose, double(CityMageCast->GetPlayLength()), -Until / Recovery);
                const double Weight = FMath::SmoothStep(0., .11, WindupSeconds - Until) *
                    (1. - FMath::SmoothStep(Recovery * .20, Recovery, -Until));
                AttackPose = {CityMageCast.Get(), Sample, float(Weight), Volley.Cue};
                CoreEnergy = Until > 0. ? FMath::SmoothStep(.10, 1., Charge) : 0.;
            }
            AddPose(AttackPose.Clip, AttackPose.Seconds, AttackPose.Weight, AttackPose.Motion);
        }
    }
    if (RecoilWeight > 0.)
    {
        for (auto& Sample : PoseFrame) Sample.Weight *= float(1.-RecoilWeight);
        LocomotionWeight *= 1.-RecoilWeight;
        UAnimSequence* Hit=CityMageHitPose.Get();
        PoseFrame.Add({Hit, Hit->GetPlayLength()*HitAge/HitPoseDuration, float(RecoilWeight), CityMageHitSerial});
    }
    if (LocomotionWeight > .001 && CityMageIdle && CityMageFlightClips.Num() == 8)
    {
        double Flight = bEntranceHover ? 0. : FMath::SmoothStep(18., 105., CityMageFlightSpeed.Size2D());
        for (const auto& Arm : Hands)
            if (Arm.Weight > 0.f) Flight *= 1. - .90 * FMath::SmoothStep(0., .24, Arm.Phase) *
                (1. - FMath::SmoothStep(4.22, 5., Arm.Phase));
        double LoopPhase = FMath::Fmod(Playhead / 1.25, 1.);
        if (bEntranceFlying)
        {
            const double FlightAge = Playhead - Phase->GetMageEntranceFlightStartTime();
            const double UntilArrival = Phase->GetMageEntranceArriveTime() - Playhead;
            Flight = FMath::SmoothStep(0., .40, FlightAge) * FMath::SmoothStep(0., .65, UntilArrival);
            LoopPhase = FMath::Fmod(FlightAge / 1.08, 1.);
        }
        const double Sector = bEntranceFlying ? 0. :
            FMath::Fmod(FMath::Atan2(CityMageFlightSpeed.Y, CityMageFlightSpeed.X) / (UE_DOUBLE_PI / 4.) + 8., 8.);
        const int32 First = FMath::FloorToInt(Sector);
        const double Between = Sector - First;
        const auto AddLoop = [&PoseFrame, LoopPhase, LocomotionWeight](UAnimSequence* Clip, double Weight)
        {
            if (Clip && Weight > .001)
                PoseFrame.Add({Clip, LoopPhase * Clip->GetPlayLength(), float(Weight * LocomotionWeight)});
        };
        AddLoop(CityMageIdle, 1. - Flight);
        AddLoop(CityMageFlightClips[First], Flight * (1. - Between));
        AddLoop(CityMageFlightClips[(First + 1) % 8], Flight * Between);
    }
    if (auto* Animation = Cast<UJXCityMageAnimInstance>(Body->GetAnimInstance()))
    {
        Animation->SetPoseFrame(PoseFrame, FrameDelta, bDefeated || RecoilWeight >= 1.);
        for (auto& Arm : Hands)
        {
            if (bChargeInterrupted) Arm.Weight *= FMath::SmoothStep(.24, UltimateInterruptSeconds, MotionAge);
            Arm.Weight *= float(1.-RecoilWeight);
            Animation->SetThrowPose(Arm);
        }
    }

    const double HeavyEnergy = bHeavyCore ? FMath::Max(CoreEnergy, StaffEnergy) : 0.;
    UpdateCityMageStaff(*Body, HeavyEnergy > .01, HeavyEnergy);
    UpdateCityMageChargeCore(*Body, CoreEnergy, bHeavyCore);
#if PLATFORM_WINDOWS
    // SetSharpRefraction only overrides the Windows MSAA blur setting.
    if (CityCars)
    {
        // Several warnings, a released vehicle and a hand charge can overlap.
        // Hold one override for this encounter until the last of those effects finishes.
        const bool bActive = (CityMageStaffFX.IsValid() && !CityMageStaffFX->IsComplete()) ||
            CityCars->Casts.ContainsByPredicate([](const auto& Cast){ return !Cast.Flames.IsEmpty(); }) ||
            BreachVolleys.ContainsByPredicate([](const auto& V){ return !V.CityCarFlames.IsEmpty() || V.CityMageProjectileStaff.IsValid(); });
        if (CityCars->bRefracting != bActive)
        {
            CityCars->bRefracting = bActive;
            JXCarThrow::SetSharpRefraction(*this, bActive);
        }
    }
#endif
}

bool AJXWallConcert::StyleCityMageProjectile(FBreachVolley& Volley)
{
    UStaticMeshComponent* Ball = Volley.Ball.Get();
    UStaticMeshComponent* Car = Volley.CityMageNormalCore.Get();
    if (!Ball || !Car || !CityCars) return false;
    if (Car->GetAttachParent() != Ball)
    {
        // Only the invisible proxy owns guard, damage and wall contacts. Carry the
        // already marked vehicle and its live smoke across the release frame.
        Car->AttachToComponent(Ball, FAttachmentTransformRules::KeepWorldTransform);
        // Lock the visual endpoint once. A full sedan cannot share the fist-sized
        // proxy's endpoint at the player's chest without crossing the headset.
        // Retain the aim offsets and never steer after a dodge.
        const FVector Forward = RoomFrame.GetUnitAxis(EAxis::X);
        const double Approach = FVector::DotProduct(Volley.Origin - Volley.Target, Forward);
        const double Radius = Car->GetStaticMesh()->GetBounds().SphereRadius * Volley.CarRelease.GetScale3D().GetAbsMax();
        const double Standoff = FMath::Min(1.75 * Radius, .4 * FMath::Max(0., Approach));
        // A player looking up at the airborne mage would otherwise see the car
        // dive under the guard. Sample elevation at release, bounded by the
        // room opening, without pulling cars sideways or down on a head turn.
        FVector Eye, Look;
        ViewGuard(Eye, Look);
        const double Rise = FMath::Clamp(Look.Z / FMath::Max(.01, Look.Size2D()), 0., .50);
        Volley.CarDisplayTarget = Volley.Target + (Forward + FVector::UpVector * Rise) * Standoff;
        Ball->SetRenderInMainPass(false);
        Ball->SetRenderInDepthPass(false);
        if (UStaticMeshComponent* Trail = Volley.Trail.Get())
        {
            Trail->SetRenderInMainPass(false);
            Trail->SetRenderInDepthPass(false);
        }
    }
    if (IsEmpoweredGuard(Volley) && Volley.CityMagePromotedAt < 0.)
    {
        Volley.CityMagePromotedAt = FMath::Max(Playhead, Volley.Fire);
        if (auto* Staff = JXCarThrow::CreateFX(*this, *Car, CityCarStaffSystem ? CityCarStaffSystem.Get() : CityMageStaffSystem.Get()))
        {
            Volley.CityMageProjectileStaff = Staff;
            UE_LOG(LogTemp, Display, TEXT("JX_THROW empowered cue=%d staff=%s at=%.3f"),
                Volley.Cue, *GetNameSafe(Staff->GetAsset()), Volley.CityMagePromotedAt);
        }
    }
    return true;
}

void AJXWallConcert::UpdateCityMageProjectile(FBreachVolley& Volley, double Alpha)
{
    UStaticMeshComponent* Ball = Volley.Ball.Get();
    UStaticMeshComponent* Car = Volley.CityMageNormalCore.Get();
    if (!Ball || !Car) return;
    FVector Eye, Forward;
    ViewGuard(Eye, Forward);
    FTransform Pose = JXCarThrow::Flight(Volley.CarRelease, Volley.CarDisplayTarget, Alpha,
        Volley.Arrival - Volley.Fire, Volley.CarSpin);
    if (Volley.WaterIntercept) Pose.SetLocation(Volley.WaterIntercept->Display);
    const bool bVisible = Ball->IsVisible() && Alpha < 1.;
    Car->SetVisibility(bVisible);
    if (bVisible) JXCarThrow::Place(*Car, Pose);
    JXCarThrow::Wrap(*Car, Volley.CityMageNormalProjectile.Get(), Volley.CityCarFlames, Volley.CityMageProjectileStaff.Get(),
        JXCarThrow::Release + Playhead - Volley.Fire, Eye, bVisible);
}

void AJXWallConcert::ClearCityMageProjectile(FBreachVolley& Volley)
{
    JXCarThrow::ClearFlames(Volley.CityCarFlames);
    DestroyCityMageComponent(*this, Volley.CityMageNormalProjectile);
    DestroyCityMageComponent(*this, Volley.CityMageProjectileStaff);
    DestroyCityMageComponent(*this, Volley.CityMageNormalCore);
}
