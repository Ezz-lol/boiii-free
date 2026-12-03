param(
    [string] $Task = "",
    [switch] $NoPause
)

$ErrorActionPreference = "Continue"
$ProgressPreference = "SilentlyContinue"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$Root = $PSScriptRoot
$Tools = Join-Path $Root ".tools"
$BuildDir = Join-Path $Root "build"

$PremakeVersion = "5.0.0"
$NinjaVersion = "1.13.2"
$MinClang = 23
$LlvmVersion = "23.1.6"

$script:Premake = $null
$script:Ninja = $null
$script:VsPath = $null
$script:VsMajor = 0
$script:ResultExe = $null
$script:ResultSolution = $null
$script:VsWhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"

function Write-Step([string] $Text) {
    Write-Host ""
    Write-Host " > " -ForegroundColor Yellow -NoNewline
    Write-Host $Text -ForegroundColor White
}

function Write-Ok([string] $Text) {
    Write-Host "   ok    " -ForegroundColor Green -NoNewline
    Write-Host $Text -ForegroundColor Gray
}

function Write-Info([string] $Text) {
    Write-Host "         $Text" -ForegroundColor DarkGray
}

function Write-Warn([string] $Text) {
    Write-Host "   warn  " -ForegroundColor Yellow -NoNewline
    Write-Host $Text -ForegroundColor Gray
}

function Stop-Build([string] $Text, [string[]] $Help = @()) {
    Write-Host ""
    Write-Host "   error " -ForegroundColor Red -NoNewline
    Write-Host $Text -ForegroundColor White
    foreach ($line in $Help) {
        Write-Host "         $line" -ForegroundColor Gray
    }
    throw "handled"
}

function Show-Banner {
    Clear-Host
    Write-Host ""
    $logo = @(
        "   ____   ___  ___ ___ ___ ",
        "  | __ ) / _ \|_ _|_ _|_ _|",
        "  |  _ \| | | || | | | | | ",
        "  | |_) | |_| || | | | | | ",
        "  |____/ \___/|___|___|___|"
    )
    $rgb = @(@(234, 88, 12), @(249, 115, 22), @(251, 146, 60), @(251, 176, 36), @(253, 224, 71))
    $fallback = @("DarkYellow", "DarkYellow", "Yellow", "Yellow", "Yellow")
    $vt = $Host.UI.SupportsVirtualTerminal -or $env:WT_SESSION
    for ($i = 0; $i -lt $logo.Count; $i++) {
        if ($vt) {
            $e = [char]27
            Write-Host ("$e[1;38;2;{0};{1};{2}m{3}$e[0m" -f $rgb[$i][0], $rgb[$i][1], $rgb[$i][2], $logo[$i])
        } else {
            Write-Host $logo[$i] -ForegroundColor $fallback[$i]
        }
    }
    Write-Host ""
    $branch = (git -C $Root rev-parse --abbrev-ref HEAD 2>$null)
    $commit = (git -C $Root rev-parse --short HEAD 2>$null)
    if ($branch) {
        Write-Host "  branch " -ForegroundColor DarkGray -NoNewline
        Write-Host $branch -ForegroundColor Gray -NoNewline
        Write-Host "  @ $commit" -ForegroundColor DarkGray
    }
}

function Get-SolutionFileName {
    if (Test-Path $script:VsWhere) {
        $version = & $script:VsWhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationVersion
        if ($version -and [int]($version.Split(".")[0]) -ge 18) { return "boiii.slnx" }
    }
    return "boiii.sln"
}

