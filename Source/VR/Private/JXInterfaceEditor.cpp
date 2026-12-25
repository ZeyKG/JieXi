#if WITH_EDITOR
#include "JXVisualAssets.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Font.h"
#include "Engine/FontFace.h"
#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "UObject/SavePackage.h"

// Import with -BetweenWorldsKit="<UI Kit root>" and jx.ImportBetweenWorldsUI.
// Only missing packages are authored. An existing hand-edited asset is never
// replaced by an editor startup or a regular game session.
namespace JXVisualImport
{
constexpr TCHAR TypeRoot[]=TEXT("/Game/BetweenWorlds/UI/Type/");
template<class T> T* Existing(const TCHAR* Folder,const TCHAR* Name)
{
    const FString Path=FString(Folder)+Name;
    return FPackageName::DoesPackageExist(Path)
        ? LoadObject<T>(nullptr,*(Path+TEXT(".")+Name)) : nullptr;
}

template<class T> T* Create(const TCHAR* Folder,const TCHAR* Name)
{
    const FString Path=FString(Folder)+Name;
    if(FPackageName::DoesPackageExist(Path))return nullptr;
    return NewObject<T>(CreatePackage(*Path),Name,RF_Public|RF_Standalone);
}

bool Save(UObject* Asset)
{
    UPackage* Package=Asset->GetOutermost();
    if (!FPackageName::DoesPackageExist(Package->GetName())) FAssetRegistryModule::AssetCreated(Asset);
    const FString File=FPackageName::LongPackageNameToFilename(Package->GetName(),
        FPackageName::GetAssetPackageExtension());
    FSavePackageArgs Args;
    Args.TopLevelFlags=RF_Public|RF_Standalone;
    const bool Ok=UPackage::SavePackage(Package,Asset,*File,Args);
    if(!Ok)UE_LOG(LogTemp,Error,TEXT("BW_UI could not save %s"),*File);
    return Ok;
}

UFontFace* ReadFace(const FString& Kit,const TCHAR* Name,const TCHAR* File)
{
    TArray<uint8> Bytes;
    const FString Path=Kit/TEXT("Fonts")/File;
    if(!FFileHelper::LoadFileToArray(Bytes,*Path)||Bytes.IsEmpty())return nullptr;
    auto* Face=Existing<UFontFace>(TypeRoot,Name);
    if(Face && Face->GetFontFaceData()->GetData()==Bytes &&
        Face->LoadingPolicy==EFontLoadingPolicy::Inline && Face->SourceFilename==File)
        return Face;
    if(!Face)Face=Create<UFontFace>(TypeRoot,Name);
    if(!Face)return nullptr;
    // The payload is self-contained. Bake folders are disposable and have
    // no meaning on another PC or the Android build machine.
    Face->FontFaceData=MakeShared<FFontFaceData,ESPMode::ThreadSafe>(MoveTemp(Bytes));
    Face->SourceFilename=File;
    Face->Hinting=EFontHinting::None;
    Face->LoadingPolicy=EFontLoadingPolicy::Inline;
    Face->CacheSubFaces();
    UE_LOG(LogTemp,Display,TEXT("BW_KIT %s %d bytes inline"),File,Face->GetFontFaceData()->GetData().Num());
    return Save(Face)?Face:nullptr;
}

// Full case-sensitive track credits from the kit are separate graphic layers.
// Every Chinese run, including Body and the fallback for live strings, uses Prism.
bool Typeface(const FString& Bake)
{
    auto* Linear=ReadFace(Bake,TEXT("FF_BWKit_Regular"),TEXT("BWPrism-Regular.ttf"));
    auto* Light=ReadFace(Bake,TEXT("FF_BWKit_Light"),TEXT("BWPrism-Light.ttf"));
    auto* Pulse=ReadFace(Bake,TEXT("FF_BW_Pulse"),TEXT("JXPulse-Regular.ttf"));
    auto* Credit=ReadFace(Bake,TEXT("FF_BWKit_Credit"),TEXT("BWCredit-Regular.otf"));
    if(!Linear || !Light || !Pulse || !Credit)return false;
    auto* Font=Existing<UFont>(TypeRoot,TEXT("F_BWKit"));
    if(!Font)Font=Create<UFont>(TypeRoot,TEXT("F_BWKit"));
    if(!Font)return false;
    Font->FontCacheType=EFontCacheType::Runtime;
    auto& Composite=Font->GetMutableInternalCompositeFont();
    Composite=FCompositeFont();
    auto Add=[](FTypeface& Face,const TCHAR* Style,UFontFace* Source)
    {
        Face.Fonts.Emplace_GetRef(FName(Style)).Font=FFontData(Source);
    };
    Add(Composite.DefaultTypeface,TEXT("Regular"),Linear);
    Add(Composite.DefaultTypeface,TEXT("Light"),Light);
    Add(Composite.DefaultTypeface,TEXT("Pulse"),Pulse);
    Add(Composite.DefaultTypeface,TEXT("Body"),Linear);
    // UI.js label() uses the geometric lettering for Han and the
    // mixed-case face only for the Latin portions of imported titles.
    Add(Composite.DefaultTypeface,TEXT("Credit"),Linear);
    FCompositeSubFont& Latin=Composite.SubTypefaces.AddDefaulted_GetRef();
    Latin.CharacterRanges.Add(FInt32Range(32,592));
    Latin.Typeface=Composite.DefaultTypeface;
    Latin.Typeface.Fonts.Last().Font=FFontData(Credit);
    Add(Composite.FallbackTypeface.Typeface,TEXT("Regular"),Linear);
    Add(Composite.FallbackTypeface.Typeface,TEXT("Light"),Light);
    Add(Composite.FallbackTypeface.Typeface,TEXT("Credit"),Linear);
    Composite.MakeDirty();
    return Save(Font);
}

// This explicit bake command only writes generated UI sheet packages. Neither
// runtime loads nor an ordinary editor startup modify source assets.
void BakeLayers()
{
    FString Bake;
    if(!FParse::Value(FCommandLine::Get(),TEXT("BWKitBake="),Bake)
        || !FPaths::DirectoryExists(Bake/TEXT("Fonts")))
    {
        UE_LOG(LogTemp,Error,TEXT("BW_KIT specify -BWKitBake=<build_kit_type and build_kit_slices output>"));
        return;
    }
    const bool bSheetsOnly=FParse::Param(FCommandLine::Get(),TEXT("BWKitSheetsOnly"));
    if(!bSheetsOnly&&!Typeface(Bake))
    {
        UE_LOG(LogTemp,Error,TEXT("BW_KIT font import failed"));
        return;
    }
    TArray<FString> Files;
    if(!FFileHelper::LoadFileToStringArray(Files,*(Bake/TEXT("Sheets.txt"))))
    {
        UE_LOG(LogTemp,Error,TEXT("BW_KIT missing sheet manifest"));
        return;
    }
    int32 Done=0;
    for(const FString& Leaf:Files)
    {
        if(Leaf.IsEmpty())continue;
        if(!Leaf.StartsWith(TEXT("T_BWKit_")) || Leaf.Contains(TEXT("/")) || Leaf.Contains(TEXT("\\")) || Leaf.Contains(TEXT(".")))
        {
            UE_LOG(LogTemp,Error,TEXT("BW_KIT invalid generated name %s"),*Leaf);
            return;
        }
        FImage Image;
        if(!FImageUtils::LoadImage(*(Bake/TEXT("Sheets")/(Leaf+TEXT(".png"))),Image)
            || Image.SizeX<1 || Image.SizeY<1 || Image.SizeX>4096 || Image.SizeY>4096)
        {
            UE_LOG(LogTemp,Error,TEXT("BW_KIT invalid layer sheet %s"),*Leaf);
            return;
        }
        Image.ChangeFormat(ERawImageFormat::BGRA8,EGammaSpace::sRGB);
        auto* Texture=Existing<UTexture2D>(JXVisual::Directory,*Leaf);
        if(!Texture)Texture=Create<UTexture2D>(JXVisual::Directory,*Leaf);
        if(!Texture){UE_LOG(LogTemp,Error,TEXT("BW_KIT create %s failed"),*Leaf);return;}
        Texture->PreEditChange(nullptr);
        Texture->Source.Init(Image);
        Texture->SRGB=true;
        Texture->CompressionSettings=TC_EditorIcon;
        Texture->LODGroup=TEXTUREGROUP_UI;
        Texture->MipGenSettings=TMGS_NoMipmaps;
        Texture->NeverStream=true;
        Texture->AddressX=TA_Clamp;
        Texture->AddressY=TA_Clamp;
        Texture->Filter=TF_Bilinear;
        Texture->PostEditChange();
        if(!Save(Texture))return;
        ++Done;
        UE_LOG(LogTemp,Display,TEXT("BW_KIT %s %dx%d"),*Leaf,Image.SizeX,Image.SizeY);
    }
    UE_LOG(LogTemp,Display,TEXT("BW_KIT built %s%d full resolution sheets"),bSheetsOnly?TEXT(""):TEXT("F_BWKit and "),Done);
}
static FAutoConsoleCommand BakeCommand(TEXT("jx.BakeKitLayers"),TEXT("Import generated Between Worlds UI sheets"),
    FConsoleCommandDelegate::CreateStatic(&BakeLayers));

bool Picture(const FString& Kit,const JXVisual::FEntry& Item)
{
    if(Existing<UTexture2D>(JXVisual::Directory,Item.Name))return true;
    FImage Image;
    if(!FImageUtils::LoadImage(*(Kit/Item.Source),Image))return false;
    // Single-use preview stills and glass symbols are sized for their actual
    // footprint on the board. Keep the source art unmodified in the kit.
    if(Image.SizeX>512)
    {
        FImage Small;
        const int32 Width=Image.SizeX>1024?768:384;
        Image.ResizeTo(Small,Width,Width*Image.SizeY/Image.SizeX,ERawImageFormat::BGRA8,EGammaSpace::sRGB);
        Image=MoveTemp(Small);
    }
    else Image.ChangeFormat(ERawImageFormat::BGRA8,EGammaSpace::sRGB);
    auto* Texture=Create<UTexture2D>(JXVisual::Directory,Item.Name);
    if(!Texture)return false;
    Texture->Source.Init(Image);
    Texture->SRGB=true;
    Texture->CompressionSettings=TC_EditorIcon;
    Texture->LODGroup=TEXTUREGROUP_UI;
    Texture->MipGenSettings=TMGS_NoMipmaps;
    Texture->NeverStream=true;
    Texture->AddressX=TA_Clamp;
    Texture->AddressY=TA_Clamp;
    Texture->PostEditChange();
    return Save(Texture);
}

void Import()
{
    FString Kit;
    if(!FParse::Value(FCommandLine::Get(),TEXT("BetweenWorldsKit="),Kit)
        || !FPaths::DirectoryExists(Kit/TEXT("Fonts")))
    {
        UE_LOG(LogTemp,Error,TEXT("BW_UI specify -BetweenWorldsKit=<kit directory>"));
        return;
    }
    const bool FontOK=Existing<UFont>(TypeRoot,TEXT("F_BWKit"))!=nullptr;
    int32 Done=0;
    for(const auto& Item:JXVisual::Images)
    {
        if(Picture(Kit,Item))++Done;
        else UE_LOG(LogTemp,Error,TEXT("BW_UI missing %s"),Item.Source);
    }
    if(!FontOK)UE_LOG(LogTemp,Error,TEXT("BW_UI typeface import failed"));
    UE_LOG(LogTemp,Display,TEXT("BW_UI import type=%d textures=%d/%d"),int(FontOK),Done,int32(UE_ARRAY_COUNT(JXVisual::Images)));
}
static FAutoConsoleCommand Build(TEXT("jx.ImportBetweenWorldsUI"),TEXT("Create missing UI kit assets"),
    FConsoleCommandDelegate::CreateStatic(&Import));
}
#endif
