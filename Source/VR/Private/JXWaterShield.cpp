#include "JXWaterShield.h"

#include "Components/SceneComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "JXWaterSurface.h"

struct FJXWaterGuardMesh
{
    static constexpr int32 MaxContacts=4;
    static constexpr float Life=34.f/48.f;
    struct FDrop
    {
        FVector Normal=FVector::ForwardVector;
        float Age=0.f;
        float Rotation=0.f;
        bool bNew=true;
    };
    TArray<FDrop,TInlineAllocator<MaxContacts>> Pending;
    JXTide::FSurface Patches;
    uint32 Serial=0;
    bool bDirty=false;

    static void Sphere(UProceduralMeshComponent* Target,double R)
    {
        using namespace JXTide;
        FSurface Ball;
        constexpr int N=112,M=62;
        for(int j=0;j<=M;++j)
        {
            const double Elevation=UE_PI*(double(j)/M-.5);
            for(int i=0;i<=N;++i)
            {
                const double A=Tau*i/N;
                const FVector D=Plane(X,Y,A)*C(Elevation)+Z*S(Elevation);
                if(i && j)Ball.Quad(Ball.P.Num()-N-2,N+1);
                // UV channels carry the continuous unit normal across the seam.
                Ball.Vertex(D*R,D,D.X,D.Y,D.Z,1.);
            }
        }
        Ball.Send(Target);
    }

    void Build(UProceduralMeshComponent* Target,double R)
    {
        using namespace JXTide;
        Patches.Begin();
        constexpr int N=26;
        for(int Index=0;Index<Pending.Num();++Index)
        {
            const auto& Drop=Pending[Index];
            const FVector Pole=Drop.Normal;
            const FVector Tangent=-Across(Pole);
            const FVector Right=Plane(Tangent,Tangent^Pole,Drop.Rotation);
            const FVector Up=Right^Pole;
            for(int j=0;j<=N;++j)for(int i=0;i<=N;++i)
            {
                const double U=double(i)/N,V=double(j)/N;
                const FVector Cord=(Right*(U-.5)+Up*(.5-V))*1.132;
                const double A=Cord.Size();
                const FVector D=Pole*C(A)+Cord*(A>1.e-5?S(A)/A:1.);
                if(i && j)Patches.Quad(Patches.P.Num()-N-2,N+1);
                Patches.Vertex(D*R,D,U,V,double(Index),1.,Drop.Rotation,0.);
            }
        }
        Patches.Send(Target);
        bDirty=false;
    }
};

AJXWaterShield::AJXWaterShield()
{
    PrimaryActorTick.bCanEverTick=false;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("WaterShield")));
    Surface=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("SilverSurface"));
    Ripples=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("WaterRipples"));
    for(auto* Part:{Surface.Get(),Ripples.Get()})
    {
        Part->SetupAttachment(RootComponent);
        Part->SetGenerateOverlapEvents(false);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCanEverAffectNavigation(false);
        Part->SetCastShadow(false);
        Part->SetMobility(EComponentMobility::Movable);
    }
    SetActorEnableCollision(false);
    Surface->SetTranslucentSortPriority(1);
    Ripples->SetTranslucentSortPriority(2);
}

bool AJXWaterShield::PrepareShield(float Radius,float BelowEye)
{
    if(!ShellMaterial || !RippleMaterial || !GetWorld() || GetNetMode()==NM_DedicatedServer ||
        Radius<=FMath::Abs(BelowEye)+1.f)return false;
    if(!Mesh)
    {
        Mesh=MakeShared<FJXWaterGuardMesh>();
        ShellMID=UMaterialInstanceDynamic::Create(ShellMaterial,this);
        RippleMID=UMaterialInstanceDynamic::Create(RippleMaterial,this);
        Surface->SetMaterial(0,ShellMID);
        Ripples->SetMaterial(0,RippleMID);
    }
    SphereRadius=Radius;
    Drop=BelowEye;
    ClearShield();
    FJXWaterGuardMesh::Sphere(Surface,SphereRadius);
    ShellMID->SetScalarParameterValue(TEXT("Radius"),SphereRadius);
    RippleMID->SetScalarParameterValue(TEXT("Radius"),SphereRadius);
    return HasPresentation();
}

bool AJXWaterShield::HasPresentation() const
{
    return ShellMID && RippleMID && Surface->GetNumSections()==1 && Mesh.IsValid();
}

bool AJXWaterShield::IsRaisedWithoutCollision() const
{
    return bRaised && HasPresentation() && !IsHidden() && Surface->IsVisible() &&
        !GetActorEnableCollision() && Surface->GetCollisionEnabled()==ECollisionEnabled::NoCollision &&
        Ripples->GetCollisionEnabled()==ECollisionEnabled::NoCollision;
}

void AJXWaterShield::Place(FVector Eye,FRotator Look)
{
    LookRotation=Look.Quaternion();
    // Do not spin the film with a head turn. Only the body's centre translates.
    SetActorLocationAndRotation(Eye-FVector::UpVector*Drop,FQuat::Identity);
    bPlaced=true;
}

