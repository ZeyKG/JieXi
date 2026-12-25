#include "JXFireGlove.h"
#include "JXHandWindow.h"
#include "JXElementImpact.h"
#if PLATFORM_WINDOWS
#include "Components/PostProcessComponent.h"
#endif

#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "ProceduralMeshComponent.h"
#include "VoidShieldComponent.h"

namespace JXFire
{
template<typename T>
T* Component(AActor& Owner, USceneComponent* Parent=nullptr)
{
    T* Part=NewObject<T>(&Owner,NAME_None,RF_Transient);
    Part->SetAutoActivate(false);
    Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Part->SetGenerateOverlapEvents(false);
    Part->SetCanEverAffectNavigation(false);
    Part->SetCastShadow(false);
    Part->SetVisibility(false);
    if(Parent) Part->SetupAttachment(Parent);
    Owner.AddInstanceComponent(Part);
    Part->RegisterComponent();
    return Part;
}

template<typename T>
void Release(TWeakObjectPtr<T>& Ref)
{
    if(T* Part=Ref.Get()) Part->DestroyComponent();
    Ref.Reset();
}

UNiagaraComponent* Particles(AActor& Owner, UNiagaraSystem* System, const FVector& At)
{
    auto* FX=Component<UNiagaraComponent>(Owner);
    FX->SetAsset(System);
    FX->SetForceSolo(true);
    FX->SetWorldLocation(At);
    FX->SetVisibility(true);
    return FX;
}

// Keep the source on the palm as the hand turns. The same flame cards rise
// during idle and stretch out along the palm normal on an accepted push.
void DrawHandFire(USkeletalMeshComponent* Glove,UProceduralMeshComponent* FX,
    const FVector& EyePosition,float T,float Thrust,float Burn)
{
    FX->SetVisibility(Burn>0.f);
    if(Burn<=0.f) return;
    const FTransform World=Glove->GetComponentTransform();
    const FVector Eye=World.InverseTransformPosition(EyePosition);
    const FVector Up=World.InverseTransformVector(FVector::UpVector).GetSafeNormal();
    const FVector Palm=FJXFireGlove::PalmOffset();
    const FVector Normal=-FVector::UpVector;
    const FVector Buoyancy=Up-Normal*FMath::Min(0.,Up|Normal);
    const FVector Side=((Eye-Palm)^Up).GetSafeNormal(UE_SMALL_NUMBER,FVector::ForwardVector);
    constexpr int Plumes=12;
    const bool bCreate=FX->GetNumSections()==0;
    TArray<FVector> V;
    TArray<FVector2D> UV;
    TArray<FLinearColor> Color;
    TArray<int32> Tri;
    V.Reserve(8*Plumes); UV.Reserve(8*Plumes); Color.Reserve(8*Plumes);
    if(bCreate) Tri.Reserve(12*Plumes);
    auto Quad=[&](FVector P,FVector Width,FVector Rise,float Seed,float Alpha,bool Ember)
    {
        const int N=V.Num();
        // A long jet must never extend backward through the palm.
        const double Inset=Ember ? .5 : .17-.14*Thrust;
        for(int K=0;K<4;++K)
        {
            V.Add(P+Width*(K%2*2-1)+Rise*(K/2-Inset));
            UV.Emplace(K%2,K/2);
            Color.Emplace(Seed,Ember?1.f:0.f,0.f,Alpha*Burn);
        }
        if(bCreate) Tri.Append({N,N+1,N+2,N+2,N+1,N+3});
    };
    for(int J=0;J<Plumes;++J)
    {
        const float Seed=FMath::Frac((J+1)*.618034f);
        const double Angle=J*2.399963+.25*FMath::Sin(T*2.+J);
        const double Radius=FMath::Sqrt(double(J)/Plumes);
        const FVector Radial(FMath::Cos(Angle),FMath::Sin(Angle),0.);
        // Peel four existing flames around the outer palm. When the palm
        // faces away, its opaque back used to occlude the whole flame core.
        const bool Edge=J<(PLATFORM_ANDROID?6:4);
        const double Sign=J%2?1.:-1.;
        const FVector Rim=Side*Sign;
        const FVector EdgeRoot=Palm+Rim*(J<2?4.9:J<4?3.8:5.8)+Up*(J<2?1.:J<4?3.6:-1.8)-Normal*1.55;
        const FVector Base=Edge?EdgeRoot:Palm+Radial*(3.8*Radius);
        const float Flicker=.5f+.5f*FMath::Sin(T*(4.1f+Seed*3.f)+J*2.2f);
        const FVector Lick=Up*(8.4+4.2*Seed+2.7*Flicker)+Rim*(1.2+1.8*Flicker);
        const FVector Idle=Edge?Lick:(Buoyancy*(4.6+3.4*Seed+2.5*Flicker)+Normal*3.5+Radial*(2.6*Radius));
        const FVector Jet=Normal*(42.+14.*Seed-9.*Radius)+Radial*(13.*Radius)+Buoyancy*(3.+4.*Flicker);
        // Larger flame tongues at the silhouette remain visible against bright passthrough.
        const FVector Rise=FMath::Lerp(Idle*(PLATFORM_ANDROID?1.48:1.),Jet,double(Thrust))*(.25+.75*Burn);
        const FVector Across=((Eye-Base)^Rise).GetSafeNormal(UE_SMALL_NUMBER,Side);
        const double Width=((Edge?2.12:1.5)+.6*Seed+1.8*Thrust)*(PLATFORM_ANDROID?1.38:1.);
        const float Alpha=(Edge?.62f:.30f)+.16f*Flicker+.19f*Thrust;
        Quad(Base,Across*Width,Rise,Seed,PLATFORM_ANDROID?FMath::Min(1.f,Alpha*1.52f):Alpha,false);
        const float Age=FMath::Frac(T*(.72f+Seed*.69f)+Seed);
        const FVector Spark=Base+Rise*Age+Radial*(1.+Age*4.)+Across*FMath::Sin(T*3.+J);
        Quad(Spark,Across*((.046+.038*Seed)*(PLATFORM_ANDROID?2.4:1.)),Rise*.035,Seed,.8f*FMath::Sin(PI*Age),true);
    }
    if(bCreate) FX->CreateMeshSection_LinearColor(0,V,Tri,{},UV,Color,{},false,false);
    else FX->UpdateMeshSection_LinearColor(0,V,{},UV,Color,{},false);
    // The pack uses an 8 x 8 smoke flipbook. Drift in world up, behind the flame.
    V.Reset(); Tri.Reset(); UV.Reset(); Color.Reset();
    constexpr int SmokeSheets=Plumes;
    for(int J=0;J<SmokeSheets;++J)
    {
        const float Seed=FMath::Frac(.618034f*(J+1));
        const float Age=FMath::Frac(T*(.79f+.32f*Seed)+float(J)/SmokeSheets);
        const float Radius=4.f+Age*5.8f;
        const FVector Offset=Side*(Seed*7.-3.5+Age*2.8*FMath::Sin(T*2.+J));
        const FVector P=Palm+Offset+Up*(2.4+Age*12.)+Normal*(2.+Thrust*9.);
        const int N=V.Num();
        for(int K=0;K<4;++K)
        {
            V.Add(P+Radius*(Side*(K%2*2-1)+Up*(1-K/2*2)));
            UV.Emplace(K%2,K/2);
            Color.Emplace(Age,.28f*Burn,0.f,1.f);
        }
        if(bCreate) Tri.Append({N,N+1,N+2,N+2,N+1,N+3});
    }
    if(bCreate) FX->CreateMeshSection_LinearColor(1,V,Tri,{},UV,Color,{},false,false);
    else FX->UpdateMeshSection_LinearColor(1,V,{},UV,Color,{},false);
}

// The three ribbons are FireFist's original taper and two perspective-correct spirals.
void DrawMeteorLines(UProceduralMeshComponent* Stream,const FVector& Direction,double Travel)
{
    constexpr float SpiralRadius=2.45f, SpiralLineWidth=.49f;
    const APlayerCameraManager* Camera=UGameplayStatics::GetPlayerCameraManager(Stream,0);
    if(!Camera) return;
    // Both strands live in the wake. Nothing wraps the Niagara core or extends past the fist.
    constexpr double LeadGap=48.;
    const double Tail=FMath::Min(double(Travel)-6.,290.);
    if(Tail<LeadGap+8.) return;
    const FTransform Frame=Stream->GetComponentTransform();
    const FVector Tip=Frame.GetLocation(), Eye=Camera->GetCameraLocation();
    const FVector ToTip=Tip-Eye;
    const double Depth=FVector::DotProduct(ToTip,Direction);
    FVector Side=FVector::CrossProduct(Direction,ToTip).GetSafeNormal();
    if(Side.IsNearlyZero()) Side=Camera->GetCameraRotation().RotateVector(FVector::RightVector);
    const FVector Out=FVector::CrossProduct(Side,Direction).GetSafeNormal();

    // Space the turns uniformly in perspective. Compress the depth axis when
    // looking down the flight path so the helix reads as crossing streaks.
    const double NearDepth=FMath::Max(8.,Depth-Tail);
    const double FarDepth=FMath::Max(8.,Depth-LeadGap);
    const double Parallax=FMath::Abs(FVector::DotProduct(Out,ToTip));
    const double Aspect=FMath::Clamp(Parallax/FarDepth*1.4,.09,1.);
    const double Extent=Parallax*(1./NearDepth-1./FarDepth);
    const double RadiusScale=FMath::Min(1.,Extent/.15);
    const double Turns=FMath::Lerp(.60,1.32,FMath::SmoothStep(10.,156.,Tail-LeadGap));
    const float Grow=FMath::SmoothStep(8.f,65.f,float(Tail-LeadGap));
    const double Phase=.0065*Travel+1.36;
    constexpr int Steps=48;
    constexpr int Strips=3;
    constexpr int Count=Strips*2*(Steps+1);
    const FProcMeshSection* Section=Stream->GetProcMeshSection(0);
    const bool bCreate=!Section || Section->ProcVertexBuffer.Num()!=Count;
    TArray<FVector> V;
    TArray<FVector2D> UV;
    TArray<FLinearColor> C;
    TArray<int32> Triangles;
    V.Reserve(Count); UV.Reserve(Count); C.Reserve(Count);
    if(bCreate) Triangles.Reserve(Strips*6*Steps);
    for(int Strand=0;Strand<Strips;++Strand)
    {
        // A short, tapered centre between the fine red strands gives the trail
        // thickness even when the camera looks almost straight along the ribbon.
        const bool bCentre=Strand==2;
        FVector Points[Steps+1];
        for(int J=0;J<=Steps;++J)
        {
            const double U=double(J)/Steps;
            const double Fraction=U*FarDepth/FMath::Lerp(NearDepth,FarDepth,U);
            const double Back=FMath::Lerp(LeadGap,Tail,Fraction);
            if(bCentre)
            {
                Points[J]=Tip-Direction*Back;
                continue;
            }
            const double A=Phase+Strand*2.74+2.*UE_DOUBLE_PI*Turns*U+.16*FMath::Sin(8.*U+Strand);
            const double Envelope=FMath::SmoothStep(0.,.265,U)*(1.-.36*FMath::SmoothStep(.68,1.,U));
            const double R=SpiralRadius*RadiusScale*Envelope*FMath::Clamp((Depth-Back)/130.,.38,1.05);
            Points[J]=Tip-Direction*Back+R*(Side*FMath::Cos(A)+Out*(Aspect*FMath::Sin(A)));
        }
        for(int J=0;J<=Steps;++J)
        {
            const float U=float(J)/Steps;
            const FVector& P=Points[J];
            const FVector Tangent=Points[FMath::Min(Steps,J+1)]-Points[FMath::Max(0,J-1)];
            const FVector Across=FVector::CrossProduct(Tangent,P-Eye).GetSafeNormal();
            const double Perspective=FMath::Clamp((P-Eye).Size()/130.,.45,1.65);
            const double Width=Perspective*(bCentre ? 2.4*FMath::Square(1.-U) : SpiralLineWidth*(Strand?.90:1.));
            const float Opacity=Grow*(Strand?.28f:.22f)*(1.f-FMath::SmoothStep(.65f,1.f,U))
                *(.82f+.18f*FMath::Cos(Phase+U*16.f+Strand));
            // R=0 uses only the line profile of M_PunchStreak. B breaks it up into sparks.
            const FLinearColor Mask=bCentre
                ? FLinearColor(0.f,.37f,.51f,Grow*.14f*(1.f-FMath::SmoothStep(.02f,.76f,U)))
                : FLinearColor(0.f,Strand?.72f:.19f,Strand?.69f:.36f,Opacity);
            const int N=V.Num();
            V.Add(Frame.InverseTransformPosition(P-Across*Width));
            V.Add(Frame.InverseTransformPosition(P+Across*Width));
            const float S=bCentre?FMath::Sqrt(U):U;
            UV.Emplace(S,0.); UV.Emplace(S,1.);
            C.Add(Mask); C.Add(Mask);
            if(bCreate && J) Triangles.Append({N-2,N-1,N,N,N-1,N+1});
        }
    }
    if(bCreate) Stream->CreateMeshSection_LinearColor(0,V,Triangles,{},UV,C,{},false,false);
    else Stream->UpdateMeshSection_LinearColor(0,V,{},UV,C,{},false);
}
}

