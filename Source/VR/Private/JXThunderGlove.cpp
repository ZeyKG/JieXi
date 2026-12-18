#include "JXThunderGlove.h"
#include "JXAstralGuardRipple.h"

#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LocalVertexFactory.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Math/RotationMatrix.h"
#include "NatureArc.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstanceController.h"
#include "ProceduralMeshComponent.h"
#include "PSOPrecache.h"

namespace JXThunder
{
constexpr double Tau=2.*UE_DOUBLE_PI;
constexpr double PatchRadius=165.;
const FColor Blue(14,65,255), Ice(85,163,255), Pearl(169,198,255), Gold(255,139,42);

// The compact fist uses the original 5.55 s B2_1 timing and atlas frames.
constexpr float ChargeStart=1.32f;
constexpr float Charged=2.68f;
constexpr float Rebuild=.60f;
constexpr float LoopStart=116.f/30.f;
constexpr float LoopEnd=155.f/30.f;
constexpr float ReleaseGap=.065f;

float ChargeTime(float Age,int32 Side)
{
    const float Elapsed=FMath::Max(0.f,Age-ReleaseGap);
    if(Elapsed<Rebuild) return FMath::Lerp(ChargeStart,Charged,Elapsed/Rebuild);
    // Offset the two hands slightly after formation. Repeat only the charged
    // frames, keeping the original one-off flash out of the idle loop.
    const float T=Charged+(Elapsed-Rebuild)*(Side==0?1.f:1.065f);
    return T<LoopEnd ? T : LoopStart+FMath::Fmod(T-LoopEnd,LoopEnd-LoopStart);
}

double Fade(double Start,double End,double Age)
{
    return 1.-FMath::SmoothStep(Start,End,Age);
}

FVector Radial(const FVector& X,const FVector& Y,double Angle)
{
    double S,C;
    FMath::SinCos(&S,&C,Angle);
    return X*C+Y*S;
}

template<class T>
T* NewMesh(AActor& Owner,FName Name,UMaterialInterface* Material)
{
    T* Mesh=NewObject<T>(&Owner,Name,RF_Transient);
    Mesh->SetupAttachment(Owner.GetRootComponent());
    Mesh->SetAbsolute(true,true,true);
    Mesh->SetMobility(EComponentMobility::Movable);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCanEverAffectNavigation(false);
    Mesh->SetGenerateOverlapEvents(false);
    Mesh->SetCastShadow(false);
    Mesh->SetVisibility(false);
    Mesh->SetMaterial(0,Material);
    Owner.AddInstanceComponent(Mesh);
    Mesh->RegisterComponent();
    return Mesh;
}

UNiagaraComponent* NewEffect(AActor& Owner,UNiagaraSystem* Asset,FName Name=NAME_None)
{
    auto* FX=NewObject<UNiagaraComponent>(&Owner,Name,RF_Transient);
    FX->SetupAttachment(Owner.GetRootComponent());
    FX->SetAbsolute(true,true,true);
    FX->SetMobility(EComponentMobility::Movable);
    FX->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    FX->SetCanEverAffectNavigation(false);
    FX->SetGenerateOverlapEvents(false);
    FX->SetCastShadow(false);
    FX->SetAutoActivate(false);
    FX->SetAutoDestroy(false);
    FX->SetAllowScalability(false);
    FX->SetVisibility(false);
    FX->SetAsset(Asset);
    Owner.AddInstanceComponent(FX);
    FX->RegisterComponent();
    return FX;
}

void Present(UNiagaraComponent& FX,const FTransform& Pose)
{
    FX.SetWorldTransform(Pose);
    FX.SetVisibility(true);
    if(!FX.IsActive())
    {
        const bool bReused=FX.GetSystemInstanceController().IsValid();
        FX.Activate(true);
        if(!FX.IsActive()) return;
        // Activate alone keeps stateless spawn history across pooled uses.
        if(bReused)
        {
            const auto Controller=FX.GetSystemInstanceController();
            if(Controller && Controller->IsValid())
                Controller->Reset(FNiagaraSystemInstance::EResetMode::ResetAll);
        }
        // Prime the time-zero burst even on a single presented frame.
        FX.AdvanceSimulation(1,.001f);
    }
    else if(FX.IsPaused()) FX.SetPaused(false);
}

void Freeze(UNiagaraComponent* FX)
{
    if(!FX) return;
    FX->SetVisibility(false);
    if(FX->IsActive() && !FX->IsPaused()) FX->SetPaused(true);
}

void Stop(UNiagaraComponent* FX)
{
    if(!FX) return;
    FX->SetVisibility(false);
    if(FX->IsActive() || FX->IsComponentTickEnabled()) FX->DeactivateImmediate();
}
}

