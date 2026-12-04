$ErrorActionPreference = 'Stop'
$root = Join-Path $env:SystemDrive 'EdiAppControl'
$evidence = Join-Path $env:RUNNER_TEMP 'app-control-evidence'
New-Item -ItemType Directory -Path $root, $evidence | Out-Null
$version = '26.18'
$name = "EasyDiffraction-Offline-$version-Windows-x64.exe"
$installer = Join-Path $root $name
$url = "https://github.com/enhantica/edi/releases/download/v$version/$name"
& curl.exe --fail --location --retry 2 --max-time 300 --output $installer $url
if ($LASTEXITCODE) { throw 'Installer download failed' }
$signature = Get-AuthenticodeSignature $installer
$signature | Format-List Status, StatusMessage, SignerCertificate, TimeStamperCertificate | Out-String | Write-Host
if ($signature.Status -ne 'Valid' -or -not $signature.TimeStamperCertificate) {
    throw 'The published installer has no valid timestamped signature'
}
Set-Content -LiteralPath "${installer}:Zone.Identifier" -Value "[ZoneTransfer]`r`nZoneId=3`r`nHostUrl=$url"

$template = Join-Path $env:SystemRoot 'schemas\CodeIntegrity\ExamplePolicies\AllowMicrosoft.xml'
$policy = Join-Path $evidence 'policy.xml'
$publisher = New-CIPolicyRule -DriverFilePath $installer -Level Publisher
if (-not $publisher) { throw 'Could not create an installer publisher rule' }
$publisher | Format-List | Out-String | Write-Host
Merge-CIPolicy -PolicyPaths $template -Rules $publisher -OutputFilePath $policy | Out-Null
Set-CIPolicyIdInfo -FilePath $policy -PolicyName 'EDI installer probe' -ResetPolicyID | Out-Null
Set-RuleOption -FilePath $policy -Option 0
Set-RuleOption -FilePath $policy -Option 3 -Delete
Set-RuleOption -FilePath $policy -Option 6
Set-RuleOption -FilePath $policy -Option 11
Set-RuleOption -FilePath $policy -Option 16
$policyId = ([xml](Get-Content $policy -Raw)).SiPolicy.PolicyID
if (-not $policyId) { throw 'Could not read the App Control policy ID' }
$binary = Join-Path $root "$policyId.cip"
ConvertFrom-CIPolicy -XmlFilePath $policy -BinaryFilePath $binary | Out-Null

