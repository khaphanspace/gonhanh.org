# GoNhanh Windows Build Script (PowerShell)
# Usage: .\scripts\build-windows.ps1 [-Clean] [-Debug] [-Package] [-Arch x64|arm64]

param(
    [switch]$Clean,
    [switch]$Debug,
    [switch]$Package,
    [switch]$Run,
    [switch]$Help,
    # Target CPU. ARM64 is cross-compiled (needs the MSVC ARM64 build tools and the
    # aarch64-pc-windows-msvc Rust target) into its own build-arm64 / publish-arm64 folders.
    [ValidateSet("x64", "arm64")]
    [string]$Arch = "x64"
)

$ErrorActionPreference = "Stop"

if ($Help) {
    Write-Host "Usage: build-windows.ps1 [OPTIONS]"
    Write-Host ""
    Write-Host "Options:"
    Write-Host "  -Clean    Remove existing build artifacts before building"
    Write-Host "  -Debug    Build with debug console enabled"
    Write-Host "  -Package  Create ZIP package for distribution"
    Write-Host "  -Run      Kill running app and start new build after completion"
    Write-Host "  -Arch     x64 (default) or arm64"
    Write-Host "  -Help     Show this help message"
    exit 0
}

# Get project root - when run via Make, use current directory
# Use ProviderPath to strip PowerShell provider prefix on UNC paths
$ProjectRoot = (Get-Location).ProviderPath
if ((Split-Path -Leaf $ProjectRoot) -eq "scripts") {
    $ProjectRoot = Split-Path -Parent $ProjectRoot
}
# Validate project root has core/ folder
if (-not (Test-Path "$ProjectRoot\core")) {
    Write-Host "Error: Cannot find core/ folder in $ProjectRoot"
    Write-Host "Please run from project root: .\scripts\build-windows.ps1"
    exit 1
}

$WindowsDir = "$ProjectRoot\platforms\windows"
# x64 keeps the historical folder names; other targets get a suffix so their builds don't mix
$ArchSuffix = if ($Arch -eq "x64") { "" } else { "-$Arch" }
$BuildDir = "$WindowsDir\build$ArchSuffix"
$PublishDir = "$WindowsDir\publish$ArchSuffix"

# Clean build artifacts
if ($Clean) {
    Write-Host "Cleaning build artifacts..."

    # Kill running GoNhanh processes (x64 only: an ARM64 build cleans folders no running app uses)
    $proc = if ($Arch -eq "x64") { Get-Process -Name "gonhanh" -ErrorAction SilentlyContinue }
    if ($proc) {
        Write-Host "  Stopping gonhanh.exe..."
        Stop-Process -Name "gonhanh" -Force -ErrorAction SilentlyContinue
        Start-Sleep -Seconds 1
    }

    Remove-Item -Path $BuildDir -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item -Path $PublishDir -Recurse -Force -ErrorAction SilentlyContinue
    Write-Host "  Done"
    Write-Host ""
}

# Get version from git tag. The release workflow (tag push) uses that tag, prereleases included
# (v1.2.3-pre.1, like the macOS/Linux jobs); other builds use the latest stable tag.
if ($env:GITHUB_REF_TYPE -eq "tag" -and $env:GITHUB_REF_NAME -match '^v\d') {
    $GIT_TAG = $env:GITHUB_REF_NAME
} else {
    try {
        $GIT_TAG = git describe --tags --abbrev=0 --match "v*" --exclude "v*-pre*" 2>$null
        if (-not $GIT_TAG) { $GIT_TAG = "v0.0.0" }
    } catch {
        $GIT_TAG = "v0.0.0"
    }
}
$VERSION = $GIT_TAG -replace "^v", ""

Write-Host "Building GoNhanh for Windows"
Write-Host "Version: $VERSION"
Write-Host ""

# Check for CMake
$cmakePath = Get-Command cmake -ErrorAction SilentlyContinue
if (-not $cmakePath) {
    Write-Host "Error: CMake not found"
    Write-Host "Install from: https://cmake.org/download/"
    exit 1
}

