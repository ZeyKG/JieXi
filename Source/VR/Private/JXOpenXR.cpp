#include "JXOpenXR.h"
#include "Engine/Engine.h"
#include "IHeadMountedDisplay.h"
#include "IXRTrackingSystem.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#if PLATFORM_WINDOWS || PLATFORM_ANDROID
#include "IOpenXRExtensionPlugin.h"
#include "IOpenXRHMD.h"
#include "IOpenXRHMDModule.h"
#include "InputCoreTypes.h"
#include "OpenXRCore.h"
#include "Templates/Atomic.h"
#include "Templates/TypeCompatibleBytes.h"
#if PLATFORM_ANDROID
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "JXFocus3Alpha.h"
#include "JXPortal.h"
#include "JXRoomPlaneProbe.h"
#endif

namespace
{
    constexpr const char* FocusProfilePath = "/interaction_profiles/htc/vive_focus3_controller";
    const FName FocusKeys[] = {
        TEXT("JXFocus3_Left_Squeeze_Click"), TEXT("JXFocus3_Right_Squeeze_Click"),
        TEXT("JXFocus3_Right_A_Click"), TEXT("JXFocus3_Right_B_Click")
    };

    template <typename Function>
    bool ResolveXR(XrInstance Instance, const char* Name, Function& Out)
    {
        PFN_xrVoidFunction Address = nullptr;
        const XrResult Result = xrGetInstanceProcAddr(Instance, Name, &Address);
        Out = BitCast<Function>(Address);
        return XR_SUCCEEDED(Result) && Out != nullptr;
    }

#if PLATFORM_ANDROID
    // UE's baked aperture draws its rim at UV radius 0.476 and outward.
    // Keep the view's alpha aperture inside the rim of the same plane.
    constexpr double ReturnPortalUVRadius = 0.475;

    TOptional<FJXReturnPortalAperture> GetReturnPortalAperture(const AJXPortal* Portal)
    {
        if (!IsValid(Portal) || Portal->IsHidden() || !Portal->DoorVisual || !Portal->DoorVisual->IsVisible()) return {};
        const UStaticMesh* Mesh = Portal->DoorVisual->GetStaticMesh();
        if (!Mesh) return {};
        const FBoxSphereBounds Bounds = Mesh->GetBounds();
        const FTransform& Door = Portal->DoorVisual->GetComponentTransform();
        const FVector Scale = Door.GetScale3D().GetAbs();
        const double HalfLength = 2. * ReturnPortalUVRadius * Bounds.BoxExtent.X * Scale.X;
        const double HalfWidth = 2. * ReturnPortalUVRadius * Bounds.BoxExtent.Y * Scale.Y;
        if (HalfLength <= UE_SMALL_NUMBER || HalfWidth <= UE_SMALL_NUMBER || Bounds.BoxExtent.Z > UE_SMALL_NUMBER) return {};
        return FJXReturnPortalAperture{Door.TransformPosition(Bounds.Origin), Door.GetUnitAxis(EAxis::X) / HalfLength,
            Door.GetUnitAxis(EAxis::Y) / HalfWidth, Door.GetUnitAxis(EAxis::Z)};
    }
#endif

    class FJXOpenXRExtension final : public IOpenXRExtensionPlugin
    {
    public:
        TAtomic<bool> bAvailable{false};
        TAtomic<bool> bHubRequested{false};
        TAtomic<uint32> RoomOriginRevision{0};
#if WITH_JX_PICO_ROOM_SCENE
        // OnEvent and the wall concert tick both run on the game thread.
        bool bWorldLock = false;
        TArray<XrEventDataReferenceSpaceChangePending> PendingOrigins;
        XrTime LastRebase = 0;
        XrReferenceSpaceType ActiveSpace() const
        {
            if (!GEngine || !GEngine->XRSystem.IsValid()) return XR_REFERENCE_SPACE_TYPE_MAX_ENUM;
            switch(GEngine->XRSystem->GetTrackingOrigin())
            {
            case EHMDTrackingOrigin::Stage: return XR_REFERENCE_SPACE_TYPE_STAGE;
            case EHMDTrackingOrigin::LocalFloor: return XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR;
            case EHMDTrackingOrigin::Local: return XR_REFERENCE_SPACE_TYPE_LOCAL;
            default: return XR_REFERENCE_SPACE_TYPE_MAX_ENUM;
            }
        }
#endif
#if PLATFORM_ANDROID
        TAtomic<bool> bCorrectWaveAlpha{false};
#endif

