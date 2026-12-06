# make_release.ps1 - packs a finished build into a folder that install.ps1 can flash from.
# Build first:  idf.py -B C:\Users\Fallen\idf-build\inverter build
#
#   .\tools\make_release.ps1            writes ..\release\InverterDisplay-<version>-<build id>\
#   .\tools\make_release.ps1 -Zip       also makes a .zip of it to hand to someone
# Plain ASCII on purpose: Windows PowerShell 5.1 misreads other characters in a script.
[CmdletBinding()]
param(
    [string]$BuildDir = "C:\Users\Fallen\idf-build\inverter",
    [string]$OutDir = "",
    [switch]$Zip,
    [switch]$Force
)
$ErrorActionPreference = "Stop"
$project = Split-Path -Parent $PSScriptRoot
if (-not $OutDir) { $OutDir = Join-Path (Split-Path -Parent $project) "release" }   # outside the project and its zips

function Stop-Script($message) {
    Write-Host "ERROR: $message" -ForegroundColor Red
    exit 1
}

# ---- Is the build current? -----------------------------------------------

$appFile = Join-Path $BuildDir "inverter_display.bin"
$flashArgs = Join-Path $BuildDir "flash_args"
$description = Join-Path $BuildDir "project_description.json"
foreach ($file in $appFile, $flashArgs, $description) {
    if (-not (Test-Path $file)) { Stop-Script "$file is missing. Build the project first." }
}
$built = (Get-Item $appFile).LastWriteTime
$sources = @(Get-ChildItem (Join-Path $project "main") -Include *.cpp, *.c, *.h, *.html -File -Recurse) +
           @(Get-Item (Join-Path $project "partitions.csv"), (Join-Path $project "sdkconfig.defaults"),
                      (Join-Path $project "CMakeLists.txt"))
$newest = $sources | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if ($newest.LastWriteTime -gt $built -and -not $Force) {
    Stop-Script ("$($newest.Name) was changed after the last build ($built). Build again, or use -Force " +
                 "to pack this build anyway.")
}

# ---- Version -------------------------------------------------------------

$json = Get-Content $description -Raw | ConvertFrom-Json
$number = $json.project_version
# The same build id the display shows: the first 4 bytes of the app's ELF checksum
$bytes = [IO.File]::ReadAllBytes($appFile)
$shaOffset = 24 + 8 + 144                      # image header + segment header + position inside the app description
$id = -join ($bytes[$shaOffset..($shaOffset + 3)] | ForEach-Object { $_.ToString("x2") })
$name = "InverterDisplay-$number-$id"
$target = Join-Path $OutDir $name
if (Test-Path $target) { Stop-Script "$target already exists. Nothing was overwritten." }

# ---- Copy ----------------------------------------------------------------

New-Item -ItemType Directory -Path $target | Out-Null
$lines = foreach ($line in Get-Content $flashArgs) {
    if ($line -match '^(0x[0-9a-fA-F]+)\s+(\S+)$') {
        $source = Join-Path $BuildDir $Matches[2]
        if (-not (Test-Path $source)) { Stop-Script "$source is listed in flash_args but missing." }
        $flat = Split-Path -Leaf $Matches[2]
        Copy-Item $source (Join-Path $target $flat)
        "$($Matches[1]) $flat"
    } else {
        $line
    }
}
Set-Content -Path (Join-Path $target "flash_args.txt") -Value $lines -Encoding ASCII
Set-Content -Path (Join-Path $target "version.txt") -Value "$number ($id)" -Encoding ASCII
Copy-Item (Join-Path $PSScriptRoot "install.ps1"), (Join-Path $PSScriptRoot "install.bat") $target

$readme = @"
Inverter Display firmware $number ($id)

To put this firmware on a display:
 1. Connect the display's USB socket marked UART to this PC with a data cable.
 2. Double-click install.bat (or run:  install.bat -Port COM9 -Yes ).
 3. Choose the display's port if asked, and press Enter.

It needs esptool. If it is missing the script says so; install it with:  py -m pip install esptool

Saved settings and WiFi are kept. For a display that should start fresh, run:
  install.bat -EraseSettings

This is for the first install or a repair over USB. A display that already has this firmware can
be updated from its web page (Firmware update), with no cable.
"@
Set-Content -Path (Join-Path $target "README.txt") -Value $readme -Encoding ASCII

Write-Host "Release written to $target"
Get-ChildItem $target | ForEach-Object { Write-Host ("  {0,-26} {1,9:N0} bytes" -f $_.Name, $_.Length) }
if ($Zip) {
    $zipFile = "$target.zip"
    if (Test-Path $zipFile) { Stop-Script "$zipFile already exists. Nothing was overwritten." }
    Compress-Archive -Path $target -DestinationPath $zipFile
    Write-Host "Zip: $zipFile"
}
