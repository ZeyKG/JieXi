#include "JXPulseChairs.h"

#include "JXWallConcert.h"
#include "WristUI/AttackGuide.h"
#include "JXXRInteraction.h"
#include "JXPulseRoute.h"
#include "JXAstralOculusSwarm.h"
#include "JXWallCueLayout.h"
#include "JXCityCarThrow.h"
#include "JXWallAudio.h"
#include "JXFractureRoom.h"
#include "Animation/AnimSequence.h"
#include "JXPulseFlightAnim.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#if WITH_EDITOR
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Misc/App.h"
#include "RenderingThread.h"
#endif

namespace JXChair
{
#if WITH_EDITOR
// Editor builds disable pipeline precaching, even in -game. Draw one small,
// isolated sample during level setup so the first burst doesn't stall the fall.
void WarmWind(AActor* Dais, UNiagaraSystem* System)
{
    if (!FApp::CanEverRender() || !Dais->GetWorld()->Scene) return;
    auto* Sample=NewObject<UNiagaraComponent>(Dais,NAME_None,RF_Transient);
    Sample->SetAutoActivate(false);
    Sample->SetVisibleInSceneCaptureOnly(true);
    Sample->SetAsset(System);
    Sample->SetAllowScalability(false);
    Sample->SetForceSolo(true);
    Sample->SetWorldLocation(Dais->GetActorLocation());
    Sample->RegisterComponent();
    Sample->Activate(true);
    Sample->AdvanceSimulation(24,1.f/30.f);

    auto* View=NewObject<USceneCaptureComponent2D>(Dais,NAME_None,RF_Transient);
    View->bCaptureEveryFrame=View->bCaptureOnMovement=false;
    View->CaptureSource=SCS_FinalColorLDR;
    View->PrimitiveRenderMode=ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
    View->ShowOnlyComponent(Sample);
    View->TextureTarget=NewObject<UTextureRenderTarget2D>(View,NAME_None,RF_Transient);
    View->TextureTarget->InitCustomFormat(96,96,PF_B8G8R8A8,false);
    View->SetWorldLocation(Dais->GetActorLocation()+FVector(-780.,0.,310.));
    View->RegisterComponent();
    View->CaptureScene();
    View->DestroyComponent();
    Sample->DestroyComponent();
    // Complete the editor-only draw before starting the music and its input clock.
    FlushRenderingCommands();
}
#endif

constexpr double Speed = 4200.; // cm/s, identical for every chair, including those on the far side
constexpr double PushSeconds = .055;

// Fractions of the music gap between the last chair and the combat route.
constexpr double CrownLock = .72;
constexpr double Stagger = .06;
constexpr double GatherStart = .21;
constexpr double GatherEnd = CrownLock - Stagger;
constexpr double OuterRate = -45.;
constexpr double InnerRate = 90.;

FTransform CrownSeat(int32 Slot)
{
    const bool Outer = Slot < FJXPulseChairs::OuterCount;
    const int32 I = Outer ? Slot : Slot - FJXPulseChairs::OuterCount;
    const FTransform First = Outer ?
        FTransform(FQuat(-.25456345,.35688481,-.89793855,.03920485), FVector(14.341298,11.337851,-18.74243), FVector(.457)) :
        FTransform(FQuat(-.13432309,.34099913,-.02435554,.93009877), FVector(6.251706,-6.856974,.618443), FVector(.264));
    return First * FTransform(FRotator(0.,-360.*I/(Outer?12.:11.),0.));
}

void Spin(FJXPulseChairs& C, double T)
{
    C.Outer->SetRelativeRotation(FRotator(0.,OuterRate*T,0.));
    C.Inner->SetRelativeRotation(FRotator(0.,InnerRate*T,0.));
}

FTransform LocalRest(FJXPulseChairs& C, const FTransform& Home, double Radius)
{
    FTransform Rest=Home;
    const double Angle=C.Rand.FRandRange(0.f,2.f*PI);
    Rest.AddToTranslation(FVector(FMath::Cos(Angle),FMath::Sin(Angle),0.)*C.Rand.FRandRange(.45f,1.f)*Radius);
    Rest.SetRotation(FQuat(FVector::UpVector,C.Rand.FRandRange(-.24f,.24f))*Home.GetRotation());
    return Rest;
}

void FaceCrown(FJXPulseChairs& C, const FVector& Player)
{
    const FVector Normal=(Player-C.Hub->GetComponentLocation()).GetSafeNormal();
    const FVector Right=FVector::CrossProduct(Normal,FVector::UpVector);
    if (Right.SizeSquared()>.01) C.Hub->SetWorldRotation(FRotationMatrix::MakeFromZX(Normal,Right).ToQuat());
}
}

