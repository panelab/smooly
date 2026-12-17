# Stage the Windows build: smooly.exe, the parts of Qt it loads, the C++ runtime and the
# cursor themes. Used by the CI and release workflows so both ship the same tree.
#
#   scripts\stage-windows.ps1 -Build build -Stage stage [-Smoke]
#
# -Smoke then starts the staged copy with nothing but Windows on PATH (the Qt install the
# runner put there must not stand in for a missing DLL or plugin) and has it open every
# page and save a screenshot. Any file left out that smooly needs fails the build here.
#
# Left out, because smooly never loads them:
#   vc_redist.x64.exe (26 MB)  windeployqt's copy of the VC++ installer, which nothing ran.
#                              The runtime DLLs themselves go next to smooly.exe instead
#                              (app-local deployment), so a PC without VC++ installed works.
#   dxcompiler / dxil (14 MB)  the Direct3D 12 shader compiler; Qt Quick draws with D3D 11.
#   qmltooling, tls, networkinformation, generic (TUIO touch), qjpeg, qgif
#                              QML debugging, Qt's TLS and network status (WinSparkle has its
#                              own HTTPS), TUIO touch, JPEG and GIF images.
#   cursors\*\svg              the vector masters the Linux app reads; Windows uses .cur / .ani.
param(
    [Parameter(Mandatory)] [string] $Build,
    [Parameter(Mandatory)] [string] $Stage,
    [switch] $Smoke
)
$ErrorActionPreference = 'Stop'

New-Item -ItemType Directory -Force $Stage | Out-Null
Copy-Item "$Build\src\app\smooly.exe" $Stage
# smooly.exe links WinSparkle (the updater) whenever the build has it: without the DLL next
# to it, Windows refuses to start it at all.
if (Test-Path "$Build\src\app\WinSparkle.dll") { Copy-Item "$Build\src\app\WinSparkle.dll" $Stage }

windeployqt --release --qmldir src\app\qml --no-translations `
    --no-system-d3d-compiler --no-system-dxc-compiler --no-opengl-sw --no-compiler-runtime `
    --skip-plugin-types qmltooling,tls,networkinformation,generic `
    --exclude-plugins qjpeg,qgif `
    "$Stage\smooly.exe"
if ($LASTEXITCODE -ne 0) { throw "windeployqt failed ($LASTEXITCODE)" }

# The C++ runtime, app-local (the developer prompt sets VCToolsRedistDir).
$crt = Get-ChildItem -Directory (Join-Path $env:VCToolsRedistDir 'x64') -Filter 'Microsoft.VC*.CRT' | Select-Object -First 1
if (-not $crt) { throw "no VC++ runtime under $env:VCToolsRedistDir" }
Copy-Item "$($crt.FullName)\*.dll" $Stage

# Nothing windeployqt was asked to leave out may sneak back in.
foreach ($f in 'vc_redist.x64.exe', 'dxcompiler.dll', 'dxil.dll', 'd3dcompiler_47.dll', 'opengl32sw.dll') {
    if (Test-Path "$Stage\$f") { throw "$f was staged" }
}
foreach ($d in 'qmltooling', 'tls', 'networkinformation', 'generic') {
    if (Test-Path "$Stage\$d") { throw "$d\ was staged" }
}

# Cursor themes: the Windows files only.
Copy-Item cursors $Stage -Recurse
Get-ChildItem -Directory -Recurse "$Stage\cursors" -Filter svg | Remove-Item -Recurse -Force
Copy-Item README.md, LICENSE $Stage

$mb = (Get-ChildItem -Recurse -File $Stage | Measure-Object Length -Sum).Sum / 1MB
"staged {0:N1} MB in {1}" -f $mb, $Stage

if ($Smoke) {
    $shots = Join-Path ([IO.Path]::GetTempPath()) "smooly-smoke-shots"
    $home_ = Join-Path ([IO.Path]::GetTempPath()) "smooly-smoke-home"
    Remove-Item -Recurse -Force $shots, $home_ -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force $shots, $home_ | Out-Null
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = (Resolve-Path "$Stage\smooly.exe").Path
    $psi.UseShellExecute = $false
    $psi.Environment['PATH'] = "$env:SystemRoot\System32;$env:SystemRoot"
    foreach ($k in 'QT_PLUGIN_PATH', 'QML2_IMPORT_PATH', 'QML_IMPORT_PATH', 'QT_QPA_PLATFORM_PLUGIN_PATH') { $psi.Environment.Remove($k) | Out-Null }
    $psi.Environment['SMOOLY_HOME'] = $home_
    $psi.Environment['SMOOLY_SHOT_DIR'] = $shots
    $p = [Diagnostics.Process]::Start($psi)
    if (-not $p.WaitForExit(120000)) { $p.Kill(); throw "the staged smooly.exe didn't finish its screenshots in 2 minutes" }
    if ($p.ExitCode -ne 0) { throw "the staged smooly.exe exited with $($p.ExitCode)" }
    $n = @(Get-ChildItem $shots -Filter *.png).Count
    if ($n -lt 6) { throw "the staged smooly.exe saved $n screenshots, expected every page" }
    "smoke: the staged copy opened every page ($n screenshots)"
}
