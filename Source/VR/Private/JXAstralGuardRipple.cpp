#include "JXAstralGuardRipple.h"

#include "B1DualGunActor.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "JXWallConcert.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace
{
// Contact-space patch on the outside of a body capsule or inside a shield.
struct FImpactSurface
{
    FVector A, B;
    double Radius, Span;
    bool bInsideSphere=false;

    FVector Sample(FVector Local, FVector& Normal) const
    {
        const FVector Plane(Local.X*Span,Local.Y*Span,0.);
        const FVector Axis=bInsideSphere ? A : FMath::ClosestPointOnSegment(Plane,A,B);
        Normal=(Plane-Axis).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER,FVector::UpVector);
        const double Lift=Span*(.003+Local.Z);
        if (!bInsideSphere) return Axis+Normal*(Radius+Lift);
        // Lift both the ribbons and the film's displaced crest towards the viewer.
        Normal=-Normal;
        return Axis-Normal*(Radius-Lift);
    }
};

struct FGuardMesh
{
    TArray<FVector> Positions, Normals;
    TArray<FVector2D> UV;
    TArray<FColor> Colors;
    TArray<int32> Indices;

    void Install(UProceduralMeshComponent& Mesh,int32 Section) const
    {
        Mesh.CreateMeshSection(Section,Positions,Indices,Normals,UV,Colors,{},false);
    }
};

void BuildFilm(const FImpactSurface& Surface,UProceduralMeshComponent& Mesh)
{
    constexpr int32 Spokes=80, Rings=36;
    FGuardMesh Film;
    FVector Up;
    Film.Positions.Add(Surface.Sample(FVector::ZeroVector,Up));
    Film.Normals.Add(Up);
    Film.UV.Emplace(.5,.5);
    for (int32 S=0; S<Spokes; ++S)
    {
        const double Phi=UE_TWO_PI*S/Spokes;
        const FVector Tangent(FMath::Cos(Phi),FMath::Sin(Phi),0.);
        for (int32 J=1; J<=Rings; ++J)
        {
            const FVector P=Tangent*(double(J)/Rings);
            FVector N;
            Film.Positions.Add(Surface.Sample(P,N));
            Film.Normals.Add(N);
            Film.UV.Emplace(.5+.5*P.X,.5+.5*P.Y);
            const int32 I=1+S*Rings+J-1, K=1+((S+1)%Spokes)*Rings+J-1;
            if (J==1) Film.Indices.Append({0,K,I});
            else Film.Indices.Append({I-1,K,I,I-1,K-1,K});
        }
    }
    Film.Install(Mesh,0);
}

// Midpoint displacement gives long bends and progressively finer kinks without
// moving the endpoints where a leader touches down or a daughter arc branches.
TArray<FVector> FracturePath(TArray<FVector> Points, FRandomStream& Random, int32 Passes)
{
    for (int32 Pass=0; Pass<Passes; ++Pass)
    {
        TArray<FVector> Refined;
        Refined.Reserve(2*Points.Num()-1);
        Refined.Add(Points[0]);
        for (int32 I=1; I<Points.Num(); ++I)
        {
            const FVector D=Points[I]-Points[I-1];
            const FVector Side(-D.Y,D.X,0.);
            FVector Mid=Points[I-1]+D*Random.FRandRange(.38f,.62f)
                +Side*Random.FRandRange(-.24f,.24f);
            Mid.Z=FMath::Max(.003,Mid.Z+D.Size()*Random.FRandRange(-.083f,.083f));
            Refined.Add(Mid);
            Refined.Add(Points[I]);
        }
        Points=MoveTemp(Refined);
    }
    return Points;
}

