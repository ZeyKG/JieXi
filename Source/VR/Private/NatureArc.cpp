#include "NatureArc.h"
#include "NatureArcMesh.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "ProceduralMeshComponent.h"
#include "NatureArcAir.inl"

ANatureArc::ANatureArc()
{
    PrimaryActorTick.bCanEverTick=true;
    PrimaryActorTick.bStartWithTickEnabled=false;
    PrimaryActorTick.TickGroup=TG_PostPhysics;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Palm")));
    Channels=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("ArcChannels"));
    Marks=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("ContactHistory"));
    for (UProceduralMeshComponent* Mesh:{Channels.Get(),Marks.Get()})
    {
        Mesh->SetupAttachment(RootComponent);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetGenerateOverlapEvents(false);
        Mesh->SetCastShadow(false);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->SetTranslucentSortPriority(Mesh==Channels.Get()?6:1);
    }
    Bounce=CreateDefaultSubobject<UPointLightComponent>(TEXT("ContactLight"));
    SourceGlow=CreateDefaultSubobject<UPointLightComponent>(TEXT("HandLight"));
    for(UPointLightComponent* Light:{Bounce.Get(),SourceGlow.Get()})
    {
        Light->SetupAttachment(RootComponent);
        Light->SetMobility(EComponentMobility::Movable);
        Light->SetCastShadows(false);
        Light->SetLightingChannels(true,true,false);
        Light->bUseInverseSquaredFalloff=false;
        Light->LightFalloffExponent=3.5f;
        Light->SetLightColor(FLinearColor(.228f,.168f,1.f));
        Light->SetVisibility(false);
    }
}

void ANatureArc::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    if(!bEnergized) { Channels->SetMaterial(0,FilamentMaterial); Marks->SetMaterial(0,ResidueMaterial); }
}

void ANatureArc::BeginPlay()
{
    Super::BeginPlay();
    if(bAutoStart && !bEnergized) StartArc(false);
}

void ANatureArc::SetAimPoint(FVector WorldPoint)
{
    AimPoint=WorldPoint;
    bUsePoint=true;
}

void ANatureArc::UseForwardAim() { bUsePoint=false; }

void ANatureArc::StartArc(bool bSkipCharge)
{
    if(!FilamentMaterial || !GetWorld() || GetNetMode()==NM_DedicatedServer) return;
    if(bEnergized) StopArc();
    Elapsed=bSkipCharge?ChargeTime:0.f;
    SparkTimer=0.f;
    AirStream.Initialize(PatternSeed^0x5AEA281);
    HandTimer=ImpactTimer=PulseTime=PulseWait=PulseSize=Flash=Dispersal=HandFlash=0.f;
    PreviousHand=GetActorLocation();
    ActiveMaterial=UMaterialInstanceDynamic::Create(FilamentMaterial,this);
    Channels->SetMaterial(0,ActiveMaterial);
    Marks->SetMaterial(0,ResidueMaterial);
    bEnergized=true;
    SetActorTickEnabled(true);
    AdvanceArc(0.f);
}

void ANatureArc::StopArc()
{
    const bool WasContact=bHasContact;
    const FHitResult Last=Contact;
    bEnergized=false; bHasContact=false; bGroundReturn=false;
    Contact=FHitResult();
    SurfaceTurnCount=SurfacePointCount=0;
    Flash=Dispersal=HandFlash=0.f;
    NatureArc::FMesh Afterglow(GetActorTransform());
    DrawAir(Afterglow);
    Afterglow.Send(Channels);
    Bounce->SetVisibility(false);
    SourceGlow->SetVisibility(false);
    ReleaseSparks();
    SetActorTickEnabled(!Stamps.IsEmpty() || !Plumes.IsEmpty());
    if(WasContact) OnSurfaceLeft.Broadcast(Last);
}

void ANatureArc::EndPlay(const EEndPlayReason::Type Reason)
{
    ReleaseSparks();
    Stamps.Reset();
    Plumes.Reset();
    Super::EndPlay(Reason);
}

void ANatureArc::ReleaseSparks()
{
    for(auto& Spark:SparkPool) if(IsValid(Spark.Get())) Spark->DestroyComponent();
    SparkPool.Reset(); SparkAges.Reset(); NextSpark=0;
}

