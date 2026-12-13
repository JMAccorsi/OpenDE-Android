param(
    [Parameter(Mandatory = $true)][string]$OutputDirectory,
    [ValidateSet('bsprangehint', 'canvasmultitex', 'lightscanprefetch', 'staticlightshader', 'litlightmapshader', 'indexallactors', 'bakedlightmapshader', 'streamrangehint', 'groupedlightupload', 'actormultitex')]
    [string[]]$Toggle = @('litlightmapshader'),
    [string]$Serial = 'd253a2f17256ab3',
    [ValidateRange(10, 120)][int]$Seconds = 30,
    [switch]$ReloadEachWindow,
    [switch]$WithActorIndex,
    [switch]$WithActorMultiTexture,
    [ValidateSet('streamrangehint', 'groupedlightupload')][string[]]$AlwaysOn = @(),
    [ValidateRange(1, 8)][int]$StartWindow = 1
)

# Run on the benchmark APK, with the game foreground, VSync on and resolution 640x480.
# Hold the dock camera fixed and measure presentation without CPU profiling.
$ErrorActionPreference = 'Stop'
foreach ($option in $AlwaysOn) {
    if ($Toggle -contains $option) { throw "Cannot both toggle and hold $option on" }
}
if ($StartWindow -gt 1 -and !$ReloadEachWindow) { throw 'Resuming requires -ReloadEachWindow to reproduce the camera setup' }
$options = 'bsprangehint', 'canvasmultitex', 'lightscanprefetch', 'staticlightshader', 'litlightmapshader'
if ($WithActorIndex -or $Toggle -contains 'indexallactors') { $options += 'indexallactors' }
if ($Toggle -contains 'bakedlightmapshader') { $options += 'bakedlightmapshader' }
$options += $AlwaysOn
if ($Toggle -contains 'streamrangehint') { $options += 'streamrangehint' }
if ($Toggle -contains 'groupedlightupload') { $options += 'groupedlightupload' }
if ($WithActorMultiTexture -or $Toggle -contains 'actormultitex') { $options += 'actormultitex' }
$statePath = '/sdcard/Android/data/com.opende.deusex/files/debug_state.json'
$measure = Join-Path $PSScriptRoot '..\..\scripts\measure-fps-10s.ps1'
$culture = [System.Globalization.CultureInfo]::CurrentCulture

function Device {
    & adb -s $Serial @args
    if ($LASTEXITCODE) { throw "ADB failed: $args" }
}

function Send-Commands([string[]]$Commands) {
    $payload = ($Commands | ForEach-Object { "echo '$_'" }) -join '; '
    Device shell "($payload) > /sdcard/OpenDE/fixed-bench.next && mv /sdcard/OpenDE/fixed-bench.next /sdcard/OpenDE/debug_cmd.txt"
    $until = (Get-Date).AddSeconds(20)
    do {
        Start-Sleep -Milliseconds 150
        $state = Device shell 'if test -f /sdcard/OpenDE/debug_cmd.txt; then echo pending; else echo consumed; fi'
        if ($state -eq 'consumed') { return }
    } while ((Get-Date) -lt $until)
    throw 'No response from the game debug bridge'
}

function Read-Camera {
    # The bridge unlinks the command file before writing the new state.
    $previous = Device shell cat $statePath | ConvertFrom-Json
    Send-Commands @('state')
    $until = (Get-Date).AddSeconds(4)
    do {
        Start-Sleep -Milliseconds 100
        $json = Device shell cat $statePath
        if ($json) {
            try { $state = $json | ConvertFrom-Json } catch { continue }
            if ($null -ne $state.frame -and $state.frame -ne $previous.frame) { break }
        }
    } while ((Get-Date) -lt $until)
    if ($null -eq $state.frame -or $state.frame -eq $previous.frame) { throw 'No fresh camera state' }
    if ($state.playerState -ne 'PlayerWalking' -or $state.res[0] -ne 640 -or $state.res[1] -ne 480 -or
        $state.yaw -ne 57332 -or $state.pitch -ne 853 -or [Math]::Abs($state.pos[0] + 4717.8) -gt 1 -or
        [Math]::Abs($state.pos[1] - 10461.1) -gt 1 -or [Math]::Abs($state.pos[2] + 256.2) -gt 1) {
        throw "Camera, resolution or player state differs from the island benchmark: $json"
    }
    return $state
}

$null = New-Item -ItemType Directory -Path $OutputDirectory -Force
$run = New-Item -ItemType Directory -Path (Join-Path $OutputDirectory ('fixed-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff')))
$Toggle -join ',' | Set-Content (Join-Path $run.FullName 'toggled.txt')
($options | Where-Object { $Toggle -notcontains $_ }) -join ',' | Set-Content (Join-Path $run.FullName 'fixed-options.txt')
$results = @()
$completed = $false
try {
    $order = 0,1,1,0,1,0,0,1
    for ($window = $StartWindow; $window -le $order.Count; $window++) {
        $mode = $order[$window - 1]
        $prefix = Join-Path $run.FullName ("{0}-{1}" -f $window, $mode)
        if ($ReloadEachWindow -or $results.Count -eq 0) {
            Send-Commands @('release W', 'exec open 01_NYC_UNATCOIsland')
            Start-Sleep -Seconds 12
            Send-Commands @('perfhud 0', 'opt movermirrorindex 1', 'opt bspvisibilitycache 1', 'opt skylightscan 1',
                'exec teleport -4717.8 10461.1 -256.2 57332', 'exec set DeusExPlayer ViewRotation (Pitch=853,Yaw=57332,Roll=0)')
        }
        $commands = foreach ($option in $options) {
            $value = if ($Toggle -contains $option) { $mode } else { 1 }
            "opt $option $value"
        }
        Send-Commands $commands
        Read-Camera | ConvertTo-Json | Set-Content "$prefix-camera.json"
        $output = & $measure -Serial $Serial -Seconds $Seconds -PresentTimesPath "$prefix-present-ns.txt"
        $output | Set-Content "$prefix-sf.txt"
        Read-Camera | ConvertTo-Json | Set-Content "$prefix-end-camera.json"
        $line = $output | Where-Object { $_ -like 'SF_10S:*' }
        if ($line -notmatch 'elapsed=([\d.,]+)s avg_fps=([\d.,]+) .* p95=([\d.,]+) ') {
            throw "Missing SurfaceFlinger summary in $prefix-sf.txt"
        }
        $elapsed = [double]::Parse($Matches[1], $culture)
        $fps = [double]::Parse($Matches[2], $culture)
        $p95 = [double]::Parse($Matches[3], $culture)
        if ($elapsed -lt $Seconds - 0.2) { throw "Incomplete SurfaceFlinger window: $elapsed s" }
        $results += [pscustomobject]@{ window = $window; mode = $mode; seconds = $elapsed; fps = $fps; p95_ms = $p95 }
        $results | Export-Csv -NoTypeInformation (Join-Path $run.FullName 'results.csv')
        Write-Output "$prefix $line"
    }
    $completed = $true
} finally {
    try {
        Send-Commands @($options | ForEach-Object { "opt $_ 0" })
    } catch {
        if ($completed) { throw }
        Write-Warning "Could not reset benchmark options after the interrupted window: $_"
    }
}
