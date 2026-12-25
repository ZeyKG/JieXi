#include "JXAstralPerformancePreview.h"

#include "B1DualGunActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Font.h"
#include "Fonts/SlateFontInfo.h"
#include "Engine/Engine.h"
#include "CanvasItem.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "JXAstralEyeSky.h"
#include "JXAstralGroundRoute.h"
#include "JXAstralJumpFX.h"
#include "JXAstralOculusSwarm.h"
#include "JXAstralSceneTransition.h"
#include "JXFractureRoom.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UnrealClient.h"

namespace JXWallHUD { UFont* HudFont(AJXWallHUD& Hud); }

namespace
{
constexpr double HitOffsets[] = { .42, 1.27, 2.03, 2.29, 2.59, 3.45 };
constexpr double HitSectionSeconds = 4.55;
}

AJXAstralPreviewMode::AJXAstralPreviewMode()
{
    DefaultPawnClass = nullptr;
    HUDClass = AJXAstralPreviewHUD::StaticClass();
}

AJXAstralPerformancePreview::AJXAstralPerformancePreview()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
    Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("ReviewCamera"));
    RootComponent = Camera;
    Camera->bConstrainAspectRatio = false;
    Camera->SetAspectRatio(16.f/9.f);
    Camera->bLockToHmd = false;
    Camera->PostProcessSettings.bOverride_MotionBlurAmount = true;
    Camera->PostProcessSettings.MotionBlurAmount = .10f;
}

void AJXAstralPerformancePreview::BeginPlay()
{
    Super::BeginPlay();
    if (!GetWorld()->GetAuthGameMode<AJXAstralPreviewMode>())
    {
        SetActorTickEnabled(false);
        return;
    }
    APlayerController* PC = GetWorld()->GetFirstPlayerController();
    if (!PC) return;
    PC->bAutoManageActiveCameraTarget = false;
    PC->SetViewTarget(this);
    PC->SetInputMode(FInputModeGameOnly());

    // Only the preview world owns this silent concert. The streamed stage and
    // skeletal performer are the originals, no mirrored copy of their logic.
    Concert = GetWorld()->SpawnActor<AJXWallConcert>(FVector(0.,0.,10.),FRotator::ZeroRotator);
    if (!Concert) return;
    AJXWallConcert& C = *Concert;
    C.SetActorTickEnabled(false);
    C.SetActorHiddenInGame(true);
    C.Room->SetComponentTickEnabled(false);
    C.Song = 1;
    C.State = AJXWallConcert::EState::Playing;
    C.RoomFrame = C.Room->GetComponentTransform();
    C.StandingOrigin = C.RoomFrame.GetLocation();
    for (TActorIterator<AJXAstralSceneTransition> It(GetWorld()); It; ++It) C.AstralScene = *It;
    for (TActorIterator<AJXAstralEyeSky> It(GetWorld()); It; ++It) C.AstralEyeSky = *It;
    for (TActorIterator<AJXAstralOculusSwarm> It(GetWorld()); It; ++It) C.AstralOculus = *It;
    if (!C.IsAstralPhaseRound() || !C.PrepareAstralBoss(C.AstralScene->GetLevel()))
    {
        UE_LOG(LogTemp,Error,TEXT("JX_REVIEW Missing streamed Astral stage or B1"));
        return;
    }
    C.AstralScene->Reset();
    C.AstralBossLandedTransform = C.GetAstralBoss()->GetActorTransform();
    C.AstralBossAuthoredPose = C.AstralBossLandedTransform.GetRelativeTransform(C.AstralScene->GetActorTransform());
    C.SetAstralChartTiming(*C.AstralEyeSky.Get(),*C.AstralOculus.Get());
    Start = C.AstralBossJumpTime - 4.;
    HitsAt = C.AstralBossApproachStartTime + 6.25;
    End = HitsAt + HitSectionSeconds;
#if WITH_EDITOR
    bVerify = FParse::Param(FCommandLine::Get(),TEXT("JXPerformanceQA"));
    if (bVerify)
    {
        FParse::Value(FCommandLine::Get(),TEXT("JXFrames="),Capture);
        FParse::Value(FCommandLine::Get(),TEXT("JXCaptureFPS="),CaptureFPS);
        int32 View = 0;
        FParse::Value(FCommandLine::Get(),TEXT("JXAngle="),View);
        Angle = EJXAstralPreviewAngle(FMath::Clamp(View,0,2));
        bShowControls = FParse::Param(FCommandLine::Get(),TEXT("JXGuide"));
        bShowDischarge = !FParse::Param(FCommandLine::Get(),TEXT("JXNoDischarge"));
        bHitsOnly = FParse::Param(FCommandLine::Get(),TEXT("JXHitsOnly"));
        bRepeatCheck = FParse::Param(FCommandLine::Get(),TEXT("JXRepeatQA"));
    }
#endif
    RestartPreview();
}

