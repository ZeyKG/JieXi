#include "JXCityProbe.h"
#if PLATFORM_ANDROID && !UE_BUILD_SHIPPING
#include "JXWallConcert.h"
#include "Components/LocalLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/Level.h"
#include "HAL/IConsoleManager.h"
#include "RenderTimer.h"
#include "RHIStats.h"
#include <time.h>

namespace JXCityProbe
{
    static TAutoConsoleVariable<int32> Requested(TEXT("jx.CityAB"),0,
        TEXT("Simulated city boss only. 0 normal, 1 water film, 2 car particles, 3 skyline, 4 local lights, 5 distant pose, 11/12 paired runs."));
    static FJXCityProbe* Current=nullptr;
    static double ThreadSeconds()
    {
        timespec T{};
        clock_gettime(CLOCK_THREAD_CPUTIME_ID,&T);
        return double(T.tv_sec)+double(T.tv_nsec)*1.e-9;
    }
}

// This is opt-in instrumentation only. Do not save actor changes, or alter the
// audio cursor, gameplay time, collision, hand tracking, score or user history.
struct FJXCityProbe
{
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<USkeletalMeshComponent> Mage;
    TArray<TWeakObjectPtr<USceneComponent>> Skyline,Lights,Changed;
    float OldInterval=0.f;
    int32 Test=0,Window=-1,Arm=0,Factor=0,Water=0,Particles=0,Frames=0,Slow=0;
    double Start=0.,CPU=0.,Render=0.,RHI=0.,Prev=0.,Worst=0.;
    bool bCounting=false,bSlowed=false;
    static constexpr double Origin=133.,Span=3.;
    void Begin(ULevel& Level, USkeletalMeshComponent* Body,int32 Request)
    {
        Test=Request;
        World=Level.GetWorld();
        Mage=Body;
        for(AActor* Actor:Level.Actors)
        {
            if(!IsValid(Actor) || Actor->IsHidden()) continue;
            for(auto* C:TInlineComponentArray<UStaticMeshComponent*>(Actor))
            {
                if(!C->IsRegistered() || !C->IsVisible() || !C->GetStaticMesh()) continue;
                const FString Name=C->GetStaticMesh()->GetName();
                if(Name.StartsWith(TEXT("SM_B")) && Name.EndsWith(TEXT("_Tower")))
                    Skyline.Add(C);
            }
            for(auto* C:TInlineComponentArray<ULocalLightComponent*>(Actor))
                if(C->IsRegistered() && C->IsVisible() && C->Intensity>0.f && C->Mobility==EComponentMobility::Movable)
                    Lights.Add(C);
        }
        JXCityProbe::Current=this;
        UE_LOG(LogTemp,Display,TEXT("JX_AB begin test=%d towers=%d lights=%d mage=%d"),Test,Skyline.Num(),Lights.Num(),Mage.IsValid());
    }
    void Restore()
    {
        for(const auto& Entry:Changed) if(auto* C=Entry.Get()) C->SetVisibility(true,false);
        Changed.Reset();
        if(bSlowed && Mage.IsValid()) Mage->SetComponentTickInterval(OldInterval);
        bSlowed=false;
        Arm=0;
    }
    void Switch(int32 Index)
    {
        Restore();
        Window=Index;
        // Four visits per factor, two early and two late interventions.
        // Water windows include the dense guard passages. Pair entries by
        // index across runs, never compare dissimilar parts of the song.
        static constexpr int32 Order[]={3,4,5,1,2,5,4,2,1,3,2,1,5,4,1,2,3,5,4,3};
        Factor=Order[Index];
        if(Test<=5) Arm=Factor=Test;
        else if((Index%2)==Test-11) Arm=Factor;
        if(Arm==3 || Arm==4)
        {
            for(const auto& Entry:(Arm==3?Skyline:Lights))
                if(auto* C=Entry.Get(); C && C->IsVisible())
                {
                    Changed.Add(C);
                    C->SetVisibility(false,false);
                }
        }
        bCounting=false;
        Render=RHI=Worst=0.;
        Frames=Slow=Water=Particles=0;
    }
    void Flush(double Now)
    {
        if(!bCounting || Frames<1) return;
        UE_LOG(LogTemp,Display,TEXT("JX_AB result test=%d window=%d factor=%d arm=%d n=%d wall_ms=%.3f cpu_ms=%.3f render_ms=%.3f rhi_ms=%.3f over33=%d peak=%.2f water=%d particles=%d changed=%d slowPose=%d"),
            Test,Window,Factor,Arm,Frames,(Now-Start)*1000.,(JXCityProbe::ThreadSeconds()-CPU)*1000./Frames,
            Render/Frames,RHI/Frames,Slow,Worst,Water,Particles,Changed.Num(),int32(bSlowed));
        bCounting=false;
    }
    void Observe(double T,const FVector& Viewer)
    {
        if(T<Origin || T>=Origin+20.*Span) return;
        const int32 Next=FMath::FloorToInt((T-Origin)/Span);
        const double Now=FPlatformTime::Seconds();
        if(Next!=Window){ Flush(Now); Switch(Next); }
        if(Arm==5 && Mage.IsValid())
        {
            auto* C=Mage.Get();
            const bool bFar=FVector::DistSquared(C->Bounds.Origin,Viewer)>FMath::Square(800.);
            if(bFar!=bSlowed)
            {
                if(bFar) OldInterval=C->GetComponentTickInterval();
                C->SetComponentTickInterval(bFar?1.f/24.f:OldInterval);
                bSlowed=bFar;
            }
        }
        // Ignore transition frames, the render queue and visibility updates.
        if(T<Origin+Span*Window+.55) return;
        if(!bCounting)
        {
            Start=Prev=Now;
            CPU=JXCityProbe::ThreadSeconds();
            bCounting=true;
            return;
        }
        const double Dt=Now-Prev;
        Prev=Now;
        Worst=FMath::Max(Worst,Dt*1000.);
        ++Frames;
        Slow+=int32(Dt>1./30.);
        Render+=FPlatformTime::ToMilliseconds64(GRenderThreadTime);
        RHI+=FPlatformTime::ToMilliseconds64(GRHIThreadTime);
    }
};

