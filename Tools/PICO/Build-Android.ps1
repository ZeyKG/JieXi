param(
    [Parameter(Mandatory)][string]$EngineRoot,
    [string]$OutputDirectory,
    [switch]$ViveFocus3,
    [switch]$LocalTrial,
    [switch]$Distribution,
    [switch]$SkipEditorBuild,
    [switch]$CookWithDebugGameEditor,
    [int]$MaxParallelActions = 0
)
$ErrorActionPreference = 'Stop'
if ($LocalTrial -and ($Distribution -or $ViveFocus3)) { throw 'LocalTrial is a separate PICO development build.' }
. (Join-Path $PSScriptRoot 'Use-AndroidToolchain.ps1')
if (-not $OutputDirectory) {
    $subdir = if ($ViveFocus3) { 'JieXi_Focus3_Standalone' } else { 'JieXi_PICO_MusicMR' }
    if ($LocalTrial) { $subdir = 'JieXi_PICO_Trial' }
    $OutputDirectory = Join-Path $picoProjectRoot "Builds\$subdir"
}
if (-not (Test-Path -LiteralPath (Join-Path $EngineRoot 'Engine\Binaries\Android\UnrealGame.target'))) {
    throw 'UE Android platform files are missing. In Epic Games Launcher, open UE 5.8 > Options, enable Android, and Apply. Then rerun this script.'
}
foreach ($picoRequiredFile in @(
    (Join-Path $env:JAVA_HOME 'bin\javac.exe'),
    (Join-Path $env:ANDROID_HOME 'platforms\android-36\android.jar'),
    (Join-Path $env:ANDROID_HOME 'build-tools\36.0.0\aapt2.exe'),
    (Join-Path $env:NDKROOT 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'),
    (Join-Path $env:ANDROID_HOME 'licenses\android-sdk-license')
)) {
    if (-not (Test-Path -LiteralPath $picoRequiredFile)) { throw "Toolchain file missing: $picoRequiredFile" }
}
$logs = Join-Path $OutputDirectory 'Logs'
$env:uebp_LogFolder = Join-Path $logs 'UAT'
$env:uebp_FinalLogFolder = $env:uebp_LogFolder
New-Item -ItemType Directory -Force -Path $env:uebp_LogFolder | Out-Null
$picoUat = Join-Path $EngineRoot 'Engine\Build\BatchFiles\RunUAT.bat'
$picoProjectFile = Join-Path $picoProjectRoot 'VR.uproject'
& (Join-Path $PSScriptRoot 'Stage-Music.ps1') -Root $picoProjectRoot
$mapNames = @('WallRoom', 'OutdoorCity', 'OutdoorGrove', 'OutdoorAstral')
$maps = $mapNames |
    ForEach-Object { "/Game/BetweenWorlds/Maps/L_JX_$_" }
$maps += '/Game/BetweenWorlds/Maps/wyr'
$maps += '/Game/BetweenWorlds/MobileGeometry/Arena/L_JX_CityMobile'
$ddcDirectory = Join-Path $picoProjectRoot 'DerivedDataCache'
$shaderDirectory = Join-Path $picoProjectRoot 'Intermediate\Shaders\AndroidPackage'
$ubaDirectory = Join-Path $picoProjectRoot 'Saved\AndroidBuildCache'
$cookerOptions = @("-LocalDataCachePath=$ddcDirectory", "-ShaderWorkingDir=$shaderDirectory", '-SkipZenStore', '-JXMobileCook', '-nohmd')
# Loaded by name at run time. The desktop cooker reads the host packaging
# defaults, so pass the mobile-only directories directly to the cook commandlet.
foreach ($extra in 'BetweenWorlds/MobileGeometry','HissOpticalFlow/Mesh','BOSS/B1/DualGun/Character/Performance') {
    $folder = Join-Path $picoProjectRoot "Content/$extra"
    if (!(Test-Path -LiteralPath $folder -PathType Container)) { throw "Missing XR assets $folder" }
    $cookerOptions += "-CookDir=$folder"
}
$ubtOptions = @('-NoUBTMakefiles', '-NoUBA', "-UBARootDir=$ubaDirectory")
if ($MaxParallelActions -gt 0) { $ubtOptions += "-MaxParallelActions=$MaxParallelActions" }
$deviceArgs = @()
$gameTarget = 'VR'
if (-not $ViveFocus3) {
    $gameTarget = 'VRPico'
    $picoProjectFile = Join-Path $picoProjectRoot 'VRPico.uproject'
    $picoDescriptor = Get-Content -LiteralPath $picoProjectFile -Raw | ConvertFrom-Json -AsHashtable
    foreach ($pluginName in @('PICOOpenXR', 'PICOController')) {
        if (-not ($picoDescriptor.Plugins | Where-Object {
            $_.Name -eq $pluginName -and $_.Enabled -and 'Android' -in $_.PlatformAllowList -and 'Win64' -in $_.PlatformAllowList
        })) { throw "$pluginName must be enabled for Android and the Win64 shader cooker in $picoProjectFile" }
    }
    if (-not ($picoDescriptor.Modules | Where-Object {
        $_.Name -eq 'JXPicoScene' -and 'Android' -in $_.PlatformAllowList
    })) { throw "JXPicoScene is not declared for Android in $picoProjectFile" }
    # The cook and the installed game each load the platform-specific PICO config.
    $profile = if ($LocalTrial) { 'PicoTrial' } else { 'PicoRoom' }
    $cookerOptions += "-CustomConfig=$profile"
    $deviceArgs += "-CustomConfig=$profile", "-cmdline=-CustomConfig=$profile"
}
if ($CookWithDebugGameEditor) {
    $editorExe = Join-Path $EngineRoot 'Engine\Binaries\Win64\UnrealEditor-Win64-DebugGame-Cmd.exe'
    $editorManifest = Join-Path $picoProjectRoot 'Binaries\Win64\UnrealEditor-Win64-DebugGame.modules'
    foreach ($requiredCookFile in @($editorExe, $editorManifest)) {
        if (-not (Test-Path -LiteralPath $requiredCookFile -PathType Leaf)) {
            throw "DebugGame Editor cook requires a built VREditor DebugGame target: $requiredCookFile"
        }
    }
    $deviceArgs += "-unrealexe=$editorExe"
}
if ($SkipEditorBuild -or $CookWithDebugGameEditor) { $deviceArgs += '-nocompileeditor' }
$configuration = 'Development'
$suffix = ''
if ($Distribution) {
    $configuration = 'Shipping'
    $suffix = '-Android-Shipping'
    $deviceArgs += '-distribution'
}
& $picoUat "-ScriptsForProject=$picoProjectFile" BuildCookRun "-project=$picoProjectFile" `
    -nop4 -unattended -utf8output -nocompileuat -WaitForUATMutex -platform=Android -cookflavor=ASTC "-clientconfig=$configuration" `
    -build -cook "-map=$($maps -join '+')" -stage -pak -skipiostore -package -archive `
    "-AdditionalCookerOptions=$($cookerOptions -join ' ')" "-UbtArgs=$($ubtOptions -join ' ')" `
    "-target=$gameTarget" "-archivedirectory=$OutputDirectory" @deviceArgs 2>&1 | Tee-Object -FilePath (Join-Path $logs 'Build-Android.log')
if ($LASTEXITCODE -ne 0) { throw "Android packaging failed (exit $LASTEXITCODE). See $env:uebp_LogFolder" }
$apk = Join-Path $OutputDirectory "Android_ASTC\$gameTarget$suffix-arm64.apk"
if (-not (Test-Path -LiteralPath $apk -PathType Leaf)) { throw "Android packaging did not archive the expected APK: $apk" }
Write-Output "Android APK: $apk"
