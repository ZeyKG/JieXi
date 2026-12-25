#pragma once

#include "CoreMinimal.h"

namespace JXWallMesh
{
struct FWall
{
    FVector Center;
    FVector Along;
    double Width;
    double Height;
};

struct FFitStats
{
    int32 ValidFaces=0, Groups=0, Candidates=0, Recovered=0;
};

// Hints can reject, never generate, rotate, or extend measured geometry.
inline bool Corroborates(const FWall& Measured,const FWall& Hint,bool bRepeat=false)
{
    if (Measured.Width<1. || Measured.Height<1.25 || Hint.Width<1. || Hint.Height<1.25) return false;
    const FVector Delta=Measured.Center-Hint.Center;
    const FVector Normal=Hint.Along^FVector::UpVector;
    const double Error=FMath::Abs(Delta|Normal)+.5*Measured.Width*FMath::Abs(Measured.Along|Normal);
    if (Error>(bRepeat?.065:.15) || FMath::Abs(Measured.Along|Hint.Along)<(bRepeat?.996:.985)) return false;
    // Require the observed region to lie inside the hint, allowing only
    // scan jitter at the edges. Never substitute the boundary's dimensions.
    return FMath::Abs(Delta|Hint.Along)+.5*Measured.Width<=.5*Hint.Width+.09 &&
        FMath::Abs(Delta.Z)+.5*Measured.Height<=.5*Hint.Height+.09;
}

// A mesh provider may return triangles without semantic labels. Require a
// room-sized contiguous patch in that case, never a tabletop or a thin post.
// Dimensions refer to the actual covered rectangle, not the bounding box.
inline bool IsStructuralPatch(const FWall& W)
{
    return W.Width>=1.35 && W.Height>=1.75 && W.Width*W.Height>=2.65 &&
        W.Width<=30. && W.Height<=6.5 && !W.Center.ContainsNaN() && !W.Along.ContainsNaN();
}

// One tracking-space snapshot, in metres. The default path is Wall only.
// Unlabelled surfaces require strict mode and further evidence at the call site.
class FBuilder
{
    struct FTriangle
    {
        FVector A, B, C, Normal;
        double Area;
    };

    struct FPlaneGroup
    {
        FVector Center = FVector::ZeroVector;
        FVector Normal = FVector::ZeroVector;
        double Area = 0.;
        TArray<int32> Members;

        double Error(const FTriangle& T) const
        {
            return FMath::Max3(FMath::Abs((T.A-Center)|Normal),
                FMath::Abs((T.B-Center)|Normal), FMath::Abs((T.C-Center)|Normal));
        }

        void Include(const FTriangle& T, int32 Index)
        {
            // Neighbouring chunks can have opposite triangle winding.
            const FVector N = (T.Normal|Normal) < 0. ? -T.Normal : T.Normal;
            Center += ((T.A+T.B+T.C)/3.-Center)*(T.Area/(Area+T.Area));
            Normal = (Normal*Area+N*T.Area).GetSafeNormal(1.e-14);
            Area += T.Area;
            Members.Add(Index);
        }

        // Refine the horizontal wall tangent from measured positions. Short
        // triangles can have noisy normals even on the same flat surface.
        void Refit(const TArray<FTriangle>& Faces)
        {
            // Parallel, slightly offset chunks already agree on direction.
            if (!Members.ContainsByPredicate([&](int32 I)
                { return FMath::Abs(Faces[I].Normal|Normal)<.9998; })) return;
            double XX=0., XY=0., YY=0.;
            for (const int32 Index : Members)
            {
                const auto& T=Faces[Index];
                const auto Accumulate=[&](const FVector& P)
                {
                    const FVector V=P-Center;
                    XX+=T.Area*V.X*V.X;
                    XY+=T.Area*V.X*V.Y;
                    YY+=T.Area*V.Y*V.Y;
                };
                Accumulate(T.A);
                Accumulate(T.B);
                Accumulate(T.C);
            }
            if (XX+YY<1.e-8) return;
            const double Yaw=.5*FMath::Atan2(2.*XY,XX-YY);
            const FVector N(-FMath::Sin(Yaw),FMath::Cos(Yaw),0.);
            const double Alignment=N|Normal;
            if (FMath::Abs(Alignment)>.96) Normal=Alignment<0. ? -N : N;
        }
    };

