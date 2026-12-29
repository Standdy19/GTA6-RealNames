# Build & Test Script for GTA6-RealNames (VISE C++20 Native Plugin)
# Author: Standdy19 | License: MIT
# Requires: MinGW-w64 x86_64 g++ (C++20) on PATH

param(
    [ValidateSet("All", "EN", "ZH")]
    [string]$Edition = "All",
    [switch]$SkipTests
)

$ErrorActionPreference = "Stop"
$Root = $PSScriptRoot
$BuildDir = Join-Path $Root "build"

if (-not (Get-Command g++ -ErrorAction SilentlyContinue)) {
    throw "MinGW-w64 x86_64 g++ not found on PATH."
}

$CommonFlags = @(
    "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
    "-shared", "-static", "-static-libgcc", "-static-libstdc++", "-s"
)

function Build-Edition([string]$Lang) {
    $OutDir = Join-Path $BuildDir "$Lang\plugins"
    New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
    $OutAsi = Join-Path $OutDir "real_names.asi"
    $SrcCpp = Join-Path $Root "src\real_names.cpp"

    $LangArgs = @()
    if ($Lang -eq "EN") {
        $LangArgs += "-DREAL_NAMES_LANG_EN=1"
    }

    Write-Host "Building $Lang edition -> $OutAsi"
    & g++ @CommonFlags @LangArgs $SrcCpp -o $OutAsi -lkernel32 -luser32
    if ($LASTEXITCODE -ne 0) { throw "Compilation failed for $Lang edition." }

    $Hash = (Get-FileHash -Algorithm SHA256 $OutAsi).Hash
    $Size = (Get-Item $OutAsi).Length
    Write-Host "  OK: $Size bytes | SHA-256: $Hash"

    if (-not $SkipTests) {
        $TestExe = Join-Path $BuildDir "test_real_names_$($Lang.ToLower()).exe"
        $TestCpp = Join-Path $Root "tests\test_real_names.cpp"
        & g++ -std=c++20 -O2 -Wall -Wextra -Werror @LangArgs $TestCpp -o $TestExe -lkernel32
        if ($LASTEXITCODE -ne 0) { throw "Test harness build failed for $Lang." }
        & $TestExe $OutAsi
        if ($LASTEXITCODE -ne 0) { throw "End-to-end tests failed for $Lang." }
    }
}

if ($Edition -eq "All" -or $Edition -eq "EN") { Build-Edition "EN" }
if ($Edition -eq "All" -or $Edition -eq "ZH") { Build-Edition "ZH" }

Write-Host "`nDone."
