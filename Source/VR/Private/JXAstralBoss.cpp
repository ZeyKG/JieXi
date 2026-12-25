#include "JXWallConcert.h"

#include "B1DualGunActor.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "LocalVertexFactory.h"
#include "NiagaraSystem.h"
#include "PSOPrecache.h"
#include "ProceduralMeshComponent.h"

namespace
{
void SetBossEyeReveal(USkeletalMeshComponent* Eyes, float Opacity)
{
    if (!Eyes) return;
    for (int32 Slot = 0; Slot < Eyes->GetNumMaterials(); ++Slot)
    {
        UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Eyes->GetMaterial(Slot));
        if (!MID && Opacity < 1.f)
        {
            MID = Eyes->CreateDynamicMaterialInstance(Slot);
        }
        if (MID) MID->SetScalarParameterValue(TEXT("EntranceVisibility"), Opacity);
    }
}

// Intersect a swept sphere with a posed bone capsule. All hit parameters use the
// original segment, so passes through the hands, head and torso can be ordered.
double CapsuleEntry(const FVector& Start, const FVector& Delta, const FVector& A, const FVector& B, double Radius)
{
    if (FMath::PointDistToSegmentSquared(Start,A,B) <= Radius*Radius) return 0.;
    double First = 2.;
    const double Speed2 = Delta.SizeSquared();
    if (Speed2 <= UE_DOUBLE_SMALL_NUMBER) return First;
    const auto TestQuadratic = [&](double Q, double V, double C, const auto& Accept)
    {
        if (Q <= UE_DOUBLE_SMALL_NUMBER) return;
        const double D = V*V-Q*C;
        if (D < 0.) return;
        const double T = (-V-FMath::Sqrt(D))/Q;
        if (T >= 0. && T <= 1. && T < First && Accept(T)) First = T;
    };
    for (const FVector& Tip : { A,B })
    {
        const FVector Offset = Start-Tip;
        TestQuadratic(Speed2,FVector::DotProduct(Offset,Delta),Offset.SizeSquared()-Radius*Radius,
            [](double){ return true; });
    }
    const FVector Axis = B-A;
    const double Length = Axis.Size();
    if (Length <= UE_DOUBLE_SMALL_NUMBER) return First;
    const FVector Normal = Axis/Length;
    const FVector P = Start-A;
    const double AlongP = FVector::DotProduct(P,Normal);
    const double AlongD = FVector::DotProduct(Delta,Normal);
    const FVector PerpP = P-AlongP*Normal, PerpD = Delta-AlongD*Normal;
    TestQuadratic(PerpD.SizeSquared(),FVector::DotProduct(PerpP,PerpD),PerpP.SizeSquared()-Radius*Radius,
        [&](double T){const double Axial = AlongP+T*AlongD; return Axial >= 0. && Axial <= Length;});
    return First;
}
}

bool AJXWallConcert::IsAstralBossStage() const
{
    static const FName AstralMap(TEXT("L_JX_OutdoorAstral"));
    return Songs.IsValidIndex(Song) && Songs[Song].World.ToSoftObjectPath().GetAssetFName() == AstralMap;
}

AB1DualGunActor* AJXWallConcert::GetAstralBoss() const
{
    return IsValid(Boss) ? Cast<AB1DualGunActor>(Boss) : nullptr;
}

void AJXWallConcert::SetAstralEntranceMaterials(float Opacity)
{
    if (Opacity >= 1.f)
    {
        RestoreAstralEntranceMaterials();
        return;
    }
    AB1DualGunActor* B1 = GetAstralBoss();
    if (!B1 || AstralEntranceVariants.Num() != 3) return;
    if (AstralEntranceMIDs.IsEmpty())
    {
        USkeletalMeshComponent* Parts[] = {B1->Body.Get(), B1->LeftWeapon.Get(), B1->RightWeapon.Get()};
        for (int32 I = 0; I < UE_ARRAY_COUNT(Parts); ++I)
        {
            AstralEntranceOriginals.Add(Parts[I]->GetMaterial(0));
            UMaterialInterface* Variant = AstralEntranceVariants[I].Get();
            AstralEntranceMIDs.Add(Variant ? Parts[I]->CreateDynamicMaterialInstance(0, Variant) : nullptr);
        }
    }
    for (UMaterialInstanceDynamic* Material : AstralEntranceMIDs)
        if (Material) Material->SetScalarParameterValue(TEXT("EntranceVisibility"), Opacity);
    SetBossEyeReveal(B1->GetAstralEyes(), Opacity);
}

