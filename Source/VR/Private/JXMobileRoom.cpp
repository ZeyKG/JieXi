#include "JXWallConcert.h"
#include "JXFractureRoom.h"
#include "JXRoundFront.h"
#include "JXAutoRoom.h"
#include "JXWorldQuality.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#if PLATFORM_ANDROID
#include "JXOpenXR.h"
#include "Android/AndroidPlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "JXRiftSelect.h"
#include "Engine/Engine.h"
#include "RenderTimer.h"
#include "RHIStats.h"
#include "Engine/GameInstance.h"
#include "IXRTrackingSystem.h"
#if WITH_JX_PICO_ROOM_SCENE
#include "JXPicoSceneSource.h"
#include "WristUI/JXWristUI.h"
#include "PICO_HMDFunctionLibrary.h"
#include "IHeadMountedDisplay.h"
#include "IXRTrackingSystem.h"
#include "HAL/IConsoleManager.h"
#endif

#if !UE_BUILD_SHIPPING
#include <android/log.h>
#include "PipelineStateCache.h"
#include <time.h>
namespace
{
// Thread CPU clocks exclude xrWaitFrame, sleeps, fences and other blocked time.
// A process can use several cores at once. Report core equivalents, not a
// percentage of the whole SoC. The counters are sampled only once a second.
struct FJXActiveCPU
{
    double Start=0.,Process=0.,Game=0.;
    int32 Frames=0,LastState=-1,LastPhase=-1,LastSong=-1;
    void Observe(int32 Song,int32 State,int32 Phase)
    {
        const double Now=FPlatformTime::Seconds();
        const bool Changed=State!=LastState || LastPhase!=Phase || Song!=LastSong;
        if(!Changed)
        {
            ++Frames;
            if(Now-Start<1.) return;
        }
        timespec AppTime{},ThreadTime{};
        if(clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&AppTime) || clock_gettime(CLOCK_THREAD_CPUTIME_ID,&ThreadTime)) return;
        const double App=double(AppTime.tv_sec)+double(AppTime.tv_nsec)*1.e-9;
        const double Thread=double(ThreadTime.tv_sec)+double(ThreadTime.tv_nsec)*1.e-9;
        if(!Changed && Frames>0 && Now-Start<2. && Thread>=Game && App>=Process)
        {
            const double ActiveMs=(Thread-Game)*1000./Frames, Cores=(App-Process)/(Now-Start);
            const double Fps=Frames/(Now-Start);
            UE_LOG(LogTemp,Display,TEXT("JX_ACTIVE song=%d state=%d phase=%d fps=%.2f gt_busy_ms=%.3f cpu_cores=%.3f"),
                Song,State,Phase,Fps,ActiveMs,Cores);
            __android_log_print(ANDROID_LOG_INFO,"JXActive","song=%d state=%d phase=%d fps=%.2f gt_busy_ms=%.3f cpu_cores=%.3f",
                Song,State,Phase,Fps,ActiveMs,Cores);
        }
        Start=Now; Process=App; Game=Thread; LastState=State; LastPhase=Phase; LastSong=Song; Frames=0;
    }
};
// Accumulate whole gameplay phases independently of the rolling window.
// This also includes the final partial window and any >1 s hitch in combat.
struct FJXPhaseWindow
{
    int32 Song=-1,Phase=0,Hard=0,Frames=0,Above20=0,Above33=0;
    int32 Above72=0,Above50ms=0;
    FPSORuntimeCreationStats Baseline;
    uint32 LastSlow=0;
    int32 Bins[1002]={};
    double Start=0.,Previous=0.,Peak=0.;
    void Observe(int32 Track,int32 Mode,int32 NextPhase,double Cursor)
    {
        if (!Phase && !NextPhase) return;
        const double Now=FPlatformTime::Seconds();
        if (Phase)
        {
            const double Dt=Now-Previous;
            ++Frames;
            Peak=FMath::Max(Peak,Dt);
            ++Bins[FMath::Clamp(FMath::CeilToInt(Dt*1000.),0,1001)];
            Above20+=int32(Dt>.020);
            Above33+=int32(Dt>1./30.);
            Above72+=int32(Dt>1./72.);
            Above50ms+=int32(Dt>.050);
            // Counters cover the render queue too. A coincident creation is
            // evidence for investigation, not proof of the cause of a hitch.
            const auto PSO=PipelineStateCache::GetPSORuntimeCreationStats();
            const uint32 Slow=PSO.GraphicsPSOHitches+PSO.ComputePSOHitches;
            if(Dt>.080 && Above50ms<=40)
                UE_LOG(LogTemp,Display,TEXT("JX_LONG_FRAME song=%d boss=%d cursor=%.3f dt_ms=%.2f newSlowPso=%u"),
                    Song,Phase==2,Cursor,Dt*1000.,Slow-LastSlow);
            LastSlow=Slow;
        }
        Previous=Now;
        if (NextPhase==Phase && Track==Song && Hard==Mode) return;
        if (Frames && Now>Start)
        {
            int32 P95=0,Sum=0;
            while (P95<1001 && (Sum+=Bins[P95])*100<Frames*95) ++P95;
            UE_LOG(LogTemp,Display,TEXT("JX_PHASE_PERF song=%d hard=%d boss=%d seconds=%.3f frames=%d fps=%.2f p95_ms=%d peak_ms=%.2f over20=%d over33=%d"),
                Song,Hard,Phase==2,Now-Start,Frames,Frames/(Now-Start),P95,Peak*1000.,Above20,Above33);
            const auto PSO=PipelineStateCache::GetPSORuntimeCreationStats();
            UE_LOG(LogTemp,Display,TEXT("JX_PHASE_BUDGET song=%d hard=%d boss=%d frames=%d over13_89=%d over50=%d psoCreated=%u psoSlow=%u psoSlowCached=%u"),
                Song,Hard,Phase==2,Frames,Above72,Above50ms,PSO.TotalPSOCreations-Baseline.TotalPSOCreations,
                LastSlow-(Baseline.GraphicsPSOHitches+Baseline.ComputePSOHitches),
                PSO.PreviouslyPrecachedPSOHitches-Baseline.PreviouslyPrecachedPSOHitches);
        }
        *this={};
        Start=Previous=Now;
        Baseline=PipelineStateCache::GetPSORuntimeCreationStats();
        LastSlow=Baseline.GraphicsPSOHitches+Baseline.ComputePSOHitches;
        if(NextPhase)
            UE_LOG(LogTemp,Display,TEXT("JX_PHASE_CACHE song=%d phase=%d precache=%d pending=%u slowAtEntry=%u"),
                Track,NextPhase,PipelineStateCache::IsPSOPrecachingEnabled(),
                PipelineStateCache::NumActivePrecacheRequests(),LastSlow);
        Song=Track; Hard=Mode; Phase=NextPhase;
    }
};

