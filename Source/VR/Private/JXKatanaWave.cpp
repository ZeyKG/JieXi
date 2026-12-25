#include "JXKatanaWave.h"
#include "JXKatanaArcs.inl"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace JXKatana
{
bool LoadLight(TArray<TObjectPtr<UMaterialInterface>>& Materials)
{
    Materials.Reset();
    constexpr const TCHAR* Path=TEXT("/Game/BOSS/B3/KatanaLight/M_JX_KatanaLight.M_JX_KatanaLight");
    UMaterialInterface* Material=LoadObject<UMaterialInterface>(nullptr,Path);
    if (!Material)
    {
        UE_LOG(LogTemp,Error,TEXT("Missing Pulse Grove light material %s"),Path);
        return false;
    }
    Materials.Add(Material);
    return true;
}

// Rest silhouette from the sampled swing. Depth is added during flight.
static FVector SampleArc(int32 Cut, double U)
{
    const double Frame = FMath::Clamp(U,0.,1.)*16.;
    const int32 I = FMath::Min(15,FMath::FloorToInt(Frame));
    const auto Read = [Cut](int32 Index)
    {
        const float* P = Arc[Cut][FMath::Clamp(Index,0,16)];
        return FVector(P[0],0.,.635*P[1]+.773*P[2]);
    };
    const FVector A = Read(I), B = Read(I+1);
    return FMath::CubicInterp(A,(B-Read(I-1))*.5,B,(Read(I+2)-A)*.5,Frame-I);
}

// Each extension follows the endpoint tangent of the sampled animation.
// The weak downward bend preserves its silhouette beyond the original tips.
static FVector ContinueArc(int32 Cut, double U)
{
    if (U>=0. && U<=1.) return SampleArc(Cut,U);
    const double End = U<0. ? 0. : 1.;
    const FVector P = SampleArc(Cut, End);
    const FVector In = SampleArc(Cut, End+(U<0. ? 1. : -1.)/16.);
    const double S = FMath::Abs(U-End)*2.45;
    return P + (P-In).GetSafeNormal()*S - FVector::UpVector*(.18*S*S);
}

// The signed second coordinate runs from the front halo through a shared
// crest at zero and along the travelling wake. Store the rest curve in UV2.
static constexpr int32 Steps=112, Extension=22;
static_assert(Steps+2*Extension+1==Columns);

void UpdateFlight(UProceduralMeshComponent& Mesh, double Age, double Alpha, double Distance, double Speed)
{
    const double Radius=Mesh.GetComponentScale().X;
    const double Length=FMath::Min3(Distance,Speed*.26,FMath::Min(775.,Radius*5.8));
    const auto& Sheet=Mesh.GetProcMeshSection(Edge)->ProcVertexBuffer;
    const double Facing=Sheet[0].UV1.Y;
    const double Seed=Sheet[0].UV1.X;
    const double Open=FMath::SmoothStep(0.,.22,Age);
    const double Reach=FMath::SmoothStep(.18,1.,Alpha);
    // Keep the centre ahead of the tips, with little parallax even at guard range.
    const double Bow=.16*FMath::Min(.96+.51*Reach,.025+.49*Distance/Radius);
    const double Elevation=.055*(.58+.46*Open+.37*Reach);
    const double Bank=.16*(1.-Open)-.062*Reach;
    // Widen the light on either side of the crest in local Z. Keep the
    // sampled cut, its bank and the far end of the wake in place.
    constexpr double FaceWidth=1.25;
    struct FSection
    {
        double Span, Peel, Depth, Width;
    };
    FSection Shape[Rows];
    for (int32 J=RootRow;J<Rows;++J)
    {
        const double V=Sheet[J].UV0.Y;
        const double Delay=Length*V/FMath::Max(Speed,1.);
        const double Previous=FMath::Max(0.,Age-Delay);
        const double Phase=Alpha*Previous/FMath::Max(.0001,Age);
        const double Spread=FMath::SmoothStep(0.,.22,Previous);
        const double Curl=FMath::SmoothStep(.18,1.,Phase);
        const double Flow=V*(1.+.45*(1.-V))*Open;
        Shape[J]={
            (.57+.54*Spread+.11*Curl)*(1.-.12*Flow),
            Flow*(.63+.09*Reach), .22*Length*V/Radius,
            FMath::Lerp(FaceWidth,1.,FMath::SmoothStep(.06,.40,V))
        };
    }

    // Let the delayed wind narrow along the same bank as the leading edge.
    // An older bank here would fan the sheet open while the cut rotates.
    const double Span=Shape[RootRow].Span;
    const double Slope=Bank/Span;
    TArray<FVector> Vertices;
    Vertices.SetNumUninitialized(Columns*Rows);
    for (int32 I=0;I<Columns;++I)
    {
        const int32 K=CrestIndex(I);
        const FVector2D P=Sheet[K].UV2;
        const double S=Sheet[K].UV0.X;
        const double Rear=Bow*P.X*P.X;
        const double Drift=.075*FMath::Sin(Seed+S*14.-Age*3.)+.038*FMath::Cos(Seed+S*29.+Age*4.2);
        const double Swirl=.069*FMath::Cos(Seed+S*19.+Age*2.4);
        const double X=P.X*Span;
        const double Z=P.Y*Elevation+Slope*X;
        Vertices[K]=FVector(X,-Rear,Facing*Z);
        // The front glow has the same depth as the crest, never ahead of it.
        Vertices[K-1]=Vertices[K]+FVector(0.,0.,Facing*.05*FaceWidth);
        for (int32 J=RootRow+1;J<Rows;++J)
        {
            const FSection& H=Shape[J];
            const double Roll=H.Peel*H.Peel;
            const double TrailX=FMath::Lerp(X,P.X*H.Span+Drift*Roll,.49);
            const double TrailZ=P.Y*Elevation+Slope*TrailX-.14*H.Width*(H.Peel-Swirl*Roll);
            Vertices[I*Rows+J]=FVector(TrailX,-Rear-H.Depth,Facing*TrailZ);
        }
    }
    Mesh.UpdateMeshSection(Edge,Vertices,{},{},{},{});
}

UProceduralMeshComponent* CreateWave(AActor& Owner, const TArray<TObjectPtr<UMaterialInterface>>& Materials,
    int32 Cut, int32 Cue, const FVector& Origin, const FQuat& Aim, double Facing)
{
    check(Materials.Num()==LayerCount && Cut>=0 && Cut<UE_ARRAY_COUNT(Arc));
    auto* Mesh = NewObject<UProceduralMeshComponent>(&Owner,NAME_None,RF_Transient);
    Mesh->SetWorldTransform(FTransform(Aim,Origin));
    Mesh->SetCastShadow(false);
    Mesh->SetCanEverAffectNavigation(false);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetGenerateOverlapEvents(false);
    Mesh->SetReceivesDecals(false);
    Owner.AddInstanceComponent(Mesh);

    FRandomStream Random(9237+Cut*773+Cue*31);
    const double Seed = Random.FRandRange(0.f,6.28f);
    TArray<FVector> Vertices;
    TArray<int32> Indices;
    TArray<FVector2D> UV, Strand, Rest;
    Vertices.Reserve(Columns*Rows);
    Indices.Reserve((Columns-1)*(Rows-1)*6);
    UV.Reserve(Columns*Rows);
    Strand.Reserve(Columns*Rows);
    Rest.Reserve(Columns*Rows);
    for (int32 I=0; I<Columns; ++I)
    {
        const double U=double(I-Extension)/Steps;
        const double S=double(I)/(Columns-1);
        const FVector P=ContinueArc(Cut,U);
        for (int32 J=0; J<Rows; ++J)
        {
            const double T=double(J-RootRow)/(Rows-RootRow-1);
            const double V=J<RootRow ? -.42 : T*(.40+.60*T);
            const int32 K=Vertices.Add(P-FVector::UpVector*(Facing*.38*V));
            UV.Emplace(S,V);
            Strand.Emplace(Seed,Facing);
            Rest.Emplace(P.X,P.Z);
            if (I && J) Indices.Append({K-Rows-1,K-Rows,K-1,K-1,K-Rows,K});
        }
    }
    Mesh->CreateMeshSection(Edge,Vertices,Indices,{},UV,Strand,Rest,{},{},{},false);
    Mesh->CreateDynamicMaterialInstance(Edge,Materials[Edge]);
    Mesh->RegisterComponent();
    return Mesh;
}

void SetLight(UProceduralMeshComponent& Mesh, double Age, double Gain, double Remnant)
{
    static const FName Wave(TEXT("Wave"));
    if (auto* MID=Cast<UMaterialInstanceDynamic>(Mesh.GetMaterial(Edge)))
        MID->SetVectorParameterValue(Wave,FLinearColor(Age,Gain,Remnant,1.));
}

void RemoveWave(AActor& Owner, UProceduralMeshComponent* Mesh)
{
    if (!Mesh) return;
    Owner.RemoveInstanceComponent(Mesh);
    Mesh->DestroyComponent();
}
}
