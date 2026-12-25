#include "JXRiftSelect.h"
#include "JXOpenXR.h"
#include "JXRiftAim.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "JXFractureRoom.h"
#include "JXWallConcert.h"
#include "JXWallChartLayout.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "HeadMountedDisplayFunctionLibrary.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
    constexpr double DegreesPerPair = 60.;
    constexpr double MaxTravel = DegreesPerPair*FJXRiftLayout::PageCount;
    constexpr double HoldDegrees = 10.;
    constexpr double ExtentDegrees = 28.;
    constexpr float CloseDuration = .57f;
    constexpr float FormationSeconds = 1.32f;
    // The linear formation phase replaces a smoothstep. Keep its old grab
    // tolerance, e.g. a hand stopping at 59 degrees can still grab City.
    constexpr float GrabPhase = .92f;
}

void FJXRiftSelect::Home(APlayerController& PC)
{
    if (!UHeadMountedDisplayFunctionLibrary::IsHeadMountedDisplayEnabled())
    {
        APawn* Pawn = PC.GetPawn();
        if (Pawn) Pawn->SetActorLocation(Frame.GetLocation());
        FRotator Look = Frame.Rotator();
        // On a wide desktop viewport a low eye can lose the instruction
        // above the main dial. Frame the prompt and the lowest gate once
        // at Home. Never steer the player's head or the gameplay camera.
        int32 Width=0, Height=0;
        PC.GetViewportSize(Width,Height);
        if (bActive && Pawn && Width>0 && Height>0)
        {
            if (const UCameraComponent* Camera=Pawn->FindComponentByClass<UCameraComponent>())
            {
                const double Half = FMath::Atan(FMath::Tan(FMath::DegreesToRadians(.5*Camera->FieldOfView))*Height/Width);
                const double Top = (Layout.Core.Z+2.9*Layout.Radius)*Layout.Scale;
                const double MinPitch = FMath::Atan2(Top-GateEyeCm,Layout.Core.X*Layout.Scale)-Half;
                double Pitch = 0.;
                for (const FJXRiftGate& Gate : Gates)
                    Pitch = FMath::Min(Pitch,Half+FMath::Atan2(Gate.Center.Z-GateEyeCm-1.16*Gate.Radius,Gate.Center.X));
                Look.Pitch += FMath::RadiansToDegrees(FMath::Max(MinPitch,Pitch));
            }
        }
        PC.SetControlRotation(Look);
    }
    bDragging = bMouseValid = false;
    Motion={};
    bLeftHeld = PC.IsInputKeyDown(EKeys::LeftMouseButton);
}

void FJXRiftSelect::CaptureFront(const FVector& Eye)
{
    // Elevation affects the artwork only. The quad is perpendicular to
    // Frame.X, independent of the pitch used to position its centre.
    RevealPose=FTransform(FRotator(0.,Frame.Rotator().Yaw,0.),Eye);
    UE_LOG(LogTemp,Display,TEXT("JX_RIFT initial front yaw=%.2f eye=%s"),
        RevealPose->Rotator().Yaw,*Eye.ToString());
}

void FJXRiftSelect::Enter(AJXWallConcert& Concert, APlayerController& PC)
{
    if(SessionView.IsSet() && SessionRevision!=JXOpenXR::GetRoomOriginRevision())
    {
        SessionView.Reset();
        RevealPose.Reset();
        bResume=false;
    }
    Layout.Page = 0;
    ActiveRoom = Concert.Room;
    AudioOwner = &Concert;
    BuildVisuals(*Concert.Room);
    bTrackedLayout = UHeadMountedDisplayFunctionLibrary::IsHeadMountedDisplayEnabled();
#if WITH_EDITOR
    bTrackedLayout |= FParse::Param(FCommandLine::Get(),TEXT("JXRiftHMDPreview"));
#endif
    bAwaitTrackedEye = bTrackedLayout;
    GateEyeCm = FMath::Clamp(double(Concert.DesktopEyeHeight),105.,205.);
    if (!bAwaitTrackedEye)
    {
        if (AJXWallPawn* Pawn=Cast<AJXWallPawn>(PC.GetPawn())) Pawn->SetEyeHeight(float(GateEyeCm));
    }
    Reach = Concert.RiftReachCm * Layout.Scale;
    bActive = true;
    Hover = Pending = INDEX_NONE;
    bInspect = false;
    DragTarget = KeyTarget = INDEX_NONE;
    if (bResume)
    {
        bResume = false;
        bAwaitTrackedEye = false;
        for (auto& Gate:Gates) Gate.Degrees=0.f;
        if (!UHeadMountedDisplayFunctionLibrary::IsHeadMountedDisplayEnabled() && PC.GetPawn())
        {
            PC.GetPawn()->SetActorLocation(ReturnFeet);
            PC.SetControlRotation(ReturnLook);
        }
        bLeftHeld=PC.IsInputKeyDown(EKeys::LeftMouseButton);
    }
    else
    {
        Travel = RevealedTravel = 0.;
        RevealPose.Reset();
        if(!bAwaitTrackedEye)
            CaptureFront(Frame.TransformPosition(FVector(0.,0.,GateEyeCm)));
        Scatter();
        Home(PC);
    }
    UE_LOG(LogTemp,Display,TEXT("JX_RIFT restored travel=%.2f revealed=%.2f"),Travel,RevealedTravel);
#if WITH_EDITOR
    for (int32 I=0; I<GateCount; ++I)
        UE_LOG(LogTemp,Display,TEXT("JX_RIFT gate=%d local=%s radius=%.2f"),I,*Gates[I].Center.ToString(),Gates[I].Radius);
#endif
    Motion={};
    Spin = Open = Age = ExitAge = 0.f;
}

