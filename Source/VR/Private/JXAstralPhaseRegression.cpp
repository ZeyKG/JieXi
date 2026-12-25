#include "JXWallConcert.h"

#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "Components/LightComponentBase.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "FistWave.h"
#include "JXWaterBolt.h"
#include "HAL/PlatformMisc.h"
#include "InputKeyEventArgs.h"
#include "JXAstralEyeSky.h"
#include "JXAstralGroundRoute.h"
#include "JXAstralJumpFX.h"
#include "JXAstralOculusSwarm.h"
#include "JXAstralSceneTransition.h"
#include "JXFractureRoom.h"
#include "JXWallAudio.h"
#include "JXWallCueLayout.h"
#include "JXWallPlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "ProceduralMeshComponent.h"
#include "UnrealClient.h"
#include "VoidShieldComponent.h"
#include "JXWaterShield.h"

// Desktop acceptance through the production room, streaming, audio and input paths.
struct FJXAstralPhaseRegression
{
    enum class EAction { Single, Miss, Double, Clear };
    struct FAttempt
    {
        EAction Action = EAction::Clear;
        int32 Hands = 0;
        int32 SameHandRetries = 0;
        int32 AttackBaseline = 0;
        int32 HPBaseline = 0;
        bool bWindup = false;
        bool bLunge = false;
        bool bSettled = false;
        bool bSameHandHeld = false;
        double FirstAt = -1.;
        double FurthestWindup = 0.;
    };
    struct FFirstSceneFrame
    {
        double Time;
        FTransform Transform;
    };
    struct FWallTriangle
    {
        FVector Corners[3];
        TArray<int32, TInlineAllocator<5>> Neighbours;
        int32 Face = INDEX_NONE;
        int32 Index = INDEX_NONE;
        bool bOpen = false;
    };
    struct FWallEdge
    {
        FIntVector A, B;

        bool operator==(const FWallEdge& Other) const { return A == Other.A && B == Other.B; }
        friend uint32 GetTypeHash(const FWallEdge& Edge)
        {
            return HashCombine(GetTypeHash(Edge.A), GetTypeHash(Edge.B));
        }
    };

    FString CaptureBase;
    TMap<double, FAttempt> Attempts;
    TMap<const AActor*, FTransform> AuthoredTransforms;
    TMap<const AActor*, FFirstSceneFrame> SceneEntries;
    TSet<FName> Captures;
    TArray<FWallTriangle> InitialWall;
    TSet<double> RecordedStops;
    TOptional<FVector> BossRevealLocation;
    TOptional<FVector> BossTouchdownLocation;
    TOptional<FRotator> OriginalAim;
    double RequestedTransition = -1., HoldOpeningUntil = -1., StartReal = 0.;
    double FirstBreachInput = -1., LastBreachInput = -1.;
    double OpeningGuardReleaseAt = -1.;
    double AirPunchAt = -1., BossGuardAt = -1., FirstPromptLead = -1., LaterImpactAt = -1.;
    double MinEyeDepth = 10000., MaxEyeDepth = -10000.;
    double MinEyeSide = 10000., MaxEyeSide = -10000., MinEyeHeight = 10000., MaxEyeHeight = -10000.;
    double FirstWallOnlySample = -1., LastWallOnlySample = -1.;
    double JumpApexAbovePlatforms = 0., JumpTravel = 0.;
    double ReachedArenaAt = -1., MaxMaterialReveal = 0.;
    double MinNearSide = 10000., MaxNearSide = -10000.;
    double MinBossDepth = 10000., MinBossRange = 10000.;
    double RetreatDueAt = -1., RetreatMotionAt = -1., RetreatSettledAt = -1., RetreatedX = 0.;
    float OriginalHitSideOpen = 0.f;
    int32 OriginalShardsBroken = 0;
    uint64 AirShotOrder = 0;
    int64 ExpectedEyeSample = -1;
    int32 AirPunches = 0;
    int32 OpeningHP = 0;
    bool bFinished = false, bSelected = false, bStarted = false, bCheckedConfig = false;
    bool bTestGuardPressed = false, bTestGuardRaised = false, bTestGuardReleased = false;
    bool bBossGuardRaised = false, bBossGuardReleased = false, bBossGuardCompleted = false;
    bool bEditedCueVerified = false, bCheckRecorder = false;
    bool bOpeningTopology = false, bLaterImpact = false, bAimRestoredAfterImpact = false;
    bool bOpened = false, bSingle = false, bDouble = false, bMiss = false, bDissolve = false, bEyeArrived = false;
    bool bSkyMid = false, bSkyContinues = false, bSceneRestored = false, bSawBossDrop = false, bBossReady = false;
    bool bWallIntroVerified = false, bLightsRamp = false, bLightsAtLanding = false;
    bool bMonolithRise = false, bMonolithComplete = false, bFirstGuardAtArena = false, bReachedArena = false;
    bool bPartialMaterialReveal = false, bSawApproachMove = false, bNormalBattleCue = false, bCountdownShrank = false;
    bool bFirstEyeWaiting = false, bFirstEyeMoving = false, bFirstEyeAtBeat = false;
    uint8 CountInSteps = 0;
    bool bSpinsVerified = false, bIvoryRamp = false, bIvoryReady = false;
    bool bVerifyEndgame = false, bEndgameGuard = false, bEndgameVerified = false, bCombatVerified = false;