// A single recycled triangle list per material. Store positions relative to the
// eye for precision, with one shared world-space geometry for both stereo views.
struct FJXThunderBatch
{
    TWeakObjectPtr<UProceduralMeshComponent> Mesh;
    FVector Eye=FVector::ZeroVector, Right=FVector::RightVector, Up=FVector::UpVector;
    TArray<FVector> P;
    TArray<FVector2D> UV, Shape;
    TArray<FColor> Colors;
    int32 Capacity=0, Used=0;

    void Begin(const FVector& View,const FRotator& Rot)
    {
        Eye=View;
        Right=Rot.RotateVector(FVector::RightVector);
        Up=Rot.RotateVector(FVector::UpVector);
        Used=0;
    }

    void Quad(const FVector& A,const FVector& B,const FVector& C,const FVector& D,
        FColor Color,double Start,double End,double Profile)
    {
        if(FMath::Max(Start,End)<.001 || Used>=16384) return;
        if(Used==P.Num())
        {
            const int32 Size=FMath::Max(8,Used*2);
            P.SetNumZeroed(Size);
            UV.SetNumZeroed(Size);
            Shape.SetNumZeroed(Size);
            Colors.SetNumZeroed(Size);
            for(int32 I=Used;I<Size;I+=4)
            {
                UV[I]={-1.,-1.}; UV[I+1]={-1.,1.}; UV[I+2]={1.,1.}; UV[I+3]={1.,-1.};
            }
        }
        P[Used]=A-Eye; P[Used+1]=B-Eye; P[Used+2]=C-Eye; P[Used+3]=D-Eye;
        Shape[Used]=Shape[Used+1]=FVector2D(Start,Profile);
        Shape[Used+2]=Shape[Used+3]=FVector2D(End,Profile);
        Colors[Used]=Colors[Used+1]=Colors[Used+2]=Colors[Used+3]=Color;
        Used+=4;
    }

    void Sheet(const FVector& Origin,const FVector& X,const FVector& Y,FColor Color,double Energy,double Profile)
    {
        Quad(Origin-X-Y,Origin-X+Y,Origin+X+Y,Origin+X-Y,Color,Energy,Energy,Profile);
    }

    void Glow(const FVector& At,double Size,FColor Color,double Energy,double Profile=1.)
    {
        Sheet(At,Right*Size,Up*Size,Color,Energy,Profile);
    }

    void Line(const FVector& A,const FVector& B,double Width,FColor Tint,double Start,double End)
    {
        const FVector W=FVector::CrossProduct(B-A,A-Eye).GetSafeNormal(UE_SMALL_NUMBER,Right)*Width;
        Quad(A-W,A+W,B+W,B-W,Tint,Start,End,0.);
    }

    void Show()
    {
        if(!Mesh.IsValid()) return;
        Mesh->SetVisibility(Used>0);
        if(!Used) return;
        Mesh->SetWorldLocation(Eye);
        // Make spare triangles degenerate. Only a new high-water mark changes topology.
        for(int32 I=Used;I<P.Num();++I) P[I]=FVector::ZeroVector;
        if(Capacity!=P.Num())
        {
            Capacity=P.Num();
            TArray<int32> Indices;
            Indices.Reserve(Capacity*3/2);
            for(int32 I=0;I<Capacity;I+=4) Indices.Append({I,I+1,I+2,I+2,I+3,I});
            Mesh->CreateMeshSection(0,P,Indices,{},UV,Shape,{},{},Colors,{},false);
        }
        else Mesh->UpdateMeshSection(0,P,{},UV,Shape,{},{},Colors,{});
    }

    void Hide()
    {
        if(Mesh.IsValid()) Mesh->SetVisibility(false);
    }
};

