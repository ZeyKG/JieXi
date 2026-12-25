#include "JXRiftSelect.h"
#if PLATFORM_ANDROID
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "Engine/Engine.h"
#include "IXRTrackingSystem.h"
#include "JXHandTracking.h"
#include "JXGloveTracking.h"
#include "HeadMountedDisplayTypes.h"
#include "Engine/World.h"
#if WITH_JX_PICO_ROOM_SCENE
#include "JXGravityCamera.h"
#include "Materials/MaterialInstanceDynamic.h"
#endif

void FJXRiftSelect::MobileTurn(APlayerController& PC,float Dt)
{
    const FVector Eye=PC.PlayerCameraManager->GetCameraLocation();
    const FRotator View=PC.PlayerCameraManager->GetCameraRotation();
    const int32 Target=Hit(Eye,View.Vector());
    if(Target!=Hover)GazeTime=0.f;
    Hover=Target;
    bool Tracked=false;
    int32 Best=INDEX_NONE, ActiveSide=INDEX_NONE;
    double Step=0., GateProgress=0.;
    int32 GateTarget=INDEX_NONE, GateSide=INDEX_NONE;
    for (int32 Side=0; Side<2; ++Side)
    {
        auto& Track=DialHands[Side];
        JXHandTracking::FSample Hand;
        if (!GEngine || !GEngine->XRSystem ||
            !JXHandTracking::Sample(&PC,Side?EControllerHand::Right:EControllerHand::Left,
                GEngine->XRSystem->GetTrackingToWorldTransform(),Hand))
        {
            Track={};
            continue;
        }
        Tracked=bSeenHands=true;
        const auto Joint=[&](EHandKeypoint Key){return Hand.JointLocations[int32(Key)];};
        const FVector Ray=Hand.PalmLocation-Eye;
        if ((Ray|View.Vector())<10.) { Track={}; continue; }
        int32 Dial=Hit(Eye,Ray);
        if (Dial==INDEX_NONE) Dial=Hit(Eye,Joint(EHandKeypoint::IndexTip)-Eye);
        // Keep a small circular stroke captured outside the rim, but let the
        // player move straight to another aperture without a release gesture.
        const auto ToDial=[&](int32 Id)
        {
            return Frame.TransformPosition(Id==MainDial?Layout.Core*Layout.Scale:Gates[Id].Center)-Eye;
        };
        const int32 Prev=Track.Dial;
        if (Prev!=INDEX_NONE && (Prev==MainDial || Near(Prev)) &&
            (Dial==INDEX_NONE || (Track.Stroke.Peak>0. && Track.Idle<.14f)) &&
            (Ray.GetSafeNormal()|ToDial(Prev).GetSafeNormal())>.944)
            Dial=Prev;
        if (Dial==INDEX_NONE || (Dial!=MainDial && !Near(Dial))) { Track={}; continue; }

        // Use the actual eye-to-dial plane, not head roll or a required hand shape.
        const FVector Normal=ToDial(Dial).GetSafeNormal();
        const FVector Right=(FVector::UpVector^Normal).GetSafeNormal();
        const FVector Down=Right^Normal;
        const FVector Across=Joint(EHandKeypoint::LittleProximal)-Joint(EHandKeypoint::IndexProximal);
        const FVector2D K=Across.ContainsNaN()?FVector2D::ZeroVector:FVector2D(Across|Right,Across|Down);
        if (Dial!=MainDial)
        {
            const double Fraction=Track.GateSample(Dial,{Ray|Right,Ray|Down},K,Ray|Normal,Dt);
            if (Fraction>GateProgress || (GateTarget==INDEX_NONE && Fraction==0.))
            {
                GateTarget=Dial;
                GateSide=Side;
                GateProgress=Fraction;
            }
            continue;
        }
        const double Degrees=Track.Sample(Dial,{Ray|Right,Ray|Down},K,Dt);
        if (Degrees>Step || (Step==0. && (Best==INDEX_NONE || Dial==Target)))
        {
            Best=Dial;
            ActiveSide=Side;
            Step=Degrees;
        }
    }
    if (Tracked || bSeenHands || !FJXGloveTracking::IsVirtualDevice())
    {
        for(int32 I=0;I<GateCount;++I)
            if (I!=GateTarget || GateProgress<=0.) Gates[I].Degrees=0.f;
    }
    if (GateTarget!=INDEX_NONE && (GateProgress>0. || Step<=0.))
    {
        DragTarget=GateTarget;
        Hover=GateTarget;
        if (GateProgress>=1.)
            UE_LOG(LogTemp,Display,TEXT("JX_RIFT confirmed clockwise hand=%d dial=%d angle=%.1f"),
                GateSide,GateTarget,DialHands[GateSide].Stroke.Peak);
        ApplyTurn(GateTarget,float(GateProgress)*ConfirmDegrees-Gates[GateTarget].Degrees);
        return;
    }
    DragTarget=Best;
    if (Step>0.)
    {
        if (DialHands[ActiveSide].Stroke.Peak*2.5<=Step+.01)
            UE_LOG(LogTemp,Display,TEXT("JX_RIFT clockwise hand=%d dial=%d"),ActiveSide,Best);
        ApplyTurn(Best,float(Step));
    }
    // Only the hands-free desktop simulator may use the gaze fallback.
    if(!FJXGloveTracking::IsVirtualDevice() || Tracked || bSeenHands || Hover!=MainDial){GazeTime=0.f;return;}
    GazeTime+=Dt;
    if(GazeTime>.85f)ApplyTurn(Hover,Dt*66.f);
}

