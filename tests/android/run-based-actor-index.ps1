param(
    [Parameter(Mandatory = $true)][string]$Apk,
    [string]$Serial = 'd253a2f17256ab3',
    [string]$GameRoot = '/sdcard/OpenDE',
    [switch]$BuildOnly
)

$ErrorActionPreference = 'Stop'
if (-not $BuildOnly) {
    $state = & adb -s $Serial get-state
    if ($LASTEXITCODE -ne 0 -or $state -ne 'device') {
        throw "Android device $Serial is not online"
    }
}
$sourceRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$sdk = if ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
$ndkBin = Join-Path $sdk 'ndk\26.3.11579264\toolchains\llvm\prebuilt\windows-x86_64\bin'
$compiler = Join-Path $ndkBin 'aarch64-linux-android26-clang++.cmd'
$work = Join-Path $env:LOCALAPPDATA 'Temp\opencode\rk3566-based-actor-test'
$null = New-Item -Path $work -ItemType Directory -Force

# Link the probe to the exact engine and C++ runtime shipped in the benchmark APK.
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::OpenRead((Resolve-Path $Apk).Path)
try {
    foreach ($entry in $archive.Entries) {
        if ($entry.FullName.StartsWith('lib/arm64-v8a/') -and $entry.Name.EndsWith('.so')) {
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $work $entry.Name), $true)
        }
    }
} finally {
    $archive.Dispose()
}

$probe = Join-Path $work 'based_actor_index'
& $compiler -std=c++2b -O2 -Wall -Wextra -Werror "-I$sourceRoot\src" `
    (Join-Path $PSScriptRoot 'based_actor_index.cc') `
    (Join-Path $work 'libmain.so') (Join-Path $work 'libc++_shared.so') `
    "-Wl,-rpath-link,$work" '-Wl,--export-dynamic-symbol=SDL_GetAndroidExternalStoragePath' -o $probe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Write-Output "OK Android arm64 functional probe: $probe"
if ($BuildOnly) { exit 0 }

function Invoke-Adb {
    & adb -s $Serial @args
    if ($LASTEXITCODE -ne 0) { throw "ADB or test failed (exit $LASTEXITCODE): $args" }
}

$remote = Invoke-Adb shell 'mktemp -d /data/local/tmp/opende-based-actor.XXXXXX'
try {
    Invoke-Adb push $probe "$remote/"
    foreach ($library in Get-ChildItem $work -Filter '*.so') {
        Invoke-Adb push $library.FullName "$remote/"
    }
    Invoke-Adb shell "chmod 755 '$remote/based_actor_index'; cp '$GameRoot/System/Default.ini' '$remote/BasedActorTestSystem.ini'; cp '$GameRoot/System/DefUser.ini' '$remote/BasedActorTestUser.ini'"
    foreach ($mode in 0, 1, 2) {
        Invoke-Adb shell "cd '$remote' && LD_LIBRARY_PATH='$remote' ./based_actor_index '$GameRoot' '$remote' $mode"
    }
} finally {
    & adb -s $Serial shell "rm -f '$remote'/based_actor_index '$remote'/*.so '$remote'/BasedActorTestSystem.ini '$remote'/BasedActorTestUser.ini; rmdir '$remote'"
}
