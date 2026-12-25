#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"

// Geometry local to one moving palm or one fixed release point. Each batch
// reuses its vertex storage, and only changes topology at phase boundaries.
namespace JXTide
{
constexpr double Tau=UE_TWO_PI;
inline const FVector X(1.,0.,0.), Y(0.,1.,0.), Z(0.,0.,1.);
inline double S(double V){return FMath::Sin(V);}
inline double C(double V){return FMath::Cos(V);}
inline double Sat(double V){return FMath::Clamp(V,0.,1.);}
inline double Fr(double V){return V-FMath::FloorToDouble(V);}
inline double Sq(double V){return V*V;}
inline double Bell(double V){return FMath::Exp(-V*V);}
inline double Ease(double A,double B,double V){return FMath::SmoothStep(A,B,V);}
inline double Fade(double A,double B,double V){return 1.-Ease(A,B,V);}
inline FVector Plane(const FVector& A,const FVector& B,double Angle){return A*C(Angle)+B*S(Angle);}
inline FVector Normal(FVector D){return D.GetSafeNormal(UE_SMALL_NUMBER,Z);}
inline FVector Across(const FVector& D){return Normal((FMath::Abs(D.Z)>.955?X:Z)^D);}

// UV1 = shader family / energy, UV2 = stable per-stream phase / life.
// Pass the optical normal explicitly so both sides of a thin film agree in stereo.
struct FSurface
{
    TArray<FVector> P;
    TArray<FVector2D> UV,Mode,Flow;
    TArray<FColor> Tint;
    TArray<int32> Tris;
    FQuat Frame=FQuat::Identity;
    bool bHoldLayout=false;
    void Begin(const FQuat& Q=FQuat::Identity)
    {
        P.Reset(); UV.Reset(); Mode.Reset(); Flow.Reset(); Tint.Reset(); Tris.Reset();
        Frame=Q;
        bHoldLayout=false;
    }
    void Vertex(FVector Pos,FVector N,double U,double V,double Id,double Gain,double Seed=0.,double Age=0.)
    {
        P.Add(Pos);
        UV.Emplace(U,V);
        Mode.Emplace(Id,Gain);
        Flow.Emplace(Seed,Age);
        const FVector D=Frame.RotateVector(N);
        Tint.Add(FLinearColor(.5+.5*D.X,.5+.5*D.Y,.5+.5*D.Z,1.).ToFColor(false));
    }
    void Quad(int32 Start,int32 Stride)
    {
        Tris.Append({Start,Start+1,Start+Stride,Start+Stride,Start+1,Start+Stride+1});
    }
    // Preserve a dormant patch's index pattern so a single fading droplet
    // cannot make UE recreate a whole section and its scene proxy. All its
    // vertices coincide inside the active bounds, so it covers no pixels.
    void Collapse(int Columns,int Rows)
    {
        const int Start=P.Num(),Stride=Columns+1,Count=Stride*(Rows+1);
        const FVector At=Start?P.Last():FVector::ZeroVector;
        P.AddUninitialized(Count);
        for(int I=Start;I<Start+Count;++I)P[I]=At;
        UV.AddZeroed(Count);Mode.AddZeroed(Count);Flow.AddZeroed(Count);Tint.AddZeroed(Count);
        for(int J=0;J<Rows;++J)
            for(int I=0;I<Columns;++I)
                Quad(Start+J*Stride+I,Stride);
    }
    void Send(UProceduralMeshComponent* Target)
    {
        if(Tris.IsEmpty())
        {
            if(Target->GetNumSections()) Target->ClearAllMeshSections();
            return;
        }
        const FProcMeshSection* Old=Target->GetProcMeshSection(0);
        if(Old && Old->ProcVertexBuffer.Num()==P.Num() && Old->ProcIndexBuffer.Num()==Tris.Num()
            && !FMemory::Memcmp(Old->ProcIndexBuffer.GetData(),Tris.GetData(),Tris.Num()*sizeof(int32)))
            Target->UpdateMeshSection(0,P,{},UV,Mode,Flow,{},Tint,{});
        else
            Target->CreateMeshSection(0,P,Tris,{},UV,Mode,Flow,{},Tint,{},false);
    }
    // Ellipsoids supply a real chord length for light scattering. No camera planes.
    void Cloud(FVector At,double Radius,double Id,double Gain,double Seed=0.,double Age=0.,int Steps=5,
        FVector Axis=Z,double Stretch=1.)
    {
        const int N=Steps*2;
        if(Gain<.0001 || Radius<=.0001)
        {
            if(bHoldLayout)Collapse(N,Steps);
            return;
        }
        const FVector U=Across(Axis),V=Axis^U;
        TArray<FVector,TInlineAllocator<33>> Ring;
        Ring.SetNumUninitialized(N+1);
#if WITH_JX_PICO_ROOM_SCENE
        // Cloud grids reuse the same longitudes each frame. Cache their unit
        // vectors once, retaining all vertex positions, seams and seeds.
        struct FCircleTable
        {
            FVector2D Direction[17][33];
            FCircleTable()
            {
                for (int Step=1;Step<=16;++Step)
                    for (int I=0;I<=Step*2;++I)
                    {
                        const double Angle=Tau*I/(Step*2);
                        Direction[Step][I]=FVector2D(C(Angle),S(Angle));
                    }
            }
        };
        static const FCircleTable Table;
        if(Steps>=1 && Steps<=16)
        {
            const auto* Basis=Table.Direction[Steps];
            for(int I=0;I<=N;++I)Ring[I]=U*Basis[I].X+V*Basis[I].Y;
        }
        else
#endif
        {
            for(int I=0;I<=N;++I)Ring[I]=Plane(U,V,Tau*I/N);
        }
        for(int J=0;J<=Steps;++J)
        {
            const double Phi=UE_PI*(double(J)/Steps-.5),Width=C(Phi);
            const FVector W=Axis*S(Phi);
            for(int I=0;I<=N;++I)
            {
                const FVector H=Ring[I]*Width;
                if(I && J) Quad(P.Num()-N-2,N+1);
                Vertex(At+Radius*(H+W*Stretch),H+W,double(I)/N,double(J)/Steps,Id,Gain,Seed,Age);
            }
        }
    }
    // Two orthogonal, tapered wings. Width and length are in physical units.
    void Drop(FVector At,FVector D,double Length,double Width,double Gain,double Seed,double Id=1.)
    {
        if(Gain<.0001 || Width<.00001 || Length<=.00001)
        {
            Collapse(1,1);
            Collapse(1,1);
            return;
        }
        D=Normal(D);
        const FVector U=Across(D),V=D^U;
        for(const FVector& Axis:{U,V})
        {
            Quad(P.Num(),2);
            for(int I=0;I<2;++I)
            {
                const FVector Tip=At+(I-.5)*Length*D;
                Vertex(Tip-Axis*Width,D,I,0.,Id,Gain,Seed);
                Vertex(Tip+Axis*Width,D,I,1.,Id,Gain,Seed);
            }
        }
    }
    // A twisting stream with a convex meniscus and continuously varying tangent.
    template<class F>
    void Stream(int Len,int Wide,double Id,double Gain,double Seed,double Age,F Sample)
    {
        if(Gain<.0001)
        {
            if(bHoldLayout)Collapse(Wide,Len);
            return;
        }
        FVector A,B,W,Q,Last;
        Sample(0.,A,W);
        Last=A;
        for(int I=0;I<=Len;++I)
        {
            const double U=double(I)/Len;
            Sample(FMath::Min(1.,double(I+1)/Len),B,Q);
            const FVector D=Normal((B-Last)^W),Side=Normal(W);
            const double Thick=W.Size()*.37;
            for(int J=0;J<=Wide;++J)
            {
                const double V=double(J)/Wide,AcrossWidth=2.*V-1.;
                const double Ripple=1.+.067*S(U*33.+Seed*31.+AcrossWidth*1.6);
                if(I && J)Quad(P.Num()-Wide-2,Wide+1);
                Vertex(A+W*(AcrossWidth*Ripple)+D*Thick*(1.-Sq(AcrossWidth)),
                    Normal(D+Side*AcrossWidth*.82),U,V,Id,Gain,Seed,Age);
            }
            Last=A;A=B;W=Q;
        }
    }
};
} // namespace JXTide
