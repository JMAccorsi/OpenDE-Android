param(
    [string]$Serial = '192.168.1.2:5555',
    [int]$Seconds = 10
)

$ErrorActionPreference = 'Stop'

$layers = & adb -s $Serial shell dumpsys SurfaceFlinger --list 2>$null
if ($LASTEXITCODE -ne 0) { throw "ADB failed listing SurfaceFlinger layers on $Serial" }

$layer = ($layers | Where-Object { $_ -match 'OpenDE.*BLAST' } | Select-Object -First 1)
if (-not $layer) {
    $layer = ($layers | Where-Object { $_ -match 'opende\.deusex.*BLAST' } | Select-Object -First 1)
}
if (-not $layer) {
    throw "No active OpenDE SurfaceFlinger BLAST layer found on $Serial"
}
$layer = $layer.Trim()
Write-Output "Layer: $layer"
Write-Output "Measuring for $Seconds seconds..."

$tsSet = New-Object 'System.Collections.Generic.HashSet[int64]'
$sw = [System.Diagnostics.Stopwatch]::StartNew()
while ($sw.Elapsed.TotalSeconds -lt ($Seconds + 0.5)) {
    $raw = & adb -s $Serial shell "dumpsys SurfaceFlinger --latency '$layer'" 2>$null
    if ($LASTEXITCODE -eq 0 -and $raw) {
        foreach ($line in $raw) {
            $parts = $line.Trim() -split '\s+'
            if ($parts.Count -ge 2 -and $parts[1] -match '^\d+$') {
                $t = [int64]$parts[1]
                if ($t -gt 0 -and $t -lt 9223372036854775807) {
                    [void]$tsSet.Add($t)
                }
            }
        }
    }
    Start-Sleep -Milliseconds 1200
}

$allTs = @($tsSet | Sort-Object)
if ($allTs.Count -lt 2) {
    throw "Insufficient frames captured ($($allTs.Count))"
}

$tEnd = $allTs[-1]
$tStart = $tEnd - ([int64]$Seconds * 1000000000)
$winTs = @($allTs | Where-Object { $_ -ge $tStart -and $_ -le $tEnd })
if ($winTs.Count -lt 2) {
    $winTs = $allTs
}

$elapsedSec = ($winTs[-1] - $winTs[0]) / 1e9
$avgFps = ($winTs.Count - 1) / $elapsedSec

$dts = New-Object 'System.Collections.Generic.List[double]'
$perSec = @{}
for ($i = 1; $i -lt $winTs.Count; $i++) {
    $dtMs = ($winTs[$i] - $winTs[$i - 1]) / 1e6
    if ($dtMs -gt 0 -and $dtMs -lt 500) {
        $dts.Add($dtMs)
    }
    $secIdx = [int][math]::Floor(($winTs[$i] - $winTs[0]) / 1e9)
    if ($secIdx -lt 0) { $secIdx = 0 }
    if ($secIdx -ge $Seconds) { $secIdx = $Seconds - 1 }
    if (-not $perSec.ContainsKey($secIdx)) { $perSec[$secIdx] = 0 }
    $perSec[$secIdx]++
}

$sorted = @($dts | Sort-Object)
$meanMs = ($sorted | Measure-Object -Average).Average
$p50Ms = $sorted[[int][math]::Floor(0.50 * ($sorted.Count - 1))]
$p95Ms = $sorted[[int][math]::Floor(0.95 * ($sorted.Count - 1))]
$p99Ms = $sorted[[int][math]::Floor(0.99 * ($sorted.Count - 1))]

$worstCount = [math]::Max(1, [int][math]::Ceiling($sorted.Count * 0.01))
$worstSlice = $sorted[($sorted.Count - $worstCount)..($sorted.Count - 1)]
$worstMeanMs = ($worstSlice | Measure-Object -Average).Average
$onePercentLowFps = 1000.0 / $worstMeanMs

$secLine = (0..($Seconds - 1) | ForEach-Object { $c = if ($perSec.ContainsKey($_)) { $perSec[$_] } else { 0 }; "s$($_ + 1)=$c" }) -join ' '

Write-Output ("SF_10S: frames={0} elapsed={1:F2}s avg_fps={2:F2} 1pct_low_fps={3:F2} ft_ms[mean={4:F2} p50={5:F2} p95={6:F2} p99={7:F2}]" -f $winTs.Count, $elapsedSec, $avgFps, $onePercentLowFps, $meanMs, $p50Ms, $p95Ms, $p99Ms)
Write-Output ("SF_PER_SEC: {0}" -f $secLine)
Write-Output "--- OpenDE_Perf (last 4) ---"
& adb -s $Serial shell "logcat -d | grep OpenDE_Perf | tail -n 4"
