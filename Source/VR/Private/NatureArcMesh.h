#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"

// Geometry shared by the T3_1 interactive actor and the concert-driven effect.
namespace NatureArc
{
struct FMesh
{
    FTransform Frame;
    TArray<FVector> Vertices;
    TArray<FVector2D> UV;
    TArray<FColor> Color;
    TArray<int32> Indices;
    explicit FMesh(const FTransform& Transform):Frame(Transform) {}
    void Point(FVector P,float U,float V,FLinearColor C)
    {
        Vertices.Add(Frame.InverseTransformPosition(P));
        UV.Emplace(U,V);
        Color.Add(C.ToFColor(false));
    }
    void Quad(int32 I, int32 Stride)
    {
        Indices.Append({I,I+1,I+Stride,I+Stride,I+1,I+Stride+1});
    }
    void Send(UProceduralMeshComponent* Mesh)
    {
        if(Indices.IsEmpty()) { Mesh->ClearAllMeshSections(); return; }
        FProcMeshSection* Previous=Mesh->GetProcMeshSection(0);
        if(Previous && Previous->ProcVertexBuffer.Num()==Vertices.Num() &&
            Previous->ProcIndexBuffer.Num()==Indices.Num() &&
            FMemory::Memcmp(Previous->ProcIndexBuffer.GetData(),Indices.GetData(),Indices.Num()*sizeof(int32))==0)
            Mesh->UpdateMeshSection(0,Vertices,{},UV,Color,{});
        else
            Mesh->CreateMeshSection(0,Vertices,Indices,{},UV,Color,{},false);
    }

    // Crossed, parallel-transport strips keep the core legible in both eyes.
    void Filament(const TArray<FVector>& Path, double FromWidth,double ToWidth,
                  float Power,FRandomStream& R,float Fade=.25f)
    {
        if(Path.Num()<2) return;
        FVector Side,Other;
        (Path.Last()-Path[0]).GetSafeNormal().FindBestAxisVectors(Side,Other);
        const float Phase=R.FRand();
        const int32 First=Vertices.Num();
        for(int32 I=0;I<Path.Num();++I)
        {
            const FVector D=(Path[FMath::Min(I+1,Path.Num()-1)]-Path[FMath::Max(I-1,0)]).GetSafeNormal();
            if(D.IsNearlyZero()) continue;
            FVector U=FVector::VectorPlaneProject(Side,D).GetSafeNormal();
            if(U.IsNearlyZero()) D.FindBestAxisVectors(U,Other);
            Side=U;
            const FVector V=FVector::CrossProduct(D,U);
            const double T=double(I)/(Path.Num()-1);
            const double W=FMath::Lerp(FromWidth,ToWidth,T)*R.FRandRange(.89f,1.085f);
            const float Energy=Power*R.FRandRange(.83f,1.0f)*(1.f-Fade*FMath::Square(float(T)));
            const FLinearColor C(Energy,Phase,float(T),1.f);
            const int32 J=Vertices.Num();
            // Pin the white core to the actual polyline. With one wide quad,
            // the diagonal can pull the peak out to a corner on sharp bends.
            Point(Path[I],.5,T,C);
            for(const FVector A:{U,V})
            {
                Point(Path[I]-A*W,0,T,C);
                Point(Path[I]+A*W,1,T,C);
            }
            if(J>First)
            {
                for(int32 K=1;K<=4;++K)
                    Indices.Append({J-5,J-5+K,J,J,J-5+K,J+K});
            }
        }
    }

    // Interpolated object-space radii shade a round volume without any billboard.
    void Glow(FVector Pos,double Radius,float Power,float Mode,const FVector& SurfaceNormal=FVector::ZeroVector,float Seed=1.f)
    {
        if (Power<.005f || Radius<.01) return;
        const int Sides=Mode>=6.f?10:16, Rings=Mode>=6.f?6:10;
        for(int Y=0;Y<=Rings;++Y)
        {
            const double Theta=UE_PI*(double(Y)/Rings-.5);
            for(int X=0;X<=Sides;++X)
            {
                double Phi=UE_TWO_PI*X/Sides;
                FVector N(FMath::Cos(Theta)*FMath::Cos(Phi),FMath::Cos(Theta)*FMath::Sin(Phi),FMath::Sin(Theta));
                const int32 I=Vertices.Num();
                // The alpha channel of secondary contacts stores signed
                // clearance along the supporting normal, even in mobile LDR.
                const float Air=SurfaceNormal.IsZero()?Seed:float(.5+.5*N.Dot(SurfaceNormal));
                Point(Pos+N*Radius,Power,Mode,FLinearColor(.5+.5*N.X,.5+.5*N.Y,.5+.5*N.Z,Air));
                if(X && Y) Quad(I-Sides-2,Sides+1);
            }
        }
    }
    void Glint(const FVector& Pos,const FVector& Step,double Width,float Brightness)
    {
        if(Brightness<.015f || Step.IsNearlyZero()) return;
        FVector U,V;
        Step.GetSafeNormal().FindBestAxisVectors(U,V);
        for(const FVector& A:{U,V})
        {
            int32 I=Vertices.Num();
            const FLinearColor C(FMath::Min(1.f,Brightness),0.f,0.f);
            Point(Pos-Step-A*Width,0,10,C); Point(Pos-Step+A*Width,1,10,C);
            Point(Pos+Step-A*Width,0,11,C); Point(Pos+Step+A*Width,1,11,C);
            Quad(I,2);
        }
    }
};

// Midpoint displacement with endpoint pinning and a smooth first bend.
inline TArray<FVector> Channel(FVector A,FVector B,FVector Curve,double Jitter,int Count,FRandomStream& Stream)
{
    TArray<FVector> Points;
    Points.SetNum(Count+1); Points[0]=A; Points[Count]=B;
    FVector D=(B-A).GetSafeNormal();
    for(int Step=Count;Step>1;Step/=2)
    {
        for(int I=0;I<Count;I+=Step)
        {
            int M=I+Step/2;
            FVector Offset=FVector::VectorPlaneProject(Stream.VRand(),D);
            Points[M]=(Points[I]+Points[I+Step])*.5+Offset*(Jitter*FMath::Pow(double(Step)/Count,.91));
        }
    }
    for(int I=1;I<Count;++I) Points[I]+=Curve*FMath::Sin(UE_PI*I/Count);
    return Points;
}

inline TArray<FVector> Leader(const FVector& Start,const FVector& Root,const FVector& N,
    const FVector& U,const FVector& V,double Bend,FRandomStream& R)
{
    const FVector Curve=(U*R.FRandRange(-1.f,1.f)+V*R.FRandRange(-1.f,1.f))*Bend;
    TArray<FVector> Path=Channel(Start,Root,Curve,Bend*.86,64,R);
    // Limit early excursions near the hand. Pin the late end above the receiving plane.
    for(int32 I=1;I<64;++I)
    {
        const double T=I/64.;
        Path[I]=FMath::Lerp(FMath::Lerp(Start,Root,T),Path[I],.12+.91*FMath::Sqrt(T));
        if(T>.65) Path[I]+=N*FMath::Max(0.,.3-FVector::DotProduct(Path[I]-Root,N));
    }
    return Path;
}
}
