#include "NatureWater.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "ProceduralMeshComponent.h"
#include "NatureWaterGeometry.inl"

struct FWaterSurfaceBuffers
{
    NatureWater::FSurface Liquid, Film;
};

ANatureWater::ANatureWater()
{
    PrimaryActorTick.bCanEverTick=true;
    PrimaryActorTick.bStartWithTickEnabled=false;
    PrimaryActorTick.TickGroup=TG_PostPhysics;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Palm")));
    Body=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Lens"));
    Films=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("SheetsAndBeads"));
    for(auto* Comp:{Body.Get(),Films.Get()})
    {
        Comp->SetupAttachment(RootComponent);
        Comp->SetCastShadow(false);
        Comp->SetCanEverAffectNavigation(false);
        Comp->SetGenerateOverlapEvents(false);
        Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Comp->SetTranslucentSortPriority(Comp==Body.Get()?3:4);
    }
    Glint=CreateDefaultSubobject<UPointLightComponent>(TEXT("Glint"));
    Glint->SetupAttachment(RootComponent);
    Glint->SetMobility(EComponentMobility::Movable);
    Glint->SetCastShadows(false);
    Glint->SetLightingChannels(true,true,false);
    Glint->bUseInverseSquaredFalloff=false;
    Glint->LightFalloffExponent=3.5f;
    Glint->SetLightColor(FLinearColor(.55f,.76f,1.f));
    Glint->SetVisibility(false);
}

void ANatureWater::BeginPlay()
{
    Super::BeginPlay();
    if(bAutoGather && !bHolding) GatherWater();
}
void ANatureWater::EndPlay(const EEndPlayReason::Type Reason)
{
    DropSpray();
    Super::EndPlay(Reason);
}
void ANatureWater::AimAt(FVector WorldPoint){ Aim=WorldPoint; bPoint=true; }
void ANatureWater::AimForward(){ bPoint=false; }

FVector ANatureWater::Heading() const
{
    if(bPoint && !Aim.Equals(WaterCenter,.01)) return (Aim-WaterCenter).GetSafeNormal();
    return GetActorForwardVector();
}
bool ANatureWater::PrepareMaterials()
{
    if(!GetWorld() || !LiquidMaterial || !FilmMaterial || GetNetMode()==NM_DedicatedServer) return false;
    Liquid=UMaterialInstanceDynamic::Create(LiquidMaterial,this);
    Thin=UMaterialInstanceDynamic::Create(FilmMaterial,this);
    Body->SetMaterial(0,Liquid);
    Films->SetMaterial(0,Thin);
    return true;
}
bool ANatureWater::PrepareHeldOrb(int32 Hand)
{
    bAutoGather=bShowLanding=false;
    AutoReleaseAfter=0.f;
    SetActorEnableCollision(false);
    SetActorTickEnabled(false);
    SetActorHiddenInGame(true);
    if(!PrepareMaterials()) return false;
    PatternSeed+=Hand*317;
#if PLATFORM_ANDROID
    // No local dynamic light on mobile. Keep the lens and rotating sheets.
    bEnableLight=false;
    DropletDensity*=.45f;
#endif
    return true;
}

void ANatureWater::PresentHeldOrb(bool bShow,const FVector& Center,float Radius,float DeltaSeconds,float RefillSeconds)
{
    if(!bShow)
    {
        if(bHolding)
        {
            bHolding=false;
            SetActorHiddenInGame(true);
            Glint->SetVisibility(false);
        }
        return;
    }
    if(!bHolding)
    {
        if(bHasGathered) GatherTime=RefillSeconds;
        Hold=0.f;
        bHasGathered=bHolding=true;
        SetActorHiddenInGame(false);
    }
    WaterCenter=Center;
    SetActorLocation(Center);
    WaterRadius=Radius;
    const float Dt=FMath::Clamp(DeltaSeconds,0.f,.1f);
    Hold+=Dt;
    Time+=Dt;
    DrawWater();
}

