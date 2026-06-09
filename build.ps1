param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release"
)

$ErrorActionPreference = "Stop"
$projectRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$msbuildCandidates = @(
    "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\MSBuild\Current\Bin\amd64\MSBuild.exe",
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\amd64\MSBuild.exe"
)
$msbuild = $msbuildCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $msbuild) {
    throw "MSBuild with the Visual C++ toolset was not found."
}

& $msbuild "$projectRoot\EdgeGestureCore.sln" `
    /m `
    /t:Build `
    /p:Configuration=$Configuration `
    /p:Platform=x64

if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

Copy-Item "$projectRoot\edge-gestures.json" `
    "$projectRoot\bin\$Configuration\edge-gestures.json" -Force