struct FJXRiftSelect::FMobileSection
{
    TArray<FVector> Points;
    TArray<FVector2D> UV,Clock,State,Caption;
    TArray<FColor> Colors;
    TArray<int32> Indices;
    void Begin()
    {
        // Same six possible quads each tick. Reset the logical counts, not
        // the allocated buffers. Retain capacity while a gate is hidden.
        constexpr int32 Vertices=(FJXRiftSurface::GateCount+1)*4;
        Points.Reset(Vertices);
        UV.Reset(Vertices);
        Clock.Reset(Vertices);
        State.Reset(Vertices);
        Caption.Reset(Vertices);
        Colors.Reset(Vertices);
        Indices.Reset((FJXRiftSurface::GateCount+1)*6);
    }
    void Vertex(FVector P,FColor C,FVector2D T=FVector2D::ZeroVector)
    {
        Points.Add(P); Colors.Add(C); UV.Add(T);
    }
    void Quad(int32 A)
    {
        Indices.Append({A,A+1,A+2,A+2,A+1,A+3});
    }
    void Put(UProceduralMeshComponent& Mesh,int32 I)
    {
        const auto* Prev=Mesh.GetProcMeshSection(I);
        if(Points.IsEmpty()){if(Prev)Mesh.ClearMeshSection(I);return;}
        if(Prev && Prev->ProcVertexBuffer.Num()==Points.Num() && Prev->ProcIndexBuffer.Num()==Indices.Num())
            Mesh.UpdateMeshSection(I,Points,{},UV,Clock,State,Caption,Colors,{});
        else Mesh.CreateMeshSection(I,Points,Indices,{},UV,Clock,State,Caption,Colors,{},false);
    }
};

void FJXRiftSelect::StopLensCamera()
{
#if WITH_JX_PICO_ROOM_SCENE
    if (LensCamera.IsValid()) LensCamera->Stop();
    LensCamera.Reset();
#endif
}

void FJXRiftSelect::DrawMobile(float Visibility,APlayerController& PC)
{
    if(!Mobile.IsValid())return;
    auto& Mesh=*Mobile.Get();
    if(!Mesh.IsVisible()) Mesh.SetVisibility(true);
    if(!Mesh.GetComponentTransform().Equals(Frame,1.e-6)) Mesh.SetWorldTransform(Frame);
#if WITH_JX_PICO_ROOM_SCENE
    if (!LensCamera.IsValid())
    {
        LensCamera=Mesh.GetOwner()->FindComponentByClass<UJXGravityCamera>();
        if (!LensCamera.IsValid())
        {
            LensCamera=NewObject<UJXGravityCamera>(Mesh.GetOwner(),NAME_None,RF_Transient);
            LensCamera->RegisterComponent();
        }
    }
    auto* Mat=Cast<UMaterialInstanceDynamic>(Mesh.GetMaterial(0));
    if (!Mat) Mat=Mesh.CreateDynamicMaterialInstance(0);
    if (Mat) LensCamera->BindOcclusion(*Mat);
    const bool bProject=Mat && bSeenHands && LensCamera->Sample(*Mat);
#endif
    if(!MobileSection) MobileSection=MakeShared<FMobileSection>();
    auto& Discs=*MobileSection;
    Discs.Begin();
    const FJXRiftSurface* Surface=Weave.Surface.Get();
    if (!Surface) return;
    const float Seconds=float(Mesh.GetWorld()->GetTimeSeconds())+FJXRiftLens::ReferenceTime;
    // Draw the main lens before the smaller gate titles.
    for(int32 Order=0;Order<=MainDial;++Order)
    {
        const int32 I=Order==0?MainDial:Order-1;
        const bool Main=I==MainDial;
        const FJXRiftGate& G=Gates[Main?0:I];
        const auto& Visual=Surface->Gates[Main?0:I];
        const float Alpha=Visibility*(Main?Surface->Gesture.W:Visual.Dye.W);
        const double Radius=Main?VisualRadius():Visual.Pose.W;
        if (Alpha<.001f || Radius<.1) continue;
        const FVector N=Main?FVector::ForwardVector:G.Normal;
        const FVector C=Main?Layout.Core*Layout.Scale:G.Center;
        const FVector X=FVector::CrossProduct(FVector::UpVector,N)*Radius;
        const FVector Y=FVector::UpVector*Radius;
#if WITH_JX_PICO_ROOM_SCENE
        if (bProject)
        {
            LensCamera->Project(*Mat,I,Frame.TransformPosition(C),Frame.TransformVector(X),Frame.TransformVector(Y));
        }
#endif
        const FColor Dye=FLinearColor(Visual.Dye.X,Visual.Dye.Y,Visual.Dye.Z,Alpha).ToFColor(false);
        const FVector2D Clock(Main?Spin:Visual.Axis.Z,Seconds+(Main?0.f:Visual.Axis.W));
        const FVector2D State(Main?LensPower():Visual.Motion.X,Main?-1.f:Visual.Motion.Y);
        // M_JX_GravityXR_Aligned ends refraction at 1.56 + 1.45 * power.
        // Keep the complete guide, a guard band, and the unmodified UV scale.
        // Gate power never exceeds .65. No visible pixels are resampled.
        const double Extent=Main ? FMath::Max(2.85,1.64+1.45*State.X) : FMath::Min(2.59,2.42+.82*State.Y);
        Discs.Quad(Discs.Points.Num());
        for(int32 V=0;V<2;++V)for(int32 U=0;U<2;++U)
        {
            const FVector2D Q=FVector2D(2*U-1,1-2*V)*Extent;
            Discs.Vertex(C+X*Q.X+Y*Q.Y,Dye,Q);
            Discs.Clock.Add(Clock);
            Discs.State.Add(State);
            Discs.Caption.Emplace(Main?-1.:double(I),Main?Surface->Gesture.X:Visual.Motion.Z);
        }
    }
    Discs.Put(Mesh,0);
}
#endif
