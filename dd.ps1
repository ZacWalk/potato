$ErrorActionPreference = 'Stop'

$cmd  = if ($args.Count -gt 0) { [string]$args[0] } else { '' }
$rest = @(if ($args.Count -gt 1) { $args[1..($args.Count - 1)] })

function Show-Usage([switch]$Stderr) {
    $text = @'
Usage: .\dd.ps1 <command> [args...]   (or: dd <command> [args...])

Commands:
  build         Configure and build Debug and Release
  debug         Configure and build Debug
  release       Configure and build Release
  test          Build and run CTest for Debug and Release
  test-debug    Build and run CTest for Debug
  test-release  Build and run CTest for Release
  asan          Build Debug with AddressSanitizer and run CTest
  run           Build Release and launch potato (CPU default; -gpu or -cpu)
  layout        Build Release and run the layout engine on an HTML file
  analyze-wiki-css  Fetch Wikipedia's Vector 2022 :root CSS custom properties
  vs            Open this folder in Visual Studio
  clean         Remove Windows build directories
  fmt           Run clang-format on repo sources
  env           Import the MSVC compiler environment into this shell
  help          Show this help
'@
    if ($Stderr) { [Console]::Error.WriteLine($text) } else { Write-Host $text }
}

if (-not $cmd -or $cmd -in @('help', '-h', '--help', '/?')) {
    Show-Usage
    exit 0
}