function Show-Menu {
    Write-Host ""
    $items = @(
        @("1", "Build Release", "ninja, recommended"),
        @("2", "Build Debug", "ninja"),
        @("3", "Build Release", "msbuild"),
        @("4", "Build Debug", "msbuild"),
        @("5", "Generate Visual Studio solution", "generate $(Get-SolutionFileName)"),
        @("6", "Update submodules only", ""),
        @("7", "Clean build output", ""),
        @("Q", "Quit", "")
    )
    foreach ($item in $items) {
        Write-Host "   [" -ForegroundColor DarkGray -NoNewline
        Write-Host $item[0] -ForegroundColor Yellow -NoNewline
        Write-Host "] " -ForegroundColor DarkGray -NoNewline
        Write-Host $item[1].PadRight(34) -ForegroundColor White -NoNewline
        Write-Host $item[2] -ForegroundColor DarkGray
    }
    Write-Host ""
    while ($true) {
        Write-Host "   choice: " -ForegroundColor Yellow -NoNewline
        $key = [Console]::ReadKey($true).KeyChar.ToString().ToLower()
        $map = @{ "1" = "release"; "2" = "debug"; "3" = "msbuild"; "4" = "msbuild-debug"; "5" = "vs"; "6" = "deps"; "7" = "clean"; "q" = "quit" }
        if ($map.ContainsKey($key)) {
            Write-Host $key.ToUpper()
            return $map[$key]
        }
        Write-Host "`r" -NoNewline
    }
}

function Get-Download([string] $Url, [string] $Name) {
    New-Item -ItemType Directory -Force $Tools -ErrorAction Stop | Out-Null
    $file = Join-Path $Tools $Name
    Write-Info "downloading $Url"
    $curl = Join-Path $env:SystemRoot "System32\curl.exe"
    if (Test-Path $curl) {
        & $curl -L --fail --retry 3 --progress-bar -o $file $Url
        if ($LASTEXITCODE -ne 0) {
            Remove-Item -Force $file -ErrorAction SilentlyContinue
            Stop-Build "Download failed: $Url" @("curl exit code $LASTEXITCODE. Check your internet connection and try again.")
        }
        return $file
    }
    try {
        Invoke-WebRequest -Uri $Url -OutFile $file -UseBasicParsing
    } catch {
        Remove-Item -Force $file -ErrorAction SilentlyContinue
        Stop-Build "Download failed: $Url" @($_.Exception.Message, "Check your internet connection and try again.")
    }
    return $file
}

function Expand-Tool([string] $Zip, [string] $Exe) {
    $temp = Join-Path $Tools "unpack"
    if (Test-Path $temp) { Remove-Item -Recurse -Force $temp }
    try {
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        [IO.Compression.ZipFile]::ExtractToDirectory($Zip, $temp)
    } catch {
        Stop-Build "Could not unpack $Zip" @($_.Exception.Message)
    }
    $found = Get-ChildItem -Path $temp -Recurse -Filter $Exe | Select-Object -First 1
    if (-not $found) { Stop-Build "$Exe was not found inside $Zip" }
    Move-Item -Force $found.FullName (Join-Path $Tools $Exe)
    Remove-Item -Recurse -Force $temp
    Remove-Item -Force $Zip
}

function Test-Git {
    Write-Step "Checking git"
    if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
        Stop-Build "Git is not installed or not in PATH." @("Install it from https://git-scm.com/downloads and reopen this window.")
    }
    if (-not (Test-Path (Join-Path $Root ".git"))) {
        Stop-Build "This folder is not a git clone." @(
            "Downloading the repository as a ZIP does not include the dependencies.",
            "Clone it instead:  git clone --recursive https://github.com/Ezz-lol/boiii-free.git"
        )
    }
    Write-Ok ((git --version) -replace "git version ", "git ")
}

function Update-Submodules {
    Write-Step "Fetching submodules"
    git -C $Root submodule sync --recursive | Out-Null
    for ($attempt = 1; $attempt -le 3; $attempt++) {
        $depth = @()
        if ($attempt -eq 1) { $depth = @("--depth", "1") }
        git -C $Root -c core.longpaths=true submodule update --init --recursive --jobs 8 @depth
        $updateCode = $LASTEXITCODE
        $missing = @(git -C $Root submodule status --recursive | Where-Object { $_ -match "^-" })
        if ($updateCode -eq 0 -and $missing.Count -eq 0) {
            break
        }
        if ($attempt -eq 3) {
            Stop-Build "Some submodules could not be downloaded." ($missing | ForEach-Object { $_.Trim() })
        }
        Write-Warn "retrying ($attempt/3)"
    }
    $count = @(git -C $Root submodule status --recursive).Count
    Write-Ok "$count submodules ready"
}

