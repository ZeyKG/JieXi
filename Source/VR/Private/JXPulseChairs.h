#pragma once
#include "JXXRInteraction.h"
#include "CoreMinimal.h"

class UStaticMeshComponent;
class USkeletalMeshComponent;
class USceneComponent;
class UStaticMesh;
class UAnimSequenceBase;
class UMaterialInstanceDynamic;
class UNiagaraComponent;

// All clock values are PCM seconds. The streamed level owns the actors and components.
struct FJXPulseChairs
{
    static constexpr int32 OuterCount = 12;
    static constexpr int32 Count = OuterCount + 11;
    struct FSeat
    {
        TWeakObjectPtr<UStaticMeshComponent> Mesh;
        FTransform Home, Rest;
    };
    struct FFlight
    {
        int32 Cue = INDEX_NONE, Slot = INDEX_NONE;
        TWeakObjectPtr<UStaticMeshComponent> Mesh;
        // Poses are centred on the visible mesh. Beat is the only arrival clock.
        FTransform Source, Cocked, Stop;
        FTransform Sample(double Time) const;
        FVector Aim = FVector::ZeroVector;
        double Spin = 0., Input = -1.;
        int32 Hand = INDEX_NONE;
        bool bDouble = false;
        uint8 Hands = 0;
        // Match the other two opening swarms. Grade the first hand, then allow the other hand to finish.
        double Deadline(double Late) const { return bDouble && Hands ? FMath::Max(Beat,Input+(PLATFORM_ANDROID ? JXXRInteraction::PairSeconds : .80)) : Beat+Late; }
        FVector Center = FVector::ZeroVector;
        double Start = 0., Launch = 0., Beat = 0., Preview = 0., Hit = -1.;
        bool bLaunched = false, bMiss = false, bScored = false;
    };
    FSeat Seats[Count];
    TArray<int32> Queue;
    TArray<FFlight> Flights;
    TWeakObjectPtr<USceneComponent> Hub, Outer, Inner;
    TWeakObjectPtr<UStaticMeshComponent> Core;
    TWeakObjectPtr<UStaticMesh> Warped[2];
    TWeakObjectPtr<UAnimSequenceBase> Idle, Death, WindLift;
    TWeakObjectPtr<UMaterialInstanceDynamic> WindCoat;
    TWeakObjectPtr<UNiagaraComponent> Storm;
    FRandomStream Rand;
    FVector RiseFrom, Summit, Landing, FallFrom, FallTo;
    double Begin = 0., Combat = 0., FirstBossBeat = 0., DeathAt = -1., FirstChair = -1.;
    static constexpr double FallSeconds = .69;
    static constexpr double GroundHold = .55;
    // T6_2's last ground marks fade out just before the emitters expire.
    static constexpr double WindEnd = 9.288;
    static constexpr double LiftSeconds = WindEnd - GroundHold;
    static constexpr double LiftHeightCm = 950.;
    double DaisSurfaceZ = 0., WindAge = -1., LastWindTime = -1.;
    bool bWindFinale = false;
    int32 Next = 0, NumChairs = 0, Sent = 0, Hits = 0, Skipped = 0;
    bool bAssembling = false, bAttached = false, bStarted = false, bOnRoute = false, bFallen = false;
};
