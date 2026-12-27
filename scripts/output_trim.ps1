# Optional. Use a trusted output-only reference measurement, never a raw round trip.
$ErrorActionPreference='Stop'
if (Get-Process -Name 'Cubase*','Nuendo*' -ErrorAction SilentlyContinue) {throw 'Close the audio host first.'}
$path='HKCU:\Software\ModernSharedASIO'
$key=Get-Item -LiteralPath $path
$name=[string]$key.GetValue('LastValidTiming')
if ($name -notmatch '^Timing1\.(.+)\.(\d+)\.(128|256|512|1024)\.([12])\.(\d+)\.(\d+)$') { throw 'Run Calibrate.cmd for this device first.' }
$device=$Matches[1]
$rate=[int]$Matches[2]
$block=$Matches[3]
$data=$key.GetValue($name)
if ($data -isnot [byte[]] -or $data.Length -ne 8) {throw 'No valid output timing.'}
$clock=[BitConverter]::ToUInt32($data,4)
if ($clock -lt [int]$block -or $clock -gt $rate/2) {throw 'Run Calibrate.cmd again after the queue change.'}
$trimName='Trim.'+$name
$old=$key.GetValue($trimName,0)
Write-Host "Last valid profile: $device"
Write-Host "Rate $rate Hz, ASIO block $block, clock $clock frames, current offset $old frames."
Write-Host 'Enter the signed difference between TRUSTED output-only delay and clock, in frames.'
Write-Host 'Never enter line-return latency. Zero clears correction. Empty cancels.'
$value=Read-Host 'Offset'
if ([string]::IsNullOrWhiteSpace($value)) { return }
if ($value -notmatch '^[+-]?\d+$') { throw 'Integer required.' }
$offset=[int]$value
if ([Math]::Abs([long]$offset) -gt $rate/4 -or ([long]$clock+$offset) -lt 1) { throw 'Offset outside allowed range.' }
if ((Read-Host "Apply $offset frames to this profile? Type YES") -cne 'YES') {return}
if ($offset -eq 0) {
    if ($null -ne $key.GetValue($trimName)) { Remove-ItemProperty -LiteralPath $path -Name $trimName }
} else {
    New-ItemProperty -LiteralPath $path -Name $trimName -PropertyType DWord -Value $offset -Force | Out-Null
}
Write-Host 'Saved. Applies next time this calibrated profile is loaded.'