#if WITH_EDITOR
void FJXRiftSelect::PreviewInEditor(UJXFractureRoom& Room)
{
    // Use the same surface, glyphs, room and refraction as the live selector.
    // No player, input, save game, timer or gameplay state is needed here.
    BuildVisuals(Room);
    Weave.Update(Layout,0.f,0.f);
    if (Weave.Surface) Weave.Surface->Gesture = FVector4f(1,0,0,1);
    Lens.Update(Room.GetWorld(),Frame.TransformPosition(Layout.Core*Layout.Scale),
        VisualRadius(),0.f,0.f,1.f,Frame,Layout.Bounds,false,Weave.Surface);
    UE_LOG(LogTemp,Display,TEXT("JX_RIFT editor preview map=%s Accretion radius=%.1f idle=1"),
        *Room.GetWorld()->GetMapName(),VisualRadius());
}
#endif

void FJXRiftSelect::BuildVisuals(UJXFractureRoom& Room)
{
    if(!bResume)
    {
        Frame=Room.GetComponentTransform();
        Layout=FJXRiftLayout{};
    }
    const int32 PreviousSeed=Weave.Seed;
    Weave.Create(Room);
#if PLATFORM_ANDROID
    auto* Faces=NewObject<UProceduralMeshComponent>(Room.GetOwner(),NAME_None,RF_Transient);
    Faces->SetupAttachment(&Room);
    Faces->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Faces->SetCanEverAffectNavigation(false);
    Faces->SetCastShadow(false);
    Faces->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/BetweenWorlds/Materials/M_JX_GravityXR_Aligned.M_JX_GravityXR_Aligned")));
    Faces->SetTranslucentSortPriority(-20);
    Faces->RegisterComponent();
    Mobile=Faces;
    for (auto& Hand : DialHands) Hand={};
    bSeenHands=false;
    GazeTime=0.f;
#endif
    if(bResume && Weave.Mesh.IsValid())Weave.Mesh->SetWorldTransform(Frame);
    if (bResume) Weave.Seed=PreviousSeed;
    Layout.Arrange(Room, Weave.Seed);
    auto* Plaster = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/BetweenWorlds/Materials/M_JX_RiftWhiteRoom.M_JX_RiftWhiteRoom"));
    Weave.Receiver = Plaster ? UMaterialInstanceDynamic::Create(Plaster,Weave.Mesh.Get()) : nullptr;
    if (Weave.Receiver.IsValid())
    {
        Weave.Receiver->SetFlags(RF_Transient | RF_DuplicateTransient | RF_TextExportTransient);
        // This unlit plaster ignores RoomLight. Keep its daylight pattern,
        // with enough headroom for white labels, only while it is projected.
        Weave.Receiver->SetScalarParameterValue(TEXT("RoomGain"), .18f);
    }
    WhiteRoom = Weave.Receiver.Get();
    if (WhiteRoom.IsValid())
    {
        Room.SetBarrierProjection(WhiteRoom.Get(),true);
    }
}

void FJXRiftSelect::Leave(UJXFractureRoom& Room, APlayerController* PC)
{
    if (!PC) ForgetSelection();
    if (!bActive) return;
    bResume = PC && PC->GetPawn();
    if (bResume)
    {
        ReturnFeet=PC->GetPawn()->GetActorLocation();
        ReturnLook=PC->GetControlRotation();
    }
    bActive = false;
    if (AudioOwner.IsValid()) AudioOwner->StopRiftTurn();
    AudioOwner.Reset();
    ActiveRoom.Reset();
    Lens.Reset();
    Weave.Surface.Reset();
    if (WhiteRoom.IsValid())
    {
        Room.SetBarrierProjection(WhiteRoom.Get(),false);
    }
#if PLATFORM_ANDROID
    StopLensCamera();
    if(Mobile.IsValid())Mobile->DestroyComponent();
#endif
    if (Weave.Mesh.IsValid()) Weave.Mesh->DestroyComponent();
    if (PC) Home(*PC);
    Pending = INDEX_NONE;
}

void FJXRiftSelect::SuspendForWrist(bool KeepLens)
{
    Motion={};
    // No lens distortion on the wrist controls. The next Tick restores the
    // exact same aperture and gate positions without re-entering the room.
    if(!KeepLens)Lens.Reset();
#if PLATFORM_ANDROID
    StopLensCamera();
    if(Mobile.IsValid())Mobile->SetVisibility(false);
#endif
    bDragging=bMouseValid=false;
    KeyTarget=Hover=INDEX_NONE;
}

void FJXRiftSelect::Turn(float Degrees)
{
    if (!bActive || Closing() || bInspect || !FMath::IsFinite(Degrees)) return;
    const double Next = FMath::Clamp(Travel+double(Degrees),0.,MaxTravel);
    if (Travel == Next) return;
    Travel = Next;
    if (AudioOwner.IsValid()) AudioOwner->OnRiftTurn();
}