void AddChannel(FGuardMesh& Mesh,const FImpactSurface& Surface,const TArray<FVector>& Channel,
    double Width, const FLinearColor& Timing, double StartAlong=0., double EndAlong=1.)
{
    TArray<FVector> P,N;
    TArray<double> Lengths;
    double Length=0.;
    for (const FVector& V : Channel)
    {
        FVector Normal;
        const FVector Current=Surface.Sample(V,Normal);
        if (!P.IsEmpty()) Length+=FVector::Distance(P.Last(),Current);
        Lengths.Add(Length);
        P.Add(Current);
        N.Add(Normal);
    }
    if (Length<.01) return;
    const FColor Packed=Timing.ToFColor(false);
    const int32 First=Mesh.Positions.Num();
    for (int32 I=0; I<P.Num(); ++I)
    {
        const double T=Lengths[I]/Length;
        const FVector Dir=(P[FMath::Min(I+1,P.Num()-1)]-P[FMath::Max(I-1,0)]).GetSafeNormal();
        const FVector Across=(N[I]^Dir).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER,FVector::ForwardVector);
        const FVector Out=(Dir^Across).GetSafeNormal();
        const double W=Surface.Span*Width*FMath::Lerp(1.,.23,T*T);
        // Crossed ribbons keep an edge-on stroke legible in either eye.
        for (int32 Plane=0; Plane<2; ++Plane)
        {
            const FVector Arm=(Plane==0 ? Across : .76*Out)*W;
            for (int32 Edge=0; Edge<2; ++Edge)
            {
                Mesh.Positions.Add(P[I]+(Edge ? Arm : -Arm));
                Mesh.Normals.Add(N[I]);
                Mesh.UV.Emplace(FMath::Lerp(StartAlong,EndAlong,T),Edge);
                Mesh.Colors.Add(Packed);
            }
            if (I>0)
            {
                const int32 J=First+4*I+2*Plane;
                Mesh.Indices.Append({J-4,J,J+1,J-4,J+1,J-3});
            }
        }
    }
}

void BuildDischarge(const FImpactSurface& Surface,FRandomStream& Random,UProceduralMeshComponent& Mesh)
{
    FGuardMesh Field;
    const double Heading=Random.FRand()*UE_TWO_PI;
    // Three successive topologies: initial strike, a forked return and a short residual snap.
    for (int32 Burst=0; Burst<3; ++Burst)
    {
        const int32 Count=Burst==0 ? 4 : (Burst==1 ? 3 : 2);
        for (int32 I=0; I<Count; ++I)
        {
            const double Phi=Heading+I*2.40+Burst*1.91+Random.FRandRange(-.44f,.44f);
            const FVector D(FMath::Cos(Phi),FMath::Sin(Phi),0.), S(-D.Y,D.X,0.);
            const double Reach=Random.FRandRange(.45f,.96f)*(Burst==2 ? .73 : 1.);
            const double Bend=Random.FRandRange(-.18f,.18f);
            const double Lift=Random.FRandRange(.09f,.28f);
            const float Born=.012f+Burst*.127f+Random.FRandRange(0.f,.035f);
            const FLinearColor Timing(Born,Random.FRandRange(.10f,.19f),
                Random.FRandRange(.72f,1.f),0.f);
            const auto Point=[&](double T,double Deflection,double Height)
            { return D*(T*Reach)+S*Deflection+FVector::UpVector*Height; };
            TArray<FVector> Main=FracturePath({Point(.012,0,.008),Point(.17,-.25*Bend,.025),
                Point(.42,Bend,Lift),Point(.62,1.4*Bend,.025),Point(.80,-.18*Bend,.043),
                Point(1.,0,.006)},Random,3);
            AddChannel(Field,Surface,Main,Random.FRandRange(.016f,.025f),Timing);
            for (int32 F=0; F<3; ++F)
            {
                const int32 Joint=Random.RandRange(6,Main.Num()-8);
                const FVector From=Main[Joint];
                const double Fork=Random.FRandRange(.085f,.26f)*(F%2 ? -1. : 1.);
                FVector To=From+D*Random.FRandRange(.07f,.24f)+S*Fork;
                To.Z=Random.FRandRange(.003f,.032f);
                const FVector Elbow=(To+From)*.5+FVector::UpVector*Random.FRandRange(.018f,.072f);
                const double U=double(Joint)/(Main.Num()-1);
                AddChannel(Field,Surface,FracturePath({From,Elbow,To},Random,3),
                    Random.FRandRange(.0048f,.009f),FLinearColor(Born,Timing.G,.52f,0.f),U,FMath::Min(1.,U+.25));
            }
            // Short lifted paths carry individual moving ion sparks after the return stroke.
            for (int32 M=0; M<4; ++M)
            {
                const FVector From=Main[Random.RandRange(3,Main.Num()-3)];
                const FVector To=From+D*Random.FRandRange(.04f,.13f)+S*Random.FRandRange(-.07f,.07f)
                    +FVector::UpVector*Random.FRandRange(.06f,.17f);
                AddChannel(Field,Surface,{From,(From+To)*.5+FVector::UpVector*.023,To},
                    Random.FRandRange(.0032f,.006f),FLinearColor(Born+.085f,Random.FRandRange(.09f,.17f),.89f,1.f));
            }
        }
    }
    // Small slanted sheets of ionized air sit just over the contact. Their
    // projected silhouettes and local drift differ as the struck limb turns.
    for (int32 Cloud=0; Cloud<4; ++Cloud)
    {
        const double Angle=Heading+Cloud*1.93;
        const FVector Along(FMath::Cos(Angle),FMath::Sin(Angle),0.);
        const FVector Side(-Along.Y,Along.X,Random.FRandRange(.3f,1.05f));
        const FVector Center=Along*Random.FRandRange(.018f,.135f)+FVector::UpVector*Random.FRandRange(.03f,.11f);
        const double Spread=Random.FRandRange(.13f,.235f);
        const int32 First=Field.Positions.Num();
        const FColor Packed=FLinearColor(.022f+.058f*Cloud,Random.FRandRange(.22f,.33f),
            Random.FRandRange(.32f,.65f),.5f).ToFColor(false);
        for (int32 J=0; J<4; ++J)
        {
            const double X=(J&1) ? 1. : -1., Y=(J&2) ? 1. : -1.;
            FVector N;
            Field.Positions.Add(Surface.Sample(Center+Spread*(X*Along+.70*Y*Side),N));
            Field.Normals.Add(N);
            Field.UV.Emplace(.5+.5*X,.5+.5*Y);
            Field.Colors.Add(Packed);
        }
        Field.Indices.Append({First,First+2,First+1,First+1,First+2,First+3});
    }
    Field.Install(Mesh,1);
}