        FString GetDisplayName() override { return TEXT("JieXi OpenXR"); }

        bool GetOptionalExtensions(TArray<const ANSICHAR*>& Extensions) override
        {
            Extensions.Add(XR_HTC_VIVE_FOCUS3_CONTROLLER_INTERACTION_EXTENSION_NAME);
            Extensions.Add(XR_HTC_PASSTHROUGH_EXTENSION_NAME);
#if PLATFORM_ANDROID
            Extensions.Add(XR_FB_PASSTHROUGH_EXTENSION_NAME);
            Extensions.Add(XR_EXT_PLANE_DETECTION_EXTENSION_NAME);
#endif
            return true;
        }

#if PLATFORM_ANDROID
        void PostGetSystem(XrInstance InInstance, XrSystemId InSystem) override
        {
            if (IOpenXRHMDModule::Get().IsExtensionEnabled(XR_EXT_PLANE_DETECTION_EXTENSION_NAME))
                JXRoomPlaneProbe::LogCapabilities(InInstance, InSystem);
        }
#endif

        void OnEvent(XrSession, const XrEventDataBaseHeader* Event) override
        {
            if (Event->type != XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) return;
            const auto* Change = reinterpret_cast<const XrEventDataReferenceSpaceChangePending*>(Event);
            if (Change->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_VIEW) return;
#if WITH_JX_PICO_ROOM_SCENE
            if (bWorldLock)
            {
                const auto Active = ActiveSpace();
                UE_LOG(LogTemp,Display,TEXT("JX_XR_ORIGIN event=%d active=%d valid=%d time=%lld"),
                    int32(Change->referenceSpaceType),int32(Active),int32(Change->poseValid),int64(Change->changeTime));
                // Some runtimes announce LOCAL, LOCAL_FLOOR and STAGE together.
                // Do not apply the same physical change three times.
                if (Change->referenceSpaceType == Active)
                {
                    auto& Entry = PendingOrigins.Add_GetRef(*Change);
                    Entry.next = nullptr;
                }
                return;
            }
#endif
            ++RoomOriginRevision;
        }

        bool GetInteractionProfiles(XrInstance InInstance, TArray<FString>& Prefixes, TArray<XrPath>& Paths,
            TArray<bool>& Haptics) override
        {
            XrPath Profile = XR_NULL_PATH;
            if (!IOpenXRHMDModule::Get().IsExtensionEnabled(XR_HTC_VIVE_FOCUS3_CONTROLLER_INTERACTION_EXTENSION_NAME) ||
                XR_FAILED(xrStringToPath(InInstance, FocusProfilePath, &Profile))) return false;
            Prefixes.Add(TEXT("JXFocus3"));
            Paths.Add(Profile);
            Haptics.Add(true);
            return true;
        }

        bool GetInputKeyOverrides(TArray<FInputKeyOpenXRProperties>& Overrides) override
        {
            const TCHAR* Profile = TEXT("JXFocus3");
            Overrides.Add({FocusKeys[0].ToString(), Profile, TEXT("/user/hand/left/input/squeeze/click")});
            Overrides.Add({FocusKeys[1].ToString(), Profile, TEXT("/user/hand/right/input/squeeze/click")});
            Overrides.Add({FocusKeys[2].ToString(), Profile, TEXT("/user/hand/right/input/a/click")});
            Overrides.Add({FocusKeys[3].ToString(), Profile, TEXT("/user/hand/right/input/b/click")});
            return true;
        }

        void PostCreateInstance(XrInstance InInstance) override
        {
            Instance = InInstance;
            XrInstanceProperties Runtime{XR_TYPE_INSTANCE_PROPERTIES};
            if (XR_SUCCEEDED(xrGetInstanceProperties(Instance, &Runtime)))
            {
                UE_LOG(LogTemp, Display, TEXT("JX XR: runtime %hs"), Runtime.runtimeName);
#if PLATFORM_ANDROID
                bIsWaveRuntime = FCStringAnsi::Stricmp(Runtime.runtimeName, "VIVE WAVE") == 0;
#endif
            }
            UE_LOG(LogTemp, Display, TEXT("JX XR: HTC passthrough extension=%d, joint tracking=%d"),
                IOpenXRHMDModule::Get().IsExtensionEnabled(XR_HTC_PASSTHROUGH_EXTENSION_NAME),
                IOpenXRHMDModule::Get().IsExtensionEnabled(XR_EXT_HAND_TRACKING_EXTENSION_NAME));
        }