bool FJXThunderGlove::Initialize(AActor& Owner)
{
    using namespace JXThunder;
    const auto Load=[](const TCHAR* Name)
    {
        return LoadObject<UMaterialInterface>(nullptr,*FString::Printf(TEXT("/Game/VFX/Bullet/GloveThunder/%s.%s"),Name,Name));
    };
    UMaterialInterface* Arc=Load(TEXT("M_ThunderArc"));
    UMaterialInterface* Film=LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/VFX/YS1/Materials/M_YS1_AstralMembrane.M_YS1_AstralMembrane"));
    UMaterialInterface* Ripple=LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/VFX/Bullet/Astral/M_B1_BodyGuardFilm.M_B1_BodyGuardFilm"));
    UMaterialInterface* DischargeLayer=LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/VFX/Bullet/Astral/M_B1_BodyGuardDischarge.M_B1_BodyGuardDischarge"));
    UStaticMesh* SleeveMesh=LoadObject<UStaticMesh>(nullptr,
        TEXT("/Game/VFX/YS1/Meshes/SM_YS1_Gauntlet.SM_YS1_Gauntlet"));
    UMaterialInterface* SleeveArcs=LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/VFX/YS1/Materials/M_YS1_Gauntlet.M_YS1_Gauntlet"));
    UNiagaraSystem* Charge=LoadObject<UNiagaraSystem>(nullptr,
        TEXT("/Game/VFX/YS1/NS_YS1_Fist.NS_YS1_Fist"));
    // Read the original blueprint's artwork and tuning without starting its
    // autonomous world trace. The concert already owns the advancing endpoint.
    UClass* ArcClass=LoadClass<ANatureArc>(nullptr,TEXT("/Game/VFX/NatureTheory/ElectricArc/T3_1/BP_InteractiveArc.BP_InteractiveArc_C"));
    ArcStyle.Reset(ArcClass?ArcClass->GetDefaultObject<ANatureArc>():nullptr);
    const TCHAR* Variants[]={TEXT("0104"),TEXT("0184"),TEXT("0760"),TEXT("1520")};
    for(int32 I=0;I<UE_ARRAY_COUNT(Variants);++I)
    {
        const FString Path=FString::Printf(TEXT("/Game/VFX/YS1/T31/NS_ArcContact_%s.NS_ArcContact_%s"),Variants[I],Variants[I]);
        ContactSystems[I].Reset(LoadObject<UNiagaraSystem>(nullptr,*Path));
        if(!ContactSystems[I].IsValid())
            UE_LOG(LogTemp,Warning,TEXT("JX_THUNDER missing %s, using native T3_1 sparks"),*Path);
    }
    BossContactOverlay.Reset(LoadObject<UNiagaraSystem>(nullptr,
        TEXT("/Game/VFX/YS1/T31/NS_ArcContact_6000.NS_ArcContact_6000")));
    if(!BossContactOverlay.IsValid())
        UE_LOG(LogTemp,Warning,TEXT("JX_THUNDER missing 6x boss overlay, using original NS_ArcContact"));
    UStaticMesh* Sphere=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    if(!Arc || !Film || !Ripple || !DischargeLayer || !SleeveMesh || !SleeveArcs ||
        !Charge || !ArcStyle.IsValid() || !ArcStyle->FilamentMaterial || !ArcStyle->ContactEffect || !Sphere)
    {
        UE_LOG(LogTemp,Warning,TEXT("JX_THUNDER incomplete assets (fist=%s flight=%s), keeping the regular glove"),
            *GetNameSafe(Charge),*GetNameSafe(ArcClass));
        return false;
    }
    Concert=&Owner;
    for(int32 Side=0;Side<2;++Side)
    {
        auto* FX=NewEffect(Owner,Charge,Side==0?TEXT("ThunderFistLeft"):TEXT("ThunderFistRight"));
        // All three emitters are stateless. A seek to the charged segment
        // can use a single simulation step even on the first frame of a loop.
        FX->SetForceSolo(true);
        FX->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
        FX->SetLockDesiredAgeDeltaTimeToSeekDelta(false);
        FX->SetSeekDelta(5.55f);
        FX->SetRandomSeedOffset(Side*73);
        FistFX[Side]=FX;
        auto* Sleeve=NewMesh<UStaticMeshComponent>(Owner,Side==0?TEXT("ThunderWrapLeft"):TEXT("ThunderWrapRight"),SleeveArcs);
        Sleeve->SetStaticMesh(SleeveMesh);
        Sleeve->SetBoundsScale(1.55f);
        Wrap[Side]=Sleeve;
        WrapCurrent[Side]=Sleeve->CreateDynamicMaterialInstance(0,SleeveArcs);
    }
    const FArc Left=TakeArc(), Right=TakeArc();
    // Procedural meshes don't collect their material PSOs until geometry is
    // submitted. Prepare the discharge during equip, before the first punch.
    FPSOPrecacheParams Params;
    Left.Mesh->SetupPrecachePSOParams(Params);
    ArcStyle->FilamentMaterial->PrecachePSOs(&FLocalVertexFactory::StaticType,Params);
    Arc->PrecachePSOs(&FLocalVertexFactory::StaticType,Params);
    FreeArcs.Add(Left);
    FreeArcs.Add(Right);
    Arcs=MakeShared<FJXThunderBatch>();
    Arcs->Mesh=NewMesh<UProceduralMeshComponent>(Owner,TEXT("ThunderPlasma"),Arc);
    Dome=NewMesh<UStaticMeshComponent>(Owner,TEXT("ThunderDome"),Film);
    Dome->SetStaticMesh(Sphere);
    Membrane=Dome->CreateDynamicMaterialInstance(0,Film);
    // Prepare the actual Astral contact geometry once. Turning and blocking
    // only update transforms and material time, even for overlapping strikes.
    for(int32 I=0; I<UE_ARRAY_COUNT(Waves); ++I)
    {
        FWave& W=Waves[I];
        auto* Mesh=NewMesh<UProceduralMeshComponent>(Owner,NAME_None,Ripple);
        Mesh->SetReceivesDecals(false);
        Mesh->SetBoundsScale(1.20f);
        W.Mesh=Mesh;
        W.Film=Mesh->CreateDynamicMaterialInstance(0,Ripple);
        W.Discharge=Mesh->CreateDynamicMaterialInstance(1,DischargeLayer);
        if(!W.Film.IsValid() || !W.Discharge.IsValid()) return false;
        JXAstralRipple::BuildSpherePatch(*Mesh,*W.Film.Get(),*W.Discharge.Get(),
            PatchRadius,PatchRadius*.52,7229+I*337);
    }
    bReady=Membrane.IsValid() && WrapCurrent[0].IsValid() && WrapCurrent[1].IsValid();
#if !PLATFORM_ANDROID
    // The simulated desktop sleeves can catch a little blue bounce. The passthrough
    // hands use only the emissive volume, without extra movable lights on the headset.
    for(int32 I=0;I<2;++I)
    {
        UPointLightComponent* Light=NewObject<UPointLightComponent>(&Owner,NAME_None,RF_Transient);
        Light->SetupAttachment(Owner.GetRootComponent());
        Light->SetMobility(EComponentMobility::Movable);
        Light->SetCastShadows(false);
        Light->SetLightingChannels(false,true,false);
        Light->SetIntensityUnits(ELightUnits::Candelas);
        Light->SetAttenuationRadius(21.f);
        Light->SetSourceRadius(4.f);
        Light->SetLightColor(FLinearColor(.115f,.26f,1.f));
        Light->SetVisibility(false);
        Owner.AddInstanceComponent(Light);
        Light->RegisterComponent();
        WristLight[I]=Light;
    }
#endif
    UE_LOG(LogTemp,Display,TEXT("JX_THUNDER initialized=%d fist=%s flight=%s contact=%s"),bReady,
        *Charge->GetName(),*ArcClass->GetName(),*ArcStyle->ContactEffect->GetName());
    return bReady;
}

