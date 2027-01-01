<#
.SYNOPSIS
    Installs QuantaHaba on Windows (per user, no administrator rights needed).

.DESCRIPTION
    Installs the C++ Haba Editor (gui_editor.exe, the default editor), the habab-tool /
    haba-converter command-line tools and the shared translation catalogs. The Python/Tk editor
    is optional: pass -WithPython to also install it (with its own virtual environment, needs
    Python 3.8+ with Tk). Adds Start-menu shortcuts and associates .haba/.habad/.habab files with the
    C++ editor for the current user. Re-running upgrades in place.

    The binaries come from an existing build (src\c\build-win from `make build-win`, or a native
    CMake build). If none is found and CMake is available, the script builds them.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts\install.ps1
.EXAMPLE
    scripts\install.cmd -AddToPath
.EXAMPLE
    scripts\install.cmd -WithPython
.EXAMPLE
    scripts\install.cmd -Uninstall
#>
[CmdletBinding()]
param(
    [string]$Prefix,                 # default: %LOCALAPPDATA%\Programs\QuantaHaba
    [string]$BuildDir,               # folder containing gui_editor.exe etc.
    [switch]$NoBuild,                # never build; fail if no binaries are found
    [switch]$WithPython,             # also install the Python editor (haba-editor-py.cmd)
    [string]$Python,                 # python.exe for -WithPython (default: py -3, then python)
    [switch]$NoShortcuts,
    [switch]$NoFileAssociations,
    [switch]$AddToPath,              # add <Prefix>\bin to the user PATH
    [switch]$Uninstall,
    [switch]$DryRun,                 # print the plan, change nothing (also works on Linux/macOS pwsh)
    [switch]$Yes                     # no confirmation prompts
)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

$AppName    = 'Haba Editor'
$MarkerName = 'quanta-haba-install.json'
$RepoRoot   = Split-Path -Parent $PSScriptRoot
$Requirements = @('numpy', 'requests', 'requests-oauthlib', 'keyring')  # src\p\pyproject.toml (Run Script uses Node.js if installed)

function Test-IsWindows {
    if ($PSVersionTable.PSEdition -eq 'Desktop') { return $true }   # Windows PowerShell 5.x
    return [bool](Get-Variable -Name IsWindows -ValueOnly -ErrorAction SilentlyContinue)
}

# ------------------------------------------------------------------ output helpers
function Write-Step([string]$Text) { Write-Host "==> $Text" -ForegroundColor Green }
function Write-Info([string]$Text) { Write-Host "    $Text" }
function Write-Warn2([string]$Text) { Write-Host "warning: $Text" -ForegroundColor Yellow }

function Invoke-Action([string]$Description, [scriptblock]$Action) {
    if ($script:DryRunMode) { Write-Info "[dry-run] $Description"; return }
    & $Action
}

function Confirm-Action([string]$Question) {
    if ($script:AssumeYes) { return $true }
    $answer = Read-Host "$Question [y/N]"
    return ($answer -match '^(y|yes)$')
}

# ------------------------------------------------------------------ locations
function Get-DefaultPrefix {
    $base = $env:LOCALAPPDATA
    if (-not $base) { $base = Join-Path $HOME 'AppData/Local' }
    return (Join-Path (Join-Path $base 'Programs') 'QuantaHaba')
}

function Get-StartMenuDir {
    $base = $env:APPDATA
    if (-not $base) { $base = Join-Path $HOME 'AppData/Roaming' }
    return (Join-Path $base 'Microsoft\Windows\Start Menu\Programs\QuantaHaba')
}