        void PostCreateSession(XrSession Session) override
        {
            if (FParse::Param(FCommandLine::Get(), TEXT("JXNoPassthrough"))) return;
            XrResult Result = XR_ERROR_FEATURE_UNSUPPORTED;
            PFN_xrCreatePassthroughHTC Create = nullptr;
            if (IOpenXRHMDModule::Get().IsExtensionEnabled(XR_HTC_PASSTHROUGH_EXTENSION_NAME) &&
                ResolveXR(Instance, "xrCreatePassthroughHTC", Create) && ResolveXR(Instance, "xrDestroyPassthroughHTC", DestroyHTC))
            {
                const XrPassthroughCreateInfoHTC Info{XR_TYPE_PASSTHROUGH_CREATE_INFO_HTC, nullptr, XR_PASSTHROUGH_FORM_PLANAR_HTC};
                Result = Create(Session, &Info, &LayerHTC.passthrough);
            }
#if PLATFORM_ANDROID
            bCorrectWaveAlpha.Store(bIsWaveRuntime && XR_SUCCEEDED(Result));
            PFN_xrCreatePassthroughFB CreateFB = nullptr;
            PFN_xrCreatePassthroughLayerFB CreateLayer = nullptr;
            if (XR_FAILED(Result) && IOpenXRHMDModule::Get().IsExtensionEnabled(XR_FB_PASSTHROUGH_EXTENSION_NAME) &&
                ResolveXR(Instance, "xrCreatePassthroughFB", CreateFB) && ResolveXR(Instance, "xrDestroyPassthroughFB", DestroyFB) &&
                ResolveXR(Instance, "xrCreatePassthroughLayerFB", CreateLayer) &&
                ResolveXR(Instance, "xrDestroyPassthroughLayerFB", DestroyLayer))
            {
                const XrPassthroughCreateInfoFB Info{XR_TYPE_PASSTHROUGH_CREATE_INFO_FB, nullptr, XR_PASSTHROUGH_IS_RUNNING_AT_CREATION_BIT_FB};
                Result = CreateFB(Session, &Info, &Passthrough);
                if (XR_SUCCEEDED(Result))
                {
                    const XrPassthroughLayerCreateInfoFB LayerInfo{ XR_TYPE_PASSTHROUGH_LAYER_CREATE_INFO_FB, nullptr,
                        Passthrough, XR_PASSTHROUGH_IS_RUNNING_AT_CREATION_BIT_FB, XR_PASSTHROUGH_LAYER_PURPOSE_RECONSTRUCTION_FB };
                    Result = CreateLayer(Session, &LayerInfo, &LayerFB.layerHandle);
                    if (XR_FAILED(Result))
                    {
                        DestroyFB(Passthrough);
                        Passthrough = XR_NULL_HANDLE;
                    }
                }
            }
#endif
            bAvailable.Store(XR_SUCCEEDED(Result));
            UE_LOG(LogTemp, Display, TEXT("JX XR: passthrough capability=%d (XrResult=%d)"), bAvailable.Load(), Result);
        }

#if PLATFORM_ANDROID
        void PostBeginFrame_RHIThread(XrTime DisplayTime) override
        {
            CameraDisplayTime = DisplayTime;
        }
#endif

        const void* OnEndProjectionLayer_RHIThread(XrSession, int32 LayerIndex, const void* Next, XrCompositionLayerFlags& Flags) override
        {
            if (LayerIndex == 0)
            {
                bool bCameraFrame = bHubRequested.Load();
#if PLATFORM_ANDROID
                const bool bMaskedCameraFrame = JXFocus3Alpha::ConsumeCameraFrame_RHIThread(CameraDisplayTime);
                if (bCorrectWaveAlpha.Load()) bCameraFrame = bMaskedCameraFrame;
#endif
                bSubmitUnderlayForFrame = bCameraFrame && bAvailable.Load();
                if (bSubmitUnderlayForFrame) Flags |= XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
                else Flags &= ~XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
            }
            return Next;
        }

