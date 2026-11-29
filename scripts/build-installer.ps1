param(
  [string]$Version = "",
  [ValidateSet("auto", "zh-CN", "en-US")]
  [string]$Language = "auto",
  [switch]$IncludeCommercialPresets,
  [switch]$RunSelfTest
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot

$spec = Get-Content (Join-Path $RepoRoot "buildspec.json") -Raw | ConvertFrom-Json
if ([string]::IsNullOrWhiteSpace($Version)) {
  $Version = $spec.version
}
$PluginName  = if ([string]::IsNullOrWhiteSpace($spec.name)) { "rabbitfx" } else { $spec.name }
$DisplayName = if ([string]::IsNullOrWhiteSpace($spec.displayName)) { "RabbitFX" } else { $spec.displayName }
$SafeFileBrand = ($DisplayName -replace '[^a-zA-Z0-9\-_]+', '-')

$DllPath = Join-Path $RepoRoot "build_x64\Release\$PluginName.dll"
if (-not (Test-Path $DllPath)) {
  throw "Missing compiled plugin DLL: $DllPath. Build Release first."
}

$StageDir = Join-Path $RepoRoot "build_x64\installer_build"
$DistDir  = Join-Path $RepoRoot "dist"
New-Item -ItemType Directory -Force -Path $StageDir, $DistDir | Out-Null

# Collect all payload files (DLL + data/* + LICENSE/NOTICE + optional commercial presets)
$payloads = New-Object System.Collections.Generic.List[object]
$payloads.Add([PSCustomObject]@{
  Id      = 101
  SrcPath = $DllPath
  RelPath = "bin\64bit\$PluginName.dll"
})

$nextId = 200
foreach ($rootDoc in @("LICENSE", "NOTICE.md")) {
  $docPath = Join-Path $RepoRoot $rootDoc
  if (Test-Path $docPath) {
    $payloads.Add([PSCustomObject]@{
      Id      = $nextId
      SrcPath = $docPath
      RelPath = $rootDoc
    })
    $nextId++
  }
}

$presetCount = 0
$dataRoot = Join-Path $RepoRoot "data"
Get-ChildItem -Path $dataRoot -Recurse -File | Sort-Object FullName | ForEach-Object {
  $rel = $_.FullName.Substring($dataRoot.Length + 1)
  if ($IncludeCommercialPresets -and $rel -ieq "presets\README.md") {
    return
  }
  if ($_.Extension -in @(".ovfxpreset", ".rfxpreset")) {
    $presetCount++
  }
  $payloads.Add([PSCustomObject]@{
    Id      = $nextId
    SrcPath = $_.FullName
    RelPath = "data\" + $rel
  })
  $nextId++
}

if ($IncludeCommercialPresets) {
  $commDir = Join-Path $RepoRoot "presets_commercial"
  if (Test-Path $commDir) {
    Get-ChildItem -Path $commDir -Recurse -File | Sort-Object FullName | ForEach-Object {
      $rel = $_.FullName.Substring($commDir.Length + 1)
      if ($_.Extension -in @(".ovfxpreset", ".rfxpreset")) {
        $presetCount++
      }
      $payloads.Add([PSCustomObject]@{
        Id      = $nextId
        SrcPath = $_.FullName
        RelPath = "data\presets\" + $rel
      })
      $nextId++
    }
  }
}

# Generate payload_manifest.hpp (UTF-8 with BOM for clean MSVC wide-string literals)
$hdrLines = New-Object System.Collections.Generic.List[string]
$hdrLines.Add("#pragma once")
$hdrLines.Add("#include <cstddef>")
$hdrLines.Add("")
$hdrLines.Add("struct PayloadItem { int res_id; const wchar_t *rel_path; };")
$hdrLines.Add("inline constexpr wchar_t kPayloadVersion[] = L`"$Version`";")
$hdrLines.Add("inline constexpr wchar_t kPayloadPluginName[] = L`"$PluginName`";")
$hdrLines.Add("inline constexpr wchar_t kPayloadDisplayName[] = L`"$DisplayName`";")
$hdrLines.Add("inline constexpr wchar_t kPayloadDllFile[] = L`"$PluginName.dll`";")
$hdrLines.Add("inline constexpr size_t kPayloadPresetCount = $presetCount;")
$hdrLines.Add("inline constexpr PayloadItem kPayloadItems[] = {")
foreach ($p in $payloads) {
  $esc = $p.RelPath.Replace("\", "\\")
  $hdrLines.Add("  { $($p.Id), L`"$esc`" },")
}
$hdrLines.Add("};")
$hdrLines.Add("inline constexpr size_t kPayloadCount = sizeof(kPayloadItems) / sizeof(kPayloadItems[0]);")

$hdrPath = Join-Path $StageDir "payload_manifest.hpp"
[System.IO.File]::WriteAllText($hdrPath, ($hdrLines -join "`r`n"), (New-Object System.Text.UTF8Encoding($true)))

# Generate RC file (one with requireAdministrator manifest, and optional non-UAC copy for automated test)
function Write-RcFile([string]$rcOut, [bool]$includeUacManifest) {
  $verParts = ($Version -split '\.') + @("0","0","0","0")
  $vCsv = "$($verParts[0]),$($verParts[1]),$($verParts[2]),0"
  $rcLines = New-Object System.Collections.Generic.List[string]
  $rcLines.Add("#include <winver.h>")
  $rcLines.Add("")
  if ($includeUacManifest) {
    $man = (Join-Path $RepoRoot "installer\installer.manifest").Replace("\", "\\")
    $rcLines.Add("1 24 `"$man`"")
  }
  $icoPath = Join-Path $RepoRoot "installer\app.ico"
  if (Test-Path $icoPath) {
    $icoEsc = $icoPath.Replace("\", "\\")
    $rcLines.Add("1 ICON `"$icoEsc`"")
  }
  $rcLines.Add("")
  foreach ($p in $payloads) {
    $srcEsc = $p.SrcPath.Replace("\", "\\")
    $rcLines.Add("$($p.Id) RCDATA `"$srcEsc`"")
  }
  $rcLines.Add("")
  $rcLines.Add("VS_VERSION_INFO VERSIONINFO")
  $rcLines.Add(" FILEVERSION $vCsv")
  $rcLines.Add(" PRODUCTVERSION $vCsv")
  $rcLines.Add(" FILEFLAGSMASK 0x3fL")
  $rcLines.Add(" FILEFLAGS 0x0L")
  $rcLines.Add(" FILEOS 0x40004L")
  $rcLines.Add(" FILETYPE 0x1L")
  $rcLines.Add(" FILESUBTYPE 0x0L")
  $rcLines.Add("BEGIN")
  $rcLangHex = if ($Language -eq "en-US") { "0409" } else { "0804" }
  $rcLangVal = if ($Language -eq "en-US") { "0x0409" } else { "0x0804" }
  $langSuffixRc = if ($Language -eq "auto") { "" } else { "-$Language" }
  $rcLines.Add("  BLOCK `"StringFileInfo`"")
  $rcLines.Add("  BEGIN")
  $rcLines.Add("    BLOCK `"${rcLangHex}04b0`"")
  $rcLines.Add("    BEGIN")
  $rcLines.Add("      VALUE `"CompanyName`", `"$DisplayName`"")
  $rcLines.Add("      VALUE `"FileDescription`", `"$DisplayName Setup (Windows x64)`"")
  $rcLines.Add("      VALUE `"FileVersion`", `"$Version`"")
  $rcLines.Add("      VALUE `"InternalName`", `"$SafeFileBrand-Setup`"")
  $rcLines.Add("      VALUE `"OriginalFilename`", `"$SafeFileBrand-v$Version-Setup-x64$langSuffixRc.exe`"")
  $rcLines.Add("      VALUE `"ProductName`", `"$DisplayName`"")
  $rcLines.Add("      VALUE `"ProductVersion`", `"$Version`"")
  $rcLines.Add("    END")
  $rcLines.Add("  END")
  $rcLines.Add("  BLOCK `"VarFileInfo`"")
  $rcLines.Add("  BEGIN")
  $rcLines.Add("    VALUE `"Translation`", $rcLangVal, 1200")
  $rcLines.Add("  END")
  $rcLines.Add("END")
  [System.IO.File]::WriteAllText($rcOut, ($rcLines -join "`r`n"), [System.Text.Encoding]::ASCII)
}

$rcMain = Join-Path $StageDir "installer.rc"
Write-RcFile $rcMain $true

# Locate MSVC vcvars64 via local tools_link or standard VS2022 install (supports GitHub Actions too!)
$vcvars = Join-Path $RepoRoot ".deps\tools_link\VS2022\VC\Auxiliary\Build\vcvars64.bat"
if (-not (Test-Path $vcvars)) {
  $vsCandidates = @(
    "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
  )
  $vcvars = $vsCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $vcvars -or -not (Test-Path $vcvars)) {
  throw "Could not find Visual Studio 2022 vcvars64.bat"
}

$langDefine = if ($Language -eq "en-US") { "/DOVFX_DEFAULT_LANG_EN" } elseif ($Language -eq "zh-CN") { "/DOVFX_DEFAULT_LANG_ZH" } else { "" }
$langSuffix = if ($Language -eq "auto") { "" } else { "-$Language" }
$suffix  = if ($IncludeCommercialPresets) { "-Full" } else { "" }
$outExe  = Join-Path $DistDir "$SafeFileBrand-v$Version$suffix-Setup-x64$langSuffix.exe"
$cppPath = Join-Path $RepoRoot "installer\installer.cpp"
$resMain = Join-Path $StageDir "installer.res"
$objMain = Join-Path $StageDir "installer.obj"

$batContent = @"
@echo off
set VCTIP_DISABLE=1
call "$vcvars" >nul
if errorlevel 1 exit /b 1
rc.exe /nologo /fo "$resMain" "$rcMain"
if errorlevel 1 exit /b 1
cl.exe /nologo /std:c++20 /utf-8 /EHsc /O2 /MT /W3 $langDefine /I "$StageDir" /Fo"$objMain" /c "$cppPath"
if errorlevel 1 exit /b 1
link.exe /nologo /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /OUT:"$outExe" "$objMain" "$resMain" user32.lib gdi32.lib shell32.lib advapi32.lib dwmapi.lib ole32.lib
if errorlevel 1 exit /b 1
"@

$batPath = Join-Path $StageDir "compile_installer.bat"
[System.IO.File]::WriteAllText($batPath, $batContent, [System.Text.Encoding]::ASCII)

Write-Host "Building standalone installer EXE ($DisplayName v$Version [$Language], $($payloads.Count) embedded payload files, $presetCount presets)..." -ForegroundColor Cyan
& cmd.exe /c "`"$batPath`""
if ($LASTEXITCODE -ne 0) { throw "Installer build failed ($LASTEXITCODE)" }

$fi = Get-Item $outExe
Write-Host ("Built installer: " + $fi.FullName + " (" + [math]::Round($fi.Length / 1KB, 1) + " KB)") -ForegroundColor Green

if ($RunSelfTest) {
  Write-Host "Running byte-for-byte payload extraction self-test..." -ForegroundColor Cyan
  $rcTest  = Join-Path $StageDir "installer_test.rc"
  $resTest = Join-Path $StageDir "installer_test.res"
  $testExe = Join-Path $StageDir "installer_selftest.exe"
  Write-RcFile $rcTest $false

  $testBat = @"
@echo off
set VCTIP_DISABLE=1
call "$vcvars" >nul
rc.exe /nologo /fo "$resTest" "$rcTest"
if errorlevel 1 exit /b 1
link.exe /nologo /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /OUT:"$testExe" "$objMain" "$resTest" user32.lib gdi32.lib shell32.lib advapi32.lib dwmapi.lib ole32.lib
if errorlevel 1 exit /b 1
"@
  $testBatPath = Join-Path $StageDir "compile_selftest.bat"
  [System.IO.File]::WriteAllText($testBatPath, $testBat, [System.Text.Encoding]::ASCII)
  & cmd.exe /c "`"$testBatPath`""
  if ($LASTEXITCODE -ne 0) { throw "Self-test build failed" }

  $extractDir = Join-Path $StageDir "extracted_verify"
  if (Test-Path $extractDir) { Remove-Item $extractDir -Recurse -Force }
  $proc = Start-Process -FilePath $testExe -ArgumentList @("--extract-to", $extractDir) -Wait -PassThru
  if ($proc.ExitCode -ne 0) { throw "Self-test extraction failed with exit code $($proc.ExitCode)" }

  foreach ($p in $payloads) {
    $extracted = Join-Path $extractDir $p.RelPath
    if (-not (Test-Path $extracted)) { throw "Missing extracted file: $($p.RelPath)" }
    $h1 = (Get-FileHash -Path $p.SrcPath -Algorithm SHA256).Hash
    $h2 = (Get-FileHash -Path $extracted -Algorithm SHA256).Hash
    if ($h1 -ne $h2) { throw "SHA256 mismatch on $($p.RelPath)!" }
  }
  Write-Host "Self-test PASSED: All $($payloads.Count) embedded files verified byte-for-byte (SHA256 exact match)!" -ForegroundColor Green
}
