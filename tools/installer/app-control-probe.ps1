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

$historic = 'EasyDiffraction-2026.11.14-windows-x86_64-online'
$historicZip = Join-Path $root "$historic.zip"
& curl.exe --fail --location --retry 2 --max-time 120 --output $historicZip `
    "https://github.com/enhantica/edi/releases/download/v2026.11.14/$historic.zip"
if ($LASTEXITCODE) { throw 'Earlier installer download failed' }
Expand-Archive -LiteralPath $historicZip -DestinationPath $root
if ((Get-AuthenticodeSignature (Join-Path $root "$historic.exe")).Status -ne 'NotSigned') {
    throw 'The earlier installer did not match the unsigned release'
}

$template = Join-Path $env:SystemRoot 'schemas\CodeIntegrity\ExamplePolicies\AllowMicrosoft.xml'
$policy = Join-Path $evidence 'policy.xml'
# ConfigCI's Publisher rule for the v26.18 installer, using the intermediate's TBS hash.
$document = [xml](Get-Content -LiteralPath $template -Raw)
$namespace = $document.DocumentElement.NamespaceURI
$signerId = 'ID_SIGNER_ESS_RELEASE'
$signer = $document.CreateElement('Signer', $namespace)
$signer.SetAttribute('ID', $signerId)
$signer.SetAttribute('Name', 'DigiCert Trusted G4 Code Signing RSA4096 SHA384 2021 CA1')
$rootCert = $document.CreateElement('CertRoot', $namespace)
$rootCert.SetAttribute('Type', 'TBS')
$rootCert.SetAttribute('Value', '65B1D4076A89AE273F57E6EEEDECB3EAE129B4168F76FA7671914CDF461D542255C59D9B85B916AE0CA6FC0FCF7A8E64')
$signer.AppendChild($rootCert) | Out-Null
$publisher = $document.CreateElement('CertPublisher', $namespace)
$publisher.SetAttribute('Value', 'European Spallation Source ERIC')
$signer.AppendChild($publisher) | Out-Null
$document.DocumentElement.Signers.AppendChild($signer) | Out-Null
$userSigners = $document.SelectSingleNode(
    "//*[local-name()='SigningScenario' and @Value='12']/*[local-name()='ProductSigners']/*[local-name()='AllowedSigners']"
)
$allowedSigner = $document.CreateElement('AllowedSigner', $namespace)
$allowedSigner.SetAttribute('SignerId', $signerId)
$userSigners.AppendChild($allowedSigner) | Out-Null
$document.Save($policy)
Set-CIPolicyIdInfo -FilePath $policy -PolicyName 'EDI installer probe' -ResetPolicyID | Out-Null
Set-RuleOption -FilePath $policy -Option 0
if (([xml](Get-Content $policy -Raw)).SiPolicy.Rules.Rule.Option -contains 'Enabled:Audit Mode') {
    Set-RuleOption -FilePath $policy -Option 3 -Delete
}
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
    if ($mode -eq 'repaired') {
        $credential = $script:enforcedCredential
        $user = 'EdiProbeenforced'
    } else {
        $user = "EdiProbe$mode"
        $password = ConvertTo-SecureString (([guid]::NewGuid().ToString()) + 'aA1!') -AsPlainText -Force
        New-LocalUser -Name $user -Password $password | Out-Null
        $usersGroup = Get-LocalGroup -SID 'S-1-5-32-545'
        if ((Get-LocalGroupMember -Group $usersGroup).Name -notcontains "$env:COMPUTERNAME\$user") {
            Add-LocalGroupMember -Group $usersGroup -Member $user
        }
        $credential = New-Object System.Management.Automation.PSCredential("$env:COMPUTERNAME\$user", $password)
        if ($mode -eq 'enforced') { $script:enforcedCredential = $credential }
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
call :probe > "{3}\probe.log" 2>&1
set probeExit=%errorlevel%
> "{3}\exit.txt" echo %probeExit%
exit /b %probeExit%
:probe
setlocal
set "PATH=%SystemRoot%\System32;%SystemRoot%"
whoami /all
whoami | findstr /i /l "\{0}" >nul || exit /b 210
whoami /groups | findstr /l "S-1-5-32-544" >nul && exit /b 215
if /i not "%USERNAME%"=="{0}" exit /b 214
set "target=%LOCALAPPDATA%\Programs\EasyDiffraction"
echo Target: %target%
"{1}\unsigned-probe.exe"
echo Unsigned control exit: %errorlevel%
if /i "{4}"=="enforced" "{1}\{5}.exe" --help
if /i "{4}"=="repaired" goto launch
if exist "%target%" exit /b 211
"{1}\{2}" --accept-licenses --default-answer --confirm-command install org.easydiffraction.app.assistant org.easydiffraction.app.voice
set code=%errorlevel%
echo Installer exit: %code%
if not "%code%"=="0" exit /b %code%
:launch
if not exist "%target%\bin\EasyDiffraction.exe" exit /b 212
if not exist "%target%\MaintenanceTool.exe" exit /b 213

"%target%\MaintenanceTool.exe" --default-answer list
set code=%errorlevel%
echo Maintenance tool exit: %code%
if not "%code%"=="0" exit /b %code%
"%target%\bin\EasyDiffraction.exe" --testmode "{3}\smoke"
set code=%errorlevel%
echo App smoke exit: %code%
exit /b %code%
'@ -f $user, $root, $name, $output, $mode, $historic | Set-Content -LiteralPath $batch -Encoding Ascii

    $log = Join-Path $evidence "$mode.log"
    $probeLog = Join-Path $output 'probe.log'
    $process = Start-Process -FilePath "$env:SystemRoot\System32\cmd.exe" -ArgumentList '/d', '/c', $batch `
        -Credential $credential -LoadUserProfile -WorkingDirectory $output -PassThru
    if (-not $process.WaitForExit(300000)) {
        & taskkill.exe /t /f /pid $process.Id | Write-Host
        if (Test-Path $probeLog) {
            Copy-Item $probeLog $log
            Get-Content $log | Write-Host
        }
        Write-Host "$mode standard-user probe timed out"
        return 124
    }
    Copy-Item $probeLog $log
    Get-Content $log | Write-Host
    $probeExit = [int](Get-Content -LiteralPath (Join-Path $output 'exit.txt') -Raw)
    if ($mode -eq 'baseline' -and $probeExit -eq 0) {
        $target = (Select-String -Path $log -Pattern '^Target: (.+)$').Matches.Groups[1].Value
        $maintenance = Join-Path $target 'MaintenanceTool.exe'
        if ((Get-FileHash -LiteralPath $maintenance).Hash -ne '1bb772421859100690f6540256f7b4a4103f851c2d0db92177ca3bb9cad97934') {
            throw 'The installed maintenance tool differs from the signed release component'
        }
        Get-ChildItem -LiteralPath $target -Recurse -File | Where-Object { $_.Extension -in '.dll', '.exe' } |
            ForEach-Object {
                $imageSignature = Get-AuthenticodeSignature -LiteralPath $_.FullName
                [pscustomobject]@{
                    Path = $_.FullName.Substring($target.Length + 1)
                    Status = $imageSignature.Status
                    Publisher = $imageSignature.SignerCertificate.Subject
                    TimeStamper = $imageSignature.TimeStamperCertificate.Subject
                }
            } | Export-Csv -NoTypeInformation (Join-Path $evidence 'installed-signatures.csv')
    }
    $smoke = Join-Path $output 'smoke\result.json'
    if (Test-Path $smoke) {
        Copy-Item $smoke (Join-Path $evidence "$mode-smoke.json")
        Get-Content $smoke | Write-Host
    }
    if ($probeExit -eq 0 -and (-not (Test-Path $smoke) -or -not (Get-Content $smoke -Raw | ConvertFrom-Json).passed)) {
        throw "$mode did not produce a passing application smoke receipt"
    }
    Write-Host "$mode exit: $probeExit"
    return $probeExit
}