bool JXCityProbe::SuppressWater(const UWorld* World)
{
    if(!Current || Current->World.Get()!=World) return false;
    if(Current->bCounting) ++Current->Water;
    return Current->Arm==1;
}

bool JXCityProbe::SuppressCarParticles(const UWorld* World)
{
    if(!Current || Current->World.Get()!=World) return false;
    if(Current->bCounting) ++Current->Particles;
    return Current->Arm==2;
}

void AJXWallConcert::EndCityProbe()
{
    if(!CityProbe) return;
    CityProbe->Flush(FPlatformTime::Seconds());
    CityProbe->Restore();
    if(JXCityProbe::Current==CityProbe.Get()) JXCityProbe::Current=nullptr;
    UE_LOG(LogTemp,Display,TEXT("JX_AB restored run=%u time=%.3f"),PlaybackRun,Playhead);
    CityProbe.Reset();
}

void AJXWallConcert::UpdateCityProbe(int32 Phase)
{
    const int32 Request=JXCityProbe::Requested.GetValueOnGameThread();
    if(Phase!=2 || !bSimulatedRun || Song!=0 || Playhead<132. || Playhead>=193. ||
        !((Request>=1 && Request<=5) || Request==11 || Request==12))
    {
        EndCityProbe();
        return;
    }
    if(CityProbe && CityProbe->Test!=Request) EndCityProbe();
    if(!CityProbe)
    {
        if(JXCityProbe::Current || !Stream || !Stream->GetLoadedLevel()) return;
        CityProbe=MakeShared<FJXCityProbe>();
        CityProbe->Begin(*Stream->GetLoadedLevel(),CityMageBody.Get(),Request);
    }
    CityProbe->Observe(Playhead,StandingOrigin);
}
#endif