        void UpdateCompositionLayers_RHIThread(XrSession, TArray<XrCompositionLayerBaseHeader*>& Headers) override
        {
            const bool bSubmitUnderlay = bSubmitUnderlayForFrame && !Headers.IsEmpty();
            bSubmitUnderlayForFrame = false;
            if (!bSubmitUnderlay) return;
            if (LayerHTC.passthrough)
                Headers.Insert(reinterpret_cast<XrCompositionLayerBaseHeader*>(&LayerHTC), 0);
#if PLATFORM_ANDROID
            else if (LayerFB.layerHandle)
                Headers.Insert(reinterpret_cast<XrCompositionLayerBaseHeader*>(&LayerFB), 0);
#endif
        }

        void OnDestroySession(XrSession) override
        {
#if WITH_JX_PICO_ROOM_SCENE
            PendingOrigins.Reset();
            LastRebase=0;
            if (bWorldLock) ++RoomOriginRevision;
#endif
            bAvailable.Store(false);
            if (LayerHTC.passthrough) DestroyHTC(LayerHTC.passthrough);
            LayerHTC.passthrough = XR_NULL_HANDLE;
#if PLATFORM_ANDROID
            bCorrectWaveAlpha.Store(false);
            JXFocus3Alpha::SetCameraRequest(false, {});
            JXFocus3Alpha::SetEnabled(false);
            if (LayerFB.layerHandle) DestroyLayer(LayerFB.layerHandle);
            if (Passthrough) DestroyFB(Passthrough);
            LayerFB.layerHandle = XR_NULL_HANDLE;
            Passthrough = XR_NULL_HANDLE;
#endif
        }

    private:
        XrInstance Instance = XR_NULL_HANDLE;
        bool bSubmitUnderlayForFrame = false;
        PFN_xrDestroyPassthroughHTC DestroyHTC = nullptr;
        XrCompositionLayerPassthroughHTC LayerHTC{XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_HTC, nullptr,
            XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT, XR_NULL_HANDLE,
            XR_NULL_HANDLE, {XR_TYPE_PASSTHROUGH_COLOR_HTC, nullptr, 1.f}};
#if PLATFORM_ANDROID
        bool bIsWaveRuntime = false;
        XrTime CameraDisplayTime = 0;
        PFN_xrDestroyPassthroughFB DestroyFB = nullptr;
        PFN_xrDestroyPassthroughLayerFB DestroyLayer = nullptr;
        XrPassthroughFB Passthrough = XR_NULL_HANDLE;
        XrCompositionLayerPassthroughFB LayerFB{XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB, nullptr, 0, XR_NULL_HANDLE, XR_NULL_HANDLE};
#endif
    };

    FJXOpenXRExtension JXExtension;
}
#endif

bool JXOpenXR::IsHeadsetAvailable()
{
    if (FParse::Param(FCommandLine::Get(), TEXT("nohmd")) || !GEngine || !GEngine->XRSystem.IsValid()) return false;
    IHeadMountedDisplay* HMD = GEngine->XRSystem->GetHMDDevice();
    return HMD && HMD->IsHMDEnabled() && HMD->IsHMDConnected();
}

void JXOpenXR::Register()
{
#if PLATFORM_WINDOWS || PLATFORM_ANDROID
    for (const FName& Key : FocusKeys)
        EKeys::AddKey(FKeyDetails(FKey(Key), FText::FromName(Key), FKeyDetails::GamepadKey));
    JXExtension.RegisterOpenXRExtensionModularFeature();
#endif
#if PLATFORM_ANDROID
    JXFocus3Alpha::Register();
#endif
}

void JXOpenXR::Unregister()
{
#if PLATFORM_ANDROID
    JXFocus3Alpha::Unregister();
#endif
#if PLATFORM_WINDOWS || PLATFORM_ANDROID
    JXExtension.UnregisterOpenXRExtensionModularFeature();
#endif
}

bool JXOpenXR::HasPassthrough()
{
#if PLATFORM_WINDOWS || PLATFORM_ANDROID
    return JXExtension.bAvailable.Load();
#else
    return false;
#endif
}

