[CmdletBinding(DefaultParameterSetName='Signed')]
param(
    [Parameter(Mandatory)][string]$ReleaseRoot,
    [Parameter(Mandatory)][string]$PayloadSpec,
    [Parameter(Mandatory)][ValidatePattern('^[0-9]{1,4}(\.[0-9]{1,4}){1,3}([-.][a-zA-Z0-9]{1,16})?$')][string]$Version,
    [Parameter(Mandatory)][string]$NewBuildFolder,
    [Parameter(Mandatory,ParameterSetName='Signed')][ValidatePattern('^[a-fA-F0-9]{64}$')][string]$PublisherCertificateSha256,
    [Parameter(Mandatory,ParameterSetName='UnsignedLocal')][switch]$UnsignedLocalOnly,
    [Parameter(Mandatory,ParameterSetName='Fixture')][switch]$Fixture
)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression,System.IO.Compression.FileSystem
$utf8=New-Object Text.UTF8Encoding($false)
$maxFile=128MB
$maxTotal=512MB
$seen=New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
$rows=New-Object 'System.Collections.Generic.List[object]'

function Local([string]$location){
    $p=[IO.Path]::GetFullPath($location)
    if($p -notmatch '^[cC]:\\') {throw "Use an ordinary local C: path: $location"}
    return $p
}
function NoRedirect([string]$location){
    $now=Local $location
    while($now -and $now.Length -gt 3){
        $obj=Get-Item -LiteralPath $now -Force -ErrorAction SilentlyContinue
        if($obj -and ($obj.Attributes -band [IO.FileAttributes]::ReparsePoint)){
            throw "Release paths may not be redirected: $now"
        }
        $now=[IO.Path]::GetDirectoryName($now)
    }
}
function Rel([string]$part){
    if(!$part -or $part.Length -gt 220 -or $part.Contains('\')){throw "Invalid relative path: $part"}
    foreach($seg in $part.Split('/')){
        if($seg -notmatch '^[a-zA-Z0-9_. -]{1,120}$' -or $seg.StartsWith(' ') -or
           $seg.EndsWith(' ') -or $seg.EndsWith('.') -or
           $seg -match '^(con|prn|aux|nul|com[0-9]|lpt[0-9])(\.|$)'){
            throw "Unsafe package component: $seg"
        }
    }
    return $part
}
function Hash([string]$file){ return (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant() }
function BuildPart([string]$label,[string]$kind,[string]$out,[string]$info,[string]$bundle){
    $csc=Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
    if(!(Test-Path -LiteralPath $csc -PathType Leaf)){throw 'Windows .NET Framework SDK compiler is missing.'}
    $opts=@('/nologo','/optimize+','/platform:x64','/r:System.Drawing.dll','/r:System.Windows.Forms.dll',
             '/r:System.IO.Compression.dll','/r:System.IO.Compression.FileSystem.dll','/r:Microsoft.CSharp.dll',('/out:'+$out))
    $opts+=('/target:'+$kind)
    if($label){$opts+=('/define:'+$label)}
    if($bundle){$opts+=('/resource:'+$bundle+',ODDTAKERelease')}
    if($kind -eq 'winexe'){$opts+=('/win32manifest:'+(Join-Path $PSScriptRoot 'as-invoker.manifest'))}
    & $csc @opts (Join-Path $PSScriptRoot 'Setup.cs') $info
    if($LASTEXITCODE -ne 0){throw "Compilation failed: $label"}
}
function Info([string]$file,[string]$cert,[string]$manifest){
    $template='static class BuildInfo {public const string Version="{0}";public const string Publisher="{1}";public const string ManifestHash="{2}";}'
    $body=$template.Replace('{0}',$Version).Replace('{1}',$cert).Replace('{2}',$manifest)
    [IO.File]::WriteAllText($file,$body,$utf8)
}
function AddRow([string]$from,[string]$target,[string]$expected){
    $target=Rel $target
    if(!$seen.Add($target)){throw "Duplicate/case-colliding payload destination: $target"}
    NoRedirect $from
    $info=Get-Item -LiteralPath $from -Force
    if($info.PSIsContainer -or $info.Length -lt 1 -or $info.Length -gt $maxFile){throw "Not a bounded runtime file: $from"}
    $actual=Hash $from
    if($actual -ne $expected.ToLowerInvariant()){throw "Curated runtime source changed: $from"}
    $rows.Add([pscustomobject]@{Source=$from;Install=$target;Bytes=$info.Length;Sha=$actual})
}
$root=(Local $ReleaseRoot).TrimEnd('\')
$build=(Local $NewBuildFolder).TrimEnd('\')
$specPath=Local $PayloadSpec
NoRedirect $root; NoRedirect $build; NoRedirect $specPath
if(!(Test-Path -LiteralPath $root -PathType Container)){throw 'The approved release root is missing.'}
if(Test-Path -LiteralPath $build){throw 'Choose a new build folder; nothing will overwrite an earlier package.'}
if($build.StartsWith($root+'\',[StringComparison]::OrdinalIgnoreCase) -or $build -eq $root){
    throw 'Build output must be separate from the approved release files.'
}
$spec=Get-Item -LiteralPath $specPath
if($spec.PSIsContainer -or $spec.Length -gt 256KB){throw 'Payload spec must be a small ordinary JSON array.'}
$inputs=@((Get-Content -LiteralPath $specPath -Raw -Encoding UTF8|ConvertFrom-Json))
if(!$inputs.Count -or $inputs.Count -gt 1498){throw 'Runtime manifest is incomplete or too large.'}
foreach($row in $inputs){
    if(!$row -or $row.sha256 -notmatch '^[a-fA-F0-9]{64}$'){throw 'Each runtime input needs a source, install path, and curated SHA-256.'}
    $source=Rel $row.source
    $dest=Rel $row.install
    foreach($part in @($source,$dest)){
        if($part -match '(^|/)(cache|models|projects|runs|output|tests|experiments|__pycache__|\.git|\.codex)(/|$)' -or
           $part -match '\.(gguf|safetensors|ckpt|onnx|npy|npz|pth|pkl|pfx|p12|key|log|mp4|wav|pyc|obj|ps1|cmd|bat)$'){
            throw "Do not bundle development data, media, installers, model weights, or secrets: $part"
        }
        if($part.StartsWith('temp/',[StringComparison]::OrdinalIgnoreCase) -and
           $part -notmatch '^temp/(scene-preparation-build|native-dialogue-assembly|render-settings-build|device-capability-build|one-prompt-build)/Release/[a-zA-Z0-9_.-]+\.(exe|dll)$'){
            throw "Only explicit native runtime executables or DLLs may be bundled under temp/: $part"
        }
    }
    if($dest -ieq 'ODDTAKE.exe' -or $dest -ilike 'Installer/*' -or $dest -ieq 'release-manifest.tsv'){throw "Reserved package destination: $dest"}
    AddRow (Join-Path $root $source) $dest $row.sha256
}
if(!$seen.Contains('gui/bin/ODDTAKE.exe')) {throw 'Expected gui/bin/ODDTAKE.exe runtime entry is missing.'}
if($Fixture -and !(Test-Path -LiteralPath (Join-Path $root 'fixture.marker') -PathType Leaf)){
    throw 'A synthetic fixture must be explicitly identified in its source folder.'
}
New-Item -ItemType Directory -Path $build | Out-Null
$info=Join-Path $build 'BuildInfo.cs'
$cert=if($PublisherCertificateSha256){$PublisherCertificateSha256.ToLowerInvariant()}else{'LOCAL-UNSIGNED'}
Info $info $cert ''
$uninstaller=Join-Path $build 'Uninstall ODDTAKE.exe'
$launcher=Join-Path $build 'ODDTAKE.exe'
BuildPart 'UNINSTALLER' 'winexe' $uninstaller $info ''
BuildPart 'LAUNCHER' 'winexe' $launcher $info ''
AddRow $uninstaller 'Installer/Uninstall ODDTAKE.exe' (Hash $uninstaller)
AddRow $launcher 'ODDTAKE.exe' (Hash $launcher)
if(($rows|Measure-Object -Property Bytes -Sum).Sum -gt $maxTotal){throw 'The payload exceeds its 512 MiB cap; bundle fewer optional files.'}
$sorted=@($rows|Sort-Object Install)
$manifest=Join-Path $build 'release-manifest.tsv'
$lines=@($sorted|ForEach-Object {$_.Sha+[char]9+$_.Bytes+[char]9+$_.Install})
[IO.File]::WriteAllText($manifest, ($lines -join [char]10)+[char]10,$utf8)
$manifestHash=Hash $manifest
$zipPath=Join-Path $build 'release-payload.zip'
$archive=[IO.Compression.ZipFile]::Open($zipPath,[IO.Compression.ZipArchiveMode]::Create)
try{
    $null=[IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive,$manifest,'release-manifest.tsv')
    foreach($row in $sorted){
        if((Hash $row.Source) -ne $row.Sha){throw "File changed before packing: $($row.Source)"}
        $null=[IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive,$row.Source,$row.Install)
        if((Hash $row.Source) -ne $row.Sha){throw "File changed while packing: $($row.Source)"}
    }
}finally{$archive.Dispose()}
Info $info $cert $manifestHash
$setupPath=Join-Path $build $(if($Fixture){'ODDTAKE Setup Fixture.exe'}else{'ODDTAKE Setup.exe'})
if($Fixture){BuildPart 'FIXTURE' 'exe' $setupPath $info $zipPath}
else{BuildPart '' 'winexe' $setupPath $info $zipPath}
$kind=if($Fixture){'isolated fixture only'}elseif($UnsignedLocalOnly){'unsigned local build only'}else{'awaits trusted Authenticode signature'}
$report=[pscustomobject]@{kind=$kind;version=$Version;files=$sorted.Count;manifest_sha256=$manifestHash;
                         payload_sha256=(Hash $zipPath);setup_sha256=(Hash $setupPath);publisher_pin=$cert;bundle=$setupPath}
$report|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $build 'build-report.json') -Encoding UTF8
$report