void FJXThunderGlove::Reset()
{
    if(!bReady) return;
    Suspend();
    for(auto& FX:FistFX) JXThunder::Stop(FX.Get());
    bActive=false;
    Hands[0]=Hands[1]=FHand{};
    Time=0.f;
    ClearFlights();
    for(auto& Burst:Bursts) RecycleArc(Burst.Arc);
    Bursts.Reset();
}

void FJXThunderGlove::Suspend()
{
    if(!bReady) return;
    bFramePending=bGuarding=false;
    GuardTime=GuardWeight=0.f;
    PendingContacts.Reset();
    for(FWave& W:Waves)
    {
        W.Age=-1.f;
        if(W.Mesh.IsValid()) W.Mesh->SetVisibility(false);
    }
    for(auto& FX:FistFX) JXThunder::Freeze(FX.Get());
    const auto Hide=[](FArc& Arc)
    {
        if(Arc.Mesh.IsValid()) Arc.Mesh->SetVisibility(false);
        JXThunder::Freeze(Arc.Sparks.Get());
        JXThunder::Freeze(Arc.ContactOverlay.Get());
    };
    for(auto& Trail:Trails) Hide(Trail.Arc);
    for(auto& Burst:Bursts) Hide(Burst.Arc);
    Arcs->Hide();
    for(auto& Sleeve:Wrap) if(Sleeve.IsValid()) Sleeve->SetVisibility(false);
    for(auto& Light:WristLight) if(Light.IsValid()) Light->SetVisibility(false);
    if(Dome.IsValid()) Dome->SetVisibility(false);
}