void AJXAstralPerformancePreview::RestartPreview()
{
    if (!Concert || !Concert->GetAstralBoss() || !Concert->IsAstralPhaseRound()) return;
    AJXWallConcert& C = *Concert;
    C.ResetAstralPhase(true);
    C.ResetAstralReaction();
    C.GetAstralBoss()->SetActorTickEnabled(false);
    C.Notes.Reset();
    TrackingBase = C.AstralBossLandedTransform.GetLocation();
    C.AstralGroundRoute.Reset();
    C.Patrol.Reset();
    C.GetAstralBoss()->SetActorTransform(C.AstralBossLandedTransform);
    bReady = C.BuildAstralGroundRoute();
    if (!bReady) return;
    C.AstralScene->Prepare();
    C.AstralEyeSky->StartRound(C.StandingOrigin+FVector(0.,0.,C.DesktopEyeHeight),0.f,nullptr);
    C.bAstralPlayerOpened = true;
    HitIndex = 0;
    bPaused = false;
    Now = Start;
    Advance(Start);
    if (bHitsOnly)
    {
        // Skip straight to the contact demonstration. Step the physical walk
        // at a bounded delta so its foot placements match real-time playback.
        Advance(C.AstralBossJumpTime);
        Advance(C.AstralBossLandTime);
        Advance(C.AstralBossApproachStartTime);
        Advance(HitsAt);
    }
    UE_LOG(LogTemp,Display,TEXT("JX_REVIEW ready start=%.3f land=%.3f hits=%.3f end=%.3f eye=%s"),
        Start,C.AstralBossLandTime,HitsAt,End,*C.StandingOrigin.ToString());
}

void AJXAstralPerformancePreview::PreviewImpact(bool bLeft)
{
    if (!bReady || Now < HitsAt) return;
    AJXWallConcert& C = *Concert;
    AB1DualGunActor* B = C.GetAstralBoss();
    if (!B) return;
    // Reserve a follow-up punch so this always previews a standard hit.
    // No break, last-hit, scoring or damage event is injected.
    C.Notes.SetNum(2);
    C.Notes[0].Time = Now;
    C.Notes[0].Attack = true;
    C.Notes[1].Time = Now + .95;
    C.Notes[1].Attack = true;
    C.ImpactFlash->SetWorldLocation(B->Body->GetSocketLocation(bLeft ? TEXT("LeftShoulder") : TEXT("RightShoulder")));
    C.AstralHitReaction(0,bLeft ? 0 : 1,Now,false,false);
}

