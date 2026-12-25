#include "JXWristUI.h"
#include "JXWallConcert.h"
#include "ArmSurface.h"
#include "Panel.h"
#include "Components/WidgetComponent.h"
#include "GameFramework/PlayerController.h"

void AJXWristUI::RequestPress(EPress Kind,int32 Action,FVector Goal,int32 Page)
{
    if(bXR || !Game || Action<0 || Goal.ContainsNaN() || Press.Kind!=EPress::None)return;
    Press.Kind=Kind;
    Press.Action=Action;
    Press.State=int32(Game->State);
    Press.Page=Page;
    Press.Goal=Goal;
    Press.Contact=Kind==EPress::Dial?.64:.425;
}

void AJXWristUI::AdvancePress(float Dt)
{
    if(Press.Kind==EPress::None)return;
    Press.Time+=FMath::Clamp(double(Dt),0.,.065);
    if(!Game || bXR || (!Press.Sent && Press.State!=int32(Game->State)) ||
        Press.Time>Press.Contact+.39)Press={};
}

int32 AJXWristUI::Contact(EPress Kind,int32 Page)
{
    if(Press.Kind!=Kind || Press.Sent || !Game)return INDEX_NONE;
    if(Press.Page!=Page || Press.State!=int32(Game->State))
    {
        Press={};
        return INDEX_NONE;
    }
    // Leave a rendered frame at full extension before replacing the panel.
    if(!Press.Reached || Press.Time<Press.Contact+.09)return INDEX_NONE;
    Press.Sent=true;
    UE_LOG(LogTemp,Verbose,TEXT("JX_TOUCH route=%d action=%d"),int32(Kind),Press.Action);
    return Press.Action;
}

FVector AJXWristUI::ScreenPoint(APlayerController& PC,FVector2D Pixel) const
{
    FVector Origin,Ray;
    if(!PC.DeprojectScreenPositionToWorld(Pixel.X,Pixel.Y,Origin,Ray))return Eye->GetComponentLocation()+Eye->GetForwardVector()*46.;
    return Origin+Ray*42.;
}

void AJXWristUI::RequestPanel(int32 Action)
{
    if(Action<0 || Phase<1 || !bSettingsOpen || bDeckOpen)return;
    if(bXR){Select(Action);return;}
    const FIntRect Box=SWristPanel::Button(Action,*this);
    const FIntPoint Mid=(Box.Max+Box.Min)/2;
    RequestPress(EPress::Panel,Action,Menu->GetComponentTransform().TransformPosition(FVector(0.,960-Mid.X,540-Mid.Y)));
}

double AJXWristUI::ReachPose(int32 Side,const FVector& ViewOrigin,const FQuat& View,
    FVector& Wrist,FQuat& Rotation,double& Grip,double& Point)
{
    if(Press.Kind==EPress::None)return 0.;
    const bool DialPress=Press.Kind==EPress::Dial;
    const double T=Press.Time;
    const double Release=FMath::SmoothStep(Press.Contact+.135,Press.Contact+.39,T);
    if(!Side)
    {
        // The left arm supports the open menu throughout a right-hand press.
        if(Press.Kind==EPress::Panel)return 0.;
        if(!DialPress)
        {
            const FVector Target=View.UnrotateVector(Press.Goal-ViewOrigin);
            if(Target.Y>-9. || Target.Z>1. || Press.Kind==EPress::Chart)return 0.;
            // Clear the path before the right hand reaches across the body.
            Wrist=ViewOrigin+View.RotateVector(FVector(31.,-25.,-23.));
            Rotation=View*FRotationMatrix::MakeFromYZ(FVector(.92,.24,.29),FVector(-.28,-.41,1.)).ToQuat();
            Grip=.21;
            return FMath::SmoothStep(0.,.29,T)*(1.-Release);
        }
        // The solver evaluates left first. The other hand can therefore use
        // the current skinned forearm even while the watch is being raised.
        Wrist=ViewOrigin+View.RotateVector(FVector(36.,-6.5,-6.4));
        Rotation=View*FRotationMatrix::MakeFromYZ(FVector(.72,.64,.24),FVector(-.86,.14,.97)).ToQuat();
        Grip=.22;
        return FMath::SmoothStep(0.,.37,T)*(1.-Release);
    }
    const double U=FMath::Clamp((T-(DialPress?.135:0.))/(Press.Contact-(DialPress?.135:0.)),0.,1.);
    const double Reach=FMath::SmoothStep(0.,1.,U)*(1.-Release);
    FVector Local;
    if(DialPress)
    {
        const auto& Arm=Game->PlayerForearmFrames[0];
        const FVector Surface=Arm.TransformPosition(JXArmSurface::Point(DialDepth(),0.,DialAngle()));
        Local=View.UnrotateVector(Surface-ViewOrigin);
    }
    else
    {
        if (Press.Kind==EPress::Panel && !Press.Sent && bSettingsOpen)
        {
            const FIntRect Box=SWristPanel::Button(Press.Action,*this);
            const FIntPoint Mid=(Box.Max+Box.Min)/2;
            Press.Goal=Menu->GetComponentTransform().TransformPosition(FVector(0.,960-Mid.X,540-Mid.Y));
        }
        Local=View.UnrotateVector(Press.Goal-ViewOrigin);
        // A distant rules board stays on its original ray at arm's reach.
        Local=Local.GetClampedToMaxSize(61.);
    }
    const FVector Aim=DialPress?FVector(.49,-.87,-.08):
        FVector(.94,FMath::Clamp((Local.Y-18.)/52.,-.82,.36),FMath::Clamp((Local.Z+23.)/55.,.13,.74));
    const FQuat Q=FRotationMatrix::MakeFromYZ(Aim,DialPress?FVector(-.59,.02,1.):FVector(-.58,.32,1.)).ToQuat();
    // Distal pad on the open index of SK_JXArm, measured in bind centimetres.
    const FVector Tip=IndexPad();
    const FVector ReachArc=FVector(-2.1,2.3,3.4)*sin(UE_DOUBLE_PI*U);
    const FVector Retract(-4.2,2.6,1.8);
    Wrist=ViewOrigin+View.RotateVector(Local-Q.RotateVector(Tip*1.12)+ReachArc+Retract*(4.*Release*(1.-Release)));
    Rotation=View*Q;
    Grip=.12;
    Point=FMath::SmoothStep(.03,.72,U)*(1.-Release);
    Press.Pad=ViewOrigin+View.RotateVector(Local);
    return Reach;
}