void AJXWallConcert::RestoreAstralEntranceMaterials()
{
    if (AB1DualGunActor* B1 = GetAstralBoss())
    {
        if (AstralEntranceOriginals.Num() == 3)
        {
            B1->Body->SetMaterial(0, AstralEntranceOriginals[0]);
            B1->LeftWeapon->SetMaterial(0, AstralEntranceOriginals[1]);
            B1->RightWeapon->SetMaterial(0, AstralEntranceOriginals[2]);
        }
        SetBossEyeReveal(B1->GetAstralEyes(), 1.f);
    }
    AstralEntranceOriginals.Reset();
    AstralEntranceMIDs.Reset();
}

bool AJXWallConcert::PrepareAstralBoss(ULevel* Level)
{
    if (!Level) return false;
    AB1DualGunActor* Performer = nullptr;
    for (AActor* Actor : Level->Actors)
    {
        if (!IsValid(Actor) || !Actor->ActorHasTag(TEXT("JX_AstralDualGunBoss"))) continue;
        AB1DualGunActor* Candidate = Cast<AB1DualGunActor>(Actor);
        if (!Candidate || Performer) return false;
        Performer = Candidate;
    }
    if (!Performer) return false;
    Performer->ResolveActionAssets();
    if (!Performer->PerformanceSet || !Performer->Body->GetSkeletalMeshAsset() ||
        !Performer->LeftWeapon->GetSkeletalMeshAsset() || !Performer->RightWeapon->GetSkeletalMeshAsset()) return false;

    const TSoftClassPtr<AActor> BoltAsset(FSoftObjectPath(
        TEXT("/Game/VFX/Bullet/Astral/BP_T1_HissBoltVisual.BP_T1_HissBoltVisual_C")));
    AstralBoltVisualClass = BoltAsset.LoadSynchronous();
    if (!AstralBoltVisualClass)
        UE_LOG(LogTemp, Warning, TEXT("Astral boss bolt visual is unavailable: %s"), *BoltAsset.ToString());
    AstralChargeSystem = LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/VFX/Bullet/Astral/NS_T1_HeavyEyeChargeEnhanced.NS_T1_HeavyEyeChargeEnhanced"));
    AstralFlightSystem = LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/VFX/Bullet/Astral/NS_T1_HeavyEyeFlightEnhanced.NS_T1_HeavyEyeFlightEnhanced"));
    AstralDeathSystem = LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/VFX/Bullet/Astral/NS_T1_BossDeathThunder.NS_T1_BossDeathThunder"));
    if (!AstralChargeSystem || !AstralFlightSystem)
        UE_LOG(LogTemp, Warning, TEXT("Astral heavy eye Niagara charge=%s flight=%s"),*GetNameSafe(AstralChargeSystem),*GetNameSafe(AstralFlightSystem));

    Performer->bPreviewLoop = Performer->bPerformancePreview = false;
    Performer->bUseActionTravel = false;
    Performer->SetExternalPatrol(true);
    Performer->ResetBoss();
    for (USkeletalMeshComponent* Mesh : { Performer->Body.Get(),Performer->LeftWeapon.Get(),Performer->RightWeapon.Get() })
    {
        Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        Mesh->SetLightingChannels(true,true,true);
    }
    if (USkeletalMeshComponent* Eyes = Performer->GetAstralEyes())
    {
        Eyes->SetLightingChannels(true,true,true);
    }
    // Outside the player room the old fill no longer reaches the performer.
    // A low-intensity character-only light keeps the stride readable against the dark steps.
    auto* Fill = NewObject<UPointLightComponent>(Performer,NAME_None,RF_Transient);
    Fill->SetupAttachment(Performer->GetRootComponent());
    // The attachment offset scales with B1, but the light radius is in world cm.
    // Keep the soft key in front of the chest even on the oversized Astral rig.
    const float Scale = FMath::Max(1.f,float(Performer->GetActorScale3D().GetAbs().Z));
    Fill->SetRelativeLocation(FVector(-21.,42.,77.));
    Fill->SetMobility(EComponentMobility::Movable);
    Fill->SetUseInverseSquaredFalloff(false);
    Fill->SetLightFalloffExponent(2.35f);
    Fill->SetIntensity(1.55f);
    Fill->SetAttenuationRadius(130.f*Scale);
    Fill->SetSourceRadius(13.f*Scale);
    Fill->SetLightColor(FLinearColor(.70f,.77f,.95f));
    Fill->SetCastShadows(false);
    Fill->SetLightingChannels(false,false,true);
    Performer->AddInstanceComponent(Fill);
    Fill->RegisterComponent();
    Boss = Performer;
    // The shared patrol solver needs a stable body center. Actual projectiles
    // use the animated crown on the releasing hand via AstralMuzzleLocation.
    Muzzle = NewObject<USceneComponent>(Performer,NAME_None,RF_Transient);
    Muzzle->SetupAttachment(Performer->GetRootComponent());
    Muzzle->SetRelativeLocation(FVector(0.,0.,50.));
    Performer->AddInstanceComponent(Muzzle);
    Muzzle->RegisterComponent();
    GuardRippleMaterial = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/VFX/Bullet/Astral/M_B1_BodyGuardFilm.M_B1_BodyGuardFilm"));
    GuardDischargeMaterial = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/VFX/Bullet/Astral/M_B1_BodyGuardDischarge.M_B1_BodyGuardDischarge"));
    for (UMaterialInterface* Material : {GuardRippleMaterial.Get(),GuardDischargeMaterial.Get()})
    {
        if (!Material) continue;
        // A short impact can finish before an uncached material's first draw.
        Material->EnsureIsComplete();
        Material->PrecachePSOs(&FLocalVertexFactory::StaticType, FPSOPrecacheParams{});
    }
    UE_LOG(LogTemp,Display,TEXT("JX_ASTRAL performer=%s body=%s left=%s right=%s"),
        *Performer->GetPathName(),*GetNameSafe(Performer->Body->GetSkeletalMeshAsset()),
        *GetNameSafe(Performer->LeftWeapon->GetSkeletalMeshAsset()),*GetNameSafe(Performer->RightWeapon->GetSkeletalMeshAsset()));
    return true;
}