struct FJXFrameWindow
{
    double Previous=0.,Duration=0.;
    int32 Total=0,Ms[1002]={},Late=0;
    double Game=0.,Render=0.,RHI=0.,Draws=0.,Primitives=0.;
    int32 Over20=0,Over33=0,Over72Budget=0;
    double Longest=0.;
    int32 Quantile(int32 P)const
    {
        int32 N=0;
        for(int32 I=0;I<1002;++I)if((N+=Ms[I])*100>=Total*P)return I;
        return 1001;
    }
    void Observe(int32 Song,bool Hard,int32 State)
    {
        const double Now=FPlatformTime::Seconds(),Dt=Now-Previous;
        Previous=Now;
        if(Dt<=0. || Dt>1.)return;
        ++Ms[FMath::Min(1001,FMath::CeilToInt(Dt*1000.))];
        Duration+=Dt;
        Late+=int32(Dt>1./60.);
        Over72Budget+=int32(Dt>1./72.);
        Longest=FMath::Max(Longest,Dt);
        Game+=FPlatformTime::ToMilliseconds64(GGameThreadTime);
        Render+=FPlatformTime::ToMilliseconds64(GRenderThreadTime);
        RHI+=FPlatformTime::ToMilliseconds64(GRHIThreadTime);
        Draws+=GNumDrawCallsRHI[0];
        Primitives+=GNumPrimitivesDrawnRHI[0];
        Over20+=int32(Dt>.020);
        Over33+=int32(Dt>1./30.);
        ++Total;
        if(Duration>=10.)
        {
            UE_LOG(LogTemp,Display,TEXT("JX_FRAME song=%d hard=%d state=%d fps=%.2f p95_ms=%d p99_ms=%d process_mb=%llu"),
                Song,Hard,State,Total/Duration,Quantile(95),Quantile(99),
                static_cast<unsigned long long>(FPlatformMemory::GetStats().UsedPhysical/1048576));
            UE_LOG(LogTemp,Display,TEXT("JX_COST game_ms=%.2f render_ms=%.2f rhi_ms=%.2f over16_67=%d samples=%d"),
                Game/Total,Render/Total,RHI/Total,Late,Total);
            // Some Android RHI builds have no GPU profiler counters. Report
            // only the measured frame timings in that case.
            UE_LOG(LogTemp,Display,TEXT("JX_RENDER over13_89=%d over20=%d over33=%d max_ms=%.2f"),
                Over72Budget,Over20,Over33,Longest*1000.);
            if (Draws>0.)
                UE_LOG(LogTemp,Display,TEXT("JX_GEOMETRY draws=%.1f primitives=%.0f"),Draws/Total,Primitives/Total);
            *this={};
            Previous=Now;
        }
    }
};
}
#endif

