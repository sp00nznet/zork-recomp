# One-click setup for the Zork I static recompilations.
# Run it by double-clicking Setup.cmd in the repo folder; the README's "Step by
# step" is the same thing by hand, command for command.
#
# It checks the tools, copies your Zork I into game\zork1, builds both
# recompilations with CMake (the build lifts the story file, A, and Infocom's
# DOS interpreter, B), plays tests\opening.txt on both and compares the
# transcripts, and leaves a shortcut to each. Each step is skipped when its
# output already exists (-Force redoes them). Everything it does goes to
# setup.log.
#
#   -GameDir <your Zork I folder>  skip the question (-Game works too)
#   -Yes                           answer yes to every install question
#
# The toolkit for B is ..\pcrecomp on main (PCRECOMP_HOME overrides it).
# Under recomp-launcher (RECOMP_LAUNCHER=1) it never waits for Enter.
param([switch]$Force, [switch]$Yes, [Alias('Game')][string]$GameDir = "")

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Toolkit = if ($env:PCRECOMP_HOME) { $env:PCRECOMP_HOME } else { Join-Path (Split-Path -Parent $Root) 'pcrecomp' }
$Log = Join-Path $Root 'setup.log'
Set-Location $Root
function Log($t) { try { Add-Content -Path $Log -Value $t -Encoding UTF8 -ErrorAction Stop } catch {} }
Log "==== setup $(Get-Date -Format s)"

function Say($t, $c = 'Gray') { Write-Host $t -ForegroundColor $c; Log $t }
function Step($n, $t) { Write-Host ""; Say "[$n/6] $t" 'Cyan' }
function Pause-End { if (-not $Yes -and $env:RECOMP_LAUNCHER -ne '1') { Read-Host "Press Enter to close" | Out-Null } }
function Fail($t) {
  Say ""; Say "Setup stopped: $t" 'Red'
  Say "The details are in $Log. Fix that and run Setup.cmd again; finished steps are skipped." 'Yellow'
  Pause-End; exit 1
}
trap { Fail "$_" }
function Ask($q) { if ($Yes) { Say "$q yes"; return $true }; $a = Read-Host "$q [Y/n]"; return -not ($a -match '^[nN]') }
function Refresh-Path {
  $env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' + [Environment]::GetEnvironmentVariable('Path', 'User')
}
function Exec([string[]]$cmd) {
  $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
  $rest = @($cmd | Select-Object -Skip 1)
  & $cmd[0] @rest 2>&1 | ForEach-Object { Log "$_" }
  $code = $LASTEXITCODE
  $ErrorActionPreference = $old
  return $code
}
function Run($what, [string[]]$cmd) {
  Say "  $what..."
  $code = Exec $cmd
  if ($code -ne 0) { Fail "$what failed (exit code $code)." }
}

if ($env:RECOMP_LAUNCHER -ne '1') { Clear-Host }
Say "Zork I: static recompilation setup" 'White'
Say "You need your own copy of Zork I (see the README). The build takes a few minutes."

# ---------------------------------------------------------------- tools
Step 1 "Checking the tools"
function Find-Python {
  $user = @(Get-ChildItem "$env:LOCALAPPDATA\Programs\Python\Python3*\python.exe" -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | ForEach-Object { ,@($_.FullName) })
  foreach ($c in (@(@('py', '-3'), @('python'), @('python3')) + $user)) {
    if (-not (Get-Command $c[0] -ErrorAction SilentlyContinue)) { continue }
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    $rest = @($c | Select-Object -Skip 1)
    $v = (& $c[0] @rest --version 2>&1 | Out-String).Trim()
    $ErrorActionPreference = $old
    if ($v -match '^Python 3\.(\d+)' -and [int]$Matches[1] -ge 10) { return ,$c }
  }
  return $null
}
$pyargs = Find-Python
if (-not $pyargs) {
  Say "  Python 3.10 or newer is not installed (the lifters are Python)."
  if (-not (Ask "  Install Python 3.12 now (winget, for your user only, about 30 MB)?")) { Fail "Python 3 is required." }
  if (-not (Get-Command winget -ErrorAction SilentlyContinue)) { Fail "winget is missing. Install 'App Installer' from the Microsoft Store, or install Python yourself." }
  Exec @('winget', 'install', '-e', '--id', 'Python.Python.3.12', '--scope', 'user', '--accept-package-agreements', '--accept-source-agreements') | Out-Null
  Refresh-Path
  $pyargs = Find-Python
  if (-not $pyargs) { Fail "Python installed, but it can't be found. Install Python 3.12 from python.org yourself." }
}
Say "  Python: $($pyargs -join ' ')"
# CMake finds the Python it runs the lifters with by itself; hand it this one.
$pyrest = @($pyargs | Select-Object -Skip 1)
$pyexe = (& $pyargs[0] @pyrest -c 'import sys; print(sys.executable)').Trim()