bool AJXWallConcert::PreparePulseChairs()
{
    PulseChairs=MakeShared<FJXPulseChairs>();
    auto& C=*PulseChairs;
    C.Rand.Initialize(BreachPatrolSeed);
    AActor *Stairs=nullptr, *Dais=nullptr;
    for (AActor* A:Boss->GetLevel()->Actors)
    {
        if (!IsValid(A)) continue;
        if (A->ActorHasTag(TEXT("JX_WyrStairs"))) Stairs=A;
        if (A->ActorHasTag(TEXT("JX_WyrDais"))) Dais=A;
        if (!A->ActorHasTag(TEXT("JX_WyrChair"))) continue;
        for (int32 I=0; I<C.Count; ++I)
            if (A->ActorHasTag(*FString::Printf(TEXT("JX_WyrChair_%02d"),I)))
            {
                auto& S=C.Seats[I];
                if (S.Mesh.IsValid()) return false;
                S.Mesh=Cast<UStaticMeshComponent>(A->GetRootComponent());
                if (!S.Mesh.IsValid() || !S.Mesh->GetStaticMesh()) return false;
                S.Mesh->SetMobility(EComponentMobility::Movable);
                S.Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                S.Home=A->GetActorTransform();
                S.Rest=JXChair::LocalRest(C,S.Home,12.);
                A->SetActorTransform(S.Rest);
                C.Queue.Add(I);
                break;
            }
    }
    if (!Stairs || !Dais || C.Queue.Num()!=C.Count) return false;
    for (int32 I=C.Count-1;I>0;--I) C.Queue.Swap(I,C.Rand.RandRange(0,I));
    while (Notes.IsValidIndex(C.NumChairs) && Notes[C.NumChairs].ReferenceId==TEXT("PulseChair")) ++C.NumChairs;
    if (!C.NumChairs || !Notes.IsValidIndex(C.NumChairs) || !Notes.Last().Attack) return false;
    C.FirstChair=Notes[0].Time;
    const auto& Opening=Notes[C.NumChairs];
    C.FirstBossBeat=Opening.Attack?Opening.Time:Opening.DefenseBeat;
    C.Begin=FMath::Max(Notes[C.NumChairs-1].Time+.35,C.FirstBossBeat-12.);
    // Keep the long entrance in existing arrangements, compress only when cues move closer.
    C.Combat=FMath::Max(C.FirstBossBeat-3.5,C.Begin+1.50);
    if (C.Combat<=C.Begin) return false;
    BreachPlanOrder.RemoveAll([&C](int32 I){return I<C.NumChairs;});

    const auto Load=[this](UClass* Class,const TCHAR* Path)
    {
        UObject* Asset=StaticLoadObject(Class,nullptr,Path);
        if (Asset) PulseChairAssets.Add(Asset);
        return Asset;
    };
    C.Warped[0]=Cast<UStaticMesh>(Load(UStaticMesh::StaticClass(),TEXT("/Game/BOSS/B3/SM_WyrChair_Outer.SM_WyrChair_Outer")));
    C.Warped[1]=Cast<UStaticMesh>(Load(UStaticMesh::StaticClass(),TEXT("/Game/BOSS/B3/SM_WyrChair_Inner.SM_WyrChair_Inner")));
#if PLATFORM_ANDROID
    for(int32 Slot=0;Slot<2;++Slot)
    {
        const TCHAR* Path=Slot==0 ? TEXT("/Game/BetweenWorlds/MobileGeometry/Tempo/SM_WyrChair_Outer.SM_WyrChair_Outer") :
            TEXT("/Game/BetweenWorlds/MobileGeometry/Tempo/SM_WyrChair_Inner.SM_WyrChair_Inner");
        if(auto* Reduced=Cast<UStaticMesh>(Load(UStaticMesh::StaticClass(),Path))) C.Warped[Slot]=Reduced;
    }
#endif
    UStaticMesh* Core=Cast<UStaticMesh>(Load(UStaticMesh::StaticClass(),TEXT("/Game/BOSS/B3/SM_WyrChair_Core.SM_WyrChair_Core")));
    UMaterialInterface* Coat=Cast<UMaterialInterface>(Load(UMaterialInterface::StaticClass(),TEXT("/Game/BOSS/B3/M_WyrSamurai_Industrial.M_WyrSamurai_Industrial")));
    TArray<double> LastWindows;
    for (int32 I=Notes.Num()-1;I>=C.NumChairs && Notes[I].Time>=Notes.Last().Time-14.;--I)
        if (Notes[I].Attack) LastWindows.Add(Notes[I].Time);
    PulseRoute->Begin(RoomFrame,C.Combat,Notes.Last().Time,LastWindows);
    C.Idle=PulsePlaybackClips[FJXPulseRoute::Idle].Get();
    C.Death=PulsePlaybackClips[FJXPulseRoute::HitDown].Get();
    auto* Body=CastChecked<ASkeletalMeshActor>(Boss)->GetSkeletalMeshComponent();
    if (!C.Warped[0].IsValid() || !C.Warped[1].IsValid() || !Core || !Coat || !C.Idle.IsValid() || !C.Death.IsValid() ||
        !Body->DoesSocketExist(TEXT("head"))) return false;
    Body->SetMaterial(0,Coat);

    // The streamed dais owns the wind, so neither lifting nor hiding the mesh
    // moves the seal. Unloading the stage also clears an interrupted finale.
    C.WindLift=Cast<UAnimSequence>(Load(UAnimSequence::StaticClass(),TEXT("/Game/BOSS/B3/Flight/A_Wyr_WindLift_Long.A_Wyr_WindLift_Long")));
    auto* Fade=Cast<UMaterialInterface>(Load(UMaterialInterface::StaticClass(),TEXT("/Game/BOSS/B3/M_JX_PulseDissolve.M_JX_PulseDissolve")));
    // The desktop storm has an embedded stateless template that fails deserialization
    // in the UE 5.8 Android cook. Reuse the boss's cooked wind effect, keeping the
    // original lift, dissolve, placement and timing on both mobile targets.
#if PLATFORM_ANDROID
    const TCHAR* WindSystemPath=TEXT("/Game/BetweenWorlds/WyrScene/Characters/TripoSamurai/Boss/BlueVioletFX/NS_WyrBlueViolet_WindWake.NS_WyrBlueViolet_WindWake");
#else
    const TCHAR* WindSystemPath=TEXT("/Game/VFX/NatureTheory/AirflowStorm/T6_2/NS_AirflowStorm_T6_2.NS_AirflowStorm_T6_2");
#endif
    auto* System=Cast<UNiagaraSystem>(Load(UNiagaraSystem::StaticClass(),WindSystemPath));
    if (System && Fade && C.WindLift.IsValid())
    {
        C.WindCoat=UMaterialInstanceDynamic::Create(Fade,Body);
        PulseChairAssets.Add(C.WindCoat.Get());
        auto* Wind=NewObject<UNiagaraComponent>(Dais,NAME_None,RF_Transient);
        Wind->SetAutoActivate(false);
        Wind->SetAsset(System);
        Wind->SetAllowScalability(false);
        Wind->SetForceSolo(true);
        Wind->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
        Wind->SetSeekDelta(1.f/60.f);
        Wind->SetLockDesiredAgeDeltaTimeToSeekDelta(false);
        Wind->SetCanRenderWhileSeeking(true);
        Wind->AddTickPrerequisiteActor(this);
        Wind->RegisterComponent();
        if (System->IsReadyToRun())
        {
            Wind->InitializeSystem();
#if WITH_EDITOR
            JXChair::WarmWind(Dais,System);
#endif
        }
        C.Storm=Wind;
    }
    else UE_LOG(LogTemp,Warning,TEXT("JX_WIND missing finale asset, using standard knockdown"));
    const FTransform Stair=Stairs->GetActorTransform();
    C.Summit=Stair.TransformPosition(FVector(0.,50.,220.))+FVector::UpVector*85.;
    C.FallTo=Stair.TransformPosition(FVector(0.,409.,0.));
    // The dais top is 168 mesh units above its pivot, above the lowest stair.
    C.DaisSurfaceZ=Dais->GetActorTransform().TransformPosition(FVector(0.,0.,168.)).Z;
    C.RiseFrom=Stair.GetLocation()-Stair.GetUnitAxis(EAxis::Y)*350.;
    C.RiseFrom.Z=Dais->GetActorLocation().Z-950.;
    C.Landing=Stair.TransformPosition(FVector(0.,409.,0.));
    C.Landing.Z=PulseRoute->Start().Z;
    auto Pivot=[this](USceneComponent* Parent,FName Socket=NAME_None)
    {
        auto* P=NewObject<USceneComponent>(Boss,NAME_None,RF_Transient);
        P->SetupAttachment(Parent,Socket);
        P->RegisterComponent();
        return P;
    };
    C.Hub=Pivot(Body,TEXT("head"));
    C.Hub->SetAbsolute(false,true,false);
    C.Hub->SetRelativeTransform(FTransform(FQuat(.56684268,-.73740447,.08952194,.35624406),FVector(40.049538,-5.544016,-2.039161)));
    C.Outer=Pivot(C.Hub.Get());
    C.Inner=Pivot(C.Hub.Get());
    C.Core=NewObject<UStaticMeshComponent>(Boss,NAME_None,RF_Transient);
    C.Core->SetStaticMesh(Core);
    C.Core->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    C.Core->SetupAttachment(C.Hub.Get());
    C.Core->SetVisibility(false);
    C.Core->RegisterComponent();
    C.Core->SetRelativeLocation(FVector(0.,0.,-1.2));
    Boss->SetActorHiddenInGame(true);
    Boss->SetActorLocation(C.RiseFrom);
    CastChecked<UJXPulseFlightAnim>(Body->GetAnimInstance())->SetFlightPose(C.Idle.Get(),0.,0.,0.,0,true);
    UE_LOG(LogTemp,Display,TEXT("JX_CHAIRS ready ring=%d cues=%d first=%.3f entrance=%.3f combat=%.3f boss=%.3f finish=%.3f rise=%s summit=%s landing=%s"),
        C.Queue.Num(),C.NumChairs,C.FirstChair,C.Begin,C.Combat,C.FirstBossBeat,Notes.Last().Time,*C.RiseFrom.ToString(),*C.Summit.ToString(),*C.Landing.ToString());
    return true;
}

