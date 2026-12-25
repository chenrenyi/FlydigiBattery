param([ValidateSet('Install','Uninstall')][string]$Mode='Install',[switch]$ValidateOnly)
$ErrorActionPreference='Stop'
$serviceName='FlydigiBatteryService'
$productId='a729650a-962c-4b63-9b6a-e98497e6ef05'
$programRoot=[IO.Path]::GetFullPath($env:ProgramFiles)
$installRoot=Join-Path $programRoot 'FlydigiBattery'
$servicePath=Join-Path $installRoot 'FlydigiBatteryService.exe'
$trayPath=Join-Path $installRoot 'FlydigiBattery.exe'
$markerPath=Join-Path $installRoot 'product.json'
$expectedHashes=@{
    'FlydigiBatteryService.exe'='F607C83E996F1DA6A51712A8E8EFFEF727B3B6883A142F33151AA18C2EAED08D'
    'FlydigiBattery.exe'='947F4AC0C3461AE3E82640C4B851AF4C14B818E3D9113898EADB5E71B4BCBD15'
}
if($Mode -eq 'Install'){
    foreach($name in $expectedHashes.Keys){
        if((Get-FileHash -LiteralPath (Join-Path $PSScriptRoot $name) -Algorithm SHA256).Hash -ne $expectedHashes[$name]){throw "Unexpected executable contents: $name"}
    }
}
if($ValidateOnly){Write-Output 'Package validation passed. No service or startup setting was changed.';return}
$identity=[Security.Principal.WindowsIdentity]::GetCurrent()
$principal=New-Object Security.Principal.WindowsPrincipal($identity)
if(-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)){throw 'Administrator confirmation is required to install or remove the collector service.'}
if(Test-Path -LiteralPath $installRoot){
    if(-not (Test-Path -LiteralPath $markerPath)){throw 'The installation directory already exists without this product marker. Nothing was overwritten.'}
    if((Get-Content -LiteralPath $markerPath -Raw | ConvertFrom-Json).productId -ne $productId){throw 'Unexpected product marker. Nothing was overwritten.'}
}
$existing=Get-CimInstance Win32_Service -Filter "Name='$serviceName'" -ErrorAction SilentlyContinue
if($existing -and $existing.PathName.Trim('"') -ne $servicePath){throw 'A different service uses this name. Nothing was changed.'}
$logName=if($Mode -eq 'Install'){'installation.log'}else{'uninstallation.log'}
Start-Transcript -LiteralPath (Join-Path $PSScriptRoot $logName) -Force | Out-Null
try{
    if($existing){
        $service=Get-Service -Name $serviceName
        if($service.Status -ne 'Stopped'){Stop-Service -Name $serviceName -Force;$service.WaitForStatus('Stopped',[TimeSpan]::FromSeconds(15))}
    }
    Get-CimInstance Win32_Process -Filter "Name='FlydigiBattery.exe'" -ErrorAction SilentlyContinue | Where-Object {$_.ExecutablePath -eq $trayPath} | ForEach-Object {Stop-Process -Id $_.ProcessId -Force}
    if($Mode -eq 'Uninstall'){
        if($existing){& "$env:SystemRoot\System32\sc.exe" delete $serviceName;if($LASTEXITCODE -ne 0){throw 'Unable to delete collector service.'}}
        if(Test-Path -LiteralPath $installRoot){
            $resolved=(Resolve-Path -LiteralPath $installRoot).ProviderPath
            if($resolved -ne [IO.Path]::GetFullPath($installRoot) -or (Split-Path -Parent $resolved) -ne $programRoot){throw 'Installation path check failed. Directory was left untouched.'}
            Remove-Item -LiteralPath $resolved -Recurse -Force
        }
        Write-Output 'Collector service and installed program files removed.'
        return
    }
    New-Item -ItemType Directory -Force -Path $installRoot | Out-Null
    $acl=New-Object Security.AccessControl.DirectorySecurity
    $acl.SetAccessRuleProtection($true,$false)
    foreach($sid in @('S-1-5-18','S-1-5-32-544')){
        $account=New-Object Security.Principal.SecurityIdentifier($sid)
        $acl.AddAccessRule((New-Object Security.AccessControl.FileSystemAccessRule($account,'FullControl','ContainerInherit,ObjectInherit','None','Allow')))
    }
    $users=New-Object Security.Principal.SecurityIdentifier('S-1-5-32-545')
    $acl.AddAccessRule((New-Object Security.AccessControl.FileSystemAccessRule($users,'ReadAndExecute','ContainerInherit,ObjectInherit','None','Allow')))
    Set-Acl -LiteralPath $installRoot -AclObject $acl
    foreach($name in $expectedHashes.Keys){
        $target=Join-Path $installRoot $name
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination $target -Force
        if((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne $expectedHashes[$name]){throw 'Installed executable verification failed.'}
    }
    @{productId=$productId;version='0.1.0';service=$serviceName} | ConvertTo-Json | Set-Content -LiteralPath $markerPath -Encoding utf8
    if(-not $existing){New-Service -Name $serviceName -BinaryPathName ('"'+$servicePath+'"') -DisplayName 'Flydigi Battery Collector' -StartupType Automatic | Out-Null}
    else{Set-Service -Name $serviceName -StartupType Automatic}
    & "$env:SystemRoot\System32\sc.exe" description $serviceName 'Read-only battery collection for Flydigi Vader 5S Pro over the existing 2.4 GHz receiver.'
    & "$env:SystemRoot\System32\sc.exe" failure $serviceName reset= 86400 actions= restart/60000/restart/60000/restart/60000
    Start-Service -Name $serviceName
    (Get-Service -Name $serviceName).WaitForStatus('Running',[TimeSpan]::FromSeconds(15))
    Write-Output 'Installation complete. Collector service is running. The tray program can run without elevation.'
}finally{Stop-Transcript | Out-Null}