#if WITH_JX_PICO_ROOM_SCENE
static bool JXUseUltraTrialSurface()
{
    static const bool Enabled=[]()
    {
        const auto* HMD=GEngine && GEngine->XRSystem.IsValid() ? GEngine->XRSystem->GetHMDDevice() : nullptr;
        const FString Name=HMD ? HMD->GetHMDName().ToString() : FString();
        const FString Model=FAndroidMisc::GetDeviceModel(),Product=FAndroidMisc::GetProductName();
        const bool Test=JXAutoRoom::AllowsTestSurface(FPlatformProcess::GetGameBundleId(),Model,Product,Name);
        UE_LOG(LogTemp,Display,TEXT("JX_ROOM auto policy=%s model=%s product=%s headset=%s"),
            Test?TEXT("ultra_trial"):TEXT("measured_only"),*Model,*Product,*Name);
        return Test;
    }();
    return Enabled;
}

static TAutoConsoleVariable<float> CVarJXRecommendedDensity(
    TEXT("jx.RecommendedDensity"),0.f,TEXT("World floor for adaptive quality only."));
static TAutoConsoleVariable<float> CVarJXSpaceProDensity(
    TEXT("jx.SpaceProDensity"),0.f,TEXT("Adaptive world floor on Space Pro."));
#endif