void AJXWallConcert::OnPulseBreach(double Stamp)
{
    if (!PulseChairs) return;
    auto& C=*PulseChairs;
    while (C.Next<C.NumChairs && Notes[C.Next].Time<Stamp) ++C.Next;
    C.Skipped=C.Next;
    C.FirstChair=C.Next<C.NumChairs ? Notes[C.Next].Time : -1.;
}

FTransform FJXPulseChairs::FFlight::Sample(double Time) const
{
    using namespace JXChair;
    if (Time<=Start) return Source;
    const double Duration=Beat-Launch;
    const FVector Target=Stop.GetLocation();
    const auto Fly=[&](double Elapsed)
    {
        return JXCarThrow::Flight(Cocked,Target,Elapsed/Duration,Duration,Spin);
    };
    if (Time>=Launch && Time<=Beat) return Fly(Time-Launch);
    const FVector Axis=(Target-Cocked.GetLocation()).GetSafeNormal();
    const FVector Side=FVector::CrossProduct(FVector::UpVector,Axis).GetSafeNormal();
    const double Sign=FMath::Sign(Spin);
    if (Time>Beat)
    {
        // Only after the cue, absorb the throw without presenting a frozen
        // target during the late input window. Both velocities match at contact.
        const double Age=Time-Beat;
        const double Glide=.016*(1.-FMath::Exp(-Age/.016));
        FTransform Pose=Fly(Duration+.16*(1.-FMath::Exp(-Age/.16)));
        Pose.SetLocation(Target+Axis*(Speed*Glide)+FVector::UpVector*(5.*FMath::Square(FMath::Sin(Age*6.))));
        return Pose;
    }

    // The last push joins the linear path with its exact velocity and spin.
    const double PushStart=Launch-PushSeconds;
    if (Time>=PushStart)
    {
        const double U=(Time-PushStart)/PushSeconds;
        return Fly(.5*PushSeconds*(U*U-1.));
    }
    const FTransform Drawn=Fly(-.5*PushSeconds);
    const double Age=Time-Start;
    const double Prep=PushStart-Start;
    const double Lift=FMath::SmoothStep(0.,Prep-.18,Age);
    const double Pull=FMath::SmoothStep(Prep-.36,Prep,Age);
    const double Drift=FMath::SmoothStep(0.,Prep,Age);
    const double Float=FMath::Square(FMath::Sin(UE_DOUBLE_PI*Drift));
    const double Tilt=FMath::SmoothStep(.08,.89,Lift);
    const FVector Up=FVector::UpVector;
    const FVector Offset=Cocked.GetLocation()-Source.GetLocation();
    FVector FloatCenter=Source.GetLocation()+FVector(Offset.X,Offset.Y,0.)*Drift+Up*(Offset.Z*Lift);
    FloatCenter+=Side*(Sign*Float*37.)+Up*(18.*Float*FMath::Sin(UE_DOUBLE_TWO_PI*Drift-.65));
    FloatCenter+=(Drawn.GetLocation()-Cocked.GetLocation())*Pull;
    const FQuat Base=FQuat::Slerp(Source.GetRotation(),Drawn.GetRotation(),Drift);
    const double Roll=.23*Sign*Tilt*(1.-Pull);
    const double Tip=.24*Float*FMath::Sin(UE_DOUBLE_TWO_PI*Drift)+.16*Tilt*(1.-Pull);
    return FTransform(FQuat(Side,Tip)*FQuat(Axis,Roll)*Base,FloatCenter,Source.GetScale3D());
}

