#include "JXCombatOptics.h"
#include "JXCityProbe.h"
#if PLATFORM_WINDOWS || PLATFORM_ANDROID
#include "JXWallConcert.h"
#include "JXFireGlove.h"
#include "JXElementImpact.h"
#include "JXGloveTracking.h"
#include "JXThunderGlove.h"
#include "JXWaterShield.h"
#include "JXWaterBolt.h"
#include "Components/PostProcessComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "FistWave.h"
#include "HissBurst.h"
#include "VoidShieldComponent.h"
#include "NiagaraComponent.h"
#include "Engine/Texture.h"
#include "RenderResource.h"
#include "RenderUtils.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DynamicResolutionState.h"
#include "Engine/Engine.h"
#include "GlobalShader.h"
#include "ShaderParameterStruct.h"
#include "OneColorShader.h"
#include "PixelShaderUtils.h"
#if WITH_JX_PICO_ROOM_SCENE
#include "CommonRenderResources.h"
#include "Misc/App.h"
#include "PipelineStateCache.h"
#endif
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "SceneView.h"
#include "StereoRendering.h"
#include "UnrealClient.h"
#include "HAL/IConsoleManager.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

static TAutoConsoleVariable<float> CVarJXFilmScale(
    TEXT("jx.WaterFilmScale"), .50f,
    TEXT("Stereo water film shading scale. 1 uses the original inline path."),
    ECVF_RenderThreadSafe);

class FJXEyeReadPS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FJXEyeReadPS);
    SHADER_USE_PARAMETER_STRUCT(FJXEyeReadPS,FGlobalShader);
    class FArray : SHADER_PERMUTATION_BOOL("JX_ARRAY");
    using FPermutationDomain=TShaderPermutationDomain<FArray>;
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputEye)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray, InputEyes)
        SHADER_PARAMETER(uint32, SliceIndex)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    {
        return IsAndroidPlatform(P.Platform);
    }
};
IMPLEMENT_GLOBAL_SHADER(FJXEyeReadPS, "/Project/JXCombatOptics.usf", "ReadEyePS", SF_Pixel);

class FJXCombatOpticsPS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FJXCombatOpticsPS);
    SHADER_USE_PARAMETER_STRUCT(FJXCombatOpticsPS,FGlobalShader);
    // 0 composite, 1 local, 2 inline water, 3 film grid, 4 full-res composition.
    // 5 reads the matching XR slice directly into the water grid. 6 blends that
    // grid over the existing target, without binding that target as an input.
    // 7 and 8 specialize the original composite for isolated dome / storm.
    // All mixed effects still run in their original order in mode 0.
    class FMode : SHADER_PERMUTATION_INT("JX_OPTICS_MODE",9);
    using FPermutationDomain=TShaderPermutationDomain<FMode>;
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER_TEXTURE(Texture2D, Field)
        SHADER_PARAMETER_TEXTURE(Texture2D, SheenField)
        SHADER_PARAMETER_SAMPLER(SamplerState, FieldSampler)
        SHADER_PARAMETER_SAMPLER(SamplerState, SheenFieldSampler)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneEye)
        SHADER_PARAMETER_SAMPLER(SamplerState, SceneEyeSampler)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, WaterFilm)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray, WaterEye)
        SHADER_PARAMETER(uint32, WaterSlice)
        SHADER_PARAMETER(FVector2f, FilmInvExtent)
        SHADER_PARAMETER(uint32, LocalMask)
        SHADER_PARAMETER_ARRAY(FUintVector4, LocalBins, [4])
        SHADER_PARAMETER(FMatrix44f, EyeRotation)
        SHADER_PARAMETER(FMatrix44f, EyeProjection)
        SHADER_PARAMETER(FVector3f, CameraCm)
        SHADER_PARAMETER(FVector4f, ViewBounds)
        SHADER_PARAMETER(FVector2f, TexelSize)
        SHADER_PARAMETER_ARRAY(FVector4f, LensData,[56])
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    {
        return IsAndroidPlatform(P.Platform);
    }
};
IMPLEMENT_GLOBAL_SHADER(FJXCombatOpticsPS, "/Project/JXCombatOptics.usf", "CombatPS", SF_Pixel);

FJXMobileFeedback::FJXMobileFeedback(const FAutoRegister& AutoRegister, AJXWallConcert& Owner)
    : FHMDSceneViewExtension(AutoRegister), Concert(&Owner), RenderFrame(MakeShared<FFrame,ESPMode::ThreadSafe>()) {}

bool FJXMobileFeedback::FFrame::Active() const
{
    return Data[0].Z > 0 || Data[11].X > 0 || Data[12].W > 0 || Data[28].W > 0 ||
        Data[44].W > 0 || Data[46].W > 0 || Data[48].W+Data[49].W > 0 || Data[50].W+Data[51].W > 0 ||
        Data[52].W > 0 || Data[53].W > 0 || Data[54].W > 0;
}