void AJXWallConcert::SetStagePerformance(bool bCombat)
{
#if WITH_JX_PICO_ROOM_SCENE
    const auto& Device=JXWorldQuality::Device();
    const int32 Quality=WristUI ? WristUI->PictureQuality : JXWorldQuality::ResolveQuality(Device.bSpacePro,INDEX_NONE);
    if (bStagePerformanceRequested!=bCombat || AppliedQuality!=Quality)
    {
        auto& Manager=IConsoleManager::Get();
        auto* TargetVar=Manager.FindConsoleVariable(TEXT("xr.SecondaryScreenPercentage.HMDRenderTarget"));
        auto* FoveationVar=Manager.FindConsoleVariable(TEXT("xr.PICO.FBFoveationLevel"));
        auto* AnisoVar=Manager.FindConsoleVariable(TEXT("r.MaxAnisotropy"));
        // Capture the startup profile once, before any wrist override, including across map loads.
        static const float BaseTarget=TargetVar ? TargetVar->GetFloat() : 100.f;
        static const int32 BaseFoveation=FoveationVar ? FoveationVar->GetInt() : 0;
        static const int32 BaseAniso=AnisoVar ? AnisoVar->GetInt() : 2;
        const auto Policy=JXWorldQuality::Resolve(Device.bSpacePro,Device.bTrialUltra,Quality,bCombat,
            BaseTarget,CVarJXRecommendedDensity.GetValueOnGameThread(),CVarJXSpaceProDensity.GetValueOnGameThread(),
            BaseFoveation,BaseAniso);
        if(Device.bSpacePro || Device.bTrialUltra)
        {
            if(TargetVar && TargetVar->GetFloat()!=Policy.Target)TargetVar->Set(Policy.Target,ECVF_SetByCode);
            if(FoveationVar && FoveationVar->GetInt()!=Policy.Foveation)FoveationVar->Set(Policy.Foveation,ECVF_SetByCode);
            if(AnisoVar && AnisoVar->GetInt()!=Policy.Aniso)AnisoVar->Set(Policy.Aniso,ECVF_SetByCode);
        }
        if(auto* PixelScale=IConsoleManager::Get().FindConsoleVariable(TEXT("r.PICO.DynamicResolution.PixelDensity")))
            PixelScale->Set(Policy.Density,ECVF_SetByCode);
        if(auto* FloorVar=IConsoleManager::Get().FindConsoleVariable(TEXT("r.PICO.DynamicResolution.WorldFloor")))
            FloorVar->Set(Policy.Floor,ECVF_SetByCode);
        if(auto* SR=IConsoleManager::Get().FindConsoleVariable(TEXT("r.Mobile.PICO.EnableSuperResolution")))
            SR->Set(Policy.bSuper?1:0,ECVF_SetByCode);
        AppliedQuality=Quality;
        UE_LOG(LogTemp,Display,TEXT("JX_QUALITY applied=%d combat=%d override=%.2f super=%d floor=%.2f hmd=%s target=%.1f foveation=%d aniso=%d pro=%d ultraTrial=%d"),
            Quality,bCombat,Policy.Density,Policy.bSuper,Policy.Floor,*Device.Name,TargetVar ? TargetVar->GetFloat() : 0.f,
            FoveationVar ? FoveationVar->GetInt() : -1,AnisoVar ? AnisoVar->GetInt() : -1,Device.bSpacePro,Device.bTrialUltra);
    }
    if(bStagePerformanceRequested==bCombat) return;
    bStagePerformanceRequested = bCombat;
    // The runtime retains thermal control. Never use the short-lived boost level.
    const auto Level = bCombat ? EPerfSettingsLevelPICO::SustainedHigh : EPerfSettingsLevelPICO::SustainedLow;
    const bool CPU = UHMDFunctionLibraryPICO::SetPerformanceSettingsPICO(EPerfSettingsDomainPICO::CPU, Level);
    const bool GPU = UHMDFunctionLibraryPICO::SetPerformanceSettingsPICO(EPerfSettingsDomainPICO::GPU, Level);
    UE_LOG(LogTemp, Display, TEXT("JX_PERF_REQUEST combat=%d cpuAccepted=%d gpuAccepted=%d"), bCombat, CPU, GPU);
#endif
}

