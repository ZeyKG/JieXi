# Dot-source this file to configure the current PowerShell session.
$picoProjectRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..')).Path
$picoToolRoot = Join-Path $picoProjectRoot '.pico-tools'
$env:JAVA_HOME = Join-Path $picoToolRoot 'jdk'
$env:ANDROID_HOME = Join-Path $picoToolRoot 'android-sdk'
$env:ANDROID_SDK_ROOT = $env:ANDROID_HOME
$env:NDKROOT = Join-Path $env:ANDROID_HOME 'ndk\27.2.12479018'
$env:NDK_ROOT = $env:NDKROOT
$env:ANDROID_NDK_ROOT = $env:NDKROOT
$env:ANDROID_USER_HOME = Join-Path $picoToolRoot 'android-user'
$env:GRADLE_USER_HOME = Join-Path $picoToolRoot 'gradle-cache'
$env:DOTNET_CLI_HOME = Join-Path $picoToolRoot 'dotnet-home'
$env:DOTNET_SKIP_FIRST_TIME_EXPERIENCE = '1'
$env:DOTNET_CLI_TELEMETRY_OPTOUT = '1'
$picoPathEntries = @(
    (Join-Path $env:JAVA_HOME 'bin'),
    (Join-Path $env:ANDROID_HOME 'platform-tools'),
    (Join-Path $env:ANDROID_HOME 'cmdline-tools\19.0\bin')
)
$env:Path = (($picoPathEntries + ($env:Path -split ';')) | Select-Object -Unique) -join ';'
