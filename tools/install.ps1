# install.ps1 - flashes the Inverter Display firmware onto a display over USB.
# Run it from the release folder (next to the .bin files), or double-click install.bat.
# (Plain ASCII on purpose: Windows PowerShell 5.1 misreads other characters in a script.)
[CmdletBinding()]
param(
    [string]$Port = "",
    [int]$Baud = 460800,
    [switch]$EraseSettings,
    [switch]$Yes,
    [switch]$DryRun,
    [switch]$NoCheck,
    [string]$Esptool = "",
    [switch]$Help
)
$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path

if ($Help) {
    Write-Host @"
Flashes the Inverter Display firmware onto a display over USB. Run it from the release folder.

  install.bat                       choose the port from a list, then flash
  install.bat -Port COM9 -Yes       no questions (for several displays in a row)
  install.bat -EraseSettings        also wipe saved settings and WiFi (a fresh display)
  install.bat -DryRun               show what would run, change nothing

Other options: -Baud N (default 460800), -NoCheck (skip the start-up check), -Esptool <path>
"@
    exit 0
}

function Stop-Script($message, $code) {
    Write-Host ""
    Write-Host "ERROR: $message" -ForegroundColor Red
    exit $code
}

# ---- Files ---------------------------------------------------------------

$argsFile = Join-Path $here "flash_args.txt"
if (-not (Test-Path $argsFile)) { Stop-Script "flash_args.txt is missing. Run this from the release folder." 2 }
$flashLines = Get-Content $argsFile
foreach ($line in $flashLines) {
    if ($line -match '^(0x[0-9a-fA-F]+)\s+(\S+)$') {
        if (-not (Test-Path (Join-Path $here $Matches[2]))) { Stop-Script "$($Matches[2]) is missing from this folder." 2 }
    }
}
$versionFile = Join-Path $here "version.txt"
$version = if (Test-Path $versionFile) { (Get-Content $versionFile -TotalCount 1) } else { "unknown" }

# ---- esptool -------------------------------------------------------------

# Returns the command and any leading arguments, or $null
function Find-Esptool {
    $ErrorActionPreference = "Continue"        # a probe that prints to stderr must not stop the script
    if ($Esptool) {
        if (-not (Get-Command $Esptool -ErrorAction SilentlyContinue)) { Stop-Script "-Esptool $Esptool was not found." 3 }
        return ,@($Esptool)
    }
    foreach ($name in "esptool", "esptool.py") {
        $found = Get-Command $name -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($found) { return ,@($found.Source) }
    }
    foreach ($python in @(@("py", "-3"), @("python"), @("python3"))) {
        $found = Get-Command $python[0] -ErrorAction SilentlyContinue | Select-Object -First 1
        if (-not $found) { continue }
        $lead = @($python | Select-Object -Skip 1) + @("-m", "esptool")
        & $found.Source @lead version *> $null
        if ($LASTEXITCODE -eq 0) { return ,(@($found.Source) + $lead) }
    }
    $idf = Get-ChildItem (Join-Path $env:USERPROFILE ".espressif\python_env\*\Scripts\esptool.exe") -ErrorAction SilentlyContinue |
           Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if ($idf) { return ,@($idf.FullName) }
    return $null
}

$tool = Find-Esptool
if (-not $tool) {
    Stop-Script ("esptool was not found. Install Python, then run:  py -m pip install esptool`n" +
                 "       (or point to an existing copy with -Esptool <path>)") 3
}

# ---- Serial port ---------------------------------------------------------

function Get-SerialPorts {
    $descriptions = @{}
    try {
        Get-CimInstance Win32_PnPEntity -ErrorAction Stop | ForEach-Object {
            if ($_.Name -match '\((COM\d+)\)') { $descriptions[$Matches[1]] = $_.Name }
        }
    } catch { }
    $names = [System.IO.Ports.SerialPort]::GetPortNames() | Sort-Object { [int]($_ -replace '\D', '') }
    foreach ($name in $names) {
        $text = ""
        if ($descriptions.ContainsKey($name)) { $text = $descriptions[$name] }
        [pscustomobject]@{ Port = $name; Description = $text }
    }
}

function Select-Port {
    $ports = @(Get-SerialPorts)
    if ($ports.Count -eq 0) {
        Stop-Script ("No serial ports found. Connect the display's USB socket marked UART with a data cable " +
                     "(not a charge-only one).") 4
    }
    if ($ports.Count -eq 1) { return $ports[0].Port }
    if ([Console]::IsInputRedirected) { Stop-Script "Several serial ports found. Choose one with -Port COMx." 4 }
    Write-Host "Serial ports:"
    for ($i = 0; $i -lt $ports.Count; $i++) { Write-Host ("  {0}) {1}  {2}" -f ($i + 1), $ports[$i].Port, $ports[$i].Description) }
    $choice = Read-Host "Which one is the display (number)"
    $number = 0
    if (-not [int]::TryParse($choice, [ref]$number) -or $number -lt 1 -or $number -gt $ports.Count) {
        Stop-Script "Not a choice from the list." 4
    }
    return $ports[$number - 1].Port
}

if ($Port) {
    if ($Port -notmatch '^COM\d+$') { Stop-Script "-Port should look like COM9." 4 }
    $Port = $Port.ToUpper()
} elseif ($DryRun) {
    $Port = "COM?"
} else {
    $Port = Select-Port
}