void AJXWallConcert::UpdateXRRoom()
{
    if(!Room)return;
#if !UE_BUILD_SHIPPING
    static FJXPhaseWindow PhaseWindow;
    const int32 PhaseId=State==EState::Playing ? (IsBreachBossCombatOpen()?2:1) : 0;
    PhaseWindow.Observe(Song,bPulseHard,PhaseId,Playhead);
    UpdateCityProbe(PhaseId);
    static FJXActiveCPU ActiveCPU;
    ActiveCPU.Observe(Song,int32(State),PhaseId);
    static FJXFrameWindow Window;
    Window.Observe(Song,bPulseHard,int32(State));
#endif
    const bool Available=JXOpenXR::HasPassthrough();
    if(Available!=bMobileCamera)
    {
        bMobileCamera=Available;
        JXOpenXR::ShowPassthrough(Available);
    }
    Room->UpdateMobileRoom(Available);
#if WITH_JX_PICO_ROOM_SCENE
    if(!GetGameInstance() || !GEngine || !GEngine->XRSystem.IsValid())return;
    SetStagePerformance(State==EState::Playing || State==EState::Practice ||
        State==EState::Loading || State==EState::Preroll);
    auto* Source=GetGameInstance()->GetSubsystem<UJXPicoSceneSource>();
    if(!Source)return;
    const bool Hub=bWaitingForWall || State==EState::Custom ||
        (State==EState::Songs && !IsOpeningPlaying());
    auto* XR=GEngine->XRSystem.Get();
    const bool Tracking=XR->HasValidTrackingPosition();
    const uint32 Revision=JXOpenXR::GetRoomOriginRevision();
    // Keep live measurements through gate closure. Never open the PICO room
    // editor; OS spatial-data permission is handled independently.
    Source->Update(Hub,Tracking,Revision,false);
    if(!Hub)return;
    const bool Ready=Tracking && (!FApp::UseVRFocus() || FApp::HasVRFocus());
    if(!Ready)
    {
        LastWallRevision=MAX_uint64;
        NextWallProbe=0.;
        return;
    }
    if(bWaitingForWall)
    {
        const bool NewFrame=!StartPanelPose.IsSet() || StartPanelRevision!=Revision;
        CaptureStartPanel();
        if(!StartPanelPose.IsSet())return;
        if((Available || JXUseUltraTrialSurface()) && (NewFrame || LastWallRevision!=Source->GetSnapshotRevision() ||
            (Available && NextWallProbe<=0. && !Source->IsBusy()) || JXUseUltraTrialSurface()))
        {
            LastWallRevision=Source->GetSnapshotRevision();
            CompleteRoomEntry();
            if(!bWaitingForWall)return;
        }
    }
    // Start a mesh pass during stage selection, then alternate with fresh
    // automatic plane/scene queries while awaiting a forward intersection.
    // Stop asking providers for data as soon as the stage has been locked.
    const double Now=FPlatformTime::Seconds();
    if(!Available || JXUseUltraTrialSurface() || Source->IsBusy() || Now<NextWallProbe ||
        (!bWaitingForWall && (State!=EState::Custom || !bNextProbeIsMesh)))return;
    const bool MeshFirst=bNextProbeIsMesh;
    bool Started=MeshFirst ? Source->RequestWallMesh() : Source->RequestRefresh();
    if(!Started)Started=MeshFirst ? Source->RequestRefresh() : Source->RequestWallMesh();
    bNextProbeIsMesh=!MeshFirst;
    NextWallProbe=Now+(Started?2.:4.);
    UE_LOG(LogTemp,Display,TEXT("JX_ROOM auto probe meshFirst=%d started=%d queued=%d"),
        int32(MeshFirst),int32(Started),int32(bStartOnWall));
#endif
}
#endif

bool AJXWallConcert::RoundOriginValid() const
{
#if PLATFORM_ANDROID
    return !bWaitingForWall && LockedFront.IsSet() && Room && Room->MeasuredFaces &&
        (bMobileCamera
#if WITH_JX_PICO_ROOM_SCENE
        || JXUseUltraTrialSurface()
#endif
        ) && LockedOriginRevision==JXOpenXR::GetRoomOriginRevision() &&
        GEngine && GEngine->XRSystem.IsValid() && GEngine->XRSystem->HasValidTrackingPosition();
#else
    return !bWaitingForWall;
#endif
}

bool AJXWallConcert::QueueRoomEntry(bool bLesson)
{
    if(bWaitingForWall && bStartOnWall)return true;
    if((State==EState::Rules || LockedFront.IsSet()) && RoundOriginValid())return false;
    if(!bWaitingForWall)
    {
        CaptureStartPanel(true);
        if(LockRoundFront())return false;
    }
    bStartOnWall=true;
    bWallPractice=bLesson;
    UE_LOG(LogTemp,Display,TEXT("JX_ROOM auto queued lesson=%d"),int32(bLesson));
    return true;
}