void FJXThunderGlove::SetHand(int32 Side,const FVector& Wrist,const FVector& Axis,const FVector& FistCenter,double UnitsPerCm)
{
    FHand& H=Hands[Side];
    H.Wrist=Wrist;
    H.Axis=Axis;
    H.FistCenter=FistCenter;
    H.UnitsPerCm=UnitsPerCm;
    // Parallel transport keeps the artwork continuous as the arm rotates through vertical.
    H.Tangent=FVector::VectorPlaneProject(H.Tangent,Axis).GetSafeNormal();
    if(H.Tangent.IsNearlyZero())
    {
        FVector Other;
        Axis.FindBestAxisVectors(H.Tangent,Other);
    }
    H.bSubmitted=true;
}

void FJXThunderGlove::Discharge(int32 Side,const FVector& Fallback,const FVector& Forward)
{
    FHand& H=Hands[Side];
    H.Origin=Fallback;
    H.Aim=Forward;
    H.Age=0.f;
    H.bFired=true;
    JXThunder::Stop(FistFX[Side].Get());
    if(Wrap[Side].IsValid()) Wrap[Side]->SetVisibility(false);
    if(WristLight[Side].IsValid()) WristLight[Side]->SetVisibility(false);
}

void FJXThunderGlove::Launch(uint64 Order,int32 Side,const FVector& From)
{
    FTrail& Trail=Trails.AddDefaulted_GetRef();
    Trail.Side=Side;
    Trail.Order=Order;
    Trail.From=Hands[Side].Origin;
    Trail.Tip=From;
    Trail.Arc=TakeArc();
}

FJXThunderGlove::FArc FJXThunderGlove::TakeArc()
{
    if(!FreeArcs.IsEmpty()) return FreeArcs.Pop(EAllowShrinking::No);
    FArc Slot;
    UMaterialInterface* Art=ArcStyle->FilamentMaterial;
    auto* Mesh=JXThunder::NewMesh<UProceduralMeshComponent>(*Concert.Get(),NAME_None,Art);
    Mesh->SetTranslucentSortPriority(6);
    Slot.Mesh=Mesh;
    Slot.Material=Mesh->CreateDynamicMaterialInstance(0,Art);
    return Slot;
}

void FJXThunderGlove::RecycleArc(FArc& Slot)
{
    if(!Slot.Mesh.IsValid()) return;
    Slot.Mesh->SetVisibility(false);
    JXThunder::Stop(Slot.Sparks.Get());
    JXThunder::Stop(Slot.ContactOverlay.Get());
    FreeArcs.Add(Slot);
    Slot=FArc{};
}

void FJXThunderGlove::ClearFlights()
{
    for(FTrail& Trail:Trails) RecycleArc(Trail.Arc);
    Trails.Reset();
}

void FJXThunderGlove::Advance(uint64 Order,const FVector& Point,bool bEnd)
{
    for(FTrail& T:Trails)
    {
        if(T.Order!=Order || T.Released>=0.f) continue;
        T.Tip=Point;
        if(bEnd) T.Released=0.f;
        break;
    }
}