// Nothing advances with time. Each input angle has one pose, independent
// of the direction of approach, the frame rate and how long the hand rests.
void FJXRiftSelect::UpdateDial(UJXFractureRoom& Room)
{
    // A finite dial. No modulo, accumulated overrun or release correction.
    // Swap ownership in the short gap while both sheets are retracted.
    const int32 Pair = Travel <= 1.5*DegreesPerPair ? 0 : 1;
    const double SignedDistance = Travel-(Pair+1)*DegreesPerPair;
    Open = float(1.-FMath::SmoothStep(HoldDegrees,ExtentDegrees,FMath::Abs(SignedDistance)));
    // The unlit axis starts vertical. Both visible jets stay on their
    // respective reading sides while following the hand one-to-one.
    Spin = float(FMath::DegreesToRadians(90.-Travel));
    Layout.Page = Pair;
    const float DialAngle=float(FMath::DegreesToRadians(-SignedDistance));
    if (Layout.RelativeSpin!=DialAngle || Layout.Bounds!=FVector(Room.HalfSizeCm,Room.HeightCm))
        Layout.Arrange(Room,Weave.Seed,DialAngle);
}

float FJXRiftSelect::LensPower() const
{
    return float(FMath::SmoothStep(0., MaxTravel, Travel));
}

double FJXRiftSelect::VisualRadius() const
{
    return Layout.Radius*Layout.Scale*JXRiftAim::CoreScale(LensPower());
}

void FJXRiftSelect::Scatter()
{
    static_assert(GateCount == 5);
    FRandomStream Random(Weave.Seed ^ 0x64B7ED);
    // Shuffle the three songs and all five sizes once per visit. Keep
    // history (4) to the left and the glove collection (3) to the right.
    int32 Slots[] = {0,1,2,3,4};
    int32 Sizes[] = {2,3,4,0,1};
    for (int32 I=2; I>0; --I)
    {
        Swap(Slots[I],Slots[Random.RandRange(0,I)]);
        Swap(Sizes[I],Sizes[Random.RandRange(0,I)]);
    }
    if (Random.FRand()<.5f) Swap(Sizes[3],Sizes[4]);

    const double Range = bTrackedLayout ? FMath::Min(1.,Layout.Core.X/150.) : 1.;
    const double Top = FMath::Min3(GateEyeCm-6.5,146.,Layout.Bounds.Z-34.);
    const double Span = FMath::Clamp(GateEyeCm*.22,21.,34.);
    const double DialPitch = FMath::Atan2(Layout.Core.Z*Layout.Scale-GateEyeCm,Layout.Core.X*Layout.Scale);
    for (int32 I=0; I<GateCount; ++I)
    {
        FJXRiftGate& Gate = Gates[I];
        Gate = FJXRiftGate{};
        const int32 Slot = Slots[I];
        const bool Outer = Slot>=3;
        const double Side = Slot==0 || Slot==4 ? -1. : 1.;
        // Rotate the tracked gates along an arc at their previous distances.
        // Pushing them sideways at fixed X would shrink the two outer titles.
        const double Depth = (bTrackedLayout ? Random.FRandRange(122.f,131.f)*Range :
            Random.FRandRange(Outer ? 164.f : 156.f,177.f))*Layout.Scale;
        const double Yaw = FMath::DegreesToRadians(double(Outer
            ? (bTrackedLayout ? Random.FRandRange(61.f,63.f) : Random.FRandRange(43.5f,44.f))
            : (bTrackedLayout ? Random.FRandRange(34.f,35.f) : Random.FRandRange(26.5f,27.5f))));
        const double Rise = Random.FRand();
        Gate.Radius = float(Layout.Scale)*(8.82f+Sizes[I]*.64f+Random.FRandRange(-.06f,.06f));
        if (bTrackedLayout)
        {
            Gate.Radius*=float(1.24*Range);
            const double Floor = Gate.Radius*1.16+2.;
            const double Ceiling = Layout.Bounds.Z-Floor;
            if (Slot==2)
            {
                // Keep a constant angle to the main dial across eye heights.
                // If the floor clips the lower slot, use the clear arc above it.
                const double X = 125.*Range*Layout.Scale;
                const auto Place=[&](double Pitch)
                {
                    const double Limit=FMath::DegreesToRadians(36.);
                    const double Z=GateEyeCm+X*FMath::Tan(FMath::Clamp(Pitch,-Limit,Limit));
                    return FMath::Clamp(Z,Floor,Ceiling);
                };
                const double Gap=FMath::DegreesToRadians(33.);
                const double Below=Place(DialPitch-Gap);
                const double Clear=DialPitch-FMath::Atan2(Below-GateEyeCm,X);
                Gate.Center=FVector(X,0.,Clear>=FMath::DegreesToRadians(28.) ? Below : Place(DialPitch+Gap));
            }
            else
            {
                const double Distance=Depth/FMath::Cos(FMath::DegreesToRadians(Outer ? 45. : 26.));
                const double Pitch=FMath::DegreesToRadians(Outer ? -14.+3.*Rise : 8.+2.*Rise);
                const double Z=FMath::Clamp(GateEyeCm+Distance*FMath::Tan(Pitch),Floor,Ceiling);
                Gate.Center=FVector(Distance*FMath::Cos(Yaw),Side*Distance*FMath::Sin(Yaw),Z);
            }
        }
        else
        {
            // Keep every desktop target inside the 96-degree horizontal view.
            Gate.Radius*=1.09f;
            const double Drop=Outer ? Span*(1.50+.18*Rise) : 1.+4.*Rise;
            Gate.Center=FVector(Depth,Depth*Side*FMath::Tan(Yaw),Top-Drop);
            if (Slot==2)
            {
                const double X=166.*Layout.Scale;
                const double DialZ=GateEyeCm+X*FMath::Tan(DialPitch);
                Gate.Center=FVector(X,0.,FMath::Max(48.,FMath::Min(Top-Span,DialZ-72.*Layout.Scale)));
            }
        }
        Gate.Normal = Gate.Center.GetSafeNormal2D();
        Gate.Angle = Random.FRandRange(-.84f,.84f);
        Gate.Phase = Random.FRandRange(0.f,12.f);
    }
}