void AJXAstralPerformancePreview::PlaceCamera()
{
    const AJXWallConcert& C = *Concert;
    const double T = Now-Start;
    const double Landing = Now-C.AstralBossLandTime;
    const double Lift = C.AstralBossJumpTime+AB1DualGunActor::EntranceTakeoffSeconds;
    const double Float = FMath::SmoothStep(1.15,2.83,T)*(1.-FMath::SmoothStep(3.39,4.48,T));
    const double Travel = FMath::SmoothStep(Lift-1.02,Lift+.52,Now)*(1.-FMath::SmoothStep(-.68,.44,Landing));
    const double Kneel = FMath::SmoothStep(-.24,.45,Landing)*(1.-FMath::SmoothStep(1.18,2.02,Landing));
    const double Run = FMath::SmoothStep(1.37,2.53,Landing);
    const double Near = FMath::SmoothStep(HitsAt-2.1,HitsAt-.25,Now);
    // Ease the camera between platforms. Following the airborne root exactly
    // would visually cancel the leap and pass the impact jerk to the viewer.
    const double Arc = FMath::SmoothStep(Lift-.22,C.AstralBossLandTime+.14,Now);
    const FVector Base = Landing<.14 ? FMath::Lerp(C.AstralBossTakeoffTransform.GetLocation(),
        C.AstralBossLandedTransform.GetLocation(),Arc) : TrackingBase;
    FVector Focus = Base + FVector(0.,0.,302.+Float*252.+4.*Arc*(1.-Arc)*359.-Kneel*62.+Run*19.+Near*43.);
    const double Distance = (2020.+Float*788.+Travel*789.-Kneel*190.+Run*215.-Near*264.) *
        FMath::Clamp(CameraDistanceScale,.65f,2.f);
    const double Orbit = FMath::DegreesToRadians(Angle==EJXAstralPreviewAngle::Profile ? 73. :
        -21.+FMath::SmoothStep(.0,7.8,T)*36.-FMath::SmoothStep(9.2,18.9,T)*32.);
    FVector Eye = Focus + FVector(-FMath::Cos(Orbit),FMath::Sin(Orbit),
        .027+Travel*.061+Kneel*.09+Run*.032)*Distance;
    if (Angle==EJXAstralPreviewAngle::Player)
    {
        Eye = C.StandingOrigin + FVector(0.,0.,C.DesktopEyeHeight);
        Focus = Eye + FVector(5000.,0.,360.);
    }
    Camera->bOverrideAspectRatioAxisConstraint = true;
    Camera->SetAspectRatioAxisConstraint(Angle==EJXAstralPreviewAngle::Player ?
        EAspectRatioAxisConstraint::AspectRatio_MaintainXFOV : EAspectRatioAxisConstraint::AspectRatio_MaintainYFOV);
    Camera->SetFieldOfView(Angle==EJXAstralPreviewAngle::Player ? 90.f : 57.f);
    SetActorLocationAndRotation(Eye,(Focus-Eye).Rotation());
}

void AJXAstralPerformancePreview::Advance(double Target)
{
    if (!bReady || !Concert->GetAstralBoss()) return;
    AJXWallConcert& C = *Concert;
    do
    {
        const double Prev = Now;
        Now = Now < C.AstralBossApproachStartTime ? FMath::Min(Target,C.AstralBossApproachStartTime) :
            FMath::Min(Target,Now+.04);
        C.Playhead = C.FrameSongTime = Now;
        C.AstralEyeSky->SetSongTime(Now);
        C.SetAstralPhaseTime(Now);
        if (C.bAstralBossReady)
        {
            FJXAstralGroundRoute& Route = *C.AstralGroundRoute;
            if (Route.bArrived) Route.WaitUntil = End+1.;
            while (HitIndex<UE_ARRAY_COUNT(HitOffsets) && Now >= HitsAt + HitOffsets[HitIndex])
            {
                if (bAutomaticHits) PreviewImpact(HitIndex%2==0);
                ++HitIndex;
            }
            C.UpdateAstralFlinch(Now);
            C.UpdateAstralPatrol(Now);
            // Smooth over running strides and step edges, including in slow motion.
            TrackingBase = FMath::Lerp(TrackingBase,Route.Point,1.-FMath::Exp(-11.*(Now-Prev)));
        }
    } while (Now + .000001 < Target);
    PlaceCamera();
    if (bShowDischarge) C.UpdateAstralJumpFX(Now);
    else C.AstralScene->JumpFX->Stop();
}

void AJXAstralPerformancePreview::ProcessInput(APlayerController& Player)
{
    auto Pressed = [&Player](const FKey& Key){return Player.WasInputKeyJustPressed(Key);};
    if (Pressed(EKeys::SpaceBar)) bPaused = !bPaused;
    if (Pressed(EKeys::Z)) bSlow = !bSlow;
    if (Pressed(EKeys::Tab)) bShowControls = !bShowControls;
    if (Pressed(EKeys::V))
    {
        bShowDischarge = !bShowDischarge;
        if (!bShowDischarge) Concert->AstralScene->JumpFX->Stop();
        else Concert->UpdateAstralJumpFX(Now);
    }
    if (Pressed(EKeys::One)) Angle = EJXAstralPreviewAngle::Tracking;
    if (Pressed(EKeys::Two)) Angle = EJXAstralPreviewAngle::Profile;
    if (Pressed(EKeys::Three)) Angle = EJXAstralPreviewAngle::Player;
    if (Pressed(EKeys::Four)) { bHitsOnly = true; RestartPreview(); }
    if (Pressed(EKeys::R)) { bHitsOnly = false; RestartPreview(); }
    if (Pressed(EKeys::Right))
    {
        bPaused = true;
        Advance(FMath::Min(End,Now+1./60.));
    }
    if (Now >= HitsAt && (Pressed(EKeys::LeftMouseButton) || Pressed(EKeys::RightMouseButton)))
    {
        bPaused=false;
        PreviewImpact(Pressed(EKeys::LeftMouseButton));
    }
}

