#pragma once

#include "CoreMinimal.h"

enum class EJXRoomObstacleKind : uint8
{
    Wall,
    Furniture
};

struct FJXRoomMeasurement
{
    // Providers convert to Unreal's XY horizontal, Z-up tracking coordinates in metres.
    FVector CenterMeters = FVector::ZeroVector;
    FQuat Rotation = FQuat::Identity;
    // Full lengths in the box's local axes. A wall plane has depth (Y) zero.
    FVector SizeMeters = FVector::ZeroVector;
    EJXRoomObstacleKind Kind = EJXRoomObstacleKind::Furniture;
};

struct FJXScannedBox
{
    FTransform TrackingPose = FTransform::Identity;
    FVector Size = FVector::ZeroVector;
};

namespace JXRoomGeometry
{
    // Returns the upright bounds in Unreal tracking units. Failure leaves OutBox unchanged.
    VR_API bool MakeBox(const FJXRoomMeasurement& Measurement, double WorldToMeters, FJXScannedBox& OutBox);
}
