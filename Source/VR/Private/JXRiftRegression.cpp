#include "JXWallConcert.h"

#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "JXRiftSelect.h"
#include "JXOpeningSession.h"
#include "JXWallAudio.h"
#include "Sound/SoundGenerator.h"
#include "AudioMixerBlueprintLibrary.h"
#include "JXFractureRoom.h"
#include "AssetCompilingManager.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace
{
FAutoConsoleCommand CheckRiftHands(TEXT("JX.RiftHands.Check"),TEXT("Check simulated hand strokes and room-space head poses."),
    FConsoleCommandDelegate::CreateLambda([]()
    {
        int32 Pass=0;
        for(double Hz : {30.,72.,90.,120.})
        {
            for(int32 Kind=0; Kind<6; ++Kind)
            {
                FJXFilmSwipe Gesture;
                bool Triggered=false;
                for(int32 I=0; I<=FMath::RoundToInt(Hz*.4); ++I)
                {
                    const double T=I/Hz;
                    const double Y=Kind==1?60.*T:Kind==2?-12.*T:-60.*T;
                    if(Kind==3 && T>=.15 && T<=.30)continue;
                    const FVector P(40.,Y,132.+(Kind==4?T*100.:0.));
                    const FVector Axis=Kind==5?-FVector::RightVector:FVector::RightVector;
                    Triggered|=Gesture.Sample(P,Axis,T,100.);
                }
                Pass+=int32(Triggered==(Kind==0));
            }
        }
        FJXRiftLayout Layout;
        FTransform Frame;
        const FTransform Room(FRotator(0,53,0),FVector(572.,-220.,6.));
        const FVector Eye=Room.TransformPosition(FVector(62.,-23.,147.));
        for(double Yaw : {-157.,-55.,12.,86.})
            for(double Pitch : {-22.,0.,18.})
            {
                const FVector Direction=FRotator(Pitch,Yaw,0.).Vector();
                const FVector Lifted=FRotator(Pitch+FJXRiftLayout::TrackedLiftDeg,Yaw,0.).Vector();
                if(Layout.AnchorAtEye(Room,Eye,Direction,Frame) &&
                    (Frame.TransformPosition(Layout.Core*Layout.Scale)-Eye).GetSafeNormal().Dot(Lifted)>.99999 &&
                    Frame.GetUnitAxis(EAxis::X).Equals(Direction.GetSafeNormal2D(),.0001))++Pass;
            }
        UE_LOG(LogTemp,Display,TEXT("JX_RIFT_HANDS simulated checks=%d/36"),Pass);
    }));
}