void ANatureWater::GatherWater()
{
    if(bTravelling || bHolding || !PrepareMaterials())return;
    bDriven=false;
    bHolding=true;
    Hold=0;
    SetActorTickEnabled(true);
    AdvanceWater(0);
}
void ANatureWater::ReleaseWater()
{
    if(!bHolding)return;
    Launch=WaterCenter=GetActorTransform().TransformPosition(PalmOffset);
    Course=Heading();
    bHolding=false; bTravelling=true;
    Landing=FHitResult();
    Range=TravelAge=0;
    DrawWater();
}
void ANatureWater::DropSpray()
{
    if(IsValid(Spray)) Spray->DestroyComponent();
    Spray=nullptr;
}
void ANatureWater::ClearWater()
{
    DropSpray();
    bPendingDraw=false;
    bHolding=bTravelling=bSplashing=false;
    Hold=Range=Time=0;
    ImpactAge=TravelAge=100;
    LastContact=Landing=FHitResult();
    Body->ClearAllMeshSections();
    Films->ClearAllMeshSections();
    Surfaces.Reset();
    Glint->SetVisibility(false);
    SetActorTickEnabled(false);
}

bool ANatureWater::BeginDrivenFlight(const FVector& From,const FVector& Direction)
{
    if(!IsWaterIdle() || ((!Liquid || !Thin) && !PrepareMaterials())) return false;
    bDriven=true;
    SetActorTickEnabled(false);
    SetActorHiddenInGame(false);
    SetActorLocation(From);
    Launch=WaterCenter=From;
    Course=Direction.GetSafeNormal(UE_SMALL_NUMBER,FVector::ForwardVector);
    LastContact=Landing=FHitResult();
    TravelAge=Time=Range=0.f;
    ImpactAge=100.f;
    bPendingDraw=bTravelling=true;
    return true;
}

void ANatureWater::AdvanceDrivenFlight(const FVector& Position,float Age)
{
    WaterCenter=Position;
    Range=FVector::Distance(Launch,Position);
    Time=TravelAge=FMath::Max(0.f,Age);
    bPendingDraw=true;
}

void ANatureWater::EndDrivenFlight()
{
    bTravelling=false;
    bPendingDraw=true;
}

void ANatureWater::SplashAt(const FVector& Point,const FVector& Normal,float RadiusCm)
{
    FHitResult Hit;
    Hit.bBlockingHit=true;
    Hit.TraceStart=Launch;
    Hit.TraceEnd=Hit.Location=WaterCenter;
    Hit.ImpactPoint=Point;
    Hit.ImpactNormal=Hit.Normal=Normal.GetSafeNormal(UE_SMALL_NUMBER,-Course);
    Hit.Distance=Range;
    SplashRadius=RadiusCm;
    bPendingDraw=true;
    Touch(Hit);
}

void ANatureWater::PresentDrivenWater(float DeltaSeconds,bool bPaused)
{
    if(IsWaterIdle()) return;
    if(IsHidden()!=bPaused)
    {
        SetActorHiddenInGame(bPaused);
        if(IsValid(Spray)) Spray->SetPaused(bPaused);
    }
    if(bPaused) return;
    // Present the exact first frame even when a single sweep traversed the entire shot.
    if(bPendingDraw)
    {
        DrawWater();
        bPendingDraw=false;
    }
    else if(!bTravelling) AdvanceWater(DeltaSeconds);
}