FVector AJXWallConcert::AstralMuzzleLocation(EB1GunHand Hand) const
{
    const AB1DualGunActor* Performer = GetAstralBoss();
    if (!Performer) return Muzzle ? Muzzle->GetComponentLocation() : RoomFrame.GetLocation();
    USkeletalMeshComponent* Gun = Hand == EB1GunHand::Left ? Performer->LeftWeapon.Get() : Performer->RightWeapon.Get();
    Gun->TickAnimation(0.f,false);
    Gun->RefreshBoneTransforms();
    Gun->UpdateComponentToWorld();
    static const FName MuzzleSocket(TEXT("Muzzle"));
    if (Gun->DoesSocketExist(MuzzleSocket)) return Gun->GetSocketLocation(MuzzleSocket);
    // Eight moving cells ring the empty barrel center. The front face is 1.3782
    // local cm beyond their pivots in the imported JieXiang mesh (X = 12.6000).
    static const FName Crown[] = {TEXT("Cell_17"),TEXT("Cell_18"),TEXT("Cell_19"),TEXT("Cell_20"),
        TEXT("Cell_21"),TEXT("Cell_22"),TEXT("Cell_23"),TEXT("Cell_24")};
    FVector Center = FVector::ZeroVector;
    for (const FName Cell : Crown)
        Center += Gun->GetSocketLocation(Cell);
    return Center/UE_ARRAY_COUNT(Crown) + Gun->GetComponentTransform().TransformVector(FVector(1.3782,0.,0.));
}