// Isolated desktop regression. Use -game -Unattended -JXRiftQA -JXRiftWav=<absolute WAV>
// and a dedicated -UserDir. -JXRiftVisual checks the menu and transition without loading stages.
// -JXRiftVariations adds seven random layouts. -JXRiftMovie records 30 Hz game frames
// and the game's mixer output with -UseFixedTimeStep -FPS=30 -DeterministicAudio.
struct FJXRiftRegression
{
    using EState = AJXWallConcert::EState;
    enum class EStep { Warmup, Sweep, Variation, Approach, Focus, Turn, Surge, Destination, Breach, Back,
        NextLayout, ConfirmImport, BreakFront, Done };
    static constexpr int32 Route[] = {3,1,0,2};
    static constexpr int32 Order[] = {1,0,4,2,3};
    static constexpr int32 Seeds[] = {304,301,302,303,305,306,307};
    static constexpr int32 Stops[] = {12,28,33,38,42,51,60,68,75,85,90,96,109,115,120,135,60,0,120,119,59,120};
    EStep Step = EStep::Warmup;
    int32 Stage=0, Stop=0, Variant=0, Pulse=0, Movie=0, Mark=0;
    double At=0., Started=FPlatformTime::Seconds();
    const FString Output = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) / TEXT("RiftProof");
    bool bVisual = FParse::Param(FCommandLine::Get(),TEXT("JXRiftVisual"));
    bool bVariations = FParse::Param(FCommandLine::Get(),TEXT("JXRiftVariations"));
    bool bMovie = FParse::Param(FCommandLine::Get(),TEXT("JXRiftMovie"));
    bool bSilent = false;
    bool bEyeConfigured = false;
    FString Map;
    TArray<FString> Proof;
    FVector Original[FJXRiftSurface::GateCount];
    // Use an isolated voice and a constant stereo signal. Odd-sized blocks
    // straddle channel pairs deliberately, including the last ramp frame.
    bool CheckEnvelope()
    {
        auto Data=MakeShared<FJXWallTrack,ESPMode::ThreadSafe>();
        Data->Channels=2;
        Data->Rate=48000;
        const int32 FinishFrame=Data->Rate*6;
        Data->PCM.Init(16384,(FinishFrame+3)*Data->Channels);
        UJXWallWave* TestWave=NewObject<UJXWallWave>();
        TestWave->Init(Data,false,AJXWallConcert::RiftFadeSeconds);
        FSoundGeneratorInitParams Params{};
        auto Voice=TestWave->CreateSoundGenerator(Params);
        float Block[1021];
        int32 Cursor=0;
        while (!Voice->IsFinished())
        {
            const int32 Count=Voice->OnGenerateAudio(Block,UE_ARRAY_COUNT(Block));
            if (Count<=0) return false;
            for (int32 J=0; J<Count; ++J,++Cursor)
            {
                const double T=FMath::Min(1.,double(Cursor/2)/FinishFrame);
                const double Expected=.5*T*T*(3.-2.*T);
                if (!FMath::IsFinite(Block[J]) || FMath::Abs(Block[J]-Expected)>1.e-6) return false;
            }
        }
        UE_LOG(LogTemp,Display,TEXT("JX_RIFT_QA fade OK stereo samples=%d gain=0,0.5,1 times=0,3,6"),Cursor);
        return Cursor==Data->PCM.Num();
    }

    void Capture(FString File)
    {
        if (bMovie) return;
        Proof.Add(Output / (File+TEXT(".png")));
        FScreenshotRequest::RequestScreenshot(Proof.Last(),false,false);
    }
    void Next(EStep S)
    {
        Step=S;
        At=FPlatformTime::Seconds();
        Mark=Movie;
    }
    void Finish(const TCHAR* Error = nullptr)
    {
        if (!Error)
            for (const auto& File:Proof)
                if (IFileManager::Get().FileSize(*File)<1024) { Error=TEXT("missing screenshot"); break; }
        UE_LOG(LogTemp,Display,TEXT("JX_RIFT_QA %s map=%s step=%d route=%d frames=%d captures=%d %s"),
            Error ? TEXT("FAIL") : TEXT("PASS"),*Map,int32(Step),Stage,Movie,Proof.Num(),Error ? Error : TEXT(""));
        Step=EStep::Done;
        FPlatformMisc::RequestExitWithStatus(false,Error ? 1 : 0);
    }
    bool ValidateLayout(const FJXRiftSelect& R)
    {
        for (int32 I=0; I<FJXRiftSurface::GateCount; ++I)
        {
            const auto& G=R.Gates[I];
            if (G.Radius<9.53*R.Layout.Scale || G.Radius>12.48*R.Layout.Scale ||
                G.Center.Z>146.01 || G.Center.Z+G.Radius>R.GateEyeCm+5.1 ||
                G.Center.Z-G.Radius<35. || G.Center.Z+G.Radius>R.Layout.Bounds.Z ||
                G.Center.X-R.MaxForward()>=R.Reach || G.Center.Size2D()<=R.Reach ||
                FMath::Abs(G.Center.Y)+G.Radius>=R.Layout.Bounds.Y) return false;
            if (I>=3)
            {
                const double Yaw=FMath::RadiansToDegrees(FMath::Atan2(G.Center.Y,G.Center.X))*(I==3 ? 1. : -1.);
                if (Yaw<43.49 || Yaw>44.01) return false;
                for (int32 J=0;J<3;++J) if (G.Radius>=R.Gates[J].Radius) return false;
            }
            else if (!FMath::IsNearlyZero(G.Center.Y))
            {
                const double Yaw=FMath::RadiansToDegrees(FMath::Atan2(FMath::Abs(G.Center.Y),G.Center.X));
                if (Yaw<26.49 || Yaw>27.51) return false;
            }
            for (int32 J=0; J<I; ++J)
            {
                const auto& Other=R.Gates[J];
                if (FMath::Abs(G.Radius-Other.Radius)<.5*R.Layout.Scale) return false;
                const FVector Eye(0,0,R.GateEyeCm);
                const FVector A=(G.Center-Eye)/G.Center.X, B=(Other.Center-Eye)/Other.Center.X;
                if ((A-B).Size() < (G.Radius/G.Center.X+Other.Radius/Other.Center.X)*1.07) return false;
            }
        }
        return true;
    }
    void Run(AJXWallConcert& C,APlayerController& PC,APawn& Pawn)
    {
        if (C.IsTitleShowing()) return Finish(TEXT("unexpected title page"));
        if (!C.RiftSelect) return Finish(TEXT("no selector"));
        FJXRiftSelect& R=*C.RiftSelect;
        const int32 Id=bMovie ? 0 : Route[Stage];
        const float Elapsed=bMovie ? (Movie-Mark)/30.f : float(FPlatformTime::Seconds()-At);
        if (bMovie && Step==EStep::Back)
        {
            if (FPlatformTime::Seconds()-At>8.) return Finish(TEXT("audio export timeout"));
            if (FPlatformTime::Seconds()-At>.5 && IFileManager::Get().FileSize(*(Output / TEXT("RoomMix.wav")))>44)
                return Finish();
            return;
        }
        if (bMovie && Step!=EStep::Warmup)
        {
            if (Movie==0) UAudioMixerBlueprintLibrary::StartRecordingOutput(&C,25.f);
            FScreenshotRequest::RequestScreenshot(Output/FString::Printf(TEXT("Frame%05d.png"),Movie++),false,false);
        }
        // OnEndFrame requests capture the next render. Keep each state in
        // place until its image has been taken, including the intact wall.
        if (Step==EStep::ConfirmImport)
        {
            if (FScreenshotRequest::IsScreenshotRequested()) return;
            C.InputKey(EKeys::Enter);
            if (C.State!=EState::Rules) return Finish(TEXT("import guide"));
            return Next(EStep::Destination);
        }
        const auto BreakWall = [&]()
        {
            const FVector Forward=C.RoomFrame.GetUnitAxis(EAxis::X);
            PC.SetControlRotation(Forward.Rotation());
            if (!C.FireShotAt(C.Playhead,Forward)) return Finish(TEXT("punch rejected after prompt"));
            return Next(EStep::Breach);
        };
        if (Step==EStep::BreakFront)
        {
            if (FScreenshotRequest::IsScreenshotRequested()) return;
            return BreakWall();
        }
        if (Step==EStep::Breach)
        {
            if (Elapsed>4.f) return Finish(TEXT("front wall did not break"));
            const bool Open=Id==2 ? C.bPulsePlayerOpened : C.bAstralPlayerOpened;
            if (!Open || Elapsed<(bMovie ? 2.5f : 1.f)) return;
            if (C.Room->GetStruckShardCount()<=0) return Finish(TEXT("no fractured shards"));
            UE_LOG(LogTemp,Display,TEXT("JX_RIFT_QA breach OK song=%d shards=%d"),Id,C.Room->GetStruckShardCount());
            Capture(FString::Printf(TEXT("16_Breach_%d"),Id));
            if (bMovie) UAudioMixerBlueprintLibrary::StopRecordingOutput(&C,EAudioRecordingExportType::WavFile,
                TEXT("RoomMix"),Output);
            return Next(EStep::Back);
        }
        if (Step==EStep::Destination)
        {
            if (R.Active()) return Finish(TEXT("selector leaked"));
            if(C.State==EState::Rules)
            {
                if(C.Wave || C.Song!=Id || !C.bRiftRound)return Finish(TEXT("guide lost selection"));
                C.InputKey(EKeys::Enter);
                if(C.State!=EState::Loading)return Finish(TEXT("guide confirmation"));
                return;
            }
            if (Id==3)
            {
                if (C.State!=EState::CityRewards || C.Wave || C.bRiftRound) return Finish(TEXT("achievement route"));
                if (Elapsed<.55f) return;
                Capture(TEXT("12_Achievements"));
                return Next(EStep::Back);
            }
            if (C.Song!=Id || !C.bRiftRound) return Finish(TEXT("wrong song"));
            if (C.State==EState::Custom && Id<2)
            {
                C.InputKey(EKeys::Enter);
                if (C.State!=EState::Rules) return Finish(TEXT("fixed difficulty guide"));
                return;
            }
            if (C.State==EState::Custom && Id==2)
            {
                if (C.bPulseLibrary) { C.InputKey(EKeys::Five); return; }
                if (C.bAnalyzingPulse || Elapsed<.45f) return;
                if (!C.Track || C.Notes.IsEmpty()) return Finish(TEXT("WAV analysis"));
                Capture(TEXT("21_Import"));
                return Next(EStep::ConfirmImport);
            }
            const double Silence=C.GetWorld()->GetTimeSeconds()-C.RiftRestoredAt;
            if (C.State==EState::Preroll || (C.State==EState::Loading && !C.Wave))
            {
                if (C.Wave || C.Playhead>0. || C.LastPCMTime>0.) return Finish(TEXT("early PCM"));
                if (!bSilent && Silence>.45)
                {
                    Capture(FString::Printf(TEXT("13_Room_%d"),Id));
                    bSilent=true;
                }
                return;
            }
            if (!C.Wave || Silence<3.) return Finish(TEXT("music start"));
            if (C.State==EState::Loading)
            {
                if (C.Playhead>=6.) return Finish(TEXT("stage did not load before breach prompt"));
                return;
            }
            if (C.State!=EState::Playing) return Finish(TEXT("music state"));
            if (C.Playhead<1.25) return;
            if (!bSilent || C.LastPCMTime>=AJXWallConcert::RiftFadeSeconds || C.Misses>0)
                return Finish(TEXT("expected playable fade-in"));
            UE_LOG(LogTemp,Display,TEXT("JX_RIFT_QA music OK song=%d pcm=%.3f silenceObserved=%d"),Id,C.LastPCMTime,bSilent);
            Capture(FString::Printf(TEXT("14_Fading_%d"),Id));
            if (bMovie) return BreakWall();
            return Next(EStep::BreakFront);
        }
        if (Step==EStep::Back)
        {
            if (Elapsed<.33f) return;
            if (C.State!=EState::Songs) { C.InputKey(EKeys::R); return; }
            if (!R.Active() || R.Age<.68f) return;
            if (R.Travel!=(Id==3?120.:0.) || C.Wave || C.bRiftRound || R.Closing()) return Finish(TEXT("return not clean"));
            if (Stage==3) return Finish();
            ++Stage;
            C.TurnRift(120.f);
            bSilent=false;
            return Next(EStep::Approach);
        }
        if (!R.Active() || !R.Weave.Surface)
        {
            if (Step==EStep::Surge)
            {
                if (Pulse<3) return Finish(TEXT("incomplete transition"));
                if (bVisual) return Finish();
                return Next(EStep::Destination);
            }
            if (Step==EStep::Warmup) return;
            return Finish(TEXT("lost selector"));
        }
        const auto& Gate=R.Gates[Id];
        const FVector Eye=R.Frame.TransformPosition(R.LocalEye);
        const FVector Ray=(R.Frame.TransformPosition(Gate.Center)-Eye).GetSafeNormal();
        switch (Step)
        {
        case EStep::Warmup:
        {
            if (!bEyeConfigured)
            {
                bEyeConfigured = true;
                float EyeHeight;
                if (FParse::Value(FCommandLine::Get(),TEXT("JXRiftQAEye="),EyeHeight))
                {
                    if (!FMath::IsWithinInclusive(EyeHeight,105.f,205.f)) return Finish(TEXT("eye height"));
                    C.DesktopEyeHeight=EyeHeight;
                    CastChecked<AJXWallPawn>(&Pawn)->SetEyeHeight(EyeHeight);
                    R.GateEyeCm=EyeHeight;
                    R.Scatter();
                    R.Home(PC);
                }
                return;
            }
            if (R.Age<1.1f || FAssetCompilingManager::Get().GetNumRemainingAssets()>0) return;
            if (FMath::Abs(R.LocalEye.Z-C.DesktopEyeHeight)>1.) return Finish(TEXT("unmatched eye height"));
            if (!CheckEnvelope()) return Finish(TEXT("fade envelope"));
            if (R.Travel!=0. || C.Wave || !R.Weave.Glyphs.IsValid() || R.Weave.Surface->Gesture.X<.99f ||
                !R.Weave.Surface->Vertices.IsEmpty()) return Finish(TEXT("idle"));
            const int32 Initial=R.Weave.Seed;
            const double InitialEye=R.GateEyeCm;
            for (double Height : {105.,120.,135.,154.,180.,205.})
            {
                R.GateEyeCm=Height;
                for (int32 Seed=1; Seed<1025; ++Seed)
                {
                    R.Weave.Seed=Seed;
                    R.Scatter();
                    if (!ValidateLayout(R)) return Finish(TEXT("low or normal eye layout constraints"));
                }
            }
            R.GateEyeCm=InitialEye;
            R.Weave.Seed=Initial;
            R.Scatter();
            for (int32 I=0; I<FJXRiftSurface::GateCount; ++I)
            {
                Original[I]=R.Gates[I].Center;
                UE_LOG(LogTemp,Display,TEXT("JX_RIFT_QA eye=%.1f gate=%d location=%s radius=%.2f"),
                    R.LocalEye.Z,I,*Original[I].ToString(),R.Gates[I].Radius);
            }
            Capture(TEXT("00_Idle"));
            UE_LOG(LogTemp,Display,TEXT("JX_RIFT_QA 1024 layouts OK at each of 6 eye heights"));
            return Next(EStep::Sweep);
        }
        case EStep::Sweep:
        {
            // No ribbon geometry during rotation.
            const int32 Count=R.Weave.Surface->Vertices.Num();
            if (Count!=0) return Finish(TEXT("unexpected child streams"));
            if (bMovie)
            {
                if (Movie<42) return;
                if (R.Travel<120.) C.TurnRift(1.4f);
                if (Movie>165) return Next(EStep::Approach);
                return;
            }
            const int32 Aim=FMath::Min(120,Stops[Stop]);
            if (R.Travel!=Aim)
            {
                C.TurnRift(float(FMath::Clamp(Aim-R.Travel,-2.,2.)));
                At=FPlatformTime::Seconds();
                return;
            }
            if (Elapsed<.15f || R.RevealedTravel<R.Travel) return;
            static constexpr int32 Full[]={42,60,75,96,120}, Begins[]={24,43,60,75,99};
            for (int32 I=0; I<FJXRiftSurface::GateCount; ++I)
            {
                const auto& G=R.Gates[Order[I]];
                const float Target=FMath::Clamp(float(Aim-Begins[I])/(Full[I]-Begins[I]),0.f,1.f);
                // DrawGates clamps to Target. At high frame rates a penultimate
                // frame can be within tolerance but still short of the hard end stop.
                if (G.Growth<Target && Elapsed<2.5f) return;
                if (!FMath::IsNearlyEqual(G.Growth,Target,.0001f)) return Finish(TEXT("formation phase"));
                const auto& Aperture=R.Weave.Surface->Gates[Order[I]];
                if (!FMath::IsNearlyEqual(Aperture.Motion.X,Target,.0001f) ||
                    (Target>=.46f && !FMath::IsNearlyEqual(Aperture.Pose.W,G.Radius,.01f)))
                    return Finish(TEXT("gate reached colour before forming"));
                if (!G.Center.Equals(Original[Order[I]]) || (Aim>=Full[I] && G.Growth<1.f) ||
                    (Aim<=Begins[I] && G.Growth>0.f)) return Finish(TEXT("reveal order or drift"));
                if (Aim>=Full[I]-1)
                {
                    FVector To=R.Frame.TransformPosition(G.Center)-Eye;
                    if (R.Hit(Eye,To)!=Order[I]) return Finish(TEXT("gate missed near end of arc"));
                    if (C.ClickRift(Eye,To) || C.TurnRiftAt(Eye,To,65.f) || R.Closing())
                        return Finish(TEXT("remote turn accepted"));
                }
                else if (G.Growth<.90f && R.Hit(Eye,R.Frame.TransformPosition(G.Center)-Eye)==Order[I])
                    return Finish(TEXT("unformed gate intercepted input"));
            }
            if (Stops[Stop]>120) { C.TurnRift(90.f); if (R.Travel!=120.) return Finish(TEXT("overrun")); }
            if ((Aim==90 || Aim==0) && Count) return Finish(TEXT("surface present between pairs"));
            if ((Aim==60 || Aim==120) && !Count) return Finish(TEXT("main streams missing"));
            UE_LOG(LogTemp,Display,TEXT("JX_RIFT_QA dial=%d phases=%.2f %.2f %.2f %.2f %.2f surface=%d"),
                Aim,R.Gates[1].Growth,R.Gates[0].Growth,R.Gates[4].Growth,R.Gates[2].Growth,R.Gates[3].Growth,Count);
            Capture(FString::Printf(TEXT("01_Dial_%02d_%03d"),Stop,Aim));
            if (++Stop==UE_ARRAY_COUNT(Stops)) return Next(bVariations?EStep::NextLayout:EStep::Approach);
            return Next(EStep::Sweep);
        }
        case EStep::NextLayout:
            if (FScreenshotRequest::IsScreenshotRequested()) return;
            if (Variant==UE_ARRAY_COUNT(Seeds)) return Next(EStep::Approach);
            R.Weave.Seed=Seeds[Variant++];
            R.Scatter();
            return Next(EStep::Variation);
        case EStep::Variation:
            if (Elapsed<.38f || R.RevealedTravel<R.Travel || Gate.Growth<1.f) return;
            if (R.Weave.Seed!=Seeds[Variant-1] || !ValidateLayout(R)) return Finish(TEXT("layout capture"));
            Capture(FString::Printf(TEXT("02_Layout_%d"),R.Weave.Seed));
            return Next(EStep::NextLayout);
        case EStep::Approach:
        {
            if (Gate.Growth<.999f) return;
            if (bMovie)
                PC.SetControlRotation(FMath::RInterpTo(PC.GetControlRotation(),Ray.Rotation(),1.f/30.f,4.2f));
            const FVector Feet=R.Frame.InverseTransformPosition(Pawn.GetActorLocation());
            FVector Aim=Gate.Center-Gate.Normal*(86.*R.Layout.Scale);
            Aim.X=FMath::Min(Aim.X,R.MaxForward());
            const FVector Remaining(Aim.X-Feet.X,Aim.Y-Feet.Y,0.);
            if (Remaining.Size()>4.)
            {
                C.StepPlayer(Pawn,R.Frame.TransformVectorNoScale(Remaining.GetSafeNormal()),bMovie?.03333f:.055f);
                return;
            }
            PC.SetControlRotation(Ray.Rotation());
            return Next(EStep::Focus);
        }
        case EStep::Focus:
            if (Elapsed<(bMovie ? 1.1f : .4f)) return;
            if (!R.Near(Id) || !C.ClickRift(Eye,Ray) || R.Closing() || Gate.Degrees!=0.f)
                return Finish(TEXT("focus or accidental entry"));
            {
                const FVector HighRim = Gate.Center+FVector::UpVector*(Gate.Radius*1.80);
                if (R.Hit(Eye,R.Frame.TransformPosition(HighRim)-Eye)!=Id)
                    return Finish(TEXT("lost grip margin on small aperture"));
            }
            if (!C.TurnRiftAt(Eye,Ray,18.f) || !C.TurnRiftAt(Eye,Ray,-22.f) || Gate.Degrees!=0.f)
                return Finish(TEXT("turn reversal"));
            Capture(FString::Printf(TEXT("08_Near_%d"),Id));
            return Next(EStep::Turn);
        case EStep::Turn:
            if (Gate.Degrees==30.f) Capture(FString::Printf(TEXT("09_Partial_%d"),Id));
            if (!C.TurnRiftAt(Eye,Ray,bMovie ? 1.4f : 2.f) || R.Travel!=120.) return Finish(TEXT("aimed turn"));
            if (Gate.Degrees<60.f)
            {
                if (R.Closing()) return Finish(TEXT("early confirmation"));
                return;
            }
            if (!R.Closing() || R.Pending!=Id || C.TurnRiftAt(Eye,Ray,10.f)) return Finish(TEXT("selection lock"));
            Pulse=0;
            return Next(EStep::Surge);
        case EStep::Surge:
        {
            const float Marks[]={.105f,.225f,.40f,.503f};
            if (Pulse<4 && R.ExitAge>=Marks[Pulse])
            {
                const float Radius=R.Weave.Surface->Gates[Id].Pose.W;
                if (Pulse==1 && (Radius<=Gate.Radius*2. || R.Weave.Surface->Gesture.Z<.6f))
                    return Finish(TEXT("weak surge"));
                Capture(FString::Printf(TEXT("10_Surge_%d_%d"),Id,Pulse));
                ++Pulse;
            }
            return;
        }
        default: return Finish(TEXT("unexpected step"));
        }
    }
    void Tick()
    {
        if (Step==EStep::Done) return;
        if (FPlatformTime::Seconds()-Started>240.) return Finish(TEXT("timeout"));
        if (!GEngine) return;
        for (const auto& Context:GEngine->GetWorldContexts())
        {
            UWorld* World=Context.World();
            if (!World || World->WorldType!=EWorldType::Game || !World->HasBegunPlay()) continue;
            APlayerController* PC=World->GetFirstPlayerController();
            AJXWallMode* Mode=World->GetAuthGameMode<AJXWallMode>();
            if (!Mode || !Mode->Concert || !PC || !PC->GetPawn()) continue;
            Map=UGameplayStatics::GetCurrentLevelName(World,true);
            if (Map!=TEXT("L_JX_RiftSelect") && Map!=TEXT("L_JX_WallRoom")) return Finish(TEXT("unexpected map"));
            Run(*Mode->Concert,*PC,*PC->GetPawn());
            return;
        }
    }
};

