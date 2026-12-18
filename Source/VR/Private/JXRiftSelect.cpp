#include "JXRiftSelect.h"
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

void FJXRiftSelect::Enter(AJXWallConcert& Concert, APlayerController& PC)
{
    Layout.Page = 0;
    ActiveRoom = Concert.Room;
    AudioOwner = &Concert;
    BuildVisuals(*Concert.Room);
    bAwaitTrackedEye = UHeadMountedDisplayFunctionLibrary::IsHeadMountedDisplayEnabled();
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
        Layout.Radius*Layout.Scale,0.f,0.f,1.f,Frame,Layout.Bounds,false,Weave.Surface);
    UE_LOG(LogTemp,Display,TEXT("JX_RIFT editor preview map=%s Accretion radius=%.1f idle=1"),
        *Room.GetWorld()->GetMapName(),Layout.Radius*Layout.Scale);
}
#endif

void FJXRiftSelect::BuildVisuals(UJXFractureRoom& Room)
{
    if(!bResume)
    {
        Frame=Room.GetComponentTransform();
        Layout.Core=FJXRiftLayout{}.Core;
    }
    const int32 PreviousSeed=Weave.Seed;
    Weave.Create(Room);
#if PLATFORM_ANDROID
    auto* Faces=NewObject<UProceduralMeshComponent>(Room.GetOwner(),NAME_None,RF_Transient);
    Faces->SetupAttachment(&Room);
    Faces->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Faces->SetCanEverAffectNavigation(false);
    Faces->SetCastShadow(false);
    Faces->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/BetweenWorlds/Materials/M_JX_GravityXR.M_JX_GravityXR")));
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
    Layout.Arrange(Room,Weave.Seed,float(FMath::DegreesToRadians(-SignedDistance)));
}

