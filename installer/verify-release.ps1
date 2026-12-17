[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Setup,
    [Parameter(Mandatory)][ValidatePattern('^[a-fA-F0-9]{64}$')][string]$ExpectedPublisherCertificateSha256,
    [Parameter(Mandatory)][ValidatePattern('^[a-fA-F0-9]{64}$')][string]$ExpectedSetupSha256
)
$ErrorActionPreference='Stop'
# Obtain both expectations from the established release channel, not from this candidate file.
$path=[IO.Path]::GetFullPath($Setup)
if($path -notmatch '^[cC]:\\'){throw 'Verify an ordinary C: release file.'}
$check=$path
while($check.Length -gt 3){
    $item=Get-Item -LiteralPath $check -Force
    if($item.Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Incoming setup path is redirected.'}
    $check=[IO.Path]::GetDirectoryName($check)
}
$before=(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
if($before -ne $ExpectedSetupSha256){throw 'Setup bytes differ from the independently published release hash.'}
$report=Get-AuthenticodeSignature -LiteralPath $path
if($report.Status -ne 'Valid' -or !$report.SignerCertificate -or !$report.TimeStamperCertificate){
    throw "Update held: expected a valid publisher-trusted, timestamped Authenticode signature (Windows: $($report.Status))."
}
$sha=[Security.Cryptography.SHA256]::Create()
try{$pin=[BitConverter]::ToString($sha.ComputeHash($report.SignerCertificate.RawData)).Replace('-','')}
finally{$sha.Dispose()}
if($pin -ne $ExpectedPublisherCertificateSha256){throw 'Release signer is not the independent expected ODDTAKE publisher.'}
if((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $before){throw 'Candidate setup changed during verification.'}
[pscustomobject]@{Status='verified';SHA256=$before;PublisherCertificateSHA256=$pin;Signer=$report.SignerCertificate.Subject}