void AJXWallConcert::TickPulseFlights()
{
    using namespace JXChair;
    auto& C=*PulseChairs;
    const double T=Playhead;
    if (!bPulsePlayerOpened) return;
    // A discontinuity in the PCM clock can make more launches due than
    // available seats. Launched chairs return their slots below.
    while (!C.Queue.IsEmpty() && C.Next<C.NumChairs && T>=Notes[C.Next].Time-3.1)
    {
        const int32 I=C.Queue[0];
        C.Queue.RemoveAt(0);
        auto& F=C.Flights.AddDefaulted_GetRef();
        F.Slot=I;
        F.Cue=C.Next++;
        F.Source=JXCarThrow::Center(*C.Seats[I].Mesh.Get());
        F.Center=F.Source.GetLocation();
        F.Beat=Notes[F.Cue].Time;
        F.bDouble=Notes[F.Cue].bChairDouble;
        F.Preview=F.Beat-(F.Cue==C.Skipped?JXWallCueLayout::CountInSeconds:JXWallCueLayout::RingSeconds);

        // Preserve the chair's physical scale and the original angular size
        // at contact. Vary the release time, never the speed, with distance.
        const FVector Eye=StandingOrigin+FVector::UpVector*DesktopEyeHeight;
        const FVector Forward=RoomFrame.GetUnitAxis(EAxis::X), Right=RoomFrame.GetUnitAxis(EAxis::Y);
        const double Size=F.Source.GetScale3D().Z;
        const double Reach=160.*Size/.88;
        const double Lateral=FMath::Clamp(FVector::DotProduct(F.Center-Eye,Right)*.048,-78.,78.);
        const FVector Target=Eye+Forward*Reach+Right*(Lateral+C.Rand.FRandRange(-32.f,32.f))+
            FVector::UpVector*C.Rand.FRandRange(1.f,26.f);
        FRandomStream Motion(HashCombineFast(BreachPatrolSeed,GetTypeHash(F.Cue)));
        const double Sign=Motion.RandRange(0,1)?1.:-1.;
        const double Behind=FVector::DotProduct(F.Center-C.Landing,Forward);
        const double High=FMath::SmoothStep(250.,890.,Behind);
        const double Height=FMath::Lerp(348.,1230.,High)+Motion.FRandRange(-33.f,40.f);
        const FVector Release=F.Center+FVector::UpVector*Height+Right*(Sign*Motion.FRandRange(14.f,44.f));
        const FVector Travel=(Target-Release).GetSafeNormal();
        const FVector Side=FVector::CrossProduct(FVector::UpVector,Travel).GetSafeNormal();
        const FQuat Lean=FQuat(Side,.20)*FQuat(Travel,.16*Sign);
        F.Cocked=FTransform(Lean*F.Source.GetRotation(),Release,F.Source.GetScale3D());
        const double Duration=FVector::Distance(Release,Target)/Speed;
        F.Launch=F.Beat-Duration;
        F.Start=F.Launch-(1.24+.48*High+Motion.FRandRange(-.055f,.055f));
        F.Spin=Sign*(Motion.FRandRange(1.95f,2.55f)+.90/Duration);
        F.Stop=JXCarThrow::Flight(F.Cocked,Target,1.,Duration,F.Spin);
    }
    for (auto& F:C.Flights)
    {
        if (T<F.Start) continue;
        auto& Seat=C.Seats[F.Slot];
        auto* Original=Seat.Mesh.Get();
        if (T<F.Launch)
        {
            const FTransform Pose=F.Sample(T);
            F.Center=Pose.GetLocation();
            JXCarThrow::Place(*Original,Pose);
            continue;
        }
        if (!F.bLaunched)
        {
            F.bLaunched=true;
            F.Mesh=NewObject<UStaticMeshComponent>(Original->GetOwner(),NAME_None,RF_Transient);
            F.Mesh->SetStaticMesh(Original->GetStaticMesh());
            F.Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            JXCarThrow::Place(*F.Mesh.Get(),F.Cocked);
            F.Mesh->RegisterComponent();
            Seat.Rest=LocalRest(C,Seat.Home,24.);
            Original->SetWorldTransform(Seat.Rest);
            C.Queue.Add(F.Slot);
            ++C.Sent;
            UE_LOG(LogTemp,Display,TEXT("JX_CHAIRS launch cue=%d slot=%d time=%.6f beat=%.6f distance=%.3f spin=%.3f sent=%d"),
                F.Cue,F.Slot,F.Launch,F.Beat,FVector::Distance(F.Cocked.GetLocation(),F.Stop.GetLocation()),F.Spin,C.Sent);
        }
        const double Deadline=F.Deadline(GetPunchTiming().Late);
        const double Late=T-Deadline;
        const bool bContact=F.Hit>=0. && T>=F.Hit;
        FTransform Pose=F.Sample(bContact?F.Hit:FMath::Min(T,Deadline));
        if (bContact)
        {
            if (!F.bScored)
            {
                F.bScored=true;
                const bool Perfect=GetPunchTiming().Grade(F.Input-F.Beat)==EJXPunchGrade::Perfect;
                PlayPlayerSmallEnemyImpact(Pose.GetLocation(),F.Aim,F.Hand,false);
                const int32 Points=FMath::Max(0,Perfect?PerfectBossScore:GoodBossScore);
                AddRhythmScore(Points, Perfect);
                ++Attacks;
                ++C.Hits;
                const FString Action=F.bDouble?FString(AttackGuide().Pair)+TEXT("击退"):FString(TEXT("椅子"));
                Feedback=FString::Printf(TEXT("%s  /  %s +%d"),Perfect?TEXT("PERFECT"):TEXT("GOOD"),*Action,Points);
                FeedbackTime=T;
                UE_LOG(LogTemp,Display,TEXT("JX_CHAIRS hit cue=%d slot=%d time=%.6f grade=%s contact=%.6f beat=%.6f frame=%.6f double=%d hands=%d"),
                    F.Cue,F.Slot,F.Input,Perfect?TEXT("perfect"):TEXT("good"),F.Hit,F.Beat,T,F.bDouble,F.Hands);
            }
            const double A=FMath::Clamp((T-F.Hit)/.24,0.,1.);
            Pose.AddToTranslation(F.Aim*(250.*A)+FVector::UpVector*(112.*A-36.*A*A));
            Pose.SetRotation(FQuat(RoomFrame.GetUnitAxis(EAxis::Y),A*2.4)*Pose.GetRotation());
            Pose.SetScale3D(Pose.GetScale3D()*(1.-FMath::SmoothStep(0.,1.,A)));
        }
        else if (Late>FJXPunchTiming::Tolerance)
        {
            if (!F.bMiss) { F.bMiss=true; ++Misses; BreakPerfectStreak(); }
            const double Recoil=FMath::SmoothStep(0.,.16,Late);
            const double Charge=FMath::Clamp((Late-.16)/.20,0.,1.);
            const FVector Eye=StandingOrigin+FVector::UpVector*DesktopEyeHeight;
            const FVector Offset=Pose.GetLocation()-Eye;
            Pose.AddToTranslation(Offset.GetSafeNormal()*(52.*Recoil-(Offset.Size()-75.)*Charge*Charge));
            if (Charge>=1.)
            {
                BreachDamageTime=FPlatformTime::Seconds();
                ApplyRhythmDamage(1,FName(TEXT("WyrChair")));
                Feedback=TEXT("椅子反扑  /  生命 −1");
                FeedbackTime=T;
                UE_LOG(LogTemp,Display,TEXT("JX_CHAIRS miss cue=%d hp=%d"),F.Cue,PlayerHP);
            }
        }
        F.Center=Pose.GetLocation();
        JXCarThrow::Place(*F.Mesh.Get(),Pose);
    }
    C.Flights.RemoveAll([&](const FJXPulseChairs::FFlight& F)
    {
        if (PlayerHP>0 && (F.Hit>=0.?T<F.Hit+.24:T<F.Deadline(GetPunchTiming().Late)+.36)) return false;
        if (F.Mesh.IsValid()) F.Mesh->DestroyComponent();
        return true;
    });
    if (PlayerHP<=0) EnterFixedDefeat(T);
}

