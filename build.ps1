param([string]$Cli = $env:ARDUINO_CLI, [string]$ConfigFile = '', [switch]$QuarantineSD)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $Cli) {
  $cmd = Get-Command arduino-cli.exe -ErrorAction SilentlyContinue
  if ($cmd) { $Cli = $cmd.Source } else { $Cli = 'F:\M5_stack\_buildtools\arduino-cli.exe' }
}
if (-not (Test-Path -LiteralPath $Cli)) { throw 'arduino-cli.exe not found. Pass -Cli "C:\path\arduino-cli.exe".' }
$globalArgs = @(); if ($ConfigFile) { $globalArgs += @('--config-file',$ConfigFile) }
$dirs = @((Join-Path $env:LOCALAPPDATA 'Arduino15\libraries'),'D:\TOOLS\Arduino15\libraries')
try {
  $conf = (& $Cli @globalArgs config dump --format json | Out-String | ConvertFrom-Json)
  if ($conf.directories.user) { $dirs += (Join-Path $conf.directories.user 'libraries') }
} catch { Write-Warning 'CLI configuration could not be parsed; using explicit library paths.' }
$dirs = $dirs | Select-Object -Unique
$dupes = @()
foreach ($d in $dirs) {
  if (Test-Path -LiteralPath $d) {
    $dupes += @(Get-ChildItem -LiteralPath $d -Directory | Where-Object { $_.Name -eq 'SD' -or $_.Name -like 'SD.disabled*' })
  }
}
if ($dupes.Count) {
  Write-Warning 'User SD folders still visible to Arduino (renaming inside libraries is not enough):'
  $dupes | ForEach-Object { Write-Host $_.FullName }
  if ($QuarantineSD) {
    $stamp = Get-Date -Format 'yyyyMMdd_HHmmss'
    foreach ($d in $dupes) {
      $backup = Join-Path (Split-Path -Parent $d.Parent.FullName) "SD_quarantine_$stamp"
      New-Item -ItemType Directory -Path $backup -Force | Out-Null
      $dest = Join-Path $backup $d.Name
      if (Test-Path -LiteralPath $dest) { $dest += '_' + [guid]::NewGuid().ToString('N').Substring(0,6) }
      Move-Item -LiteralPath $d.FullName -Destination $dest
      Write-Host "Moved: $($d.FullName) -> $dest"
    }
  } else { Write-Host 'Optional: run build.bat -QuarantineSD to move these folders outside libraries. ESP32 core SD is untouched.' }
}
$dist = Join-Path $root 'dist'; New-Item -ItemType Directory -Path $dist -Force | Out-Null
$build = Join-Path $env:TEMP 'CardputerStudio_v40_build'; New-Item -ItemType Directory -Path $build -Force | Out-Null
$fqbn = 'esp32:esp32:m5stack_cardputer:FlashSize=8M,PartitionScheme=huge_app,PSRAM=disabled,CDCOnBoot=cdc'
$log = Join-Path $dist 'build_v40.log'
Write-Host "Compiling v4.0; jobs=1; log=$log"
# Do not kill IDE or compiler processes. Single-job compile and verbose logs aid diagnosis.
$old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
& $Cli @globalArgs compile --fqbn $fqbn --jobs 1 --verbose --build-path $build $root 2>&1 | Tee-Object -FilePath $log
$rc = $LASTEXITCODE; $ErrorActionPreference = $old
if ($rc -ne 0) {
  Write-Warning 'Build failed. The first error/fatal error above the exit status is the key. 0xffffffff alone does not prove OOM.'
  Select-String -Path $log -Pattern 'fatal error:|error:|undefined reference|cannot allocate|out of memory|access is denied|0xffffffff' | Select-Object -First 20 | ForEach-Object { Write-Host $_.Line }
  exit $rc
}
$app = Join-Path $build 'CardputerStudio.ino.bin'; $merged = Join-Path $build 'CardputerStudio.ino.merged.bin'
if (-not (Test-Path -LiteralPath $app)) { throw 'Compile returned success but no application binary was found.' }
Copy-Item -LiteralPath $app -Destination (Join-Path $dist 'CardputerStudio_v40.bin') -Force
if (Test-Path -LiteralPath $merged) { Copy-Item -LiteralPath $merged -Destination (Join-Path $dist 'CardputerStudio_v40.merged.bin') -Force }
Write-Host 'Build succeeded. Flash using IDE Upload or CLI upload with the same FQBN and build path.'
