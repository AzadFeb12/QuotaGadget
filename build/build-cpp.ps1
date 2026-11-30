param([string]$RenderPreviews)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$src = Join-Path $root 'src\QuotaGadget'
$objDir = Join-Path $root 'obj\cpp-release'
$dist = Join-Path $root 'dist-v1'
$previewDir = if ($RenderPreviews) { $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($RenderPreviews) }
[void](New-Item -ItemType Directory -Force $objDir, $dist)

. "$PSScriptRoot\toolchain.ps1"
# Use the checked-in, losslessly compressed icon resources for the release.
Push-Location $src
try {
    & rc.exe /nologo "/fo$objDir\Gadget.res" Gadget.rc
    if ($LASTEXITCODE) { throw "Resource compiler failed ($LASTEXITCODE)" }
} finally { Pop-Location }

function Run-Program([string]$file, [string]$arguments) {
    $start = [Diagnostics.ProcessStartInfo]::new($file, $arguments)
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $process = [Diagnostics.Process]::Start($start)
    try {
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $stderr = $process.StandardError.ReadToEndAsync()
        if (!$process.WaitForExit(90000)) { $process.Kill(); throw "$file timed out" }
        [Console]::Write($stdout.GetAwaiter().GetResult())
        [Console]::Error.Write($stderr.GetAwaiter().GetResult())
        if ($process.ExitCode) { throw "$file exited with code $($process.ExitCode)" }
    } finally { $process.Dispose() }
}

$appFiles = @(Get-ChildItem $src -Filter '*.cpp' -File)
$testFiles = @(Get-ChildItem (Join-Path $root 'tests') -Filter '*.cpp' -File)
if (!$testFiles -or !(Test-Path "$src\AppWindow.cpp")) { throw 'Missing application or test source files' }
$sources = ($appFiles + $testFiles).FullName
$flags = @('/nologo','/std:c++20','/O1','/Oi','/GL','/Gy','/Gw','/MT','/EHsc','/GR-','/W4','/WX','/utf-8',
           '/DUNICODE','/D_UNICODE','/DNOMINMAX','/DWIN32_LEAN_AND_MEAN','/DNDEBUG',"/I$src")
$link = @('/nologo','/MACHINE:X64','/LTCG','/OPT:REF','/OPT:ICF=10','/INCREMENTAL:NO','/WX','/MANIFEST:NO',
          'd2d1.lib','dwrite.lib','d3d11.lib','dxgi.lib','dcomp.lib','windowscodecs.lib','dwmapi.lib',
          'winhttp.lib','comctl32.lib','uxtheme.lib','shell32.lib','advapi32.lib','user32.lib','gdi32.lib',
          'ole32.lib','uuid.lib')
$shared = @('Json.obj','Storage.obj','Providers.obj','Cli.obj','CliUpdater.obj','Renderer.obj','Layout.obj','Gadget.res')
$appObjects = $shared + 'AppWindow.obj'
$testObjects = $shared + @($testFiles | ForEach-Object { $_.BaseName + '.obj' })

Push-Location $objDir
try {
    & cl.exe @flags /MP /c @sources
    if ($LASTEXITCODE) { throw "Compilation failed ($LASTEXITCODE)" }
    & link.exe @link /SUBSYSTEM:CONSOLE /OUT:QuotaGadgetTests.exe @testObjects
    if ($LASTEXITCODE) { throw "Test link failed ($LASTEXITCODE)" }
    Run-Program "$objDir\QuotaGadgetTests.exe" ''
    $exe = Join-Path $dist 'QuotaGadget.exe'
    & link.exe @link /SUBSYSTEM:WINDOWS "/OUT:$exe" @appObjects
    if ($LASTEXITCODE) { throw "Application link failed ($LASTEXITCODE)" }
    $bytes = (Get-Item $exe).Length
    Write-Host "dist-v1\QuotaGadget.exe ($bytes bytes)"
    if ($bytes -ge 600KB) { throw 'QuotaGadget must be smaller than 600 KiB' }
    $retiredExe = Join-Path $dist 'QuotaGadget-Minimal.exe'
    if (Test-Path -LiteralPath $retiredExe -PathType Leaf) { Remove-Item -LiteralPath $retiredExe }
    if ($previewDir) {
        [void](New-Item -ItemType Directory -Force $previewDir)
        $previewArgs = '--render-previews "' + $previewDir.TrimEnd('\') + '"'
        Run-Program $exe $previewArgs
        foreach ($name in 'dark-radial','dark-compact','dark-settings',
                           'light-radial','light-compact','light-settings','icon-b1-sheet') {
            if (!(Test-Path -LiteralPath (Join-Path $previewDir "$name.png"))) { throw "Missing preview $name.png" }
        }
        foreach ($name in 'dark-card','light-card','dark-pill','light-pill') {
            $retiredPreview = Join-Path $previewDir "$name.png"
            if (Test-Path -LiteralPath $retiredPreview -PathType Leaf) { Remove-Item -LiteralPath $retiredPreview }
        }
        Write-Host "Rendered seven PNGs in $previewDir"
    }
} finally { Pop-Location }