    void Finish(bool bSuccess, const FString& Detail)
    {
        if (bFinished) return;
        bFinished = true;
        UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA %s %s opened=%d single=%d double=%d miss=%d skyMid=%d skyContinues=%d jump=%d ready=%d"),
            bSuccess ? TEXT("PASS") : TEXT("FAIL"), *Detail, bOpened, bSingle, bDouble, bMiss,
            bSkyMid, bSkyContinues, bSawBossDrop, bBossReady);
        FPlatformMisc::RequestExitWithStatus(false, bSuccess ? 0 : 1);
    }

    bool Expect(bool bPass, const FString& Message)
    {
        if (!bPass) Finish(false, Message);
        return bPass;
    }

    void Capture(FName Name)
    {
        if (CaptureBase.IsEmpty() || Captures.Contains(Name) || FScreenshotRequest::IsScreenshotRequested()) return;
        Captures.Add(Name);
        FScreenshotRequest::RequestScreenshot(CaptureBase + TEXT("_") + Name.ToString() + TEXT(".png"), false, false);
    }

    static void Click(AJXWallPlayerController& PC, const FKey& Key)
    {
        PC.InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Pressed, 1.f));
        PC.InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Released, 0.f));
    }

    static bool Punch(AJXWallPlayerController& PC, const FVector& Target, bool bLeft)
    {
        FVector Eye;
        FRotator Current;
        PC.GetPlayerViewPoint(Eye, Current);
        const FVector Aim = (Target - Eye).GetSafeNormal();
        if (FVector::DotProduct(Aim, Current.Vector()) < .9995)
        {
            PC.SetControlRotation(Aim.Rotation());
            return false;
        }
        Click(PC, bLeft ? EKeys::LeftMouseButton : EKeys::RightMouseButton);
        return true;
    }

    static UProceduralMeshComponent* WallMesh(AJXWallConcert& C)
    {
        TInlineComponentArray<UProceduralMeshComponent*> Meshes(&C);
        for (UProceduralMeshComponent* Mesh : Meshes)
            if (Mesh->GetAttachParent() == C.Room && Mesh->ComponentHasTag(TEXT("JXRoomGenerated"))) return Mesh;
        return nullptr;
    }

    static FWallEdge EdgeKey(const FVector& First, const FVector& Second)
    {
        const auto Quantize = [](const FVector& A)
        {
            return FIntVector(FMath::RoundToInt(A.X * 100.), FMath::RoundToInt(A.Y * 100.), FMath::RoundToInt(A.Z * 100.));
        };
        const FIntVector A = Quantize(First), B = Quantize(Second);
        const bool bAscending = A.X != B.X ? A.X < B.X : A.Y != B.Y ? A.Y < B.Y : A.Z < B.Z;
        return bAscending ? FWallEdge{A,B} : FWallEdge{B,A};
    }

    bool SnapshotIntactRoom(AJXWallConcert& C)
    {
        UProceduralMeshComponent* Mesh = WallMesh(C);
        if (!Expect(Mesh != nullptr, TEXT("room wall render mesh missing"))) return false;
        TMap<FWallEdge, int32> EdgeOwner;
        for (int32 Face = 0; Face < 5; ++Face)
        {
            const FProcMeshSection* Section = Mesh->GetProcMeshSection(Face);
            if (!Expect(Section && Section->ProcVertexBuffer.Num() % 6 == 0, TEXT("unexpected wall render mesh topology"))) return false;
            const int32 Count = Section->ProcVertexBuffer.Num() / 6;
            if (!Expect(Count > (Face == 0 || Face == 2 ? 56 : 64), TEXT("wall grid did not gain more triangles"))) return false;
            for (int32 Index = 0; Index < Count; ++Index)
            {
                const int32 NodeIndex = InitialWall.Num();
                auto& Node = InitialWall.AddDefaulted_GetRef();
                Node.Face = Face;
                Node.Index = Index;
                for (int32 Corner = 0; Corner < 3; ++Corner)
                    Node.Corners[Corner] = Section->ProcVertexBuffer[6*Index+Corner].Position;
                for (int32 Edge = 0; Edge < 3; ++Edge)
                {
                    const FWallEdge Key = EdgeKey(Node.Corners[Edge], Node.Corners[(Edge+1)%3]);
                    if (const int32* Other = EdgeOwner.Find(Key))
                    {
                        Node.Neighbours.Add(*Other);
                        InitialWall[*Other].Neighbours.Add(NodeIndex);
                    }
                    else EdgeOwner.Add(Key, NodeIndex);
                }
            }
        }
        return true;
    }

    void VerifyConnectedOpening(AJXWallConcert& C)
    {
        UProceduralMeshComponent* Mesh = WallMesh(C);
        if (!Expect(Mesh && !InitialWall.IsEmpty(), TEXT("room geometry unavailable at first breach"))) return;
        int32 FrontTriangles = 0, FirstOpen = INDEX_NONE;
        TArray<int32> StandingSeeds;
        for (int32 I = 0; I < InitialWall.Num(); ++I)
        {
            FWallTriangle& Node = InitialWall[I];
            const auto& Vertices = Mesh->GetProcMeshSection(Node.Face)->ProcVertexBuffer;
            const FVector A = Vertices[Node.Index*6].Position;
            Node.bOpen = A.Equals(Vertices[Node.Index*6+1].Position, .01) &&
                         A.Equals(Vertices[Node.Index*6+2].Position, .01);
            FrontTriangles += Node.Face == 0;
            if (Node.bOpen)
            {
                if (FirstOpen == INDEX_NONE) FirstOpen = I;
                continue;
            }
            const int32 FloorCorners = int32(FMath::Abs(Node.Corners[0].Z)<.01) +
                int32(FMath::Abs(Node.Corners[1].Z)<.01) + int32(FMath::Abs(Node.Corners[2].Z)<.01);
            if (Node.Face == 2 || FloorCorners >= 2) StandingSeeds.Add(I);
        }
        if (!Expect(FirstOpen != INDEX_NONE && !StandingSeeds.IsEmpty(), TEXT("wall graph missing open or retained supports"))) return;
        const auto CountReached = [&](TArray<int32> Stack, bool bOpen)
        {
            TBitArray<> Seen(false, InitialWall.Num());
            int32 Count = 0;
            while (!Stack.IsEmpty())
            {
                const int32 I = Stack.Pop(EAllowShrinking::No);
                if (Seen[I]) continue;
                Seen[I] = true;
                ++Count;
                for (const int32 Next : InitialWall[I].Neighbours)
                    if (!Seen[Next] && InitialWall[Next].bOpen == bOpen) Stack.Add(Next);
            }
            return Count;
        };
        int32 OpenCount = 0, CrossingSeams = 0;
        for (int32 I = 0; I < InitialWall.Num(); ++I)
        {
            const FWallTriangle& Node = InitialWall[I];
            if (!Node.bOpen) continue;
            ++OpenCount;
            for (const int32 Next : Node.Neighbours)
                if (Next > I && InitialWall[Next].bOpen && InitialWall[Next].Face != Node.Face) ++CrossingSeams;
        }
        const int32 Joined = CountReached(TArray<int32>{FirstOpen}, true);
        const int32 Unsupported = InitialWall.Num() - OpenCount - CountReached(MoveTemp(StandingSeeds), false);
        bOpeningTopology = Expect(InitialWall.Num() >= 1200 && Joined == OpenCount &&
            OpenCount == C.Room->GetStruckShardCount() && CrossingSeams >= 3 && Unsupported == 0,
            FString::Printf(TEXT("first hole is split or retained fragments float: joined=%d/%d seamEdges=%d unsupported=%d"),
                Joined, OpenCount, CrossingSeams, Unsupported));
        if (bOpeningTopology)
            UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA connected_breach frontTriangles=%d totalTriangles=%d open=%d seamEdges=%d unsupported=%d"),
                FrontTriangles, InitialWall.Num(), OpenCount, CrossingSeams, Unsupported);
    }

    static bool GuardPresentationRaised(const AJXWallConcert& C)
    {
        return C.PlayerHands[0] && C.PlayerHands[0]->IsVisible() && C.PlayerHands[1] &&
            C.PlayerHands[1]->IsVisible() && C.HasRaisedPlayerShield();
    }

    void SampleOpening(AJXWallConcert& C, AJXWallPlayerController& PC)
    {
        const double Now = C.Playhead;
        if (!C.bAstralPlayerOpened)
        {
            if (!Expect(C.Room->GetStruckShardCount() == 0, TEXT("wall opened before the player's fist"))) return;
            if (!bTestGuardPressed && Now > .20)
            {
                bTestGuardPressed = true;
                PC.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Pressed, 1.f));
            }
            if (bTestGuardPressed && !bTestGuardReleased && C.bGuard)
                bTestGuardRaised |= GuardPresentationRaised(C);
            if (bTestGuardPressed && !bTestGuardReleased && Now > .55)
            {
                bTestGuardReleased = true;
                OpeningGuardReleaseAt = Now;
                PC.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Released, 0.f));
            }
            if (Now > .38) Capture(TEXT("Intact"));
            if (Now >= FMath::Max(.8, HoldOpeningUntil) && LastBreachInput < 0.)
            {
                if (OpeningGuardReleaseAt < 0. || Now < OpeningGuardReleaseAt + .065) return;
                if (!Expect(bTestGuardRaised && !C.bGuard, TEXT("Space did not raise and release the opening guard"))) return;
                if (HoldOpeningUntil >= 0. && !Expect(bBossReady && bSkyContinues && bSceneRestored,
                    TEXT("late opening was attempted before the Boss landed and scene completed"))) return;
                FirstBreachInput = LastBreachInput = Now;
                Click(PC, EKeys::LeftMouseButton);
            }
            if (FirstBreachInput > 0. && Now > FirstBreachInput + 1.7)
                Finish(false, TEXT("normal desktop mouse input did not open the front wall"));
            return;
        }
        if (bOpened) return;
        bOpened = true;
        const float Front = C.Room->GetOpenFraction(0);
        const float Right = C.Room->GetOpenFraction(1);
        const float Rear = C.Room->GetOpenFraction(2);
        const float Left = C.Room->GetOpenFraction(3);
        const float Roof = C.Room->GetOpenFraction(4);
        if (!Expect(FirstBreachInput >= 0. && Front > .26f && Front < .70f &&
            Right > 0.f && Left > 0.f && Roof > 0.f && Rear <= .0001f,
            FString::Printf(TEXT("opening sizes invalid front=%.3f right=%.3f rear=%.3f left=%.3f roof=%.3f"),
                Front, Right, Rear, Left, Roof))) return;
        if (!Expect(OpeningHP == C.PlayerHP && C.Blocks == 0, TEXT("damage or guard before player opening"))) return;
        UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA player_breach pcm=%.3f sent=%.3f front=%.3f right=%.3f rear=%.3f left=%.3f roof=%.3f shards=%d"),
            Now, FirstBreachInput, Front, Right, Rear, Left, Roof, C.Room->GetStruckShardCount());
        VerifyConnectedOpening(C);
        if (bFinished) return;
        Capture(TEXT("Breach"));
        if (HoldOpeningUntil >= 0.)
            Finish(true, FString::Printf(TEXT("late_breach phase=%.3f land=%.3f punch=%.3f pcm=%.3f hp=%d"),
                C.AstralTransitionTime, C.AstralBossLandTime, FirstBreachInput, Now, C.PlayerHP));
    }

    void SampleAirPunches(AJXWallConcert& C, AJXWallPlayerController& PC)
    {
        if (!bOpened || AirPunches >= 3 || C.Playhead >= C.AstralTransitionTime) return;
        const double Now = C.Playhead;
        if (AirPunchAt >= 0.)
        {
            if (C.NextShotOrder == AirShotOrder && Now < AirPunchAt + .095) return;
            const bool bNewEffect = C.OutgoingShots.ContainsByPredicate([&](const auto& Shot)
            {
                const AFistWave* Wave = Shot.FlightVisual.Get();
                if (Shot.Order != AirShotOrder) return false;
                const AJXWaterBolt* Tide = Shot.WaterFlight.Get();
                if (C.WaterBoltClass)
                {
                    if(!Tide || Wave || !Tide->bTravelling || Tide->GetActorEnableCollision()) return false;
                    const FVector Visual=Shot.Position+Shot.VisualOffset*
                        (1.-FMath::SmoothStep(0.,FMath::Min(.065,Shot.Duration),double(Tide->TravelAge)));
                    return Tide->WaterCenter.Equals(Visual,.01);
                }
                return Wave && !Tide && !Wave->GetActorEnableCollision() && Wave->GetActorLocation().Equals(Shot.Position);
            });
            if (!Expect(C.NextShotOrder == AirShotOrder + 1 && bNewEffect && C.Attacks == 0 && C.Score == 0,
                TEXT("off-beat mouse punch failed to play one effect and shot without scoring"))) return;
            ++AirPunches;
            UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA offbeat_click sequence=%d hand=%s pcm=%.3f shot=%llu"),
                AirPunches, AirPunches == 2 ? TEXT("right") : TEXT("left"), Now,
                static_cast<unsigned long long>(C.NextShotOrder));
            AirPunchAt = -1.;
        }
        if (AirPunches >= 3 || Now < 1.7 + AirPunches * .28) return;
        AirShotOrder = C.NextShotOrder;
        AirPunchAt = Now;
        Click(PC, AirPunches == 1 ? EKeys::RightMouseButton : EKeys::LeftMouseButton);
    }

    void SampleLaterFracture(AJXWallConcert& C, AJXWallPlayerController& PC)
    {
        if (AirPunches < 3 || bLaterImpact) return;
        const double Now = C.Playhead;
        if (LaterImpactAt < 0.)
        {
            if (Now < 2.42) return;
            FVector ViewEye;
            FRotator ViewRotation;
            PC.GetPlayerViewPoint(ViewEye, ViewRotation);
            const FVector Target = C.Room->GetWallImpact(1, .32f, .45f);
            const FVector End = Target + (Target - ViewEye).GetSafeNormal() * 34.;
            FVector Contact;
            float Fraction;
            int32 Side;
            if (!Expect(C.Room->SweepStructure(ViewEye, End, C.BallRadiusCm, Side, Contact, Fraction) && Side == 1,
                TEXT("follow-up punch could not target standing side wall"))) return;
            OriginalHitSideOpen = C.Room->GetOpenFraction(1);
            OriginalShardsBroken = C.Room->GetStruckShardCount();
            if (Punch(PC, Target, false)) LaterImpactAt = Now;
            return;
        }
        if (!bAimRestoredAfterImpact && Now >= LaterImpactAt + .16 && OriginalAim.IsSet())
        {
            PC.SetControlRotation(OriginalAim.GetValue());
            bAimRestoredAfterImpact = true;
        }
        if (Now < LaterImpactAt + .94) return;
        const float Open = C.Room->GetOpenFraction(1);
        const float Added = Open - OriginalHitSideOpen;
        const int32 Shards = C.Room->GetStruckShardCount() - OriginalShardsBroken;
        const float LegacyArea = C.Room->ShardsPerBlock / 64.f;
        if (Added <= LegacyArea && Now < LaterImpactAt + 1.24) return;
        bLaterImpact = Expect(Added > LegacyArea && Added < LegacyArea + .045f && Shards > 0 && C.Attacks == 0 && C.Score == 0,
            FString::Printf(TEXT("ordinary wall shot did not add a small localized opening: before=%.3f after=%.3f shards=%d"),
                OriginalHitSideOpen, Open, Shards));
        if (bLaterImpact)
            UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA followup_breach pcm=%.3f old=%.4f new=%.4f delta=%.4f legacyNominal=%.4f shards=%d"),
                Now, OriginalHitSideOpen, Open, Added, LegacyArea, Shards);
    }

    void SampleWallIntro(AJXWallConcert& C, AJXAstralOculusSwarm& Eyes)
    {
        constexpr double IntroEnd = 15.;
        const double Now = C.Playhead;
        if (Now < IntroEnd && Now < C.AstralTransitionTime)
        {
            FJXAstralOculusPrompt Prompt;
            if (!Expect(!Eyes.GetPrompt(Now, Prompt) && C.BreachVolleys.IsEmpty() && C.Attacks == 0 &&
                C.Blocks == 0 && C.Misses == 0 && C.PlayerHP == OpeningHP,
                FString::Printf(TEXT("combat cue or judgement during the wall-only opening at %.3f"), Now))) return;
            if (FirstWallOnlySample < 0.) FirstWallOnlySample = Now;
            LastWallOnlySample = Now;
            if (bOpened && Now > 13.75 && Now < 14.40) Capture(TEXT("WallsOnly"));
            return;
        }
        if (bWallIntroVerified || C.AstralTransitionTime <= IntroEnd) return;
        bWallIntroVerified = Expect(FirstWallOnlySample >= 0. && FirstWallOnlySample <= .25 && LastWallOnlySample > 14.75,
            TEXT("wall-only interval was not observed through the start of the song and through 15 seconds"));
        if (bWallIntroVerified)
            UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA walls_only observed=[%.3f,%.3f] controls=desktop prompts=0"),
                FirstWallOnlySample, LastWallOnlySample);
    }

    void SampleEyeGuides(AJXWallConcert& C, AJXWallPlayerController& PC, AJXAstralOculusSwarm& Eyes)
    {
        if (Eyes.Eyes.IsEmpty()) return;
        const double Now = C.Playhead;
        const auto& First = Eyes.Eyes[0];
        FVector ViewEye;
        FRotator ViewRotation;
        PC.GetPlayerViewPoint(ViewEye, ViewRotation);
        FJXAstralOculusPrompt Visible;
        TArray<FJXAstralOculusPrompt> Secondary;
        FVector2D Pixel;
        if (!Eyes.GetPrompt(Now, Visible, ViewEye, ViewRotation.Vector(), &Secondary) ||
            !PC.ProjectWorldLocationToScreen(Visible.Location, Pixel, true)) return;
        Secondary.Add(Visible);
        for (const FJXAstralOculusPrompt& Prompt : Secondary)
        {
            const auto* Eye = Eyes.Eyes.FindByPredicate([&](const auto& Entry)
                { return FMath::IsNearlyEqual(Entry.Cue.Time, Prompt.CueTime); });
            if (!Expect(Eye && Prompt.Location.Equals(Eye->LastPosition, .04), TEXT("a projected ring drifted from the moving eye"))) return;
            const double Start = Prompt.CueTime - (Eye == &First ?
                JXWallCueLayout::CountInSeconds : JXWallCueLayout::RingSeconds);
            const double Expected = 1. - FMath::Clamp((Now - Start) /
                FMath::Max(.001, Prompt.CueTime - Start), 0., 1.);
            if (!Expect(FMath::IsNearlyEqual(Prompt.CountdownStart, Start, .001) &&
                FMath::IsNearlyEqual(Prompt.CountdownRemaining, Expected, .016),
                TEXT("an eye ring did not follow the shared beat countdown"))) return;
            if (Eye != &First) continue;
            if (FirstPromptLead < 0.)
            {
                FirstPromptLead = Prompt.CueTime - Now;
                if (!Expect(Prompt.PreviewStart >= FMath::Min(15., Start)-.001 && FirstPromptLead >= 2.43 && Eyes.CountdownStartPadding >= 180.f,
                    FString::Printf(TEXT("first guide did not leave enough warning: lead=%.3f radius padding=%.1f"),
                        FirstPromptLead, Eyes.CountdownStartPadding))) return;
                UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA first_eye_plan guide=%.3f launch=%.3f stop=%.6f pad=%.1f"),
                    Prompt.PreviewStart, Prompt.FlightStart, Prompt.CueTime, Eyes.CountdownStartPadding);
            }
            const int32 Step = JXWallCueLayout::CountInStep(Now, Prompt.CueTime);
            if (Step && (CountInSteps & (1u << Step)) == 0)
            {
                if (!Expect(Eyes.FirstPlayableCue() == &First.Cue && FMath::IsNearlyEqual(Start, Prompt.CueTime - 3., .001) &&
                    Now >= Prompt.CueTime - Step && Now < FMath::Max(15., Prompt.CueTime - Step) + .12,
                    TEXT("first eye did not enter the expected count-in step on the music clock"))) return;
                CountInSteps |= 1u << Step;
                UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA count_in step=%d pcm=%.6f target=%.6f"), Step, Now, Prompt.CueTime);
                Capture(*FString::Printf(TEXT("EyeCountIn%d"), Step));
            }
            if (Now > Prompt.PreviewStart + .06 && Now < Prompt.FlightStart && Prompt.CountdownRemaining >= .99)
            {
                bFirstEyeWaiting = true;
                Capture(TEXT("FirstEyePrompt"));
            }
            // A later first beat allows a full-length flight. Check travel at
            // mid-flight and the ring on its own (shorter) clock.
            if (Prompt.CountdownRemaining < .66 && Prompt.CountdownRemaining > .30) bCountdownShrank = true;
            const double Flight = (Now - Prompt.FlightStart) / FMath::Max(.001,Prompt.CueTime-Prompt.FlightStart);
            if (Flight > .35 && Flight < .65 && Eye->LastPosition.Z > 30. &&
                FVector::Dist(Eye->LastPosition,Eye->LaunchOrigin) > 50. && FVector::Dist(Eye->LastPosition,Eye->Target) > 50.)
            {
                bFirstEyeMoving = true;
                Capture(TEXT("FirstEyeFlight"));
            }
            if (Now >= Prompt.CueTime && Now <= Prompt.CueTime + .10 && Prompt.CountdownRemaining <= .005 &&
                Eye->LastPosition.Equals(Eye->Target, .2))
            {
                bFirstEyeAtBeat = true;
                Capture(TEXT("FirstEyeStop"));
            }
        }
    }

    void SampleEyes(AJXWallConcert& C, AJXWallPlayerController& PC, AJXAstralOculusSwarm& Eyes)
    {
        const double Now = C.Playhead;
        SampleEyeGuides(C, PC, Eyes);
        if (bFinished) return;
        FJXAstralOculusPrompt Prompt;
        const bool bHasPrompt = Eyes.GetPrompt(Now, Prompt);
        for (const auto& Eye : Eyes.Eyes)
        {
            if (ExpectedEyeSample >= 0 && !bEditedCueVerified && Eye.State == EJXAstralOculusState::Ready &&
                FMath::IsNearlyEqual(Eye.Cue.Time, double(ExpectedEyeSample) / 48000., .000003))
            {
                bEditedCueVerified = Now >= Eye.Cue.Time && Eye.LastPosition.Equals(Eye.Target, .2);
                Capture(TEXT("EditedEye"));
                UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA edited_eye sample=%lld cue=%.8f stopped=%.8f exact=%d"),
                    ExpectedEyeSample, Eye.Cue.Time, Now, bEditedCueVerified);
            }
            const bool bStopped = Eye.State == EJXAstralOculusState::Ready &&
                Eye.Cue.Time <= Now + .002 && Eye.LastPosition.Equals(Eye.Target, .2) &&
                FVector::Dist(Eye.LaunchOrigin, Eye.Target) > 150.;
            bEyeArrived |= bStopped;
            if (bStopped && !RecordedStops.Contains(Eye.Cue.Time))
            {
                RecordedStops.Add(Eye.Cue.Time);
                const FVector Offset = Eye.Target - Eyes.InitialEye;
                const double Depth = FVector::DotProduct(Offset, Eyes.InitialForward);
                const double Side = FVector::DotProduct(Offset, Eyes.InitialRight);
                if (!Expect(Depth >= 135. && Depth <= 195. && FMath::Abs(Side) <= 41. && Offset.Z >= -19. && Offset.Z <= 29.,
                    TEXT("a stopped eye left the player's forward reach envelope"))) return;
                MinEyeDepth = FMath::Min(MinEyeDepth, Depth); MaxEyeDepth = FMath::Max(MaxEyeDepth, Depth);
                MinEyeSide = FMath::Min(MinEyeSide, Side); MaxEyeSide = FMath::Max(MaxEyeSide, Side);
                MinEyeHeight = FMath::Min(MinEyeHeight, Offset.Z); MaxEyeHeight = FMath::Max(MaxEyeHeight, Offset.Z);
                if (RecordedStops.Num() == 6)
                    UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA eye_stops n=6 depth=[%.1f,%.1f] sideways=[%.1f,%.1f] height=[%.1f,%.1f]"),
                        MinEyeDepth, MaxEyeDepth, MinEyeSide, MaxEyeSide, MinEyeHeight, MaxEyeHeight);
            }
            bDissolve |= Eye.State == EJXAstralOculusState::Dissolve &&
                Eye.Mesh.IsValid() && Eye.Mesh->IsVisible() && Now > Eye.StateTime + .08;
        }
        bool bAttemptedMiss = false;
        for (auto& Entry : Attempts)
        {
            FAttempt& Try = Entry.Value;
            bAttemptedMiss |= Try.Action == EAction::Miss;
            if (!Try.bSettled && Try.Action != EAction::Miss && Try.Hands != 0 &&
                C.Attacks > Try.AttackBaseline && Now <= Entry.Key + .90)
            {
                Try.bSettled = true;
                if (Try.Action == EAction::Single)
                {
                    if (!Expect(Try.Hands == 2 && Try.FirstAt >= Entry.Key + .28 && Try.FirstAt <= Entry.Key + .40,
                        TEXT("test single was not a right-click near the end of the wider window"))) return;
                    bSingle = true;
                    UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA eye_single cue=%.3f pcm=%.3f clickLate=%.3f hand=right"),
                        Entry.Key, Now, Try.FirstAt-Entry.Key);
                    Capture(TEXT("EyeSingle"));
                }
                if (Try.Action == EAction::Double)
                {
                    if (!Expect(Try.Hands == 3 && Try.bSameHandHeld, TEXT("double accepted incomplete or same-hand punches"))) return;
                    bDouble = true;
                    UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA eye_double cue=%.3f pcm=%.3f confirmedHands=%d gap=%.3f"),
                        Entry.Key, Now, Try.Hands, Now-Try.FirstAt);
                    Capture(TEXT("EyeDouble"));
                }
            }
            if (Try.bSettled || Try.Action != EAction::Miss) continue;
            const auto* Eye = Eyes.Eyes.FindByPredicate([&](const auto& Candidate)
                {return FMath::IsNearlyEqual(Candidate.Cue.Time, Entry.Key);});
            if (Eye)
            {
                const double Retreat = FVector::Dist(Eye->LastPosition, Eye->Target);
                Try.bWindup |= Eye->State == EJXAstralOculusState::Windup;
                if (Eye->State == EJXAstralOculusState::Windup)
                    Try.FurthestWindup = FMath::Max(Try.FurthestWindup, Retreat);
                Try.bLunge |= Eye->State == EJXAstralOculusState::Lunge && Retreat > .5;
            }
            if (C.PlayerHP < Try.HPBaseline || Now > Entry.Key + 2.0)
            {
                Try.bSettled = true;
                if (!Expect(C.PlayerHP == Try.HPBaseline - 1 && Try.bWindup && Try.bLunge && Try.FurthestWindup > 35.,
                    TEXT("missed eye did not wind up, lunge and deduct exactly one HP"))) return;
                bMiss = true;
                UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA eye_miss cue=%.3f pcm=%.3f hpBefore=%d hpNow=%d"),
                    Entry.Key, Now, Try.HPBaseline, C.PlayerHP);
                Capture(TEXT("EyeMiss"));
            }
        }
        if (!bHasPrompt || Prompt.CueTime < 0. || Now < Prompt.CueTime ||
            Now > Prompt.CueTime + .90) return;
        if (!Attempts.Contains(Prompt.CueTime))
        {
            if (Now > Prompt.CueTime + .16) return;
            FAttempt Attempt;
            Attempt.AttackBaseline = C.Attacks;
            Attempt.HPBaseline = C.PlayerHP;
            if (Prompt.bDouble && !bDouble) Attempt.Action = EAction::Double;
            const bool bIsolatedBeat = !Eyes.Eyes.ContainsByPredicate([&](const auto& Eye)
                { return Eye.Cue.Time > Prompt.CueTime && Eye.Cue.Time < Prompt.CueTime + .95; });
            if (!Prompt.bDouble && !bSingle && bIsolatedBeat) Attempt.Action = EAction::Single;
            else if (!Prompt.bDouble && bSingle && !bMiss && !bAttemptedMiss)
                Attempt.Action = EAction::Miss;
            Attempts.Add(Prompt.CueTime, Attempt);
        }
        FAttempt& Try = Attempts.FindChecked(Prompt.CueTime);
        if (Try.bSettled || Try.Action == EAction::Miss) return;
        if (Try.Hands == 0 && (Prompt.State == EJXAstralOculusState::Preview || Prompt.State == EJXAstralOculusState::Ready))
        {
            const bool bLateSingle = Try.Action == EAction::Single;
            if (bLateSingle && Now < Prompt.CueTime + .30) return;
            if (Punch(PC, Prompt.Target, !bLateSingle))
            {
                Try.Hands = bLateSingle ? 2 : 1;
                Try.FirstAt = Now;
            }
            return;
        }
        if (!Prompt.bDouble || Try.Hands != 1 || (Prompt.Hands & 1) == 0) return;
        if (Try.Action == EAction::Double && Try.SameHandRetries == 0 && Now > Try.FirstAt + .06)
        {
            Try.SameHandRetries += Punch(PC, Prompt.Target, true) ? 1 : 0;
            return;
        }
        if (Now > Try.FirstAt + (Try.Action == EAction::Double ? .50 : .075))
        {
            Try.bSameHandHeld = Prompt.Hands == 1 && C.Attacks == Try.AttackBaseline;
            if (Punch(PC, Prompt.Target, false)) Try.Hands = 3;
        }
    }

    void SampleBossGuard(AJXWallConcert& C, AJXWallPlayerController& PC)
    {
        if (!C.bAstralBossReady || !bOpened || bBossGuardCompleted) return;
        const double Now = C.Playhead;
        if (BossGuardAt < 0.)
        {
            if (Now < C.AstralBossLandTime + .15) return;
            BossGuardAt = Now;
            PC.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Pressed, 1.f));
            return;
        }
        const double Elapsed = Now - BossGuardAt;
        if (!bBossGuardReleased)
        {
            bBossGuardRaised |= C.bGuard && GuardPresentationRaised(C);
            if (Elapsed < .033) return;
            bBossGuardReleased = true;
            PC.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Released, 0.f));
            return;
        }
        if (Elapsed < .30) return;
        // Use the gameplay timestamps even when a render hitch skips the middle of the hold.
        const double HeldSeconds = C.GuardOff - C.GuardOn;
        bBossGuardCompleted = Expect(bBossGuardRaised && FMath::IsNearlyEqual(HeldSeconds, .18, .002) && !C.bGuard &&
            C.PlayerShieldFX && !C.PlayerShieldFX->IsGuarding() && (!C.WaterShield.IsValid() || !C.WaterShield->IsGuarding()),
            FString::Printf(TEXT("Space tap did not raise, minimum-hold and release the boss phase guard (held %.3f s)"), HeldSeconds));
        if (bBossGuardCompleted)
            UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA space_tap boss pcm=%.3f pressed=%.3f held=1 released=1"), Now, BossGuardAt);
    }

    void SampleScene(AJXWallConcert& C, AJXAstralEyeSky& Sky, AJXAstralSceneTransition& Scene)
    {
        if (bSceneRestored) return;
        const double Now = C.Playhead;
        const double Phase = C.AstralTransitionTime;
        const double Duration = FMath::Max(0., double(Sky.FadeDurationSeconds));
        if (!Expect(IsValid(Scene.PlayPlatform) && !Scene.PlayPlatform->IsHidden(), TEXT("Cube28 is not visible"))) return;
        const FVector Platform = Scene.PlayPlatform->GetActorLocation();
        const auto Collect = [&](const auto& Actors, bool bReveal, bool bFly)
        {
            for (AActor* Actor : Actors)
            {
                if (!IsValid(Actor)) continue;
                if (Actor == Scene.LandingMonolith.Actor.Get()) continue;
                if (Now < Phase && !AuthoredTransforms.Contains(Actor))
                    AuthoredTransforms.Add(Actor, Actor->GetActorTransform());
                if (!Actor->IsHidden() && !SceneEntries.Contains(Actor))
                {
                    const double FirstExpected = bReveal ? Phase + Duration : Phase;
                    if (!Expect(Now + .028 >= FirstExpected,
                        FString::Printf(TEXT("%s visible early pcm=%.3f expected=%.3f"), *Actor->GetName(), Now, FirstExpected))) return false;
                    SceneEntries.Add(Actor, {Now, Actor->GetActorTransform()});
                }
                if (Now < Phase + Duration + .20) continue;
                const auto* Entry = SceneEntries.Find(Actor);
                if (!Expect(Entry && !Actor->IsHidden(), TEXT("scene actor did not arrive by end of fade"))) return false;
                if (bReveal) continue;
                FTransform Final = Actor->GetActorTransform();
                FQuat FirstRotation = Entry->Transform.GetRotation();
                if (const auto* Spin = Scene.SpinActors.FindByPredicate([Actor](const auto& Pose)
                    { return Pose.Actor.Get() == Actor; }))
                {
                    Final.SetRotation(Spin->TransitionRotation);
                    const double Roll = (Entry->Time - Phase) * Spin->DegreesPerSecond;
                    FirstRotation = FRotator(0., 0., Roll).Quaternion().Inverse() * FirstRotation;
                }
                const auto* Authored = AuthoredTransforms.Find(Actor);
                if (!Expect(Authored && Authored->Equals(Final, .20),
                    FString::Printf(TEXT("%s did not return to its authored transform"), *Actor->GetName()))) return false;
                if (Duration <= 0.) continue;
                const FVector Travel = Final.GetLocation() - Entry->Transform.GetLocation();
                if (bFly)
                {
                    const FVector Axis = Scene.GetActorForwardVector();
                    const double Dx = FVector::DotProduct(Travel, Axis);
                    const double Angle = FMath::RadiansToDegrees(Final.GetRotation().AngularDistance(FirstRotation));
                    const FQuat Rotation = Final.GetRotation() * FirstRotation.Inverse();
                    const bool bClockwise = FVector::DotProduct(FVector(Rotation.X,Rotation.Y,Rotation.Z), Axis) * Rotation.W < 0.;
                    if (!Expect(Dx > 5. && (Travel - Axis * Dx).Size() < 2. && Angle > .08 && Angle < 20. && bClockwise,
                        FString::Printf(TEXT("F actor %s did not slide along +X with a small rotation: dx %.1f degrees %.2f"),
                            *Actor->GetName(), Dx, Angle))) return false;
                }
                else if (!Expect(Travel.Z > 5. && Travel.Size2D() < 1.,
                    FString::Printf(TEXT("scene actor %s did not rise vertically"), *Actor->GetName()))) return false;
            }
            return true;
        };
        if (!Collect(Scene.RiseActors, false, false) || !Collect(Scene.FlyInActors, false, true) ||
            !Collect(Scene.RevealOnlyActors, true, false)) return;
        if (Now < Phase + Duration + .20) return;
        const auto VerifyOrder = [&](const auto& Actors, const FVector& Anchor)
        {
            for (const AActor* Near : Actors)
                for (const AActor* Far : Actors)
                {
                    if (!IsValid(Near) || !IsValid(Far) ||
                        Near == Scene.LandingMonolith.Actor.Get() || Far == Scene.LandingMonolith.Actor.Get() ||
                        Near == Scene.RevealPlatform.Get() || Far == Scene.RevealPlatform.Get()) continue;
                    const double Difference = FVector::Dist(Anchor, Far->GetActorLocation()) -
                        FVector::Dist(Anchor, Near->GetActorLocation());
                    if (Difference > 1. && SceneEntries.FindChecked(Far).Time + .05 < SceneEntries.FindChecked(Near).Time)
                        return Expect(false, FString::Printf(TEXT("scene order reversed %s and %s"),
                            *Near->GetName(), *Far->GetName()));
                }
            return true;
        };
        const FVector StreamOrigin = Scene.GetActorLocation();
        if (!VerifyOrder(Scene.RiseActors, Platform) || !VerifyOrder(Scene.FlyInActors, StreamOrigin)) return;
        bSceneRestored = true;
        UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA scenery pcm=%.3f visibleActors=%d priorTransforms=%d"),
            Now, SceneEntries.Num(), AuthoredTransforms.Num());
    }

    void SampleSpinners(AJXWallConcert& C, AJXAstralSceneTransition& Scene)
    {
        if (bSpinsVerified || !bSceneRestored || C.Playhead < C.AstralBossApproachStartTime + 1.) return;
        if (!Expect(Scene.SpinActors.Num() == 3, TEXT("three S1 rotating props were not bound"))) return;
        TArray<double> Speeds;
        for (const auto& Spin : Scene.SpinActors)
        {
            const AActor* Actor = Spin.Actor.Get();
            const double Roll = FMath::Fmod((C.Playhead - C.AstralTransitionTime) * Spin.DegreesPerSecond, 360.);
            const FQuat Expected = FRotator(0., 0., Roll).Quaternion() * Spin.AuthoredRotation;
            if (!Expect(Actor && !Actor->IsHidden() && Actor->GetActorQuat().Equals(Expected, .004),
                TEXT("an S1 prop stopped turning clockwise around world X after it reached its position"))) return;
            Speeds.Add(Spin.DegreesPerSecond);
            UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA spinner name=%s pcm=%.3f roll=%.2f rate=%.2f"),
                *Actor->GetName(), C.Playhead, Roll, Spin.DegreesPerSecond);
        }
        Speeds.Sort();
        bSpinsVerified = Expect(FMath::IsNearlyEqual(Speeds[0], 2.) && FMath::IsNearlyEqual(Speeds[1], 4.) &&
            FMath::IsNearlyEqual(Speeds[2], 6.), TEXT("S1 props were not rotating at their three slow rates"));
        Capture(TEXT("SpinningScenery"));
    }

    void SampleLandingEffects(AJXWallConcert& C, AJXAstralSceneTransition& Scene)
    {
        if (bMonolithComplete && bIvoryReady) return;
        const double Now = C.Playhead;
        const double Land = C.AstralBossLandTime;
        AActor* Monolith = Scene.LandingMonolith.Actor.Get();
        if (!Expect(IsValid(Monolith) && Scene.AuthoredLights.Num() >= 3, TEXT("missing monolith or saved scene lights"))) return;
        int32 AuthoredOn = 0, LiveAtFull = 0, LiveIntermediate = 0, LiveOn = 0;
        bool bIvoryFound = false;
        for (const auto& Authored : Scene.AuthoredLights)
        {
            const auto* Light = Authored.Light.Get();
            if (!Expect(IsValid(Light), TEXT("missing streamed environment light component"))) return;
            if (Authored.Intensity <= UE_SMALL_NUMBER) continue;
            const float Fraction = Light->Intensity / Authored.Intensity;
            if (Authored.bMonolithCue)
            {
                bIvoryFound = true;
                const double Elapsed = Now - C.AstralBossApproachStartTime;
                const double Expected = FMath::SmoothStep(0., 2., Elapsed);
                if (!Expect(FMath::IsNearlyEqual(double(Fraction), Expected, .025),
                    FString::Printf(TEXT("Ivory cut did not match the two-second post-rise ramp at %.3f: %.3f instead of %.3f"),
                        Now, Fraction, Expected))) return;
                if (!bIvoryRamp && Elapsed >= .70 && Elapsed <= 1.4 && Fraction > .15f && Fraction < .9f)
                {
                    bIvoryRamp = true;
                    Capture(TEXT("IvoryRamp"));
                }
                if (!bIvoryReady && Elapsed >= 2. && Fraction >= .998f)
                {
                    bIvoryReady = bIvoryRamp;
                    UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA ivory_light pcm=%.3f elapsed=%.3f intensity=%.1f"),
                        Now, Elapsed, Light->Intensity);
                    Capture(TEXT("IvoryFull"));
                }
                continue;
            }
            ++AuthoredOn;
            LiveOn += Fraction > .004f;
            LiveAtFull += FMath::IsNearlyEqual(Fraction, 1.f, .005f);
            LiveIntermediate += Fraction > .03f && Fraction < .97f;
        }
        if (!Expect(AuthoredOn >= 3 && bIvoryFound, TEXT("cannot verify authored powers for environment lighting and Ivory cut"))) return;
        if (bMonolithComplete) return;
        if (Now + .03 < C.AstralTransitionTime && !Expect(LiveOn == 0, TEXT("transition lights appeared in the opening"))) return;
        if (!C.bAstralBossLanded)
        {
            if (!Expect(Monolith->IsHidden(), TEXT("S2_FaultMonolith appeared before touchdown"))) return;
            if (Now > C.AstralTransitionTime + .55 && Now < Land - .55 && LiveIntermediate == AuthoredOn)
                bLightsRamp = true;
            return;
        }
        if (!bLightsAtLanding)
        {
            if (!Expect(LiveAtFull == AuthoredOn && bLightsRamp,
                FString::Printf(TEXT("scene lights were not restored to their authored powers at landing: full=%d of %d"),
                    LiveAtFull, AuthoredOn))) return;
            bLightsAtLanding = true;
            UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA landing_lighting pcm=%.3f lights=%d authored=1 ramp=1"), Now, AuthoredOn);
        }
        const double Elapsed = Now - Land;
        const FTransform Authored = Scene.LandingMonolith.Final;
        const FVector Offset = Authored.GetLocation() - Monolith->GetActorLocation();
        if (Elapsed > .12 && Elapsed < 1.76 && !Monolith->IsHidden() && Offset.Z > 10. && Offset.Size2D() < 1.)
        {
            bMonolithRise = true;
            if (Elapsed > .74) Capture(TEXT("MonolithRising"));
        }
        if (Now < C.AstralBossApproachStartTime + .023) return;
        bMonolithComplete = Expect(bMonolithRise && !Monolith->IsHidden() && Authored.Equals(Monolith->GetActorTransform(), .22),
            TEXT("S2_FaultMonolith did not rise vertically to its authored pose over the landing hold"));
        if (!bMonolithComplete) return;
        UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA monolith_complete pcm=%.3f elapsed=%.3f z=%.3f"),
            Now, Elapsed, Monolith->GetActorLocation().Z);
        Capture(TEXT("MonolithSettle"));
    }

    void SampleEndgame(AJXWallConcert& C, AJXWallPlayerController& PC)
    {
        if (!bVerifyEndgame || bEndgameVerified || !C.Track || !C.AstralGroundRoute) return;
        if (bBossGuardCompleted && !bEndgameGuard)
        {
            PC.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::SpaceBar, IE_Pressed, 1.f));
            bEndgameGuard = true;
        }
        const FJXAstralGroundRoute& Route = *C.AstralGroundRoute;
        if (!Route.bArrived) return;
        const double Now = C.Playhead;
        const double Scheduled = C.Track->Seconds() - 26.;
        const FVector Local = Route.Frame.InverseTransformPositionNoScale(Route.Point);
        using EFinalRetreat = FJXAstralGroundRoute::EFinalRetreat;
        if (Now < Scheduled - .008)
        {
            if (!Expect(Route.FinalRetreat == EFinalRetreat::Waiting, TEXT("the Boss retreated before the last 26 seconds"))) return;
            const FVector PlayerToBoss = Route.Frame.InverseTransformVectorNoScale(Route.Point - C.BreachBodyAnchor());
            MinBossDepth = FMath::Min(MinBossDepth, PlayerToBoss.X);
            MinBossRange = FMath::Min(MinBossRange, PlayerToBoss.Size2D());
            if (!Expect(MinBossDepth >= FJXAstralGroundRoute::CombatMinDepthCm - 1.,
                FString::Printf(TEXT("Boss cut inside the combat spacing at %.3f: depth=%.1f range=%.1f"), Now, MinBossDepth, MinBossRange))) return;
            if (PlayerToBoss.X < 1600.)
            {
                MinNearSide = FMath::Min(MinNearSide, PlayerToBoss.Y);
                MaxNearSide = FMath::Max(MaxNearSide, PlayerToBoss.Y);
                if (FMath::Abs(PlayerToBoss.Y) > 600.) Capture(PlayerToBoss.Y < 0. ? TEXT("NearLeft") : TEXT("NearRight"));
            }
            if (Scheduled - Now < .25) Capture(TEXT("BeforeRetreat"));
            return;
        }
        if (RetreatSettledAt >= 0.)
        {
            if (!Expect(Local.X >= RetreatedX - 106., TEXT("the Boss cut back toward the player after the late retreat"))) return;
            Capture(TEXT("AfterRetreat"));
            bEndgameVerified = Now >= RetreatSettledAt + 4.;
            return;
        }
        if (RetreatDueAt < 0. && Route.FinalRetreat != EFinalRetreat::Waiting) RetreatDueAt = Now;
        if (RetreatMotionAt < 0. && Route.bRetreatMotionLogged)
        {
            RetreatMotionAt = Now;
            Capture(TEXT("RetreatStarts"));
        }
        if (Route.Station == FJXAstralGroundRoute::EStation::Retreat && Route.PathIndex >= Route.Path.Num())
        {
            const double Travel = Local.X - Route.RetreatStartX;
            if (!Expect(MinBossRange <= 1450. && MinNearSide <= -800. && MaxNearSide >= 800. &&
                MaxNearSide - MinNearSide >= 1750.,
                FString::Printf(TEXT("Boss missed the midfield patrol band: minimumRange=%.1f lateral=[%.1f,%.1f]"),
                    MinBossRange, MinNearSide, MaxNearSide))) return;
            if (!Expect(RetreatDueAt >= Scheduled - .008 && RetreatDueAt <= Scheduled + .35 &&
                RetreatMotionAt >= Scheduled - .008 && RetreatMotionAt <= Scheduled + 1.40 &&
                Travel >= 290. && Travel <= 660.,
                FString::Printf(TEXT("late movement outside requested timing or range: cue=%.3f queued=%.3f motion=%.3f retreat=%.1f near laterals=[%.1f,%.1f]"),
                    Scheduled, RetreatDueAt, RetreatMotionAt, Travel, MinNearSide, MaxNearSide))) return;
            RetreatSettledAt = Now;
            RetreatedX = Local.X;
            UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA late_boss due=%.3f queued=%.3f motion=%.3f settled=%.3f depthDelta=%.1f lateral=[%.1f,%.1f] minimumDepth=%.1f minimumRange=%.1f"),
                Scheduled, RetreatDueAt, RetreatMotionAt, Now, Travel, MinNearSide, MaxNearSide, MinBossDepth, MinBossRange);
            Capture(TEXT("AfterRetreat"));
        }
        else if (Now > Scheduled + 20.)
            Finish(false, TEXT("the late retreat did not finish on a supported platform"));
    }

    void SamplePhase(AJXWallConcert& C, AJXAstralEyeSky& Sky, AB1DualGunActor& Boss, AJXAstralSceneTransition& Scene)
    {
        const double Now = C.Playhead;
        const double Phase = C.AstralTransitionTime;
        const double Duration = FMath::Max(0., double(Sky.FadeDurationSeconds));
        auto* MID = Cast<UMaterialInstanceDynamic>(Sky.SkyMesh->GetMaterial(0));
        if (!Expect(MID != nullptr, TEXT("opening sky material instance missing"))) return;
        const double Opacity = MID->K2_GetScalarParameterValue(TEXT("SkyOpacity"));
        const double SkySeconds = MID->K2_GetScalarParameterValue(TEXT("SongSeconds"));
        const bool bFired = C.BreachVolleys.ContainsByPredicate(
            [](const auto& Volley){return Volley.bLaunched || Volley.bAstralReleased;});
        if (!C.bAstralBossReady && !Expect(!bFired, TEXT("Boss fired before the post-landing pause ended"))) return;
        if (!C.bAstralPlayerOpened && !Expect(!bFired, TEXT("Boss fired before the player opened the room"))) return;
        if (Now + .03 < Phase && !Expect(Boss.IsHidden(), TEXT("Boss visible before the scene transition started"))) return;
        if (!Expect(!Sky.SkyMesh->bHiddenInGame && Opacity > .995 && FMath::IsNearlyEqual(SkySeconds, Now, .15),
            TEXT("the eye sky faded, disappeared or stopped animating during the scene transition"))) return;
        if (!bSkyMid && Duration > 0. && Now >= Phase + Duration * .5)
        {
            bSkyMid = true;
            UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA eye_sky_mid pcm=%.3f phase=%.3f opacity=%.4f"), Now, Phase, Opacity);
            Capture(TEXT("EyeSkyDuringTransition"));
        }
        if (!bSkyContinues && Now > Phase + Duration + .10)
        {
            int32 HiddenDomes = 0;
            for (AActor* Actor : Sky.GetLevel()->Actors)
            {
                if (!IsValid(Actor)) continue;
                const auto* Mesh = Actor->FindComponentByClass<UStaticMeshComponent>();
                const auto* Material = Mesh ? Mesh->GetMaterial(0) : nullptr;
                if (!Material || (Material->GetFName() != TEXT("MI_S2_AstralNight") &&
                    Material->GetFName() != TEXT("M_JX_OutdoorSky_Reality"))) continue;
                if (!Expect(Actor->IsHidden(), TEXT("an alternate sky dome was visible during the round"))) return;
                ++HiddenDomes;
            }
            bSkyContinues = true;
            UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA eye_sky_continues pcm=%.3f materialClock=%.3f alternateDomesHidden=%d"),
                Now, SkySeconds, HiddenDomes);
            Capture(TEXT("EyeSkyAfterTransition"));
        }
        const double Jump = C.AstralBossJumpTime;
        const double Land = C.AstralBossLandTime;
        const double Approach = C.AstralBossApproachStartTime;
        if (Now >= Jump && Now < Land + 1.)
        {
            const FProcMeshSection* Section = Scene.JumpFX->GetProcMeshSection(0);
            if (!Expect(Scene.JumpFX->IsVisible() && Section && !Section->ProcIndexBuffer.IsEmpty() &&
                !Section->bEnableCollision && Scene.JumpFX->GetMaterial(0) &&
                Scene.JumpFX->GetMaterial(0)->GetFName() == TEXT("M_B1_EntranceDischarge"),
                TEXT("Missing entrance discharge or unexpected collidable FX geometry"))) return;
        }
        if (Now >= Approach && !Expect(!Scene.JumpFX->IsVisible() && Scene.JumpFX->GetNumSections() == 0,
            TEXT("Entrance discharge survived into the approach"))) return;
        if (Now >= Jump - .22 && Now < Jump) Capture(TEXT("BossCharge"));
        if (Now >= Land - .24 && Now < Land) Capture(TEXT("BossDescent"));
        if (Now >= Land + .33 && Now < Land + .80) Capture(TEXT("BossGroundArcs"));
        if (!Boss.IsHidden() && Now < Jump)
        {
            FTransform RevealPlatform;
            if (!Expect(Scene.TryGetBossRevealPlatformTransform(RevealPlatform) &&
                FVector::Dist2D(Boss.GetActorLocation(), RevealPlatform.GetLocation()) < 35.,
                TEXT("Boss appeared away from the authored S2_RearAmbulatory platform"))) return;
            if (!BossRevealLocation.IsSet())
            {
                BossRevealLocation = Boss.GetActorLocation();
                UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA boss_reveal pcm=%.3f alpha=%.3f from=%s jumpAt=%.3f"),
                    Now, C.AstralBossRevealAlpha, *BossRevealLocation->ToString(), Jump);
            }
            const double Alpha = C.AstralBossRevealAlpha;
            if (!Expect(Alpha + .005 >= MaxMaterialReveal && Alpha >= -.005 && Alpha <= 1.005,
                TEXT("Boss reveal material did not progress from transparent to opaque"))) return;
            MaxMaterialReveal = FMath::Max(MaxMaterialReveal, Alpha);
            if (Alpha > .14 && Alpha < .86)
            {
                if (!Expect(C.AstralEntranceMIDs.Num() == 3 && !C.AstralEntranceMIDs.ContainsByPredicate([Alpha](const auto& Material)
                    {return !IsValid(Material.Get()) || !FMath::IsNearlyEqual(double(Material->K2_GetScalarParameterValue(
                        TEXT("EntranceVisibility"))), Alpha, .003);}),
                    TEXT("Boss body and both weapon materials did not receive the reveal opacity"))) return;
                bPartialMaterialReveal = true;
            }
            if (Alpha > .45) Capture(TEXT("BossReveal"));
            if (Alpha > .97) Capture(TEXT("BossReadyToJump"));
        }
        if (!Boss.IsHidden() && Now >= Jump && !C.bAstralBossLanded && BossRevealLocation.IsSet())
        {
            const FVector Position = Boss.GetActorLocation();
            const FVector Takeoff = C.AstralBossTakeoffTransform.GetLocation();
            const double Alpha = FMath::Clamp((Now - Jump) / FMath::Max(.001, Land - Jump), 0., 1.);
            const double StraightZ = FMath::Lerp(Takeoff.Z, C.AstralBossLandedTransform.GetLocation().Z, Alpha);
            JumpTravel = FMath::Max(JumpTravel, FVector::Dist2D(Position, Takeoff));
            JumpApexAbovePlatforms = FMath::Max(JumpApexAbovePlatforms, Position.Z - StraightZ);
            bSawBossDrop |= JumpTravel > 75. && JumpApexAbovePlatforms > 28.;
            if (Alpha >= .35 && Alpha < .75) Capture(TEXT("BossJump"));
        }
        if (C.bAstralBossLanded && !BossTouchdownLocation.IsSet())
        {
            if (!Expect(bSawBossDrop && bPartialMaterialReveal && C.AstralBossRevealAlpha >= .99 &&
                C.AstralEntranceMIDs.IsEmpty() && C.AstralEntranceOriginals.IsEmpty() && Now + .035 >= Land,
                FString::Printf(TEXT("Boss did not complete its visible rear-to-front jump: travel=%.1f apex=%.1f reveal=%.2f"),
                    JumpTravel, JumpApexAbovePlatforms, C.AstralBossRevealAlpha))) return;
            const FTransform ExpectedLanding = C.AstralBossAuthoredPose * Scene.GetActorTransform();
            if (!Expect(Boss.GetActorTransform().Equals(ExpectedLanding, .50),
                FString::Printf(TEXT("Boss did not land at its saved actor transform: pose=%s expected=%s"),
                    *Boss.GetActorTransform().ToString(), *ExpectedLanding.ToString()))) return;
            BossTouchdownLocation = Boss.GetActorLocation();
            UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA boss_landed pcm=%.3f phase=%.3f location=%s runAt=%.3f arcHeight=%.1f travel=%.1f"),
                Now, Phase, *BossTouchdownLocation->ToString(), Approach, JumpApexAbovePlatforms, JumpTravel);
            Capture(TEXT("BossLanding"));
        }
        if (BossTouchdownLocation.IsSet() && Now + .035 < Approach)
        {
            if (!Expect(!C.bAstralBossReady && FVector::Dist2D(Boss.GetActorLocation(), BossTouchdownLocation.GetValue()) < 4.,
                TEXT("Boss moved or enabled combat before the two-second landing hold"))) return;
        }
        if (C.bAstralBossReady && !bBossReady)
        {
            bBossReady = Expect(BossTouchdownLocation.IsSet() && Now + .03 >= Approach && FMath::IsNearlyEqual(Approach - Land, 2., .04),
                TEXT("Boss approach did not begin after the two-second hold"));
            if (!bBossReady) return;
            const double Shift = FVector::Dist(Boss.GetActorLocation(), BossTouchdownLocation.GetValue());
            const double MaxStep = 85. + FMath::Max(0., Now - Approach) * 2400.;
            if (!Expect(Shift <= MaxStep,
                FString::Printf(TEXT("Boss teleported at the start of the run: shift=%.1f threshold=%.1f"), Shift, MaxStep))) return;
            UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA boss_approach pcm=%.3f deltaAfterLand=%.3f fromLanding=%.1f"),
                Now, Approach - Land, Shift);
        }
        if (bBossReady)
        {
            FName Surface;
            int32 Kind;
            FVector Point;
            bool bAirborne, bBreached, bNear;
            if (!Expect(C.GetAstralGroundSample(Surface, Kind, Point, bAirborne, bBreached, bNear),
                TEXT("Boss route has no real terrain support"))) return;
            if (!bNear && !Expect(!bFired && !C.IsBreachBossCombatOpen() && C.BreachVolleys.IsEmpty(),
                TEXT("Boss prepared or fired an attack before reaching the arena"))) return;
            if (bNear && !bReachedArena)
            {
                if (!Expect(C.IsBreachBossCombatOpen(), TEXT("combat remained locked after the run"))) return;
                const double Range = FVector::Dist2D(Point,C.BreachBodyAnchor());
                if (!Expect(Range <= 2200.,FString::Printf(TEXT("first combat position still distant: %.2f cm"),Range))) return;
                bReachedArena = true;
                ReachedArenaAt = Now;
                UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA boss_arrived pcm=%.3f surface=%s pathMoved=%d rangeCm=%.1f"),
                    Now, *Surface.ToString(), bSawApproachMove, Range);
                Capture(TEXT("BossAtArena"));
            }
            if (!bNear && !bSawApproachMove && Boss.GetBossState() == EB1BossState::Running &&
                FVector::Dist2D(Boss.GetActorLocation(), BossTouchdownLocation.GetValue()) > 48.)
            {
                bSawApproachMove = true;
                UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA boss_run pcm=%.3f surface=%s"), Now, *Surface.ToString());
            }
            for (const auto& Volley : C.BreachVolleys)
            {
                if (!C.Notes.IsValidIndex(Volley.Cue)) continue;
                const auto& Note = C.Notes[Volley.Cue];
                if (!bFirstGuardAtArena && !Note.Attack && !Volley.bGuardCounterCore && Volley.bAstralReleased)
                {
                    const double Beat = C.GuardPerfectCueTime(Volley.Arrival);
                    if (!Expect(bNear && Beat - ReachedArenaAt >= 1.5 &&
                        (C.ManualBeats.IsEmpty() || C.ManualBeats[0].Lane != 0 || FMath::IsNearlyEqual(C.ManualBeats[0].Time,Beat,.00001)),
                        TEXT("first shield did not match the chart or lost its warning"))) return;
                    bFirstGuardAtArena = true;
                    UE_LOG(LogTemp,Display,TEXT("JX_PHASE_QA first_guard reached=%.6f beat=%.6f arrival=%.6f"),
                        ReachedArenaAt,Beat,Volley.Arrival);
                    Capture(TEXT("FirstGuard"));
                }
                if (bNear && Note.Attack && C.AllowsAstralBossPunch(Volley.Cue) && Volley.Warning >= ReachedArenaAt - .05 &&
                    Now >= FMath::Max(ReachedArenaAt, C.BreachAttackPreview(Note)) + .115)
                    bNormalBattleCue = true;
            }
        }
        if (bNormalBattleCue && bFired && !bCombatVerified)
        {
            bCombatVerified = true;
            UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA normal_battle pcm=%.3f reached=%.3f"), Now, ReachedArenaAt);
        }
        if (bCombatVerified && (!bVerifyEndgame || bEndgameVerified))
        {
            const bool bApproachRhythmOK = bFirstGuardAtArena;
            const bool bVariedStops = RecordedStops.Num() >= 6 && MaxEyeDepth - MinEyeDepth >= 22. &&
                MaxEyeSide - MinEyeSide >= 18. && MaxEyeHeight - MinEyeHeight >= 10.;
            UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA eye_stops_final n=%d depth=[%.1f,%.1f] sideways=[%.1f,%.1f] height=[%.1f,%.1f]"),
                RecordedStops.Num(), MinEyeDepth, MaxEyeDepth, MinEyeSide, MaxEyeSide, MinEyeHeight, MaxEyeHeight);
            Finish(bOpened && bOpeningTopology && bLaterImpact && bWallIntroVerified && FirstPromptLead >= 2.43 &&
                bFirstEyeWaiting && bFirstEyeMoving && bFirstEyeAtBeat && bVariedStops && bCountdownShrank && CountInSteps == 0x0e &&
                bSingle && bDouble && bMiss && bDissolve && bEyeArrived && (bSkyMid || Duration <= 0.) &&
                bSkyContinues && bSceneRestored && bSawBossDrop && bBossReady && bBossGuardCompleted &&
                bLightsAtLanding && bMonolithComplete && bIvoryReady && bSpinsVerified && bSawApproachMove && bApproachRhythmOK && bReachedArena &&
                AirPunches == 3 && (bEditedCueVerified || ExpectedEyeSample < 0),
                FString::Printf(TEXT("phase=%.3f pcm=%.3f hp=%d attacks=%d misses=%d offbeat=%d space=%d editedCue=%d connected=%d followup=%d intro=%d early=%.3f variedStops=%d lights=%d monolith=%d firstGuardAtArena=%d arena=%d firstGuide=%d firstMove=%d firstStop=%d spins=%d ivory=%d endgame=%d pathMoved=%d countdown=%d countIn=%d dissolve=%d"),
                    Phase, Now, C.PlayerHP, C.Attacks, C.Misses, AirPunches, bBossGuardCompleted, bEditedCueVerified,
                    bOpeningTopology, bLaterImpact, bWallIntroVerified, FirstPromptLead, bVariedStops,
                    bLightsAtLanding, bMonolithComplete, bFirstGuardAtArena, bReachedArena,
                    bFirstEyeWaiting, bFirstEyeMoving, bFirstEyeAtBeat, bSpinsVerified, bIvoryReady, bEndgameVerified,
                    bSawApproachMove, bCountdownShrank, int32(CountInSteps), bDissolve));
        }
        else if (!bCombatVerified && Now > Land + 40. && Land > 0.)
            Finish(false, TEXT("Boss did not reach the front station and enter combat after the approach"));
    }

    void Tick()
    {
        if (bFinished || !GEngine) return;
        if (FPlatformTime::Seconds() - StartReal > 180.)
        {
            Finish(false, TEXT("timed out following the live music clock"));
            return;
        }
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
        {
            UWorld* World = Context.World();
            if (!World || (World->WorldType != EWorldType::Game && World->WorldType != EWorldType::PIE) || !World->HasBegunPlay()) continue;
            auto* Mode = World->GetAuthGameMode<AJXWallMode>();
            auto* PC = Cast<AJXWallPlayerController>(World->GetFirstPlayerController());
            if (!Mode || !Mode->Concert || !PC) continue;
            AJXWallConcert& C = *Mode->Concert;
            if (bCheckRecorder && !bSelected && C.State == AJXWallConcert::EState::Songs)
            {
                C.OpenChartRecorder(1);
                if (!Expect(C.State == AJXWallConcert::EState::ChartAuthor && C.Track.IsValid(),
                    TEXT("could not open the Astral recorder"))) return;
                const int32 Slot = C.CityRecordedMarks.IndexOfByPredicate([this](const auto& Mark)
                    { return Mark.Sample == ExpectedEyeSample && Mark.Lane() == 2; });
                if (!Expect(Slot != INDEX_NONE,TEXT("missing edited double in the recorder"))) return;
                const int32 Count = C.CityRecordedMarks.Num();
                C.ChartSelection = Slot;
                C.ChartRecorderKey(EKeys::Delete);
                C.SeekChartRecorder(double(ExpectedEyeSample)/C.Track->Rate,false);
                C.AddChartMark(0,C.Playhead);
                C.AddChartMark(2,C.ChartWindow.MobEnd);
                C.AddChartMark(0,C.ChartWindow.BossStart-.001);
                C.ChartRecorderKey(EKeys::M);
                if (!Expect(C.CityRecordedMarks.Num()==Count && C.CityRecordedMarks.Last().Sample==ExpectedEyeSample &&
                    C.CityRecordedMarks.Last().Lane()==2,TEXT("incorrect recorder beat filtering"))) return;
                UE_LOG(LogTemp,Display,TEXT("JX_PHASE_QA recorder points=%d sample=%lld end=%.3f boss=%.3f"),
                    Count,ExpectedEyeSample,C.ChartWindow.MobEnd,C.ChartWindow.BossStart);
                Capture(TEXT("EditedDouble"));
                bSelected=true;
                return;
            }
            if (bCheckRecorder && bSelected && C.State==AJXWallConcert::EState::ChartAuthor)
            {
                if (FScreenshotRequest::IsScreenshotRequested()) return;
                // Discard this temporary edit. Production recordings are never written by this test.
                C.ChartRecorderKey(EKeys::T);
                C.ChartRecorderKey(EKeys::T);
                bCheckRecorder=bSelected=false;
                return;
            }
            if (!bSelected && C.State == AJXWallConcert::EState::Songs)
            {
                bSelected = true;
                C.InputKey(EKeys::One);
            }
            if (!bStarted && C.State == AJXWallConcert::EState::Rules)
            {
                if (!Expect(C.IsAstralBossStage(), TEXT("not in Astral rules"))) return;
                bStarted = true;
                C.InputKey(EKeys::Enter);
            }
            if (RequestedTransition >= 0. && !bCheckedConfig && C.State == AJXWallConcert::EState::Loading &&
                C.Stream && C.Stream->GetLoadedLevel())
            {
                for (AActor* Actor : C.Stream->GetLoadedLevel()->Actors)
                    if (auto* Sky = Cast<AJXAstralEyeSky>(Actor)) Sky->FadeStartSeconds = float(RequestedTransition);
            }
            if (!bStarted || !C.IsAstralBossStage()) continue;
            if (C.State == AJXWallConcert::EState::CityDefeated)
            {
                Finish(false, TEXT("player defeated before the end of the phase proof"));
                return;
            }
            if (C.State != AJXWallConcert::EState::Playing || C.bAwaitingPCM) continue;
            AJXAstralEyeSky* Sky = C.AstralEyeSky.Get();
            AB1DualGunActor* Boss = C.GetAstralBoss();
            AJXAstralOculusSwarm* Eyes = C.AstralOculus.Get();
            AJXAstralSceneTransition* Scene = nullptr;
            if (const ULevel* Level = Sky ? Sky->GetLevel() : nullptr)
                for (AActor* Actor : Level->Actors)
                    if ((Scene = Cast<AJXAstralSceneTransition>(Actor))) break;
            if (!Expect(Sky && Boss && Eyes && Scene, TEXT("streamed sky, Boss, eye swarm or scenery controller missing"))) return;
            if (!bCheckedConfig)
            {
                const double Expected = RequestedTransition >= 0. ? RequestedTransition : 60.;
                if (!Expect(FMath::IsNearlyEqual(C.AstralTransitionTime, Expected, .02),
                    FString::Printf(TEXT("phase did not take the edited sky setting expected=%.3f actual=%.3f"),
                        Expected, C.AstralTransitionTime))) return;
                if (ExpectedEyeSample >= 0)
                {
                    const double T = double(ExpectedEyeSample)/C.Track->Rate;
                    if (!Expect(C.ChartWindow.Accepts(T,2) && !C.ChartWindow.Accepts(T,0) &&
                        !C.ChartWindow.Accepts(C.ChartWindow.MobEnd,2) && C.ChartWindow.Accepts(C.ChartWindow.BossStart,0),
                        TEXT("recording window rejected the edited eye or admitted a transition beat"))) return;
                }
                if (!Expect(!C.ManualBeats.ContainsByPredicate([&](const auto& Beat)
                    {return Beat.Lane == 0 && Beat.Time < C.AstralTransitionTime;}),
                    TEXT("a defense mark remained in the pre-Boss runtime chart"))) return;
                if (!Expect(!C.AstralEyeBeats.ContainsByPredicate([](const auto& Beat) {return Beat.Time < 15.;}),
                    TEXT("a gameplay rhythm mark remained in the wall-only opening"))) return;
                bCheckedConfig = true;
                OpeningHP = C.PlayerHP;
                OriginalAim = PC->GetControlRotation();
                if (!SnapshotIntactRoom(C)) return;
            }
            SampleOpening(C, *PC);
            if (!bFinished) SampleScene(C, *Sky, *Scene);
            if (!bFinished) SampleAirPunches(C, *PC);
            if (!bFinished && bOpened) SampleLaterFracture(C, *PC);
            if (!bFinished && bLaterImpact && C.Playhead < 3.83) Capture(TEXT("BreachSettled"));
            if (!bFinished) SampleWallIntro(C, *Eyes);
            if (!bFinished && bOpened && C.Playhead >= 15. && C.Playhead < C.ChartWindow.MobEnd + 1.2) SampleEyes(C, *PC, *Eyes);
            if (C.Playhead >= C.ChartWindow.MobEnd + 1.2 && OriginalAim.IsSet())
            {
                PC->SetControlRotation(OriginalAim.GetValue());
                OriginalAim.Reset();
            }
            if (!bFinished) SampleBossGuard(C, *PC);
            if (!bFinished) SampleLandingEffects(C, *Scene);
            if (!bFinished) SampleSpinners(C, *Scene);
            if (!bFinished) SampleEndgame(C, *PC);
            if (!bFinished) SamplePhase(C, *Sky, *Boss, *Scene);
            return;
        }
    }
};

