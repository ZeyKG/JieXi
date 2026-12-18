#include "JXAstralGroundRoute.h"

namespace
{
using EKind = EJXAstralSurfaceKind;
constexpr double GridCm=210.;
constexpr double FootRoom=53.;
constexpr double HighLandingInset=150.;
constexpr double StepCm=27.;
constexpr double IntroBridgeLimitCm=3400.;
constexpr double NearDepthMinCm=1180.;
constexpr double NearDepthMaxCm=1350.;
constexpr double NearSideMinCm=990.;
constexpr double NearSideMaxCm=1120.;
constexpr double NearRangeBiasCm=1750.;
constexpr double CombatCrossingDepthCm=1260.;
}

bool FJXAstralGroundRoute::InsideRoom(FVector2D XY) const
{
    const FVector Local=Frame.InverseTransformPositionNoScale(FVector(XY,Frame.GetLocation().Z));
    return FMath::Abs(Local.X)<RoomExtent.X && FMath::Abs(Local.Y)<RoomExtent.Y;
}

int32 FJXAstralGroundRoute::Top(FVector2D XY, double& Z) const
{
    return Geometry.TopAt(XY,Z);
}

bool FJXAstralGroundRoute::Walkable(int32 From, int32 To) const
{
    const FNode& A=Nodes[From];
    const FNode& B=Nodes[To];
    const bool bHigh=Kind(From)==EKind::Ground2;
    if(bHigh!=(Kind(To)==EKind::Ground2))return false;
    const int32 Count=FMath::Max(1,FMath::CeilToInt(FVector::Dist2D(A.Point,B.Point)/24.));
    double Previous=A.Point.Z;
    for(int32 I=1;I<=Count;++I)
    {
        const FVector2D XY(FMath::Lerp(A.Point,B.Point,double(I)/Count));
        if(InsideRoom(XY))return false;
        double H;
        const int32 S=Top(XY,H);
        if(S==INDEX_NONE || Geometry.Surfaces[S].Kind==EKind::Ground3 ||
            bHigh!=(Geometry.Surfaces[S].Kind==EKind::Ground2) || FMath::Abs(H-Previous)>StepCm)return false;
        // A moving foot can bridge a stair riser; an unsupported ledge beside a path cannot.
        for(const FVector2D& Offset : {FVector2D(FootRoom,0),FVector2D(-FootRoom,0),FVector2D(0,FootRoom),FVector2D(0,-FootRoom)})
        {
            double Rim;
            const int32 Other=Top(XY+Offset,Rim);
            if(Other==INDEX_NONE || Geometry.Surfaces[Other].Kind==EKind::Ground3 || FMath::Abs(H-Rim)>StepCm*1.9)return false;
        }
        Previous=H;
    }
    return true;
}

double FJXAstralGroundRoute::JumpArc(int32 From, int32 To) const
{
    const FVector A=Nodes[From].Point, B=Nodes[To].Point;
    const double Dist=FVector::Dist2D(A,B);
    double Height=FMath::Max3(105.,Dist*.19,FMath::Abs(B.Z-A.Z)*.55+65.);
    const int32 Steps=FMath::Max(4,FMath::CeilToInt(Dist/35.));
    for(int32 I=1;I<Steps;++I)
    {
        const double T=double(I)/Steps;
        const FVector P=FMath::Lerp(A,B,T);
        if(InsideRoom(FVector2D(P)))return 0.;
        for(const FVector2D& Offset : {FVector2D::ZeroVector,FVector2D(42,0),FVector2D(-42,0),FVector2D(0,42),FVector2D(0,-42)})
        {
            double H;
            const int32 S=Top(FVector2D(P)+Offset,H);
            if(S==INDEX_NONE)continue;
            if(Geometry.Surfaces[S].Kind==EKind::Ground3)return 0.;
            Height=FMath::Max(Height,(H-P.Z)/(4.*T*(1.-T))+36.);
        }
        if(Height>1050.)return 0.;
    }
    return Height;
}

