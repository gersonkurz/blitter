# Mirrors `just verify` on macOS: checks module boundaries, restores/builds all Windows targets, and runs BlitterTests.
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug',
    [switch]$SelfTest
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$sln = Join-Path $root 'Blitter.sln'

& (Join-Path $PSScriptRoot 'check-boundaries.ps1')

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$msbuild = & $vswhere -latest -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\amd64\MSBuild.exe' | Select-Object -First 1
if (-not $msbuild) {
    throw "MSBuild.exe not found via vswhere."
}

$nugetCache = Join-Path $env:USERPROFILE '.nuget\packages'
if (Test-Path $nugetCache) {
    Write-Host "Restoring NuGet packages (offline-first from $nugetCache)..."
    & $msbuild $sln /t:Restore /p:Platform=x64 /p:Configuration=$Configuration /p:RestoreSources="$nugetCache" /m /v:minimal
} else {
    Write-Host "Restoring NuGet packages..."
    & $msbuild $sln /t:Restore /p:Platform=x64 /p:Configuration=$Configuration /m /v:minimal
}
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "Building Blitter.sln ($Configuration|x64)..."
& $msbuild $sln /t:Build /p:Platform=x64 /p:Configuration=$Configuration /m /v:minimal
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$testsExe = Join-Path $root "build\bin\x64\$Configuration\BlitterTests\BlitterTests.exe"
Write-Host "Running $testsExe..."
& $testsExe
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($SelfTest) {
    $appExe = Join-Path $root "build\bin\x64\$Configuration\BlitterApp\BlitterApp.exe"
    Write-Host "Running $appExe --selftest..."
    $proc = Start-Process -FilePath $appExe -ArgumentList '--selftest' -PassThru -Wait
    if ($proc.ExitCode -ne 0) {
        $logFile = Join-Path $env:TEMP 'blitter-selftest.log'
        if (Test-Path $logFile) { Get-Content $logFile }
        exit $proc.ExitCode
    }
    Write-Host "BlitterApp --selftest passed!"
}
exit 0