// Space the four names in the initial field of view, while leaving the entire
// approach lane clear. Shuffle location and size separately on each visit.
// IDs are those used by the saved charts (City 0, Astral 1, import 2, rewards 3).
void FJXRiftSelect::Scatter()
{
    static_assert(FJXRiftLayout::Count + 1 == GateCount);
    FRandomStream Random(Weave.Seed ^ 0x64B7ED);
    int32 Places[] = {0,1,2,3}, Sizes[] = {0,1,2,3};
    for (int32 I=3; I>0; --I)
    {
        Swap(Places[I],Places[Random.RandRange(0,I)]);
        Swap(Sizes[I],Sizes[Random.RandRange(0,I)]);
    }
    const bool UpperOuter[] = {Random.FRand() < .5f, Random.FRand() < .5f};
    // Heights are floor-relative centimetres, independent of the room's XY
    // scaling. Keep the top rim near or below eye level, with a shorter span
    // between the two reachable rows for a low or seated viewer.
    const bool Tracked=UHeadMountedDisplayFunctionLibrary::IsHeadMountedDisplayEnabled();
    const double Range=Tracked ? FMath::Min(1.,Layout.Core.X/150.) : 1.;
    const double Top = Tracked ? FMath::Min(GateEyeCm-10.*Range,Layout.Bounds.Z-17.*Range)
        : FMath::Min3(GateEyeCm-11.5,141.,Layout.Bounds.Z-34.);
    const double Span = FMath::Clamp(GateEyeCm*.22,21.,34.);
    for (int32 I=0; I<Layout.Count; ++I)
    {
        FJXRiftGate& Gate = Gates[I];
        Gate = FJXRiftGate{};
        const int32 Side = Places[I]/2;
        const bool High = (Places[I]&1) != 0;
        const bool Outer = High == UpperOuter[Side];
        const double X = Tracked ? Random.FRandRange(120.f,134.f)*Range
            : Random.FRandRange(Outer ? 164.f : 151.f,180.f);
        const double Y = X*(Side ? 1. : -1.)*
            (Tracked ? (Outer ? Random.FRandRange(.786f,.83f) : Random.FRandRange(.405f,.444f)) :
             (Outer ? Random.FRandRange(.710f,.829f) : Random.FRandRange(.397f,.515f)));
        const double Drop = High ? Random.FRandRange(0.f,7.f) : Span*Random.FRandRange(.86f,1.11f);
        Gate.Center = FVector(X*Layout.Scale,Y*Layout.Scale,Top-Drop*Range);
        Gate.Normal = FVector(X,Y,0.).GetSafeNormal();
        // Account for the shorter depth and the perspective stretch at the
        // sides of the room. All four throats read smaller than the main one.
        Gate.Radius = float(Layout.Scale)*(8.82f+Sizes[I]*.85f+Random.FRandRange(-.15f,.15f));
        if (Tracked) Gate.Radius*=float(1.13*Range);
        Gate.Angle = Random.FRandRange(-.84f,.84f);
        Gate.Phase = Random.FRandRange(0.f,12.f);
    }

    // Keep the archive under the dial, outside both random pairs and the main grip.
    FJXRiftGate& History = Gates[Layout.Count];
    History = FJXRiftGate{};
    const double Depth = (Tracked ? 125.*Range : 166.)*Layout.Scale;
    const double DialZ = GateEyeCm+(Layout.Core.Z*Layout.Scale-GateEyeCm)*Depth/(Layout.Core.X*Layout.Scale);
    const double Low = FMath::Min(Top-Span*Range, DialZ-48.*Layout.Scale*Range);
    History.Center = FVector(Depth,0.,FMath::Max(48.,Low));
    History.Normal = FVector::ForwardVector;
    History.Radius = float(Layout.Scale*(Tracked ? 11.7*Range : 10.35));
    History.Phase = Random.FRandRange(0.f,12.f);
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
        const float Scale = Selected ? FMath::Lerp(1.f,Peak,Pulse)*(1.f-FMath::SmoothStep(.33f,.53f,ExitAge))
            : FMath::Sqrt(FMath::SmoothStep(0.f,.46f,Gate.Growth));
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
    const double PitchSlope=Look.Z/Look.Size2D();
    if(PitchSlope>.001)Depth=FMath::Min(Depth,(Bounds.Z-43.*Scale-Local.Z)/PitchSlope);
    if(PitchSlope<-.001)Depth=FMath::Min(Depth,(32.*Scale-Local.Z)/PitchSlope);
    Depth=FMath::Max(40.*Scale,Depth);
    const double Height=FMath::Clamp(Local.Z+Depth*PitchSlope,32.*Scale,Bounds.Z-43.*Scale);
    OutFrame=FTransform(Axis.Rotation(),FVector(Local.X,Local.Y,0.))*RoomPose;
    Core=FVector(Depth,0.,Height)/Scale;
    // Cap angular size in a small room so the main dial cannot swallow the others.
    Radius=FMath::Min(27.,Core.X*.18);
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
        if(!Layout.AnchorAtEye(RoomPose,Eye,PC.PlayerCameraManager->GetCameraRotation().Vector(),Frame))
        {
            Age=0.f;
            return INDEX_NONE;
        }
        GateEyeCm=RoomPose.InverseTransformPosition(Eye).Z;
        if(Weave.Mesh.IsValid())Weave.Mesh->SetWorldTransform(Frame);
        Scatter();
        bAwaitTrackedEye=false;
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
        MobileTurn(PC,Dt);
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
    const float Time = float(PC.GetWorld()->GetTimeSeconds())+FJXRiftLens::ReferenceTime;
    Weave.Update(Layout,Time,Open*(1.f-FMath::SmoothStep(.04f,.21f,ExitAge)),Visibility);
#if PLATFORM_ANDROID
    // Mobile uses the same gate snapshot without the desktop post-process pass.
    if (!Weave.Surface) Weave.Surface=MakeShared<FJXRiftSurface>();
#endif
    DrawGates(Dt);
#if PLATFORM_ANDROID
    DrawMobile(Visibility,PC);
#endif
    const float Dispersion = float(FMath::SmoothStep(0.,48.,Travel));
    Lens.Update(PC.GetWorld(),Frame.TransformPosition(Layout.Core*Layout.Scale),
        Layout.Radius*Layout.Scale,Dispersion,Spin,Visibility,Frame,Layout.Bounds,bInspect,Weave.Surface);
    return INDEX_NONE;
}