# Finds a folder with the Windows binaries. Returns $null when there is none.
function Find-Payload([string]$Preferred) {
    $candidates = @()
    if ($Preferred) { $candidates += $Preferred }
    $c = Join-Path $RepoRoot 'src/c'
    $candidates += @(
        (Join-Path $c 'build-win'),
        (Join-Path $c 'build-native/Release'), (Join-Path $c 'build-native'),
        (Join-Path $c 'build/Release'), (Join-Path $c 'build')
    )
    foreach ($dir in $candidates) {
        if (-not (Test-Path -LiteralPath (Join-Path $dir 'gui_editor.exe'))) { continue }
        $dll = $null
        foreach ($name in @('libhabagfx.dll', 'habagfx.dll')) {
            if (Test-Path -LiteralPath (Join-Path $dir $name)) { $dll = $name; break }
        }
        $tools = (Test-Path -LiteralPath (Join-Path $dir 'habab-tool.exe')) -and
                 (Test-Path -LiteralPath (Join-Path $dir 'haba-converter.exe'))
        if ($dll -and $tools) {
            return [pscustomobject]@{ Dir = (Resolve-Path -LiteralPath $dir).Path; Dll = $dll }
        }
    }
    return $null
}

function Invoke-NativeBuild {
    $cmake = Get-Command cmake -ErrorAction SilentlyContinue
    if (-not $cmake) {
        throw "No built binaries found and CMake is not installed. Install CMake and Visual Studio (Desktop C++) or MinGW-w64, or build with 'make build-win' and pass -BuildDir."
    }
    $build = Join-Path $RepoRoot 'src/c/build-native'
    Write-Step "Building with CMake ($build)"
    Invoke-Action "cmake -S src/c -B $build" {
        & cmake -S (Join-Path $RepoRoot 'src/c') -B $build -DCMAKE_BUILD_TYPE=Release
        if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed' }
    }
    Invoke-Action "cmake --build $build --config Release" {
        & cmake --build $build --config Release --target gui_editor habab-tool haba-converter habagfx
        if ($LASTEXITCODE -ne 0) { throw 'CMake build failed' }
        # Only there when a quanta_tissu checkout was found; the editor also works without it.
        if (Select-String -LiteralPath (Join-Path $build 'CMakeCache.txt') -Pattern '^HABA_TISSDB:BOOL=ON' -Quiet) {
            & cmake --build $build --config Release --target tissdb
            if ($LASTEXITCODE -ne 0) { Write-Warn2 'TissDB could not be built; the editor will ask where to install it from.' }
        }
    }
}

# Returns the full path of a Python 3.8+ interpreter that has tkinter, or $null.
function Find-Python([string]$Requested) {
    $attempts = @()
    if ($Requested) { $attempts += , @($Requested) }
    $attempts += , @('py', '-3')
    $attempts += , @('python')
    $attempts += , @('python3')
    $probe = 'import sys, tkinter, venv; assert sys.version_info >= (3, 8); print(sys.executable)'
    foreach ($cmd in $attempts) {
        if (-not (Get-Command $cmd[0] -ErrorAction SilentlyContinue)) { continue }
        try {
            $extra = @()
            if ($cmd.Count -gt 1) { $extra += $cmd[1..($cmd.Count - 1)] }
            $out = & $cmd[0] @extra -c $probe 2>$null
            if ($LASTEXITCODE -eq 0 -and $out) { return ($out | Select-Object -Last 1).Trim() }
        } catch { }
    }
    return $null
}