void FJXThunderGlove::TraceContact(int32 Side,const FVector& Point)
{
    // These targets resolve on input. Bridge the short gap without sending
    // an additional gameplay shot or starting a second contact effect.
    if(Side>=0 && Side<2 && Hands[Side].bFired)
        Trails.Add(FTrail{uint64(NextSeed+1),Hands[Side].Origin,Point,0.f,0.f,TakeArc(),Side});
}

void FJXThunderGlove::Impact(const FTransform& At,double Radius,bool bSmall)
{
    FImpact& B=Bursts.Add_GetRef(FImpact{At.GetLocation(),At.GetRotation().GetForwardVector(),
        Radius,bSmall,++NextSeed,0.f,TakeArc()});
    // UE stateless sprites expand in world units. Match the original five
    // emitter layers at each authored size, without scaling a sprite twice.
    const float Scale=At.GetScale3D().GetAbsMax();
    const int32 Variant=bSmall?(Scale<.144f?0:1):(Scale<1.14f?2:3);
    UNiagaraSystem* Art=ContactSystems[Variant].Get();
    // Only the overlay grows on bosses. Its 6x scale is baked into sprite
    // sizes and travel distances, independent of the stage's base contact.
    UNiagaraSystem* Overlay=(!bSmall && BossContactOverlay.IsValid())
        ? BossContactOverlay.Get() : ArcStyle->ContactEffect.Get();
    const FQuat Rot=FQuat(B.Normal,B.Seed*2.39996)*FRotationMatrix::MakeFromZ(B.Normal).ToQuat();
    const auto PlayLayer=[&](TWeakObjectPtr<UNiagaraComponent>& Slot,UNiagaraSystem* System,int32 Seed)
    {
        if(!System) return;
        if(!Slot.IsValid()) Slot=JXThunder::NewEffect(*Concert.Get(),System);
        if(Slot->GetAsset()!=System) Slot->SetAsset(System);
        Slot->SetRandomSeedOffset(Seed&65535);
        JXThunder::Present(*Slot.Get(),FTransform(Rot,B.Centre));
    };
    if(Art!=Overlay) PlayLayer(B.Arc.Sparks,Art,B.Seed);
    PlayLayer(B.Arc.ContactOverlay,Overlay,B.Seed^0x53A7);
    UE_LOG(LogTemp,Verbose,TEXT("JX_THUNDER hit small=%d scale=%.3f radius=%.3f contact=%s overlay=%s"),
        bSmall,Scale,Radius,*GetNameSafe(Art),*GetNameSafe(Overlay));
}

void FJXThunderGlove::Absorb(const FVector& Point)
{
    // Resolve against this frame's eye position after the tracking update.
    PendingContacts.Add(Point);
}

void FJXThunderGlove::BeginFrame(const FVector& Eye,const FRotator& Look,bool bGuard,const FVector& Centre,float Radius)
{
    bActive=bFramePending=true;
    BodyCentre=Centre;
    ShellRadius=Radius;
    bShowGuard=bGuard;
    Arcs->Begin(Eye,Look);
}

void FJXThunderGlove::Render(float Dt)
{
    if(!bFramePending) return;
    bFramePending=false;
    Time+=Dt;
    for(int32 I=0;I<2;++I)
    {
        FHand& H=Hands[I];
        if(H.bVisible && !H.bSubmitted)
        {
            H.Tangent=FVector::ZeroVector;
            H.Age=.065f;
            H.bFired=false;
        }
        H.bVisible=H.bSubmitted;
        H.bSubmitted=false;
        DrawHand(I);
        if(H.bVisible || H.bFired) H.Age+=Dt;
    }
    for(FTrail& T:Trails)
    {
        if(Hands[T.Side].bVisible) T.From=Knuckles(T.Side);
        DrawTrail(T,Arcs->Right*(T.Side==0?-1.:1.)+Arcs->Up*.78);
        T.Age+=Dt;
        if(T.Released>=0.f) T.Released+=Dt;
        if(T.Released>=.17f) RecycleArc(T.Arc);
    }
    Trails.RemoveAllSwap([](const FTrail& T){return T.Released>=.17f;},EAllowShrinking::No);
    for(FImpact& B:Bursts)
    {
        for(auto* FX:{B.Arc.Sparks.Get(),B.Arc.ContactOverlay.Get()})
        {
            if(!FX || !FX->IsPaused()) continue;
            FX->SetVisibility(true);
            FX->SetPaused(false);
        }
        DrawImpact(B);
        B.Age+=Dt;
        if(B.Age>=(B.bSmall?.42f:.78f)) RecycleArc(B.Arc);
    }
    Bursts.RemoveAllSwap([](const FImpact& B){return B.Age>=(B.bSmall?.42f:.78f);},EAllowShrinking::No);
    DrawShield(bShowGuard,ShellRadius,Dt);
    Arcs->Show();
}

