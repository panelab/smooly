# smooly installer for Windows.
#
#   irm https://raw.githubusercontent.com/panelab/smooly/master/install.ps1 | iex
#
# Uses Scoop when it's installed (scoop bucket add smooly ...; scoop install smooly),
# otherwise downloads the setup and installs it silently (Windows asks for permission once).
# $env:SMOOLY_METHOD = 'setup' skips Scoop; $env:SMOOLY_VERSION = '0.6.0' pins a version.

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'   # Invoke-WebRequest is 10x slower with the progress bar
$repo = 'panelab/smooly'
$gh = "https://github.com/$repo"

function Say($m) { Write-Host "==> $m" -ForegroundColor Cyan }

if ($env:SMOOLY_METHOD -ne 'setup' -and (Get-Command scoop -ErrorAction SilentlyContinue)) {
    Say 'Installing with Scoop'
    if (-not (scoop bucket list | Where-Object { $_.Name -eq 'smooly' })) {
        scoop bucket add smooly $gh
    }
    scoop install smooly/smooly
    Write-Host "`nUpdate with: scoop update smooly"
    return
}

[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$version = $env:SMOOLY_VERSION
if (-not $version) {
    # The /releases/latest redirect names the tag, without the API's rate limit.
    $req = [Net.WebRequest]::Create("$gh/releases/latest")
    $req.AllowAutoRedirect = $false
    $resp = $req.GetResponse()
    $version = ($resp.Headers['Location'] -split '/tag/v')[-1]
    $resp.Close()
}
$version = $version.TrimStart('v')

$name = "smooly-$version-setup.exe"
$out = Join-Path $env:TEMP $name
Say "Downloading $name"
Invoke-WebRequest -UseBasicParsing "$gh/releases/download/v$version/$name" -OutFile $out
# Checked against the published SHA-256 before it runs elevated.
try {
    $sum = (Invoke-WebRequest -UseBasicParsing "$gh/releases/download/v$version/$name.sha256").Content
    if ($sum -is [byte[]]) { $sum = [Text.Encoding]::ASCII.GetString($sum) }
    $want = ($sum -split '\s+')[0].ToLowerInvariant()
} catch { $want = $null; Say "No checksum published for $($name): installing it unchecked" }
if ($want) {
    $got = (Get-FileHash -Algorithm SHA256 $out).Hash.ToLowerInvariant()
    if ($got -ne $want) { Remove-Item $out -ErrorAction SilentlyContinue; throw "checksum mismatch for $name" }
}

Say 'Installing'
Get-Process smooly -ErrorAction SilentlyContinue | Stop-Process -Force
$p = Start-Process $out -ArgumentList '/VERYSILENT', '/NORESTART' -Wait -PassThru
Remove-Item $out -ErrorAction SilentlyContinue
if ($p.ExitCode -ne 0) { throw "setup exited with $($p.ExitCode)" }

Say "smooly $version is installed and keeps itself up to date (Check for Updates... in the tray menu)."