    static constexpr double MinWidth = .80, MinHeight = 1.;
    static constexpr double MaxDepthError = .065;
    static constexpr double MinCoverage = .72;
    TArray<FTriangle> Triangles;
    bool bStrict=false;
    TArray<FBox> Exclusions;

    // Rasterize the union, so duplicate or overlapping mesh chunks never
    // increase the observed area. A pixel represents at most 5 cm of wall.
    static void Rasterize(const FVector2D (&P)[3], int32 W, int32 H, TArray<uint8>& Cells)
    {
        const int32 Start = FMath::Max(0, FMath::FloorToInt(FMath::Min3(P[0].Y,P[1].Y,P[2].Y)));
        const int32 End = FMath::Min(H, FMath::CeilToInt(FMath::Max3(P[0].Y,P[1].Y,P[2].Y)));
        for (int32 Row=Start; Row<End; ++Row)
        {
            const double Y = Row+.5;
            double Left=W, Right=0.;
            for (int32 I=0; I<3; ++I)
            {
                const FVector2D& A=P[I];
                const FVector2D& B=P[(I+1)%3];
                if ((A.Y>Y)==(B.Y>Y)) continue;
                const double X=A.X+(B.X-A.X)*((Y-A.Y)/(B.Y-A.Y));
                Left=FMath::Min(Left,X);
                Right=FMath::Max(Right,X);
            }
            // Adjacent measurements may disagree by micrometres after
            // projection. Permit one thousandth of a cell at shared edges.
            const int32 First=FMath::Max(0,FMath::CeilToInt(Left-.501));
            const int32 Last=FMath::Min(W-1,FMath::FloorToInt(Right-.499));
            if (First<=Last) FMemory::Memset(Cells.GetData()+Row*W+First,1,Last-First+1);
        }
    }

    // A small missing patch needs measured boundaries on both axes. Never
    // propagate a repair through another repair or extend a measured edge.
    static bool Bounded(const TArray<uint8>& Cells,int32 I,int32 Step,int32 Pos,int32 Size,int32 Limit)
    {
        int32 Left=1;
        while (Left<=Limit && Left<=Pos && Cells[I-Left*Step]!=1) ++Left;
        if (Left>Limit || Left>Pos) return false;
        const int32 Right=FMath::Min(Size-1-Pos,Limit+1-Left);
        for (int32 R=1; R<=Right; ++R)
            if (Cells[I+R*Step]==1) return true;
        return false;
    }