int32 FJXRiftSelect::ApproachingSong() const
{
    if (!bActive || bInspect) return INDEX_NONE;
    if (Pending!=INDEX_NONE) return Pending<2 ? Pending : INDEX_NONE;
    if (Travel<24. || LocalEye.Size2D()<12.*Layout.Scale) return INDEX_NONE;
    for (int32 I=0; I<GateCount; ++I)
        if (Gates[I].Degrees>0.f && Near(I)) return I<2 ? I : INDEX_NONE;
    int32 Closest=INDEX_NONE;
    double Limit=154.*Layout.Scale;
    for (int32 I=0; I<GateCount; ++I)
    {
        if (Gates[I].Growth<GrabPhase) continue;
        if (I==Hover && Near(I)) return I<2 ? I : INDEX_NONE;
        const double Distance=FVector::Dist2D(LocalEye,Gates[I].Center);
        if (Distance<Limit) { Closest=I; Limit=Distance; }
    }
    return Closest<2 ? Closest : INDEX_NONE;
}

bool FJXRiftSelect::Near(int32 I) const
{
    if (I<0 || I>=GateCount || Gates[I].Growth < GrabPhase) return false;
    const FJXRiftGate& Gate = Gates[I];
#if PLATFORM_ANDROID
    // Allow turning a distant aperture from the safe standing position.
    return
#else
    return FVector::Dist2D(LocalEye, Gate.Center) <= Reach &&
#endif
        FVector::DotProduct(Gate.Center-LocalEye,Gate.Normal) > Gate.Radius*.55;
}

int32 FJXRiftSelect::Hit(const FVector& Origin, const FVector& Direction) const
{
    if (!bActive || Closing() || bInspect || Origin.ContainsNaN() || Direction.ContainsNaN()) return INDEX_NONE;
    const FVector O = Frame.InverseTransformPosition(Origin);
    const FVector D = Frame.InverseTransformVectorNoScale(Direction).GetSafeNormal();
    double Best = UE_BIG_NUMBER;
    int32 Found = INDEX_NONE;
    for (int32 I=0; I<=MainDial; ++I)
    {
        const bool Main = I == MainDial;
        if (!Main && Gates[I].Growth < GrabPhase) continue;
        const FVector N = Main ? FVector::ForwardVector : Gates[I].Normal;
        const FVector Center = Main ? Layout.Core*Layout.Scale : Gates[I].Center;
        const double Denom = FVector::DotProduct(D,N);
        if (Denom <= .001) continue;
        const double T = FVector::DotProduct(Center-O,N)/Denom;
        if (T <= 0.) continue;
        const double Radius = Main ? Layout.Radius*Layout.Scale : Gates[I].Radius;
        const double Miss = (O+D*T-Center).Size()/Radius;
        // Shrinking a visible throat must not shrink the grab area with it.
        if (Miss < (Main ? 1.95 : 1.94) && Miss < Best)
        {
            Best = Miss;
            Found = I;
        }
    }
    return Found;
}

bool FJXRiftSelect::Click(const FVector& Origin, const FVector& Direction)
{
    // A click is only a focus query. The old click-to-play path is retired.
    Hover = Hit(Origin,Direction);
    return Hover == MainDial || Near(Hover);
}

bool FJXRiftSelect::TurnAt(const FVector& Origin, const FVector& Direction, float Degrees)
{
    return ApplyTurn(Hit(Origin,Direction),Degrees);
}

bool FJXRiftSelect::ApplyTurn(int32 Target, float Degrees)
{
    if (!bActive || Closing() || bInspect || !FMath::IsFinite(Degrees) || Degrees == 0.f) return false;
    if (Target == MainDial) { Turn(Degrees); return true; }
    if (!Near(Target)) return false;
    for (int32 I=0; I<GateCount; ++I)
        if (I!=Target) Gates[I].Degrees=0.f;
    FJXRiftGate& Gate = Gates[Target];
    const float Next = FMath::Clamp(Gate.Degrees + Degrees,0.f,ConfirmDegrees);
    if (Next == Gate.Degrees) return true;
    Gate.Degrees = Next;
    if (Gate.Degrees >= ConfirmDegrees)
    {
        Pending = Target;
        ExitAge = 0.f;
        bDragging = false;
        if (AudioOwner.IsValid()) AudioOwner->OnRiftConfirm(Target);
        UE_LOG(LogTemp,Display,TEXT("JX_RIFT selected gate=%d distance=%.1f degrees=%.1f"),
            Pending,FVector::Dist2D(LocalEye,Gate.Center),Gate.Degrees);
    }
    else if (AudioOwner.IsValid()) AudioOwner->OnRiftTurn();
    return true;
}

