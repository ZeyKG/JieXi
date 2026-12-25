#pragma once
#include "ProceduralMeshComponent.h"

namespace WristArt
{
using V = FVector;
using C = FLinearColor;
inline C Hex(uint32 Value) { return C::FromSRGBColor(FColor(Value>>16, Value>>8, Value)); }
inline V Rad(double A) { return V(cos(A),sin(A),0); }

// All dimensions are cm. Bake face lighting into the vertex colours for stereo.
struct Ink
{
    TArray<V> Vertices;
    TArray<int32> Indices;
    TArray<FColor> Colors;
    void Quad(V A,V B,V D,V E,C Bottom,C Top)
    {
        int32 I = Vertices.Num();
        Vertices.Append({A,B,D,E});
        Indices.Append({I,I+1,I+2,I,I+2,I+3});
        FColor L=Bottom.ToFColor(false), H=Top.ToFColor(false);
        Colors.Append({L,L,H,H});
    }
    void Face(V A,V B,V D,V E,C Color) { Quad(A,B,D,E,Color,Color); }
    void Draw(UProceduralMeshComponent* Mesh,int32 Section=0)
    {
        Mesh->CreateMeshSection(Section,Vertices,Indices,{},{},Colors,{},false);
    }
    void Band(V P,double R,double Width,C Color,int N=48,double Span=2*PI,double Start=0)
    {
        for(int I=0;I<N;++I)
        {
            V A=Rad(Start+Span*I/N),B=Rad(Start+Span*(I+1)/N);
            Face(P+A*R,P+B*R,P+B*(R-Width),P+A*(R-Width),Color);
        }
    }
    void Tube(V A,V B,double R,double S,C Color,double Flat=1,int N=12)
    {
        V Dir=(B-A).GetSafeNormal();
        V Y=(V::UpVector ^ Dir).GetSafeNormal();
        if(Y.IsNearlyZero()) Y=V::RightVector;
        V Z=Dir ^ Y;
        auto At=[&](int I){double T=2*PI*I/N; return Y*cos(T)+Z*(Flat*sin(T));};
        for(int I=0;I<N;++I)
        {
            V D=At(I),E=At(I+1);
            float Light=.63f+.32f*D.Z-.16f*D.Y;
            Face(A+D*R,A+E*R,B+E*S,B+D*S, Color*Light);
            Face(A,A+D*R,A+E*R,A,Color*.5f);
            Face(B,B+D*S,B+E*S,B,Color*.7f);
        }
    }
    void Gem(V P,double R,C Color)
    {
        for(int I=0;I<4;++I)
        {
            V A=P+Rad(I*PI/2)*R,B=P+Rad((I+1)*PI/2)*R;
            V H=P+V(0,0,.19);
            Face(A,B,H,H,Color*(I==0?.68f:I==1?.84f:I==2?1.f:.79f));
        }
    }
};

}
