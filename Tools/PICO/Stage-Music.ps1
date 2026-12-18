param([Parameter(Mandatory)][string]$Root)
$ErrorActionPreference='Stop'
$music=Join-Path $Root 'Saved/JXV7Music'
$destination=Join-Path $Root 'External/JXMobile'
$records=foreach ($song in 'City','Astral','Rapture','Siren','HARDMAXX') {
    $fixed=$song -in 'City','Astral'
    $normal=if ($fixed) {'ManualChart'} else {'Recommended'}
    foreach ($mode in $normal,'Hard') {
        $file="$song$mode.tsv"
        # Keep the full PC arrangements independent of the headset defaults.
        $source=Join-Path $PSScriptRoot "CompetitionCharts/$file"
        if (!(Test-Path -LiteralPath $source -PathType Leaf)) {throw "Missing published chart $file"}
        [pscustomobject]@{Input=$source;Output="Charts/$file"}
    }
}
$records+=@(
    [pscustomobject]@{Input="$music/Playback/ES_FAITHLESS - STRLGHT.wav";Output='Playback/City.wav'}
    [pscustomobject]@{Input="$music/Playback/ES_Chrome Dreams - Ben Elson.wav";Output='Playback/Astral.wav'}
)
foreach ($record in $records) {
    $target=Join-Path $destination $record.Output
    New-Item -Type Directory -Force -Path (Split-Path $target) | Out-Null
    $hash=(Get-FileHash -LiteralPath $record.Input).Hash
    if (!(Test-Path -LiteralPath $target) -or (Get-FileHash -LiteralPath $target).Hash -ne $hash) {
        Copy-Item -LiteralPath $record.Input -Destination $target -Force
    }
    if ((Get-FileHash -LiteralPath $target).Hash -ne $hash) {throw "Music copy mismatch $target"}
    Write-Output "$hash $($record.Input) -> $($record.Output)"
}