$channel = 'Microsoft-Windows-CodeIntegrity/Operational'
& wevtutil.exe sl $channel /e:true
if ($LASTEXITCODE) { throw 'Cannot enable the Code Integrity event log' }
if ((Invoke-StandardUserProbe 'baseline') -ne 0) { throw 'Install or launch without App Control failed' }
$citool = Join-Path $env:SystemRoot 'System32\CiTool.exe'
function Invoke-EnforcedProbe($mode, $cip, $id) {
    $start = Get-Date
    try {
        & $citool --update-policy $cip --json | Write-Host
        if ($LASTEXITCODE) { throw 'App Control policy deployment failed' }
        $active = & $citool --list-policies --json
        if ($LASTEXITCODE) { throw 'Cannot list active policies' }
        $active | Set-Content (Join-Path $evidence "$mode-policies.json")
        $live = ($active | ConvertFrom-Json).Policies | Where-Object {
            ([guid]$_.PolicyID) -eq ([guid]$id) -and $_.IsEnforced -eq 'True'
        }
        if (-not $live) { throw 'The probe policy is not enforced' }
        $result = Invoke-StandardUserProbe $mode
    } finally {
        $events = @(Get-WinEvent -FilterHashtable @{
            LogName = $channel; StartTime = $start; ID = 3033, 3077, 3089, 3099
        } -ErrorAction SilentlyContinue)
        $events | ForEach-Object { $_.ToXml() } | Set-Content (Join-Path $evidence "$mode-code-integrity.xml")
        $events | Where-Object { $_.Message -match 'EdiAppControl|EasyDiffraction' } |
            Format-List TimeCreated, Id, ActivityId, Message | Out-String | Write-Host
        & $citool --remove-policy $id --json | Write-Host
        if ($LASTEXITCODE) { throw 'App Control policy removal failed' }
    }
    if (-not ($events | Where-Object { $_.Id -eq 3077 -and $_.Message -match 'unsigned-probe.exe' })) {
        throw 'The policy did not produce the expected block for the unsigned control'
    }
    if ($mode -eq 'enforced' -and -not ($events | Where-Object {
        $_.Id -eq 3077 -and $_.Message -like "*$historic.exe*"
    })) {
        throw 'No App Control block for the unsigned earlier installer'
    }
    $appBlocks = @($events | Where-Object {
        $_.Id -eq 3077 -and $_.Message -match 'EasyDiffraction.exe'
    })
    if ($mode -eq 'enforced' -and -not $appBlocks) { throw 'No App Control block for the published app' }
    if ($mode -eq 'repaired' -and $appBlocks) { throw 'App Control still blocks part of the repaired app' }
    return $result
}