void AJXWallConcert::CompleteRoomEntry()
{
    if(!bWaitingForWall)return;
    const bool Enter=bStartOnWall;
    const bool Lesson=bWallPractice;
    if(State!=EState::Rules && !(Lesson && State==EState::Songs))
    {
        ResetStartPanel();
        return;
    }
    if(!LockRoundFront() || !Enter)return;
    UE_LOG(LogTemp,Display,TEXT("JX_ROOM auto resume lesson=%d"),int32(Lesson));
    if(Lesson)BeginPractice();
    else Start();
}

bool AJXWallConcert::LockRoundFront()
{
#if !PLATFORM_ANDROID
    if(!FParse::Param(FCommandLine::Get(),TEXT("JXMeasuredRoomPreview")))
    {
        ResetStartPanel();
        return true;
    }
#endif
    auto* PC=GetWorld()->GetFirstPlayerController();
    const auto Fail=[this](const TCHAR* Reason)
    {
        if(!bWaitingForWall)
            UE_LOG(LogTemp,Display,TEXT("JX_FRONT background=%s"),Reason);
        bWaitingForWall=true;
        return false;
    };
    if(!Room || !PC)return Fail(TEXT("no_view"));
    CaptureStartPanel();
    if(!StartPanelPose.IsSet())return Fail(TEXT("no_start_pose"));
#if PLATFORM_ANDROID
    if(StartPanelRevision!=JXOpenXR::GetRoomOriginRevision() || (FApp::UseVRFocus() && !FApp::HasVRFocus()))
        return Fail(TEXT("origin_changed"));
#endif
    const FVector Eye=StartPanelPose->GetLocation();
    const FRotator View=StartPanelPose->Rotator();
    if(Eye.ContainsNaN() || View.ContainsNaN())return Fail(TEXT("invalid_view"));
    const FVector Ray=FRotator(0.,View.Yaw,0.).Vector();
    double TrackingFloor=0.;
    bool AllowTest=false;
    TArray<JXRoundFront::FWallPlane> Planes;
#if PLATFORM_ANDROID && WITH_JX_PICO_ROOM_SCENE
    auto* XR=GEngine?GEngine->XRSystem.Get():nullptr;
    auto* Source=GetGameInstance()?GetGameInstance()->GetSubsystem<UJXPicoSceneSource>():nullptr;
    AllowTest=JXUseUltraTrialSurface();
    if(!XR || !XR->HasValidTrackingPosition() || ((!Source || !bMobileCamera) && !AllowTest))
        return Fail(TEXT("tracking_or_passthrough"));
    const auto TrackingSpace=XR->GetTrackingToWorldTransform();
    const double Scale=XR->GetWorldToMetersScale();
    if(TrackingSpace.ContainsNaN() || !FMath::IsFinite(Scale) || Scale<=0.)return Fail(TEXT("tracking_scale"));
    TrackingFloor=TrackingSpace.GetLocation().Z;
    if(Source)
    {
        LastWallRevision=Source->GetSnapshotRevision();
        for(const auto& S:Source->GetSamples())
        {
            if(!S.bWall)continue;
            Planes.Add(JXRoundFront::FWallPlane{TrackingSpace.TransformPosition(S.CenterMeters*Scale),
                TrackingSpace.TransformVectorNoScale(S.Rotation.GetAxisX()).GetSafeNormal2D(),
                S.SizeMeters.X*Scale,S.SizeMeters.Z*Scale,S.bLivePlane});
        }
    }
#elif WITH_EDITOR && !PLATFORM_ANDROID
    AllowTest=FParse::Param(FCommandLine::Get(),TEXT("JXUltraTrialPreview"));
    const bool Deferred=FParse::Param(FCommandLine::Get(),TEXT("JXDeferredWallPreview"));
    if(Deferred && SimulatedWallReadyAt==0.)SimulatedWallReadyAt=FPlatformTime::Seconds()+5.;
    if(!FParse::Param(FCommandLine::Get(),TEXT("JXNoWallPreview")) &&
        (!Deferred || FPlatformTime::Seconds()>=SimulatedWallReadyAt))
    {
        const FVector N=FRotator(0.,18.,0.).Vector();
        Planes.Add(JXRoundFront::FWallPlane{N*235.+FVector::UpVector*131.,FVector::UpVector^N,456.,262.});
    }
#endif
    JXRoundFront::FHit Hit;
    for(const auto& P:Planes)
    {
        const TCHAR* Result=Hit.Consider(Eye,Ray,P.Center,P.Along,P.Width,P.Height,P.Live);
        UE_LOG(LogTemp,Display,TEXT("JX_ROOM plane center=%s axis=%s width=%.1f height=%.1f live=%d result=%s"),
            *P.Center.ToString(),*P.Along.ToString(),P.Width,P.Height,int32(P.Live),Result);
    }
    const bool Test=JXAutoRoom::TestSurface(Eye,Ray,TrackingFloor,AllowTest,Planes,Hit);
    if(!JXAutoRoom::CoversFront(Hit))return Fail(Planes.IsEmpty()?TEXT("no_wall"):TEXT("no_forward_wall"));
    const auto Fit=JXRoundFront::Fit(Hit,Planes,TrackingFloor);
    if(Fit.Height<100. || Fit.Height>700.)return Fail(TEXT("floor_mismatch"));
    const double MinZ=FMath::Max(0.,Fit.Height-Hit.Height);
    Room->bTrialEnclosure=Test;
    Room->BreakEyeCm=Eye.Z-Fit.Floor.Z;
    Room->MeasuredFaces=Fit.Walls;
    const bool Changed=!FMath::IsNearlyEqual(Room->MeasuredBottom,MinZ,.01) || !Room->GetForwardVector().Equals(Hit.Forward,.0001) ||
        !Room->GetComponentLocation().Equals(Fit.Floor,.01) ||
        !Room->HalfSizeCm.Equals(Fit.Half,.01) || !FMath::IsNearlyEqual(double(Room->HeightCm),Fit.Height,.01);
    if(Changed)
    {
        PreloadRiftStage(INDEX_NONE);
        SetActorLocationAndRotation(Fit.Floor,Hit.Forward.Rotation());
        Room->MeasuredBottom=MinZ;
        Room->HalfSizeCm=Fit.Half;
        Room->HeightCm=float(Fit.Height);
        Room->RebuildRoom();
#if PLATFORM_ANDROID
        Room->UpdateMobileRoom(bMobileCamera);
#endif
    }
    // Check the very mesh used for fracture and projectile sweeps, rather
    // than only logging the desired actor rotation.
    const float MidHeight=float((Hit.Center.Z-TrackingFloor)/Fit.Height);
    const double Error=FVector::Dist(Hit.Center,Room->GetWallImpact(0,0.f,MidHeight));
    if(Error>.5 || !Room->GetForwardVector().Equals(Hit.Forward,.001))return Fail(TEXT("fit_error"));
    LockedFront=FTransform(Ray.Rotation(),Eye);
    ResetStartPanel();
#if PLATFORM_ANDROID
    LockedOriginRevision=JXOpenXR::GetRoomOriginRevision();
#endif
    UE_LOG(LogTemp,Display,TEXT("JX_FRONT source=%s walls=%d mask=%d yaw=%.2f front=%.2f wallYaw=%.2f depthCm=%.1f edgeDeg=%.2f fitErrorCm=%.3f eye=%s floor=%s"),
        Test?TEXT("ultra_trial"):(Hit.Live?TEXT("live_wall"):TEXT("wall")),
        Planes.Num(),int32(Fit.Walls),View.Yaw,StageFrame().Rotator().Yaw,Room->GetComponentRotation().Yaw,
        Hit.Depth,Hit.OffAxis,Error,*Eye.ToString(),*Fit.Floor.ToString());
    return true;
}