# Mirror source to local drive if on UNC/network path (CMD cannot cd into UNC paths)
$IsNetworkDrive = $ProjectRoot -match "^\\\\|^//|^C:\\Mac\\Home"
if ($IsNetworkDrive) {
    $LocalRoot = "$env:LOCALAPPDATA\gonhanh-build"
    $LocalBuildDir = "$LocalRoot\build$ArchSuffix"
    Write-Host "Network drive detected, mirroring source to local..."
    Write-Host "  Local: $LocalRoot"
    Write-Host ""

    # Sync core/ and platforms/windows/ to local (only changed files)
    $mirrorDirs = @(
        @{ Src = "$ProjectRoot\core"; Dst = "$LocalRoot\core" },
        @{ Src = "$ProjectRoot\platforms\windows"; Dst = "$LocalRoot\platforms\windows" }
    )
    foreach ($d in $mirrorDirs) {
        if (-not (Test-Path $d.Dst)) {
            New-Item -ItemType Directory -Path $d.Dst -Force | Out-Null
        }
        robocopy $d.Src $d.Dst /MIR /NJH /NJS /NP /NFL /NDL /XD build publish .git target | Out-Null
    }

    $SourceDir = "$LocalRoot\platforms\windows"
} else {
    $LocalBuildDir = $BuildDir
    $SourceDir = $WindowsDir
}

# Configure CMake
Write-Host "[1/2] Configuring CMake..."
if (-not (Test-Path $LocalBuildDir)) {
    New-Item -ItemType Directory -Path $LocalBuildDir -Force | Out-Null
}

# Pick the newest installed Visual Studio (with C++ tools) that this CMake has a generator for.
# CMake older than 4.2 has no "Visual Studio 18 2026" generator, so fall back to VS 2022 then.
$VsGenerators = [ordered]@{ "18" = "Visual Studio 18 2026"; "17" = "Visual Studio 17 2022" }
$Generator = $null
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$installedMajors = @()
if (Test-Path $vswhere) {
    $installedMajors = & $vswhere -all -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationVersion |
        ForEach-Object { ($_ -split '\.')[0] } | Sort-Object -Unique
}
$cmakeHelp = (cmake --help) -join "`n"
foreach ($major in $VsGenerators.Keys) {
    $gen = $VsGenerators[$major]
    if ($installedMajors -contains $major -and $cmakeHelp.Contains($gen)) {
        $Generator = $gen
        break
    }
}
if (-not $Generator) {
    if ($installedMajors -contains "18") {
        Write-Host "Error: Visual Studio 2026 found, but this CMake has no '$($VsGenerators['18'])' generator."
        Write-Host "Update CMake to 4.2 or newer, or install Visual Studio 2022 with C++ build tools."
    } else {
        Write-Host "Error: Visual Studio 2022 or 2026 with C++ build tools not found"
    }
    exit 1
}
Write-Host "  Generator: $Generator"

# A build dir configured with another generator makes CMake fail ("Does not match the generator
# used previously"), e.g. after installing VS 2026. Drop the stale cache and reconfigure.
$cacheFile = "$LocalBuildDir\CMakeCache.txt"
if (Test-Path $cacheFile) {
    $cachedGenerator = Select-String -Path $cacheFile -Pattern '^CMAKE_GENERATOR:INTERNAL=(.*)$' |
        Select-Object -First 1 | ForEach-Object { $_.Matches[0].Groups[1].Value }
    if ($cachedGenerator -and $cachedGenerator -ne $Generator) {
        Write-Host "  Build dir was configured with '$cachedGenerator', reconfiguring"
        Remove-Item $cacheFile -Force
        Remove-Item "$LocalBuildDir\CMakeFiles" -Recurse -Force -ErrorAction SilentlyContinue
    }
}

$cmakeArgs = @(
    "-S", $SourceDir,
    "-B", $LocalBuildDir,
    "-G", $Generator,
    "-A", $(if ($Arch -eq "arm64") { "ARM64" } else { "x64" }),
    "-DGONHANH_VERSION=$VERSION"
)

if ($Debug) {
    $cmakeArgs += "-DENABLE_DEBUG_CONSOLE=ON"
}

cmake @cmakeArgs
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }

# Build
Write-Host "[2/2] Building..."
$buildType = if ($Debug) { "Debug" } else { "Release" }
cmake --build $LocalBuildDir --config $buildType
if ($LASTEXITCODE -ne 0) { throw "CMake build failed" }