void FJXAstralGroundRoute::Link(int32 A,int32 B,double Height)
{
    if(A==B || Nodes[A].Edges.ContainsByPredicate([B](const FEdge& Edge){return Edge.To==B;}))return;
    Nodes[A].Edges.Add({B,float(Height)});
    Nodes[B].Edges.Add({A,float(Height)});
}

bool FJXAstralGroundRoute::Build(ULevel* Level,const FTransform& Room,FVector2D Extent,FVector PlacedWorld,double BodyScale)
{
    if(!Geometry.Build(Level))return false;
    Frame=FTransform(Room.GetRotation(),Room.GetLocation());
    RoomExtent=Extent+FVector2D(160.,160.);
    TMap<FIntPoint,int32> Cells;
    TArray<TArray<int32>> BySurface;
    BySurface.SetNum(Geometry.Surfaces.Num());
    auto Add=[&](FVector2D XY,int32 S,double Margin) -> int32
    {
        double Z;
        if(InsideRoom(XY) || !Geometry.SupportAt(S,XY,Z,Margin))return INDEX_NONE;
        const int32 Id=Nodes.Add({FVector(XY,Z),S,{}});
        BySurface[S].Add(Id);
        return Id;
    };
    for(int32 S=0;S<Geometry.Surfaces.Num();++S)
    {
        const FJXAstralGroundSurface& Surface=Geometry.Surfaces[S];
        if(Surface.Kind==EKind::Ground3)continue;
        // Anchor the lattice to the streamed arena so stage calibration can translate or turn the room.
        const FBox Bounds=Surface.Bounds.TransformBy(Frame.Inverse());
        for(int32 X=FMath::CeilToInt(Bounds.Min.X/GridCm);X<=FMath::FloorToInt(Bounds.Max.X/GridCm);++X)
        for(int32 Y=FMath::CeilToInt(Bounds.Min.Y/GridCm);Y<=FMath::FloorToInt(Bounds.Max.Y/GridCm);++Y)
        {
            const FIntPoint Key(X,Y);
            if(Cells.Contains(Key))continue;
            const FVector GridPoint=Frame.TransformPositionNoScale(FVector(X*GridCm,Y*GridCm,0.));
            const double Margin=Surface.Kind==EKind::Ground2?HighLandingInset:FootRoom;
            const int32 Id=Add(FVector2D(GridPoint),S,Margin);
            if(Id!=INDEX_NONE)Cells.Add(Key,Id);
        }
    }
    for(const auto& Cell : Cells)
        for(const FIntPoint& Offset : {FIntPoint(1,0),FIntPoint(0,1),FIntPoint(1,1),FIntPoint(1,-1)})
            if(const int32* B=Cells.Find(Cell.Key+Offset); B && Walkable(Cell.Value,*B))Link(Cell.Value,*B,0.);

    // Insert an off-grid station at its exact world XY and test the walk to its neighbours.
    auto AddStation=[&](FVector2D XY,int32 S,double Margin) -> int32
    {
        const int32 Id=Add(XY,S,Margin);
        if(Id==INDEX_NONE)return INDEX_NONE;
        for(int32 Other=0;Other<Id;++Other)
            if(FVector::Dist2D(Nodes[Id].Point,Nodes[Other].Point)<2.1*GridCm && Walkable(Id,Other))
                Link(Id,Other,0.);
        return Id;
    };
    const FVector2D ArenaGuide(Frame.TransformPositionNoScale(FVector(3500,100,0.)));
    const int32 ArenaSurface=Geometry.IndexOf(TEXT("Cube23"));
    Stance=FootRoom*.5*FMath::Max(.1,BodyScale);
    NearStation=AddStation(ArenaGuide,ArenaSurface,FootRoom);
    if(NearStation==INDEX_NONE)
    {
        // The authored combat platform can move while its persistent name stays the
        // same. Prefer a supported node on that mesh before considering other treads.
        double Best=TNumericLimits<double>::Max();
        for(int32 I=0;I<Nodes.Num();++I)
        {
            const FNode& Node=Nodes[I];
            if(Kind(I)!=EKind::Ground1)continue;
            const FVector Local=Frame.InverseTransformPositionNoScale(Node.Point);
            const bool bAuthoredPlatform=Node.Surface==ArenaSurface;
            if(!bAuthoredPlatform && (Local.X<RoomExtent.X || FMath::Abs(Local.Y)>.76*Local.X))continue;
            double Height;
            const bool bBroad=Geometry.SupportAt(Node.Surface,FVector2D(Node.Point),Height,Stance);
            const double Rank=FVector2D::Distance(FVector2D(Node.Point),ArenaGuide)+(bAuthoredPlatform?0.:25000.)+(bBroad?0.:275.);
            if(Rank<Best){Best=Rank;NearStation=I;}
        }
    }
    if(NearStation==INDEX_NONE)
    {
        UE_LOG(LogTemp,Warning,TEXT("JX_GROUND no supported frontal arena station at %s across %d surfaces"),
            *ArenaGuide.ToString(),Geometry.Surfaces.Num());
        return false;
    }
    UE_LOG(LogTemp,Display,TEXT("JX_GROUND arena_station surface=%s point=%s"),
        *Geometry.Surfaces[Nodes[NearStation].Surface].Name.ToString(),*Nodes[NearStation].Point.ToString());

    // Across real breaks in support, retain one reachable takeoff/landing pair per platform pair.
    // The cost of a hop keeps the introductory run on its existing stair treads.
    const FVector OpeningStart(PlacedWorld.X,PlacedWorld.Y,0.);
    const FVector OpeningEnd(Nodes[NearStation].Point.X,Nodes[NearStation].Point.Y,0.);
    for(int32 S=0;S<BySurface.Num();++S)
    for(int32 T=S+1;T<BySurface.Num();++T)
    {
        const EKind SA=Geometry.Surfaces[S].Kind, SB=Geometry.Surfaces[T].Kind;
        if(SA==EKind::Ground3 || SB==EKind::Ground3)continue;
        const double MaxSpan=SA==EKind::Ground2 || SB==EKind::Ground2 ? 2600. : 950.;
        int32 BestA=INDEX_NONE, BestB=INDEX_NONE;
        double Cost=MaxSpan+420., Height=0.;
        for(int32 A : BySurface[S])
        for(int32 B : BySurface[T])
        {
            const FVector Delta=Nodes[A].Point-Nodes[B].Point;
            const double XY=Delta.Size2D(), DZ=FMath::Abs(Delta.Z);
            double Rank=XY+.22*DZ;
            if(SA==EKind::Ground1 && SB==EKind::Ground1)
            {
                // Break geometric ties in favour of a crossing near the authored approach.
                const FVector Mid=(Nodes[A].Point+Nodes[B].Point)*.5;
                Rank+=FMath::Min(.25,FMath::PointDistToSegment(FVector(Mid.X,Mid.Y,0.),OpeningStart,OpeningEnd)*.00005);
            }
            if(XY>MaxSpan || DZ>1050. || Rank>=Cost)continue;
            if(Nodes[A].Edges.ContainsByPredicate([B](const FEdge& E){return E.To==B;}))
            { Cost=0.; BestA=INDEX_NONE; break; }
            if(SA==EKind::Dais || SB==EKind::Dais)
            {
                if(SA!=EKind::Approach && SB!=EKind::Approach)continue;
            }
            const double ArcHeight=JumpArc(A,B);
            if(ArcHeight>0.){ Cost=Rank; Height=ArcHeight; BestA=A; BestB=B; }
        }
        if(BestA!=INDEX_NONE)Link(BestA,BestB,Height);
    }
    // A placed start can stand nearer the rim than a jump landing pad. Insert it after jump
    // edges are built so it never becomes an unsafe landing destination for an excursion.
    const FVector2D XY(PlacedWorld);
    double SurfaceZ;
    const int32 PlacedSurface=Top(XY,SurfaceZ);
    const bool bAtGoal=XY.Equals(FVector2D(Nodes[NearStation].Point),.01) &&
        Geometry.SupportAt(Nodes[NearStation].Surface,XY,SurfaceZ,Stance);
    Entrance=bAtGoal ? NearStation : AddStation(XY,PlacedSurface,Stance);
    if (Entrance == INDEX_NONE && PlacedSurface != INDEX_NONE)
        Entrance = AddStation(XY, PlacedSurface, FootRoom);

    // Search from Cube23 once. Parent then points towards the goal, including from any
    // point on a starting Ground2 platform to its safe jump down.
    TArray<int32> Parent;
    TArray<double> Cost;
    FindPaths(NearStation,true,Cost,Parent);
    if (Entrance != INDEX_NONE && Entrance != NearStation && Parent[Entrance] == INDEX_NONE)
    {
        // An edited stage can leave a gap between the authored approach platform
        // and the original arena. Keep the placed start, then bridge the smallest
        // usable gap using the same clearance tests as the normal traversal hops.
        TArray<double> FromStartCost;
        TArray<int32> FromStartParent;
        FindPaths(Entrance,true,FromStartCost,FromStartParent);
        int32 Takeoff = INDEX_NONE, Landing = INDEX_NONE;
        double ChosenArc = 0.;
        double LowestCost = TNumericLimits<double>::Max();
        for (int32 A = 0; A < Nodes.Num(); ++A)
        {
            if (A != Entrance && FromStartParent[A] == INDEX_NONE) continue;
            for (int32 B = 0; B < Nodes.Num(); ++B)
            {
                if (B != NearStation && Parent[B] == INDEX_NONE) continue;
                const double Span = FVector::Dist2D(Nodes[A].Point, Nodes[B].Point);
                if (Span > IntroBridgeLimitCm) continue;
                // Prefer a short gap crossing. Use total route length only as
                // a secondary cost so the Boss keeps running across the treads.
                const double Base = Span + .08 * (FromStartCost[A] + Cost[B]);
                if (Base >= LowestCost) continue;
                const bool bWalk = Span <= 2.1 * GridCm && Walkable(A, B);
                const double ClearanceArc = bWalk ? 0. : JumpArc(A, B);
                if (!bWalk && ClearanceArc <= 0.) continue;
                const double Candidate = Base + (bWalk ? 0. : 180. + .15 * ClearanceArc);
                if (Candidate >= LowestCost) continue;
                LowestCost = Candidate;
                Takeoff = A;
                Landing = B;
                ChosenArc = ClearanceArc;
            }
        }
        if (Takeoff != INDEX_NONE)
        {
            Link(Takeoff, Landing, ChosenArc);
            FindPaths(NearStation,true,Cost,Parent);
            UE_LOG(LogTemp, Display, TEXT("JX_GROUND opening bridge from=%s to=%s span=%.1f arc=%.1f"),
                *Geometry.Surfaces[Nodes[Takeoff].Surface].Name.ToString(),
                *Geometry.Surfaces[Nodes[Landing].Surface].Name.ToString(),
                FVector::Dist2D(Nodes[Takeoff].Point, Nodes[Landing].Point), ChosenArc);
        }
    }
    if(Entrance==INDEX_NONE || (Entrance!=NearStation && Parent[Entrance]==INDEX_NONE))
    {
        const FString PlacedName = Geometry.Surfaces.IsValidIndex(PlacedSurface) ?
            Geometry.Surfaces[PlacedSurface].Name.ToString() : TEXT("None");
        double Best=TNumericLimits<double>::Max();
        Entrance=INDEX_NONE;
        for(int32 I=0;I<Nodes.Num();++I)
        {
            if(I!=NearStation && Parent[I]==INDEX_NONE)continue;
            const double Dist=FVector::DistSquared2D(PlacedWorld,Nodes[I].Point);
            if(Dist>=Best || !Geometry.SupportAt(Nodes[I].Surface,FVector2D(Nodes[I].Point),SurfaceZ,Stance))continue;
            Best=Dist;
            Entrance=I;
        }
        if(Entrance==INDEX_NONE)return false;
        UE_LOG(LogTemp,Warning,TEXT("JX_GROUND placed start %s on %s has no safe route; using %s on %s"),
            *PlacedWorld.ToString(), *PlacedName, *Nodes[Entrance].Point.ToString(), *Geometry.Surfaces[Nodes[Entrance].Surface].Name.ToString());
    }
    Current=Entrance;
    Point=Nodes[Current].Point;
    Support=Nodes[Current].Surface;
    Goal=NearStation;
    for(int32 I=Current;I!=Goal;I=Parent[I])Path.Add(Parent[I]);

    // Cube23 is a waypoint. Continue running on supported ground to the front
    // of the arena, without a patrol pause or another jump for the first cue.
    if (Entrance != NearStation)
    {
        const FVector Guide = Frame.InverseTransformPositionNoScale(Nodes[NearStation].Point);
        const FVector2D Aim(1680.,0.);
        int32 Front = NearStation;
        double Best = FVector2D::Distance(FVector2D(Guide),Aim);
        for (int32 I=0; I<Nodes.Num(); ++I)
        {
            if (Parent[I]==INDEX_NONE || Kind(I)!=EKind::Ground1 || Cost[I]>2650.) continue;
            const FVector Local = Frame.InverseTransformPositionNoScale(Nodes[I].Point);
            const double Rank = FVector2D::Distance(FVector2D(Local),Aim) + .08*Cost[I];
            double Height;
            if (Rank>=Best || !Geometry.SupportAt(Nodes[I].Surface,FVector2D(Nodes[I].Point),Height,Stance)) continue;
            // Opening path costs include a large penalty for gaps.
            if (Cost[I] > FVector::Dist2D(Nodes[I].Point,Nodes[NearStation].Point)+500.) continue;
            Best=Rank;
            Front=I;
        }
        const int32 Begin = Path.Num();
        for (int32 I=Front; I!=NearStation; I=Parent[I]) Path.Add(I);
        for (int32 L=Begin,H=Path.Num()-1; L<H; ++L,--H) Swap(Path[L],Path[H]);
        // The lattice can leave the BOSS behind the raised right hand. Step
        // toward the inner bank only if the same surface supports the full stance.
        const FVector LocalFront=Frame.InverseTransformPositionNoScale(Nodes[Front].Point);
        if (FMath::Abs(LocalFront.Y)>275. && FMath::Abs(LocalFront.Y)<275.+GridCm)
        {
            const FVector Inner=Frame.TransformPositionNoScale(FVector(LocalFront.X,FMath::Sign(LocalFront.Y)*275.,0.));
            const int32 InnerNode=AddStation(FVector2D(Inner),Nodes[Front].Surface,Stance);
            if (InnerNode!=INDEX_NONE && Nodes[Front].Edges.ContainsByPredicate(
                [InnerNode](const FEdge& Edge){ return Edge.To==InnerNode; }))
            {
                Path.Add(InnerNode);
                Front=InnerNode;
            }
        }
        Goal=NearStation=Front;
    }

    // The inner bank links pass close to the room. Give combat its own crossing
    // between the wider sections of the two near banks, with planted takeoff and landing.
    const FVector2D RightBank(Frame.TransformPositionNoScale(FVector(CombatCrossingDepthCm,275.,0.)));
    const FVector2D LeftBank(Frame.TransformPositionNoScale(FVector(CombatCrossingDepthCm,-580.,0.)));
    const int32 Right=AddStation(RightBank,Geometry.IndexOf(TEXT("Cube31")),Stance);
    const int32 Left=AddStation(LeftBank,Geometry.IndexOf(TEXT("Cube40")),Stance);
    if(Right!=INDEX_NONE && Left!=INDEX_NONE && !Nodes[Right].Edges.IsEmpty() && !Nodes[Left].Edges.IsEmpty())
    {
        const double CrossingArc=JumpArc(Right,Left);
        if(CrossingArc>0.)
        {
            CombatCrossing=FIntPoint(Right,Left);
            Link(Right,Left,CrossingArc);
            UE_LOG(LogTemp,Display,TEXT("JX_GROUND combat_crossing right=%s left=%s arc=%.1f"),
                *Nodes[Right].Point.ToString(),*Nodes[Left].Point.ToString(),CrossingArc);
        }
    }
    UE_LOG(LogTemp,Display,TEXT("JX_GROUND ready nodes=%d approachSegments=%d start=%s end=%s placed=%s surface=%s"),
        Nodes.Num(),Path.Num(),*Point.ToString(),*Nodes[Goal].Point.ToString(),*PlacedWorld.ToString(),*Geometry.Surfaces[Support].Name.ToString());
    return true;
}

