#requires -Version 5.1
# User-initiated, per-copy setup. Never include the downloaded files in a release.
[CmdletBinding()]
param([string]$Archive)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'
$url = 'https://mu-station.chillout.jp/plugins/FAMISYNTH-II/FAMISYNTH-II_Win64bitVST3.zip'
$expected = '33c4190877707a4dc54ae749fe4b5ef61ea95a6adee8e502df507bf4ad888b66'

function Get-VerifiedArchive {
    if ($Archive) {
        $bytes = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $Archive).ProviderPath)
    } else {
        [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
        $client = New-Object Net.WebClient
        try {
            $bytes = $client.DownloadData([Uri]$url)
        } finally { $client.Dispose() }
    }
    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        $digest = [BitConverter]::ToString($sha.ComputeHash($bytes)).Replace('-', '')
    } finally { $sha.Dispose() }
    if ($digest -ne $expected) {
        throw '공식 3.0.4 ZIP과 SHA-256이 일치하지 않아 압축을 풀지 않았습니다.'
    }
    return ,$bytes
}

# Match app/tools/fetch_famisynth.py. Never use a ZIP directory as an output path.
function Get-OutputName([string]$Entry) {
    if ($Entry.EndsWith('/')) { return }
    $name = $Entry.Substring($Entry.LastIndexOf('/') + 1)
    if ($name -match '[\\:]' -or $name -in @('.', '..')) { throw '잘못된 ZIP 경로입니다.' }
    if ($Entry.Contains('/into VST3 folder/FAMISYNTH-II/')) { return $name }
    if ($name.EndsWith('.vstpreset')) { return "Presets/$name" }
    if ($name.EndsWith('.pdf')) { return 'How to install - mu-station.pdf' }
}

function Expand-Instrument([byte[]]$Data, [string]$Folder) {
    Add-Type -AssemblyName System.IO.Compression
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $stream = [IO.MemoryStream]::new($Data, $false)
    try {
        $zip = [IO.Compression.ZipArchive]::new($stream, [IO.Compression.ZipArchiveMode]::Read)
        try {
            [void][IO.Directory]::CreateDirectory((Join-Path $Folder 'Presets'))
            foreach ($entry in $zip.Entries) {
                $name = Get-OutputName $entry.FullName
                if ($name) {
                    [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $Folder $name), $false)
                }
            }
        } finally { $zip.Dispose() }
    } finally { $stream.Dispose() }
    $instrument = Join-Path $Folder 'FAMISYNTH-II.vst3'
    if ((Get-FileHash -LiteralPath $instrument -Algorithm SHA256).Hash -ne
        '0bb4411ed1333cbd71ff45bc89af10e5633006ae3346ce71da25ac96380ff0f8') {
        throw 'VST3 파일을 확인할 수 없습니다.'
    }
}

try {
    if (!(Test-Path -LiteralPath (Join-Path $PSScriptRoot 'Hwaddoru.exe') -PathType Leaf)) {
        throw 'ZIP 전체를 푼 뒤 Hwaddoru.exe 옆에서 실행하세요.'
    }
    $instruments = Join-Path $PSScriptRoot 'Instruments'
    $parent = Get-Item -LiteralPath $instruments -Force
    if (!$parent.PSIsContainer -or ($parent.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw '화또루의 Instruments 폴더를 확인하세요. 링크는 사용할 수 없습니다.'
    }
    $destination = Join-Path $instruments 'FAMISYNTH-II'
    if (Test-Path -LiteralPath $destination) {
        throw 'Instruments\FAMISYNTH-II가 이미 있어 변경하지 않았습니다.'
    }

    Write-Host 'mu-station FAMISYNTH-II 3.0.4 · Windows x64'
    Write-Host '공식 안내와 이용 조건을 먼저 확인하세요.'
    Write-Host 'https://mu-station.chillout.jp/plugins/FAMISYNTH-II/index.html'
    if ($Archive) { Write-Host "지정한 ZIP을 사용합니다. $Archive" }
    else { Write-Host "공식 ZIP을 다운로드합니다. $url" }
    Write-Host '화또루의 Instruments\FAMISYNTH-II에 악기, 모듈, 프리셋과 안내서를 풉니다.'
    Write-Host '시스템에는 설치하지 않습니다. 내려받은 폴더는 재배포하지 마세요.'
    $answer = Read-Host '이용 조건에 동의하고 사용할 권한이 있으면 Y를 입력하세요. 그 외에는 취소됩니다'
    if ($answer -ne 'Y') { exit 2 }

    $data = Get-VerifiedArchive
    $stage = Join-Path $instruments ('.fami-' + [Guid]::NewGuid().ToString('N'))
    try {
        Expand-Instrument $data $stage
        [IO.Directory]::Move($stage, $destination)
    } finally {
        if ([IO.Directory]::Exists($stage)) { [IO.Directory]::Delete($stage, $true) }
    }
    Write-Host '악기 준비 완료. 화또루를 다시 열고 FAMISYNTH-II를 선택하세요.'
    exit 0
} catch {
    Write-Host $_.Exception.Message -ForegroundColor Red
    exit 1
}
