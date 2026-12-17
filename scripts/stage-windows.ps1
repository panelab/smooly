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
#   qmltooling, networkinformation, generic (TUIO touch), qjpeg, qgif
#                              QML debugging, network status, TUIO touch, JPEG and GIF images.
#   cursors\*\Regular, Large, Extra-Large  (about 120 MB)
#                              smooly's vector themes ship as vectors (cursors\*\svg) and the
#                              app draws their .cur / .ani files on first use; the themes that
#                              have no vectors are downloaded when first picked (packs.ini).
#                              See src/app/cursorcache.h.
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
    --skip-plugin-types qmltooling,networkinformation,generic `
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
if (-not (Test-Path "$Stage\tls")) { throw "tls\ is missing: theme downloads need it" }
foreach ($d in 'qmltooling', 'networkinformation', 'generic') {
    if (Test-Path "$Stage\$d") { throw "$d\ was staged" }
}

# Cursor themes: each vector theme's svg folder, the list of downloadable ones, the credits.
New-Item -ItemType Directory -Force "$Stage\cursors" | Out-Null
Copy-Item cursors\packs.ini, cursors\ATTRIBUTION.txt "$Stage\cursors"
$vector = 0
foreach ($t in Get-ChildItem -Directory cursors) {
    if (Test-Path "$($t.FullName)\svg\index.ini") {
        New-Item -ItemType Directory -Force "$Stage\cursors\$($t.Name)" | Out-Null
        Copy-Item "$($t.FullName)\svg" "$Stage\cursors\$($t.Name)" -Recurse
        $vector++
    }
}
if ($vector -lt 10) { throw "only $vector vector cursor themes were staged" }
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
