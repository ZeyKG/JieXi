#pragma once

#include "JXAstralGroundSurface.h"

struct FJXAstralGroundRoute
{
    static constexpr double CombatMinDepthCm = 1150.;

    struct FEdge
    {
        int32 To;
        float ArcHeight;
    };
    struct FNode
    {
        FVector Point;
        int32 Surface;
        TArray<FEdge> Edges;
    };
    enum class EStation { Near, Retreat };
    enum class EFinalRetreat { Waiting, FinishingStep, Choosing, Assigned };

    FJXAstralGroundSurfaces Geometry;
    TArray<FVector> PosedContacts;
#if WITH_EDITOR
    double LastFloorAudit=-1.;
#endif
    FVector AuthoredWorld=FVector::ZeroVector;
    FTransform Frame;
    FVector2D RoomExtent;
    TArray<FNode> Nodes;
    TArray<int32> Path;
    FIntPoint CombatCrossing{INDEX_NONE, INDEX_NONE};
    FRandomStream Random;
    int32 Current=INDEX_NONE, Goal=INDEX_NONE, Entrance=INDEX_NONE, NearStation=INDEX_NONE, PathIndex=0;
    int32 Support=INDEX_NONE, DestinationCount=0, JumpCount=0, JumpVariant=0;
    FVector Point=FVector::ZeroVector;
    double BoutSideDirection=0.;
    double Along=0., JumpPhase=-1., JumpDuration=0., Arc=0., LastTime=-1., WaitUntil=0.;
    double PlayerHoldStart=-1., Stance=53.;
    double RetreatStartX=0., FinalPatrolX=0.;
    int32 NearVisits=0, NextSide=1;
    EStation Station=EStation::Near;
    EFinalRetreat FinalRetreat=EFinalRetreat::Waiting;
    double CurrentSpeed=0., GroundDistanceSinceHold=0., LateralDistanceSinceHold=0., LastPrinted=-1.;
    bool bBreached=false, bArrived=false, bInAir=false, bRetreatMotionLogged=false;

    bool Build(ULevel* Level, const FTransform& Room, FVector2D Extent, FVector PlacedWorld, double BodyScale=2.);
    void FindPaths(int32 From, bool bOpening, TArray<double>& Cost, TArray<int32>& Parent, double MinCombatX = 0.) const;
    void ResetTravelBudget();
    void HoldStation(double SongTime, double Beat,bool bAtStation=false);
    bool ChooseDestination(double SongTime,const FVector& Player);
    bool InsideRoom(FVector2D XY) const;
    int32 Top(FVector2D XY, double& Z) const;
    bool Walkable(int32 From, int32 To) const;
    double JumpArc(int32 From, int32 To) const;
    void Link(int32 A, int32 B, double Height);
    EJXAstralSurfaceKind Kind(int32 Node) const { return Geometry.Surfaces[Nodes[Node].Surface].Kind; }
};