// Buffer the mouse arc during the reach. The same integrated angle drives
// the lens, the palm and the gate threshold, even on a very fast drag.
void FJXRiftSelect::QueueTurn(int32 Target,float Degrees)
{
    if(Target!=MainDial && !Near(Target))return;
    if(Motion.Dial!=Target)
    {
        if(Motion.Reach>.01f)return;
        Motion={};
        Motion.Dial=Target;
    }
    Motion.Releasing=false;
    Motion.Wait=.23f;
    const float Value=Target==MainDial?float(Travel):Gates[Target].Degrees;
    const float Limit=Target==MainDial?float(MaxTravel):ConfirmDegrees;
    Motion.PendingDegrees=FMath::Clamp(Motion.PendingDegrees+Degrees,-Value,Limit-Value);
}

void FJXRiftSelect::StepTurn(float Dt,bool Held)
{
    auto& M=Motion;
    if(M.Dial==INDEX_NONE)return;
    if(Closing() || bInspect || (M.Dial!=MainDial && !Near(M.Dial)))
    {
        M.PendingDegrees=0;
        M.Releasing=true;
    }
    if(M.Releasing)
    {
        M.Reach=FMath::Max(0.f,M.Reach-Dt*2.3f);
        if(M.Reach<=0)M={};
        return;
    }
    M.Reach=FMath::Min(1.f,M.Reach+Dt*1.65f);
    if(M.Reach<1.f)return;
    if(FMath::Abs(M.PendingDegrees)>.0001f)
    {
        M.Speed=FMath::Min(56.f,M.Speed+Dt*185.f);
        float Step=FMath::Clamp(M.PendingDegrees,-Dt*M.Speed,Dt*M.Speed);
        // A buffered drag can end a few float ULPs short after many
        // subtractions. Finish the final sub-millidegree at the stop.
        const float End=M.Dial==MainDial?float(MaxTravel):ConfirmDegrees;
        const double Before=M.Dial==MainDial?Travel:Gates[M.Dial].Degrees;
        if(Step>0.f && Before+Step>End-.001)Step=End;
        if(Step<0.f && Before+Step<.001)Step=-End;
        ApplyTurn(M.Dial,Step);
        M.Arc+=float((M.Dial==MainDial?Travel:Gates[M.Dial].Degrees)-Before);
        if(FMath::Abs(Step)>=FMath::Abs(M.PendingDegrees))M.PendingDegrees=0.f;
        else M.PendingDegrees-=Step;
        M.Wait=.22f;
        if(Closing())M.Releasing=true;
    }
    else
    {
        M.Speed=0;
        if(!Held || (M.Dial==MainDial && (Travel>=MaxTravel || Travel<=0.)))
        {
            M.Wait-=Dt;
            if(M.Wait<=0)M.Releasing=true;
        }
    }
}

double FJXRiftSelect::TurnHand(const FVector& Eye,const FQuat& View,FVector& Wrist,FQuat& Rotation,double& Grip) const
{
    const auto& M=Motion;
    if(!bActive || M.Dial==INDEX_NONE || M.Reach<=0)return 0.;
    const bool Main=M.Dial==MainDial;
    const FVector Center=Frame.TransformPosition(Main?Layout.Core*Layout.Scale:Gates[M.Dial].Center);
    const FVector Local=View.UnrotateVector(Center-Eye);
    const double T=M.Reach;
    const double Weight=FMath::SmoothStep(0.,.81,T);
    const double Hold=FMath::SmoothStep(M.Releasing?.58:.59,.995,T);
    const double Angle=-FMath::DegreesToRadians(double(M.Arc));
    // Project the chosen rim into reachable space instead of extending the
    // skeleton to the wall. Orbit around the screen normal, not world up.
    const double Depth=48.-3.*Hold;
    const double Y=FMath::Clamp(Local.Y/FMath::Max(1.,Local.X),-.62,.62)*Depth;
    const double Z=FMath::Clamp(Local.Z/FMath::Max(1.,Local.X),-.29,.34)*Depth;
    const double Radius=FMath::Clamp((Main?Layout.Radius*Layout.Scale:Gates[M.Dial].Radius)*Depth/FMath::Max(1.,Local.X),4.,9.);
    const double A=Angle-FMath::DegreesToRadians(Main?56.:37.);
    const FVector Palm(Depth,Y+Radius*cos(A),Z+Radius*sin(A));
    const double Roll=FMath::Clamp(Angle*.74,-1.12,1.55)-.40;
    const FVector Direction=FVector(.86,Y*.011-.19,.59).GetSafeNormal();
    const FQuat Turn=FQuat(Direction,Roll)*FRotationMatrix::MakeFromYZ(Direction,FVector(-.72,.10,1.)).ToQuat();
    Wrist=Eye+View.RotateVector(Palm-Turn.RotateVector(FVector(0,7.7,-.9))-FVector(0.,-2.,2.)*(1.-Weight));
    Rotation=View*Turn;
    Grip=.015+.62*Hold;
    return Weight;
}

TOptional<FBox2D> FJXRiftSelect::ShortcutButton(FVector2D View) const
{
    if (!Active() || Closing() || View.X<=0. || View.Y<=0. ||
        UHeadMountedDisplayFunctionLibrary::IsHeadMountedDisplayEnabled()) return {};
    const double S = FJXWallChartLayout(View).Scale;
    return FBox2D(View-FVector2D(158.,62.)*S, View-FVector2D(18.,16.)*S);
}

