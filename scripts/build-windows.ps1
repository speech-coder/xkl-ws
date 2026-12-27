# Builds xkl-ws on Windows (x64) and checks that it runs: it starts the service on 127.0.0.1:3911
# and asks it for /health and for one spectral slice of a tone, from a file with an accented name.
#
# Needs Visual Studio 2022 or later with the C++ tools, CMake, and a vcpkg checkout: set
# XKL_VCPKG_ROOT to its folder. The libraries of vcpkg.json are linked into xkl-ws.exe.
#
#     $env:XKL_VCPKG_ROOT = 'C:\vcpkg'
#     .\scripts\build-windows.ps1
#
# Keep this file ASCII: Windows PowerShell 5 reads anything else wrongly without a byte order mark.
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
Set-Location $repo
if (-not $env:XKL_VCPKG_ROOT) { throw 'set XKL_VCPKG_ROOT to a vcpkg checkout' }
$triplet = 'x64-windows-static-release'
$build = Join-Path $repo 'build-windows'
$port = 3911

cmake -S . -B $build -A x64 `
    "-DCMAKE_TOOLCHAIN_FILE=$env:XKL_VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
    "-DVCPKG_TARGET_TRIPLET=$triplet" "-DVCPKG_HOST_TRIPLET=$triplet" `
    "-DVCPKG_INSTALLED_DIR=$build/vcpkg_installed" `
    '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded'
if ($LASTEXITCODE) { throw 'configure failed' }
cmake --build $build --config Release --target xkl-ws --parallel
if ($LASTEXITCODE) { throw 'build failed' }
$exe = Join-Path $build 'Release\xkl-ws.exe'

$work = Join-Path ([IO.Path]::GetTempPath()) ('xklws-' + [IO.Path]::GetRandomFileName())
New-Item -ItemType Directory $work | Out-Null
$tone = Join-Path $work ('tone-' + [char]0xE0 + [char]0xE8 + '.wav')

# One second of a 120 Hz tone with harmonics: 16 kHz, mono, 16 bit.
$rate = 16000
$writer = New-Object IO.BinaryWriter([IO.File]::Create($tone))
$ascii = [Text.Encoding]::ASCII
$writer.Write($ascii.GetBytes('RIFF')); $writer.Write([int](36 + 2 * $rate))
$writer.Write($ascii.GetBytes('WAVEfmt ')); $writer.Write([int]16)
$writer.Write([int16]1); $writer.Write([int16]1); $writer.Write([int]$rate)
$writer.Write([int](2 * $rate)); $writer.Write([int16]2); $writer.Write([int16]16)
$writer.Write($ascii.GetBytes('data')); $writer.Write([int](2 * $rate))
for ($i = 0; $i -lt $rate; $i++) {
    $sum = 0.0
    for ($k = 1; $k -le 8; $k++) { $sum += [Math]::Sin(2 * [Math]::PI * 120 * $k * $i / $rate) / $k }
    $writer.Write([int16][Math]::Truncate(8000 * $sum))
}
$writer.Close()

if (Get-NetTCPConnection -State Listen -LocalPort $port -ErrorAction SilentlyContinue) {
    Remove-Item -Recurse -Force $work
    throw "port $port is taken (an earlier xkl-ws?): the check would ask that program instead"
}
$server = Start-Process $exe -ArgumentList '--config', 'config/config.yaml', '--listen', "127.0.0.1:$port" `
    -PassThru -NoNewWindow -RedirectStandardOutput "$work\out.log" -RedirectStandardError "$work\err.log"
try {
    $health = $null
    $deadline = (Get-Date).AddSeconds(30)
    while (-not $health -and (Get-Date) -lt $deadline -and -not $server.HasExited) {
        try { $health = Invoke-RestMethod "http://127.0.0.1:$port/health" -TimeoutSec 5 }
        catch { Start-Sleep 1 }
    }
    if (-not $health -or $server.HasExited) { throw 'xkl-ws did not start' }
    if ($health.status -ne 'ok') { throw "GET /health answered status $($health.status)" }
    'ok  GET /health'

    $body = @{ source = @{ uri = 'file://' + $tone.Replace('\', '/') }
               t0_ms = 400; window_ms = 25.6; representation = 'smoothed' } | ConvertTo-Json
    $slice = (Invoke-WebRequest "http://127.0.0.1:$port/spectral-slice" -Method Post -UseBasicParsing `
        -ContentType 'application/json' -Body ([Text.Encoding]::UTF8.GetBytes($body)) -TimeoutSec 30).Content
    if ($slice -notmatch '"f0_hz":([0-9.]+)') { throw 'the spectral slice has no f0_hz' }
    "ok  POST /spectral-slice, f0_hz $($Matches[1]) (the tone is 120 Hz)"
}
finally {
    if (-not $server.HasExited) { Stop-Process -Id $server.Id -Force; $server.WaitForExit() }
    Get-Content "$work\out.log", "$work\err.log" -ErrorAction SilentlyContinue | Select-Object -Last 30
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}