function Find-VS {
  foreach ($p in @("${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe",
                   "$env:ProgramFiles\Microsoft Visual Studio\Installer\vswhere.exe")) {
    if (Test-Path $p) {
      $vs = & $p -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
      if ($vs) { return $vs }
    }
  }
  return $null
}
if (-not (Find-VS)) {
  Say "  Visual Studio 2022 with the C++ tools is not installed. The recompiled game is C, and this is the compiler."
  if (-not (Ask "  Install the Visual Studio 2022 Build Tools with the C++ workload now (winget, about 3 GB)?")) { Fail "a C compiler (Visual Studio 2022 C++) is required." }
  if (-not (Get-Command winget -ErrorAction SilentlyContinue)) { Fail "winget is missing. Install Visual Studio 2022 Build Tools with 'Desktop development with C++' yourself." }
  Exec @('winget', 'install', '-e', '--id', 'Microsoft.VisualStudio.2022.BuildTools', '--accept-package-agreements', '--accept-source-agreements',
         '--override', '--quiet --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended') | Out-Null
  if (-not (Find-VS)) { Fail "the Build Tools did not install. Install Visual Studio 2022 with 'Desktop development with C++' yourself." }
}
$vs = Find-VS
Say "  C compiler: $vs"
# CMake: on PATH, or the one the C++ workload ships.
$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmake) { $cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' }
if (-not (Test-Path $cmake)) { Fail "CMake was not found. Add 'C++ CMake tools for Windows' in the Visual Studio Installer, or install CMake (winget install Kitware.CMake)." }
Say "  CMake: $cmake"

if (-not (Test-Path (Join-Path $Toolkit 'tools\lift\lift16.py'))) {
  Say "  The pcrecomp toolkit (part B's 16-bit lifter) is not beside this folder ($Toolkit)."
  if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
    if (-not (Ask "  git is needed to fetch it. Install Git for Windows now (winget, about 60 MB)?")) { Fail "git is needed to fetch pcrecomp." }
    if (-not (Get-Command winget -ErrorAction SilentlyContinue)) { Fail "winget is missing. Install Git for Windows yourself." }
    Exec @('winget', 'install', '-e', '--id', 'Git.Git', '--accept-package-agreements', '--accept-source-agreements') | Out-Null
    Refresh-Path
    if (-not (Get-Command git -ErrorAction SilentlyContinue)) { Fail "Git did not install. Install Git for Windows yourself." }
  }
  if (-not (Ask "  Download it now (git, about 20 MB)?")) { Fail "pcrecomp is required at $Toolkit." }
  Run "Cloning pcrecomp" @('git', 'clone', '--depth', '1', 'https://github.com/sp00nznet/pcrecomp', $Toolkit)
}
Say "  pcrecomp: $Toolkit"

# ---------------------------------------------------------------- the game
# Infocom's own layout: the interpreter (_zork1.com) beside data\zork1.dat.
Step 2 "Copying your copy of the game into game\zork1"
function Game-In($d) {
  if (-not $d) { return "" }
  $d = $d.TrimEnd('\')
  foreach ($c in @($d, (Join-Path $d 'zork1'))) {
    if ((Test-Path (Join-Path $c '_zork1.com')) -and (Test-Path (Join-Path $c 'data\zork1.dat'))) { return $c }
  }
  return ""
}
if ((Game-In 'game\zork1') -and -not $Force) { Say "  Already in game\zork1 (skipping)." }
else {
  $src = Game-In $GameDir.Trim('"', ' ')
  if (-not $src -and ($Yes -or $env:RECOMP_LAUNCHER -eq '1')) { Fail "Zork I was not found. Give its folder (the one with _zork1.com and data\zork1.dat) with -GameDir." }
  while (-not $src) {
    $src = Game-In (Read-Host "  Paste your Zork I folder (the one with _zork1.com and data\zork1.dat)").Trim('"', ' ')
    if (-not $src) { Say "  No _zork1.com and data\zork1.dat in that folder." 'Yellow' }
  }
  $code = Exec @('robocopy', $src, (Join-Path $Root 'game\zork1'), '/E', '/NFL', '/NDL', '/NJH', '/NP', '/R:1', '/W:1', '/XD', $Root)
  if ($code -ge 8) { Fail "copying the game failed (robocopy exit code $code)." }
  Say "  Copied $src"
}

# ---------------------------------------------------------------- build
Step 3 "Configuring the build"
if ((Test-Path 'build\CMakeCache.txt') -and -not $Force) { Say "  Already done (skipping)." }
else {
  Run "Configuring" @($cmake, '-S', '.', '-B', 'build', "-DPCRECOMP_HOME=$($Toolkit -replace '\\', '/')", "-DPython3_EXECUTABLE=$($pyexe -replace '\\', '/')")
}
# Always: the build lifts and compiles only what changed.
Step 4 "Lifting and building zork_z.exe and zork_dos.exe (a few minutes)"
Run "Building" @($cmake, '--build', 'build', '--config', 'Release')

# ---------------------------------------------------------------- check
Step 5 "Playing the opening on both and comparing the transcripts"
New-Item -ItemType Directory -Force 'work\t' | Out-Null
foreach ($b in 'z', 'dos') {
  Run "zork_$b" @((Join-Path $Root "build\Release\zork_$b.exe"), '--game', 'game\zork1', '--script', 'tests\opening.txt', '--transcript', "work\t\opening-$b.txt")
}
if ((Get-FileHash 'work\t\opening-z.txt').Hash -ne (Get-FileHash 'work\t\opening-dos.txt').Hash) { Fail "the two builds played the opening differently (work\t\opening-z.txt and opening-dos.txt)." }
Say "  The same, $((Get-Content 'work\t\opening-z.txt').Count) lines."

# ---------------------------------------------------------------- shortcuts
Step 6 "Making the shortcuts"
foreach ($s in @(@('Zork I (recomp).cmd', 'zork_z', 'the story file, recompiled to C'),
                 @('Zork I (DOS interpreter, recomp).cmd', 'zork_dos', "Infocom's own interpreter, recompiled"))) {
  $lnk = Join-Path $Root $s[0]
  Set-Content -Path $lnk -Encoding ASCII -Value @('@echo off', "rem Zork I: $($s[2]).", 'cd /d "%~dp0"', "build\Release\$($s[1]).exe --game game\zork1 %*")
  Say "  $lnk"
}
Write-Host ""
Say "Done. Double-click 'Zork I (recomp)' or 'Zork I (DOS interpreter, recomp)' in this folder to play." 'Green'
Pause-End
exit 0