void ANatureArc::NewSpark(const FHitResult& Hit)
{
    if(!ContactEffect || !GetWorld()) return;
    const int32 Slots=FMath::Clamp(FMath::CeilToInt(.55f/FMath::Max(SparkInterval,.04f)),3,14);
    const int32 Slot=NextSpark++%Slots;
    if(!SparkPool.IsValidIndex(Slot))
    {
        SparkPool.SetNum(Slot+1);
        SparkAges.SetNumZeroed(Slot+1);
    }
    if(!IsValid(SparkPool[Slot].Get()))
    {
        auto* Comp=NewObject<UNiagaraComponent>(this,NAME_None,RF_Transient);
        Comp->SetAutoActivate(false);
        Comp->SetAutoDestroy(false);
        Comp->SetAsset(ContactEffect);
        Comp->SetForceSolo(!GetWorld()->IsGameWorld());
        Comp->SetAbsolute(true,true,true);
        Comp->RegisterComponent();
        SparkPool[Slot]=Comp;
    }
    UNiagaraComponent* FX=SparkPool[Slot];
    const FQuat Rot=FQuat(Hit.ImpactNormal,NextSpark*2.39996)*FRotationMatrix::MakeFromZ(Hit.ImpactNormal).ToQuat();
    FX->SetWorldLocationAndRotation(Hit.ImpactPoint+Hit.ImpactNormal*1.75,Rot);
    FX->SetRandomSeedOffset((PatternSeed+NextSpark*19)&65535);
    FX->Activate(true);
    SparkAges[Slot]=0.f;
    if(!GetWorld()->IsGameWorld())
    {
        FX->SetComponentTickEnabled(false);
        FX->AdvanceSimulation(1,.001f);
    }
}

void ANatureArc::AdvanceFX(float Dt)
{
    if(GetWorld()->IsGameWorld() || Dt<=0.f) return;
    for(int32 I=0;I<SparkPool.Num();++I)
    {
        auto* FX=SparkPool[I].Get();
        SparkAges[I]+=Dt;
        if(IsValid(FX) && SparkAges[I]<.72f)
        {
            const int32 N=FMath::Clamp(FMath::RoundToInt(Dt*60.f),1,8);
            FX->AdvanceSimulation(N,Dt/N);
            FX->SetComponentTickEnabled(false);
        }
    }
}

bool ANatureArc::Probe(FHitResult& Out,const FVector& Start,const FVector& End) const
{
    FCollisionQueryParams Query(SCENE_QUERY_STAT(NatureArc),bTraceComplex,this);
    if(GetOwner()) Query.AddIgnoredActor(GetOwner());
    if(GetInstigator()) Query.AddIgnoredActor(GetInstigator());
    if(GetAttachParentActor()) Query.AddIgnoredActor(GetAttachParentActor());
    return GetWorld()->LineTraceSingleByChannel(Out,Start,End,TraceChannel,Query) && Out.bBlockingHit && !Out.bStartPenetrating;
}

void ANatureArc::Tick(float Dt)
{
    Super::Tick(Dt);
    AdvanceArc(Dt);
}

void ANatureArc::AdvanceArc(float DeltaSeconds)
{
    if(!GetWorld()) return;
    const float Dt=FMath::Max(0.f,DeltaSeconds);
    if(bEnergized)
    {
        Elapsed+=Dt;
        AdvanceFX(Dt);
        const float Charge=ChargeTime>0 ? FMath::Clamp(Elapsed/ChargeTime,0.f,1.f) : 1.f;
        const FVector Start=GetActorLocation();
        const FVector D=bUsePoint?(AimPoint-Start).GetSafeNormal():GetActorForwardVector();
        const FHitResult Previous=Contact;
        const bool WasContact=bHasContact;
        FHitResult Hit;
        bHasContact=Charge>=.99999f && !D.IsNearlyZero() && Probe(Hit,Start,Start+D*FMath::Max(1.f,MaxDistance));
        Contact=bHasContact?Hit:FHitResult();
        const bool Changed=Hit.GetComponent()!=Previous.GetComponent() || WasContact!=bHasContact;
        SparkTimer-=Dt;
        if(bHasContact && (Changed || SparkTimer<=0.f))
        {
            NewSpark(Contact);
            SparkTimer=FMath::Max(SparkInterval,.04f);
        }
        UpdateAir(Dt,Charge,Changed);
        RenderDischarge(Start,D,Charge);
        if(WasContact && Changed) OnSurfaceLeft.Broadcast(Previous);
        if(bHasContact && Changed && bEnergized) OnSurfaceEntered.Broadcast(Contact);
    }
    else if(!Plumes.IsEmpty())
    {
        UpdateAir(Dt,0.f,false);
        NatureArc::FMesh Afterglow(GetActorTransform());
        DrawAir(Afterglow);
        Afterglow.Send(Channels);
    }
    TraceResidue(Dt);
    if(!bEnergized && Stamps.IsEmpty() && Plumes.IsEmpty()) SetActorTickEnabled(false);
}

