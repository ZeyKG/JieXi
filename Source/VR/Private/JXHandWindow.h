#pragma once

#include "CoreMinimal.h"
#include "HeadMountedDisplayTypes.h"

// The room's alpha-holdout material reveals the system passthrough underneath
// virtual scenery. Use live joints only, never the recording skeleton or camera pixels.
namespace JXHandWindow
{
// Translucent world widgets (including the held imprint) occupy 200..202.
// The aperture must be composited after them, but before the wrist instruments.
constexpr int32 ScenePriority = -10;
constexpr int32 PanelPriority = 210;
constexpr int32 LightPriority = 6;
// Fit a closed palm and five tapered fingers inside the live joints. The
// same silhouette applies over a page and the room. Contact pads are input
// tolerances only and must never enlarge the hole in the rendered scene.
inline bool Build(const TArray<FVector>& Joints, double Units, TArray<FVector>& Vertices,
    TArray<int32>* Triangles, TConstArrayView<float> Radii = {})
{
    if(Joints.Num()!=EHandKeypointCount || !(Units>0.) || !FMath::IsFinite(Units))return false;
    const FVector Wrist=Joints[int32(EHandKeypoint::Wrist)];
    for(const auto& P:Joints)
        if(P.ContainsNaN() || FVector::DistSquared(P,Wrist)>FMath::Square(30.*Units))return false;
    constexpr int Thumb=int(EHandKeypoint::ThumbMetacarpal), Index=int(EHandKeypoint::IndexProximal);
    constexpr int Middle=int(EHandKeypoint::MiddleProximal), Ring=int(EHandKeypoint::RingProximal);
    constexpr int Little=int(EHandKeypoint::LittleProximal);
    const FVector Across=Joints[Little]-Joints[Index];
    const double Width=Across.Size()/Units;
    if(Width<2. || Width>13.)return false;
    const double Cm=FMath::Clamp(Width/5.6,.78,1.18)*Units;
    const FVector PalmAxis=(Joints[Middle]-Wrist).GetSafeNormal(UE_SMALL_NUMBER,FVector::ForwardVector);
    const FVector Back=(PalmAxis^Across).GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector);
    const FVector Side=(Back^PalmAxis).GetSafeNormal(UE_SMALL_NUMBER,FVector::RightVector);
    constexpr int Sides=8;
    constexpr double H=.70710678118;
    constexpr double Cos[Sides]={1.,H,0.,-H,-1.,-H,0.,H};
    constexpr double Sin[Sides]={0.,H,1.,H,0.,-H,-1.,-H};
    Vertices.Reset(28*Sides);
    if(Triangles)Triangles->Reset(1272);
    auto Section=[&](const FVector& Center,const FVector& X,const FVector& Y,bool First,bool Last)
    {
        const int Base=Vertices.Num();
        for(int I=0;I<Sides;++I)
        {
            Vertices.Add(Center-Wrist+X*Cos[I]+Y*Sin[I]);
            if(!Triangles)continue;
            const int A=Base+I,B=Base+(I+1)%Sides;
            if(!First)Triangles->Append({A-Sides,B-Sides,A,A,B-Sides,B});
            if(I>0 && I<Sides-1)
            {
                if(First)Triangles->Append({Base,B,A});
                if(Last)Triangles->Append({Base,A,B});
            }
        }
    };
    const FVector Row=(Joints[Index]+Joints[Middle]+Joints[Ring]+Joints[Little])*.25;
    Section(Wrist,Side*(2.18*Cm),Back*(1.18*Cm),true,false);
    Section(FMath::Lerp(Wrist,Row,.55),Side*(Width*.47*Units+.44*Cm),Back*(1.38*Cm),false,false);
    Section(Row,Side*(Width*.50*Units+.49*Cm),Back*(.96*Cm),false,true);
    for(int Base : {Thumb,Index,Middle,Ring,Little})
    {
        FVector Cross=Side;
        for(int K=0;K<=3;++K)
        {
            const int I=Base+K;
            const FVector Axis=(Joints[I+(K<3)]-Joints[I-(K>0)]).GetSafeNormal(UE_SMALL_NUMBER,PalmAxis);
            // Transport the frame along the finger to avoid twisting at a curled joint.
            FVector X=FVector::VectorPlaneProject(Cross,Axis).GetSafeNormal();
            if(X.IsNearlyZero())X=(Back^Axis).GetSafeNormal(UE_SMALL_NUMBER,Side);
            Cross=X;
            const FVector Y=(Axis^X).GetSafeNormal();
            const double Nominal=(Base==Thumb?.98:Base==Little?.72:.84)-.064*K;
            const double R=Radii.IsValidIndex(I) && FMath::IsFinite(Radii[I]) && Radii[I]>0.f ?
                FMath::Clamp(.86*Radii[I],Nominal*Cm*.76,Nominal*Cm):Nominal*Cm;
            const FVector P=Joints[I]-(K==0?Axis*(.63*R):FVector::ZeroVector);
            Section(P,X*R,Y*R,K==0,false);
            if(K==3)Section(P+Axis*(.32*R),X*(.54*R),Y*(.54*R),false,true);
        }
    }
    return true;
}
}
