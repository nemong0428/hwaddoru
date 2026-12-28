# Offline checks for the private Windows plug-in setup helper.
# Run with PowerShell 5.1 or later. No downloads, UI, or vendor binaries are run.
[CmdletBinding()]
param(
    [string]$Supermassive,
    [string]$OTT
)
$ErrorActionPreference = 'Stop'
$scriptPath = Join-Path $PSScriptRoot '../../windows/PrivatePlugins.ps1'
. $scriptPath
$super = Get-PluginSpec 'supermassive'
$compressor = Get-PluginSpec 'ott'
$testRoot = Join-Path ([IO.Path]::GetTempPath()) ('Hwaddoru-test-' + [Guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($testRoot)
try {
    $directory = Join-Path $testRoot '화또루 [mac & win] space'
    $folder = Join-Path $directory 'PrivatePlugins'
    if ((Test-ExistingPlugin $super $folder) -or [IO.Directory]::Exists($folder)) { throw 'Unexpected folder' }
    # Check a canceled operation with a stub instead of displaying the actual dialog.
    function Show-Consent($Spec) { return 'Cancel' }
    if ((Add-PrivatePlugin $super $folder) -ne 2 -or [IO.Directory]::Exists($folder)) { throw 'Cancel wrote files' }
    $fixture = Join-Path $testRoot 'test-data'
    [IO.File]::WriteAllText($fixture, 'data')
    $test = @{File = 'fixture.vst3'; Hash = (Get-FileHash -LiteralPath $fixture -Algorithm SHA256).Hash}
    $refused = $false
    try { Copy-VerifiedPlugin $super $fixture $folder } catch { $refused = $true }
    if (!$refused -or [IO.Directory]::Exists($folder)) { throw 'Invalid data accepted' }
    Copy-VerifiedPlugin $test $fixture $folder
    Copy-VerifiedPlugin $test $fixture $folder
    if (!(Test-ExistingPlugin $test $folder)) { throw 'Copy failed' }
    $dest = Join-Path $folder $test.File
    [IO.File]::WriteAllText($dest, 'user-data')
    $refused = $false
    try { Copy-VerifiedPlugin $test $fixture $folder } catch { $refused = $true }
    if (!$refused -or [IO.File]::ReadAllText($dest) -ne 'user-data') { throw 'Overwrote user data' }
    if ($Supermassive) {
        Copy-VerifiedPlugin $super $Supermassive $folder
        if (!(Test-ExistingPlugin $super $folder)) { throw 'Supermassive verification failed' }
    }
    if ($OTT) {
        Copy-VerifiedPlugin $compressor $OTT $folder
        if (!(Test-ExistingPlugin $compressor $folder)) { throw 'OTT verification failed' }
    }
    if (@(Get-ChildItem -LiteralPath $folder -Filter '*.tmp').Count -ne 0) { throw 'Staging file leaked' }
    'PrivatePlugins offline checks passed.'
} finally { [IO.Directory]::Delete($testRoot, $true) }