FVector AJXWaterShield::SurfacePoint(FVector2D UV) const
{
    UV=UV.GetClampedToMaxSize(1.);
    const FVector Dir(FMath::Sqrt(FMath::Max(0.,1.-UV.SizeSquared())),UV.X,UV.Y);
    return GetActorLocation()+LookRotation.RotateVector(Dir)*SphereRadius;
}

bool AJXWaterShield::Absorb(FVector Point)
{
    if(!bPlaced || !HasPresentation() || Point.ContainsNaN())return false;
    // Combat contacts may be inside the guard. Follow the judged eye ray
    // onto the complete sphere, including its back and lower quadrants.
    const FVector Offset=FVector::UpVector*Drop;
    const FVector Ray=(Point-GetActorLocation()-Offset).GetSafeNormal(UE_SMALL_NUMBER,Facing());
    const double Along=Offset|Ray;
    const double Distance=FMath::Sqrt(FMath::Max(0.,Along*Along+FMath::Square(double(SphereRadius))-Offset.SizeSquared()))-Along;
    const FVector N=JXTide::Normal(Offset+Distance*Ray);
    LastContact=GetActorLocation()+N*SphereRadius;
    if(Mesh->Pending.Num()==FJXWaterGuardMesh::MaxContacts)
        Mesh->Pending.RemoveAt(0,1,EAllowShrinking::No);
    auto& Wave=Mesh->Pending.AddDefaulted_GetRef();
    Wave.Normal=N;
    Wave.Rotation=float(JXTide::Fr(.381966011*Mesh->Serial++)*JXTide::Tau);
    Mesh->bDirty=true;
    RippleCount=Mesh->Pending.Num();
    UE_LOG(LogTemp,Verbose,TEXT("JX_WATER guard contact=%s surface=%s normal=%s active=%d"),
        *Point.ToString(),*LastContact.ToString(),*N.ToString(),RippleCount);
    return true;
}

void AJXWaterShield::UpdateRipples()
{
    RippleCount=Mesh->Pending.Num();
    if(Mesh->bDirty)Mesh->Build(Ripples,SphereRadius);
    if(!RippleCount)return;
    FLinearColor Age(1,1,1,1);
    for(int32 I=0;I<RippleCount;++I)Age.Component(I)=Mesh->Pending[I].Age;
    RippleMID->SetVectorParameterValue(TEXT("Arrivals"),Age);
    RippleMID->SetScalarParameterValue(TEXT("RingLight"),RingStrength);
}

void AJXWaterShield::PresentShield(FVector Eye,FRotator Look,bool bGuarding,float DeltaSeconds,bool bPaused)
{
    if(!HasPresentation())return;
    if(bPaused)
    {
        if(!IsHidden())SetActorHiddenInGame(true);
        return;
    }
    bRaised=bGuarding;
#if WITH_JX_PICO_ROOM_SCENE
    // Avoid moving two dormant procedural components with every head sample.
    // A live contact still follows the player after the membrane subsides.
    if(!bGuarding && Lift<=0.f && Mesh->Pending.IsEmpty() && IsHidden())return;
#endif
    Place(Eye,Look);
    const float Dt=FMath::Max(0.f,DeltaSeconds);
    Lift=FMath::FInterpConstantTo(Lift,bRaised?1.f:0.f,Dt,bRaised?6.f:6.666667f);
    for(int32 I=Mesh->Pending.Num()-1;I>=0;--I)
    {
        auto& Wave=Mesh->Pending[I];
        if(!Wave.bNew)Wave.Age+=Dt;
        Wave.bNew=false;
        if(Wave.Age>=FJXWaterGuardMesh::Life)
        {
            Mesh->Pending.RemoveAt(I,1,EAllowShrinking::No);
            Mesh->bDirty=true;
        }
    }
    UpdateRipples();
    // A short tap can have ended before the outer crest dissolves. Keep
    // that crest alone. This never extends the gameplay guard interval.
    const bool bFilm=Lift>0.f;
    if(Surface->IsVisible()!=bFilm)Surface->SetVisibility(bFilm);
    const bool bHide=!bFilm && !RippleCount;
    if(IsHidden()!=bHide)SetActorHiddenInGame(bHide);
    if(!bFilm)return;
    FilmTime+=Dt;
    const FVector Gaze=Facing();
    ShellMID->SetVectorParameterValue(TEXT("ViewAxis"),FLinearColor(Gaze.X,Gaze.Y,Gaze.Z,0));
    ShellMID->SetScalarParameterValue(TEXT("GuardTime"),FilmTime);
    ShellMID->SetScalarParameterValue(TEXT("Deploy"),Lift);
    ShellMID->SetScalarParameterValue(TEXT("FilmLight"),FilmStrength*(WITH_JX_PICO_ROOM_SCENE ? .70f : 1.f));
}

void AJXWaterShield::ClearShield()
{
    Lift=FilmTime=0.f;
    bRaised=bPlaced=false;
    RippleCount=0;
    LastContact=FVector::ZeroVector;
    if(Mesh)
    {
        Mesh->Pending.Reset();
        Mesh->bDirty=false;
        Mesh->Serial=0;
    }
    Surface->SetVisibility(false);
    Ripples->ClearAllMeshSections();
    SetActorHiddenInGame(true);
}
