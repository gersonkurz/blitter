# Enforces Blitter's module boundaries on Windows (mirrors `just check-boundaries` on macOS):
# - BlitterCore, BlitterModel, and BlitterGit must NEVER include WinUI / XAML / Windows.UI headers.
# - BlitterCore and BlitterModel must NEVER include BlitterGit headers.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

$uiPattern = '#\s*include\s*[<"](winrt/Microsoft\.UI\.|winrt/Windows\.UI\.|winrt/Microsoft\.Windows\.|microsoft\.ui\.xaml)'
$uiTargets = @(
    (Join-Path $root 'BlitterCore'),
    (Join-Path $root 'BlitterModel'),
    (Join-Path $root 'BlitterGit')
)

$uiHits = Get-ChildItem -Path $uiTargets -Recurse -Include *.h,*.hpp,*.cpp |
    Select-String -Pattern $uiPattern -CaseSensitive:$false

if ($uiHits) {
    $uiHits | ForEach-Object { Write-Error "UI boundary violation: $($_.Path):$($_.LineNumber): $($_.Line.Trim())" }
    exit 1
}

$gitPattern = '#\s*include\s*[<"]blitter/git/'
$gitTargets = @(
    (Join-Path $root 'BlitterCore'),
    (Join-Path $root 'BlitterModel')
)

$gitHits = Get-ChildItem -Path $gitTargets -Recurse -Include *.h,*.hpp,*.cpp |
    Select-String -Pattern $gitPattern -CaseSensitive:$false

if ($gitHits) {
    $gitHits | ForEach-Object { Write-Error "Git boundary violation: $($_.Path):$($_.LineNumber): $($_.Line.Trim())" }
    exit 1
}

Write-Host "Windows module boundaries OK"