void ANatureArc::RenderDischarge(const FVector& Start,const FVector& Direction,float Charge)
{
    using namespace NatureArc;
    FMesh Lines(GetActorTransform());
    bGroundReturn=false;
    SurfacePointCount=SurfaceTurnCount=0;
    const float Time=Elapsed*FMath::Clamp(FlashRate,2.f,40.f);
    const int32 Phase=FMath::FloorToInt(Time);
    const float Pulse=.76f+.17f*FMath::Sin(Elapsed*65.3f)+.07f*FMath::Cos(Elapsed*143.f);
    const float Surge=FMath::Exp(-FMath::Square((Charge-.29f)*10.f))*(Charge<1.f);
    const float Open=FMath::SmoothStep(.0f,.22f,Charge);
    const float Radius=FMath::Clamp(FilamentWidth,.05f,5.f);
    FRandomStream R(PatternSeed+Phase*211);
    if(ActiveMaterial)
    {
        ActiveMaterial->SetScalarParameterValue(TEXT("ArcTime"),Elapsed);
        ActiveMaterial->SetScalarParameterValue(TEXT("Flash"),Flash);
        ActiveMaterial->SetScalarParameterValue(TEXT("ScatteredFlash"),Dispersal);
        ActiveMaterial->SetScalarParameterValue(TEXT("HandFlash"),HandFlash);
    }
    DrawAir(Lines);
    SourceGlow->SetVisibility(bContactLight && Open>0);
    SourceGlow->SetAttenuationRadius(77.f);
    SourceGlow->SetIntensity(LightPower*(.25f+.30f*Surge+.58f*HandFlash)*Open*Pulse);
    Bounce->SetVisibility(bHasContact && bContactLight);
    Lines.Glow(Start,6.9+1.18*Surge,(.37f+.36f*Pulse+.42f*Surge+.16f*HandFlash)*Open,3.f);

    const FVector Axis=Direction.IsNearlyZero()?GetActorForwardVector():Direction;
    FVector U,V;
    Axis.FindBestAxisVectors(U,V);
    for(int32 I=0;I<4;++I)
    {
        const double Angle=1.57*I+R.FRandRange(-.61f,.61f)+Elapsed*4.;
        const FVector L=FMath::Cos(Angle)*U+FMath::Sin(Angle)*V;
        const FVector P=Start+L*R.FRandRange(2.3f,6.4f)+Axis*R.FRandRange(-1.2f,4.5f);
        Lines.Filament(Channel(Start,P,FVector::CrossProduct(L,Axis)*R.FRandRange(-2.1f,2.1f),1.7,16,R),
                       .63*Radius,.12*Radius,(.66f+.3f*Surge)*Open,R,.94f);
    }
    if(!bHasContact)
    {
        if(Charge>.40f)
        {
            const float Lead=FMath::SmoothStep(.4f,1.f,Charge);
            const float Span=FMath::Min(MaxDistance,8.f+Lead*(32.f+21.f*Pulse));
            for(int32 I=0;I<2;++I)
            {
                FVector Tip=Start+Axis*Span+R.VRand()*(Span*.15);
                FHitResult H;
                if(Probe(H,Start,Tip)) Tip=H.ImpactPoint+H.ImpactNormal*.8;
                Lines.Filament(Channel(Start,Tip,R.VRand()*(Span*.18),Span*.13,32,R),
                    .67*Radius,.15*Radius,.43f*Lead,R,.97f);
            }
        }
        Lines.Send(Channels);
        return;
    }

    FVector N=Contact.ImpactNormal.GetSafeNormal();
    const FVector Root=Contact.ImpactPoint+N*1.3;
    const double Length=FVector::Distance(Start,Root);
    const double Scale=FMath::Clamp(Length/570.,.43,1.45);
    Bounce->SetWorldLocation(Root+N*(35.*Scale));
    // Let the receiving material carry most of the colour. Keep the reflected
    // light visible in the grout without washing the whole face in violet.
    Bounce->SetAttenuationRadius(260.*Scale);
    Bounce->SetIntensity(LightPower*(.85f+.76f*Pulse+1.05f*Flash+.56f*Dispersal));
    if(ActiveMaterial) ActiveMaterial->SetVectorParameterValue(TEXT("HitNormal"),FLinearColor(N.X,N.Y,N.Z,1.f));
    Lines.Glow(Root+N*2.0,141.*Scale,.71f+.18f*Pulse,2.f);
    Lines.Glow(Root+N*2.5,45.*Scale,.48f+.25f*Pulse+.53f*Flash,4.f);

    // Confine the additive contact pool to the receiving surface even on unlit mobile floors.
    // Forward probes stop at rising edges. Reverse probes find the rim of a falling edge.
    FVector X,Y;
    N.FindBestAxisVectors(X,Y);
    const FVector P0=Contact.ImpactPoint;
    const int32 Center=Lines.Vertices.Num();
    const double PoolRadius=173.*Scale;
    const float PoolPower=.74f+.26f*Pulse;
    Lines.Point(P0+N*.29,PoolPower,5.f,FLinearColor(.5,.5,0,1));
    constexpr int32 Spokes=20;
    for(int I=0;I<=Spokes;++I)
    {
        const double Angle=UE_TWO_PI*I/Spokes;
        const double A=FMath::Cos(Angle),B=FMath::Sin(Angle);
        const FVector T=X*A+Y*B;
        double Run=PoolRadius;
        FHitResult H;
        if(Probe(H,P0+N*1.25,P0+T*Run+N*1.25))
            Run=FMath::Max(0.,H.Distance-.24);
        // A spoke can pass a convex edge *before* reaching a floor or a
        // neighbouring face. A forward hit alone does not guarantee support.
        if(Run>.01 && (!Probe(H,P0+T*Run+N*2.,P0+T*Run-N*2.) ||
                H.GetComponent()!=Contact.GetComponent() || H.ImpactNormal.Dot(N)<.995))
        {
            if(Probe(H,P0+T*Run-N*1.4,P0-N*1.4) && H.GetComponent()==Contact.GetComponent())
                Run=FMath::Max(0.,Run-H.Distance-.28);
            else
            {
                double Lo=0.,Hi=Run;
                for(int J=0;J<4;++J)
                {
                    double Mid=.5*(Lo+Hi);
                    const FVector Q=P0+T*Mid;
                    if(Probe(H,Q+N*1.65,Q-N*1.65) && H.GetComponent()==Contact.GetComponent() &&
                       H.ImpactNormal.Dot(N)>.995) Lo=Mid;
                    else Hi=Mid;
                }
                Run=Lo;
            }
        }
        // B is the interpolated fraction of each *clipped* spoke. The shader
        // fades out before an edge, even if the hit is right next to it.
        Lines.Point(P0+T*Run+N*.29,PoolPower,5.f,FLinearColor(.5+.5*A*Run/PoolRadius,.5+.5*B*Run/PoolRadius,1,1));
        if(I) Lines.Indices.Append({Center,Center+I,Center+I+1});
    }

    for(int Beam=0;Beam<2;++Beam)
    {
        if(Beam && R.FRand()>.79f) break;
        const double Bend=FMath::Min(32.,Length*.046)*(Beam?1.28:1.);
        TArray<FVector> Path=Leader(Start,Root,N,U,V,Bend,R);
        bool Obstructed=false;
        for(int I=0;I<64;I+=8)
        {
            FHitResult H;
            if(Probe(H,Path[I],Path[I+8])) { Obstructed=true;break; }
        }
        if(Obstructed)
        {
            if(Beam) continue;
            for(int I=1;I<64;++I) Path[I]=FMath::Lerp(Start,Root,I/64.);
        }
        const double W=Radius*(Beam?.47:1.);
        Lines.Filament(Path,.82*W,9.2*Scale*W,Beam?.43f:.91f,R,.04f);
        if(!Beam && bShedVapour && Length>38. && Plumes.Num()<25)
        {
            // Small wakes start on the just-drawn centreline. Keep the near
            // and distant portions at different scales and let both expand.
            FRandomStream Vapour(PatternSeed+int32(Elapsed*1000.f));
            for(int K=0;K<2;++K)
            {
                const double T=K?Vapour.FRandRange(.14f,.50f):Vapour.FRandRange(.026f,.10f);
                const int J=FMath::FloorToInt(T*64.);
                FPlume& Wake=Plumes.AddDefaulted_GetRef();
                Wake.bStream=true;
                Wake.Origin=FMath::Lerp(Path[J],Path[J+1],T*64.-J);
                Wake.Age=0.f;
                Wake.Life=Vapour.FRandRange(.17f,.26f);
                Wake.Phase=Vapour.FRand();
                Wake.Energy=Vapour.FRandRange(.38f,.63f);
                Wake.Radius=FMath::Min(35.,(4.+Length*T*.131)*SmokeSpread);
                Wake.Velocity=(Vapour.VRand()+FVector::UpVector*.85+Axis*.42)*Wake.Radius*2.78;
                Wake.Roll=Vapour.VRand()*Wake.Radius*.25;
            }
        }
        if(!Beam && !Obstructed)
        {
            for(int I=0;I<3;++I)
            {
                const int32 J=R.RandRange(3,44);
                const int32 K=FMath::Min(63,J+R.RandRange(6,19));
                FVector Side=R.VRand()*(Bend*R.FRandRange(.25f,.87f));
                const auto Branch=Channel(Path[J],Path[K],Side,Bend*.24,16,R);
                FHitResult H;
                if(Probe(H,Path[J],Branch[8]) || Probe(H,Branch[8],Path[K])) continue;
                Lines.Filament(Branch,(.42+J*.071)*W,(.36+K*.042)*W,.39f,R,.72f);
            }
        }
    }

    // A grazing wall discharge can find a second landing on a ledge or floor.
    // There is no assumed floor elevation. Endpoints without a supporting surface disappear.
    const int Count=FMath::Clamp(SurfaceBranches,0,9);
    const double Reach=FMath::Clamp(double(SurfaceReach),5.,600.);
    const float DrainClock=Elapsed*4.55f;
    const float ReturnPhase=FMath::Frac(DrainClock);
    if(Count && FMath::Abs(N.Z)<.51 && ReturnPhase<.87f)
    {
        FRandomStream Stream(PatternSeed+101*FMath::FloorToInt(DrainClock));
        const FVector Side=FVector::CrossProduct(FVector::UpVector,N).GetSafeNormal();
        const FVector Seek=(FVector::DownVector+N*Stream.FRandRange(.12f,.34f)+
            Side*Stream.FRandRange(-.16f,.52f)).GetSafeNormal();
        FHitResult Floor;
        if(Probe(Floor,Root,Root+Seek*Reach) && Floor.ImpactNormal.Z>.55 && Floor.Distance>29.)
        {
            const float Intensity=.85f*(1.f-FMath::SmoothStep(.35f,.87f,ReturnPhase));
            const FVector Landing=Floor.ImpactPoint+Floor.ImpactNormal*1.12;
            const FVector Roll=Side*Stream.FRandRange(-.12f,.32f)+N*.16;
            auto Drain=Channel(Root,Landing,Roll*Floor.Distance,Floor.Distance*.183,32,Stream);
            for(int I=1;I<32;++I)
            {
                Drain[I]+=N*FMath::Max(0.,1.-(Drain[I]-P0).Dot(N));
                Drain[I]+=Floor.ImpactNormal*FMath::Max(0.,.78-(Drain[I]-Landing).Dot(Floor.ImpactNormal));
            }
            FHitResult Check;
            bool Clear=true;
            for(int I=0;I<32;I+=4)
            {
                if(Probe(Check,Drain[I],Drain[I+4])) { Clear=false;break; }
            }
            if(Clear && Intensity>.08f)
            {
                bGroundReturn=true;
                Lines.Filament(Drain,8.5*Scale*Radius,6.7*Scale*Radius,Intensity,Stream,.27f);
                Lines.Glow(Landing,14.*Scale,Intensity,4.f,Floor.ImpactNormal);
                for(int I=0;I<4;++I)
                {
                    const FVector J=(Stream.VRand()+Floor.ImpactNormal*1.2)*Stream.FRandRange(2.5f,10.f);
                    Lines.Filament({Landing+J*.35,Landing+J},1.9*Scale,1.1*Scale,Intensity,Stream,.76f);
                }
            }
        }
    }
    // Surface walkers take short steps, climb inside corners and roll around convex edges.
    // All landing points are measured on the current geometry, never a precomputed plane.
    for(int Branch=0;Branch<Count;++Branch)
    {
        const double Clock=Time*(.41+.061*Branch)+Branch*.564;
        const int32 Frame=FMath::FloorToInt(Clock);
        FRandomStream S(PatternSeed+Branch*113+Frame*131);
        const float Life=FMath::Frac(float(Clock));
        const float Strength=(1.f-FMath::SmoothStep(.42f,1.f,Life))*(.72f+.28f*S.FRand());
        if(Strength<.08f) continue;
        const double Phi=UE_TWO_PI*Branch/Count+S.FRandRange(-.55f,.55f)+Frame*.62;
        FVector T=X*FMath::Cos(Phi)+Y*FMath::Sin(Phi);
        FVector P=Contact.ImpactPoint, Normal=N;
        const double L=Reach*S.FRandRange(.46f,1.18f);
        const int32 Steps=FMath::Clamp(FMath::CeilToInt(L/33.),3,8);
        const double Stride=L/Steps;
        const double Arch=S.FRandRange(.061f,.37f)*L;
        TArray<FVector> Trail; Trail.Add(Root);
        bool HitAnotherFace=false;
        for(int J=1;J<=Steps;++J)
        {
            T=T.RotateAngleAxis(S.FRandRange(-23.f,23.f),Normal);
            const FVector Next=P+T*Stride;
            FHitResult H;
            const FVector High=P+Normal*2.1;
            FVector NewDir=T;
            bool Turn=false;
            if(Probe(H,High,Next+Normal*2.1))
            {
                NewDir=Normal;
                Turn=true;
            }
            else if(!Probe(H,Next+Normal*5.,Next-Normal*FMath::Min(16.,Stride*.58)))
            {
                // A reverse probe just below the old face detects the far side of a lip.
                if(!Probe(H,Next-Normal*4.,P-Normal*4.)) break;
                NewDir=-Normal;
                Trail.Add(H.ImpactPoint+Normal*6.5+H.ImpactNormal*2.);
                Turn=true;
            }
            const FVector NewNormal=H.ImpactNormal;
            Turn|=FVector::DotProduct(NewNormal,Normal)<.62;
            if(Turn) { ++SurfaceTurnCount; HitAnotherFace=true; }
            T=FVector::VectorPlaneProject(NewDir,NewNormal).GetSafeNormal();
            if(T.IsNearlyZero()) T=FVector::CrossProduct(NewNormal,FMath::Abs(NewNormal.Z)<.9?FVector::UpVector:FVector::ForwardVector).GetSafeNormal();
            Normal=NewNormal;
            P=H.ImpactPoint;
            ++SurfacePointCount;
            const double Progress=double(J)/Steps;
            const double Wave=FMath::Sin(UE_PI*Progress);
            double Height=1.45+(Turn?.8:Arch*Wave*S.FRandRange(.63f,1.20f));
            FHitResult Ceiling;
            if(Height>6. && Probe(Ceiling,P+Normal*.75,P+Normal*Height)) Height=FMath::Max(1.,double(Ceiling.Distance)-1.);
            const FVector Land=P+Normal*Height;
            FHitResult Block;
            if(Probe(Block,Trail.Last(),Land))
            {
                Trail.Add(Block.ImpactPoint+Block.ImpactNormal*.85);
                break;
            }
            const FVector Cross=FVector::CrossProduct(T,Normal);
            auto Part=Channel(Trail.Last(),Land,Cross*(Stride*S.FRandRange(-.24f,.24f)),Stride*.158,8,S);
            for(int K=1;K<=8;++K)
            {
                if(!Turn) Part[K]+=Normal*FMath::Max(0.,.88-FVector::DotProduct(Part[K]-P,Normal));
                Trail.Add(Part[K]);
            }
            if(J>1 && J<Steps && S.FRand()<.36f)
            {
                // A short contact fork returns to a separately measured surface point.
                FVector Tip=P+Cross*S.FRandRange(-44.f,44.f);
                FHitResult Fork;
                if(Probe(Fork,Tip+Normal*17.,Tip-Normal*18.))
                {
                    FVector End=Fork.ImpactPoint+Fork.ImpactNormal*1.25;
                    FHitResult CrossCheck;
                    if(!Probe(CrossCheck,Land,End))
                        Lines.Filament(Channel(Land,End,Normal*4.,4.,8,S),3.1*Scale*Radius,1.1*Scale*Radius,.54f*Strength,S,.65f);
                }
            }
        }
        if(Trail.Num()<2) continue;
        const double W=Radius*Scale*S.FRandRange(.74f,1.28f);
        Lines.Filament(Trail,9.6*W,6.2*W,Strength,S,.33f);
        if(HitAnotherFace || S.FRand()<.57f)
            Lines.Glow(Trail.Last(),(HitAnotherFace?13.:7.)*Scale,.61f*Strength,4.f);
    }
    Lines.Send(Channels);
}