bool FJXRiftSelect::WantsShortcut(APlayerController& PC, bool bHistory) const
{
    if (bHistory) return Active() && !Closing() && PC.WasInputKeyJustPressed(EKeys::H) &&
        !UHeadMountedDisplayFunctionLibrary::IsHeadMountedDisplayEnabled();
    const bool Key = PC.WasInputKeyJustPressed(EKeys::J);
    if (!Key && !(PC.bShowMouseCursor && PC.WasInputKeyJustPressed(EKeys::LeftMouseButton))) return false;
    int32 W=0,H=0;
    PC.GetViewportSize(W,H);
    const auto Button = ShortcutButton(FVector2D(W,H));
    float X=0.f,Y=0.f;
    return Button.IsSet() && (Key || (PC.GetMousePosition(X,Y) && Button->IsInsideOrOn(FVector2D(X,Y))));
}

void FJXRiftSelect::Pointer(APlayerController& PC, float Dt)
{
    if (PC.WasInputKeyJustPressed(EKeys::Home)) Home(PC);
    float X=0.f,Y=0.f;
    const bool HasMouse = PC.GetMousePosition(X,Y);
    // Some input sources send Pressed every frame of a hold. Latch the
    // target only on the first edge so repeats never reset the drag arc.
    const bool Held = PC.IsInputKeyDown(EKeys::LeftMouseButton);
    const bool Down = Held && !bLeftHeld && PC.WasInputKeyJustPressed(EKeys::LeftMouseButton);
    bLeftHeld = Held;
    if (!HasMouse || !Held) bDragging = false;
    FVector Origin, Direction;
    Hover = INDEX_NONE;
    if (bDragging) Hover = DragTarget;
    else if (HasMouse && PC.DeprojectScreenPositionToWorld(X,Y,Origin,Direction)) Hover = Hit(Origin,Direction);
    if (Down && (Hover == MainDial || Near(Hover)))
    {
        bDragging = true;
        DragTarget = Hover;
    }

    int32 Target = Hover;
    if (Target == INDEX_NONE)
    {
        const int32 Center = Hit(PC.PlayerCameraManager->GetCameraLocation(),
            PC.PlayerCameraManager->GetCameraRotation().Vector());
        Target = Near(Center) ? Center : MainDial;
    }
    const float Wheel = float(PC.WasInputKeyJustPressed(EKeys::MouseScrollUp)) -
                        float(PC.WasInputKeyJustPressed(EKeys::MouseScrollDown));
    const float Keys = float(PC.IsInputKeyDown(EKeys::E))-float(PC.IsInputKeyDown(EKeys::Q));
    if(Keys==0.f || bDragging)KeyTarget=INDEX_NONE;
    if(bDragging) QueueTurn(DragTarget,0.f);
    else if(Keys!=0.f)
    {
        if(KeyTarget==INDEX_NONE)KeyTarget=Target;
        QueueTurn(KeyTarget,Keys*Dt*42.f);
    }
    else if(Wheel!=0.f)QueueTurn(Target,Wheel*5.f);

    if (!HasMouse || Closing()) { bMouseValid = false; return; }
    const FVector2D Mouse(X,Y);
    if (bDragging && !Down && bMouseValid)
    {
        const bool Main = DragTarget == MainDial;
        const FVector Core = Frame.TransformPosition(Main ? Layout.Core*Layout.Scale : Gates[DragTarget].Center);
        const double Size = Main ? Layout.Radius*Layout.Scale : Gates[DragTarget].Radius;
        FVector2D Center, Rim;
        if (PC.ProjectWorldLocationToScreen(Core,Center) &&
            PC.ProjectWorldLocationToScreen(Core+PC.PlayerCameraManager->GetCameraRotation().RotateVector(
                FVector(0.,Size,0.)),Rim))
        {
            const FVector2D A = PreviousMouse-Center, B = Mouse-Center;
            const FVector2D Segment = B-A;
            const double Nearest = FMath::Clamp(-(A|Segment)/FMath::Max(1.e-6,Segment.SizeSquared()),0.,1.);
            // A chord through the centre has no reliable direction.
            if ((A+Segment*Nearest).Size() > FVector2D::Distance(Center,Rim)*.22)
                QueueTurn(DragTarget,float(FMath::RadiansToDegrees(FMath::Atan2(A.X*B.Y-A.Y*B.X,A|B))));
        }
    }
    if (!bDragging && PC.IsInputKeyDown(EKeys::RightMouseButton) && bMouseValid)
    {
        const FVector2D Delta = Mouse-PreviousMouse;
        FRotator R = PC.GetControlRotation();
        R.Yaw += Delta.X*.16;
        R.Pitch = FMath::Clamp(FRotator::NormalizeAxis(R.Pitch)-Delta.Y*.16,-60.,60.);
        PC.SetControlRotation(R);
    }
    PreviousMouse = Mouse;
    bMouseValid = true;
}

