# Builds Ghost Browser, runs its tests and writes build-report.txt.
#   powershell -ExecutionPolicy Bypass -File scripts\build.ps1 [-SelfTest] [-Clean]
param([switch]$SelfTest, [switch]$Clean)

# Windows PowerShell turns any stderr line into an error under 'Stop', so exit
# codes are checked by hand instead.
$ErrorActionPreference = 'Continue'
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root 'build'
$reportFile = Join-Path $root 'build-report.txt'
$report = New-Object System.Collections.Generic.List[string]

# The report is meant to be shared, so personal folder names are removed.
function Hide-Paths([string]$line) {
    foreach ($pair in @(@($root, '<repo>'), @($env:USERPROFILE, '<home>'))) {
        if (-not $pair[0]) { continue }
        foreach ($path in @($pair[0], $pair[0].Replace('\', '/'))) {
            $line = [regex]::Replace($line, [regex]::Escape($path), $pair[1], 'IgnoreCase')
        }
    }
    $line
}
function Write-Line([string]$line) {
    $line = Hide-Paths $line
    Write-Host $line
    $report.Add($line)
}
function Save-Report([string]$result, [int]$code) {
    Write-Line ''
    Write-Line "RESULT: $result"
    [IO.File]::WriteAllLines($reportFile, $report)
    Write-Host "Report: $reportFile"
    exit $code
}
function Invoke-Step([string]$name, [string]$exe, [string[]]$arguments) {
    Write-Line ''
    Write-Line "== $name"
    $global:LASTEXITCODE = -1
    & $exe @arguments 2>&1 | ForEach-Object { Write-Line "$_" }
    if ($LASTEXITCODE -ne 0) { Save-Report "$name FAILED (exit code $LASTEXITCODE)" 1 }
}

Write-Line "Ghost Browser build, $([Environment]::OSVersion.VersionString), PowerShell $($PSVersionTable.PSVersion)"

# CMake from PATH, or the copy that comes with Visual Studio.
$cmake = (Get-Command cmake -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source
if (-not $cmake -and ${env:ProgramFiles(x86)}) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($vs) {
            $candidate = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
            if (Test-Path $candidate) { $cmake = $candidate }
        }
    }
}
if (-not $cmake) {
    Save-Report 'CMake was not found. Install Visual Studio with the "Desktop development with C++" workload.' 1
}
$ctest = Join-Path (Split-Path -Parent $cmake) ('ctest' + [IO.Path]::GetExtension($cmake))

# Only ever deletes a folder that CMake made.
if ($Clean -and (Test-Path (Join-Path $build 'CMakeCache.txt'))) { Remove-Item -Recurse -Force $build }

$configure = @('-S', $root, '-B', $build)
if ($env:OS -eq 'Windows_NT') { $configure += @('-A', 'x64') }
Invoke-Step 'Configure' $cmake $configure
Invoke-Step 'Build' $cmake @('--build', $build, '--config', 'Release', '--parallel')
Invoke-Step 'Tests' $ctest @('--test-dir', $build, '-C', 'Release', '--output-on-failure', '-j', '4')

$exe = Join-Path $build 'bin\Release\ghost_browser.exe'
if (-not (Test-Path $exe)) { Save-Report 'ghost_browser.exe was not produced' 1 }
Write-Line ''
Write-Line "Built $exe"

if ($SelfTest) {
    Write-Line ''
    Write-Line '== Self test (a browser window opens and closes by itself)'
    $selfReport = Join-Path $root 'selftest-report.txt'
    if (Test-Path $selfReport) { Remove-Item $selfReport }
    $process = Start-Process -FilePath $exe -ArgumentList '--self-test' -WorkingDirectory $root -PassThru -Wait
    if (Test-Path $selfReport) { Get-Content $selfReport | ForEach-Object { Write-Line $_ } }
    else { Write-Line 'No self test report was written.' }
    if ($process.ExitCode -ne 0) { Save-Report "Self test FAILED (exit code $($process.ExitCode))" 1 }
}
Save-Report 'OK' 0