namespace
{
const FDelegateHandle RegisterAstralPhaseQA = FCoreDelegates::OnFEngineLoopInitComplete.AddLambda([]
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("JXAstralPhaseQA"))) return;
    static FJXAstralPhaseRegression Proof;
    FParse::Value(FCommandLine::Get(), TEXT("JXPhaseCapture="), Proof.CaptureBase);
    FParse::Value(FCommandLine::Get(), TEXT("JXPhaseTransition="), Proof.RequestedTransition);
    FParse::Value(FCommandLine::Get(), TEXT("JXPhaseHoldOpeningUntil="), Proof.HoldOpeningUntil);
    FParse::Value(FCommandLine::Get(), TEXT("JXPhaseExpectedEyeSample="), Proof.ExpectedEyeSample);
    Proof.bCheckRecorder = FParse::Param(FCommandLine::Get(), TEXT("JXAstralRecorderQA"));
    Proof.bVerifyEndgame = FParse::Param(FCommandLine::Get(), TEXT("JXPhaseEndgame"));
    Proof.StartReal = FPlatformTime::Seconds();
    FApp::SetUnfocusedVolumeMultiplier(1.f);
    UE_LOG(LogTemp, Display, TEXT("JX_PHASE_QA armed transitionOverride=%.3f holdOpening=%.3f"),
        Proof.RequestedTransition, Proof.HoldOpeningUntil);
    FCoreDelegates::OnEndFrame.AddLambda([] { Proof.Tick(); });
});
}
#endif