# Copy to publish folder (kill running instance first to unlock file)
if (-not (Test-Path $PublishDir)) {
    New-Item -ItemType Directory -Path $PublishDir -Force | Out-Null
}

$ExeSource = "$LocalBuildDir\$buildType\gonhanh.exe"
if (Test-Path $ExeSource) {
    # Kill running GoNhanh before overwriting (x64: the build this machine runs; an ARM64
    # package built on x64 is never the running app)
    $procs = if ($Arch -eq "x64") { Get-Process -Name "gonhanh","GoNhanh" -ErrorAction SilentlyContinue }
    if ($procs) {
        $procs | Stop-Process -Force -ErrorAction SilentlyContinue
        Start-Sleep -Milliseconds 500
    }
    # Still in use (e.g. by another signed-in user's GoNhanh, which this session can't stop):
    # a running exe can be renamed, so move it aside. Copies set aside by earlier builds are
    # deleted here once they are free (GoNhanh itself only deletes what its updates renamed).
    Get-ChildItem $PublishDir -Filter "GoNhanh.exe.*.old" -ErrorAction SilentlyContinue |
        Remove-Item -Force -ErrorAction SilentlyContinue
    $target = "$PublishDir\GoNhanh.exe"
    if (Test-Path $target) {
        try { Remove-Item $target -Force -ErrorAction Stop }
        catch { Move-Item $target "$target.$(Get-Date -Format yyyyMMddHHmmss).old" -Force }
    }
    Copy-Item $ExeSource $target -Force
    # The package's guide (install, typing, update, uninstall, command line), next to GoNhanh.exe
    Copy-Item "$LocalBuildDir\$buildType\README.txt" "$PublishDir\README.txt" -Force
}

# Command line tool gonhanh.exe goes alone to publish\bin: add that folder to PATH.
# bin\ is recreated so files from older builds (gn.exe, README.txt) don't linger in the package.
$CliSource = "$LocalBuildDir\$buildType\bin"
if (Test-Path "$CliSource\gonhanh.exe") {
    Remove-Item "$PublishDir\bin" -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Path "$PublishDir\bin" -Force | Out-Null
    Copy-Item "$CliSource\gonhanh.exe" "$PublishDir\bin\" -Force
}

Write-Host ""
Write-Host "Build complete!"
Write-Host "Output: platforms/windows/publish$ArchSuffix/GoNhanh.exe ($Arch)"

# Create ZIP package only if -Package specified
if ($Package) {
    Write-Host ""
    Write-Host "Creating package..."
    $ZipName = "GoNhanh-$VERSION-win-$Arch.zip"
    $ZipPath = "$WindowsDir\$ZipName"
    Remove-Item $ZipPath -Force -ErrorAction SilentlyContinue

    if (Test-Path "$PublishDir\GoNhanh.exe") {
        $items = @("$PublishDir\GoNhanh.exe")
        if (Test-Path "$PublishDir\README.txt") { $items += "$PublishDir\README.txt" }
        if (Test-Path "$PublishDir\bin") { $items += "$PublishDir\bin" }
        Compress-Archive -Path $items -DestinationPath $ZipPath -Force
        Write-Host "Package: platforms/windows/$ZipName"
    }
}

# Run app after build if -Run specified
if ($Run) {
    Write-Host ""
    Write-Host "Restarting GoNhanh..."

    # Kill running process (try both case variations)
    $procs = Get-Process -Name "gonhanh","GoNhanh" -ErrorAction SilentlyContinue
    if ($procs) {
        Write-Host "  Stopping running instance..."
        $procs | Stop-Process -Force -ErrorAction SilentlyContinue
        Start-Sleep -Milliseconds 800
    }

    # Start new instance
    $ExePath = "$PublishDir\GoNhanh.exe"
    Write-Host "  Looking for: $ExePath"
    if (Test-Path $ExePath) {
        Write-Host "  Starting new instance..."
        Start-Process -FilePath $ExePath -WorkingDirectory $PublishDir
        Write-Host "  Done!"
    } else {
        Write-Host "  Error: GoNhanh.exe not found"
        Write-Host "  Checked path: $ExePath"
    }
}