Add-Type -TypeDefinition 'public class Probe { public static int Main() { return 0; } }' `
    -OutputAssembly (Join-Path $root 'unsigned-probe.exe') -OutputType ConsoleApplication
if ((Get-AuthenticodeSignature (Join-Path $root 'unsigned-probe.exe')).Status -ne 'NotSigned') {
    throw 'The unsigned control unexpectedly has a signature'
}

function Invoke-StandardUserProbe($mode) {
    $user = "EdiProbe$mode"
    $password = ConvertTo-SecureString (([guid]::NewGuid().ToString()) + 'aA1!') -AsPlainText -Force
    New-LocalUser -Name $user -Password $password | Out-Null
    $usersGroup = Get-LocalGroup -SID 'S-1-5-32-545'
    if ((Get-LocalGroupMember -Group $usersGroup).Name -notcontains "$env:COMPUTERNAME\$user") {
        Add-LocalGroupMember -Group $usersGroup -Member $user
    }
    $admins = Get-LocalGroupMember -SID 'S-1-5-32-544'
    if ($admins.Name -contains "$env:COMPUTERNAME\$user") { throw "$user is an administrator" }

    $output = Join-Path $root $mode
    New-Item -ItemType Directory $output | Out-Null
    & icacls.exe $output /grant "${user}:(OI)(CI)M" | Out-Null
    if ($LASTEXITCODE) { throw "Cannot grant $user access to the probe output" }
    $batch = Join-Path $output 'probe.cmd'
    @'
@echo off
setlocal
set "PATH=%SystemRoot%\System32;%SystemRoot%"
set QT_QPA_PLATFORM=offscreen
set QT_QUICK_BACKEND=software
whoami /all
whoami | findstr /i /l "\{0}" >nul || exit /b 210
if /i not "%USERNAME%"=="{0}" exit /b 214
set "target=%LOCALAPPDATA%\Programs\EasyDiffraction"
echo Target: %target%
if exist "%target%" exit /b 211

"{1}\unsigned-probe.exe"
echo Unsigned control exit: %errorlevel%
"{1}\{2}" --accept-licenses --default-answer --confirm-command install org.easydiffraction.app.assistant org.easydiffraction.app.voice
set code=%errorlevel%
echo Installer exit: %code%
if not "%code%"=="0" exit /b %code%
if not exist "%target%\bin\EasyDiffraction.exe" exit /b 212
if not exist "%target%\MaintenanceTool.exe" exit /b 213

"%target%\bin\EasyDiffraction.exe" --testmode "{3}\smoke"
set code=%errorlevel%
echo App smoke exit: %code%
if not "%code%"=="0" exit /b %code%
"%target%\MaintenanceTool.exe" --default-answer list
set code=%errorlevel%
echo Maintenance tool exit: %code%
exit /b %code%
'@ -f $user, $root, $name, $output | Set-Content -LiteralPath $batch -Encoding Ascii

    $credential = New-Object System.Management.Automation.PSCredential("$env:COMPUTERNAME\$user", $password)
    $log = Join-Path $evidence "$mode.log"
    $err = Join-Path $evidence "$mode.stderr.log"
    $process = Start-Process -FilePath "$env:SystemRoot\System32\cmd.exe" -ArgumentList '/d', '/c', $batch `
        -Credential $credential -LoadUserProfile -WorkingDirectory $output -PassThru `
        -RedirectStandardOutput $log -RedirectStandardError $err
    if (-not $process.WaitForExit(300000)) {
        & taskkill.exe /t /f /pid $process.Id
        throw "$mode standard-user probe timed out"
    }
    Get-Content $log | Write-Host
    Get-Content $err | Write-Host
    $process.Refresh()
    $smoke = Join-Path $output 'smoke\result.json'
    if (Test-Path $smoke) {
        Copy-Item $smoke (Join-Path $evidence "$mode-smoke.json")
        Get-Content $smoke | Write-Host
    }
    if ($process.ExitCode -eq 0 -and (-not (Test-Path $smoke) -or -not (Get-Content $smoke -Raw | ConvertFrom-Json).passed)) {
        throw "$mode did not produce a passing application smoke receipt"
    }
    Write-Host "$mode exit: $($process.ExitCode)"
    return $process.ExitCode
}

$channel = 'Microsoft-Windows-CodeIntegrity/Operational'
& wevtutil.exe sl $channel /e:true
if ($LASTEXITCODE) { throw 'Cannot enable the Code Integrity event log' }
if ((Invoke-StandardUserProbe 'baseline') -ne 0) { throw 'Install or launch without App Control failed' }
$start = Get-Date
$citool = Join-Path $env:SystemRoot 'System32\CiTool.exe'
try {
    & $citool --update-policy $binary --json
    if ($LASTEXITCODE) { throw 'App Control policy deployment failed' }
    $active = & $citool --list-policies --json
    $active | Set-Content (Join-Path $evidence 'active-policies.json')
    $live = ($active | ConvertFrom-Json).Policies | Where-Object {
        $_.PolicyID.Trim('{}') -eq $policyId.Trim('{}') -and $_.IsEnforced
    }
    if ($LASTEXITCODE -or -not $live) { throw 'The probe policy is not enforced' }
    $result = Invoke-StandardUserProbe 'enforced'
} finally {
    $events = @(Get-WinEvent -FilterHashtable @{
        LogName = $channel; StartTime = $start; ID = 3033, 3077, 3089, 3099
    } -ErrorAction SilentlyContinue)
    $events | ForEach-Object { $_.ToXml() } | Set-Content (Join-Path $evidence 'code-integrity.xml')
    $events | Where-Object { $_.Message -match 'EdiAppControl|EasyDiffraction' } |
        Format-List TimeCreated, Id, ActivityId, Message | Out-String | Write-Host
    & $citool --remove-policy $policyId --json
    if ($LASTEXITCODE) { throw 'App Control policy removal failed' }
}
if (-not ($events | Where-Object { $_.Id -eq 3077 -and $_.Message -match 'unsigned-probe.exe' })) {
    throw 'The policy did not produce the expected block for the unsigned control'
}
if ($result -ne 0) { throw 'Install or launch failed with App Control enforced' }