void AJXAstralPerformancePreview::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!bReady || !IsValid(Concert) || !Concert->GetAstralBoss()) return;
#if WITH_EDITOR
    if (bVerify && SamplePreview()) return;
#endif
    const EJXAstralPreviewAngle PreviousAngle=Angle;
    if (APlayerController* PC = GetWorld()->GetFirstPlayerController()) ProcessInput(*PC);
    if (Angle!=PreviousAngle) PlaceCamera();
    if (bPaused)
    {
        // Keep the pose fixed between manual steps. Refresh the billboards
        // after switching angles, when the new view reaches the camera manager.
        if (bShowDischarge) Concert->UpdateAstralJumpFX(Now);
        return;
    }
    if (Now>=End)
    {
        if (bLoop) RestartPreview();
        else { bPaused=true; return; }
    }
    const double Dt = FMath::Min(.055,double(DeltaSeconds))*FMath::Clamp(PlaybackRate,.1f,2.f)*(bSlow?.25:1.);
    Advance(FMath::Min(End,Now+Dt));
}

FString AJXAstralPerformancePreview::StageLabel() const
{
    if (!bReady) return TEXT("等待舞台");
    if (Now>=HitsAt) return TEXT("普通受击");
    if (Now>=Concert->AstralBossApproachStartTime) return TEXT("向前疾跑");
    if (Now>=Concert->AstralBossLandTime+.93) return TEXT("起身衔接");
    if (Now>=Concert->AstralBossLandTime) return TEXT("屈膝缓冲");
    if (Now>=Concert->AstralBossJumpTime+.65) return TEXT("腾空落下");
    if (Now>=Concert->AstralBossJumpTime) return TEXT("蹬地起跳");
    return TEXT("悬浮引雷");
}

void AJXAstralPreviewHUD::DrawHUD()
{
    Super::DrawHUD();
    APlayerController* PC=GetOwningPlayerController();
    const auto* P=PC ? Cast<AJXAstralPerformancePreview>(PC->GetViewTarget()) : nullptr;
    if (!Canvas || !P || !P->bShowControls) return;
    const float W=Canvas->ClipX, H=Canvas->ClipY, S=FMath::Min(W/1280.f,H/720.f);
    const float X=(W-1200*S)*.5f, Y=H-90*S;
    const FLinearColor Ice(.31f,.93f,1.f);
    const FLinearColor Text(.9f,.94f,1.f);
    const double Begin=P->bHitsOnly ? P->HitsAt : P->Start;
    const float Progress=float((P->Now-Begin)/FMath::Max(.01,P->End-Begin));
    auto Label = [&](float Offset,float Top,const FString& Value,float Size,FLinearColor Color)
    {
        FCanvasTextItem Item(FVector2D(X+Offset*S,Y+Top*S),FText::FromString(Value),
            FSlateFontInfo(JXWallHUD::HudFont(*this), Size*S),Color);
        Canvas->DrawItem(Item);
    };
    DrawRect(FLinearColor(.007f,.014f,.032f,.87f),X,Y,1200*S,66*S);
    DrawRect(FLinearColor(.15f,.22f,.3f,.7f),X,Y,1200*S,2*S);
    DrawRect(Ice,X,Y,1200*S*Progress,2*S);
    Label(18,9,TEXT("天体回廊   /   ")+P->StageLabel(),14,Ice);
    Label(18,36,FString::Printf(TEXT("%05.2f s    %.2f x    %s"),P->Now-Begin,
        P->PlaybackRate*(P->bSlow?.25:1.),P->bPaused?TEXT("暂停"):TEXT("播放")),12,Text);
    Label(262,10,TEXT("1 跟随     2 侧面     3 玩家视角     4 受击循环     R 完整重播"),13,Text);
    Label(262,36,TEXT("空格 暂停     右方向键 单帧     Z 四分之一速     V 切换电光     Tab 隐藏面板"),12,Text);
    Label(928,10,P->Now>=P->HitsAt?TEXT("鼠标左右键测试两侧受击"):TEXT("出场动作与特效预览"),13,Ice);
    Label(928,36,P->bShowDischarge?TEXT("电光开启"):TEXT("仅看动作"),12,Text);
}

