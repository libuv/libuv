# Usages:
#
# win-dumps.ps1 setup <dir>
#   Write Windows Error Reporting LocalDumps to <dir>.
#
# win-dumps.ps1 backtrace <dir> <arch> [symbol dir...]
#   Print the stack of every thread in each dump in <dir>, keeping only the
#   first few dumps for upload.

param(
  [Parameter(Mandatory)][ValidateSet('setup', 'backtrace')][string]$Mode,
  [Parameter(Mandatory)][string]$DumpDir,
  [string]$Arch = 'x64',
  [Parameter(ValueFromRemainingArguments)][string[]]$SymbolDirs = @()
)

$ErrorActionPreference = 'Stop'
$KeepDumps = 3

function Get-FullPath([string]$Path) {
  $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path)
}

$DumpDir = Get-FullPath $DumpDir

if ($Mode -eq 'setup') {
  New-Item -ItemType Directory -Force -Path $DumpDir | Out-Null
  # Let tests running in an AppContainer write their dumps here too.
  icacls $DumpDir /grant '*S-1-15-2-1:(OI)(CI)F' | Out-Null
  $key = 'HKLM:\SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps'
  # New-Item -Force would wipe an existing key, so only create a missing one.
  if (-not (Test-Path $key)) {
    New-Item -Path $key | Out-Null
  }
  New-ItemProperty -Path $key -Name DumpFolder -PropertyType String `
                   -Value $DumpDir -Force | Out-Null
  # Minidumps for crashes: just record the faulting stack, which is all we print.
  # Stuck process with uv_kill(SIGQUIT) will write full dumps regardless.
  New-ItemProperty -Path $key -Name DumpType -PropertyType DWord `
                   -Value 1 -Force | Out-Null
  # WER deletes the oldest file in the folder past this count, which could
  # be a timeout dump that has not been printed yet.
  New-ItemProperty -Path $key -Name DumpCount -PropertyType DWord `
                   -Value 50 -Force | Out-Null
  Write-Host "Dumps will be written to $DumpDir"
  exit 0
}

$dumps = @(Get-ChildItem -Path $DumpDir -Filter *.dmp -ErrorAction SilentlyContinue |
           Sort-Object LastWriteTime)
if ($dumps.Count -eq 0) {
  Write-Host "No dumps in $DumpDir."
  exit 0
}

$dbgArch = if ($Arch -in @('Win32', 'i686', 'x86')) { 'x86' } else { 'x64' }
$kits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\Debuggers'
$cdb = @("$kits\$dbgArch\cdb.exe", "$kits\x64\cdb.exe") |
       Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $cdb) {
  Write-Host "::warning::cdb.exe not found under $kits; see the uploaded dumps."
  exit 0
}

$symDirs = @($SymbolDirs | ForEach-Object { Get-FullPath $_ })
$cache = Join-Path $env:RUNNER_TEMP 'symbols'
$symPath = (@("srv*$cache*https://msdl.microsoft.com/download/symbols") +
            $symDirs) -join ';'

# cdb cannot read the DWARF in mingw binaries, so it shows their frames as
# module+offset. The runner images ship mingw binutils to resolve those.
$mingwBin = @{ 'i686' = 'C:\mingw32\bin'; 'x86_64' = 'C:\mingw64\bin' }[$Arch]
$addr2line = if ($mingwBin) { Join-Path $mingwBin 'addr2line.exe' }
$objdump = if ($mingwBin) { Join-Path $mingwBin 'objdump.exe' }
$resolve = $addr2line -and (Test-Path $addr2line) -and (Test-Path $objdump)
$images = @{}

function Resolve-Frame([string]$Module, [uint64]$Offset) {
  if (-not $images.ContainsKey($Module)) {
    $file = $symDirs | ForEach-Object { "$_\$Module.exe"; "$_\$Module.dll" } |
            Where-Object { Test-Path $_ } | Select-Object -First 1
    $base = $null
    if ($file) {
      $m = & $objdump -p $file | Select-String '^ImageBase\s+([0-9a-fA-F]+)'
      if ($m) { $base = [Convert]::ToUInt64($m.Matches[0].Groups[1].Value, 16) }
    }
    $images[$Module] = @($file, $base)
  }
  $file, $base = $images[$Module]
  if (-not $file -or $null -eq $base) { return $null }
  # The offset of a caller's frame is a return address: step back into the
  # call instruction so that the line is the call's.
  $addr = '0x{0:x}' -f ($base + $Offset - 1)
  $r = (& $addr2line -f -i -p -e $file $addr) -join ' / '
  if ($r -match '^\?\? at \?\?:') { return $null }
  return $r
}

foreach ($dump in $dumps) {
  Write-Host "::warning::Dump of a hung or crashed process: $($dump.Name)"
  Write-Host "===== $($dump.Name) ====="
  # .lastevent names the exception of a crash dump; a SIGQUIT dump has none.
  $out = & $cdb -z $dump.FullName -y $symPath -lines -c '.lastevent; ~* kn; q'
  foreach ($line in $out) {
    Write-Host $line
    if ($resolve -and $line -match '\s(\w+)\+0x([0-9a-f]+)\s*$') {
      $r = Resolve-Frame $Matches[1] ([Convert]::ToUInt64($Matches[2], 16))
      if ($r) { Write-Host "        -> $r" }
    }
  }
}

if ($dumps.Count -gt $KeepDumps) {
  $dumps | Select-Object -Skip $KeepDumps | Remove-Item
  Write-Host "Keeping the first $KeepDumps of $($dumps.Count) dumps for upload."
}
exit 0