function Import-VsEnvironment {
    $vcvars = Join-Path $script:VsPath "VC\Auxiliary\Build\vcvars64.bat"
    if (-not (Test-Path $vcvars)) {
        Stop-Build "vcvars64.bat was not found in $($script:VsPath)" @("Repair Visual Studio or reinstall the C++ workload.")
    }
    $output = cmd.exe /d /c "`"$vcvars`" >nul 2>&1 && set"
    if ($LASTEXITCODE -ne 0) { Stop-Build "Loading the Visual Studio environment failed." }
    foreach ($line in $output) {
        if ($line -match "^([^=]+)=(.*)$") {
            Set-Item -Path "env:$($Matches[1])" -Value $Matches[2]
        }
    }
    if (-not $env:INCLUDE -or -not $env:WindowsSdkDir) {
        Stop-Build "The Windows SDK was not found." @("Add a Windows 10 or 11 SDK in the Visual Studio Installer (Individual components).")
    }
    Write-Ok "MSVC $env:VCToolsVersion, Windows SDK $($env:WindowsSDKVersion.TrimEnd('\'))"
}

function Find-VisualStudio {
    Write-Step "Looking for Visual Studio"
    if (Test-Path $script:VsWhere) {
        $info = & $script:VsWhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format json | ConvertFrom-Json
        if ($info) {
            $script:VsPath = $info[0].installationPath
            $script:VsMajor = [int]($info[0].installationVersion.Split(".")[0])
            Write-Ok "$($info[0].displayName)"
            Import-VsEnvironment
            return
        }
    }
    Stop-Build "Visual Studio with C++ tools was not found." @(
        "Install Visual Studio 2022 or newer (Community is free) from https://visualstudio.microsoft.com/downloads/",
        "and select the 'Desktop development with C++' workload."
    )
}

function Find-Premake {
    Write-Step "Looking for premake"
    $local = Join-Path $Tools "premake5.exe"
    $onPath = Get-Command premake5 -ErrorAction SilentlyContinue
    if (Test-Path $local) {
        $script:Premake = $local
    } elseif ($onPath) {
        $script:Premake = $onPath.Source
    } else {
        $zip = Get-Download "https://github.com/premake/premake-core/releases/download/v$PremakeVersion/premake-$PremakeVersion-windows.zip" "premake.zip"
        Expand-Tool $zip "premake5.exe"
        $script:Premake = $local
    }
    Write-Ok ((& $script:Premake --version) | Where-Object { $_ -match "premake" } | Select-Object -Last 1)
}

function Find-Ninja {
    Write-Step "Looking for ninja"
    $local = Join-Path $Tools "ninja.exe"
    $onPath = Get-Command ninja -ErrorAction SilentlyContinue
    $bundled = $null
    if ($script:VsPath) {
        $bundled = Get-ChildItem -Path (Join-Path $script:VsPath "Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja") -Filter ninja.exe -ErrorAction SilentlyContinue | Select-Object -First 1
    }
    if ($onPath) {
        $script:Ninja = $onPath.Source
    } elseif ($bundled) {
        $script:Ninja = $bundled.FullName
    } elseif (Test-Path $local) {
        $script:Ninja = $local
    } else {
        $zip = Get-Download "https://github.com/ninja-build/ninja/releases/download/v$NinjaVersion/ninja-win.zip" "ninja.zip"
        Expand-Tool $zip "ninja.exe"
        $script:Ninja = $local
    }
    Write-Ok "ninja $(& $script:Ninja --version)"
}

function Get-ClangMajor([string] $Dir) {
    $clang = Join-Path $Dir "clang.exe"
    if (-not (Test-Path $clang)) { return 0 }
    $line = (& $clang --version 2>$null | Select-Object -First 1)
    if ($line -match "version (\d+)\.") { return [int]$Matches[1] }
    return 0
}

function Find-Llvm {
    Write-Step "Looking for LLVM $MinClang+"
    $candidates = @()
    $onPath = Get-Command clang -ErrorAction SilentlyContinue
    if ($onPath) { $candidates += Split-Path $onPath.Source }
    if ($env:LLVM_PATH) { $candidates += (Join-Path $env:LLVM_PATH "bin") }
    $candidates += (Join-Path $env:ProgramFiles "LLVM\bin")
    $candidates += (Join-Path $Tools "llvm\bin")

    $best = $null
    $bestMajor = 0
    foreach ($dir in ($candidates | Select-Object -Unique)) {
        if (-not (Test-Path (Join-Path $dir "llvm-windres.exe"))) { continue }
        $major = Get-ClangMajor $dir
        if ($major -gt $bestMajor) {
            $best = $dir
            $bestMajor = $major
        }
    }

    if ($bestMajor -ge $MinClang) {
        $env:PATH = "$best;$env:PATH"
        Write-Ok "clang $bestMajor  ($best)"
        return
    }

    if ($best) {
        Write-Info "skipping clang $bestMajor at $best, this project needs $MinClang or newer"
    }
    Install-Llvm
    $dir = Join-Path $Tools "llvm\bin"
    $major = Get-ClangMajor $dir
    if ($major -lt $MinClang) { Stop-Build "The downloaded LLVM did not work." }
    $env:PATH = "$dir;$env:PATH"
    Write-Ok "clang $major  ($dir)"
}

function Confirm-Choice([string] $Question) {
    if ([Console]::IsInputRedirected) { return $false }
    Write-Host ""
    Write-Host "   $Question [Y/n] " -ForegroundColor Yellow -NoNewline
    $answer = Read-Host
    return ($answer -eq "" -or $answer -match "^[yY]")
}

function Test-VsComponent([string] $Component) {
    $paths = & $script:VsWhere -all -products * -requires $Component -property installationPath
    return [bool]($paths | Where-Object { $_ -eq $script:VsPath })
}

function Get-Solution {
    foreach ($name in @("boiii.slnx", "boiii.sln")) {
        $file = Join-Path $BuildDir $name
        if (Test-Path $file) { return $file }
    }
    Stop-Build "No Visual Studio solution was generated in build\"
}

function Test-ClangToolset {
    Write-Step "Checking Visual Studio clang toolset"
    $component = "Microsoft.VisualStudio.Component.VC.Llvm.ClangToolset"
    if (Test-VsComponent $component) {
        Write-Ok "C++ Clang tools installed"
        return
    }
    Write-Warn "the 'C++ Clang tools for Windows' component is missing"
    $installer = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\setup.exe"
    if ((Test-Path $installer) -and (Confirm-Choice "Add it with the Visual Studio Installer now?")) {
        Write-Info "close Visual Studio first, the installer needs it closed"
        $installArgs = @("modify", "--installPath", "`"$($script:VsPath)`"",
            "--add", "Microsoft.VisualStudio.Component.VC.Llvm.Clang",
            "--add", $component, "--passive", "--norestart")
        $process = Start-Process -FilePath $installer -ArgumentList $installArgs -Verb RunAs -Wait -PassThru
        if (Test-VsComponent $component) {
            Write-Ok "C++ Clang tools installed"
            return
        }
        Stop-Build "The component was not installed (installer exit code $($process.ExitCode))."
    }
    Stop-Build "MSBuild needs the 'C++ Clang tools for Windows' component." @(
        "Open the Visual Studio Installer, click Modify, and tick it under 'Desktop development with C++'.",
        "Or use the Ninja build instead, which does not need it."
    )
}