$result = Invoke-EnforcedProbe 'enforced' $binary $policyId
if ($result -eq 0) { throw 'The published payload did not reproduce the block' }
$target = (Select-String -Path (Join-Path $evidence 'enforced.log') -Pattern '^Target: (.+)$').Matches.Groups[1].Value
if (-not $target -or -not (Test-Path (Join-Path $target 'bin\EasyDiffraction.exe'))) {
    throw 'The installer did not leave an application to recheck'
}

$certificate = New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=EDI App Control test signer' `
    -CertStoreLocation 'Cert:\CurrentUser\My' -KeyAlgorithm RSA -KeyLength 3072
$publicCert = Join-Path $root 'test-signer.cer'
Export-Certificate -Cert $certificate -FilePath $publicCert | Out-Null
Import-Certificate -FilePath $publicCert -CertStoreLocation 'Cert:\LocalMachine\Root' | Out-Null
python "$PSScriptRoot/app-control-probe.py" $target $certificate.Thumbprint
if ($LASTEXITCODE) { throw 'Signing the probe payload failed' }

$repairPolicy = Join-Path $evidence 'repaired-policy.xml'
Copy-Item $policy $repairPolicy
Add-SignerRule -FilePath $repairPolicy -CertificatePath $publicCert -User
Set-CIPolicyIdInfo -FilePath $repairPolicy -PolicyName 'EDI installer probe repair' -ResetPolicyID | Out-Null
$repairId = ([xml](Get-Content $repairPolicy -Raw)).SiPolicy.PolicyID
$repairBinary = Join-Path $root "$repairId.cip"
ConvertFrom-CIPolicy -XmlFilePath $repairPolicy -BinaryFilePath $repairBinary | Out-Null
if ((Invoke-EnforcedProbe 'repaired' $repairBinary $repairId) -ne 0) {
    throw 'The repaired payload failed with App Control enforced'
}