void FJXAstralGroundRoute::FindPaths(int32 From,bool bOpening,TArray<double>& Cost,TArray<int32>& Parent,double MinCombatX) const
{
    // Dijkstra also gives the reachable destination set. No endpoint is chosen across an unconnected void.
    TBitArray<> Visited(false,Nodes.Num());
    Cost.Init(TNumericLimits<double>::Max(),Nodes.Num());
    Parent.Init(INDEX_NONE,Nodes.Num());
    TBitArray<> InCombatRange(true,Nodes.Num());
    if(!bOpening)
    {
        for(int32 I=0;I<Nodes.Num();++I)
            InCombatRange[I]=Frame.InverseTransformPositionNoScale(Nodes[I].Point).X>=MinCombatX;
    }
    Cost[From]=0.;
    for(;;)
    {
        double Lowest=TNumericLimits<double>::Max();
        int32 U=INDEX_NONE;
        for(int32 I=0;I<Nodes.Num();++I)
            if(!Visited[I] && Cost[I]<Lowest){U=I;Lowest=Cost[I];}
        if(U==INDEX_NONE)break;
        Visited[U]=true;
        const bool bHigh=Kind(U)==EKind::Ground2;
        if(!bOpening && U!=From && bHigh)continue;
        for(const FEdge& E:Nodes[U].Edges)
        {
            const EKind K=Kind(E.To);
            if(Visited[E.To] || !InCombatRange[E.To] || (bOpening && bHigh && K!=EKind::Ground2) ||
                (!bOpening && K!=EKind::Ground1))continue;
            // Only choose short crossings for voluntary moves. An authored opening high
            // above the arena may still need its longer descent to reach Cube23.
            if(!bOpening && E.ArcHeight>0.f &&
                FVector::DistSquared2D(Nodes[U].Point,Nodes[E.To].Point)>FMath::Square(1200.))continue;
            if(!bOpening && !bHigh && K==EKind::Ground1 && E.ArcHeight>0.f)
            {
                const FVector Delta=Nodes[E.To].Point-Nodes[U].Point;
                const bool bCombatCrossing=(U==CombatCrossing.X && E.To==CombatCrossing.Y) ||
                    (U==CombatCrossing.Y && E.To==CombatCrossing.X);
                if(!bCombatCrossing && FMath::Abs(FVector::DotProduct(Delta,Frame.GetUnitAxis(EAxis::Y)))>211.)continue;
            }
            const double New=Lowest+FVector::Distance(Nodes[U].Point,Nodes[E.To].Point)+(E.ArcHeight>0.f?1320.+E.ArcHeight:0.);
            if(New<Cost[E.To]){Cost[E.To]=New;Parent[E.To]=U;}
        }
    }
}