# ---- Ask, then flash -----------------------------------------------------

Write-Host ""
Write-Host "Inverter Display firmware $version"
Write-Host "Port: $Port    Speed: $Baud"
if ($EraseSettings) { Write-Host "ERASE: the whole flash is wiped first, including saved settings and WiFi." -ForegroundColor Yellow }
else                { Write-Host "Saved settings and WiFi are kept." }

if (-not $Yes -and -not $DryRun) {
    if ([Console]::IsInputRedirected) { Stop-Script "Add -Yes to run without questions." 5 }
    $answer = Read-Host $(if ($EraseSettings) { "Type ERASE to wipe and flash" } else { "Press Enter to flash (or type n to stop)" })
    if ($EraseSettings -and $answer -cne "ERASE") { Write-Host "Stopped. Nothing was changed."; exit 1 }
    if (-not $EraseSettings -and $answer -match '^[nN]') { Write-Host "Stopped. Nothing was changed."; exit 1 }
}

$lead = @($tool | Select-Object -Skip 1)
$exe = $tool[0]
$common = @("--chip", "esp32s3", "--port", $Port, "--baud", "$Baud")

function Invoke-Esptool($label, [string[]]$steps) {
    $ErrorActionPreference = "Continue"        # esptool prints warnings to stderr; its exit code decides
    $line = ($exe + " " + (($lead + $common + $steps) -join " "))
    if ($DryRun) { Write-Host "[dry run] $label : $line"; return }
    Write-Host ""
    Write-Host "$label ..."
    & $exe @lead @common @steps
    if ($LASTEXITCODE -ne 0) {
        Stop-Script ("esptool failed (exit $LASTEXITCODE). Close any program using $Port (serial monitor, Arduino, another " +
                     "flasher), try another USB cable or port, and check it is the display's UART socket.") 6
    }
}

Push-Location $here
$started = Get-Date
try {
    if ($EraseSettings) { Invoke-Esptool "Erasing" @("erase_flash") }
    Invoke-Esptool "Flashing (checks the written data itself)" @("write_flash", "@flash_args.txt")
} finally {
    Pop-Location
}
if ($DryRun) { Write-Host "[dry run] nothing was changed."; exit 0 }
Write-Host ("Flashed in {0:N0} s." -f ((Get-Date) - $started).TotalSeconds) -ForegroundColor Green

# ---- Check that it starts ------------------------------------------------

# Restarts the display with the RTS line, as the flashing tool does, and reads what it prints
function Watch-Boot($portName) {
    $serial = New-Object System.IO.Ports.SerialPort $portName, 115200
    $serial.DtrEnable = $false
    $serial.RtsEnable = $false
    $serial.ReadTimeout = 300
    $found = @{}
    try {
        $serial.Open()
        Start-Sleep -Milliseconds 100
        $serial.RtsEnable = $true
        Start-Sleep -Milliseconds 200
        $serial.RtsEnable = $false
        $end = (Get-Date).AddSeconds(15)
        $text = ""
        while ((Get-Date) -lt $end -and -not ($found.ContainsKey("ip") -or $found.ContainsKey("crash"))) {
            try { $text += $serial.ReadExisting() } catch { }
            foreach ($line in ($text -split "`r?`n")) {
                if ($line -match 'ota: (Version .*)')         { $found["version"] = $Matches[1] }
                elseif ($line -match 'main: (Settings: .*)')   { $found["settings"] = $Matches[1] }
                elseif ($line -match 'net: (Connected, IP .*)') { $found["ip"] = $Matches[1] }
                elseif ($line -match 'Guru Meditation|abort\(\)|rst:0x[0-9a-f]+ \((TG|RTC_WDT|SW_CPU)') { $found["crash"] = $line.Trim() }
            }
            Start-Sleep -Milliseconds 200
        }
    } catch {
        $found["error"] = $_.Exception.Message
    } finally {
        if ($serial.IsOpen) { $serial.Close() }
    }
    return $found
}

if (-not $NoCheck) {
    Write-Host ""
    Write-Host "Checking that the display starts (up to 15 s) ..."
    $result = Watch-Boot $Port
    if ($result.ContainsKey("error"))    { Write-Host "Could not read the display: $($result['error'])" -ForegroundColor Yellow }
    if ($result.ContainsKey("version"))  { Write-Host "  $($result['version'])" }
    if ($result.ContainsKey("settings")) { Write-Host "  $($result['settings'])" }
    if ($result.ContainsKey("ip"))       { Write-Host "  $($result['ip'])" }
    elseif ($result.ContainsKey("version") -and -not $result.ContainsKey("crash")) {
        Write-Host ("  No WiFi connection within 15 s. A display with no saved network, or one that cannot join it, " +
                    "starts its own setup network, InverterDisplay-Setup.") -ForegroundColor Yellow
    }
    if ($result.ContainsKey("crash")) { Stop-Script "The display crashed on start: $($result['crash'])" 7 }
    if (-not $result.ContainsKey("version") -and -not $result.ContainsKey("error")) {
        Stop-Script "Nothing recognisable was printed. Check the display's screen." 7
    }
}
Write-Host ""
Write-Host "Done." -ForegroundColor Green