namespace JXCombat
{
#if WITH_JX_PICO_ROOM_SCENE
    // These global fullscreen shaders have no primitive component to submit
    // their PSOs. Match PixelShaderUtils::InitFullscreenPipelineState and
    // the single-slice RDG attachments used below, including their sRGB flags.
    static void PrecacheOpticsPass(const FGlobalShaderMap* Map, const FRDGTextureDesc& Eye, int32 Mode)
    {
        const bool bArray = Eye.Dimension == ETextureDimension::Texture2DArray;
        const bool bFilmTarget = Mode == 3 || Mode == 5;
        if ((Mode == 5 || Mode == 6) && !bArray) return;
        if (Mode >= 3 && Mode <= 6 && !GPixelFormats[PF_FloatRGBA].Supported) return;

        FGraphicsPipelineStateInitializer Init;
        Init.PrimitiveType = PT_TriangleList;
        Init.RasterizerState = TStaticRasterizerState<>::GetRHI();
        Init.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
        Init.BlendState = Mode == 6 ?
            TStaticBlendState<CW_RGBA,BO_Add,BF_One,BF_InverseSourceAlpha,BO_Add,BF_Zero,BF_InverseSourceAlpha>::GetRHI() :
            TStaticBlendState<CW_RGBA>::GetRHI();
        Init.RenderTargetsEnabled = 1;
        Init.RenderTargetFormats[0] = UE_PIXELFORMAT_TO_UINT8(bFilmTarget ? PF_FloatRGBA : Eye.Format);
        Init.RenderTargetFlags[0] = Mode < 0 || bFilmTarget ?
            TexCreate_ShaderResource | TexCreate_RenderTargetable | (bFilmTarget ? TexCreate_None : Eye.Flags & TexCreate_SRGB) :
            Eye.Flags;
        Init.NumSamples = 1;
        Init.BoundShaderState.VertexDeclarationRHI = GFilterVertexDeclaration.VertexDeclarationRHI;
        Init.BoundShaderState.VertexShaderRHI = TShaderMapRef<FScreenVertexShaderVS>(Map).GetVertexShader();
        if (Mode < 0)
        {
            FJXEyeReadPS::FPermutationDomain Perm;
            Perm.Set<FJXEyeReadPS::FArray>(bArray);
            Init.BoundShaderState.PixelShaderRHI = TShaderMapRef<FJXEyeReadPS>(Map, Perm).GetPixelShader();
        }
        else
        {
            FJXCombatOpticsPS::FPermutationDomain Perm;
            Perm.Set<FJXCombatOpticsPS::FMode>(Mode);
            Init.BoundShaderState.PixelShaderRHI = TShaderMapRef<FJXCombatOpticsPS>(Map, Perm).GetPixelShader();
        }
        // Global shaders live across concert instances. Avoid taking duplicate
        // in-memory cache references when the level is opened again.
        const auto State = PipelineStateCache::CheckPipelineStateInCache(Init);
        if (State != EPSOPrecacheResult::Complete && State != EPSOPrecacheResult::Active)
        {
            FPSOPrecacheRequestParams Params;
            Params.CollectorName = TEXT("JXCombatOptics");
            Params.InMemoryMode = EPSOPrecacheInMemoryMode::Cached;
            PipelineStateCache::PrecacheGraphicsPipelineState(Init, Params);
        }
#if !UE_BUILD_SHIPPING
        UE_LOG(LogTemp, Display, TEXT("JX_OPTICS_PRECACHE mode=%d format=%u array=%d status=%s"),
            Mode, uint32(Init.RenderTargetFormats[0]), int32(bArray), LexToString(PipelineStateCache::CheckPipelineStateInCache(Init)));
#endif
    }
#endif

    // Never drop a second impact / flight, even if the first slot has expired.
    static int32 SelectComposite(uint32 Active, uint32 Local, bool bSecond)
    {
        constexpr uint32 Nonlocal = 1u | 2u | 4u | 8u | 512u;
        if (!Local && !bSecond)
        {
            if ((Active & Nonlocal) == 1u) return 7;
            if ((Active & Nonlocal) == 512u) return 8;
        }
        if (bSecond || (Active & (Nonlocal & ~2u))) return 0;
        return (Active & 2u) ? 2 : 1;
    }

    // Conservative per-eye X/Y masks. LocalGlass does the radial test.
    struct FLocalBins
    {
        uint32 Mask[16]{};

        static int32 Bin(float U)
        {
            return FMath::Min(15,FMath::FloorToInt(16.f*FMath::Clamp(U,0.f,1.f)));
        }
        void Include(int32 Slot,const FVector4f& Anchor)
        {
            // 1.35 is the shader cutoff. Allow a margin for rounding even
            // at the projection edge and on small dynamic-resolution views.
            const float X=1.36f*Anchor.Z+.003f, Y=1.36f*Anchor.W+.003f;
            const int32 LastX=Bin(Anchor.X+X), LastY=Bin(Anchor.Y+Y);
            for(int32 I=Bin(Anchor.X-X);I<=LastX;++I) Mask[I]|=1u<<Slot;
            for(int32 I=Bin(Anchor.Y-Y);I<=LastY;++I) Mask[I]|=1u<<(16+Slot);
        }
    };

