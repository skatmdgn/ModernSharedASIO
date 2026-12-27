[CmdletBinding()]
param([switch]$MachineOnly)
$ErrorActionPreference='Stop'
if (![Environment]::Is64BitProcess) { throw 'Use 64-bit Windows PowerShell.' }
if (Get-Process -Name 'Cubase*','Nuendo*' -ErrorAction SilentlyContinue) {
    throw 'Close Cubase and Nuendo before uninstalling.'
}
. "$PSScriptRoot/build_inventory.ps1"
function Remove-Installation {
    $guid='{6FA63F59-A581-4D9A-B8CB-73C3BD3A6D46}'
    $asio='HKLM:\SOFTWARE\ASIO\Modern Shared Audio'
    $cls="HKLM:\SOFTWARE\Classes\CLSID\$guid"
    $base=Join-Path ([Environment]::GetFolderPath('ProgramFiles')) 'ModernSharedASIO'
    if ((Test-Path -LiteralPath $asio) -and (Get-Item -LiteralPath $asio).GetValue('CLSID') -ne $guid) {
        throw 'Unexpected ASIO registration. No changes made.'
    }
    if (Test-Path -LiteralPath "$cls\InprocServer32") {
        $path=(Get-Item -LiteralPath "$cls\InprocServer32").GetValue('')
        if (!$path -or [IO.Path]::GetFileName($path) -ne 'ModernSharedASIO.dll') {
            throw 'Unexpected COM registration. No changes made.'
        }
    }
    $files=@()
    $dirs=@()
    if (Test-Path -LiteralPath $base) {
        Assert-RegularItem (Get-Item -LiteralPath $base -Force)
        foreach ($item in Get-ChildItem -LiteralPath $base -Force) {
            if ($item.PSIsContainer -and $item.Name -match '^[0-9a-f]{64}$') {
                Assert-RegularItem $item
                $dirs+=$item.FullName
                $dll=Join-Path $item.FullName 'ModernSharedASIO.dll'
                if (Test-Path -LiteralPath $dll -PathType Leaf) {
                    Assert-RegularItem (Get-Item -LiteralPath $dll -Force)
                    if ((Get-FileHash -LiteralPath $dll).Hash -ne $item.Name) {
                        throw "Installed DLL was modified. No changes made: $dll"
                    }
                    $files+=$dll
                }
            } elseif (!$item.PSIsContainer -and $item.Name -in 'previous.json','pending.json') {
                Assert-RegularItem $item
                $files+=$item.FullName
            }
        }
    }
    foreach ($file in $files) {
        $stream=[IO.File]::Open($file,'Open','ReadWrite','None')
        $stream.Dispose()
    }
    # Never execute a DLL from a registered path with elevated privileges.
    foreach ($key in $asio,"$cls\InprocServer32",$cls) {
        if ((Test-Path -LiteralPath $key) -and (Get-Item -LiteralPath $key).SubKeyCount) {
            $children=(Get-Item -LiteralPath $key).GetSubKeyNames()
            if ($key -ne $cls -or $children.Count -ne 1 -or $children[0] -ne 'InprocServer32') {
                throw "Unexpected registration subkey: $key"
            }
        }
    }
    foreach ($key in $asio,"$cls\InprocServer32",$cls) {
        if (Test-Path -LiteralPath $key) { Remove-Item -LiteralPath $key -Force }
    }
    foreach ($file in $files) { Remove-Item -LiteralPath $file -Force }
    foreach ($dir in ($dirs + @($base))) {
        if ((Test-Path -LiteralPath $dir) -and !(Get-ChildItem -LiteralPath $dir -Force)) {
            [IO.Directory]::Delete($dir)
        }
    }
}
$principal=[Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
if ($principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Remove-Installation
} else {
    if ($MachineOnly) { throw 'Administrator rights required.' }
    $line='-NoProfile -ExecutionPolicy Bypass -File "'+$PSCommandPath+'" -MachineOnly'
    $child=Start-Process -FilePath "$PSHOME\powershell.exe" -Verb RunAs -ArgumentList $line -Wait -PassThru
    if ($child.ExitCode -ne 0) { throw 'Machine cleanup failed. Close all audio hosts and retry.' }
}
if ($MachineOnly) { return }
# Always clean the requesting user, even when another account approved UAC.
$settings='HKCU:\Software\ModernSharedASIO'
if (Test-Path -LiteralPath $settings) { Remove-Item -LiteralPath $settings -Recurse -Force }
$log=Join-Path ([IO.Path]::GetTempPath()) 'ModernSharedASIO-debug.log'
if (Test-Path -LiteralPath $log -PathType Leaf) {
    Assert-RegularItem (Get-Item -LiteralPath $log -Force)
    Remove-Item -LiteralPath $log -Force
}
$build=Join-Path (Split-Path -Parent $PSScriptRoot) 'build-v03'
Remove-BuildProducts $build
if (Test-Path -LiteralPath $build) { Write-Warning 'Untracked or changed files kept in build-v03.' }
Write-Host 'Modern Shared Audio removed. Source files and external SDKs kept.'
