# Checks a built Blitter MSI without installing it.
# Runs an administrative extract (msiexec /a) into windows\build\extract\x64\ and compares
# every file by relative path, length, and SHA-256 against windows\build\stage\x64 + symbols\x64.
$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$version = (Get-Content -Raw (Join-Path $repoRoot "VERSION")).Trim()
$msi = Join-Path $repoRoot "windows\setup\blitter-$version-x64.msi"
if (-not (Test-Path $msi)) {
    Write-Host "check-msi: $msi not found (run `just package` first)"
    exit 1
}

$extract = Join-Path $repoRoot "windows\build\extract\x64"
if (Test-Path $extract) { Remove-Item $extract -Recurse -Force }
New-Item -ItemType Directory -Force $extract | Out-Null

$log = Join-Path $repoRoot "windows\build\extract\msiexec-x64.log"
$p = Start-Process msiexec.exe -ArgumentList @("/a", "`"$msi`"", "/qn", "TARGETDIR=`"$extract`"", "/l*v", "`"$log`"") -Wait -PassThru
if ($p.ExitCode -ne 0) {
    Write-Host "check-msi: msiexec /a failed with $($p.ExitCode) (log: $log)"
    exit 1
}

$exe = Get-ChildItem $extract -Recurse -Filter BlitterApp.exe | Select-Object -First 1
if (-not $exe) {
    Write-Host "check-msi: no BlitterApp.exe in the extracted payload"
    exit 1
}
$installed = $exe.DirectoryName

function Get-Listing($dir) {
    $base = (Resolve-Path $dir).Path.TrimEnd('\') + '\'
    $map = @{}
    $sha = [System.Security.Cryptography.SHA256]::Create()
    foreach ($f in Get-ChildItem $dir -Recurse -File) {
        $rel = $f.FullName.Substring($base.Length).ToLowerInvariant()
        $hash = [BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes($f.FullName)))
        $map[$rel] = "{0}:{1}" -f $f.Length, $hash
    }
    return $map
}

$expected = Get-Listing (Join-Path $repoRoot "windows\build\stage\x64")
$symbolsDir = Join-Path $repoRoot "windows\build\symbols\x64"
if (Test-Path $symbolsDir) {
    $symbols = Get-Listing $symbolsDir
    foreach ($k in $symbols.Keys) { $expected[$k] = $symbols[$k] }
}
$actual = Get-Listing $installed

$missing = @($expected.Keys | Where-Object { -not $actual.ContainsKey($_) })
$extra = @($actual.Keys | Where-Object { -not $expected.ContainsKey($_) })
$different = @($expected.Keys | Where-Object { $actual.ContainsKey($_) -and $actual[$_] -ne $expected[$_] })

$msiSize = (Get-Item $msi).Length / 1MB
Write-Host ("check-msi x64: {0} ({1:N1} MB); extracted {2} files to {3}" -f (Split-Path -Leaf $msi), $msiSize, $actual.Count, $installed)
Write-Host ("check-msi x64: expected {0} files; missing {1}, extra {2}, different content {3}" -f $expected.Count, $missing.Count, $extra.Count, $different.Count)
foreach ($m in ($missing | Select-Object -First 10)) { Write-Host "  missing: $m" }
foreach ($m in ($extra | Select-Object -First 10)) { Write-Host "  extra:   $m" }
foreach ($m in ($different | Select-Object -First 10)) { Write-Host "  content: $m" }

$ok = ($missing.Count -eq 0) -and ($extra.Count -eq 0) -and ($different.Count -eq 0)
foreach ($name in "blitterapp.exe", "blitter.exe") {
    if (-not $actual.ContainsKey($name)) {
        Write-Host "check-msi: $name is not in the payload"
        $ok = $false
    }
}

Write-Host ("check-msi x64: {0}" -f $(if ($ok) { "PASS" } else { "FAIL" }))
exit $(if ($ok) { 0 } else { 1 })