bool AJXWallConcert::TryPulseChairPunch(double Stamp,int32 Hand,const FVector& Eye,const FVector& Aim)
{
    if (!PulseChairs || !bPulsePlayerOpened || PulseChairs->bAttached) return false;
    const FJXPunchTiming Timing=GetPunchTiming();
    const uint8 Bit=uint8(1u<<Hand);
    FJXPulseChairs::FFlight* Best=nullptr;
    double BestRank=TNumericLimits<double>::Max();
    for (auto& F:PulseChairs->Flights)
    {
        if (F.Hit>=0. || F.bMiss) continue;
        if (F.Hands)
        {
            if ((F.Hands & Bit) || Stamp<F.Input || Stamp>F.Deadline(Timing.Late)+FJXPunchTiming::Tolerance) continue;
        }
        else
        {
            if (Timing.Grade(Stamp-F.Beat)==EJXPunchGrade::Miss) continue;
            // Dense pairs share part of their good windows. Never let a second
            // input on the same beat consume the next chair before the midpoint.
            if (F.Cue>PulseChairs->Skipped)
            {
                const double Previous=Notes[F.Cue-1].Time;
                if (F.Beat-Previous<Timing.Early+Timing.Late && Stamp<.5*(Previous+F.Beat)) continue;
            }
        }
        // Desktop edges can arrive before this frame's visual tick. Permit the
        // visible centre and the time-correct centre as well as the strike point.
        const auto CanReach=[&](const FVector& Point)
        {
            const FVector Delta=Point-Eye;
            const double Depth=FVector::DotProduct(Aim,Delta);
            const double Radius=F.Stop.GetScale3D().Z*38.;
            if (Depth<=0. || (Delta-Aim*Depth).Size()>JXXRInteraction::ReachRadius(Depth,Radius+FMath::Max(18.,Depth*.08))) return false;
            int32 Wall; float Fraction; FVector Touch;
            return !Room->SweepStructure(Eye,Point,3.f,Wall,Touch,Fraction);
        };
        if (!CanReach(F.Center) && !CanReach(F.Sample(Stamp).GetLocation()) && !CanReach(F.Stop.GetLocation())) continue;
        // Match the HUD. An upcoming preview must not steal a valid late
        // punch from the highlighted chair. Switch once the new ring is ready.
        const double Error=Stamp-F.Beat;
        const double Rank=F.Hands ? -1. :
            (Error < -Timing.Perfect ? 1. : 0.) + FMath::Abs(Error);
        if (Rank<BestRank) { Best=&F; BestRank=Rank; }
    }
    if (!Best) return false;
    auto& Flight=*Best;
    if (!Flight.Hands) Flight.Input=Stamp;
    Flight.Hands|=Bit;
    // Both hands get immediate feedback. The first input grades the pair.
    // Contact below still owns the chair animation and the single score.
    PlayPunchHitSound(Timing.Grade(Flight.Input-Flight.Beat)==EJXPunchGrade::Perfect,Stamp);
    PlayCityFistEffect(Hand==0,GloveOrigin(Hand,Eye+Aim*45.),Aim);
    if (Flight.bDouble && Flight.Hands!=3)
    {
        PlayPlayerSmallEnemyImpact(Flight.Center,Aim,Hand,true);
        Feedback=AttackGuide().FollowUp;
        FeedbackTime=Playhead;
        UE_LOG(LogTemp,Display,TEXT("JX_CHAIRS firstHand cue=%d hand=%d time=%.6f deadline=%.6f"),
            Flight.Cue,Hand,Stamp,Flight.Deadline(Timing.Late));
        return true;
    }
    Flight.Hand=Hand;
    Flight.Aim=Aim;
    Flight.Hit=FMath::Max(Playhead,Flight.Beat);
    return true;
}