FVector FJXThunderGlove::Knuckles(int32 Side) const
{
    const FHand& H=Hands[Side];
    if(!H.bVisible) return H.Origin;
    return H.FistCenter+(H.Axis*2.5+Arcs->Up*3.9+Arcs->Right*(Side==0?-1.7:1.7))*H.UnitsPerCm;
}

void FJXThunderGlove::DrawHand(int32 Side)
{
    using namespace JXThunder;
    const FHand& H=Hands[Side];
    const double A=H.Age;
    if(H.bFired && A<.22)
    {
        const FVector Source=Knuckles(Side);
        const double Flash=Fade(.006,.096,A);
        Arcs->Glow(Source,11.,Blue,1.25*Flash);
        Arcs->Glow(Source,6.,Pearl,2.*Flash,2.);
        FRandomStream R(731+Side);
        FVector X,Y;
        H.Aim.FindBestAxisVectors(X,Y);
        for(int32 I=0;I<13;++I)
        {
            const FVector V=H.Aim*R.FRandRange(44,158)+Radial(X,Y,Tau*R.FRand())*R.FRandRange(15,72);
            const FVector End=Source+V*(A+.018)-FVector::UpVector*(A*A*105.);
            Arcs->Line(End-V*.022,End,.31,I%5?Ice:Gold,0.,Fade(.02,.22,A)*1.65);
        }
    }
    UNiagaraComponent* Charge=FistFX[Side].Get();
    const bool bShow=H.bVisible && H.Age>=ReleaseGap;
    if(Wrap[Side].IsValid()) Wrap[Side]->SetVisibility(bShow);
    if(WristLight[Side].IsValid()) WristLight[Side]->SetVisibility(bShow);
    if(!bShow)
    {
        Stop(Charge);
        return;
    }

    // NS_YS1_Fist contains the large 3D strokes and the B2_1 corona.
    // The material clears the view axis for each eye, even on a head turn.
    const double Phase=Time*(Side==0?1.:-1.)+Side*2.35;
    const FVector N=H.Axis;
    const FVector O=H.FistCenter;
    const FVector U=H.Tangent,V=FVector::CrossProduct(N,U);
    const FVector Crest=Radial(U,V,.31*Phase);
    const FQuat Rotation=FRotationMatrix::MakeFromXZ(N,Crest).ToQuat();
    const float SampleTime=ChargeTime(H.Age,Side);
    if(Charge)
    {
        Charge->SetDesiredAge(SampleTime);
        Present(*Charge,FTransform(Rotation,O,FVector(H.UnitsPerCm)));
    }
    if(Wrap[Side].IsValid() && WrapCurrent[Side].IsValid())
    {
        // Anchor the sleeve to the forearm. Only the distal vertices follow
        // the bend between the tracked wrist and the centre of the knuckles.
        const FVector Bend=O-H.Wrist-N*(6.6*H.UnitsPerCm);
        Wrap[Side]->SetWorldTransform(FTransform(Rotation,H.Wrist,FVector(H.UnitsPerCm)));
        WrapCurrent[Side]->SetVectorParameterValue(TEXT("Bend"),FLinearColor(Bend.X,Bend.Y,Bend.Z,0.f));
        WrapCurrent[Side]->SetScalarParameterValue(TEXT("Age"),SampleTime);
    }
    if(UPointLightComponent* Light=WristLight[Side].Get())
    {
        const double Intensity=FMath::SmoothStep(.065,.645,A);
        const FVector Facing=FVector::VectorPlaneProject(Arcs->Eye-O,N).GetSafeNormal(UE_SMALL_NUMBER,U);
        Light->SetWorldLocation(O+Facing*9.+Crest*1.85);
        Light->SetIntensity(Intensity*(.067+.015*FMath::Sin(Phase*17.3)));
    }
}


