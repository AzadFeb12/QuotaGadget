param([string]$RenderPreviews)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$src = Join-Path $root 'src\QuotaGadget'
$objDir = Join-Path $root 'obj\cpp-release'
$dist = Join-Path $root 'dist-v1'
$previewDir = if ($RenderPreviews) { $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($RenderPreviews) }
[void](New-Item -ItemType Directory -Force $objDir, $dist)

. "$PSScriptRoot\toolchain.ps1"
& "$PSScriptRoot\icons.ps1"
Push-Location $src
try {
    & rc.exe /nologo "/fo$objDir\Gadget.res" Gadget.rc
    if ($LASTEXITCODE) { throw "Resource compiler failed ($LASTEXITCODE)" }
    & rc.exe /nologo /DQUOTAGADGET_MINIMAL "/fo$objDir\Minimal.res" Gadget.rc
    if ($LASTEXITCODE) { throw "Minimal resource compiler failed ($LASTEXITCODE)" }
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
$flags = @('/nologo','/std:c++20','/O1','/Os','/GL','/Gy','/MT','/EHsc','/GR-','/W4','/WX','/utf-8',
           '/DUNICODE','/D_UNICODE','/DNOMINMAX','/DWIN32_LEAN_AND_MEAN','/DNDEBUG',"/I$src")
$link = @('/nologo','/MACHINE:X64','/LTCG','/OPT:REF','/OPT:ICF','/INCREMENTAL:NO','/WX','/MANIFEST:NO',
          'd2d1.lib','dwrite.lib','d3d11.lib','dxgi.lib','dcomp.lib','windowscodecs.lib','dwmapi.lib',
          'winhttp.lib','comctl32.lib','uxtheme.lib','shell32.lib','advapi32.lib','user32.lib','gdi32.lib',
          'ole32.lib','uuid.lib')
$shared = @('Json.obj','Storage.obj','Providers.obj','Renderer.obj')
$fullObjects = $shared + @('Cli.obj','Layout.obj','AppWindow.obj','Gadget.res')
$minimalObjects = $shared + @('MinimalLayout.obj','MinimalWindow.obj','Minimal.res')
$testObjects = $shared + @('Cli.obj','Layout.obj','MinimalLayout.obj','Gadget.res') +
               @($testFiles | ForEach-Object { $_.BaseName + '.obj' })

Push-Location $objDir
try {
    & cl.exe @flags /MP /c @sources
    if ($LASTEXITCODE) { throw "Compilation failed ($LASTEXITCODE)" }
    & link.exe @link /SUBSYSTEM:CONSOLE /OUT:QuotaGadgetTests.exe @testObjects
    if ($LASTEXITCODE) { throw "Test link failed ($LASTEXITCODE)" }
    Run-Program "$objDir\QuotaGadgetTests.exe" ''
    $exe = Join-Path $dist 'QuotaGadget.exe'
    & link.exe @link /SUBSYSTEM:WINDOWS "/OUT:$exe" @fullObjects
    if ($LASTEXITCODE) { throw "Application link failed ($LASTEXITCODE)" }
    Write-Host "dist-v1\QuotaGadget.exe ($((Get-Item $exe).Length) bytes)"
    $minimalExe = Join-Path $dist 'QuotaGadget-Minimal.exe'
    & link.exe @link /SUBSYSTEM:WINDOWS "/OUT:$minimalExe" @minimalObjects
    if ($LASTEXITCODE) { throw "Minimal link failed ($LASTEXITCODE)" }
    $minimalBytes = (Get-Item $minimalExe).Length
    Write-Host "dist-v1\QuotaGadget-Minimal.exe ($minimalBytes bytes)"
    if ($minimalBytes -ge 532480) { throw 'Minimal must be smaller than 520 KiB' }
    if ($previewDir) {
        [void](New-Item -ItemType Directory -Force $previewDir)
        $previewArgs = '--render-previews "' + $previewDir.TrimEnd('\') + '"'
        Run-Program $exe $previewArgs
        Run-Program $minimalExe $previewArgs
        foreach ($name in 'dark-expanded','dark-compact','dark-settings','light-expanded','light-compact','light-settings',
                           'icon-b1-sheet','minimal-dark','minimal-light','minimal-waiting-dark') {
            if (!(Test-Path -LiteralPath (Join-Path $previewDir "$name.png"))) { throw "Missing preview $name.png" }
        }
        Write-Host "Rendered ten PNGs in $previewDir"
    }
} finally { Pop-Location }
