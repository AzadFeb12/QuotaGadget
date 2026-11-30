param([string]$RenderPreviews, [string]$OutDir)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$src = Join-Path $root 'src'
$resources = Join-Path $root 'resources'
$objDir = Join-Path $root 'obj\cpp-release'
$dist = if ($OutDir) { $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir) }
        else { Join-Path $root 'dist' }
$previewDir = if ($RenderPreviews) { $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($RenderPreviews) }
[void](New-Item -ItemType Directory -Force $objDir, $dist)

. "$PSScriptRoot\toolchain.ps1"
# Use the checked-in, losslessly compressed icon resources for the release.
Push-Location $resources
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

function Get-ReleasePacker {
    $version = '5.3.1'
    $package = "upx-$version-win64"
    $sha256 = '9FF51D1646153B33E8C595B02A4F042FE76BE6E7F0ABCB752918373AC1F9AF04'
    $tools = Join-Path $root 'obj\cpp-toolchain\upx'
    $archive = Join-Path $tools "$package.zip"
    $packer = Join-Path $tools "$package\upx.exe"
    if (!(Test-Path -LiteralPath $archive) -or (Get-FileHash -LiteralPath $archive).Hash -ne $sha256) {
        [void](New-Item -ItemType Directory -Force $tools)
        $url = "https://github.com/upx/upx/releases/download/v$version/$package.zip"
        Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $archive -TimeoutSec 30
        if ((Get-FileHash -LiteralPath $archive).Hash -ne $sha256) { throw 'UPX checksum mismatch' }
        Expand-Archive -LiteralPath $archive -DestinationPath $tools -Force
    } elseif (!(Test-Path -LiteralPath $packer -PathType Leaf)) {
        Expand-Archive -LiteralPath $archive -DestinationPath $tools -Force
    }
    return $packer
}

$sharedFiles = @('core', 'platform', 'providers', 'ui' | ForEach-Object {
    Get-ChildItem (Join-Path $src $_) -Filter '*.cpp' -File
})
$appFile = Get-Item (Join-Path $src 'app\main.cpp')
$testFiles = @(Get-ChildItem (Join-Path $root 'tests') -Filter '*.cpp' -File)
if (!$testFiles -or !$sharedFiles) { throw 'Missing application or test source files' }
$sources = ($sharedFiles + $appFile + $testFiles).FullName
$flags = @('/nologo','/std:c++20','/O1','/Oi','/Os','/Ob1','/GL','/Gy','/Gw','/MT','/EHsc','/GR-','/W4','/WX','/utf-8',
           '/Zc:throwingNew','/D_USE_STD_VECTOR_ALGORITHMS=0',
           '/DUNICODE','/D_UNICODE','/DNOMINMAX','/DWIN32_LEAN_AND_MEAN','/DNDEBUG',"/I$src")
$link = @('/nologo','/MACHINE:X64','/LTCG','/OPT:REF','/OPT:ICF=10','/INCREMENTAL:NO','/WX','/MANIFEST:NO',
          'd2d1.lib','dwrite.lib','d3d11.lib','dxgi.lib','dcomp.lib','windowscodecs.lib','dwmapi.lib',
          '/NODEFAULTLIB:libucrt.lib','ucrt.lib','winhttp.lib','shell32.lib','advapi32.lib','user32.lib','gdi32.lib',
          'ole32.lib','uuid.lib')
$shared = @($sharedFiles | ForEach-Object { $_.BaseName + '.obj' }) + 'Gadget.res'
$appObjects = $shared + 'main.obj'
$testObjects = $shared + @($testFiles | ForEach-Object { $_.BaseName + '.obj' })

Push-Location $objDir
try {
    & cl.exe @flags /MP /c @sources
    if ($LASTEXITCODE) { throw "Compilation failed ($LASTEXITCODE)" }
    & link.exe @link /SUBSYSTEM:CONSOLE /OUT:QuotaGadgetTests.exe @testObjects
    if ($LASTEXITCODE) { throw "Test link failed ($LASTEXITCODE)" }
    Run-Program "$objDir\QuotaGadgetTests.exe" ''
    $linked = Join-Path $objDir 'QuotaGadget-linked.exe'
    & link.exe @link /SUBSYSTEM:WINDOWS "/OUT:$linked" @appObjects
    if ($LASTEXITCODE) { throw "Application link failed ($LASTEXITCODE)" }
    $pack = Get-ReleasePacker
    $packed = Join-Path $objDir "QuotaGadget-$([Guid]::NewGuid().ToString('N')).exe"
    $exe = Join-Path $dist 'QuotaGadget.exe'
    try {
        Run-Program $pack "--best --lzma --compress-resources=0 --strip-relocs=0 -o `"$packed`" `"$linked`""
        Run-Program $pack "--test `"$packed`""
        $bytes = (Get-Item -LiteralPath $packed).Length
        if ($bytes -ge 307200) { throw "QuotaGadget must be smaller than 300 KiB (got $bytes bytes)" }
        Copy-Item -LiteralPath $packed -Destination $exe -Force
        Write-Host "$exe ($bytes bytes)"
    } finally {
        if (Test-Path -LiteralPath $packed -PathType Leaf) { Remove-Item -LiteralPath $packed }
    }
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