bool ANatureWater::FindSurface(FHitResult& Out,FVector From,FVector To,float Radius) const
{
    FCollisionQueryParams Q(SCENE_QUERY_STAT(NatureWater),bTraceComplex,this);
    if(GetOwner()) Q.AddIgnoredActor(GetOwner());
    if(GetInstigator()) Q.AddIgnoredActor(GetInstigator());
    if(GetAttachParentActor()) Q.AddIgnoredActor(GetAttachParentActor());
    if(Radius>0) return GetWorld()->SweepSingleByChannel(Out,From,To,FQuat::Identity,TraceChannel,FCollisionShape::MakeSphere(Radius),Q);
    return GetWorld()->LineTraceSingleByChannel(Out,From,To,TraceChannel,Q);
}
void ANatureWater::Touch(const FHitResult& Hit)
{
    bTravelling=false;
    bSplashing=true;
    ImpactAge=0;
    LastContact=Hit;
    WaterCenter=Hit.ImpactPoint;
    if(auto* C=Hit.GetComponent())
    {
        LocalHit=C->GetComponentTransform().InverseTransformPosition(Hit.ImpactPoint);
        LocalAxis=C->GetComponentTransform().InverseTransformVectorNoScale(Hit.ImpactNormal);
    }
    DropSpray();
    if(SpraySystem)
    {
        Spray=NewObject<UNiagaraComponent>(this,NAME_None,RF_Transient);
        Spray->SetAutoActivate(false);
        Spray->SetAutoDestroy(false);
        Spray->SetAsset(SpraySystem);
        Spray->SetForceSolo(!GetWorld()->IsGameWorld());
        Spray->SetAbsolute(true,true,true);
        Spray->RegisterComponent();
        Spray->SetWorldLocationAndRotation(Hit.ImpactPoint+Hit.ImpactNormal*1.7,FRotationMatrix::MakeFromZ(Hit.ImpactNormal).ToQuat());
        Spray->SetWorldScale3D(FVector(FMath::Clamp(SplashRadius/108.f,.18f,3.f)));
        Spray->Activate(true);
        if(!GetWorld()->IsGameWorld())
        {
            Spray->SetComponentTickEnabled(false);
            Spray->AdvanceSimulation(1,.001f);
        }
    }
    OnSplash.Broadcast(Hit);
}
void ANatureWater::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    AdvanceWater(DeltaSeconds);
}
void ANatureWater::AdvanceWater(float Seconds)
{
    if(!GetWorld() || !Liquid || !Thin)return;
    const float dt=FMath::Max(Seconds,0.f);
    Time+=dt;
    TravelAge+=dt;
    ImpactAge+=dt;
    if(bSplashing)
    {
        if(ImpactAge>=.68f)
        {
            bSplashing=false;
            DropSpray();
        }
        else if(Spray && !GetWorld()->IsGameWorld() && dt>0)
        {
            int n=FMath::Clamp(FMath::RoundToInt(dt*60),1,12);
            Spray->AdvanceSimulation(n,dt/n);
            Spray->SetComponentTickEnabled(false);
        }
    }
    if(bHolding)
    {
        Hold+=dt;
        WaterCenter=GetActorTransform().TransformPosition(PalmOffset);
        Landing=FHitResult();
        if(bShowLanding) FindSurface(Landing,WaterCenter,WaterCenter+Heading()*FMath::Max(1.f,MaxDistance),0);
        if(AutoReleaseAfter>0 && Hold>=AutoReleaseAfter) { ReleaseWater();return; }
    }
    else if(bTravelling)
    {
        const float d=FMath::Max(0.f,FMath::Min(FMath::Max(1.f,TravelSpeed)*dt, MaxDistance-Range));
        const FVector Next=WaterCenter+Course*d;
        FHitResult H;
        if(d>0 && FindSurface(H,WaterCenter,Next,FMath::Max(.25f,WaterRadius*.45f)))
        {
            if(H.bStartPenetrating) bTravelling=false;
            else Touch(H);
        }
        else
        {
            Range+=d; WaterCenter=Next;
            if(Range>=MaxDistance-.01f)bTravelling=false;
        }
    }
    DrawWater();
    if(!bHolding && !bTravelling && !bSplashing && TravelAge>.4f)SetActorTickEnabled(false);
}