# ------------------------------------------------------------------ install steps
function Install-Files($Payload, [string]$Root) {
    $bin = Join-Path $Root 'bin'
    Write-Step "Installing the C++ editor and tools to $bin"
    Invoke-Action "create $bin" { New-Item -ItemType Directory -Force -Path $bin | Out-Null }
    foreach ($name in @('gui_editor.exe', 'habab-tool.exe', 'haba-converter.exe', $Payload.Dll)) {
        $src = Join-Path $Payload.Dir $name
        Invoke-Action "copy $name" { Copy-Item -LiteralPath $src -Destination $bin -Force }
    }
    # gui_editor.exe reads the shared translation catalogs from .\locales
    $locales = Join-Path $RepoRoot 'src/p/locales'
    Invoke-Action "copy locales -> $bin\locales" {
        $dst = Join-Path $bin 'locales'
        if (Test-Path -LiteralPath $dst) { Remove-Item -LiteralPath $dst -Recurse -Force }
        Copy-Item -LiteralPath $locales -Destination $dst -Recurse -Force
    }
    # ...and the help topics from .\help
    $help = Join-Path $RepoRoot 'src/p/help'
    Invoke-Action "copy help -> $bin\help" {
        $dst = Join-Path $bin 'help'
        if (Test-Path -LiteralPath $dst) { Remove-Item -LiteralPath $dst -Recurse -Force }
        Copy-Item -LiteralPath $help -Destination $dst -Recurse -Force
    }
    # TissDB, where the context editor keeps its pages: built with the editor if a quanta_tissu checkout
    # was found. Otherwise the editor asks where to install it from.
    $tissdb = Join-Path $Payload.Dir 'tissdb.exe'
    if (Test-Path -LiteralPath $tissdb) {
        Invoke-Action "copy tissdb.exe" { Copy-Item -LiteralPath $tissdb -Destination $bin -Force }
    } else {
        Write-Info 'TissDB is not part of this build; the editor will ask where to install it from (building it needs g++ from MinGW-w64).'
    }
    Invoke-Action "copy demo.haba" { Copy-Item -LiteralPath (Join-Path $RepoRoot 'demo.haba') -Destination $Root -Force }
    Invoke-Action "write $MarkerName" {
        $info = [ordered]@{ app = 'QuantaHaba'; version = '1.0.0'; installed = (Get-Date).ToString('s'); source = $RepoRoot }
        $info | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $Root $MarkerName) -Encoding UTF8
    }
}

