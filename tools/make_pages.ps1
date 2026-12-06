# make_pages.ps1 - puts the latest build where GitHub Pages can serve it to the displays.
# Build first:  idf.py -B C:\Users\Fallen\idf-build\inverter build
#
#   .\tools\make_pages.ps1       writes docs\firmware\manifest.json and the .bin, replacing older .bin files there
#
# It only changes files in docs\. Publishing is separate: commit and push docs\ to the repository, with
# GitHub Pages set to serve the main branch's /docs folder. A display's "Check for updates" reads
# https://<user>.github.io/<repository>/firmware/manifest.json (the address is a setting on the display).
# Plain ASCII on purpose: Windows PowerShell 5.1 misreads other characters in a script.
[CmdletBinding()]
param(
    [string]$BuildDir = "C:\Users\Fallen\idf-build\inverter",
    [switch]$Force
)
$ErrorActionPreference = "Stop"
$project = Split-Path -Parent $PSScriptRoot
$docs = Join-Path $project "docs"
$target = Join-Path $docs "firmware"

function Stop-Script($message) {
    Write-Host "ERROR: $message" -ForegroundColor Red
    exit 1
}

$appFile = Join-Path $BuildDir "inverter_display.bin"
$description = Join-Path $BuildDir "project_description.json"
foreach ($file in $appFile, $description) {
    if (-not (Test-Path $file)) { Stop-Script "$file is missing. Build the project first." }
}

# Is the build current?
$built = (Get-Item $appFile).LastWriteTime
$sources = @(Get-ChildItem (Join-Path $project "main") -Include *.cpp, *.c, *.h, *.html -File -Recurse) +
           @(Get-Item (Join-Path $project "partitions.csv"), (Join-Path $project "sdkconfig.defaults"),
                      (Join-Path $project "CMakeLists.txt"))
$newest = $sources | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if ($newest.LastWriteTime -gt $built -and -not $Force) {
    Stop-Script "$($newest.Name) was changed after the last build ($built). Build again, or use -Force."
}

# The same version and build id the display shows
$json = Get-Content $description -Raw | ConvertFrom-Json
$version = $json.project_version
$project_name = $json.project_name
$bytes = [IO.File]::ReadAllBytes($appFile)
$shaOffset = 24 + 8 + 144                       # image header + segment header + position inside the app description
$id = -join ($bytes[$shaOffset..($shaOffset + 3)] | ForEach-Object { $_.ToString("x2") })
$sha256 = (Get-FileHash $appFile -Algorithm SHA256).Hash.ToLower()
$fileName = "$project_name-$version-$id.bin"

New-Item -ItemType Directory -Force $target | Out-Null
$removed = @(Get-ChildItem $target -Filter *.bin -File | Where-Object { $_.Name -ne $fileName })
$removed | Remove-Item -Force -Confirm:$false
Copy-Item $appFile (Join-Path $target $fileName) -Force

$manifest = [ordered]@{
    project = $project_name
    version = $version
    build   = $id
    file    = $fileName
    size    = $bytes.Length
    sha256  = $sha256
}
# No byte order mark and a line feed ending: the display parses this text as it is
$manifestText = ($manifest | ConvertTo-Json) + "`n"
[IO.File]::WriteAllText((Join-Path $target "manifest.json"), $manifestText, (New-Object Text.UTF8Encoding($false)))

$page = @"
<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Inverter Display firmware</title>
<style>body{font:16px system-ui,sans-serif;background:#0a0e14;color:#ebf0f8;max-width:560px;margin:2em auto;padding:0 1em}a{color:#3cbeff}</style>
</head><body>
<h1>Inverter Display firmware</h1>
<p>Latest version: <b>$version</b> (build $id).</p>
<p>A display fetches <a href="firmware/manifest.json">firmware/manifest.json</a> when you tap
<i>Check for updates</i> on it or on its web page. The firmware file is
<a href="firmware/$fileName">$fileName</a>.</p>
</body></html>
"@
[IO.File]::WriteAllText((Join-Path $docs "index.html"), $page, (New-Object Text.UTF8Encoding($false)))
if (-not (Test-Path (Join-Path $docs ".nojekyll"))) { [IO.File]::WriteAllText((Join-Path $docs ".nojekyll"), "", (New-Object Text.UTF8Encoding($false))) }

Write-Host "Wrote $target"
Write-Host "  $fileName  ($($bytes.Length) bytes)"
Write-Host "  manifest.json  version $version, build $id"
foreach ($old in $removed) { Write-Host "  removed older $($old.Name)" }
Write-Host ""
Write-Host "Next: commit and push docs\ to the repository (GitHub Pages must serve the main branch's /docs folder)."