function Install-Llvm {
    $name = "clang+llvm-$LlvmVersion-x86_64-pc-windows-msvc"
    $archive = Get-Download "https://github.com/llvm/llvm-project/releases/download/llvmorg-$LlvmVersion/$name.tar.xz" "llvm.tar.xz"
    $target = Join-Path $Tools "llvm"
    $unpack = Join-Path $Tools "llvm-unpack"
    foreach ($dir in @($target, $unpack)) {
        if (Test-Path $dir) { Remove-Item -Recurse -Force $dir -ErrorAction SilentlyContinue }
    }
    if (Test-Path $target) {
        Stop-Build "Could not replace $target" @("Close anything using it (a running build or terminal) and try again.")
    }
    New-Item -ItemType Directory -Force $unpack | Out-Null
    $members = @("clang", "clang++", "clang-cl", "lld", "lld-link", "llvm-ar", "llvm-lib", "llvm-rc", "llvm-windres") |
        ForEach-Object { "$name/bin/$_.exe" }
    $members += @("$name/bin/LTO.dll", "$name/lib/clang")
    Write-Info "unpacking LLVM, this takes a few minutes"
    & "$env:SystemRoot\System32\tar.exe" -xf $archive -C $unpack --strip-components=1 @members
    $code = $LASTEXITCODE
    Remove-Item -Force $archive -ErrorAction SilentlyContinue
    if ($code -ne 0) {
        Remove-Item -Recurse -Force $unpack -ErrorAction SilentlyContinue
        Stop-Build "Unpacking LLVM failed." @(
            "Your Windows tar may be too old to read .tar.xz files.",
            "Install LLVM $MinClang+ yourself from https://github.com/llvm/llvm-project/releases and run the build again."
        )
    }
    Rename-Item -Path $unpack -NewName "llvm"
}