bool AJXWallConcert::GetPulseChairPrompt(FJXAstralOculusPrompt& P,TArray<FJXAstralOculusPrompt>& Following) const
{
    bool Found=false;
    if (!PulseChairs) return false;
    for (const auto& F:PulseChairs->Flights)
    {
        if (Playhead<FMath::Min(F.Start,F.Preview) || F.bScored) continue;
        FJXAstralOculusPrompt A;
        A.Location=F.Center;
        A.Target=F.Stop.GetLocation();
        A.StopRadius=A.Radius=38.f*F.Source.GetScale3D().Z;
        A.FlightStart=F.Launch;
        A.CueTime=F.Beat;
        A.CountdownStart=F.Preview;
        A.CountdownRemaining=FMath::Clamp((F.Beat-Playhead)/(F.Beat-F.Preview),0.,1.);
        A.bDouble=F.bDouble;
        A.Hands=F.Hands;
        A.Deadline=F.Deadline(GetPunchTiming().Late);
        A.bCanStrike=!F.bMiss && F.Hit<0. && (F.Hands || Playhead>=F.Beat-GetPunchTiming().Perfect);
        A.State=F.bMiss?EJXAstralOculusState::Windup:A.bCanStrike?EJXAstralOculusState::Ready:EJXAstralOculusState::Preview;
        if (!Found) { P=A; Found=true; }
        // A late or missed chair must not hide the next punch icon in a run.
        else if (!F.bMiss && (P.State==EJXAstralOculusState::Windup ||
            (A.bCanStrike && !P.Hands && Playhead>.5*(P.CueTime+A.CueTime))))
        {
            Following.Add(P);
            P=A;
        }
        else Following.Add(A);
    }
    return Found;
}

bool AJXWallConcert::PulseCombatReady() const
{
    return PulseChairs && PulseChairs->bOnRoute && Playhead>=PulseChairs->Combat && PulseChairs->DeathAt<0.;
}

