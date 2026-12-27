[CmdletBinding()]
param([switch]$Restore, [switch]$Register, [switch]$CheckOnly)
$ErrorActionPreference='Stop'
if (-not [Environment]::Is64BitProcess) { throw 'Use 64-bit Windows PowerShell.' }
$root=Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $root
$build=Join-Path $root 'build-v03'
$dll=Join-Path $build 'Release\ModernSharedASIO.dll'
function Assert-HostClosed {
    if (Get-Process -Name 'Cubase*','Nuendo*' -ErrorAction SilentlyContinue) {
        throw 'Close Cubase and Nuendo before setup.'
    }
}
function Confirm-Step([string]$Name) {
    if ($LASTEXITCODE -ne 0) { throw "$Name failed ($LASTEXITCODE)." }
}
Assert-HostClosed
if (!$Restore -and !$Register) {
    if (!(Get-Command cmake.exe -ErrorAction SilentlyContinue)) {
        $vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
        if (Test-Path -LiteralPath $vswhere) {
            $vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
            if ($vs) { $env:Path=(Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin')+';'+$env:Path }
        }
    }
    if (!(Get-Command cmake.exe -ErrorAction SilentlyContinue)) { throw 'Install Visual Studio Desktop development with C++ including CMake and Windows SDK.' }
    . "$PSScriptRoot/build_inventory.ps1"
    $existing=@{}
    $items=@(Get-BuildItems $build)
    $managed=Get-Inventory $build
    foreach ($item in $items) {
        $name=$item.FullName.Substring($build.Length+1)
        if (!$managed.ContainsKey($name) -or (!$item.PSIsContainer -and
            $managed[$name] -ne (Get-FileHash -LiteralPath $item.FullName).Hash)) {
            $existing[$item.FullName]=$true
        }
    }
    try {
        $sdk=$null
        $pin='496a0765b8bb9c26f764f22f9a9712a937177db2'
        foreach ($candidate in @($env:ASIO_SDK_DIR,(Join-Path $root 'asio-sdk'),'C:\sdk\asio',(Join-Path $build "asio-$pin"))) {
            if ($candidate -and (Test-Path -LiteralPath (Join-Path $candidate 'common\iasiodrv.h'))) {
                $sdk=$candidate
                break
            }
        }
        if (!$sdk) {
            Write-Host 'Downloading ASIO SDK headers for this local build...'
            New-Item -ItemType Directory -Force -Path $build | Out-Null
            $archive=Join-Path $build 'sdk.zip'
            [Net.ServicePointManager]::SecurityProtocol=[Net.SecurityProtocolType]::Tls12
            Invoke-WebRequest -UseBasicParsing -Uri "https://github.com/audiosdk/asio/archive/$pin.zip" -OutFile $archive
            Expand-Archive -LiteralPath $archive -DestinationPath $build -Force
            $sdk=Join-Path $build "asio-$pin"
        }
        & cmake.exe -S $root -B $build -A x64 -DMSA_BUILD_ASIO_DLL=ON -DBUILD_TESTING=ON "-DASIO_SDK_DIR=$sdk"
        Confirm-Step 'Configure'
        & cmake.exe --build $build --config Release --parallel 4
        Confirm-Step 'Build'
        & ctest.exe --test-dir $build -C Release --output-on-failure --no-tests=error
        Confirm-Step 'Tests'
    } finally {
        Save-Inventory $build $existing
    }
    if ($CheckOnly) { return }
}
$identity=[Security.Principal.WindowsIdentity]::GetCurrent()
$principal=[Security.Principal.WindowsPrincipal]::new($identity)
if (!$principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    $mode=if ($Restore) {'-Restore'} else {'-Register'}
    $argsLine='-NoProfile -ExecutionPolicy Bypass -File "'+$PSCommandPath+'" '+$mode
    $child=Start-Process -FilePath "$PSHOME\powershell.exe" -ArgumentList $argsLine -Verb RunAs -PassThru -Wait
    if ($child.ExitCode -ne 0) { throw 'Registration did not complete. Close all hosts and check permissions.' }
    Write-Host 'Done. Reopen Cubase and select your audio driver.'
    return
}
Assert-HostClosed
$guid='{6FA63F59-A581-4D9A-B8CB-73C3BD3A6D46}'
$asio='HKLM:\SOFTWARE\ASIO\Modern Shared Audio'
$cls="HKLM:\SOFTWARE\Classes\CLSID\$guid"
$server="$cls\InprocServer32"
$base=Join-Path $env:ProgramFiles 'ModernSharedASIO'
$backup=Join-Path $base 'previous.json'
$prior=$null
if ((Test-Path -LiteralPath $asio) -or (Test-Path -LiteralPath $cls)) {
    $prior=(Get-Item -LiteralPath $server).GetValue('')
    if ((Get-Item -LiteralPath $asio).GetValue('CLSID') -ne $guid -or
        !$prior -or [IO.Path]::GetFileName($prior) -ne 'ModernSharedASIO.dll') {
        throw 'Unexpected registration. No changes made.'
    }
}
function Set-ServerPath([string]$Path) {
    Set-Item -LiteralPath $server -Value $Path
    if ((Get-Item -LiteralPath $server).GetValue('') -ne $Path) { throw 'Registration check failed.' }
}
if ($Restore) {
    $state=Get-Content -Raw -LiteralPath $backup | ConvertFrom-Json
    if (!$prior -or $prior -ne $state.installed) { throw 'Driver changed since setup. No changes made.' }
    if ($state.previous) {
        if (!(Test-Path -LiteralPath $state.previous -PathType Leaf)) { throw 'Previous DLL unavailable.' }
        Set-ServerPath $state.previous
    } else {
        & "$env:SystemRoot\System32\regsvr32.exe" /s /u $prior | Out-Null
        Confirm-Step 'Unregister'
    }
    Write-Host 'Restored previous registration.'
    return
}
$hash=(Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash
$dest=Join-Path $base $hash
$target=Join-Path $dest 'ModernSharedASIO.dll'
if ($prior -eq $target -and (Test-Path -LiteralPath $target) -and
    (Get-FileHash -LiteralPath $target).Hash -eq $hash) { Write-Host 'Already installed.'; return }
New-Item -ItemType Directory -Path $dest -Force | Out-Null
Copy-Item -LiteralPath $dll -Destination $target -Force
if ((Get-FileHash -LiteralPath $target).Hash -ne $hash) { throw 'Copy verification failed.' }
$pending=Join-Path $base 'pending.json'
@{installed=$target;previous=$prior} | ConvertTo-Json | Set-Content -Encoding UTF8 -LiteralPath $pending
try {
    if ($prior) { Set-ServerPath $target }
    else {
        & "$env:SystemRoot\System32\regsvr32.exe" /s $target | Out-Null
        Confirm-Step 'Registration'
        if ((Get-Item -LiteralPath $server).GetValue('') -ne $target -or
            (Get-Item -LiteralPath $asio).GetValue('CLSID') -ne $guid) { throw 'Registration check failed.' }
    }
    Move-Item -LiteralPath $pending -Destination $backup -Force
} catch {
    if ($prior) { Set-ServerPath $prior }
    else { & "$env:SystemRoot\System32\regsvr32.exe" /s /u $target | Out-Null }
    throw
}
Write-Host 'Modern Shared Audio installed. Reopen Cubase.'