void ANatureWater::DrawWater()
{
    using namespace NatureWater;
    // Keep the geometry scratch space across frames and successive uses of a pooled orb.
    if(!Surfaces) Surfaces=MakeShared<FWaterSurfaceBuffers>();
    FSurface& Water=Surfaces->Liquid;
    FSurface& F=Surfaces->Film;
    Water.Reset(GetActorTransform());
    F.Reset(GetActorTransform());
    double t=Time+.001*(PatternSeed%1000);
    double scale=FMath::Clamp(double(WaterRadius),1.,100.);
    double density=FMath::Clamp(double(DropletDensity),0.,2.);
    const double age=Hold;
    double pulse=0;
    Glint->SetVisibility(false);
    auto Illuminate=[this](FVector O,float Radius,float L)
    {
        if(!bEnableLight)return;
        Glint->SetWorldLocation(O);
        Glint->SetAttenuationRadius(Radius);
        Glint->SetIntensity(L);
        Glint->SetVisibility(true);
    };
    if(bHolding)
    {
        const double charge=FMath::Min(1.,age/FMath::Max(.05,double(GatherTime)));
        const double elapsed=age-GatherTime;
        const double phase=Fr((elapsed-.018)/1.063+.5)-.5;
        const double burst=FMath::Exp(-Sq(elapsed/(elapsed<0?.036:.080)));
        pulse=PulseStrength*(burst*7.6+Step(.6,.92,charge)*FMath::Exp(-FMath::Max(0.,elapsed)*5.9)*.92+
                            Step(.69,.9,elapsed)*FMath::Exp(-Sq(phase/(phase<0?.055:.156)))*.47);
        double power=.18+.82*Step(.0,.94,charge);
        double R=scale*(.113+.887*Step(-.1,1.17,charge))*(1+.035*S(9*t)+.105*burst);
        if(charge>=1) R=scale*(.954+.035*S(9*t)+.105*burst);
        Water.Lens(WaterCenter,R,t,Turbulence,power,0,Course);
        F.Orbit(WaterCenter,R,t,age,charge,power,density,PatternSeed);
        // Localised light in the moving spray. No enclosing glow mesh around the whole effect.
        const double scattered=.018*power+.087*FMath::Sqrt(pulse)+.18*PulseStrength*FMath::Exp(-Sq((elapsed-.084)/.128));
        for(int k=0;k<3;++k)
        {
            const double a=2.0943951*k+.43*S(2.31*t)+.85;
            const FVector offset(.36*S(2.9*t+k*2.83),.61*C(a),.51*S(a));
            const double span=R*(1.70+.12*C(3*t+2.1*k));
            F.Bead(WaterCenter+offset*R,FVector::UpVector,span,span,scattered*(.85+.15*S(a+4*t)),10,16,10);
        }
        Illuminate(WaterCenter,scale*4.8,.62*power+5.45*pulse);
        if(Landing.bBlockingHit && !Landing.bStartPenetrating && LandingRadius>0 && age>.34)
        {
            FVector N=Landing.ImpactNormal,Q=Landing.ImpactPoint+N*1.2;
            double alpha=Step(.34,.49,age);
            F.Bead(Q,N,LandingRadius,LandingRadius,alpha,4,56,18,true);
            F.Fan(Q,N,LandingRadius,LandingRadius*.044,0,Tau,t,0,alpha,6,0.);
        }
    }
    if(TravelAge<.377)
    {
        // A succession of hollow, perforating sheets is left in the world as the hand recoils.
        double u=TravelAge;
        FVector N=(Course+FVector::UpVector*.12).GetSafeNormal();
        FRandomStream Rand(PatternSeed);
        for(int i=0;i<3;++i)
        {
            double life=u-i*.035;
            if(life<0) continue;
            double q=life/.234,fade=1-Step(.012,1.,q);
            FVector Q=Launch+Course*(i*scale*2.8+q*scale*.68);
            // Two fists can overlap close to the headset. Limit just the expanding lip.
            double R=scale*(.98+(bDriven?1.47:2.21)*(1.-FMath::Exp(-2.54*q)));
            F.Fan(Q,N,R,scale*(1.38-.77*q),i*2.24,Tau,t,i*5.14,fade*(i?.46:.89),7,.6+q*.92);
        }
        for(int i=0;i<int(57*density);++i)
        {
            FVector V=Rand.VRand();
            double v=Rand.FRandRange(.5,1.8),w=scale*Rand.FRandRange(.007,.022);
            FVector pos=Launch+(V+Course*.24)*scale*(1.01+v*u*10)-FVector::UpVector*380*Sq(u);
            F.Bead(pos,V,w,w*4.6,1-Step(.02,.27,u));
        }
    }
    if(bTravelling)
    {
        double r=scale*(1.+.87*Step(0.,.14,TravelAge));
        // Keep a readable angular size as the orb crosses the distant boss arena.
        // Range is visual only. The concert continues to sweep its original sphere.
        if(bDriven) r=FMath::Sqrt(Sq(r)+Sq(.014*Range));
        Water.Lens(WaterCenter,r,t,Turbulence,.87,.84,Course);
        F.Bead(WaterCenter,Course,r*4.5,r*6.,.092,5,20,14);
        for(int j=0;j<3;++j)
        {
            double spread=r*(1.76+j*.47);
            F.Fan(WaterCenter-Course*(j*r*.85),Course,spread,r*1.69,2.664*j,Tau,t,j*3.8,.54,7,1.1);
        }
        FRandomStream rng(PatternSeed);
        FVector X=Orthogonal(Course),Y=Course^X;
        for(int i=0;i<15;++i)
        {
            double f=Fr(i*.157+Time*5.67),a=i*2.4+Time*9;
            FVector dir=Disc(X,Y,a);
            double dist=FMath::Min(double(Range),r*(2.1+4.6*f));
            FVector tail=WaterCenter-Course*dist+dir*(r*(.83+2.3*f));
            F.Thread(WaterCenter+dir*r*.64,tail,dir*r*.83,r*.047,t,.78*S(f*UE_PI),a);
        }
        for(int i=0;i<int(69*density);++i)
        {
            FVector d=rng.VRand();
            double f=Fr(.58*i+Time*6);
            F.Bead(WaterCenter+d*(r*(.92+2.81*f))-Course*FMath::Min(double(Range),f*r*8),Course,r*.033,r*.116,.84*S(f*UE_PI));
        }
    }
    if(bSplashing)
    {
        FVector N=LastContact.ImpactNormal,Q=LastContact.ImpactPoint;
        if(auto* Cmp=LastContact.GetComponent())
        {
            Q=Cmp->GetComponentTransform().TransformPosition(LocalHit);
            N=Cmp->GetComponentTransform().TransformVectorNoScale(LocalAxis).GetSafeNormal();
        }
        const double a=ImpactAge,R=FMath::Max(1.,double(SplashRadius)),life=1-Step(.04,.58,a);
        FVector U=Orthogonal(N),V=N^U;
        Q+=N*1.4;
        for(int i=0;i<2;++i)
        {
            double x=a-i*.066;
            if(x<0) continue;
            F.Fan(Q,N,R*(.155+.86*Step(-.05,.45,x)),R*(.139+.18*x),0,Tau,t,0,(1-Step(.018,.435,x))*.92,6,0);
        }
        for(int i=0;i<4;++i)
        {
            double dir=i*1.75+t;
            FVector D=Disc(U,V,dir);
            double v=Step(-.09,.205,a);
            F.Fan(Q+N*R*(.051+.48*v), (N+D*.43).GetSafeNormal(),R*(.13+.56*v),R*(.21+.19*v),dir,1.93,t+i,i*2.2,life,8,1.5);
        }
        FRandomStream randStream(PatternSeed+13);
        for(int i=0;i<int(144*density);++i)
        {
            double b=a+randStream.FRandRange(.018,.085);
            FVector D=Disc(U,V,i*2.39996);
            FVector vel=R*(D*randStream.FRandRange(.35,2.68)+N*randStream.FRandRange(.49,3.26));
            FVector pos=Q+D*R*.044+vel*b-FVector::UpVector*(490*b*b)-N*(R*1.34*b*b);
            if(((pos-Q)|N)<.3)continue;
            double w=R*randStream.FRandRange(.0038,.015);
            F.Bead(pos,vel-FVector::UpVector*(980*b),w,w*(1.+2.6*life),life);
            if(i%6==2)F.Thread(Q+D*R*.1,pos,N*R*.15,R*.017,t,life*.83,i);
        }
        double flash=FMath::Exp(-a*12);
        // A broad, wet contact patch and separated spray lobes directed away from the surface.
        F.Bead(Q+N*.36*R,N,R*1.31,R*.91,flash*.070+.007*life,5,24,14);
        // Use height in the local hemisphere as a surface radial mask, independent of gaze.
        F.Bead(Q,N,R*1.61,R*.018,flash*.32,9,40,12,true);
        for(int i=0;i<29;++i)
        {
            FVector D=Disc(U,V,i*2.39996);
            FVector ray=(D*randStream.FRandRange(.36,1.62)+N*randStream.FRandRange(.11,2.2)).GetSafeNormal();
            const double span=R*randStream.FRandRange(.43,1.69)*(.86+1.62*a);
            FVector loc=Q+ray*span*.44;
            F.Bead(loc,ray,R*randStream.FRandRange(.045,.163),span*.62,.083*flash,5,7,6);
        }
        if(!bHolding)Illuminate(Q+N*R*.25,R*1.92,flash*5.4);
    }
    Liquid->SetScalarParameterValue(TEXT("FlowTime"),float(t));
    Liquid->SetScalarParameterValue(TEXT("Flash"),float(pulse));
    Thin->SetScalarParameterValue(TEXT("FlowTime"),float(t));
    Water.Apply(Body); F.Apply(Films);
}

