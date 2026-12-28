param(
    [Parameter(Mandatory=$true)][string]$BuildDir,
    [Parameter(Mandatory=$true)][string]$OutZip,
    [string]$QtRootDir = ""
)

$ErrorActionPreference = "Stop"

if ([string]::IsNullOrWhiteSpace($QtRootDir)) {
    if ($env:QT_ROOT_DIR) { $QtRootDir = $env:QT_ROOT_DIR }
    elseif ($env:Qt6_DIR) { $QtRootDir = $env:Qt6_DIR }
}

$ExeCandidates = @(
    (Join-Path $BuildDir "tailremote-qt.exe"),
    (Join-Path $BuildDir "Release\tailremote-qt.exe")
)
$ExePath = $ExeCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $ExePath) {
    throw "Could not find tailremote-qt.exe under $BuildDir"
}

$WorkDir = Join-Path $env:RUNNER_TEMP ("trqt-win-x64-" + [guid]::NewGuid().ToString("N"))
$DistDir = Join-Path $WorkDir "TailRemote-Qt-Windows-x64"
New-Item -ItemType Directory -Force -Path $DistDir | Out-Null

Copy-Item $ExePath (Join-Path $DistDir "tailremote-qt.exe") -Force
$RepoRoot = Resolve-Path (Join-Path $PSScriptRoot "..\..")
Copy-Item (Join-Path $RepoRoot "README.md") (Join-Path $DistDir "README.md") -Force
Copy-Item (Join-Path $RepoRoot "LICENSE") (Join-Path $DistDir "LICENSE") -Force

$WinDeployQtCmd = Get-Command windeployqt.exe -ErrorAction SilentlyContinue
if ($WinDeployQtCmd) {
    $WinDeployQt = $WinDeployQtCmd.Source
} else {
    $WinDeployQt = Join-Path $QtRootDir "bin\windeployqt.exe"
}
if (-not (Test-Path $WinDeployQt)) {
    throw "windeployqt.exe not found in PATH or at $WinDeployQt"
}

& $WinDeployQt --release --compiler-runtime --no-opengl-sw --dir $DistDir (Join-Path $DistDir "tailremote-qt.exe")
if ($LASTEXITCODE -ne 0) {
    throw "windeployqt failed with exit code $LASTEXITCODE"
}

# Bundle MSVC runtime DLLs if VCToolsRedistDir is set so clean Windows 11 systems need no separate redist install
if ($env:VCToolsRedistDir) {
    $CrtDirs = Get-ChildItem -Path $env:VCToolsRedistDir -Recurse -Directory -Filter "Microsoft.VC*.CRT" -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -match "\\x64\\" }
    foreach ($dir in $CrtDirs) {
        Get-ChildItem -Path $dir.FullName -Filter "*.dll" | ForEach-Object {
            Copy-Item $_.FullName $DistDir -Force
        }
    }
}

# Double-check QtWebEngineProcess.exe and resources are present
if (-not (Test-Path (Join-Path $DistDir "QtWebEngineProcess.exe"))) {
    $ProcSrc = Join-Path $QtRootDir "bin\QtWebEngineProcess.exe"
    if (Test-Path $ProcSrc) { Copy-Item $ProcSrc $DistDir -Force }
}

$OutParent = Split-Path -Parent $OutZip
New-Item -ItemType Directory -Force -Path $OutParent | Out-Null
if (Test-Path $OutZip) { Remove-Item $OutZip -Force }
Compress-Archive -Path "$DistDir\*" -DestinationPath $OutZip -CompressionLevel Optimal
Remove-Item -Recurse -Force $WorkDir
Write-Host "Created $OutZip"