function Get-VsAction {
    if ($script:VsMajor -ge 18) { return "vs2026" }
    return "vs2022"
}

function Invoke-Premake([string] $Action) {
    Write-Step "Generating project files ($Action)"
    Push-Location $Root
    try {
        & $script:Premake $Action
        if ($LASTEXITCODE -ne 0) { Stop-Build "premake failed (exit code $LASTEXITCODE)." }
    } finally {
        Pop-Location
    }
    Write-Ok "project files written to build\"
}

function Write-VsProps {
    $clang = (Get-Command clang).Source
    $llvm = Split-Path (Split-Path $clang -Parent) -Parent
    $major = Get-ClangMajor (Split-Path $clang -Parent)
    $props = @"
<Project>
  <PropertyGroup>
    <LLVMInstallDir>$llvm</LLVMInstallDir>
    <LLVMToolsVersion>$major</LLVMToolsVersion>
  </PropertyGroup>
  <Target Name="CheckBoiiiLlvm" BeforeTargets="PrepareForBuild" Condition="!Exists('$llvm\bin\clang-cl.exe') Or !Exists('$llvm\lib\clang\$major')">
    <Error Text="LLVM $major is no longer at $llvm. Run build.bat and pick 'Generate Visual Studio solution' again, then reload the solution." />
  </Target>
</Project>
"@
    Set-Content -Path (Join-Path $BuildDir "Directory.Build.props") -Value $props -Encoding UTF8
    Write-Ok "Visual Studio will use clang $major from $llvm"
}

function Show-Result([string] $Config) {
    $exe = Join-Path $BuildDir "bin\x64\$Config\boiii.exe"
    if (-not (Test-Path $exe)) {
        Stop-Build "Build finished but boiii.exe was not found at $exe"
    }
    $size = "{0:N1} MB" -f ((Get-Item $exe).Length / 1MB)
    Write-Host ""
    Write-Host "   Build succeeded" -ForegroundColor Green
    Write-Host "   $exe" -ForegroundColor White -NoNewline
    Write-Host "  ($size)" -ForegroundColor DarkGray
    $script:ResultExe = $exe
}

function Invoke-NinjaBuild([string] $Config) {
    Test-Git
    Update-Submodules
    Find-VisualStudio
    Find-Llvm
    Find-Premake
    Find-Ninja
    Invoke-Premake "ninja"
    Write-Step "Compiling $Config"
    Write-LinkNote $Config
    & $script:Ninja -C $BuildDir "$($Config)_x64"
    if ($LASTEXITCODE -ne 0) {
        Stop-Build "Compilation failed." @(
            "Scroll up to the first 'error:' line to see what went wrong.",
            "If a submodule looks broken, pick 'Update submodules only' and try again."
        )
    }
    Show-Result $Config
}

function Write-LinkNote([string] $Config) {
    if ($Config -eq "Release") {
        Write-Info "the last step links boiii.exe with full LTO and shows no progress, give it a few minutes"
    }
}