float BuildRipplePatch(const FImpactSurface& Surface,UProceduralMeshComponent& Mesh,
    UMaterialInstanceDynamic& Film,UMaterialInstanceDynamic& Discharge,int32 Seed,double SkinTolerance)
{
    FRandomStream Random(Seed);
    const float Phase=Random.FRand();
    BuildFilm(Surface,Mesh);
    BuildDischarge(Surface,Random,Mesh);
    Film.SetScalarParameterValue(TEXT("Phase"),Phase);
    Film.SetScalarParameterValue(TEXT("WaveLift"),.060*Surface.Span);
    Film.SetScalarParameterValue(TEXT("SkinTolerance"),SkinTolerance);
    Discharge.SetScalarParameterValue(TEXT("SkinTolerance"),SkinTolerance);
    JXAstralRipple::Update(Mesh,Film,Discharge,0.);
    return Phase;
}
}

void JXAstralRipple::BuildSpherePatch(UProceduralMeshComponent& Mesh, UMaterialInstanceDynamic& Film,
    UMaterialInstanceDynamic& Discharge, double Radius, double Span, int32 Seed)
{
    const FVector Centre(0.,0.,-Radius);
    // These two-sided materials fade against scene depth. A narrow tolerance
    // prevents a distant wave from drawing over the player's raised hands.
    BuildRipplePatch({Centre,Centre,Radius,Span,true},Mesh,Film,Discharge,Seed,3.);
}

void JXAstralRipple::Update(UProceduralMeshComponent& Mesh, UMaterialInstanceDynamic& Film,
    UMaterialInstanceDynamic& Discharge, double NormalizedAge)
{
    const double Age=FMath::Clamp(NormalizedAge,0.,1.);
    Film.SetScalarParameterValue(TEXT("Age"),Age);
    const bool bShowDischarge=Age<.65;
    if (bShowDischarge) Discharge.SetScalarParameterValue(TEXT("Age"),Age);
    if (Mesh.IsMeshSectionVisible(1)!=bShowDischarge)
        Mesh.SetMeshSectionVisible(1,bShowDischarge);
}