void FJXThunderGlove::DrawShield(bool bGuard,float Radius,float Dt)
{
    using namespace JXThunder;
    if(!Dome.IsValid() || !Membrane.IsValid() || Radius<=0.f) return;
    const bool bRaised=bGuard && !bGuarding;
    if(bRaised) GuardTime=0.f;
    bGuarding=bGuard;
    GuardWeight=FMath::FInterpConstantTo(GuardWeight,bGuard?1.f:0.f,Dt,bGuard?15.f:6.f);
    Dome->SetVisibility(GuardWeight>0.f);
    if(GuardWeight>0.f)
    {
        GuardTime+=Dt;
        Dome->SetWorldTransform(FTransform(FQuat::Identity,BodyCentre,FVector(Radius/50.f)));
        Membrane->SetScalarParameterValue(TEXT("Age"),GuardTime);
        Membrane->SetScalarParameterValue(TEXT("Gain"),GuardWeight);
    }

    // Defence cues resolve at arm's length. Project the eye-to-contact ray
    // onto the sphere so the ripple lines up even when looking up or down.
    const FVector Front=Arcs->Right^Arcs->Up;
    const auto Start=[&](const FVector& Ray,bool bRaise)
    {
        const FVector D=Ray.GetSafeNormal(UE_SMALL_NUMBER,Front);
        const FVector Offset=Arcs->Eye-BodyCentre;
        const double Along=D|Offset;
        const double Depth=FMath::Sqrt(FMath::Max(0.,Along*Along+Radius*Radius-Offset.SizeSquared()))-Along;
        const FVector Normal=(Offset+D*Depth).GetSafeNormal(UE_SMALL_NUMBER,D);
        FWave& W=Waves[NextWave];
        NextWave=(NextWave+1)%UE_ARRAY_COUNT(Waves);
        // LDR mobile multiview does not reliably expose opaque scene depth
        // to the two Astral translucent layers. Keep the whole shell in range.
        // On desktop, still occlude with the hands but allow for the floor
        // crossing the lower cap when the viewer looks down.
        const bool bMobile=W.Mesh->GetWorld()->GetFeatureLevel()<=ERHIFeatureLevel::ES3_1;
        const float Allowance=bMobile ? 2.f*Radius : 3.f+.45f*Radius*FMath::Square(FMath::Min(0.,Normal.Z));
        W.Film->SetScalarParameterValue(TEXT("SkinTolerance"),Allowance);
        W.Discharge->SetScalarParameterValue(TEXT("SkinTolerance"),Allowance);
        W.Rotation=FRotationMatrix::MakeFromZ(Normal).ToQuat()*FQuat(FVector::UpVector,Time*2.4);
        W.bRaise=bRaise;
        W.Age=0.f;
    };
    if(bRaised && PendingContacts.IsEmpty()) Start(Front-Arcs->Up*.24,true);
    for(const FVector& Contact:PendingContacts) Start(Contact-Arcs->Eye,false);
    PendingContacts.Reset();

    for(FWave& W:Waves)
    {
        if(W.Age<0.f || !W.Mesh.IsValid()) continue;
        // Let a successful block finish its return stroke after the pose drops.
        if(W.Age>=JXAstralRipple::Duration || (W.bRaise && GuardWeight<=0.f))
        {
            W.Age=-1.f;
            W.Mesh->SetVisibility(false);
            continue;
        }
        const FVector Contact=BodyCentre+W.Rotation.GetAxisZ()*Radius;
        W.Mesh->SetWorldTransform(FTransform(W.Rotation,Contact,FVector(Radius/PatchRadius)));
        JXAstralRipple::Update(*W.Mesh.Get(),*W.Film.Get(),*W.Discharge.Get(),W.Age/JXAstralRipple::Duration);
        W.Mesh->SetVisibility(true);
        W.Age+=Dt;
    }
}
