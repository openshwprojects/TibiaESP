param(
    [string]$Archive = "W:\Tibia\tibia-game.tarball.tar.gz",
    [string]$Destination = (Join-Path $PSScriptRoot "..\data\realots-map"),
    [switch]$RookgaardOnly
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path -LiteralPath $Archive -PathType Leaf)) {
    throw "Map archive not found: $Archive"
}

New-Item -ItemType Directory -Force -Path $Destination | Out-Null

$archiveMembers = @(
    './origmap',
    './map',
    './mon',
    './dat/map.dat',
    './dat/monster.db',
    './dat/objects.srv',
    './dat/moveuse.dat',
    './dat/houses.dat',
    './dat/houseareas.dat',
    './dat/owners.dat',
    './dat/circles.dat'
)

if ($RookgaardOnly) {
    $rookgaardNpcs = @(
        'aldee.npc', 'amber.npc', 'billy.npc', 'blindorc.npc',
        'cipfried.npc', 'dallheim.npc', 'dixi.npc', 'gatekeeper.npc',
        'hyacinth.npc', 'leedelle.npc', 'lily.npc', 'loui.npc',
        'norma.npc', 'obi.npc', 'oracle.npc', 'seymour.npc',
        'tom.npc', 'willie.npc', 'zerbrus.npc'
    )
    $archiveMembers += $rookgaardNpcs | ForEach-Object { "./npc/$_" }
} else {
    $archiveMembers += './npc'
}

& tar -xzf $Archive -C $Destination @archiveMembers

if ($LASTEXITCODE -ne 0) {
    throw "tar failed with exit code $LASTEXITCODE"
}

$sectorCount = (Get-ChildItem -LiteralPath (Join-Path $Destination 'origmap') `
    -Filter '*.sec' -File).Count
$npcCount = (Get-ChildItem -LiteralPath (Join-Path $Destination 'npc') `
    -Filter '*.npc' -File).Count
Write-Host "Extracted $sectorCount original map sectors and $npcCount NPC scripts into $Destination"