    void Extract(const FPlaneGroup& Plane, TArray<FWall>& Out)
    {
        if (Plane.Area+.000001<MinCoverage*MinWidth*MinHeight || Plane.Members.Num()<2) return;
        const FVector Along = FVector::UpVector^Plane.Normal;
        const auto Project = [&](const FVector& V)
        {
            return FVector2D((V-Plane.Center)|Along,V.Z-Plane.Center.Z);
        };
        FBox2D Box(ForceInit);
        for (int32 Index : Plane.Members)
        {
            const auto& T=Triangles[Index];
            if (Plane.Error(T)>MaxDepthError) continue;
            Box+=Project(T.A);
            Box+=Project(T.B);
            Box+=Project(T.C);
        }
        if (!Box.bIsValid) return;
        const FVector2D Size=Box.GetSize();
        if (Size.X+.000001<MinWidth || Size.Y+.000001<MinHeight || Size.X>30. || Size.Y>6.5) return;
        ++Stats.Candidates;
        const int32 W=FMath::CeilToInt(Size.X/.05), H=FMath::CeilToInt(Size.Y/.05);
        const FVector2D Pitch(Size.X/W,Size.Y/H);
        TArray<uint8> Cells;
        Cells.SetNumZeroed(W*H);
        for (int32 Index : Plane.Members)
        {
            const auto& T=Triangles[Index];
            if (Plane.Error(T)>MaxDepthError) continue;
            const FVector2D P[] = {(Project(T.A)-Box.Min)/Pitch,
                (Project(T.B)-Box.Min)/Pitch,(Project(T.C)-Box.Min)/Pitch};
            Rasterize(P,W,H,Cells);
        }

        // Do not bridge doorways or use labelled furniture as wall evidence,
        // even when an overlapping chunk is still classified Unknown.
        for (const FBox& Exclusion : Exclusions)
        {
            const FVector Offset=Exclusion.GetCenter()-Plane.Center;
            const FVector Half=Exclusion.GetExtent();
            if (FMath::Abs(Offset|Plane.Normal)>(Half|Plane.Normal.GetAbs())+.15) continue;
            const FVector2D Mid=Project(Exclusion.GetCenter())-Box.Min;
            const FVector2D Radius((Half|Along.GetAbs())+.04,Half.Z+.04);
            const int32 Left=FMath::Max(0,FMath::FloorToInt((Mid.X-Radius.X)/Pitch.X));
            const int32 Right=FMath::Min(W,FMath::CeilToInt((Mid.X+Radius.X)/Pitch.X));
            const int32 Bottom=FMath::Max(0,FMath::FloorToInt((Mid.Y-Radius.Y)/Pitch.Y));
            const int32 Top=FMath::Min(H,FMath::CeilToInt((Mid.Y+Radius.Y)/Pitch.Y));
            if (Left<Right)
                for (int32 Row=Bottom; Row<Top; ++Row)
                    FMemory::Memzero(Cells.GetData()+Row*W+Left,Right-Left);
        }

        // Count original observations only. Prefix sums keep each histogram
        // candidate's coverage check constant time, including sparse scans.
        const int32 Stride=W+1;
        TArray<int32> Counts;
        Counts.SetNumZeroed(Stride*(H+1));
        for (int32 Y=0; Y<H; ++Y)
        for (int32 X=0; X<W; ++X)
        {
            const int32 I=Y*W+X;
            const int32 J=Y*Stride+X;
            Counts[J+Stride+1]=Counts[J+Stride]+Counts[J+1]-Counts[J]+int32(Cells[I]==1);
            if (Cells[I] || bStrict) continue;
            if ((X>0 && X+1<W && Cells[I-1]==1 && Cells[I+1]==1) ||
                (Y>0 && Y+1<H && Cells[I-W]==1 && Cells[I+W]==1)) Cells[I]=2;
            else if (Bounded(Cells,I,1,X,W,4) && Bounded(Cells,I,W,Y,H,5)) Cells[I]=3;
        }

        // Largest covered rectangle via a row histogram. Remove each result
        // before looking for another wall segment on the far side of a door.
        TArray<int32> Heights, Stack;
        Heights.SetNumZeroed(W);
        Stack.Reserve(W);
        for (int32 Pass=0; Pass<6; ++Pass)
        {
            int32 Left=0, Bottom=0, Width=0, Height=0;
            FMemory::Memzero(Heights.GetData(),W*sizeof(int32));
            for (int32 Y=0; Y<H; ++Y)
            {
                Stack.Reset();
                for (int32 X=0; X<=W; ++X)
                {
                    const int32 Rise = X<W && Cells[Y*W+X] ? Heights[X]+1 : 0;
                    while (!Stack.IsEmpty() && Heights[Stack.Last()]>Rise)
                    {
                        const int32 Rows = Heights[Stack.Pop(EAllowShrinking::No)];
                        const int32 Start = Stack.IsEmpty() ? 0 : Stack.Last()+1;
                        const int32 Cols = X-Start;
                        if (Cols*Rows>Width*Height && Cols*Pitch.X+.000001>=MinWidth &&
                            Rows*Pitch.Y+.000001>=MinHeight)
                        {
                            const int32 Top=(Y+1)*Stride, Base=Top-Rows*Stride;
                            const int32 Count=Counts[Top+X]-Counts[Top+Start]-Counts[Base+X]+Counts[Base+Start];
                            if (Count<MinCoverage*Cols*Rows) continue;
                            Left=Start;
                            Bottom=Y+1-Rows;
                            Width=Cols;
                            Height=Rows;
                        }
                    }
                    if (X<W)
                    {
                        Heights[X]=Rise;
                        Stack.Add(X);
                    }
                }
            }
            if (!Width) break;
            bool Recovered=false;
            for (int32 Y=Bottom; Y<Bottom+Height; ++Y)
            for (int32 X=Left; X<Left+Width; ++X)
            {
                uint8& Cell=Cells[Y*W+X];
                if (Cell==3) Recovered=true;
                Cell=0;
            }
            if (Recovered) ++Stats.Recovered;
            const FVector2D Mid=Box.Min+FVector2D(Left+Width*.5,Bottom+Height*.5)*Pitch;
            Out.Add(FWall{Plane.Center+Along*Mid.X+FVector::UpVector*Mid.Y,
                Along,Width*Pitch.X,Height*Pitch.Y});
        }
    }

public:
    FFitStats Stats;