bool FJXFireGlove::Initialize(AActor& Owner, USkeletalMeshComponent* Left, USkeletalMeshComponent* Right,
    UVoidShieldComponent* Guard,UMaterialInterface* ImpactLens)
{
    if(!Left || !Right || !Guard) return false;
    const auto Material=[](const TCHAR* Name)
    {
        return LoadObject<UMaterialInterface>(nullptr,*FString::Printf(TEXT("/Game/VFX/FireFist/Core/%s.%s"),Name,Name));
    };
    auto* Flame=Material(TEXT("M_CinderFlame"));
    auto* Soot=Material(TEXT("M_FistSoot"));
    auto* Ember=Material(TEXT("MI_EmberGuard"));
    Streak.Reset(Material(TEXT("M_PunchStreak")));
    auto* Smoke=LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/VFX/FireFist/Core/NS_HandSoot.NS_HandSoot"));
    ShotSystem.Reset(LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/VFX/FireFist/Core/NS_HorrorMeteor.NS_HorrorMeteor")));
    HitSystem.Reset(LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/VFX/FireFist/Core/NS_StaffBurst.NS_StaffBurst")));
    EnemySystem.Reset(LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/VFX/FireFist/Core/NS_JXEnemyBurst.NS_JXEnemyBurst")));
    if(!EnemySystem.IsValid()) EnemySystem.Reset(HitSystem.Get());
    if(!Flame || !Soot || !Ember || !Streak.IsValid() ||
       !Smoke || !ShotSystem.IsValid() || !HitSystem.IsValid()) return false;
#if WITH_EDITOR
    for(auto* Mat : {Flame,Soot,Ember,Streak.Get()}) Mat->EnsureIsComplete();
    for(auto* System : {Smoke,ShotSystem.Get(),HitSystem.Get(),EnemySystem.Get()}) System->WaitForCompilationComplete(true,false);
#endif
    Concert=&Owner;
    Shield=Guard;
#if PLATFORM_WINDOWS
    // Reuse the cooked player lens without spawning a second burst or light.
    // Android uses the existing stereo LocalGlass pass instead.
    if(ImpactLens)
    {
        auto* Volume=NewObject<UPostProcessComponent>(&Owner,NAME_None,RF_Transient);
        if(auto* MID=UMaterialInstanceDynamic::Create(ImpactLens,Volume))
        {
            MID->SetScalarParameterValue(TEXT("Warp"),.58f*BossHeatGain);
            MID->SetScalarParameterValue(TEXT("LensScale"),1.f);
            MID->SetScalarParameterValue(TEXT("Split"),0.f);
            MID->SetScalarParameterValue(TEXT("Spectrum"),0.f);
            MID->SetScalarParameterValue(TEXT("UpperHemisphere"),0.f);
            MID->SetScalarParameterValue(TEXT("RootJoin"),0.f);
            MID->SetVectorParameterValue(TEXT("BeamSettings"),FLinearColor(1,0,0,1));
            MID->SetVectorParameterValue(TEXT("Shape"),FLinearColor(.08f,0,0,1));
            MID->SetVectorParameterValue(TEXT("Orientation"),FLinearColor(0,0,0,1));
            Volume->SetupAttachment(Owner.GetRootComponent());
            Volume->bUnbound=true;
            Volume->bEnabled=false;
            Volume->Priority=3.f;
            Volume->BlendWeight=1.f;
            Volume->AddOrUpdateBlendable(MID,1.f);
            Owner.AddInstanceComponent(Volume);
            Volume->RegisterComponent();
            HeatVolume=Volume;
            HeatMaterial=MID;
        }
    }
#endif
    // Keep the ember rim and contact refraction without the white-hot impact lobe.
    if(auto* GuardMID=Guard->SetPresentationMaterial(Ember))
        GuardMID->SetScalarParameterValue(TEXT("HitGlow"),0.f);
    for(int32 Side=0;Side<2;++Side)
    {
        FHand& H=Hands[Side];
        USkeletalMeshComponent* Hand=Side==0?Left:Right;
        H.Mesh=Hand;
        H.Flame=JXFire::Component<UProceduralMeshComponent>(Owner,Hand);
        H.Flame->SetMaterial(0,Flame);
        H.Flame->SetMaterial(1,Soot);
        H.Flame->SetTranslucentSortPriority(PLATFORM_ANDROID?JXHandWindow::PanelPriority+2:2);
        H.Smoke=JXFire::Component<UNiagaraComponent>(Owner,Hand);
        H.Smoke->SetAsset(Smoke);
        H.Smoke->SetRelativeLocation(PalmOffset());
        H.Smoke->SetAbsolute(false,true,true);
        H.Smoke->SetWorldRotation(FRotator::ZeroRotator);
        H.Smoke->SetTranslucentSortPriority(PLATFORM_ANDROID?JXHandWindow::PanelPriority+1:-1);
    }
    UE_LOG(LogTemp,Display,TEXT("JX_FIRE ready hands=2 flight=%s hit=%s shield=%s"),
        *ShotSystem->GetName(),*HitSystem->GetName(),*Ember->GetName());
    return true;
}

void FJXFireGlove::PresentHand(int32 Side,const FVector& Eye,float Age,float Brace,bool bVisible)
{
    FHand& H=Hands[Side];
    if(!H.Mesh.IsValid() || !H.Flame.IsValid() || !H.Smoke.IsValid()) return;
    auto* Smoke=H.Smoke.Get();
    if(!bVisible)
    {
        H.Flame->SetVisibility(false);
        Smoke->SetVisibility(false);
        if(Smoke->IsActive() && !Smoke->IsPaused()) Smoke->SetPaused(true);
        return;
    }
    // Per-hand shot age also covers instant hits. The other palm stays lit.
    const float Cycle=1.f-FMath::SmoothStep(.075f,.16f,Age)+FMath::SmoothStep(.215f,.365f,Age);
    const float Burn=PLATFORM_ANDROID?.55f+.45f*Cycle:Cycle;
    const float Thrust=(.35f+.65f*FMath::SmoothStep(0.f,.055f,Age))*
        (1.f-FMath::SmoothStep(.105f,.16f,Age))*(1.f-Brace);
    if(!Smoke->IsActive()) Smoke->Activate(true);
    else if(Smoke->IsPaused()) Smoke->SetPaused(false);
    Smoke->SetWorldScale3D(FVector(FMath::Max(.01f,Burn)*H.Mesh->GetComponentScale().GetAbsMax()));
    Smoke->SetVisibility(Burn>.02f);
    JXFire::DrawHandFire(H.Mesh.Get(),H.Flame.Get(),Eye,Time+(Side==0?3.46f:0.f),Thrust,Burn);
}

void FJXFireGlove::Launch(uint64 Order,const FVector& From,const FVector& Velocity)
{
    FFlight& F=Flights.Add(Order);
    F.Origin=From;
    F.Speed=Velocity.Size();
    F.Direction=Velocity.GetSafeNormal();
    auto* FX=JXFire::Particles(*Concert.Get(),ShotSystem.Get(),From);
    F.Meteor=FX;
    constexpr float Rate=60.f;
    FX->SetVariableFloat(TEXT("User.Loop Duration"),3.f);
    FX->SetVariableFloat(TEXT("User.AOE Radius"),0.f);
    FX->SetVariableVec3(TEXT("User.Offset"),-Velocity/Rate);
    FX->SetVariableVec3(TEXT("User.Velocity"),Velocity);
    FX->SetVariableFloat(TEXT("User.Spawn Rate"),Rate);
    // The 58 x 545 cm core sprite crosses the eye at launch. Keep its particle
    // alive for the dependent wake emitters, but draw only the ember trail.
    FX->SetVariableLinearColor(TEXT("User.Main Core Color"),FLinearColor::Transparent);
    FX->SetVariableLinearColor(TEXT("User.Flare Color"),FLinearColor::Transparent);
    FX->SetVariableLinearColor(TEXT("User.Trail Color"),FLinearColor(1.15f,.22f,.035f,.65f));
    FX->SetVariableLinearColor(TEXT("User.Top Mesh Color"),FLinearColor(1.8f,.34f,.048f,1.f));
    FX->SetVariableLinearColor(TEXT("User.Bot Color"),FLinearColor(.78f,.09f,.008f,1.f));
    FX->SetVariableLinearColor(TEXT("User.Spark Color"),FLinearColor(2.1f,.51f,.085f,1.f));
    FX->Activate(true);
    FX->AdvanceSimulation(2,1.f/Rate);
    FX->SetVariableFloat(TEXT("User.Spawn Rate"),0.f);
    // Only advance on resolved shot travel, including during pause and after audio EOF.
    FX->SetComponentTickEnabled(false);
    F.Lines=JXFire::Component<UProceduralMeshComponent>(*Concert.Get());
    F.Lines->SetMaterial(0,Streak.Get());
    F.Lines->SetVisibility(true);
}

void FJXFireGlove::Advance(uint64 Order,const FVector& Position,bool bFinished)
{
    FFlight* F=Flights.Find(Order);
    if(!F) return;
    if(bFinished)
    {
        JXFire::Release(F->Meteor);
        JXFire::Release(F->Lines);
        Flights.Remove(Order);
        return;
    }
    const double Distance=FVector::Distance(F->Origin,Position);
    if(Distance<=F->Distance || F->Speed<=0.) return;
    const float Elapsed=float((Distance-F->Distance)/F->Speed);
    F->Distance=Distance;
    const int32 Steps=FMath::Clamp(FMath::CeilToInt(Elapsed*60.f),1,12);
    if(auto* FX=F->Meteor.Get()) FX->AdvanceSimulation(Steps,Elapsed/Steps);
    if(auto* Lines=F->Lines.Get())
    {
        Lines->SetWorldLocation(Position);
        JXFire::DrawMeteorLines(Lines,F->Direction,Distance);
    }
}

#if PLATFORM_WINDOWS
void FJXFireGlove::UpdateHeat(bool bPaused)
{
    auto* Volume=HeatVolume.Get();
    auto* MID=HeatMaterial.Get();
    if(!Volume || !MID) return;
    // A single lens follows the newest body hit. Overlapping fists never
    // stack full-screen passes, and a wall contact cannot steal this lens.
    const FBurst* Latest=nullptr;
    if(!bPaused)
        for(const FBurst& B:Bursts)
            if(B.HeatRadius>0.f && B.Sparks.IsValid() && (!Latest || B.Age<=Latest->Age)) Latest=&B;
    Volume->bEnabled=Latest!=nullptr;
    if(!Latest) return;
    const FVector At=Latest->Contact;
    MID->SetVectorParameterValue(TEXT("Origin"),FLinearColor(At.X,At.Y,At.Z,1.f));
    MID->SetScalarParameterValue(TEXT("Extent"),Latest->HeatRadius);
    MID->SetScalarParameterValue(TEXT("Phase"),.035f+.965f*Latest->Age/JXElementImpact::Duration);
}
#endif

void FJXFireGlove::ImpactFlight(const FVector& Point,float Distance,bool bBoss,bool bBlocked)
{
    const float Base=bBoss?FMath::Clamp(Distance*.0012f,.55f,3.f):FMath::Clamp(Distance*.003f,.18f,1.f);
    const bool bBody=bBoss && !bBlocked;
    const float Scale=bBody ? 1.45f*Base : Base;
    // Limit near-camera displacement independently of the Niagara burst.
    const float HeatRadius=bBody ? FMath::Min(100.f*Scale,Distance*.17f) : 0.f;
    SpawnImpact(Point,Scale,INDEX_NONE,HeatRadius);
}

void FJXFireGlove::Impact(const FVector& Point,float Scale,int32 InstantHand)
{
    SpawnImpact(Point,Scale,InstantHand,0.f);
}

void FJXFireGlove::SpawnImpact(const FVector& Point,float Scale,int32 InstantHand,float HeatRadius)
{
    FBurst& Hit=Bursts.AddDefaulted_GetRef();
    const bool bSmallEnemy=InstantHand!=INDEX_NONE;
    const bool bEnemy=bSmallEnemy || HeatRadius>0.f;
    Hit.Contact=Point;
    FVector ParticleOrigin=Point;
    if(HeatRadius>0.f)
    {
        // Some scoring cores sit behind the animated robe. Keep the lens at
        // contact and lift the particles towards the player along that same ray.
        if(const auto* Camera=UGameplayStatics::GetPlayerCameraManager(Concert.Get(),0))
            ParticleOrigin+=(Camera->GetCameraLocation()-Point).GetSafeNormal()*(.28*HeatRadius);
    }
    auto* FX=JXFire::Particles(*Concert.Get(),bEnemy ? EnemySystem.Get() : HitSystem.Get(),ParticleOrigin);
    Hit.Sparks=FX;
    Hit.HeatRadius=HeatRadius;
    // The old small hit at .19 used world-space sparks at unit size. The
    // enemy copy scales all layers together, including the curling trails.
    if(bSmallEnemy) Scale*=.8f;
    const float WorldScale=PLATFORM_ANDROID ? Scale*.46f : Scale;
    Hit.SpawnFrame=GFrameCounter;
    Hit.InitialScale=WorldScale;
    Hit.ParticleScale=bSmallEnemy && EnemySystem.Get()!=HitSystem.Get() ? WorldScale/.19f : WorldScale;
    FX->SetWorldScale3D(FVector(Hit.ParticleScale));
    // Niagara transforms particle positions but draws sprite sizes in world units.
    // The enemy materials scale the sprite corners about each particle centre.
    if(bEnemy) FX->SetCustomPrimitiveDataFloat(0,Hit.ParticleScale-1.f);
    FX->SetVariableFloat(TEXT("User.Loop Duration Middle"),.45f);
    FX->SetVariableLinearColor(TEXT("User.Trail Color"),PLATFORM_ANDROID ? FLinearColor(3.4f,.042f,.008f,1) : FLinearColor(9,.18f,.06f,1));
    FX->Activate(true);
    if(bEnemy) FX->AdvanceSimulation(5,1.f/30.f);
    else FX->AdvanceSimulation(10,1.f/60.f);
    if(bSmallEnemy && Hands[InstantHand].Mesh.IsValid())
    {
        const FVector Start=Hands[InstantHand].Mesh->GetComponentTransform().TransformPosition(PalmOffset());
        const FVector Delta=Point-Start;
        Hit.Trace=JXFire::Component<UProceduralMeshComponent>(*Concert.Get());
        Hit.Trace->SetMaterial(0,Streak.Get());
        Hit.Trace->SetWorldLocation(Point);
        Hit.Trace->SetVisibility(true);
        JXFire::DrawMeteorLines(Hit.Trace.Get(),Delta.GetSafeNormal(),Delta.Size());
    }
#if PLATFORM_WINDOWS
    if(HeatRadius>0.f) UpdateHeat(false);
#endif
    UE_LOG(LogTemp,Verbose,TEXT("JX_FIRE contact at=%s instantHand=%d scale=%.3f heat=%.2f"),*Point.ToString(),InstantHand,Scale,HeatRadius);
}

void FJXFireGlove::Tick(float DeltaSeconds,bool bPaused)
{
    if(!bPaused) Time+=DeltaSeconds;
    for(auto& Pair:Flights)
    {
        if(auto* FX=Pair.Value.Meteor.Get()) FX->SetVisibility(!bPaused);
        if(auto* Lines=Pair.Value.Lines.Get()) Lines->SetVisibility(!bPaused);
    }
    for(int32 I=Bursts.Num()-1;I>=0;--I)
    {
        FBurst& Hit=Bursts[I];
        // Never consume a hitch that happened before contact.
        const float NextAge=Hit.Age+(Hit.SpawnFrame==GFrameCounter ? 0.f : FMath::Max(0.f,DeltaSeconds));
        constexpr float StopEmission=.14f;
        if(auto* Trace=Hit.Trace.Get()) Trace->SetVisibility(!bPaused);
        if(auto* FX=Hit.Sparks.Get())
        {
            FX->SetVisibility(!bPaused);
            if(FX->IsPaused()!=bPaused) FX->SetPaused(bPaused);
            if(!bPaused && Hit.Age<StopEmission && NextAge>=StopEmission) FX->Deactivate();
            if(!bPaused && NextAge>JXElementImpact::Duration*.5f && NextAge<JXElementImpact::Duration)
            {
                const float Size=Hit.ParticleScale*JXElementImpact::Weight(NextAge);
                FX->SetWorldScale3D(FVector(Size));
                if(FX->GetAsset()==EnemySystem.Get()) FX->SetCustomPrimitiveDataFloat(0,Size-1.f);
            }
        }
        if(bPaused) continue;
        Hit.Age=NextAge;
        if(Hit.Age>=.055f) JXFire::Release(Hit.Trace);
        if(Hit.Age>=JXElementImpact::Duration)
        {
            JXFire::Release(Hit.Sparks);
            Bursts.RemoveAtSwap(I);
        }
    }
#if PLATFORM_WINDOWS
    UpdateHeat(bPaused);
#endif
}

void FJXFireGlove::ClearFlights()
{
    for(auto& Pair:Flights)
    {
        JXFire::Release(Pair.Value.Meteor);
        JXFire::Release(Pair.Value.Lines);
    }
    Flights.Reset();
}

void FJXFireGlove::Reset()
{
    ClearFlights();
    for(FBurst& Hit:Bursts)
    {
        JXFire::Release(Hit.Sparks);
        JXFire::Release(Hit.Trace);
    }
    Bursts.Reset();
#if PLATFORM_WINDOWS
    if(auto* Volume=HeatVolume.Get()) Volume->bEnabled=false;
    JXFire::Release(HeatVolume);
    HeatMaterial.Reset();
#endif
    for(FHand& H:Hands)
    {
        JXFire::Release(H.Flame);
        JXFire::Release(H.Smoke);
    }
    if(auto* Guard=Shield.Get()) Guard->SetPresentationMaterial(nullptr);
}
