param(
    [Parameter(Mandatory = $true)][string]$Apk,
    [string]$Serial = 'd253a2f17256ab3',
    [string]$GameRoot = '/sdcard/OpenDE',
    [ValidateSet('renderer', 'staticlightshader', 'litlightmapshader', 'bakedlightmapshader', 'streamrangehint', 'groupedlightupload', 'streamrangehint+groupedlightupload', 'actormultitex', 'streamrangehint+groupedlightupload+actormultitex', 'baked-over-range-grouped-actor', 'combined', 'all')][string]$Option = 'renderer'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$sdk = if ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
$compiler = Join-Path $sdk 'ndk\26.3.11579264\toolchains\llvm\prebuilt\windows-x86_64\bin\aarch64-linux-android26-clang++.cmd'
$work = Join-Path $env:LOCALAPPDATA ('Temp\opencode\scene-pixels-' + [guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory $work
function Invoke-Adb {
    & adb -s $Serial @args
    if ($LASTEXITCODE) { throw "ADB or scene comparison failed: $args" }
}

try {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $archive = [IO.Compression.ZipFile]::OpenRead((Resolve-Path $Apk).Path)
    try {
        foreach ($name in 'libmain.so', 'libc++_shared.so', 'libSDL3.so') {
            $entry = $archive.GetEntry("lib/arm64-v8a/$name")
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $work $name))
        }
    } finally {
        $archive.Dispose()
    }
    & $compiler -std=c++2b -O2 -Wall -Wextra -Werror "-I$root\src" "$PSScriptRoot\scene_pixels.cc" `
        "$work\libmain.so" "$work\libc++_shared.so" -lEGL -lGLESv3 "-Wl,-rpath-link,$work" `
        '-Wl,--export-dynamic-symbol=SDL_GetAndroidExternalStoragePath' -o "$work\scene_pixels"
    if ($LASTEXITCODE) { throw 'Scene probe build failed' }

    $remote = Invoke-Adb shell 'mktemp -d /data/local/tmp/opende-pixels.XXXXXX'
    try {
        Invoke-Adb push "$work\scene_pixels" "$work\libmain.so" "$work\libc++_shared.so" "$work\libSDL3.so" "$remote/"
        Invoke-Adb shell "cd '$remote' && chmod 755 scene_pixels && cp '$GameRoot/System/Default.ini' System.ini && cp '$GameRoot/System/DefUser.ini' User.ini"
        foreach ($scene in 'island', '00_Training', 'water', '00_Intro') {
            foreach ($mode in 'record', 'candidate', 'repeat') {
                Invoke-Adb shell "cd '$remote' && LD_LIBRARY_PATH=. ./scene_pixels '$GameRoot' '$remote' '$scene' '$mode' '$Option'"
            }
        }
    } finally {
        & adb -s $Serial shell "cd '$remote' && rm -f scene_pixels *.so *.rgba System.ini User.ini && rmdir '$remote'"
    }
} finally {
    Get-ChildItem $work -File | Remove-Item
    Remove-Item $work
}