    explicit FBuilder(bool bRequireContinuousSurface=false) : bStrict(bRequireContinuousSurface) {}

    void Exclude(const FBox& Box)
    {
        if (bStrict && Box.IsValid && !Box.Min.ContainsNaN() && !Box.Max.ContainsNaN())
            Exclusions.Add(Box);
    }

    void Add(const FVector& A, const FVector& B, const FVector& C)
    {
        if (A.ContainsNaN() || B.ContainsNaN() || C.ContainsNaN()) return;
        const FVector Cross=(B-A)^(C-A);
        const double Length=Cross.Size();
        if (!FMath::IsFinite(Length) || Length<.000002 || FMath::Abs(Cross.Z)>.24*Length) return;
        Triangles.Add(FTriangle{A,B,C,Cross.GetSafeNormal2D(1.e-14),.5*Cross.Size2D()});
    }

    TArray<FWall> Resolve()
    {
        Stats=FFitStats{};
        Stats.ValidFaces=Triangles.Num();
        // Start with large faces, then fit small ones to the nearest plane.
        // Bound the work on a noisy scan instead of comparing every pair.
        Triangles.Sort([](const FTriangle& A,const FTriangle& B){ return A.Area>B.Area; });
        TArray<FPlaneGroup> Groups;
        for (int32 I=0; I<Triangles.Num(); ++I)
        {
            const auto& T=Triangles[I];
            int32 Best=INDEX_NONE;
            // Coarse clustering only. Extraction still requires every
            // retained corner to lie within 6.5 cm of the refined plane.
            double Error=.095;
            for (int32 J=0; J<Groups.Num(); ++J)
            {
                const auto& Group=Groups[J];
                if (FMath::Abs(Group.Normal|T.Normal)<.91) continue;
                const double Distance=Group.Error(T);
                if (Distance<=Error)
                {
                    Best=J;
                    Error=Distance;
                }
            }
            if (Best==INDEX_NONE)
            {
                if (Groups.Num()>=64) continue;
                Best=Groups.AddDefaulted();
            }
            Groups[Best].Include(T,I);
        }
        Stats.Groups=Groups.Num();
        TArray<FWall> Result;
        for (auto& Group : Groups)
        {
            Group.Refit(Triangles);
            Extract(Group,Result);
        }
        return Result;
    }
};
}
