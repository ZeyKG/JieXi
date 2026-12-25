#pragma once
#include "CoreMinimal.h"

// UI Kit source names are used only by the editor import command. At runtime
// Slate uses cooked UE textures. No loose PNG or TTF files are loaded on PICO.
namespace JXVisual
{
enum class EArt : uint8
{
    Symbol, Core, Volt, Blaze, Tide, Astral, City, Grove,
    IconBack, IconForward, IconCheck, IconLock, IconPinch, IconImprint, IconHistory, IconHome,
    IconRedo, IconPause, IconPlay, IconExpand, IconWave, IconMinus, IconPlus, IconSpeaker,
    IconMuted, IconImport, IconDial, IconClock, IconSingle, IconDouble, IconGuard, IconLibrary, Count
};

struct FEntry
{
    const TCHAR* Name;
#if WITH_EDITOR
    const TCHAR* Source;
#endif
};
#if WITH_EDITOR
#define JX_UI_IMAGE(Name, File) { TEXT("T_BW_" #Name), TEXT(File) }
#else
#define JX_UI_IMAGE(Name, File) { TEXT("T_BW_" #Name) }
#endif
inline constexpr FEntry Images[] = {
    JX_UI_IMAGE(Symbol, "Assets/Brand/Logo_light@2x.png"),
    JX_UI_IMAGE(Core, "Assets/Optics/Core.png"),
    JX_UI_IMAGE(Volt, "Assets/Optics/Volt.png"),
    JX_UI_IMAGE(Blaze, "Assets/Optics/Blaze.png"),
    JX_UI_IMAGE(Tide, "Assets/Optics/Tide.png"),
    JX_UI_IMAGE(Astral, "Art/Corridor.png"),
    JX_UI_IMAGE(City, "Art/Skyline.png"),
    JX_UI_IMAGE(Grove, "Art/GroveSky.png"),
    JX_UI_IMAGE(IconBack, "Assets/Icons/back@2x.png"),
    JX_UI_IMAGE(IconForward, "Assets/Icons/forward@2x.png"),
    JX_UI_IMAGE(IconCheck, "Assets/Icons/check@2x.png"),
    JX_UI_IMAGE(IconLock, "Assets/Icons/lock@2x.png"),
    JX_UI_IMAGE(IconPinch, "Assets/Icons/pinch@2x.png"),
    JX_UI_IMAGE(IconImprint, "Assets/Icons/imprint@2x.png"),
    JX_UI_IMAGE(IconHistory, "Assets/Icons/history@2x.png"),
    JX_UI_IMAGE(IconHome, "Assets/Icons/home@2x.png"),
    JX_UI_IMAGE(IconRedo, "Assets/Icons/redo@2x.png"),
    JX_UI_IMAGE(IconPause, "Assets/Icons/pause@2x.png"),
    JX_UI_IMAGE(IconPlay, "Assets/Icons/play@2x.png"),
    JX_UI_IMAGE(IconExpand, "Assets/Icons/expand@2x.png"),
    JX_UI_IMAGE(IconWave, "Assets/Icons/wave@2x.png"),
    JX_UI_IMAGE(IconMinus, "Assets/Icons/minus@2x.png"),
    JX_UI_IMAGE(IconPlus, "Assets/Icons/plus@2x.png"),
    JX_UI_IMAGE(IconSpeaker, "Assets/Icons/speaker@2x.png"),
    JX_UI_IMAGE(IconMuted, "Assets/Icons/muted@2x.png"),
    JX_UI_IMAGE(IconImport, "Assets/Icons/import@2x.png"),
    JX_UI_IMAGE(IconDial, "Assets/Icons/dial@2x.png"),
    JX_UI_IMAGE(IconClock, "Assets/Icons/clock@2x.png"),
    JX_UI_IMAGE(IconSingle, "Assets/Icons/single@2x.png"),
    JX_UI_IMAGE(IconDouble, "Assets/Icons/double@2x.png"),
    JX_UI_IMAGE(IconGuard, "Assets/Icons/guard@2x.png"),
    JX_UI_IMAGE(IconLibrary, "Assets/Icons/library@2x.png"),
};
#undef JX_UI_IMAGE
static_assert(UE_ARRAY_COUNT(Images) == int32(EArt::Count));
inline constexpr TCHAR Directory[] = TEXT("/Game/BetweenWorlds/UI/BetweenWorlds/");
}