function Enter-Msvc {
    if ($env:VSCMD_VER -and (Get-Command cl.exe -ErrorAction SilentlyContinue)) { return }
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path -LiteralPath $vswhere)) { throw 'Visual Studio installer (vswhere.exe) not found.' }
    $arch = if ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') { 'arm64' } else { 'x64' }
    $reqs = if ($arch -eq 'arm64') { @('Microsoft.VisualStudio.Component.VC.Tools.ARM64') } else { @('Microsoft.VisualStudio.Component.VC.Tools.x86.x64') }
    $vsArgs = @('-latest', '-products', '*')
    foreach ($r in $reqs) { $vsArgs += @('-requires', $r) }
    $vsArgs += @('-property', 'installationPath')
    $vs   = @(& $vswhere @vsArgs) | Select-Object -First 1
    if (-not $vs) { throw 'Visual Studio with required C++ build tools not found.' }
    $env:VSCMD_VER = $null
    $env:VSCMD_ARG_TGT_ARCH = $null
    $env:VSCMD_ARG_HOST_ARCH = $null
    $vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvarsall.bat'
    & $env:ComSpec /d /s /c "`"$vcvars`" $arch >nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') {
            [Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process')
        }
    }
    foreach ($tool in @('cl.exe', 'link.exe', 'rc.exe')) {
        if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
            throw "MSVC environment incomplete: $tool not found after vcvarsall.bat."
        }
    }
}

function Enter-Asan {
    Enter-Msvc
    $bin = Split-Path -Parent (Get-Command cl.exe -ErrorAction Stop).Source
    $dll = Join-Path $bin 'clang_rt.asan_dynamic-x86_64.dll'
    if (-not (Test-Path -LiteralPath $dll -PathType Leaf)) {
        throw "MSVC AddressSanitizer runtime not found: $dll"
    }
    $env:PATH = "$bin;$env:PATH"
}

if ($cmd -eq 'env') {
    Enter-Msvc
    return
}

# potato-64.exe is a window program: PowerShell waits for one, and shows what it prints, only when its output is piped.
function Invoke-Checked([string]$Exe, [string[]]$Arguments, [switch]$Console) {
    if ($Console -or $Arguments -like '-tool:*') { & $Exe @Arguments | Write-Output }
    else { & $Exe @Arguments }
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

# The switches that make potato a console program: the self-tests, --layout:, --render:, --eval: and the tools.
function Test-ConsoleRun([string[]]$Arguments) {
    return [bool]@($Arguments | Where-Object { $_ -match '^(-{1,2}|/)(test|layout|render:|eval:|tool:)' }).Count
}

# A layout run names its file, as --layout:<file>, /layout:<file> or --layout <file>; without one potato opens a window.
function Test-LayoutFile([string[]]$Arguments) {
    for ($i = 0; $i -lt $Arguments.Count; ++$i) {
        if ($Arguments[$i] -match '^(--|/)layout:.') { return $true }
        if ($Arguments[$i] -eq '--layout' -and $i + 1 -lt $Arguments.Count) { return $true }
    }
    return $false
}

function Build-Config([string]$Preset, [string[]]$Extra) {
    Enter-Msvc
    Invoke-Checked cmake @('--preset', $Preset)
    Invoke-Checked cmake (@('--build', '--preset', $Preset) + $Extra)
}

function Test-Config([string]$BuildPreset, [string]$TestPreset, [string[]]$Extra) {
    Build-Config $BuildPreset @()
    Invoke-Checked ctest (@('--preset', $TestPreset) + $Extra)
}

Push-Location $PSScriptRoot
try {
    switch ($cmd) {
        'vs'           {
            if ($rest.Count -gt 0) { throw 'vs does not accept arguments.' }
            $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
            if (-not (Test-Path -LiteralPath $vswhere)) { throw 'Visual Studio installer (vswhere.exe) not found.' }
            $devenv = & $vswhere -latest -find 'Common7\IDE\devenv.exe'
            if ($LASTEXITCODE -ne 0) { throw "vswhere failed with exit code $LASTEXITCODE." }
            if (-not $devenv) { throw 'Visual Studio IDE not found. Build Tools alone cannot open a folder.' }
            Start-Process -FilePath $devenv -ArgumentList ('"{0}"' -f $PSScriptRoot) -WorkingDirectory $PSScriptRoot
        }
        'build'        { Build-Config 'debug' $rest; Build-Config 'release' $rest }
        'debug'        { Build-Config 'debug' $rest }
        'release'      { Build-Config 'release' $rest }
        'test'         { Test-Config 'debug' 'debug' $rest; Test-Config 'release' 'release' $rest }
        'test-debug'   { Test-Config 'debug' 'debug' $rest }
        'test-release' { Test-Config 'release' 'release' $rest }
        'asan'         { Enter-Asan; Test-Config 'asan' 'asan' $rest }
        'run'          {
            Build-Config 'release' @()
            Invoke-Checked (Join-Path $PSScriptRoot 'Exe\potato-64.exe') $rest -Console:(Test-ConsoleRun $rest)
        }
        'layout'       {
            $layoutArgs = if ($rest.Count -gt 0 -and -not $rest[0].StartsWith('-')) { @("--layout:$($rest[0])") + @($rest | Select-Object -Skip 1) } else { $rest }
            if (-not (Test-LayoutFile $layoutArgs)) {
                [Console]::Error.WriteLine('Usage: .\dd.ps1 layout <file.html> [--width:<px>] [--repeat:<n>] [--dump[:<n>]] [--dump-json] [--verbose]')
                exit 2
            }
            Build-Config 'release' @()
            Invoke-Checked (Join-Path $PSScriptRoot 'Exe\potato-64.exe') $layoutArgs -Console
        }
        'analyze-wiki-css' { Invoke-Checked python (@((Join-Path $PSScriptRoot 'tools\analyze_wiki_css.py')) + $rest) }
        'clean'        { Remove-Item -Recurse -Force -ErrorAction SilentlyContinue build\debug, build\release, build\asan }
        'fmt'          {
            $cf = Get-Command clang-format -ErrorAction SilentlyContinue
            if (-not $cf) { throw 'clang-format not found on PATH.' }
            $files = Get-ChildItem src, tests -Recurse -File -ErrorAction SilentlyContinue |
                Where-Object { $_.Extension -in @('.h', '.hpp', '.c', '.cpp', '.mm') } |
                Select-Object -ExpandProperty FullName
            if ($files) { Invoke-Checked $cf.Source (@('-i') + $files) }
        }
        default {
            [Console]::Error.WriteLine("Unknown command: $cmd`n")
            Show-Usage -Stderr
            exit 2
        }
    }
}
finally {
    Pop-Location
}
