#include "JXWallConcert.h"
#if PLATFORM_ANDROID
#include "JXFractureRoom.h"
#include "JXOpenXR.h"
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
static TAutoConsoleVariable<float> CVarJXRecommendedDensity(
    TEXT("jx.RecommendedDensity"),0.f,TEXT("World floor for adaptive quality only."));
static TAutoConsoleVariable<float> CVarJXSpaceProDensity(
    TEXT("jx.SpaceProDensity"),0.f,TEXT("Adaptive world floor on Space Pro."));
#endif

void AJXWallConcert::SetStagePerformance(bool bCombat)
{
#if WITH_JX_PICO_ROOM_SCENE
    const int32 Quality=WristUI ? WristUI->PictureQuality : 1;
    if (bStagePerformanceRequested!=bCombat || AppliedQuality!=Quality)
    {
        // Zero hands control back to the PICO adaptive scaler, as in the
        // competition build. Only the world viewport is scaled, never the cue quad.
        const float Density=!bCombat || Quality==2 ? 1.f : Quality==0 ? .60f : 0.f;
        if(auto* PixelScale=IConsoleManager::Get().FindConsoleVariable(TEXT("r.PICO.DynamicResolution.PixelDensity")))
            PixelScale->Set(Density,ECVF_SetByCode);
        const auto* HMD=GEngine && GEngine->XRSystem.IsValid() ? GEngine->XRSystem->GetHMDDevice() : nullptr;
        const FString Device=HMD ? HMD->GetHMDName().ToString() : FString();
        // Match the PICO SDK profile name as well as the product name.
        const bool bSpacePro=Device.Equals(TEXT("swan"),ESearchCase::IgnoreCase) ||
            Device.Contains(TEXT("Space Pro")) || Device.Contains(TEXT("SpacePro"));
        const float WorldFloor=bCombat && Quality==1 ? FMath::Clamp(
            bSpacePro ? CVarJXSpaceProDensity.GetValueOnGameThread() : CVarJXRecommendedDensity.GetValueOnGameThread(),
            0.f,1.f) : 0.f;
        if(auto* FloorVar=IConsoleManager::Get().FindConsoleVariable(TEXT("r.PICO.DynamicResolution.WorldFloor")))
            FloorVar->Set(WorldFloor,ECVF_SetByCode);
        const bool SuperResolution=bCombat && (Quality==2 || WorldFloor>0.f);
        if(auto* SR=IConsoleManager::Get().FindConsoleVariable(TEXT("r.Mobile.PICO.EnableSuperResolution")))
            SR->Set(SuperResolution?1:0,ECVF_SetByCode);
        AppliedQuality=Quality;
        UE_LOG(LogTemp,Display,TEXT("JX_QUALITY applied=%d combat=%d override=%.2f super=%d floor=%.2f hmd=%s"),
            Quality,bCombat,Density,SuperResolution,WorldFloor,*Device);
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
    const bool Hub=State==EState::Songs && !IsOpeningPlaying() && !WristCapturesInput() &&
        (!RiftSelect || !RiftSelect->Closing());
    const bool Tracking=GEngine->XRSystem->HasValidTrackingPosition();
    Source->Update(Hub,Tracking,JXOpenXR::GetRoomOriginRevision());
    if(!Hub || !Tracking || Source->GetSnapshotRevision()==MobileRoomRevision)return;
    MobileRoomRevision=Source->GetSnapshotRevision();
    const auto& Samples=Source->GetSamples();
    const FJXPicoRoomSample* Longest=nullptr;
    for(const auto& S:Samples)
        if(S.bWall && S.SizeMeters.Z>=1.9 && (!Longest || S.SizeMeters.X>Longest->SizeMeters.X))Longest=&S;
    if(!Longest)return;
    // Accept only four enclosing planes. Furniture and partial scans must not resize gameplay.
    const FRotator Yaw(0.,Longest->Rotation.Rotator().Yaw,0.);
    FVector2D Low(-100.,-100.),High(100.,100.);
    double Height=Longest->SizeMeters.Z;
    for(const auto& S:Samples)
    {
        if(!S.bWall || S.SizeMeters.Z<1.9 || S.SizeMeters.X<1.)continue;
        const FVector Axis=Yaw.UnrotateVector(S.Rotation.GetAxisX());
        const int32 Dim=FMath::Abs(Axis.X)>.98?1:FMath::Abs(Axis.Y)>.98?0:INDEX_NONE;
        if(Dim==INDEX_NONE)continue;
        const double D=Yaw.UnrotateVector(S.CenterMeters)[Dim];
        if(D>0.)High[Dim]=FMath::Min(High[Dim],D);
        if(D<0.)Low[Dim]=FMath::Max(Low[Dim],D);
        Height=FMath::Min(Height,S.SizeMeters.Z);
    }
    const FVector2D Half=(High-Low)*50.;
    if(Half.GetMax()>650. || Half.GetMin()<100. || Height>6.)return;
    const auto Origin=GEngine->XRSystem->GetTrackingToWorldTransform();
    const FVector Center=Origin.TransformPosition(Yaw.RotateVector(FVector((Low+High)*50.,0.)));
    if(SetMeasuredRoom(Center,float(Yaw.Yaw+Origin.Rotator().Yaw),Half,float(Height*100.)))
    {
        Room->UpdateMobileRoom(Available);
        UE_LOG(LogTemp,Display,TEXT("JX_MOBILE measured room half=%s height=%.2f"),*Half.ToString(),Height);
    }
#endif
}
#endif