#if WITH_EDITOR
bool AJXAstralPerformancePreview::SamplePreview()
{
    // Deterministic pose sampling for the preview movie and regression stills.
    // Never exit an interactive editor session, even if launched with QA flags.
    if (GetWorld()->WorldType==EWorldType::PIE) return false;
    if (FScreenshotRequest::IsScreenshotRequested() || Preroll++ < 36) return true;
    const double From = bHitsOnly ? HitsAt : Start;
    if (Now >= End-.00001)
    {
        const bool bPass = Concert->bAstralBossLanded && Concert->AstralGroundRoute->bArrived &&
            HitIndex==UE_ARRAY_COUNT(HitOffsets) && !Concert->AstralScene->JumpFX->IsVisible();
        UE_LOG(LogTemp,Display,TEXT("JX_REVIEW_QA %s arrival=%d impacts=%d frames=%d"),
            bPass?TEXT("PASS"):TEXT("FAIL"),Concert->AstralGroundRoute->bArrived,HitIndex,FrameNumber);
        if (bPass && bRepeatCheck)
        {
            bRepeatCheck=false;
            bHitsOnly=!bHitsOnly;
            bShowDischarge=!bShowDischarge;
            FrameNumber=Checkpoint=0;
            Capture.Reset();
            RestartPreview();
            return true;
        }
        bVerify=false;
        FPlatformMisc::RequestExitWithStatus(false,bPass ? 0 : 1);
        return true;
    }
    const double Step = 1./FMath::Clamp(CaptureFPS>0 ? CaptureFPS : 60, 12,120);
    Advance(FMath::Min(End,From+FrameNumber*Step));
    const double T=Now-Start;
    const AB1DualGunActor* Actor=Concert->GetAstralBoss();
    const auto Bone = [Actor](FName Name){return Actor->Body->GetSocketLocation(Name);};
    const FVector Root=Actor->GetActorLocation();
    const FVector Hips=Bone(TEXT("Hips"))-Root, Head=Bone(TEXT("Head"))-Root;
    const FVector Shoulder=Bone(TEXT("LeftShoulder"))-Root;
    FVector Left,Right;
    Actor->GetPatrolFootSupportsWorld(FVector::UpVector,Left,Right);
    UE_LOG(LogTemp,Display,TEXT("JX_REVIEW pose t=%.5f root=%s pelvis=%s head=%s shoulder=%s feet=%.3f,%.3f fx=%d"),
        T,*Root.ToString(),*Hips.ToString(),*Head.ToString(),*Shoulder.ToString(),Left.Z,Right.Z,
        Concert->AstralScene->JumpFX->IsVisible());
    static constexpr double Marks[]={.45,1.53,2.78,3.5,4.36,4.68,5.3,6.48,6.75,6.95,7.24,7.69,8.56,9.1,12.6,
        15.33,15.52,15.68,15.95,16.38,17.12,17.44,17.7,18.95};
    while (Checkpoint<UE_ARRAY_COUNT(Marks) && Marks[Checkpoint]<From-Start) ++Checkpoint;
    const bool bMark = Checkpoint<UE_ARRAY_COUNT(Marks) && T+.00001>=Marks[Checkpoint];
    if (!Capture.IsEmpty() && (CaptureFPS>0 || bMark))
    {
        const FString Name=Capture+FString::Printf(TEXT("_%04d.png"),CaptureFPS>0?FrameNumber:FMath::RoundToInt(Marks[Checkpoint]*100.));
        FScreenshotRequest::RequestScreenshot(Name,false,false);
    }
    if (bMark) ++Checkpoint;
    ++FrameNumber;
    return true;
}
#endif