void FJXRiftSelect::DrawGates(float Dt)
{
    // The display-referred palette follows song IDs, independently of reveal order.
    static constexpr uint32 Pigments[] = {0x420404,0x3A5874,0x4E3459,0x9F8DEF,0xAFCEFD};
    static constexpr double Start[] = {43.,24.,75.,99.,60.};
    static constexpr double End[] = {60.,42.,96.,120.,75.};
    static_assert(UE_ARRAY_COUNT(Pigments)==GateCount && UE_ARRAY_COUNT(Start)==GateCount && UE_ARRAY_COUNT(End)==GateCount);
    const float Pulse = FMath::SmoothStep(0.f,.246f,ExitAge)*(1.f-FMath::SmoothStep(.26f,.53f,ExitAge));
    const float Others = 1.f-FMath::SmoothStep(.02f,.21f,ExitAge);
    // Ease only the instruction. Reversing the dial still brings it back in sync.
    const float Guide = FMath::SmoothStep(.13f,1.08f,Age) * float(1.-FMath::SmoothStep(1.,24.,Travel));
    constexpr float HintInSeconds = .70f, HintOutSeconds = .55f;
    FJXRiftSurface* Surface = Weave.Surface.Get();
    if (Surface) Surface->Gesture = FVector4f(Guide,float(Pending+1),Pulse,Others);
    for (int32 I=0; I<GateCount; ++I)
    {
        FJXRiftGate& Gate = Gates[I];
        // Time limits formation, the dial sets its ceiling. A flick cannot
        // skip the colourless lens. Rewinding never leaves a trailing gate.
        const float Target = float(FMath::Clamp((RevealedTravel-Start[I])/(End[I]-Start[I]),0.,1.));
        if (!Closing()) Gate.Growth = FMath::Min(Target,Gate.Growth + Dt/FormationSeconds);
        const bool Selected = Pending == I;
        const bool Nearby = Near(I);
        const bool Focus = I==Hover || I==KeyTarget || (I==DragTarget && bDragging);
#if PLATFORM_ANDROID
        const bool Hint = (Focus || I==DragTarget) && Gate.Growth>=GrabPhase && !Closing();
#else
        const bool Hint = (Nearby || Focus) && Gate.Growth>=GrabPhase && !Closing();
#endif
        Gate.Guide = FMath::FInterpConstantTo(Gate.Guide,Hint ? 1.f : 0.f,Dt,1.f / (Hint ? HintInSeconds : HintOutSeconds));
        if (!Selected && !Nearby) Gate.Degrees = 0.f;
        if (!Surface || Gate.Growth <= .001f) continue;
        const float Show = Selected ? 1.f-FMath::SmoothStep(.47f,.53f,ExitAge) : Others;
        if (Show<.001f) continue;
        const float Fraction = Gate.Degrees/ConfirmDegrees;
        const float Distance = float((LocalEye-Gate.Center).Size());
        const float Peak = FMath::Max(3.f,Distance*.85f/Gate.Radius);
        const float Scale = Selected ? FMath::Lerp(float(JXRiftAim::GateScale(1.f)),Peak,Pulse)*(1.f-FMath::SmoothStep(.33f,.53f,ExitAge))
            : float(JXRiftAim::GateScale(Fraction))*FMath::Sqrt(FMath::SmoothStep(0.f,.46f,Gate.Growth));
        const float Angle = Gate.Angle-FMath::DegreesToRadians(Gate.Degrees)-Pulse*1.73f;
        FJXRiftSurface::FGate& Out = Surface->Gates[I];
        Out.Pose = FVector4f(FVector3f(Gate.Center-Layout.Core*Layout.Scale),Gate.Radius*Scale);
        Out.Axis = FVector4f(float(Gate.Normal.X),float(Gate.Normal.Y),Angle,Gate.Phase);
        const uint32 Color = Pigments[I];
        const float Opacity = Show*FMath::SmoothStep(.015f,.32f,Gate.Growth);
        Out.Dye = FVector4f((Color>>16)/255.f,((Color>>8)&255)/255.f,(Color&255)/255.f,Opacity);
        Out.Motion = FVector4f(Gate.Growth,Fraction,FMath::SmoothStep(0.f,1.f,Gate.Guide),Nearby ? 1.f : 0.f);
    }
}

// Capture one pose at reveal. The actor, room origin and player never move.
bool FJXRiftLayout::AnchorAtEye(const FTransform& RoomPose,const FVector& Eye,const FVector& View,FTransform& OutFrame)
{
    const FVector Local=RoomPose.InverseTransformPosition(Eye);
    const FVector Look=RoomPose.InverseTransformVectorNoScale(View);
    if(Local.ContainsNaN() || Look.ContainsNaN() || Local.Z<35. || Local.Z>Bounds.Z || Look.Size2D()<.12)return false;
    const FVector Axis=Look.GetSafeNormal2D();
    double Depth=150.*Scale;
    for(int32 I=0; I<2; ++I)
        if(FMath::Abs(Axis[I])>.001)
            Depth=FMath::Min(Depth,(Bounds[I]-FMath::Sign(Axis[I])*Local[I]-12.*Scale)/FMath::Abs(Axis[I]));
    const double LiftedPitch=FMath::Min(FMath::Atan2(Look.Z,Look.Size2D())+
        FMath::DegreesToRadians(TrackedLiftDeg),FMath::DegreesToRadians(83.));
    const double PitchSlope=FMath::Tan(LiftedPitch);
    if(PitchSlope>.001)Depth=FMath::Min(Depth,(Bounds.Z-43.*Scale-Local.Z)/PitchSlope);
    if(PitchSlope<-.001)Depth=FMath::Min(Depth,(32.*Scale-Local.Z)/PitchSlope);
    Depth=FMath::Max(40.*Scale,Depth);
    const double Height=FMath::Clamp(Local.Z+Depth*PitchSlope,32.*Scale,Bounds.Z-43.*Scale);
    OutFrame=FTransform(Axis.Rotation(),FVector(Local.X,Local.Y,0.))*RoomPose;
    Core=FVector(Depth,0.,Height)/Scale;
    // Cap angular size in a small room so the main dial cannot swallow the others.
    Radius=FMath::Min(29.7,Core.X*.198);
    return true;
}