namespace
{
const FDelegateHandle RegisterRiftQA=FCoreDelegates::OnFEngineLoopInitComplete.AddLambda([]
{
    const TCHAR* Args=FCommandLine::Get();
    if (GIsEditor || !FParse::Param(Args,TEXT("game")) || !FParse::Param(Args,TEXT("Unattended")) ||
        !FParse::Param(Args,TEXT("JXRiftQA"))) return;
    static FJXRiftRegression Test;
    FString User, File;
    if (!FParse::Value(Args,TEXT("UserDir="),User) || FPaths::IsRelative(User))
        return Test.Finish(TEXT("requires absolute -UserDir"));
    FPaths::NormalizeDirectoryName(User);
    FString Saved=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
    FPaths::NormalizeDirectoryName(Saved);
    UE_LOG(LogTemp,Display,TEXT("JX_RIFT_QA profile=%s saved=%s"),*User,*Saved);
    if (!FPaths::IsSamePath(Saved,User/TEXT("Saved")) ||
        FPaths::IsSamePath(Saved,FPaths::ProjectDir()/TEXT("Saved")) ||
        FPaths::DirectoryExists(Saved/TEXT("JXV7Progress")))
        return Test.Finish(TEXT("requires isolated -UserDir"));
    if (!Test.bVisual && !Test.bMovie && (!FParse::Value(Args,TEXT("JXRiftWav="),File) ||
        FPaths::IsRelative(File) || !FPaths::FileExists(File))) return Test.Finish(TEXT("missing WAV fixture"));
    IFileManager::Get().MakeDirectory(*Test.Output,true);
    FApp::SetUnfocusedVolumeMultiplier(1.f);
    FCoreDelegates::OnEndFrame.AddLambda([] { Test.Tick(); });
});
}
#endif
