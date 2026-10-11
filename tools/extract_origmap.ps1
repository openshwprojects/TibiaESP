param(
    [string]$Archive = "W:\Tibia\tibia-game.tarball.tar.gz",
    [string]$Destination = (Join-Path $PSScriptRoot "..\data\realots-map")
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path -LiteralPath $Archive -PathType Leaf)) {
    throw "Map archive not found: $Archive"
}

New-Item -ItemType Directory -Force -Path $Destination | Out-Null
& tar -xzf $Archive -C $Destination `
    './origmap' `
    './dat/map.dat' `
    './dat/objects.srv'

if ($LASTEXITCODE -ne 0) {
    throw "tar failed with exit code $LASTEXITCODE"
}

$sectorCount = (Get-ChildItem -LiteralPath (Join-Path $Destination 'origmap') `
    -Filter '*.sec' -File).Count
Write-Host "Extracted $sectorCount original map sectors into $Destination"