void JXOpenXR::ShowPassthrough(bool bShowHub, const AJXPortal* ReturnPortal)
{
#if PLATFORM_ANDROID
    const bool bUseWaveMask = JXExtension.bCorrectWaveAlpha.Load();
    JXFocus3Alpha::SetEnabled(bUseWaveMask);
    JXFocus3Alpha::SetCameraRequest(bUseWaveMask && bShowHub,
        bUseWaveMask && !bShowHub ? GetReturnPortalAperture(ReturnPortal) : TOptional<FJXReturnPortalAperture>{});
#endif
#if PLATFORM_WINDOWS || PLATFORM_ANDROID
    JXExtension.bHubRequested.Store(bShowHub);
#endif
}

uint32 JXOpenXR::GetRoomOriginRevision()
{
#if PLATFORM_WINDOWS || PLATFORM_ANDROID
    return JXExtension.RoomOriginRevision.Load();
#else
    return 0;
#endif
}

#if WITH_JX_PICO_ROOM_SCENE
void JXOpenXR::BeginWorldLock()
{
    auto* XR = GEngine ? GEngine->XRSystem.Get() : nullptr;
    if (!XR || !XR->GetIOpenXRHMD()) return;
    // Stage is floor-level and room-relative. Do not switch to a heading
    // defined by the headset at the instant a player looks around.
    XR->SetTrackingOrigin(EHMDTrackingOrigin::Stage);
    if (XR->GetTrackingOrigin()!=EHMDTrackingOrigin::Stage)
        XR->SetTrackingOrigin(EHMDTrackingOrigin::LocalFloor);
    JXExtension.bWorldLock=true;
    UE_LOG(LogTemp,Display,TEXT("JX_XR_ORIGIN selected=%d stage=%d"),
        int32(JXExtension.ActiveSpace()),int32(XR->GetTrackingOrigin()==EHMDTrackingOrigin::Stage));
}

void JXOpenXR::UpdateWorldLock()
{
    if (!JXExtension.bWorldLock)
    {
        BeginWorldLock();
        return;
    }
    auto& Changes = JXExtension.PendingOrigins;
    if (Changes.IsEmpty()) return;
    auto* XR = GEngine ? GEngine->XRSystem.Get() : nullptr;
    const auto* HMD = XR ? XR->GetIOpenXRHMD() : nullptr;
    if (!HMD) return;
    const XrTime Display = HMD->GetDisplayTime();
    if (Display<=0) return;
    while (!Changes.IsEmpty() && Changes[0].changeTime<=Display)
    {
        const auto Change=Changes[0];
        Changes.RemoveAt(0,1,EAllowShrinking::No);
        if (Change.referenceSpaceType!=JXExtension.ActiveSpace() ||
            (Change.changeTime>0 && Change.changeTime<=JXExtension.LastRebase)) continue;
        const auto Scale=XR->GetWorldToMetersScale();
        if (Change.poseValid && Scale>0.f && FMath::IsFinite(Scale))
        {
            const auto NewInOld=ToFTransform(Change.poseInPreviousSpace,float(Scale));
            if (NewInOld.IsValid())
            {
                const FTransform Base(XR->GetBaseOrientation(),XR->GetBasePosition());
                const auto Next=RebaseRoom(Base,NewInOld);
                if (Next.IsValid())
                {
                    JXExtension.LastRebase=Change.changeTime;
                    if (!Base.Equals(Next,.00001))
                    {
                        XR->SetBaseOrientation(Next.GetRotation());
                        XR->SetBasePosition(Next.GetLocation());
                    }
                    UE_LOG(LogTemp,Display,TEXT("JX_XR_ORIGIN preserved type=%d yaw=%.3f offset=%s baseYaw=%.3f revision=%u"),
                        int32(Change.referenceSpaceType),NewInOld.Rotator().Yaw,*NewInOld.GetLocation().ToString(),
                        Next.Rotator().Yaw,GetRoomOriginRevision());
                    continue;
                }
            }
        }
        // No transform means the previous spatial measurements are unsafe.
        // Invalidate the measurements. Never derive a rotation from a head turn.
        ++JXExtension.RoomOriginRevision;
        UE_LOG(LogTemp,Warning,TEXT("JX_XR_ORIGIN unknown type=%d revision=%u"),int32(Change.referenceSpaceType),GetRoomOriginRevision());
    }
}
#endif