void AJXWallConcert::TickPulseEntrance()
{
    using namespace JXChair;
    auto& C=*PulseChairs;
    const double T=Playhead;
    if (!C.bAttached || !C.Flights.IsEmpty()) TickPulseFlights();
    if (State!=EState::Playing || T<C.Begin) return;
    const double A=FMath::Clamp((T-C.Begin)/(C.Combat-C.Begin),0.,1.);
    auto* Body=CastChecked<ASkeletalMeshActor>(Boss)->GetSkeletalMeshComponent();
    if (!C.bStarted)
    {
        Boss->SetActorHiddenInGame(false);
        C.bStarted=true;
        UE_LOG(LogTemp,Display,TEXT("JX_CHAIRS rise time=%.3f slots=%d"),T,C.Queue.Num());
    }
    // Accelerate the rings from 1/4 speed to their original speed and phase at lock.
    const double LockSeconds=CrownLock*(C.Combat-C.Begin);
    const double Remaining=FMath::Max(0.,1.-A/CrownLock);
    const double SpinTime=T-C.Begin+.375*LockSeconds*Remaining*Remaining;
    Spin(C,SpinTime);
    if (!C.bOnRoute)
    {
        const double Rise=FMath::SmoothStep(0.,.42,A);
        FVector P=FMath::Lerp(C.RiseFrom,C.Summit,FMath::SmoothStep(.20,.42,A));
        P.Z=FMath::Lerp(C.RiseFrom.Z,C.Summit.Z,Rise);
        if (A>CrownLock)
        {
            const double Down=FMath::SmoothStep(CrownLock,1.,A);
            const double Inv=1.-Down;
            P=C.Summit*(Inv*Inv)+C.Landing*(2.*Down*Inv)+PulseRoute->Start()*(Down*Down);
            P.Z+=82.*FMath::Sin(UE_DOUBLE_PI*Down);
        }
        const double Yaw=(BreachBodyAnchor()-P).Rotation().Yaw-90.;
        Boss->SetActorLocationAndRotation(P,FRotator(0.,Yaw,0.));
        auto* Glide=PulsePlaybackClips[A>CrownLock?FJXPulseRoute::Front:FJXPulseRoute::Idle].Get();
        CastChecked<UJXPulseFlightAnim>(Body->GetAnimInstance())->SetFlightPose(Glide,T-C.Begin,T,.24,0,true);
        if (T>=C.Combat) C.bOnRoute=true;
        PulseLastTime=T;
    }
    FaceCrown(C,BreachBodyAnchor());
    if (A<.04 || C.bAttached) return;
    const double Form=FMath::SmoothStep(.34,CrownLock,A);
    const FQuat Facing=FRotationMatrix::MakeFromZX(-RoomFrame.GetUnitAxis(EAxis::X),RoomFrame.GetUnitAxis(EAxis::Y)).ToQuat();
    C.Core->SetVisibility(Form>0.);
    C.Core->SetRelativeScale3D(FVector(1.,1.,.77)*FMath::Max(.001,Form));
    for (int32 I=0; I<C.Count; ++I)
    {
        auto& Seat=C.Seats[I];
        auto* Chair=Seat.Mesh.Get();
        USceneComponent* Ring=I<C.OuterCount?C.Outer.Get():C.Inner.Get();
        const FTransform Socket=CrownSeat(I);
        if (!C.bAssembling)
        {
            Chair->EmptyOverrideMaterials();
            Chair->SetStaticMesh(C.Warped[I<C.OuterCount?0:1].Get());
            Chair->SetEvaluateWorldPositionOffset(true);
            Chair->SetBoundsScale(2.f);
        }
        const double Lag=Stagger*((I*7)%C.Count)/(C.Count-1);
        const double Lift=FMath::SmoothStep(.09+Lag,.47+Lag,A);
        const double Merge=FMath::SmoothStep(GatherStart+Lag,GatherEnd+Lag,A);
        const double Twist=FMath::SmoothStep(.24+Lag,GatherEnd+Lag,A);
        Chair->SetScalarParameterValueOnMaterials(TEXT("Twist"),Twist);
        if (A>=CrownLock)
        {
            Chair->SetEvaluateWorldPositionOffset(false);
            Chair->SetBoundsScale(1.f);
            Chair->AttachToComponent(Ring,FAttachmentTransformRules::KeepRelativeTransform);
            Chair->SetRelativeTransform(Socket);
            continue;
        }
        const double Angle=I*2.39996;
        const double Shake=FMath::SmoothStep(.04,.20,A)*(1.-Lift);
        const FVector Jitter=FVector(FMath::Sin(54.*T+Angle),FMath::Cos(73.*T-Angle),FMath::Abs(FMath::Sin(65.*T+I)))*Shake*5.;
        FTransform Start=Seat.Rest;
        Start.AddToTranslation(Jitter+FVector::UpVector*Lift*(810.+160.*FMath::Cos(Angle)));
        const FTransform Goal=Socket*Ring->GetComponentTransform();
        // Blend in a fixed frame. Slerping directly to the rotating socket can
        // switch shortest paths mid-flight, especially on the faster inner ring.
        const double Rate=I<C.OuterCount?OuterRate:InnerRate;
        const double InitialSpin=.375*LockSeconds;
        const FQuat Entry(FVector::UpVector,FMath::DegreesToRadians(Rate*InitialSpin));
        const FQuat Turn(FVector::UpVector,FMath::DegreesToRadians(Rate*(SpinTime-InitialSpin)*Merge));
        const FQuat Axis=FQuat::Slerp(Facing,C.Hub->GetComponentQuat(),Merge);
        const FQuat Local=FQuat::Slerp(Facing.Inverse()*Start.GetRotation(),Entry*Socket.GetRotation(),Merge);
        FTransform Pose(Axis*Turn*Local, FMath::Lerp(Start.GetLocation(),Goal.GetLocation(),Merge),
            FMath::Lerp(Start.GetScale3D(),Goal.GetScale3D(),Merge));
        const double Arc=FMath::Sin(UE_DOUBLE_PI*Merge);
        const FVector Side=FVector::CrossProduct(FVector::UpVector,Goal.GetLocation()-Start.GetLocation()).GetSafeNormal();
        Pose.AddToTranslation((Side*(I<C.OuterCount?360.:-300.)+FVector::UpVector*235.)*Arc);
        Pose.SetRotation(FQuat(FVector::UpVector,(I<C.OuterCount?-1.:1.)*Merge*UE_DOUBLE_TWO_PI+Shake*.085*FMath::Sin(50.*T+I))*Pose.GetRotation());
        Chair->SetWorldTransform(Pose);
    }
    C.bAssembling=true;
    if (A>=CrownLock)
    {
        C.bAttached=true;
        UE_LOG(LogTemp,Display,TEXT("JX_CHAIRS crowned at=%.3f seats=%d sent=%d hit=%d skipped=%d summit=%s"),
            T,C.Count,C.Sent,C.Hits,C.Skipped,*Boss->GetActorLocation().ToString());
    }
}

namespace JXChair
{
// Start from the first presented contact frame. A hitch at audio EOF must not
// skip the charge or advance the body farther than the wind can simulate.
void UpdateWind(FJXPulseChairs& C, USkeletalMeshComponent& Body, double Visual)
{
    const bool Landing=C.WindAge<0.;
    C.WindAge=Landing ? 0. : C.WindAge+FMath::Clamp(Visual-C.LastWindTime,0.,1./15.);
    C.LastWindTime=Visual;
    if (UNiagaraComponent* Wind=C.Storm.Get())
    {
        Wind->SetDesiredAge(float(C.WindAge));
        if (Landing)
        {
            // Centre on the prone body, not the long accessory extending past its side.
            FVector Center=C.FallTo+Body.GetComponentTransform().TransformVector(FVector(-11.,-4.,0.));
            Center.Z=C.DaisSurfaceZ;
            // The 190 cm glyph ring clears the 100 cm prone radius. Keep the
            // bright pressure burst below the chest at the low player eye line.
            const FVector Scale=FVector(.54,.54,.40)*Body.GetComponentScale().Z;
            const FRotator Facing(0.,Body.GetComponentRotation().Yaw-90.,0.);
            Wind->SetWorldTransform(FTransform(Facing,Center,Scale));
            Wind->Activate(true);
            UE_LOG(LogTemp,Display,TEXT("JX_WIND landed t=%.3f origin=%s scale=%s"),
                Visual,*Wind->GetComponentLocation().ToString(),*Scale.ToString());
        }
    }
    if (Landing) Body.SetMaterial(0,C.WindCoat.Get());
    // Preserve the silhouette through the initial burst. The last glyphs
    // disappear at 8.03s, then the mist and the ground seal take the rest.
    const double Erosion=FMath::Clamp((C.WindAge-1.35)/(C.WindEnd-1.35),0.,1.);
    const double Fade=FMath::Lerp(.72*Erosion,1.,FMath::SmoothStep(8.03,C.WindEnd,C.WindAge));
    C.WindCoat->SetScalarParameterValue(TEXT("PulseDissolve"),float(Fade));
    C.Hub->SetRelativeScale3D(FVector(FMath::Max(.001,1.-FMath::SmoothStep(.01,.87,Fade))));
}

double WindHeight(double Seconds)
{
    // Initial pressure lifts the back clear of the platform. A much slower
    // updraft continues through the long tail without a stop in mid-air.
    const auto Pressure=[](double T){ return 1.-(1.+.95*T)*FMath::Exp(-.95*T); };
    constexpr double Duration=FJXPulseChairs::LiftSeconds;
    const double T=FMath::Clamp(Seconds,0.,Duration);
    return FJXPulseChairs::LiftHeightCm*(.75*Pressure(T)/Pressure(Duration)+.25*FMath::Square(T/Duration));
}
}

