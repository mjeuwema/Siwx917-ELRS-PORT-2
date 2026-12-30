[CmdletBinding()]
param()

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$upstream = Join-Path $root "upstream_elrs420"
$patch = Join-Path $root "patches\elrs420-upstream-adapters.patch"
$commit = "593b24aac31513faa7eaf452835dd6877de16800"

if (-not (Test-Path -LiteralPath $upstream)) {
    git clone --depth 1 --branch 4.2.0-RC1 https://github.com/ExpressLRS/ExpressLRS.git $upstream
    if ($LASTEXITCODE -ne 0) { throw "ExpressLRS clone failed." }
}

# Never accidentally apply changes to the enclosing port or another checkout.
$top = git -C $upstream rev-parse --show-toplevel
if ($LASTEXITCODE -ne 0 -or [IO.Path]::GetFullPath($top) -ne [IO.Path]::GetFullPath($upstream)) {
    throw "upstream_elrs420 must be a separate Git checkout."
}
$actual = git -C $upstream rev-parse HEAD
if ($LASTEXITCODE -ne 0 -or $actual -ne $commit) {
    throw "Expected official ELRS 4.2.0-RC1 ($commit); found $actual. No changes made."
}
git -C $upstream apply --reverse --check $patch 2>$null
if ($LASTEXITCODE -eq 0) {
    Write-Host "ELRS 4.2.0-RC1 adapters already applied."
    return
}
git -C $upstream apply --check $patch
if ($LASTEXITCODE -ne 0) { throw "Adapter patch does not apply. Existing changes were preserved." }
git -C $upstream apply $patch
if ($LASTEXITCODE -ne 0) { throw "Adapter patch failed." }
Write-Host "ELRS 4.2.0-RC1 source ready at $upstream"
