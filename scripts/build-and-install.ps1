param(
  [ValidateSet("RelWithDebInfo", "Release", "Debug")]
  [string]$Config = "Release",
  [switch]$InstallToOBS,
  [switch]$IncludeCommercialPresets,
  [switch]$SystemWide
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
$Cmake = Join-Path $RepoRoot ".deps\tools_link\cmake-3.31.8-windows-x86_64\bin\cmake.exe"
if (-not (Test-Path $Cmake)) {
  $Cmake = "cmake"
}

$env:VCTIP_DISABLE = "1"
$VsLink = Join-Path $RepoRoot ".deps\tools_link\VS2022"
$ConfigureArgs = @("--preset", "windows-x64")
if (Test-Path $VsLink) {
  $VsInstance = $VsLink.Replace('\', '/') + ",version=17.14.37806.7"
  $env:CMAKE_GENERATOR = "Visual Studio 17 2022"
  $env:CMAKE_GENERATOR_INSTANCE = $VsInstance
  $ConfigureArgs += "-DCMAKE_GENERATOR_INSTANCE=$VsInstance"
}

Push-Location $RepoRoot
try {
  Write-Host "[1/2] Configuring RabbitFX (Windows x64)..." -ForegroundColor Cyan
  & $Cmake @ConfigureArgs
  if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)" }

  Write-Host "[2/2] Building RabbitFX ($Config)..." -ForegroundColor Cyan
  & $Cmake --build --preset windows-x64 --config $Config --parallel
  if ($LASTEXITCODE -ne 0) { throw "CMake build failed ($LASTEXITCODE)" }

  $RunDir = Join-Path $RepoRoot "build_x64\rundir\$Config"
  $DllPath = Join-Path $RunDir "rabbitfx.dll"
  $DataDir = Join-Path $RunDir "rabbitfx"
  Write-Host "Build succeeded: $DllPath" -ForegroundColor Green

  if ($InstallToOBS) {
    $BaseRoot = $env:ALLUSERSPROFILE
    $PluginRoot = Join-Path $BaseRoot "obs-studio\plugins\rabbitfx"
    $BinDst = Join-Path $PluginRoot "bin\64bit"
    $DataDst = Join-Path $PluginRoot "data"
    New-Item -ItemType Directory -Path $BinDst, $DataDst -Force | Out-Null
    Copy-Item -Path $DllPath -Destination $BinDst -Force
    Copy-Item -Path "$DataDir\*" -Destination $DataDst -Recurse -Force
    Copy-Item -Path (Join-Path $RepoRoot "LICENSE") -Destination (Join-Path $PluginRoot "LICENSE") -Force
    Copy-Item -Path (Join-Path $RepoRoot "NOTICE.md") -Destination (Join-Path $PluginRoot "NOTICE.md") -Force
    if ($IncludeCommercialPresets) {
      $commDir = Join-Path $RepoRoot "presets_commercial"
      if (Test-Path $commDir) {
        $PresetDst = Join-Path $DataDst "presets"
        New-Item -ItemType Directory -Path $PresetDst -Force | Out-Null
        Remove-Item -Path (Join-Path $PresetDst "README.md") -ErrorAction SilentlyContinue
        Copy-Item -Path "$commDir\*" -Destination $PresetDst -Force
      }
    }
    Write-Host "Installed to OBS plugin folder: $PluginRoot" -ForegroundColor Green
  }
} finally {
  Pop-Location
}
