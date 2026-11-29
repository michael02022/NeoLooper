# Installs NeoLooper's CLAP and VST3 plugins (and the DLLs they load from
# their own folder) system-wide. Needs an elevated PowerShell:
#
#   powershell -ExecutionPolicy Bypass -File tools\install_windows.ps1
#
#   CLAP: %COMMONPROGRAMFILES%\CLAP           (overwrites a previous install)
#   VST3: %COMMONPROGRAMFILES%\VST3\NeoLooper (own subfolder, so its DLLs
#         don't sit loose next to other vendors' plugins)
#
# The plain-named sndfile.dll is never installed: the plugin always loads
# neolooper_sndfile.dll instead (see src/win_delayload.cpp).
param(
    [string]$Src = (Join-Path $PSScriptRoot "..\build-win"),
    [switch]$NoClap,
    [switch]$NoVst3
)

$ErrorActionPreference = 'Stop'

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) { throw "Ejecuta este script en un PowerShell como administrador." }

$dlls = "neolooper_sndfile.dll", "rubberband-3.dll",
        "FLAC.dll", "ogg.dll", "opus.dll", "vorbis.dll", "vorbisenc.dll",
        "vorbisfile.dll", "samplerate.dll", "sleef.dll", "sleefdft.dll"

$targets = @()
if (-not $NoClap) { $targets += @{ Name = "CLAP"; File = "NeoLooper.clap"; Dest = Join-Path $env:COMMONPROGRAMFILES "CLAP" } }
if (-not $NoVst3) { $targets += @{ Name = "VST3"; File = "NeoLooper.vst3"; Dest = Join-Path $env:COMMONPROGRAMFILES "VST3\NeoLooper" } }
if ($targets.Count -eq 0) { throw "Nada que instalar (-NoClap y -NoVst3 a la vez)." }

# Check everything first, so a missing file never leaves a half-done install.
foreach ($f in @($targets | ForEach-Object { $_.File }) + $dlls) {
    if (-not (Test-Path (Join-Path $Src $f))) { throw "Falta $f en $Src (compila primero)." }
}

foreach ($t in $targets) {
    New-Item -ItemType Directory -Force $t.Dest | Out-Null
    foreach ($f in @($t.File) + $dlls) {
        try {
            Copy-Item (Join-Path $Src $f) $t.Dest -Force
        } catch {
            throw "No se pudo copiar $f a $($t.Dest). Esta abierto el DAW? ($_)"
        }
    }
    "$($t.Name): instalado en $($t.Dest)"
}
"Listo. Vuelve a escanear los plugins en tu DAW."