bool AJXWallConcert::UpdatePulseFinale(double Visual)
{
    auto& C=*PulseChairs;
    if (!C.bAttached || !bPulsePlayerOpened || PlayerHP<=0) return false;
    if (C.DeathAt<0.)
    {
        const bool Hit=ScoredShotNotes.Contains(Notes.Num()-1);
        // Match the other two stages' survival rule. A missed final cue earns no hit or bonus.
        if (!Hit && (Visual<Notes.Last().Time+GetPunchTiming().Late+.32 && !(bAudioDone && !bShotActive))) return false;
        if (!Hit && bShotActive && Visual<Notes.Last().Time+1.) return false;
        C.DeathAt=Visual;
        C.bWindFinale=Hit && C.Storm.IsValid() && C.WindLift.IsValid() && C.WindCoat.IsValid();
        C.FallFrom=Boss->GetActorLocation();
        const double Floor=C.FallTo.Z;
        C.FallTo=C.FallFrom+(C.FallFrom-BreachBodyAnchor()).GetSafeNormal2D()*105.;
        // The back of the samurai rests 15 local cm below the HitDown root.
        C.FallTo.Z=C.bWindFinale ? C.DaisSurfaceZ+15.*Boss->GetActorScale3D().Z : Floor;
        ClearBreachVolleys();
        ClearOutgoingShots();
        BreachShield->SetVisibility(false);
        BreachTrail->SetVisibility(false);
        ChargeCore->SetVisibility(false);
        // The finale bypasses regular cue updates. Retire the last cue's visual
        // copy here as well, before the samurai leaves its attack position.
        ResetFixedBossPresentation();
        bBreachTargetVisible=false;
        PulseRoute.Reset();
        BossHP=0;
        UE_LOG(LogTemp,Display,TEXT("JX_CHAIRS finale time=%.3f hit=%d duration=%.3f"),Visual,Hit,C.Death->GetPlayLength());
    }
    const double Elapsed=Visual-C.DeathAt;
    const double Length=C.Death->GetPlayLength();
    if (!C.bFallen)
    {
        auto* Body=CastChecked<ASkeletalMeshActor>(Boss)->GetSkeletalMeshComponent();
        if (C.bWindFinale && Elapsed>=C.FallSeconds) JXChair::UpdateWind(C,*Body,Visual);
        const double Lift=C.WindAge-C.GroundHold;
        const double PoseTime=C.WindAge>=0. ? C.FallSeconds+C.WindAge : Elapsed;
        FVector P=FMath::Lerp(C.FallFrom,C.FallTo,FMath::SmoothStep(.035,C.FallSeconds,Elapsed));
        if (C.bWindFinale && Lift>=0.) P.Z+=JXChair::WindHeight(Lift);
        Boss->SetActorLocationAndRotation(P,FRotator(0.,(BreachBodyAnchor()-P).Rotation().Yaw-90.,0.));
        JXChair::FaceCrown(C,BreachBodyAnchor());
        auto* Anim=CastChecked<UJXPulseFlightAnim>(Body->GetAnimInstance());
        if (C.bWindFinale && Lift>=0.)
        {
            // Keep the first second at authored speed and stretch only the floating pose.
            const double Extra=C.LiftSeconds-C.WindLift->GetPlayLength();
            const double Sample=Lift-Extra*FMath::SmoothStep(1.,C.LiftSeconds,Lift);
            Anim->SetFlightPose(C.WindLift.Get(),Sample,Visual,.035);
        }
        else if (PoseTime<Length) Anim->SetFlightPose(C.Death.Get(),PoseTime,Visual,.09);
        else Anim->SetFlightPose(PulsePlaybackClips[FJXPulseRoute::DownIdle].Get(),PoseTime-Length,Visual,.09,0,true);
        if (C.bWindFinale)
        {
            JXChair::Spin(C,C.DeathAt-C.Begin+PoseTime);
        }
        else
        {
            JXChair::Spin(C,C.DeathAt-C.Begin+Elapsed+Elapsed*Elapsed*2.);
            C.Hub->SetRelativeScale3D(FVector(FMath::Max(.001,1.-FMath::SmoothStep(.14,1.04,Elapsed))));
        }
        if (C.bWindFinale ? C.WindAge>=C.WindEnd : Elapsed>=Length+.48)
        {
            // Leave the last few particles to finish their own lifetime.
            if (C.bWindFinale && C.Storm.IsValid())
            {
                C.Storm->SetAgeUpdateMode(ENiagaraAgeUpdateMode::TickDeltaTime);
                C.Storm->SetAutoDestroy(true);
            }
            Boss->SetActorHiddenInGame(true);
            for (auto& S:C.Seats) S.Mesh->SetVisibility(false);
            C.bFallen=true;
            UE_LOG(LogTemp,Display,TEXT("JX_CHAIRS fallen time=%.3f"),Visual);
        }
    }
    if (C.bFallen && bAudioDone && Track && Playhead>=Track->Seconds()) FinishBattle(true);
    return true;
}