function Invoke-MsBuild([string] $Config) {
    Test-Git
    Update-Submodules
    Find-VisualStudio
    Test-ClangToolset
    Find-Llvm
    Find-Premake
    $action = Get-VsAction
    Invoke-Premake $action
    Write-VsProps
    $msbuild = Get-ChildItem -Path (Join-Path $script:VsPath "MSBuild") -Recurse -Filter MSBuild.exe -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -match "\\amd64\\" } | Select-Object -First 1
    if (-not $msbuild) {
        $msbuild = Get-ChildItem -Path (Join-Path $script:VsPath "MSBuild") -Recurse -Filter MSBuild.exe -ErrorAction SilentlyContinue | Select-Object -First 1
    }
    if (-not $msbuild) { Stop-Build "MSBuild.exe was not found in $($script:VsPath)" }
    Write-Step "Compiling $Config with MSBuild"
    Write-LinkNote $Config
    & $msbuild.FullName (Get-Solution) /m /v:minimal /nologo `
        "/p:Configuration=$Config" /p:Platform=x64
    if ($LASTEXITCODE -ne 0) {
        Stop-Build "Compilation failed." @("Scroll up to the first 'error' line to see what went wrong.")
    }
    Show-Result $Config
}

function Invoke-VsGenerate {
    Test-Git
    Update-Submodules
    Find-VisualStudio
    Test-ClangToolset
    Find-Llvm
    Find-Premake
    Invoke-Premake (Get-VsAction)
    Write-VsProps
    Write-Host ""
    Write-Host "   Solution ready: " -ForegroundColor Green -NoNewline
    $script:ResultSolution = Get-Solution
    Write-Host $script:ResultSolution -ForegroundColor White
    Write-Info "open it, pick Release | x64 and build"
}

function Invoke-Clean {
    Write-Step "Cleaning build output"
    if (Test-Path $BuildDir) {
        Remove-Item -Recurse -Force $BuildDir -ErrorAction Stop
        Write-Ok "removed build\"
    } else {
        Write-Ok "nothing to clean"
    }
}

$interactive = $Task -eq ""
$exitCode = 0
$timer = [Diagnostics.Stopwatch]::StartNew()

try {
    if ($interactive) {
        Show-Banner
        $Task = Show-Menu
        if ($Task -eq "quit") { exit 0 }
    }
    switch ($Task) {
        "release" { Invoke-NinjaBuild "Release" }
        "debug" { Invoke-NinjaBuild "Debug" }
        "msbuild" { Invoke-MsBuild "Release" }
        "msbuild-debug" { Invoke-MsBuild "Debug" }
        "vs" { Invoke-VsGenerate }
        "deps" { Test-Git; Update-Submodules }
        "clean" { Invoke-Clean }
        default {
            Stop-Build "Unknown option '$Task'." @("Use: release, debug, msbuild, msbuild-debug, vs, deps or clean. Run without options for the menu.")
        }
    }
    $elapsed = $timer.Elapsed
    Write-Host ""
    Write-Host ("   done in {0}m {1:00}s" -f [int][Math]::Floor($elapsed.TotalMinutes), $elapsed.Seconds) -ForegroundColor DarkGray
} catch {
    if ($_.Exception.Message -ne "handled") {
        Write-Host ""
        Write-Host "   error " -ForegroundColor Red -NoNewline
        Write-Host $_.Exception.Message -ForegroundColor White
    }
    Write-Host ""
    Write-Host "   Build failed" -ForegroundColor Red
    $exitCode = 1
}

if ($interactive -and -not $NoPause) {
    Write-Host ""
    $result = if ($script:ResultExe) { $script:ResultExe } else { $script:ResultSolution }
    if ($exitCode -eq 0 -and $result) {
        $choices = @(@("O", "open folder"))
        if ($script:ResultSolution) { $choices += , @("V", "open in Visual Studio") }
        $choices += , @("any other key", "close")
        Write-Host "  " -NoNewline
        foreach ($choice in $choices) {
            Write-Host " [" -ForegroundColor DarkGray -NoNewline
            Write-Host $choice[0] -ForegroundColor Yellow -NoNewline
            Write-Host "] $($choice[1])  " -ForegroundColor DarkGray -NoNewline
        }
        Write-Host ""
        $key = [Console]::ReadKey($true).KeyChar.ToString().ToLower()
        if ($key -eq "o") {
            Start-Process explorer.exe -ArgumentList "/select,`"$result`""
        } elseif ($key -eq "v" -and $script:ResultSolution) {
            $devenv = Join-Path $script:VsPath "Common7\IDE\devenv.exe"
            if (Test-Path $devenv) {
                Start-Process -FilePath $devenv -ArgumentList "`"$($script:ResultSolution)`""
            } else {
                Start-Process -FilePath $script:ResultSolution
            }
        }
    } else {
        Write-Host "   press any key to close" -ForegroundColor DarkGray
        [Console]::ReadKey($true) | Out-Null
    }
}
exit $exitCode
