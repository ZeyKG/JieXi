#include "JXPulseWard.h"
#include "JXKatanaOptics.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "TimerManager.h"

FJXPulseWard::~FJXPulseWard()
{
    if (auto* Surface=Shell.Get())
    {
        if (AActor* Owner=Surface->GetOwner()) Owner->RemoveInstanceComponent(Surface);
        Surface->DestroyComponent();
    }
}

bool FJXPulseWard::Start(AActor& Owner, USkeletalMeshComponent& Body)
{
    auto* Material=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/BOSS/B3/KatanaLight/M_JX_PulseWard.M_JX_PulseWard"));
    auto* Sphere=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    if (!Material || !Sphere || !Body.GetSkeletalMeshAsset()) return false;

    auto* Surface=NewObject<UStaticMeshComponent>(&Owner,NAME_None,RF_Transient);
    Surface->SetMobility(EComponentMobility::Movable);
    Surface->SetStaticMesh(Sphere);
    Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Surface->SetGenerateOverlapEvents(false);
    Surface->SetCanEverAffectNavigation(false);
    Surface->SetCastShadow(false);
    Surface->SetReceivesDecals(false);
    Surface->SetVisibility(false);
    Surface->SetTranslucentSortPriority(1);
    Owner.AddInstanceComponent(Surface);
    Shell=Surface;
    Film=Surface->CreateDynamicMaterialInstance(0,Material);
    Surface->RegisterComponent();

    Samurai=&Body;
    MeshRadius=Sphere->GetBounds().BoxExtent.Z;
    BaseRadius=Body.GetSkeletalMeshAsset()->GetBounds().BoxExtent.Z*1.44;
    for (FName Bone : {FName("head"),FName("foot_l"),FName("foot_r"),FName("hand_l"),FName("hand_r"),
                       FName("pelvis"),FName("lowerarm_l"),FName("lowerarm_r"),FName("calf_l"),FName("calf_r")})
    {
        const int32 Index=Body.GetBoneIndex(Bone);
        if (Index!=INDEX_NONE) Extremities.Add(Index);
    }
    if (!Film.IsValid() || MeshRadius<=0. || BaseRadius<=0.) return false;
    // Draw a fully expired sample during the intro. This creates the actual
    // translucent PSO before the first visible contact, even on a cold cache.
    if (auto* PC=Owner.GetWorld()->GetFirstPlayerController())
    {
        FVector Eye;
        FRotator View;
        PC->GetPlayerViewPoint(Eye,View);
        Film->SetVectorParameterValue(TEXT("Ages"),FLinearColor::White);
        Surface->SetWorldLocation(Eye+View.Vector()*180.);
        Surface->SetVisibility(true);
        FTimerHandle Handle;
        Owner.GetWorldTimerManager().SetTimer(Handle,FTimerDelegate::CreateWeakLambda(Surface,[Surface]()
        {
            Surface->SetVisibility(false);
        }),1.2f,false);
    }
    return true;
}

void FJXPulseWard::Update(double Now, FVector Crown, JXKatana::FOptics* Optics)
{
    const auto* Body=Samurai.Get();
    if (!Body || !Shell.IsValid() || !Film.IsValid()) return;
    const double Delta=FMath::Max(0.,Now-Clock);
    Clock=FMath::Max(Now,Clock);
    const FTransform& Transform=Body->GetComponentTransform();
    Rotation=Transform.GetRotation();
    const double Scale=Transform.GetScale3D().GetAbsMax();
    // Include the crown as one fixed envelope around its pivot. Individual
    // spinning fragments and the sweeping blade must not pump the radius.
    const FVector Rest=Transform.TransformPosition(Body->GetSkeletalMeshAsset()->GetBounds().Origin);
    Center=FMath::Lerp(Rest,Crown,.29);
    double Needed=FMath::Max(BaseRadius*Scale,FVector::Dist(Center,Crown)+Scale*42.);
    for (int32 Index : Extremities)
        Needed=FMath::Max(Needed,FVector::Dist(Center,Body->GetBoneTransform(Index).GetLocation())+Scale*17.);
    Radius=Needed+FMath::Max(0.,Radius-Needed)*FMath::Exp(-Delta*4.);

    if (!Shell->IsVisible()) return;
    for (FHit& Hit : Hits)
    {
        Hit.Age=Clock-Hit.Start;
        Hit.Normal=Rotation.RotateVector(Hit.Local);
    }
    Present(Optics);
}

bool FJXPulseWard::Sweep(FVector From, FVector To, double BallRadius, double& Fraction, FVector& Point) const
{
    if (Radius<=0. || !Shell.IsValid()) return false;
    const FVector Offset=From-Center, Travel=To-From;
    const double A=Travel.SizeSquared();
    if (A<=UE_DOUBLE_SMALL_NUMBER) return false;
    const double B=Offset|Travel;
    const double C=Offset.SizeSquared()-FMath::Square(Radius+BallRadius);
    const double D=B*B-A*C;
    if (D<0.) return false;
    const double Enter=C<=0. ? 0. : (-B-FMath::Sqrt(D))/A;
    if (Enter<0. || Enter>1. || Enter>=Fraction-1.e-6) return false;
    Fraction=Enter;
    // The swept ball's centre stops one ball radius short of the film.
    Point=Center+(Offset+Travel*Enter).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER,-Travel.GetSafeNormal())*Radius;
    return true;
}

void FJXPulseWard::Impact(FVector Point, JXKatana::FOptics* Optics)
{
    LastImpactNormal=(Point-Center).GetSafeNormal();
    FHit& Hit=Hits[ImpactCount++ % UE_ARRAY_COUNT(Hits)];
    Hit={LastImpactNormal,0.,Rotation.UnrotateVector(LastImpactNormal),Clock};
    Present(Optics);
    UE_LOG(LogTemp,Display,TEXT("JX_PULSE ward t=%.4f index=%d radius=%.1f center=%s point=%s normal=%s"),
        Clock,ImpactCount,Radius,*Center.ToString(),*Point.ToString(),*LastImpactNormal.ToString());
}

void FJXPulseWard::Present(JXKatana::FOptics* Optics)
{
    const bool bActive=FMath::Min3(Hits[0].Age,Hits[1].Age,Hits[2].Age)<Duration;
    if (Optics) Optics->SetWard(*this);
    if (!bActive)
    {
        Shell->SetVisibility(false);
        return;
    }
    Shell->SetWorldTransform(FTransform(Rotation,Center,FVector(Radius/MeshRadius)));
    Film->SetScalarParameterValue(TEXT("SongSeconds"),Clock);
    Film->SetVectorParameterValue(TEXT("Ages"),FLinearColor(Hits[0].Age,Hits[1].Age,Hits[2].Age));
    static const FName Names[]={TEXT("TouchA"),TEXT("TouchB"),TEXT("TouchC")};
    for (int32 I=0;I<UE_ARRAY_COUNT(Hits);++I)
    {
        const FVector& N=Hits[I].Normal;
        if (Hits[I].Age<Duration) Film->SetVectorParameterValue(Names[I],FLinearColor(N.X,N.Y,N.Z));
    }
    Shell->SetVisibility(true);
}