void AJXWallConcert::PlayGuardRipple(const FAstralGuardHit& Hit,double Time)
{
    AB1DualGunActor* B1=GetAstralBoss();
    if (!B1 || !GuardRippleMaterial || !GuardDischargeMaterial || Hit.Bone.IsNone()) return;
    FGuardRipple* Slot=&GuardRipples[0];
    for (FGuardRipple& Candidate : GuardRipples)
        if (Candidate.Start<Slot->Start) Slot=&Candidate;
    UProceduralMeshComponent* Mesh=Slot->Mesh.Get();
    if (!Mesh)
    {
        Mesh=NewObject<UProceduralMeshComponent>(B1,NAME_None,RF_Transient);
        Mesh->SetMobility(EComponentMobility::Movable);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetGenerateOverlapEvents(false);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->SetCastShadow(false);
        Mesh->SetReceivesDecals(false);
        Mesh->BoundsScale=1.20f;
        Mesh->SetupAttachment(B1->Body,Hit.Bone);
        B1->AddInstanceComponent(Mesh);
        Mesh->RegisterComponent();
        Slot->Mesh=Mesh;
        Slot->Tint=Mesh->CreateDynamicMaterialInstance(0,GuardRippleMaterial);
        Slot->Discharge=Mesh->CreateDynamicMaterialInstance(1,GuardDischargeMaterial);
        auto* Light=NewObject<UPointLightComponent>(B1,NAME_None,RF_Transient);
        Light->SetMobility(EComponentMobility::Movable);
        Light->SetupAttachment(Mesh);
        Light->SetCastShadows(false);
        Light->SetLightingChannels(false,true,false);
        Light->SetIntensityUnits(ELightUnits::Candelas);
        Light->SetLightColor(FLinearColor(.43f,.34f,1.f));
        Light->SetIntensity(0.f);
        B1->AddInstanceComponent(Light);
        Light->RegisterComponent();
        Slot->ContactLight=Light;
    }
    Mesh->AttachToComponent(B1->Body,FAttachmentTransformRules::KeepWorldTransform,Hit.Bone);
    const FTransform Frame(FRotationMatrix::MakeFromZ(Hit.Normal).ToQuat(),Hit.Point);
    Mesh->SetWorldTransform(Frame);
    const double Scale=B1->Body->GetComponentScale().GetAbsMax();
    const double Span=FMath::Clamp(Hit.Radius*5.8,31.*Scale,49.*Scale);
    const double Offset=.87*Span;
    const FVector Shift=FVector::UpVector*Offset;
    const FImpactSurface Surface{Frame.InverseTransformPosition(Hit.AxisA)-Shift,
        Frame.InverseTransformPosition(Hit.AxisB)-Shift,Hit.Radius+Offset,Span};
    const float Phase=BuildRipplePatch(Surface,*Mesh,*Slot->Tint.Get(),*Slot->Discharge.Get(),
        HashCombineFast(GetTypeHash(Time),int32(Slot-GuardRipples)),FMath::Max(4.*Scale,Hit.Radius*.90));
    Slot->Start=Time;
    Slot->ContactLight->SetRelativeLocation(FVector(0.,0.,Span*.12));
    Slot->ContactLight->SetAttenuationRadius(Span*.92);
    Slot->ContactLight->SetSourceRadius(Span*.033);
    Slot->ContactLight->SetIntensity(54.f);
    Slot->ContactLight->SetVisibility(true);
    Mesh->SetVisibility(true);
    UE_LOG(LogTemp,Verbose,TEXT("JX_ASTRAL guardRipple bone=%s point=%s spanCm=%.1f phase=%.3f song=%.4f"),
        *Hit.Bone.ToString(),*Hit.Point.ToString(),Span,Phase,Time);
}

void AJXWallConcert::UpdateGuardRipples(double Time)
{
    for (FGuardRipple& Slot : GuardRipples)
    {
        if (Slot.Start<0. || !Slot.Mesh.IsValid()) continue;
        const double Age=FMath::Max(0.,Time-Slot.Start)/JXAstralRipple::Duration;
        if (Age>=1.)
        {
            Slot.Start=-1.;
            Slot.Mesh->SetVisibility(false);
            Slot.ContactLight->SetVisibility(false);
            continue;
        }
        JXAstralRipple::Update(*Slot.Mesh.Get(),*Slot.Tint.Get(),*Slot.Discharge.Get(),Age);
        if (Slot.Mesh->IsMeshSectionVisible(1))
        {
            const double Return=(Age-.19)/.046, Last=(Age-.35)/.035;
            const double Pulse=FMath::Exp2(-21.*Age)+.62*FMath::Exp2(-Return*Return)+.21*FMath::Exp2(-Last*Last);
            Slot.ContactLight->SetIntensity(54.*Pulse);
        }
        else if (Slot.ContactLight->IsVisible())
        {
            Slot.ContactLight->SetVisibility(false);
        }
    }
}

void AJXWallConcert::ClearGuardRipples()
{
    for (FGuardRipple& Slot : GuardRipples)
    {
        if (Slot.ContactLight.IsValid()) Slot.ContactLight->DestroyComponent();
        if (Slot.Mesh.IsValid()) Slot.Mesh->DestroyComponent();
        Slot=FGuardRipple{};
    }
}