void ANatureArc::TraceResidue(float Dt)
{
    using namespace NatureArc;
    if(!ResidueMaterial || MarkLifetime<=0.f)
    {
        Stamps.Reset(); Marks->ClearAllMeshSections(); return;
    }
    for(auto& S:Stamps) S.Age+=Dt;
    Stamps.RemoveAll([&](const FStamp& S){return !S.Component.IsValid() || S.Age>MarkLifetime;});
    if(bHasContact && Contact.GetComponent())
    {
        UPrimitiveComponent* C=Contact.GetComponent();
        const auto& Frame=C->GetComponentTransform();
        const FVector P=Contact.ImpactPoint, N=Contact.ImpactNormal;
        FVector Move=FVector::ZeroVector;
        const bool Same=!Stamps.IsEmpty() && Stamps.Last().Component.Get()==C;
        if(Same) Move=P-Frame.TransformPosition(Stamps.Last().LocalPoint);
        if(!Same || Move.SizeSquared()>10. || Stamps.Last().Age>.12f)
        {
            FVector U,V;
            N.FindBestAxisVectors(U,V);
            Move=FVector::VectorPlaneProject(Move,N);
            const double Dist=Move.Size();
            if(Dist>1. && Dist<30.) { U=Move/Dist; V=FVector::CrossProduct(N,U); }
            U*=FMath::Clamp(4.+Dist*.73,5.,16.);
            V*=5.25;
            // Reject overhanging marks near a silhouette rather than drawing into empty air.
            bool Safe=true;
            for(const FVector Delta:{U+V,U-V,-U+V,-U-V})
            {
                FHitResult H;
                if(!Probe(H,P+Delta+N*2.,P+Delta-N*2.) || H.GetComponent()!=C || H.ImpactNormal.Dot(N)<.92)
                { Safe=false; break; }
            }
            if(Safe)
            {
                if(Stamps.Num()>=80) Stamps.RemoveAt(0);
                FStamp& S=Stamps.AddDefaulted_GetRef();
                S.Component=C;
                S.LocalPoint=Frame.InverseTransformPosition(P+N*.39);
                S.LocalU=Frame.InverseTransformVector(U);
                S.LocalV=Frame.InverseTransformVector(V);
                S.Seed=FMath::Frac(Elapsed*37.618f);
            }
        }
    }
    FMesh Trail(GetActorTransform());
    for(const auto& S:Stamps)
    {
        const auto& F=S.Component->GetComponentTransform();
        const FVector P=F.TransformPosition(S.LocalPoint),U=F.TransformVector(S.LocalU),V=F.TransformVector(S.LocalV);
        const FLinearColor C(S.Age/MarkLifetime,S.Seed,0,1);
        const int32 J=Trail.Vertices.Num();
        Trail.Point(P-U-V,0,0,C); Trail.Point(P+U-V,1,0,C);
        Trail.Point(P-U+V,0,1,C); Trail.Point(P+U+V,1,1,C);
        Trail.Quad(J,2);
    }
    Trail.Send(Marks);
}