int32 FJXRiftSelect::Tick(APlayerController& PC, float Delta, bool bInputEnabled)
{
    const float Dt = FMath::Clamp(Delta,0.f,.08f);
    const bool bAcceptInput = bInputEnabled && Age > 0.f;
    Age += Dt;
    const FVector Eye=PC.PlayerCameraManager->GetCameraLocation();
    if(bAwaitTrackedEye)
    {
        const UJXFractureRoom* Room=ActiveRoom.Get();
        if(!Room)return INDEX_NONE;
        const FTransform RoomPose=Room->GetComponentTransform();
        const uint32 Revision=JXOpenXR::GetRoomOriginRevision();
        const bool Reuse=SessionView.IsSet() && SessionRevision==Revision;
        const FVector Direction=Reuse?SessionView.GetValue():PC.PlayerCameraManager->GetCameraRotation().Vector();
        if(!Layout.AnchorAtEye(RoomPose,Eye,Direction,Frame))
        {
            Age=0.f;
            return INDEX_NONE;
        }
        SessionView=Direction;
        SessionRevision=Revision;
        UE_LOG(LogTemp,Display,TEXT("JX_FRONT selector reuse=%d origin=%u cameraYaw=%.2f fixedYaw=%.2f"),
            int32(Reuse),Revision,PC.PlayerCameraManager->GetCameraRotation().Yaw,Frame.Rotator().Yaw);
        GateEyeCm=RoomPose.InverseTransformPosition(Eye).Z;
        CaptureFront(Eye);
        if(Weave.Mesh.IsValid())Weave.Mesh->SetWorldTransform(Frame);
        Scatter();
        bAwaitTrackedEye=false;
        UE_LOG(LogTemp,Display,TEXT("JX_RIFT competition core=%.2f..%.2f gates=%.2f/%.2f/%.2f/%.2f/%.2f sideY=%.1f/%.1f"),
            VisualRadius(),Layout.Radius*Layout.Scale,Gates[0].Radius,Gates[1].Radius,
            Gates[2].Radius,Gates[3].Radius,Gates[4].Radius,Gates[3].Center.Y,Gates[4].Center.Y);
        UE_LOG(LogTemp,Display,TEXT("JX_RIFT tracked anchor eye=%s center=%s"),*Eye.ToString(),
            *Frame.TransformPosition(Layout.Core*Layout.Scale).ToString());
    }
    LocalEye = Frame.InverseTransformPosition(Eye);
    if (bAcceptInput && !Closing())
    {
        if (PC.WasInputKeyJustPressed(EKeys::V))
        {
            bInspect = !bInspect;
            bMouseValid = bDragging = false;
            bLeftHeld = PC.IsInputKeyDown(EKeys::LeftMouseButton);
            Hover = KeyTarget = INDEX_NONE;
            Motion={};
        }
#if PLATFORM_ANDROID
        const bool bHadHands = bSeenHands;
        MobileTurn(PC,Dt);
        // A film ending while the headset rests on a desk can anchor the
        // whole menu near the floor. Correct it once at the first tracked
        // hand if the wearer is substantially higher. Never follow the head.
        if (bTrackedLayout && !bHadHands && bSeenHands && Travel==0. && LocalEye.Z-GateEyeCm>35.)
        {
            bAwaitTrackedEye=true;
            for (auto& Hand : DialHands) Hand={};
        }
#else
        if (!bInspect) Pointer(PC, Dt);
#endif
    }
#if PLATFORM_ANDROID
    else
    {
        for (auto& Hand : DialHands) Hand={};
        DragTarget=INDEX_NONE;
        GazeTime=0.f;
    }
#else
    StepTurn(FMath::Min(Dt,.08f),bDragging||KeyTarget!=INDEX_NONE);
#endif
    const float Visibility = FMath::SmoothStep(.13f,.54f,Age);
    if (Closing())
    {
        ExitAge += Dt;
        if (ExitAge >= CloseDuration) return Pending;
    }
    else
    {
        if (UJXFractureRoom* Room = ActiveRoom.Get()) UpdateDial(*Room);
        // Absolute, reversible dial. Rate-limit only the births after a large one-frame input.
        RevealedTravel = FMath::Min(Travel,RevealedTravel+Dt*88.);
    }
#if PLATFORM_ANDROID
    // DrawMobile consumes the gate snapshot immediately. Reuse this storage
    // only on mobile, zeroing hidden gates on rewind and during transitions.
    if (!Weave.Surface) Weave.Surface=MakeShared<FJXRiftSurface>();
    else *Weave.Surface=FJXRiftSurface{};
#else
    const float Time = float(PC.GetWorld()->GetTimeSeconds())+FJXRiftLens::ReferenceTime;
    Weave.Update(Layout,Time,Open*(1.f-FMath::SmoothStep(.04f,.21f,ExitAge)),Visibility);
#endif
    DrawGates(Dt);
#if PLATFORM_ANDROID
    DrawMobile(Visibility,PC);
#else
    Lens.Update(PC.GetWorld(),Frame.TransformPosition(Layout.Core*Layout.Scale),
        VisualRadius(),LensPower(),Spin,Visibility,Frame,Layout.Bounds,bInspect,Weave.Surface);
#endif
    return INDEX_NONE;
}
