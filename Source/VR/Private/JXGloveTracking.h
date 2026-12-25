#pragma once

#include "CoreMinimal.h"

class UObject;

/** Local presentation and pose input only. The concert owns all combat decisions. */
struct FJXGloveTracking
{
    enum class EGesture : uint8 { Punch, Push, Throw };

    static bool IsVirtualDevice()
    {
#if PLATFORM_ANDROID && !UE_BUILD_SHIPPING
        static const bool bSimulator=FPlatformMisc::GetDeviceModel().Contains(TEXT("x86"));
        return bSimulator;
#else
        return false;
#endif
    }
    // World-space left / right. Axis points from the wrist towards the knuckles.
    bool bValid[2] = {};
    FVector Wrist[2] = {FVector::ZeroVector, FVector::ZeroVector};
    FVector Axis[2] = {FVector::UpVector, FVector::UpVector};
    // Guard detection still uses the unmodified wrist joints.
    FVector FistCenter[2] = {};
    // Only the current OpenXR hand frame. Controller poses have no silhouette.
    TArray<FVector> LiveJoints[2];
    TArray<float> LiveRadii[2];
    bool HasHand(int32 Side) const { return IsFresh(Side) && !LiveJoints[Side].IsEmpty(); }
    FVector Dorsal[2] = {};
    double Grip[2] = {-1.,-1.};
    double Pinch[2] = {};
    double UnitsPerCm = 1.;
    struct FReach
    {
        double Last=0, Travel=0, Peak=0;
        bool Valid=false, Extended=false;
        // Measure extension relative to the eyes, so stepping forward is not a punch.
        // Require retraction before another strike. No samples are carried across tracking loss.
        bool Strike(double Cm,float Dt)
        {
            if(!Valid||Dt<=0||Dt>.12f){Valid=true;Last=Cm;Travel=0;Extended=false;return false;}
            const double Delta=Cm-Last;
            Last=Cm;
            if(Extended)
            {
                Peak=FMath::Max(Peak,Cm);
                if(Peak-Cm>=7.)Extended=false;
                return false;
            }
            Travel=FMath::Max(0.,Travel+Delta-18.*Dt);
            if(Travel<9. || Delta<40.*Dt || Cm<21.)return false;
            Peak=Cm;
            Extended=true;
            Travel=0;
            return true;
        }
    };
    bool bRaised = false;
    bool bPalmReach = PLATFORM_ANDROID != 0;
    bool IsFresh(int32 Side) const { return Side>=0 && Side<2 && bValid[Side] && LostSeconds[Side]==0.f; }
    bool IsCradling(int32 Side) const;
    bool Attack(int32 Side, EGesture Gesture, const FVector& Eye, const FVector& Forward, float DeltaSeconds);
    void ResetAttack(int32 Side);

    // Project both the reticle and punch along the same sight line, at room scale.
    TOptional<FVector> AimPoint(int32 Side) const
    {
        if (Side < 0 || Side >= 2 || !bValid[Side]) return {};
        // A vertical palm's knuckles point at the ceiling. Both casts use gaze.
        if (bSeenHand && CastAim.IsSet()) return CastAim;
        return FistCenter[Side] + Axis[Side] * (200. * UnitsPerCm);
    }

    void Update(UObject* Context, const FVector& Eye, const FRotator& View, float DeltaSeconds,
        EGesture Gesture = EGesture::Punch);
    void Reset();

    // The same path is usable in desktop tests. Pass {} for a missing hand.
    struct FHandSample
    {
        FVector Wrist = FVector::ZeroVector;
        FVector Axis = FVector::ZeroVector;
        FVector FistOffset = FVector::ZeroVector;
        FVector Back = FVector::ZeroVector;
        double Curl = -1.;
        double Touch = 0.;
        bool bController = false;
    };
    void UpdateSamples(const FVector& Eye, const FRotator& View, float DeltaSeconds,
        const FHandSample& Left, const FHandSample& Right, double WorldToMeters = 100.,
        EGesture Gesture = EGesture::Punch);

private:
    struct FAttackState
    {
        EGesture Gesture = EGesture::Punch;
        FReach Punch;
        FVector PreviousCm = FVector::ZeroVector;
        double TravelCm = 0.;
        FVector PreviousWaterWristCm = FVector::ZeroVector;
        double WaterRoomTravelCm = 0.;
        float CarrySeconds = 0.f;
        bool bValid = false;
        bool bExtended = false;
    };
    FAttackState Attacks[2];
    bool IsPushPose(int32 Side, const FVector& Forward) const;
    bool IsCupPose(int32 Side) const;
    TOptional<FVector> CastAim;
    bool bSeenHand = false;
    float LostSeconds[2] = {};
    float LoweredSeconds = 0.f;
};
