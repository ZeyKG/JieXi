#include "JXKatanaOptics.h"

#include "JXKatanaWave.h"
#include "JXPulseWard.h"
#include "Components/PostProcessComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace JXKatana
{
static const FName TrailBase(TEXT("Trail_Start")), TrailTip(TEXT("Trail_End"));

static FLinearColor WorldPoint(const FVector& Point)
{
    return FLinearColor(Point.X, Point.Y, Point.Z);
}

FOptics::FSample FOptics::FHistory::Record(const FSample& Now, double Delay)
{
    // Extra input substeps and bone refreshes replace this frame's sample.
    // Interpolate in song seconds so the wake has the same reach at 30 and 120 Hz.
    if (Frame == GFrameCounter && !Samples.IsEmpty()) Samples.Pop(EAllowShrinking::No);
    Frame = GFrameCounter;
    while (!Samples.IsEmpty() && Samples.Last().Time >= Now.Time - .0001)
        Samples.Pop(EAllowShrinking::No);
    if (!Samples.IsEmpty() && Now.Time - Samples.Last().Time > .35) Samples.Reset();
    const double Target = Now.Time - Delay;
    while (Samples.Num() >= 2 && Samples[1].Time <= Target)
        Samples.RemoveAt(0, 1, EAllowShrinking::No);
    Samples.Add(Now);
    const FSample& A = Samples[0];
    if (Samples.Num() == 1 || Target <= A.Time) return A;
    const FSample& B = Samples[1];
    const double T = (Target - A.Time) / (B.Time - A.Time);
    return {Target, FMath::Lerp(A.Tip, B.Tip, T), FMath::Lerp(A.Base, B.Base, T)};
}

bool FOptics::FField::Apply(UMaterialInstanceDynamic& MID, FName Name, double Now) const
{
    // The MID keeps the last valid world positions while their influence decays.
    const double Weight = Gain * (1. - FMath::SmoothStep(0., .18, Now - Time));
    MID.SetVectorParameterValue(Name, Weight > .003 ? FLinearColor(Weight, Radius, Now) : FLinearColor::Black);
    return Weight > .003;
}

FOptics::~FOptics()
{
    Stop();
}

void FOptics::Stop()
{
    if (USkeletalMeshComponent* Body = Samurai.Get())
        Body->UnregisterOnBoneTransformsFinalizedDelegate(PoseHandle);
    if (UPostProcessComponent* Volume = Lens.Get())
    {
        Volume->bEnabled = false;
        if (AActor* Owner = Volume->GetOwner()) Owner->RemoveInstanceComponent(Volume);
        Volume->DestroyComponent();
    }
    Samurai.Reset();
    Lens.Reset();
    Hiss.Reset();
}

bool FOptics::Start(AActor& Owner, USkeletalMeshComponent& Body)
{
    Stop();
    if (!PLATFORM_DESKTOP || !Owner.GetWorld() || Owner.GetWorld()->GetFeatureLevel() < ERHIFeatureLevel::SM5 ||
        Owner.GetNetMode() == NM_DedicatedServer) return false;
    auto* Material = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/BOSS/B3/KatanaLight/M_JX_KatanaHiss.M_JX_KatanaHiss"));
    if (!Material) return false;
    // Avoid the full-screen default material on the first optical pass.
    Material->EnsureIsComplete();

    auto* Volume = NewObject<UPostProcessComponent>(&Owner, NAME_None, RF_Transient);
    auto* MID = UMaterialInstanceDynamic::Create(Material, Volume);
    if (!MID) return false;
    Volume->SetupAttachment(Owner.GetRootComponent());
    Volume->bUnbound = true;
    Volume->bEnabled = false;
    Volume->BlendWeight = 1.f;
    Volume->Priority = 3.f;
    // The actor owns the component and its weighted blendables keep the MID alive.
    Volume->AddOrUpdateBlendable(MID, 1.f);
    Owner.AddInstanceComponent(Volume);
    Volume->RegisterComponent();
    Hiss = MID;
    Lens = Volume;
    Hand = FField{};
    for (FWave& Slot : Waves) Slot = FWave{};
    Clock = 0.;
    UpdateFrame = MAX_uint64;
    bHand = bWave = bWard = false;
    bLoggedHand = bLoggedWave = bLoggedWard = false;
    if (Body.DoesSocketExist(TrailBase) && Body.DoesSocketExist(TrailTip))
    {
        Samurai = &Body;
        PoseHandle = Body.RegisterOnBoneTransformsFinalizedDelegate(
            FOnBoneTransformsFinalizedMultiCast::FDelegate::CreateSP(this, &FOptics::OnPose));
    }
    return true;
}

void FOptics::OnPose()
{
    USkeletalMeshComponent* Body = Samurai.Get();
    if (UpdateFrame != GFrameCounter || !Body || !Lens.IsValid() || !Hiss.IsValid() ||
        !Body->IsVisible() || !Body->GetOwner() || Body->GetOwner()->IsHidden()) return;
    const FVector Base = Body->GetSocketLocation(TrailBase);
    const FVector Tip = Body->GetSocketLocation(TrailTip);
    const double Length = FVector::Dist(Base, Tip);
    if (Length < 1. || !FMath::IsFinite(Length)) return;

    const FSample Lag = Hand.History.Record({Clock, Tip, Base}, .075);
    if (Hand.History.Samples.Num() < 2) return;
    const FSample& Last = Hand.History.Samples.Last(1);
    const auto SpeedFrom = [&](const FSample& From)
    {
        return FMath::Max(FVector::Dist(Tip, From.Tip), FVector::Dist(Base, From.Base)) / (Clock - From.Time);
    };
    const double Instant = SpeedFrom(Last);
    // Preserve the last sweep when the sword comes to rest. A discontinuous
    // change in placement must never drag the background across the room.
    if (FVector::Dist(Base, Last.Base) > Length * 3.)
    {
        Hand = FField{};
        ApplyHand();
        return;
    }
    if (Instant < 55.) return;
    const double Speed = FMath::Max(.65 * Instant, SpeedFrom(Lag));
    const double Target = FMath::SmoothStep(65., 1420., Speed);
    if (Target <= .003) return;
    Hand.Gain = FMath::Max(Target, Hand.Gain * FMath::Exp(-13. * (Clock - Hand.Time)));
    Hand.Radius = FMath::Clamp(.28 * Length, 34., 125.);
    Hand.Time = Clock;
    Hiss->SetVectorParameterValue(TEXT("HandBase"), WorldPoint(Base));
    Hiss->SetVectorParameterValue(TEXT("HandTip"), WorldPoint(Tip));
    Hiss->SetVectorParameterValue(TEXT("HandPrevBase"), WorldPoint(Lag.Base));
    Hiss->SetVectorParameterValue(TEXT("HandPrev"), WorldPoint(Lag.Tip));
    ApplyHand();
    if (!bLoggedHand && Hand.Gain > .1 && Clock - Lag.Time >= .07)
    {
        bLoggedHand = true;
        UE_LOG(LogTemp, Display, TEXT("JX_KATANA hiss hand t=%.3f lengthCm=%.1f speedCmSec=%.1f radiusCm=%.1f lag=%.3f reachCm=%.1f"),
            Clock, Length, Speed, Hand.Radius, Clock - Lag.Time, FVector::Dist(Tip, Lag.Tip));
    }
}

void FOptics::ApplyHand()
{
    bHand = Hand.Apply(*Hiss.Get(), TEXT("HandState"), Clock);
    Lens->bEnabled = bHand || bWave || bWard;
}

void FOptics::SetWard(const FJXPulseWard& Ward)
{
    if (!Lens.IsValid() || !Hiss.IsValid()) return;
    // Evaluate the film's chord lengths and lifetime once for both eyes.
    static const FName Normals[] = {TEXT("WardN0"), TEXT("WardN1"), TEXT("WardN2")};
    FLinearColor Front = FLinearColor::Black, Gain = FLinearColor::Black;
    if (Ward.Radius > 0. && FMath::IsFinite(Ward.Radius) && !Ward.Center.ContainsNaN())
    {
        for (int32 I = 0; I < UE_ARRAY_COUNT(Ward.Hits); ++I)
        {
            const auto& Hit = Ward.Hits[I];
            const double T = Hit.Age;
            if (!(T >= 0. && T < FJXPulseWard::Duration) || Hit.Normal.ContainsNaN() || Hit.Normal.IsNearlyZero()) continue;
            const double Rise = .3 + .7 * FMath::SmoothStep(0., .06, T);
            Front.Component(I) = float(.045 + 1.54*T - .73*T*T);
            Gain.Component(I) = float(Rise * (1. - FMath::SmoothStep(.45, .71, T)));
            Hiss->SetVectorParameterValue(Normals[I], WorldPoint(Hit.Normal));
        }
    }
    const bool bRipple = FMath::Max3(Gain.R, Gain.G, Gain.B) > .001f;
    if (!bRipple && !bWard) return;
    bWard = bRipple;
    Lens->bEnabled = bHand || bWave || bWard;
    Hiss->SetVectorParameterValue(TEXT("WardShape"), FLinearColor(bWard ? Ward.Radius : 0., 0., 0.));
    if (!bWard) return;
    Hiss->SetVectorParameterValue(TEXT("WardCenter"), WorldPoint(Ward.Center));
    Hiss->SetVectorParameterValue(TEXT("WardFront"), Front);
    Hiss->SetVectorParameterValue(TEXT("WardGain"), Gain);
    if (!bLoggedWard)
    {
        bLoggedWard = true;
        UE_LOG(LogTemp, Display, TEXT("JX_KATANA hiss ward t=%.3f radiusCm=%.1f center=%s"),
            Clock, Ward.Radius, *Ward.Center.ToCompactString());
    }
}

void FOptics::Update(double SongTime, UProceduralMeshComponent* First, UProceduralMeshComponent* Second)
{
    if (!Lens.IsValid() || !Hiss.IsValid()) return;
    // Input timestamps can briefly precede the last rendered frame.
    Clock = FMath::Max(Clock, SongTime);
    UpdateFrame = GFrameCounter;
    FVector Eye = FVector::ZeroVector;
    FRotator View;
    if (auto* PC = Lens->GetWorld()->GetFirstPlayerController()) PC->GetPlayerViewPoint(Eye, View);
    static const FName States[] = {TEXT("WaveAState"), TEXT("WaveBState")};
    static const FName Offsets[] = {TEXT("WaveAOffset"), TEXT("WaveBOffset")};
    static const FName Points[2][7] = {
        {TEXT("WaveA0"), TEXT("WaveA1"), TEXT("WaveA2"), TEXT("WaveA3"), TEXT("WaveA4"), TEXT("WaveA5"), TEXT("WaveA6")},
        {TEXT("WaveB0"), TEXT("WaveB1"), TEXT("WaveB2"), TEXT("WaveB3"), TEXT("WaveB4"), TEXT("WaveB5"), TEXT("WaveB6")}
    };
    // Keep a live wave in its slot even when the previous volley is removed.
    // A fresh mesh replaces the oldest unused field with no inherited history.
    UProceduralMeshComponent* Slots[2] = {};
    for (int32 I = 0; I < 2; ++I)
        if (auto* Existing = Waves[I].Mesh.Get(); Existing == First || Existing == Second)
            Slots[I] = Existing;
    for (auto* Mesh : {First, Second})
    {
        if (!IsValid(Mesh) || Mesh == Slots[0] || Mesh == Slots[1]) continue;
        const bool bUseSecond = Slots[0] != nullptr || (!Slots[1] && Waves[1].Time < Waves[0].Time);
        const int32 I = bUseSecond ? 1 : 0;
        Slots[I] = Mesh;
        Waves[I] = FWave{};
        Waves[I].Mesh = Mesh;
    }
    for (int32 Slot = 0; Slot < 2; ++Slot)
    {
        UProceduralMeshComponent* Mesh = Slots[Slot];
        if (!IsValid(Mesh) || !Mesh->IsVisible() || !Mesh->IsMeshSectionVisible(Edge)) continue;
        const FProcMeshSection* Blade = Mesh->GetProcMeshSection(Edge);
        auto* EdgeMID = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(Edge));
        if (!Blade || Blade->ProcVertexBuffer.Num() != Columns * Rows || !EdgeMID) continue;
        const FLinearColor Wave = EdgeMID->K2_GetVectorParameterValue(TEXT("Wave"));
        const FTransform& At = Mesh->GetComponentTransform();
        FVector World[7];
        for (int32 I = 0; I < 7; ++I)
        {
            const int32 Index = CrestIndex(12 + I * 22);
            World[I] = At.TransformPosition(Blade->ProcVertexBuffer[Index].Position);
        }
        FWave& Field = Waves[Slot];
        const FVector Offset = Field.History.Record({Clock, World[3], FVector::ZeroVector}, .10).Tip - World[3];
        const double Distance = FVector::Dist(Eye, World[3]);
        const double Gain = FMath::Clamp(double(Wave.G), 0., 1.) * FMath::SmoothStep(0., .12, double(Wave.R)) *
            FMath::SmoothStep(85., 245., Distance);
        // Let the last visible field dissipate behind the wave, away from the near plane.
        if (Gain <= .003 || Distance < 145.) continue;
        Field.Time = Clock;
        Field.Radius = .34 * At.GetScale3D().X;
        Field.Gain = Gain;
        for (int32 I = 0; I < 7; ++I)
            Hiss->SetVectorParameterValue(Points[Slot][I], WorldPoint(World[I]));
        Hiss->SetVectorParameterValue(Offsets[Slot], WorldPoint(Offset));
        if (!bLoggedWave && Gain > .1 && Wave.R >= .14f)
        {
            bLoggedWave = true;
            UE_LOG(LogTemp, Display, TEXT("JX_KATANA hiss wave t=%.3f slot=%d age=%.3f radiusCm=%.1f gain=%.3f lagCm=%.1f"),
                Clock, Slot, Wave.R, Field.Radius, Gain, Offset.Size());
        }
    }
    const bool bA = Waves[0].Apply(*Hiss.Get(), States[0], Clock);
    const bool bB = Waves[1].Apply(*Hiss.Get(), States[1], Clock);
    bWave = bA || bB;
    // Do not clear the hand between a gameplay substep and the final pose callback.
    ApplyHand();
}
}