    FVector4f Point(const FVector& P,float W)
    {
        return FVector4f(float(P.X),float(P.Y),float(P.Z),W);
    }
    UMaterialInstanceDynamic* ReadLens(UPostProcessComponent* Lens)
    {
        if(Lens && Lens->bEnabled)
            for(const FWeightedBlendable& B:Lens->Settings.WeightedBlendables.Array)
                if(B.Weight>0.f)
                    if(auto* Mat=Cast<UMaterialInstanceDynamic>(B.Object.Get())) return Mat;
        return nullptr;
    }
    struct FOptics
    {
        UMaterialInstanceDynamic* M;
        FVector4f V(FName Key) const
        {
            const FLinearColor Value=M->K2_GetVectorParameterValue(Key);
            return FVector4f(Value.R,Value.G,Value.B,Value.A);
        }
        float S(FName Key) const { return M->K2_GetScalarParameterValue(Key); }
    };
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FJXOpticsCoverageTest,"JieXi.XR.OpticsCoverage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FJXOpticsCoverageTest::RunTest(const FString&)
{
    using JXCombat::FLocalBins;
    using JXCombat::SelectComposite;
    TestEqual(TEXT("Isolated fire guard"), SelectComposite(1,0,false),7);
    TestEqual(TEXT("Isolated thunder guard"), SelectComposite(512,0,false),8);
    TestEqual(TEXT("Splash outside this eye"), SelectComposite(512|128,0,false),8);
    TestEqual(TEXT("Visible water contact"), SelectComposite(1|128,1u<<6,false),0);
    TestEqual(TEXT("Second impact"), SelectComposite(512,0,true),0);
    TestEqual(TEXT("First flight"), SelectComposite(1|4,0,false),0);
    TestEqual(TEXT("Combined guard"), SelectComposite(512|1,0,false),0);
    TestEqual(TEXT("Water grid"), SelectComposite(2,0,false),2);
    TestEqual(TEXT("Local lenses"), SelectComposite(16,1,false),1);
    int32 Rejected=0, Checked=0;
    for(float Eye : {-.031f,.031f})
    {
        const FVector4f Anchors[]={
            FVector4f(-.04f+Eye,.5f,.12f,.16f),FVector4f(1.04f+Eye,.25f,.11f,.14f),
            FVector4f(.35f+Eye,.73f,.06f,.08f),FVector4f(.59f+Eye,.73f,.06f,.08f),
            FVector4f(.46f+Eye,.5f,.09f,.11f),FVector4f(.54f+Eye,.5f,.12f,.14f),
            FVector4f(.50f+Eye,.02f,.24f,.18f),FVector4f(.12f+Eye,.94f,.21f,.23f),
            FVector4f(.25f+Eye,.25f,.0001f,.0002f),FVector4f(.75f+Eye,.5f,.22f,.4f)};
        FLocalBins Bins;
        for(int32 I=0;I<10;++I) Bins.Include(I,Anchors[I]);
        for(int32 Y=0;Y<=128;++Y)
        for(int32 X=0;X<=160;++X)
        {
            const float U=X/160.f, V=Y/128.f;
            const uint32 Mask=Bins.Mask[FLocalBins::Bin(U)] & (Bins.Mask[FLocalBins::Bin(V)]>>16);
            for(int32 I=0;I<10;++I)
            {
                ++Checked;
                if(Mask&(1u<<I))continue;
                ++Rejected;
                const FVector4f& A=Anchors[I];
                if(FMath::Square((U-A.X)/A.Z)+FMath::Square((V-A.Y)/A.W)<1.35f*1.35f)
                {
                    AddError(TEXT("Rejected an active local refraction sample"));
                    return false;
                }
            }
        }
    }
    AddInfo(FString::Printf(TEXT("Local lens tests skipped %d/%d on the synthetic coverage grid"),Rejected,Checked));
    TestTrue(TEXT("Disjoint and overlapping effects use spatial rejection"),Rejected>Checked/2);
    return true;
}
#endif

void FJXMobileFeedback::BeginRenderViewFamily(FSceneViewFamily& Family)
{
    using namespace JXCombat;
    if(Family.Views.IsEmpty() || Family.Views[0]->bIsSceneCapture ||
        !IStereoRendering::IsStereoEyeView(*Family.Views[0])) return;
    FFrame Frame;
#if WITH_JX_PICO_ROOM_SCENE
    // PICO snapshots CurrentDynamicPixelDensity when setting up this family.
    // Copy its public game-thread sample alongside the effect parameters.
    if (GEngine && Family.Views[0]->PrimaryScreenPercentageMethod==EPrimaryScreenPercentageMethod::RawOutput)
    {
        FDynamicResolutionStateInfos Info;
        GEngine->GetDynamicResolutionCurrentStateInfos(Info);
        if (Info.Status==EDynamicResolutionStatus::Enabled || Info.Status==EDynamicResolutionStatus::DebugForceEnabled)
        {
            const float Scale=Info.ResolutionFractionApproximations[GDynamicPrimaryResolutionFraction];
            if (Scale>0.f) Frame.PrimaryScale=FMath::Min(Scale * Family.SecondaryViewFraction,1.f);
        }
    }
#endif
    FVector4f* D=Frame.Data;
    AJXWallConcert* C=Concert.Get();
    if(C && (C->State==AJXWallConcert::EState::Playing || C->State==AJXWallConcert::EState::Practice) && !C->WristCapturesInput())
    {
        // Read the actual instance (including MI_EmberGuard) and all three contacts.
        if(C->PlayerShieldFX)
        {
            for(USceneComponent* Child:C->PlayerShieldFX->GetAttachChildren())
            {
                FOptics L{ReadLens(Cast<UPostProcessComponent>(Child))};
                if(!L.M) continue;
                D[0]=L.V(TEXT("GuardState"));
                D[1]=L.V(TEXT("Centre")); D[1].W=L.S(TEXT("DomeDepth"));
                D[2]=L.V(TEXT("AxisY")); D[2].W=L.S(TEXT("ReleasePhase"));
                D[3]=L.V(TEXT("AxisZ")); D[3].W=L.S(TEXT("InteriorOptics"));
                D[4]=L.V(TEXT("Tint")); D[4].W=L.S(TEXT("FlowSpeed"));
                D[5]=L.V(TEXT("Contact")); D[5].W=L.S(TEXT("HitDuration"));
                D[6]=L.V(TEXT("PreviousContact")); D[6].W=L.S(TEXT("HitRadius"));
                D[7]=L.V(TEXT("OlderContact")); D[7].W=L.S(TEXT("HitGlow"));
                D[8]=FVector4f(L.S(TEXT("Refraction")),L.S(TEXT("Dispersion")),L.S(TEXT("Glow")),L.S(TEXT("DustGlow")));
                D[9]=FVector4f(L.S(TEXT("BurstGlow")),L.S(TEXT("BurstLineOpacity")),L.S(TEXT("BurstReach")),0);
                break;
            }
        }
        if(const AJXWaterShield* Water=C->WaterShield.Get(); Water && Water->Lift>0.f && Water->ShellMaterial
#if PLATFORM_ANDROID && !UE_BUILD_SHIPPING
            && !JXCityProbe::SuppressWater(C->GetWorld())
#endif
        )
        {
            UTexture *Glass=nullptr,*Sheen=nullptr;
            Water->ShellMaterial->GetTextureParameterValue(FMaterialParameterInfo(TEXT("GlassField")),Glass);
            Water->ShellMaterial->GetTextureParameterValue(FMaterialParameterInfo(TEXT("SheenField")),Sheen);
            if(Glass && Sheen)
            {
                Frame.WaterField=Glass->TextureReference.TextureReferenceRHI;
                Frame.WaterSheen=Sheen->TextureReference.TextureReferenceRHI;
            }
            D[11]=FVector4f(Water->Lift,Water->FilmTime,Water->GetFilmLight(),Frame.WaterField && Frame.WaterSheen ? 1.f:0.f);
            D[1]=Point(Water->GetActorLocation(),Water->SphereRadius);
            D[2]=Point(Water->Facing(),0);
        }
        if(C->UsingThunder() && C->ThunderGlove)
        {
            const FJXThunderGlove& Arc=*C->ThunderGlove;
            D[54]=FVector4f(Arc.GuardTime,Arc.ShellRadius,0,Arc.GuardWeight);
            D[1]=Point(Arc.BodyCentre,Arc.ShellRadius);
        }
        int Flight=0,Hit=0;
        // Each hand can have a flight and a contact alive simultaneously.
        for(int I=C->PlayerEffectActors.Num()-1;I>=0 && (Flight<2 || Hit<2);--I)
        {
            AActor* A=C->PlayerEffectActors[I].Get();
            if(!A || A->IsHidden()) continue;
            const bool Wave=A->IsA<AFistWave>();
            if(Wave ? Flight>=2 : (Hit>=2 || !A->IsA<AHissBurst>())) continue;
            FOptics L{ReadLens(A->FindComponentByClass<UPostProcessComponent>())};
            if(!L.M) continue;
            if(Wave)
            {
                FVector4f* P=D+12+8*Flight++;
                P[0]=L.V(TEXT("Source")); P[0].W=L.S(TEXT("VortexRadiusScale"));
                P[1]=L.V(TEXT("WakeA")); P[1].W=L.S(TEXT("SpinRate"));
                P[2]=L.V(TEXT("WakeB")); P[2].W=L.S(TEXT("VaporDensity"));
                P[3]=L.V(TEXT("WakeC")); P[3].W=L.S(TEXT("OrbitHighlights"));
                P[4]=L.V(TEXT("State")); P[5]=L.V(TEXT("Optical"));
                P[6]=L.V(TEXT("WarmTint")); P[6].W=L.S(TEXT("EyeIntensity"));
                P[7]=L.V(TEXT("Envelope"));
            }
            else
            {
                FVector4f* P=D+28+8*Hit++;
                P[0]=L.V(TEXT("Origin")); P[0].W=L.S(TEXT("Extent"));
                P[1]=L.V(TEXT("Shape")); P[1].W=L.S(TEXT("Phase"));
                P[2]=L.V(TEXT("BeamSettings")); P[2].W=L.S(TEXT("LensScale"));
                P[3]=L.V(TEXT("Orientation")); P[4]=L.V(TEXT("Hot")); P[5]=L.V(TEXT("Cold"));
                P[6]=FVector4f(L.S(TEXT("Warp")),L.S(TEXT("Split")),L.S(TEXT("Spectrum")),L.S(TEXT("UpperHemisphere")));
            }
        }
        if(const FJXFireGlove* Fire=C->FireGlove.Get())
        {
            int N=0;
            for(int I=Fire->Bursts.Num()-1;I>=0 && N<2;--I)
            {
                const auto& B=Fire->Bursts[I];
                if(B.Age>=JXElementImpact::Duration || !B.Sparks.IsValid()) continue;
                // LocalGlass has a 0.46 s fire profile and a 0.42 s water profile.
                // Drive both from the same contact clock, one bounded lens per hit.
                const float Radius=B.HeatRadius>0.f ? B.HeatRadius : B.InitialScale*143.f;
                D[44+N]=Point(B.Contact,Radius);
                D[55][2+N]=B.HeatRadius>0.f ? FJXFireGlove::BossHeatGain : 1.f;
                D[10][N++]=.46f*(B.Age/JXElementImpact::Duration);
            }
            N=0;
            for(const auto& Entry:Fire->Flights)
            {
                const auto& F=Entry.Value;
                D[46+N]=Point(F.Origin+F.Distance*F.Direction,8.f);
                if(++N==2) break;
            }
        }
        for(const auto& Ref:C->WaterCasts)
        {
            const AJXWaterBolt* T=Ref.Get();
            if(!T) continue;
            const int Side=FMath::Clamp(T->HandIndex,0,1);
            if(T->bTravelling) D[48+Side]=Point(T->WaterCenter,T->OrbRadius);
            if(T->bSplashing && T->ImpactAge<JXElementImpact::Duration)
            {
                D[50+Side]=Point(T->WaterCenter,T->SplashRadius);
                D[10][2+Side]=.42f*(T->ImpactAge/JXElementImpact::Duration);
            }
        }
        if(!C->UsingThunder())
        {
            // ZW already hold the heat gain of the two independent fire contacts.
            D[55].X=C->GetWorld()->GetTimeSeconds();
            D[55].Y=C->FireGlove?1.f:C->WaterBoltClass?2.f:0.f;
            for(int I=0;I<2;++I)
                if(C->PlayerPunchAge[I]<.36f)
                {
                    if(C->GloveTracking && C->GloveTracking->HasHand(I))
                        D[52+I]=Point(C->FireGlove?C->GloveOrigin(I,C->GloveTracking->FistCenter[I]):
                            C->GloveTracking->FistCenter[I],9.f);
                    else if(auto* Hand=C->PlayerHands[I].Get();Hand && Hand->IsVisible())
                        D[52+I]=Point(Hand->GetComponentTransform().TransformPosition(FVector(0,7,0)),9.f);
                }
        }
    }
    // A transition to idle must clear the render thread packet exactly once.
    // Idle frames have no readers for the remaining pose and clock fields.
    const bool bActive=Frame.Active();
    if(!bActive && !bLastPacketActive) return;
    bLastPacketActive=bActive;
    ENQUEUE_RENDER_COMMAND(JXCombatFrame)([Packet=RenderFrame,Frame](FRHICommandListImmediate&){ *Packet=Frame; });
}

void FJXMobileFeedback::PostRenderViewFamily_RenderThread(FRDGBuilder& Graph,FSceneViewFamily& Family)
{
    const bool bActive = RenderFrame->Active();
    if(Family.Views.IsEmpty() || !Family.RenderTarget ||
        !IStereoRendering::IsStereoEyeView(*Family.Views[0]) || Family.Views[0]->bIsSceneCapture) return;
#if WITH_JX_PICO_ROOM_SCENE
    // Queue one job every few stereo frames during the intro, well before
    // the first block. Do not issue extra draws or wait for compilation.
    constexpr int32 Stride = 8;
    constexpr int32 EndFrame = Stride * (1 + FJXCombatOpticsPS::FMode::PermutationCount);
    const bool bSubmit = OpticsPrecacheFrame < EndFrame && ++OpticsPrecacheFrame % Stride == 0;
    if (!bSubmit && !bActive) return;
#else
    if (!bActive) return;
#endif
    FRDGTextureRef Eyes=Family.RenderTarget->GetRenderTargetTexture(Graph);
#if WITH_JX_PICO_ROOM_SCENE
    if (bSubmit && FApp::ShouldUseThreadingForPerformance() && PipelineStateCache::IsPSOPrecachingEnabled())
    {
        if (Eyes && Eyes->Desc.NumSamples == 1 && EnumHasAnyFlags(Eyes->Desc.Flags, TexCreate_ShaderResource))
            JXCombat::PrecacheOpticsPass(GetGlobalShaderMap(Family.Views[0]->GetShaderPlatform()), Eyes->Desc,
                OpticsPrecacheFrame / Stride - 2);
        else
            OpticsPrecacheFrame -= Stride; // Retry after the initial XR swapchain transition.
    }
    if (!bActive) return;
#endif
    if(!Eyes) return;
    const auto& Desc=Eyes->Desc;
    const bool Array=Desc.Dimension==ETextureDimension::Texture2DArray;
    if(!EnumHasAnyFlags(Desc.Flags,TexCreate_ShaderResource) || Desc.NumSamples!=1)
    {
        if(!Reported) UE_LOG(LogTemp,Warning,TEXT("JX_OPTICS unsampleable stereo target samples=%d flags=%llu"),Desc.NumSamples,uint64(Desc.Flags));
        Reported=0xffff;
        return;
    }
    const FVector4f* D=RenderFrame->Data;
    const uint32 Active=(D[0].Z>0 ? 1u:0u) | (D[11].X>0 ? 2u:0u) | (D[12].W>0 ? 4u:0u) |
        (D[28].W>0 ? 8u:0u) | (D[44].W>0 ? 16u:0u) | (D[46].W>0 ? 32u:0u) |
        (D[48].W+D[49].W>0 ? 64u:0u) | (D[50].W+D[51].W>0 ? 128u:0u) | (D[54].W>0 ? 512u:0u) | (D[52].W+D[53].W>0 ? 256u:0u);
    if(Active & ~Reported)
    {
        UE_LOG(LogTemp,Display,TEXT("JX_OPTICS stereo %dx%d layers=%d mask=%u veil=%.0f guard=%.2f tint=%.2f,%.2f,%.2f"),
            Desc.Extent.X,Desc.Extent.Y,Desc.ArraySize,Active,D[11].W,D[0].Z,D[4].X,D[4].Y,D[4].Z);
        Reported|=Active;
    }
    // OpenXR guarantees sampling here, not TRANSFER_SRC. Draw the eye into one
    // reusable scratch surface. Preserve the compositor's alpha and other eye.
    const FRDGTextureDesc Snapshot=FRDGTextureDesc::Create2D(Desc.Extent,Desc.Format,FClearValueBinding::None,
        TexCreate_ShaderResource|TexCreate_RenderTargetable|(Desc.Flags&TexCreate_SRGB));
    FRDGTextureRef Copy=nullptr;
    const float PrimaryScale=RenderFrame->PrimaryScale;
#if WITH_JX_PICO_ROOM_SCENE
#if !UE_BUILD_SHIPPING
    static double NextLog=0.;
    if (FPlatformTime::Seconds()>=NextLog)
    {
        NextLog=FPlatformTime::Seconds()+5.;
        UE_LOG(LogTemp,Display,TEXT("JX_EYE_BUFFER scale=%.3f extent=%dx%d"),PrimaryScale,Desc.Extent.X,Desc.Extent.Y);
    }
#endif
#endif
    int32 Eye=0;
    for(const FSceneView* V:Family.Views)
    {
        if(!IStereoRendering::IsStereoEyeView(*V)) continue;
        FIntRect R=V->UnscaledViewRect;
        if (Array && PrimaryScale<1.f)
            R.Max=R.Min+FIntPoint(FMath::CeilToInt(R.Width()*PrimaryScale),FMath::CeilToInt(R.Height()*PrimaryScale));
        if(R.Width()<=0 || R.Height()<=0 || R.Min.X<0 || R.Min.Y<0 || R.Max.X>Desc.Extent.X ||
            R.Max.Y>Desc.Extent.Y || (Array && Eye>=Desc.ArraySize)) return;
        FIntRect Draw=R, ReadArea=R;
        // Project once per eye. The same projection defines both the mask
        // and the conservative read bounds. An offscreen hand must not
        // enlarge the other hand's copy rectangle to the full viewport.
        const FMatrix& Proj=V->ViewMatrices.GetViewToClip();
        const FMatrix& View=V->ViewMatrices.GetTranslatedViewMatrix();
        const FVector Origin=V->ViewMatrices.GetViewOrigin();
        JXCombat::FLocalBins Bins;
        FVector4f LocalAnchors[10];
        uint32 VisibleMask=0;
        for(int32 Slot=44;Slot<=53;++Slot)
        {
            const FVector4f& A=D[Slot];
            if(A.W<=.0001f) continue;
            const FVector4 Local=View.TransformVector(FVector(A.X,A.Y,A.Z)-Origin);
            if(Local.Z<=2.) continue;
            const FVector4 Clip=Proj.TransformFVector4(FVector4(Local.X,Local.Y,Local.Z,1.));
            if(Clip.W<=0.) continue;
            const double Scale=.5*A.W/Clip.W;
            const FVector4f Q(float(.5+.5*Clip.X/Clip.W),float(.5-.5*Clip.Y/Clip.W),
                float(FMath::Abs(Proj.M[0][0])*Scale),float(FMath::Abs(Proj.M[1][1])*Scale));
            // LocalGlass has no support beyond 1.35 radii.
            if(Q.X+1.36f*Q.Z<0.f || Q.Y+1.36f*Q.W<0.f ||
               Q.X-1.36f*Q.Z>1.f || Q.Y-1.36f*Q.W>1.f) continue;
            Bins.Include(Slot-44,Q);
            LocalAnchors[Slot-44]=Q;
            VisibleMask|=1u<<(Slot-44);
        }
        // LocalGlass has finite support. Re-project each hand for each eye.
        // Global shields and waves still require the entire eye (including wakes).
        if((Active & (1u|2u|4u|512u))==0)
        {
            int32 X0=R.Max.X,Y0=R.Max.Y,X1=R.Min.X,Y1=R.Min.Y;
            const auto Expand=[&](double X,double Y,double W,double H)
            {
                X0=FMath::Min(X0,FMath::FloorToInt(X-W)); Y0=FMath::Min(Y0,FMath::FloorToInt(Y-H));
                X1=FMath::Max(X1,FMath::CeilToInt(X+W)); Y1=FMath::Max(Y1,FMath::CeilToInt(Y+H));
            };
            for(int32 I=0;I<10;++I)
            {
                if(!(VisibleMask & (1u<<I))) continue;
                const FVector4f& Q=LocalAnchors[I];
                Expand(R.Min.X+double(Q.X)*R.Width(),R.Min.Y+double(Q.Y)*R.Height(),
                    1.36*Q.Z*R.Width()+4.,1.36*Q.W*R.Height()+4.);
            }
            const auto Include=[&](int32 Slot,double Radius,double NearZ)
            {
                const FVector4f& A=D[Slot];
                if(A.W<=0.f)return;
                const FVector4 P=View.TransformVector(FVector(A.X,A.Y,A.Z)-Origin);
                if(P.Z<=NearZ)return;
                const FVector4 Clip=Proj.TransformFVector4(FVector4(P.X,P.Y,P.Z,1.));
                if(Clip.W<=0.)return;
                const double X=R.Min.X+.5*R.Width()*(1.+Clip.X/Clip.W);
                const double Y=R.Min.Y+.5*R.Height()*(1.-Clip.Y/Clip.W);
                const double W=.5*R.Width()*FMath::Abs(Proj.M[0][0])*A.W*Radius/Clip.W+4.;
                const double H=.5*R.Height()*FMath::Abs(Proj.M[1][1])*A.W*Radius/Clip.W+4.;
                Expand(X,Y,W,H);
            };
            for(int I : {28,36})Include(I,FMath::Max(1.96,1.56*D[I+2].W),1.);
            Draw=FIntRect(FMath::Max(X0,R.Min.X),FMath::Max(Y0,R.Min.Y),
                FMath::Min(X1,R.Max.X),FMath::Min(Y1,R.Max.Y));
            if(Draw.Width()<=0 || Draw.Height()<=0){++Eye;continue;}
            // Local refraction falls to zero at the edge. Leave four more pixels
            // for filtering. Impacts may read far away for chromatic separation.
            if(!(Active&8u))
                ReadArea=FIntRect(FMath::Max(X0-4,R.Min.X),FMath::Max(Y0-4,R.Min.Y),
                    FMath::Min(X1+4,R.Max.X),FMath::Min(Y1+4,R.Max.Y));
        }
        const FGlobalShaderMap* Map=GetGlobalShaderMap(V->GetShaderPlatform());
        const int32 RequestedMode=JXCombat::SelectComposite(Active,VisibleMask,D[20].W>0.f || D[36].W>0.f);
        bool bOnlyFilm=false;
#if WITH_JX_PICO_ROOM_SCENE
        const float FilmScale=FMath::Clamp(CVarJXFilmScale.GetValueOnRenderThread(),.5f,1.f);
        const bool bGrid=RequestedMode==2 && D[11].W>0.f && FilmScale<1.f && GPixelFormats[PF_FloatRGBA].Supported;
        bOnlyFilm=bGrid && Array && !VisibleMask;
#endif
#if WITH_JX_PICO_ROOM_SCENE && !UE_BUILD_SHIPPING
        if (RequestedMode >= 7 && !(Reported & (1u << (RequestedMode+10))))
        {
            Reported |= 1u << (RequestedMode+10);
            UE_LOG(LogTemp,Display,TEXT("JX_OPTICS isolated=%d eye=%d mask=%u"),RequestedMode,Eye,Active);
        }
#endif
        // No other lens to refract this eye. Do not copy the entire stereo buffer.
        if(!bOnlyFilm)
        {
            if(!Copy) Copy=Graph.CreateTexture(Snapshot,TEXT("JXCombatEye"));
            auto* In=Graph.AllocParameters<FJXEyeReadPS::FParameters>();
            In->InputEye=Array?nullptr:Eyes;
            In->InputEyes=Array?Eyes:nullptr;
            In->SliceIndex=Eye;
            In->RenderTargets[0]=FRenderTargetBinding(Copy,ERenderTargetLoadAction::ENoAction);
            FJXEyeReadPS::FPermutationDomain Perm;
            Perm.Set<FJXEyeReadPS::FArray>(Array);
            const TShaderMapRef<FJXEyeReadPS> Read(Map,Perm);
            FPixelShaderUtils::AddFullscreenPass(Graph,Map,RDG_EVENT_NAME("JXOpticsRead"),Read,In,ReadArea);
        }

        auto* P=Graph.AllocParameters<FJXCombatOpticsPS::FParameters>();
        P->Field=RenderFrame->WaterField ? static_cast<FRHITexture*>(RenderFrame->WaterField.GetReference()) : GWhiteTexture->TextureRHI.GetReference();
        P->SheenField=RenderFrame->WaterSheen ? static_cast<FRHITexture*>(RenderFrame->WaterSheen.GetReference()) : GWhiteTexture->TextureRHI.GetReference();
        P->FieldSampler=TStaticSamplerState<SF_Trilinear,AM_Wrap,AM_Wrap,AM_Wrap>::GetRHI();
        P->SheenFieldSampler=TStaticSamplerState<SF_Trilinear,AM_Clamp,AM_Clamp,AM_Clamp>::GetRHI();
        P->SceneEye=bOnlyFilm ? nullptr : Copy;
        P->WaterEye=nullptr;
        P->WaterSlice=Eye;
        P->WaterFilm=nullptr;
        P->FilmInvExtent=FVector2f::ZeroVector;
        P->LocalMask=VisibleMask;
        for(int32 I=0; I<4; ++I)
            P->LocalBins[I]=FUintVector4(Bins.Mask[4*I],Bins.Mask[4*I+1],Bins.Mask[4*I+2],Bins.Mask[4*I+3]);
        P->SceneEyeSampler=TStaticSamplerState<SF_Bilinear,AM_Clamp,AM_Clamp,AM_Clamp>::GetRHI();
        P->EyeRotation=FMatrix44f(V->ViewMatrices.GetTranslatedViewMatrix());
        P->EyeProjection=FMatrix44f(V->ViewMatrices.GetViewToClip());
        P->CameraCm=FVector3f(V->ViewMatrices.GetViewOrigin());
        P->ViewBounds=FVector4f(R.Min.X,R.Min.Y,R.Width(),R.Height());
        P->TexelSize=FVector2f(1.f/Desc.Extent.X,1.f/Desc.Extent.Y);
        for(int I=0;I<56;++I) P->LensData[I]=D[I];
        P->RenderTargets[0]=FRenderTargetBinding(Eyes,ERenderTargetLoadAction::ELoad,0,Array?Eye:-1);
        for(int I=0;I<10;++I)
            if(VisibleMask & (1u<<I)) P->LensData[44+I]=LocalAnchors[I];
        FJXCombatOpticsPS::FPermutationDomain Variant;
        int32 Mode=RequestedMode;
#if WITH_JX_PICO_ROOM_SCENE
        if(bGrid)
        {
            const FIntPoint Size(FMath::CeilToInt(R.Width()*FilmScale),FMath::CeilToInt(R.Height()*FilmScale));
            const auto FilmDesc=FRDGTextureDesc::Create2D(Size,PF_FloatRGBA,FClearValueBinding::None,
                TexCreate_ShaderResource|TexCreate_RenderTargetable);
            FRDGTextureRef Film=Graph.CreateTexture(FilmDesc,TEXT("JXWaterFilm"));
            auto* Pass=Graph.AllocParameters<FJXCombatOpticsPS::FParameters>();
            *Pass=*P;
            Pass->FilmInvExtent=FVector2f(1.f/Size.X,1.f/Size.Y);
            Pass->RenderTargets[0]=FRenderTargetBinding(Film,ERenderTargetLoadAction::ENoAction);
            Pass->WaterEye=bOnlyFilm ? Eyes : nullptr;
            Variant.Set<FJXCombatOpticsPS::FMode>(bOnlyFilm ? 5 : 3);
            const TShaderMapRef<FJXCombatOpticsPS> FilmPS(Map,Variant);
            FPixelShaderUtils::AddFullscreenPass(Graph,Map,RDG_EVENT_NAME("JXWaterFilm"),FilmPS,Pass,
                FIntRect(0,0,Size.X,Size.Y));
            Mode=bOnlyFilm ? 6 : 4;
            P->WaterFilm=Film;
#if !UE_BUILD_SHIPPING
            static bool LoggedFilm=false;
            if(!LoggedFilm)
            {
                UE_LOG(LogTemp,Display,TEXT("JX_OPTICS water film=%dx%d view=%dx%d direct=%d"),Size.X,Size.Y,R.Width(),R.Height(),int32(bOnlyFilm));
                LoggedFilm=true;
            }
#endif
        }
#endif
        Variant.Set<FJXCombatOpticsPS::FMode>(Mode);
        const TShaderMapRef<FJXCombatOpticsPS> PS(Map,Variant);
        // UE stores remaining passthrough here. Zero source alpha contribution
        // in the alpha channel and attenuate the destination exactly once.
        FRHIBlendState* Blend=bOnlyFilm ?
            TStaticBlendState<CW_RGBA,BO_Add,BF_One,BF_InverseSourceAlpha,BO_Add,BF_Zero,BF_InverseSourceAlpha>::GetRHI() :
            TStaticBlendState<CW_RGBA>::GetRHI();
        FPixelShaderUtils::AddFullscreenPass(Graph,Map,RDG_EVENT_NAME("JXCombatOptics"),PS,P,Draw,Blend);
        ++Eye;
    }
}
#endif
