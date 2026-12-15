# Run from a regular PowerShell 7 window on Windows x64.
param([string]$Version = '1.0.0')
$ErrorActionPreference = 'Stop'
if ($Version -notmatch '^\d+\.\d+\.\d+$') { throw 'Use a numeric version like 1.0.0' }
$root = Split-Path $PSScriptRoot
Set-Location $root
$stage = Join-Path $root 'build\payload'
$publish = Join-Path $root 'build\publish'
New-Item -ItemType Directory -Force $stage, $publish, "$root\release" | Out-Null
& "$PSScriptRoot\app-icon.ps1"
Copy-Item assets\Chibi.png "$stage\Chibi.png" -Force
Copy-Item assets\Default.png "$stage\Default.png" -Force

Copy-Item assets\flags $stage -Recurse -Force
npm ci --prefix scripts --ignore-scripts --no-audit --no-fund
if ($LASTEXITCODE) { throw 'Icon renderer install failed' }
node scripts/icons.cjs "$stage\icons"
if ($LASTEXITCODE) { throw 'Icon rendering failed' }

# Use the MSVC environment installed by Visual Studio / Build Tools.
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Install the Visual Studio Desktop development with C++ workload.' }
$dev = Join-Path $vs 'Common7\Tools\VsDevCmd.bat'
# 后台进程与设置窗口共用同一套多尺寸图标。
$compile = 'cl /nologo /utf-8 /std:c++17 /EHsc /O1 /MT /DUNICODE /D_UNICODE /Ibuild /Fo:build\Panel.obj /Fe:build\payload\Panel.exe src\Panel\Panel.cpp build\AppIcon.res /link /SUBSYSTEM:WINDOWS'
$resource = 'rc /nologo /fo build\AppIcon.res src\Panel\AppIcon.rc'
& cmd.exe /d /c ('call "' + $dev + '" -arch=x64 && ' + $resource + ' && ' + $compile)
if ($LASTEXITCODE) { throw 'Native build failed' }

$dials = Start-Process "$stage\Panel.exe" -ArgumentList '/dials' -WindowStyle Hidden -PassThru -Wait
if ($dials.ExitCode) { throw 'Round display previews failed' }

$desktop = Start-Process "$stage\Panel.exe" -ArgumentList '/desktop 31 6144' -WindowStyle Hidden -PassThru -Wait
if ($desktop.ExitCode) { throw 'Desktop preview failed' }
foreach ($items in '7', '5 6', '7 8 5 6', '17 18 19 20') {
    $job = Start-Process "$stage\Panel.exe" -ArgumentList "/dial $items" -WindowStyle Hidden -PassThru -Wait
    if ($job.ExitCode) { throw "Round display layout failed: $items" }
}

# Only distribute the explicitly selected payload. No local profiles or diagnostics.
$payload = 'Panel.exe','Default.png','Chibi.png','icons','flags' | ForEach-Object { Join-Path $stage $_ }
Compress-Archive -Path $payload -DestinationPath build\Panel.zip -Force
dotnet publish src\Studio\MikuPulse.csproj -c Release -r win-x64 --self-contained true -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -p:EnableCompressionInSingleFile=true -p:Version=$Version -p:DebugType=None -o $publish
if ($LASTEXITCODE) { throw 'GUI publish failed' }

# Verify the same preview command used by Studio, without USB or network access.
Add-Type -AssemblyName System.Drawing
foreach ($layout in 0,1,2) {
    $services = if ($layout -eq 1) { 255 } else { 15 }
    $image = if ($layout -eq 1) { 'chibi' } else { 'default' }
    "$layout 255 50 74 0 0 $image draft id 100 $services 3 0" | Set-Content "$stage\draft.txt" -Encoding ascii
    $result = Start-Process "$stage\Panel.exe" -ArgumentList '/draft' -WindowStyle Hidden -PassThru -Wait
    if ($result.ExitCode) { throw "Preview failed for layout $layout" }
    $bitmap = [Drawing.Image]::FromFile("$stage\draft.jpg")
    try {
        if ($bitmap.Width -ne 1920 -or $bitmap.Height -ne 462) { throw 'Invalid image size' }
    } finally { $bitmap.Dispose() }
}

$name = "MikuPulse-$Version-win-x64.exe"
Copy-Item "$publish\MikuPulse.exe" "release\$name" -Force
$hash = (Get-FileHash "release\$name" -Algorithm SHA256).Hash.ToLowerInvariant()
"$hash  $name" | Set-Content "release\$name.sha256" -Encoding ascii
Write-Host "Ready: release\$name"
