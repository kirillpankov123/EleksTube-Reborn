# Builds the browser simulator (WebAssembly) from the real firmware drawing code.
# Output: one self-contained JS file (wasm embedded) -> sim/out/pr1sim.js (or -OutDir)
#
# Needs Emscripten: emsdk in $env:EMSDK (on macOS/Linux use sim/build.sh).
param(
  [string]$Repo = (Resolve-Path "$PSScriptRoot\..").Path,
  [string]$OutDir = (Join-Path (Resolve-Path "$PSScriptRoot\..").Path "sim\out"),
  [switch]$Debug
)
$emsdk = $env:EMSDK
if (-not $emsdk) { throw "Set EMSDK to your emsdk folder" }
if (-not $env:EMSDK_PYTHON) { $env:EMSDK_PYTHON = "python" }
$env:EMSDK_QUIET = "1"
& "$emsdk\emsdk_env.ps1" *> $null
$ErrorActionPreference = "Continue"

$emb = if (Test-Path "$Repo/lib/esp32-par") { "lib" } else { "../../../_lib/embedded" }  # vendored (public tree) or sibling checkout
$src = @(
  "sim/sim_main.cpp",
  "lib/modified_TFT_eSPI/TFT_eSPI.cpp",
  "src/DisplayEffect.cpp",
  "src/ClockFaceBase.cpp",
  "src/UiState.cpp",
  "src/Ambient.cpp",
  "src/Items.cpp",
  "src/MenuView.cpp",
  "src/FrameSprite.cpp", "$emb/esp32-par/src/Parallel.cpp"
)
# every face and effect that Items.cpp knows about
$src += (Get-ChildItem "$Repo/src" -Name | Where-Object { $_ -match '(Face|Rain|Effect)\.cpp$' -and $_ -ne 'DisplayEffect.cpp' -and $_ -ne 'ClockFaceBase.cpp' } | ForEach-Object { "src/$_" })

# per-build temp dir, so several builds (e.g. parallel agents with their own -OutDir) do not clash
$tmpRel = "sim/out/b$PID"
$tmp = Join-Path $Repo $tmpRel
New-Item -ItemType Directory -Force $tmp | Out-Null
$opt = if ($Debug) { @("-O0", "-g") } else { @("-O2") }
$ccArgs = @(
  "-std=gnu++17", "-DHARDWARE_ELEKSTUBE_GEN2_CLOCK", "-DPR1_SIMULATOR",
  "-Isim/shim", "-Iinclude", "-I$emb/esp32-par/src", "-I$emb/rgb565-shade/src", "-Ilib/modified_TFT_eSPI",
  "-include", "GLOBAL_DEFINES.h",
  "-Wno-unused-value", "-Wno-deprecated-register", "-Wno-c++11-narrowing",
  "-sMODULARIZE=1", "-sEXPORT_NAME=createPR1Sim", "-sSINGLE_FILE=1", "-sENVIRONMENT=web,node",
  "-sALLOW_MEMORY_GROWTH=1", "-sEXPORTED_FUNCTIONS=_malloc,_free", "-sEXPORTED_RUNTIME_METHODS=UTF8ToString,HEAPU16,HEAPU8",
  "-o", "$tmpRel/pr1sim.js"
) + $opt + $src

Push-Location $Repo
try {
  Write-Host "emcc: $($src.Count) files"
  # via cmd: emsdk's em++ wrapper does not pass its output through PowerShell's pipeline reliably
  cmd /c "em++ -Wno-non-c-typedef-for-linkage $($ccArgs -join ' ') 2>&1"
  if ($LASTEXITCODE -ne 0) { throw "em++ failed ($LASTEXITCODE)" }
} finally { Pop-Location }

New-Item -ItemType Directory -Force $OutDir | Out-Null
Copy-Item "$tmp/pr1sim.js" $OutDir -Force
Remove-Item -Recurse -Force $tmp
$kb = [math]::Round((Get-Item "$OutDir/pr1sim.js").Length / 1KB)
Write-Host "OK -> $OutDir\pr1sim.js ($kb KB)"