bool FJXAstralGroundRoute::ChooseDestination(double Time,const FVector& Player)
{
    TArray<double> Cost;
    TArray<int32> Parent;
    const double PlayerDepth=Frame.InverseTransformPositionNoScale(Player).X;
    const bool bEndPatrol=FinalRetreat==EFinalRetreat::Assigned;
    const double MinCombatX=PlayerDepth+CombatMinDepthCm;
    FindPaths(Current,false,Cost,Parent,bEndPatrol ? FMath::Max(MinCombatX,FinalPatrolX-105.) : MinCombatX);
    Goal=INDEX_NONE;
    const FVector Here=Frame.InverseTransformVectorNoScale(Point-Player);
    double Best=TNumericLimits<double>::Max();
    if(FinalRetreat==EFinalRetreat::Choosing)
    {
        // Stay on the same flank and prefer a short route directly away from the player.
        for(int32 I=0;I<Nodes.Num();++I)
        {
            if(Parent[I]==INDEX_NONE || Kind(I)!=EKind::Ground1)continue;
            const FVector Local=Frame.InverseTransformVectorNoScale(Nodes[I].Point-Player);
            const FVector Shift=Local-Here;
            const double DistanceGain=Local.Size2D()-Here.Size2D();
            if(Shift.X<300. || Shift.X>630. || FMath::Abs(Shift.Y)>270. || DistanceGain<260. || DistanceGain>630.)continue;
            bool bShortRoute=true;
            for(int32 J=I;J!=Current;J=Parent[J])
            {
                const FVector Via=Frame.InverseTransformVectorNoScale(Nodes[J].Point-Point);
                if(Via.X>=-110. && Via.X<=650. && FMath::Abs(Via.Y)<=420.)continue;
                bShortRoute=false;
                break;
            }
            if(!bShortRoute)continue;
            double Height;
            const bool bBroad=Geometry.SupportAt(Nodes[I].Surface,FVector2D(Nodes[I].Point),Height,Stance);
            const double Rank=FMath::Abs(Shift.X-420.)+1.6*FMath::Abs(Shift.Y)+.18*Cost[I]+(bBroad?0.:230.);
            if(Rank<Best){Best=Rank;Goal=I;}
        }
        if(Goal!=INDEX_NONE)
        {
            Station=EStation::Retreat;
            FinalRetreat=EFinalRetreat::Assigned;
            RetreatStartX=Frame.InverseTransformPositionNoScale(Point).X;
            FinalPatrolX=Frame.InverseTransformPositionNoScale(Nodes[Goal].Point).X;
        }
    }
    if(Goal==INDEX_NONE)
    {
        Station=EStation::Near;
        const FVector2D Wanted(bEndPatrol ? FinalPatrolX-PlayerDepth :
            Random.FRandRange(NearDepthMinCm,NearDepthMaxCm), NextSide*Random.FRandRange(NearSideMinCm,NearSideMaxCm));
        for(int32 I=0;I<Nodes.Num();++I)
        {
            if(Parent[I]==INDEX_NONE || Kind(I)!=EKind::Ground1)continue;
            const FVector Local=Frame.InverseTransformVectorNoScale(Nodes[I].Point-Player);
            if(FMath::Abs(Local.Y)>.92*Local.X)continue;
            const double DepthError=Local.X-Wanted.X;
            if(bEndPatrol && (DepthError< -105. || DepthError>130.))continue;
            double Rank=FVector2D::Distance(FVector2D(Local),Wanted)+.22*Cost[I];
            if(NextSide*Local.Y<500.)Rank+=2200.;
            if(!bEndPatrol && Local.Size2D()>NearRangeBiasCm)Rank+=2000.;
            double Height;
            if(!Geometry.SupportAt(Nodes[I].Surface,FVector2D(Nodes[I].Point),Height,Stance))Rank+=230.;
            if(Rank<Best){Best=Rank;Goal=I;}
        }
    }
    if(Goal==INDEX_NONE || Parent[Goal]==INDEX_NONE)return false;
    Path.Reset();
    for(int32 I=Goal;I!=Current;I=Parent[I])Path.Add(I);
    for(int32 L=0,H=Path.Num()-1;L<H;++L,--H)Swap(Path[L],Path[H]);
    PathIndex=0;
    Along=0.;
    ++DestinationCount;
    if(Station==EStation::Near){++NearVisits;NextSide=-NextSide;}
    const FVector Local=Frame.InverseTransformVectorNoScale(Nodes[Goal].Point-Player);
    UE_LOG(LogTemp,Display,TEXT("JX_GROUND target time=%.3f surface=%s point=%s segments=%d station=%s depth=%.1f lateral=%.1f depthChange=%.1f"),
        Time,*Geometry.Surfaces[Nodes[Goal].Surface].Name.ToString(),*Nodes[Goal].Point.ToString(),Path.Num(),
        Station==EStation::Retreat?TEXT("retreat"):(FinalRetreat==EFinalRetreat::Assigned?TEXT("endFlank"):TEXT("near")),
        Local.X,Local.Y,Local.X-Here.X);
    return true;
}
