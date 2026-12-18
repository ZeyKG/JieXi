#include "JXFireGlove.h"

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

// FireFist's knuckle-rooted flame, embers and 8x8 soot flipbook.
// Use the existing player's view and pose, including the mirrored left fist.
void DrawHandFire(USkeletalMeshComponent* Glove,UProceduralMeshComponent* FX,
    const FVector& EyePosition,float T,float Heat,float Burn)
{
    FX->SetVisibility(Burn>0.f);
    if(Burn<=0.f) return;
    const FTransform World=Glove->GetComponentTransform();
    const FVector Eye=World.InverseTransformPosition(EyePosition);
    const FVector Up=World.InverseTransformVector(FVector::UpVector).GetSafeNormal();
    static const FName Knuckles[]={TEXT("pinky_01_r"),TEXT("ring_01_r"),TEXT("middle_01_r"),
        TEXT("index_01_r"),TEXT("thumb_02_r"),TEXT("index_02_r"),TEXT("pinky_02_r")};
    TArray<FVector,TInlineAllocator<16>> Roots;
    for(FName Joint:Knuckles)
        Roots.Add(Glove->GetSocketTransform(Joint,RTS_Component).GetLocation());
    Roots.Append({FVector(-3.2,4,.8),FVector(0,4.6,1.1),FVector(3.2,4,.8),
        FVector(-3.6,1,-1),FVector(3.8,1,-1),FVector(-3.7,6,-2.7),FVector(4,6,-2.7)});
    TArray<FVector> V;
    TArray<FVector2D> UV;
    TArray<FLinearColor> Color;
    TArray<int32> Tri;
    auto Quad=[&](FVector P,FVector Side,FVector Rise,float Seed,float Alpha,bool Ember)
    {
        const int N=V.Num();
        for(int K=0;K<4;++K)
        {
            V.Add(P+Side*(K%2*2-1)+Rise*(K/2-.17));
            UV.Emplace(K%2,K/2);
            Color.Emplace(Seed,Ember?1.f:0.f,0.f,Alpha*Burn);
        }
        Tri.Append({N,N+1,N+2,N+2,N+1,N+3});
    };
    for(int J=0;J<Roots.Num();++J)
    {
        const float Seed=FMath::Frac((J+1)*.618034f);
        const FVector Root=Roots[J];
        const FVector Out=(Root-FVector(0,5,-2)).GetSafeNormal();
        const FVector Across=FVector::CrossProduct((Eye-Root).GetSafeNormal(),Up).GetSafeNormal();
        const float Flicker=.5f+.5f*FMath::Sin(T*(4.1f+Seed*3.f)+J*2.2f);
        const float Height=(4.9f+3.45f*Seed+2.35f*Flicker)*(1.f+.19f*Heat)*(.22f+.78f*Burn);
        FVector Base=Root+Out*(J<7?.64f:.25f);
        FVector Rise=Up+Out*.26+Across*(.14*FMath::Sin(T*3.7+J*4.));
        Quad(Base,Across*(1.35f+Seed*.62f),Rise*Height,Seed,.28f+.19f*Flicker+.14f*Heat,false);
        const float Age=FMath::Frac(T*(.72f+Seed*.69f)+Seed);
        const FVector Spark=Base+Up*(Age*(8.f+Seed*6.f))+Out*(1.f+Age*3.f)+Across*FMath::Sin(T*3.+J);
        Quad(Spark,Across*(.042+.038*Seed),Up*(.18+.16*Seed),Seed,.8f*FMath::Sin(PI*Age),true);
    }
    if(FX->GetNumSections()==0) FX->CreateMeshSection_LinearColor(0,V,Tri,{},UV,Color,{},false,false);
    else FX->UpdateMeshSection_LinearColor(0,V,{},UV,Color,{},false);
    // The pack uses an 8 x 8 smoke flipbook. Drift in world up, behind the flame.
    V.Reset(); Tri.Reset(); UV.Reset(); Color.Reset();
    const FVector Side=FVector::CrossProduct(Eye.GetSafeNormal(),Up).GetSafeNormal();
    for(int J=0;J<12;++J)
    {
        const float Seed=FMath::Frac(.618034f*(J+1));
        const float Age=FMath::Frac(T*(.79f+.32f*Seed)+J/12.f);
        const float Radius=(5.2f+Age*6.8f)*(1+.18f*Heat);
        const FVector Offset=Side*(Seed*10.-5.+Age*2.8*FMath::Sin(T*2.+J));
        const FVector P=FVector(0,6,-1.5)+Offset+Up*(2.4+Age*14.)-Eye.GetSafeNormal()*3.5;
        const int N=V.Num();
        for(int K=0;K<4;++K)
        {
            V.Add(P+Radius*(Side*(K%2*2-1)+Up*(1-K/2*2)));
            UV.Emplace(K%2,K/2);
            Color.Emplace(Age,.39f*Burn,0.f,1.f);
        }
        Tri.Append({N,N+1,N+2,N+2,N+1,N+3});
    }
    if(FX->GetNumSections()<2) FX->CreateMeshSection_LinearColor(1,V,Tri,{},UV,Color,{},false,false);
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
            const double Width=Perspective*(bCentre ? 8.4*FMath::Square(1.-U) : SpiralLineWidth*(Strand?.90:1.));
            const float Opacity=Grow*(Strand?.54f:.41f)*(1.f-FMath::SmoothStep(.65f,1.f,U))
                *(.82f+.18f*FMath::Cos(Phase+U*16.f+Strand));
            // R=0 uses only the line profile of M_PunchStreak. B breaks it up into sparks.
            const FLinearColor Mask=bCentre
                ? FLinearColor(0.f,.37f,.51f,Grow*.40f*(1.f-FMath::SmoothStep(.02f,.76f,U)))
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
    UVoidShieldComponent* Guard)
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
    if(!Flame || !Soot || !Ember || !Streak.IsValid() ||
       !Smoke || !ShotSystem.IsValid() || !HitSystem.IsValid()) return false;