function Install-PythonEditor([string]$Root, [string]$PythonExe, [string]$Dll) {
    $pyRoot = Join-Path $Root 'python'
    $app = Join-Path $pyRoot 'app'
    $venv = Join-Path $pyRoot 'venv'
    Write-Step "Installing the Python editor ($PythonExe)"
    Invoke-Action "copy src\p -> $app (without tests)" {
        if (Test-Path -LiteralPath $app) { Remove-Item -LiteralPath $app -Recurse -Force }
        New-Item -ItemType Directory -Force -Path $app | Out-Null
        $srcRoot = (Resolve-Path -LiteralPath (Join-Path $RepoRoot 'src/p')).Path
        Get-ChildItem -LiteralPath $srcRoot -Recurse -File | Where-Object {
            $_.FullName -notmatch '[\\/]__pycache__[\\/]' -and $_.Name -notlike 'test_*.py' -and $_.Extension -ne '.pyc'
        } | ForEach-Object {
            $rel = $_.FullName.Substring($srcRoot.Length).TrimStart('\', '/')
            $dst = Join-Path $app $rel
            New-Item -ItemType Directory -Force -Path (Split-Path -Parent $dst) | Out-Null
            Copy-Item -LiteralPath $_.FullName -Destination $dst -Force
        }
        # habagfx.py loads the engine from its own folder.
        Copy-Item -LiteralPath (Join-Path (Join-Path $Root 'bin') $Dll) -Destination $app -Force
    }
    Invoke-Action "create virtual environment $venv" {
        if (Test-Path -LiteralPath $venv) { Remove-Item -LiteralPath $venv -Recurse -Force }
        & $PythonExe -m venv $venv
        if ($LASTEXITCODE -ne 0) { throw 'creating the virtual environment failed' }
    }
    $venvPython = Get-VenvPython $venv
    Invoke-Action "pip install $($Requirements -join ' ')" {
        & $venvPython -m pip install --disable-pip-version-check --quiet --upgrade pip
        & $venvPython -m pip install --disable-pip-version-check --quiet @Requirements
        if ($LASTEXITCODE -ne 0) { throw 'installing Python packages failed' }
    }
    $launcher = Join-Path (Join-Path $Root 'bin') 'haba-editor-py.cmd'
    Invoke-Action "write $launcher" { Set-Content -LiteralPath $launcher -Value (Get-PythonLauncher) -Encoding ASCII }
}

# Upgrading without -WithPython removes a previously installed Python editor.
function Remove-PythonEditor([string]$Root) {
    $pyRoot = Join-Path $Root 'python'
    $launcher = Join-Path (Join-Path $Root 'bin') 'haba-editor-py.cmd'
    if (Test-Path -LiteralPath $pyRoot) {
        Invoke-Action "remove the previous Python editor ($pyRoot); re-run with -WithPython to keep it" {
            Remove-Item -LiteralPath $pyRoot -Recurse -Force
        }
    }
    if (Test-Path -LiteralPath $launcher) { Invoke-Action "remove $launcher" { Remove-Item -LiteralPath $launcher -Force } }
    $lnk = Join-Path (Get-StartMenuDir) "$AppName (Python).lnk"
    if (Test-Path -LiteralPath $lnk) { Invoke-Action "remove $lnk" { Remove-Item -LiteralPath $lnk -Force } }
}

function Get-VenvPython([string]$Venv) {
    $win = Join-Path $Venv 'Scripts/python.exe'
    if ((Test-IsWindows) -or (Test-Path -LiteralPath $win)) { return $win }
    return (Join-Path $Venv 'bin/python')
}

# cmd launcher for the Python editor: absolute file paths, working folder %USERPROFILE%\.quanta_haba.
function Get-PythonLauncher {
    return @'
@echo off
rem haba-editor-py - start the QuantaHaba Python editor (installed by scripts\install.ps1).
setlocal EnableExtensions
set "APP=%~dp0..\python\app"
set "PYW=%~dp0..\python\venv\Scripts\pythonw.exe"
set "ARGS="
:collect
if "%~1"=="" goto launch
set ARGS=%ARGS% "%~f1"
shift
goto collect
:launch
set "WORKDIR=%USERPROFILE%\.quanta_haba"
if not exist "%WORKDIR%" mkdir "%WORKDIR%"
cd /d "%WORKDIR%"
start "" "%PYW%" "%APP%\editor.py"%ARGS%
'@
}

function New-Shortcut([string]$Path, [string]$Target, [string]$Arguments, [string]$WorkDir, [string]$Description) {
    Invoke-Action "shortcut $Path" {
        $shell = New-Object -ComObject WScript.Shell
        $lnk = $shell.CreateShortcut($Path)
        $lnk.TargetPath = $Target
        $lnk.Arguments = $Arguments
        $lnk.WorkingDirectory = $WorkDir
        $lnk.Description = $Description
        $lnk.IconLocation = "$Target,0"
        $lnk.Save()
    }
}

function Install-Shortcuts([string]$Root, [bool]$HasPython) {
    $dir = Get-StartMenuDir
    Write-Step "Creating Start-menu shortcuts ($dir)"
    Invoke-Action "create $dir" { New-Item -ItemType Directory -Force -Path $dir | Out-Null }
    $exe = Join-Path $Root 'bin\gui_editor.exe'
    New-Shortcut (Join-Path $dir "$AppName.lnk") $exe '' $Root 'QuantaHaba presentation, 2D, 3D and animation editor'
    if ($HasPython) {
        $cmd = Join-Path $Root 'bin\haba-editor-py.cmd'
        New-Shortcut (Join-Path $dir "$AppName (Python).lnk") $cmd '' $Root 'QuantaHaba editor (Python/Tk version)'
    }
}

# Per-user file associations (HKCU\Software\Classes) - no administrator rights needed.
$Associations = @(
    @{ Ext = '.haba';  ProgId = 'QuantaHaba.Presentation'; Description = 'Haba Presentation' },
    @{ Ext = '.habad'; ProgId = 'QuantaHaba.Document';     Description = 'Haba Binary Document' },
    @{ Ext = '.habab'; ProgId = 'QuantaHaba.Graphics';     Description = 'Haba Graphics Document' }
)

function Install-FileAssociations([string]$Root) {
    Write-Step 'Associating .haba, .habad and .habab files with the editor (current user)'
    $exe = Join-Path $Root 'bin\gui_editor.exe'
    foreach ($a in $Associations) {
        Invoke-Action "HKCU:\Software\Classes\$($a.Ext) -> $($a.ProgId)" {
            $classes = 'HKCU:\Software\Classes'
            New-Item -Force -Path "$classes\$($a.ProgId)" -Value $a.Description | Out-Null
            New-Item -Force -Path "$classes\$($a.ProgId)\DefaultIcon" -Value "`"$exe`",0" | Out-Null
            New-Item -Force -Path "$classes\$($a.ProgId)\shell\open\command" -Value "`"$exe`" `"%1`"" | Out-Null
            New-Item -Force -Path "$classes\$($a.Ext)" -Value $a.ProgId | Out-Null
        }
    }
    Invoke-Action 'notify Explorer of the new associations' { Update-ShellAssociations }
}

function Update-ShellAssociations {
    try {
        if (-not ('QuantaHaba.Shell' -as [type])) {
            Add-Type -Namespace QuantaHaba -Name Shell -MemberDefinition @'
[System.Runtime.InteropServices.DllImport("shell32.dll")]
public static extern void SHChangeNotify(int eventId, uint flags, System.IntPtr item1, System.IntPtr item2);
'@
        }
        [QuantaHaba.Shell]::SHChangeNotify(0x08000000, 0, [IntPtr]::Zero, [IntPtr]::Zero)  # SHCNE_ASSOCCHANGED
    } catch { }
}

function Edit-UserPath([string]$Dir, [bool]$Add) {
    $current = [Environment]::GetEnvironmentVariable('Path', 'User')
    if (-not $current) { $current = '' }
    $parts = @($current.Split(';') | Where-Object { $_ -and ($_.TrimEnd('\') -ne $Dir.TrimEnd('\')) })
    if ($Add) { $parts += $Dir }
    $new = $parts -join ';'
    if ($new -ne $current) {
        $verb = 'remove'
        if ($Add) { $verb = 'add' }
        Invoke-Action "$verb $Dir in the user PATH" { [Environment]::SetEnvironmentVariable('Path', $new, 'User') }
    }
}

# ------------------------------------------------------------------ uninstall
function Uninstall-QuantaHaba([string]$Root) {
    Write-Step "Uninstalling $AppName from $Root"
    $marker = Join-Path $Root $MarkerName
    if (-not (Test-Path -LiteralPath $marker)) {
        throw "No QuantaHaba installation found in $Root (missing $MarkerName); nothing was removed."
    }
    $dir = Get-StartMenuDir
    if (Test-Path -LiteralPath $dir) { Invoke-Action "remove $dir" { Remove-Item -LiteralPath $dir -Recurse -Force } }
    if (Test-IsWindows) {
        foreach ($a in $Associations) {
            $extKey = "HKCU:\Software\Classes\$($a.Ext)"
            # Only remove the extension mapping if it still points to us.
            if ((Test-Path $extKey) -and ((Get-Item $extKey).GetValue('') -eq $a.ProgId)) {
                Invoke-Action "remove $extKey" { Remove-Item -Path $extKey -Recurse -Force }
            }
            $progKey = "HKCU:\Software\Classes\$($a.ProgId)"
            if (Test-Path $progKey) { Invoke-Action "remove $progKey" { Remove-Item -Path $progKey -Recurse -Force } }
        }
        Invoke-Action 'notify Explorer' { Update-ShellAssociations }
        Edit-UserPath (Join-Path $Root 'bin') $false
    }
    Invoke-Action "remove $Root" { Remove-Item -LiteralPath $Root -Recurse -Force }
    Write-Step 'Removed. Your settings in %USERPROFILE%\.quanta_haba were kept.'
}

# ------------------------------------------------------------------ main
function Invoke-Main {
    $script:DryRunMode = [bool]$DryRun
    $script:AssumeYes = [bool]$Yes
    $root = $Prefix
    if (-not $root) { $root = Get-DefaultPrefix }
    $onWindows = Test-IsWindows
    if (-not $onWindows -and -not $DryRun) {
        throw 'install.ps1 installs the Windows build. On Linux and macOS use scripts/install.sh (or pass -DryRun to preview).'
    }

    if ($Uninstall) { Uninstall-QuantaHaba $root; return }

    Write-Step 'QuantaHaba installer (Windows)'
    Write-Info "source: $RepoRoot"
    Write-Info "prefix: $root"
    if ($WithPython) { Write-Info 'editors: C++ (gui_editor.exe) + Python (haba-editor-py.cmd)' }
    else { Write-Info 'editors: C++ (gui_editor.exe)   (add -WithPython for the Python editor)' }
    if ($DryRun) { Write-Info 'dry run: nothing will be changed' }

    $payload = Find-Payload $BuildDir
    if (-not $payload) {
        if ($NoBuild) { throw 'No built Windows binaries found (use -BuildDir, or run without -NoBuild to build).' }
        Invoke-NativeBuild
        $payload = Find-Payload $BuildDir
        if (-not $payload) {
            if ($DryRun) { $payload = [pscustomobject]@{ Dir = '<build output>'; Dll = 'libhabagfx.dll' } }
            else { throw 'The build did not produce gui_editor.exe, habab-tool.exe, haba-converter.exe and the engine DLL.' }
        }
    }
    Write-Info "binaries: $($payload.Dir)"

    $existing = Join-Path $root $MarkerName
    if ((Test-Path -LiteralPath $root) -and -not (Test-Path -LiteralPath $existing) -and
        (Get-ChildItem -LiteralPath $root -Force | Select-Object -First 1)) {
        if (-not (Confirm-Action "$root exists and is not a QuantaHaba installation. Install into it anyway?")) { throw 'Cancelled.' }
    }

    Install-Files $payload $root

    $hasPython = $false
    if ($WithPython) {
        $py = Find-Python $Python
        if ($py) {
            Install-PythonEditor $root $py $payload.Dll
            $hasPython = $true
        } elseif ($DryRun) {
            Write-Info '[dry-run] Python 3.8+ with Tk not found; a real run would stop here'
        } else {
            throw 'Python 3.8+ with Tk was not found (needed for -WithPython). Install Python from python.org, or run without -WithPython for the C++ editor only.'
        }
    } else {
        Remove-PythonEditor $root
    }

    if (-not $NoShortcuts) { Install-Shortcuts $root $hasPython }
    if (-not $NoFileAssociations) { Install-FileAssociations $root }
    if ($AddToPath) { Edit-UserPath (Join-Path $root 'bin') $true }

    Write-Step 'Verifying the installation'
    if (-not $DryRun) {
        & (Join-Path $root 'bin\habab-tool.exe') version
        if ($LASTEXITCODE -ne 0) { throw 'habab-tool.exe failed to run' }
        if ($hasPython) {
            $app = Join-Path $root 'python\app'
            & (Get-VenvPython (Join-Path $root 'python\venv')) -c "import sys; sys.path.insert(0, r'$app'); import habagfx; habagfx.load_library(); print('    python engine binding: ' + habagfx.version())"
            if ($LASTEXITCODE -ne 0) { throw 'the Python editor cannot load the graphics engine' }
        }
    }
    Write-Step 'Done.'
    Write-Info "Start '$AppName' from the Start menu, or run: `"$(Join-Path $root 'bin\gui_editor.exe')`" [file]"
    if ($hasPython) { Write-Info "Python editor: `"$(Join-Path $root 'bin\haba-editor-py.cmd')`"" }
    Write-Info 'Uninstall with: scripts\install.cmd -Uninstall'
}

# Dot-sourcing (`. .\install.ps1`) only loads the functions (used by the tests).
if ($MyInvocation.InvocationName -ne '.') {
    try { Invoke-Main }
    catch { Write-Host "error: $($_.Exception.Message)" -ForegroundColor Red; exit 1 }
}