FVector AJXWallConcert::AstralChestLocation() const
{
    if (const AB1DualGunActor* B1 = GetAstralBoss()) return B1->Body->GetSocketLocation(TEXT("Spine2"));
    return Muzzle ? Muzzle->GetComponentLocation() : RoomFrame.GetLocation();
}

FVector AJXWallConcert::AstralHeadLocation() const
{
    if (const AB1DualGunActor* B1 = GetAstralBoss()) return B1->Body->GetSocketLocation(TEXT("HeadTop_End"));
    return AstralChestLocation();
}

bool AJXWallConcert::AstralBodyContact(const FVector& Start, const FVector& End, double Radius, FAstralGuardHit& Hit) const
{
    const AB1DualGunActor* B1 = GetAstralBoss();
    if (!B1 || B1->IsHidden()) return false;
    struct FBoneCapsule { FName A, B; double Radius; };
    static const FBoneCapsule Segments[] = {
        {TEXT("Neck"),TEXT("head"),4.5},{TEXT("head"),TEXT("HeadTop_End"),5.5},
        {TEXT("Hips"),TEXT("Spine1"),8.7},{TEXT("Spine1"),TEXT("Spine2"),9.0},
        {TEXT("Spine2"),TEXT("Neck"),7.2},{TEXT("LeftArm"),TEXT("RightArm"),5.5},
        {TEXT("LeftArm"),TEXT("LeftForeArm"),3.7},{TEXT("LeftForeArm"),TEXT("LeftHand"),3.0},
        {TEXT("LeftHand"),TEXT("LeftHandMiddle2"),2.8},
        {TEXT("RightArm"),TEXT("RightForeArm"),3.7},{TEXT("RightForeArm"),TEXT("RightHand"),3.0},
        {TEXT("RightHand"),TEXT("RightHandMiddle2"),2.8},
        {TEXT("LeftUpLeg"),TEXT("LeftLeg"),5.0},{TEXT("LeftLeg"),TEXT("LeftFoot"),3.6},
        {TEXT("RightUpLeg"),TEXT("RightLeg"),5.0},{TEXT("RightLeg"),TEXT("RightFoot"),3.6},
        {TEXT("LeftFoot"),TEXT("LeftToeBase"),3.0},{TEXT("RightFoot"),TEXT("RightToeBase"),3.0}
    };
    const FVector Travel = End-Start;
    const double Scale = B1->Body->GetComponentScale().GetAbsMax();
    bool bTouched = false;
    for (const FBoneCapsule& S : Segments)
    {
        const FVector A = B1->Body->GetSocketLocation(S.A);
        const FVector B = B1->Body->GetSocketLocation(S.B);
        const double BodyRadius = Scale*S.Radius*1.18;
        const double T = CapsuleEntry(Start, Travel, A, B, FMath::Max(0.,Radius) + BodyRadius);
        if (T >= Hit.Fraction-1.e-6) continue;
        const FVector Center = Start + Travel*T;
        const FVector AxisPoint = FMath::ClosestPointOnSegment(Center,A,B);
        Hit.Fraction = T;
        Hit.Normal = (Center-AxisPoint).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER,-Travel.GetSafeNormal());
        Hit.Point = AxisPoint + Hit.Normal*BodyRadius;
        Hit.AxisA = A;
        Hit.AxisB = B;
        Hit.Radius = BodyRadius;
        Hit.Bone = S.A==TEXT("LeftArm") && S.B==TEXT("RightArm") ? FName(TEXT("Spine2")) : S.A;
        bTouched = true;
    }
    return bTouched;
}