#if WITH_EDITOR
    for(auto* Mat : {Flame,Soot,Ember,Streak.Get()}) Mat->EnsureIsComplete();
    for(auto* System : {Smoke,ShotSystem.Get(),HitSystem.Get()}) System->WaitForCompilationComplete(true,false);
#endif
    Concert=&Owner;
    Shield=Guard;
    Guard->SetPresentationMaterial(Ember);
    for(int32 Side=0;Side<2;++Side)
    {
        FHand& H=Hands[Side];
        USkeletalMeshComponent* Hand=Side==0?Left:Right;
        H.Mesh=Hand;
        H.Flame=JXFire::Component<UProceduralMeshComponent>(Owner,Hand);
        H.Flame->SetMaterial(0,Flame);
        H.Flame->SetMaterial(1,Soot);
        H.Flame->SetTranslucentSortPriority(2);
        H.Smoke=JXFire::Component<UNiagaraComponent>(Owner,Hand);
        H.Smoke->SetAsset(Smoke);
        H.Smoke->SetRelativeLocation(FVector(0.,7.,3.));
        H.Smoke->SetAbsolute(false,true,true);
        H.Smoke->SetWorldRotation(FRotator::ZeroRotator);
        H.Smoke->SetTranslucentSortPriority(-1);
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
    // Both hands use the accepted punch's age. No charge timer or input handler.
    const float Burn=1.f-FMath::SmoothStep(0.f,.09f,Age)+FMath::SmoothStep(.215f,.365f,Age);
    const float Heat=FMath::Max(.15f*Brace,1.f-Burn);
    if(!Smoke->IsActive()) Smoke->Activate(true);
    else if(Smoke->IsPaused()) Smoke->SetPaused(false);
    Smoke->SetWorldScale3D(FVector(1.45f*FMath::Max(.01f,Burn)*H.Mesh->GetComponentScale().GetAbsMax()));
    Smoke->SetVisibility(Burn>.02f);
    JXFire::DrawHandFire(H.Mesh.Get(),H.Flame.Get(),Eye,Time+(Side==0?3.46f:0.f),Heat,Burn);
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

void FJXFireGlove::Impact(const FVector& Point,float Scale,int32 InstantHand)
{
    FBurst& Hit=Bursts.AddDefaulted_GetRef();
    auto* FX=JXFire::Particles(*Concert.Get(),HitSystem.Get(),Point);
    Hit.Sparks=FX;
    // Keep the real Niagara burst anchored on the contact. A near-eye
    // hit should not cover the entire target or the next judgement.
    FX->SetWorldScale3D(FVector(PLATFORM_ANDROID ? Scale*.46f : Scale));
    FX->SetVariableFloat(TEXT("User.Loop Duration Middle"),.45f);
    FX->SetVariableLinearColor(TEXT("User.Trail Color"),PLATFORM_ANDROID ? FLinearColor(3.4f,.042f,.008f,1) : FLinearColor(9,.18f,.06f,1));
    FX->Activate(true);
    FX->AdvanceSimulation(10,1.f/60.f);
    // City hands and Astral eyes resolve immediately. Trace the accepted hit
    // without creating another projectile or delaying the contact.
    if(InstantHand!=INDEX_NONE && Hands[InstantHand].Mesh.IsValid())
    {
        const FVector Start=Hands[InstantHand].Mesh->GetComponentTransform().TransformPosition(FVector(0.,9.,0.));
        const FVector Delta=Point-Start;
        Hit.Trace=JXFire::Component<UProceduralMeshComponent>(*Concert.Get());
        Hit.Trace->SetMaterial(0,Streak.Get());
        Hit.Trace->SetWorldLocation(Point);
        Hit.Trace->SetVisibility(true);
        JXFire::DrawMeteorLines(Hit.Trace.Get(),Delta.GetSafeNormal(),Delta.Size());
    }
    UE_LOG(LogTemp,Verbose,TEXT("JX_FIRE contact at=%s instantHand=%d scale=%.2f"),*Point.ToString(),InstantHand,Scale);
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
        if(auto* Trace=Hit.Trace.Get()) Trace->SetVisibility(!bPaused);
        if(auto* FX=Hit.Sparks.Get())
        {
            FX->SetVisibility(!bPaused);
            if(FX->IsPaused()!=bPaused) FX->SetPaused(bPaused);
            if(!bPaused && Hit.Age<.16f && Hit.Age+DeltaSeconds>=.16f) FX->Deactivate();
        }
        if(bPaused) continue;
        Hit.Age+=DeltaSeconds;
        if(Hit.Age>=.09f) JXFire::Release(Hit.Trace);
        if(Hit.Age>=1.35f)
        {
            JXFire::Release(Hit.Sparks);
            Bursts.RemoveAtSwap(I);
        }
    }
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
    for(FHand& H:Hands)
    {
        JXFire::Release(H.Flame);
        JXFire::Release(H.Smoke);
    }
    if(auto* Guard=Shield.Get()) Guard->SetPresentationMaterial(nullptr);
}
