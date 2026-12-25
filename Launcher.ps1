param([ValidateSet('Install','Uninstall')][string]$Mode='Install')
$ErrorActionPreference='Stop'
$script=Join-Path $PSScriptRoot 'Install.ps1'
$process=Start-Process -FilePath "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" -ArgumentList @('-NoProfile','-File',('"'+$script+'"'),'-Mode',$Mode) -Verb RunAs -WindowStyle Hidden -PassThru -Wait
if($process.ExitCode -ne 0){throw 'The operation did not finish successfully. See installation.log or uninstallation.log in this folder.'}
$tray=Join-Path $env:ProgramFiles 'FlydigiBattery\FlydigiBattery.exe'
if($Mode -eq 'Install'){Start-Process -FilePath $tray -ArgumentList '--autostart'}
else{
    $runPath='HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
    $value=(Get-ItemProperty -LiteralPath $runPath -Name FlydigiBattery -ErrorAction SilentlyContinue).FlydigiBattery
    if($value -eq ('"'+$tray+'"')){Remove-ItemProperty -LiteralPath $runPath -Name FlydigiBattery}
}
