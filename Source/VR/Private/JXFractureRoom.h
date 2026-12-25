#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "JXFractureRoom.generated.h"

class UMaterialInterface;
class UBoxComponent;
class UProceduralMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;

/** The four room barriers share a fixed floor and safety perimeter. */
UCLASS(ClassGroup=(JieXi), meta=(BlueprintSpawnableComponent))
class UJXFractureRoom : public USceneComponent
{
    GENERATED_BODY()
public:
    UJXFractureRoom();
    UPROPERTY(EditAnywhere, Category="Room", meta=(ClampMin="100")) FVector2D HalfSizeCm = FVector2D(290., 250.);
    UPROPERTY(EditAnywhere, Category="Room", meta=(ClampMin="190")) float HeightCm = 285.f;
    UPROPERTY(EditAnywhere, Category="Room", meta=(DisplayName="Pieces per impact", ClampMin="1", ClampMax="4")) int32 ShardsPerBlock = 4;
    UPROPERTY(EditAnywhere, Category="Room", meta=(DisplayName="Hits per wall or roof piece", ClampMin="1", ClampMax="32")) int32 ShardDurability = 1;
    UPROPERTY(EditAnywhere, Category="Room") TObjectPtr<UMaterialInterface> WallMaterial;
    UPROPERTY(EditAnywhere, Category="Room") TObjectPtr<UMaterialInterface> FloorMaterial;
    UPROPERTY(EditAnywhere, Category="Room|Ceiling") TObjectPtr<UMaterialInterface> CeilingMaterial;
    UPROPERTY(EditAnywhere, Category="Room|Ceiling", meta=(ClampMin="1", ClampMax="50", Units="cm")) float CeilingThicknessCm = 7.f;
    /** Time from the first release to the final piece clearing the aperture. */
    UPROPERTY(EditAnywhere, Category="Room|Victory Reveal", meta=(ClampMin="0.8", ClampMax="5", Units="s")) float VictoryRevealSeconds = 1.65f;
    /** Half angle around room forward kept clear at every elevation. */
    UPROPERTY(EditAnywhere, Category="Room|Victory Reveal", meta=(ClampMin="45", ClampMax="89", Units="deg")) float VictoryClearHalfAngle = 73.f;
    /** Maximum forward reach of a remnant attached to a standing rear-side triangle. */
    UPROPERTY(EditAnywhere, Category="Room|Victory Reveal", meta=(ClampMin="0", ClampMax="100", Units="cm")) float VictoryEdgeWidthCm = 74.f;
    UPROPERTY(EditAnywhere, Category="Room|Victory Reveal", meta=(ClampMin="0", ClampMax="1")) float VictoryEdgeKeepChance = .32f;
    UPROPERTY(EditAnywhere, Category="Room|Victory Reveal") int32 VictoryRevealSeed = 3967;
    void BuildRoom();
    void RebuildRoom();
    void SetAstralFractureEnabled(bool bEnabled);
    /** Swap only visible barrier slots using the stock plaster. Remove only this projection's own overrides. */
    void UpdateMobileRoom(bool bAvailable);
    bool SetBarrierProjection(UMaterialInterface* Projection, bool bEnabled);
#if WITH_EDITOR
    virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif
    void ResetWalls();
    // Zero is the desktop simulation. On device only confirmed walls have
    // breakable faces. The other sections keep the real room visible.
    // A simulated Ultra trial may tear around the corners. Do not infer
    // simulated walls from the number of planes detected on a real headset.
    bool bTrialEnclosure=false;
    double BreakEyeCm=154.;
    uint8 MeasuredFaces=0;
    double MeasuredBottom=0.;
    bool CanFracture(int32 Face) const
    {
        if(bTrialEnclosure)return Face==0 || Face==1 || Face==3 || Face==4;
        return !MeasuredFaces || (Face>=0 && Face<4 && (MeasuredFaces & (1u<<Face))!=0);
    }
    /** Called once by the concert on a win. Eye is the current world-space camera position. */
    void BeginVictoryReveal(FVector Eye);
    bool IsVictoryRevealComplete() const { return VictoryEndTime >= 0. && Clock >= VictoryEndTime; }
    bool HasVictoryRevealStarted() const { return VictoryEndTime >= 0.; }
    /** Nearest visible room triangle along a finite world segment, using the currently rendered CPU mesh. */
    bool TraceVisibleRoom(const FVector& From, const FVector& To, int32& Side, FVector& Hit) const;
    /** First structural contact for a world-space sphere. Hit is on the surface, Fraction is
        the centre's travel fraction [0,1]. False returns INDEX_NONE and 1; querying costs no durability. */
    bool SweepStructure(const FVector& From, const FVector& To, float Radius, int32& Side, FVector& Hit, float& Fraction) const;
    /** A world-space centre waypoint through an actual opening, with both legs clear for this ball. */
    bool FindClearOpening(const FVector& From, const FVector& To, float Radius, FVector& Waypoint) const;
    /** Finite, two-sided triangle sweep. Set BestTime above 1 before the first triangle.
        On a closer hit only, returns true and updates BestTime and the surface contact. */
    static bool SweepTriangle(const FVector& Start, const FVector& End, double Radius, const FVector& A,
        const FVector& B, const FVector& C, double& BestTime, FVector& Contact);
    /** Consume one impact at first contact. True if any piece breaks, Side != INDEX_NONE if blocked
        (front/right/back/left/roof/floor = 0..5), even when the piece or the floor survives.
        A breaching Boss projectile immediately opens its obstructing piece and any released
        fragments in its swept path. Its impact does not change the floor. */
    bool StrikeSegment(FVector From, FVector To, float Radius, int32& Side, FVector& Point,
        bool bClearPassage = false);
    /** Opens the central front wall and forward roof, regardless of the opening volley face. */
    void OpenFrontView(int32& FrontOpened, int32& RoofOpened);
    /** Opens one jagged aperture around the forward corners on the first Astral punch. */
    FIntPoint OpenAstralBreach(int32 Side, const FVector& WorldContact, uint32 RoundSeed = 0, bool bAerial = false);
    void GetAstralFractureTopology(int32& TotalShards, int32& OpenComponents,
        int32& LargestOpening, int32& UnsupportedShards) const;
    /** Finish peeling detached fragments that still cover the bounding sweep of a passing ball. */
    void ClearDetachedFlightPath(const FVector& From, const FVector& To, float Radius);
    int32 GetStruckShardCount() const;
    /** First finite wall or ceiling hit (front/right/back/left/ceiling = 0/1/2/3/4). */
    bool TraceWallSegment(const FVector& From, const FVector& To, int32& Side, FVector& Hit) const;
    FVector GetWallImpact(int32 Wall, float Lateral01 = 0.f, float Height01 = .52f) const;
    UStaticMeshComponent* GetFloor() const { return Floor.Get(); }
    UStaticMeshComponent* GetCeiling() const { return Ceiling.Get(); }
    int32 GetProtectedOpenCount() const;
    float GetPlayableOpenFraction() const;
    /** Physical area fraction of the entire named wall, or playable area fraction for INDEX_NONE. */
    float GetOpenFraction(int32 Wall = INDEX_NONE) const;
    virtual void TickComponent(float DeltaTime, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
#if WITH_EDITOR
    TSharedPtr<class FJXRiftSelect> RiftPreview;
#endif
    bool bMobileRoom=false;
    struct FShard
    {
        FVector Center;
        double Area, StartAt;
        FBox Bounds;
        int32 HitsRemaining;
        TArray<int32, TInlineAllocator<3>> Neighbours;
        TArray<FIntPoint, TInlineAllocator<2>> SeamNeighbours;
    };
    struct FWall
    {
        TArray<FShard> Shards;
        TArray<FVector> Rest, Normals, Vertices, AnimatedNormals;
    };
    void BuildWall(int32 Side);
    void BuildAstralSeams();
    void ExtendAstralRegion(TArray<FIntPoint>& Region, TFunctionRef<bool(FIntPoint)> TryAdd) const;
    void FindUnsupportedAstralShards(TArray<FIntPoint>& Unsupported) const;
    bool FractureAstralContact(int32 Side, int32 Shard, const FVector& LocalHit);
    void ClearRenderedShard(FWall& Wall, int32 Shard);
    int32 ClearWallRegion(int32 Side, const FBox& Region);
    bool FractureContact(int32 Side, int32 Shard, const FVector& LocalHit, const FBox* LocalPassage);
    bool FindStructureContact(const FVector& From, const FVector& To, float Radius,
        int32& Side, FVector& Hit, float& Fraction, int32& HitShard) const;
    FVector LocalPoint(int32 Side, double U, double V) const;
    FWall Walls[5];
    UPROPERTY(Transient, DuplicateTransient) TObjectPtr<UProceduralMeshComponent> Surface;
    UPROPERTY(Transient, DuplicateTransient) TObjectPtr<UStaticMeshComponent> Floor;
    UPROPERTY(Transient, DuplicateTransient) TObjectPtr<UStaticMeshComponent> Ceiling;
    UPROPERTY(Transient, DuplicateTransient) TArray<TObjectPtr<UBoxComponent>> SafetyBoundaries;
    UPROPERTY() TObjectPtr<UStaticMesh> Cube;
    double Clock = 0.;
    double VictoryEndTime = -1.;
    int32 ImpactShardCount = 0;
    bool bAstralFractureEnabled = false;
};
