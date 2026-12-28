#requires -Version 5.1
# Hwaddoru Windows x64 — 플러그인별 사용 약관(EULA)을 먼저 확인하고 동의하세요.
# Run next to Hwaddoru.exe. Never ship anyone's PrivatePlugins directory.
[CmdletBinding()]
param([ValidateSet('ott','supermassive','both')][string]$Plugin = 'both')
Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

function Get-PluginSpec([string]$Name) {
    if ($Name -eq 'supermassive') {
        return @{
            Id = 'supermassive'
            Title = 'Valhalla Supermassive 6.0.1'
            Product = 'https://valhalladsp.com/shop/reverb/valhalla-supermassive/'
            Terms = 'https://valhalladsp.com/policies/'
            TermsLabel = 'Valhalla DSP 사용 약관 (EULA)'
            Extractor = 'innoextract 1.9'
            Source = 'https://valhallaproduction.s3.us-west-2.amazonaws.com/supermassive/ValhallaSupermassiveWin_V6_0_1.zip'
            SourceHash = '60e39b3628c7f6e0fe5f0e5e5a34e96badcfa5a314b2e0621f5712c31d32c1a6'
            File = 'ValhallaSupermassive.vst3'
            Hash = '65385106a3a2c78857c45ed9cf560dfd3b3e5aff83efa42a73131af3100c523d'
        }
    }
    if ($Name -eq 'ott') {
        return @{
            Id = 'ott'
            Title = 'Xfer Records OTT 1.37'
            Product = 'https://xferrecords.com/freeware'
            Terms = 'https://xferrecords.com/freeware'
            TermsLabel = 'Xfer Records 공식 무료 플러그인 안내'
            Extractor = '7-Zip 26.06'
            Source = 'https://xferrecords.com/product_downloads/25/freeware'
            SourceHash = 'd4e1d3f62a1db904d3ab5c776ddcbb39ac74469e5ca3ed723e3dcef89ebcefeb'
            File = 'OTT.vst3'
            Hash = '8965c7114506d7a74361233c418b0988ebbd0f7a59d602b9a469c83e31f6fd5a'
        }
    }
    throw '지원하지 않는 플러그인입니다.'
}

function Assert-Digest([string]$Path, [string]$Expected) {
    if (!(Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "파일을 찾을 수 없습니다. $([IO.Path]::GetFileName($Path))"
    }
    if ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -ne $Expected) {
        throw "공식 버전과 SHA-256이 일치하지 않습니다. $([IO.Path]::GetFileName($Path))"
    }
}

function Receive-Archive([string]$Url, [string]$Path, [string]$Digest) {
    Write-Host "다운로드 중  $Url"
    $client = New-Object System.Net.WebClient
    try {
        $client.Headers['User-Agent'] = 'Hwaddoru Windows plug-in setup'
        $client.DownloadFile([Uri]$Url, $Path)
    } finally { $client.Dispose() }
    Assert-Digest $Path $Digest
}

function Expand-Entry([string]$Zip, [string]$Name, [string]$Path, [string]$Digest) {
    $archive = [IO.Compression.ZipFile]::OpenRead($Zip)
    try {
        $entry = $archive.GetEntry($Name)
        if ($null -eq $entry) { throw "압축 파일에 $Name 항목이 없습니다." }
        [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $Path, $false)
    } finally { $archive.Dispose() }
    Assert-Digest $Path $Digest
}

function Get-OriginalPlugin($Spec, [string]$Temp) {
    # The two vendor installers are read as data. Only the pinned extractors run.
    Push-Location -LiteralPath $Temp
    try {
        if ($Spec.Id -eq 'supermassive') {
            Receive-Archive $Spec.Source "$Temp\supermassive.zip" $Spec.SourceHash
            Expand-Entry "$Temp\supermassive.zip" 'ValhallaSupermassiveWin_V6_0_1.exe' "$Temp\supermassive.exe" '85657919978a18a88dc29b64ba4b7d8af3cf29025957889cf5436146181f4259'
            Receive-Archive 'https://constexpr.org/innoextract/files/innoextract-1.9-windows.zip' "$Temp\inno.zip" '6989342c9b026a00a72a38f23b62a8e6a22cc5de69805cf47d68ac2fec993065'
            Expand-Entry "$Temp\inno.zip" 'innoextract.exe' "$Temp\innoextract.exe" '946bd06d8b3722a791fea4d84f496139eef6faef61640924cb72f5f1998a68e1'
            & "$Temp\innoextract.exe" --extract --include 'code$GetVST3Dir/ValhallaSupermassive.vst3' --output-dir extracted supermassive.exe | Out-Host
            if ($LASTEXITCODE -ne 0) { throw 'innoextract에서 Supermassive를 추출하지 못했습니다.' }
            $file = Join-Path $Temp 'extracted\code$GetVST3Dir\ValhallaSupermassive.vst3'
        } else {
            Receive-Archive $Spec.Source "$Temp\ott.exe" $Spec.SourceHash
            Receive-Archive 'https://github.com/ip7z/7zip/releases/download/26.06/7zr.exe' "$Temp\7zr.exe" 'e80db2dad715a6c5adabe292d31ed54e11f4e9b99ca349827b50573b175891bc'
            Receive-Archive 'https://github.com/ip7z/7zip/releases/download/26.06/7z2606-x64.exe' "$Temp\7zip.exe" '9b697f65ecc2d9b0152f5ee96d72dde522a7827690349d9307935dacf40f42ec'
            # Only the full console tool supports the NSIS format used by OTT.
            & "$Temp\7zr.exe" e -t7z -y -oengine 7zip.exe 7z.exe 7z.dll | Out-Host
            if ($LASTEXITCODE -ne 0) { throw '7-Zip 도구를 준비하지 못했습니다.' }
            Assert-Digest "$Temp\engine\7z.exe" 'dc0493429fe28136fcb177a0e77c9875cbb3b0bff5f2f8eeba4df302e98cef76'
            Assert-Digest "$Temp\engine\7z.dll" '500db9eb17f3c21b729ba41dd02ecfe1823da05028c7e4ba129084cc74cc364e'
            & "$Temp\engine\7z.exe" e -r -y -oextracted ott.exe OTT.vst3 | Out-Host
            if ($LASTEXITCODE -ne 0) { throw '7-Zip에서 OTT를 추출하지 못했습니다.' }
            $file = Join-Path $Temp 'extracted\OTT.vst3'
        }
        Assert-Digest $file $Spec.Hash
        return $file
    } finally { Pop-Location }
}

function Test-ExistingPlugin($Spec, [string]$Folder) {
    if (!(Test-Path -LiteralPath $Folder)) { return $false }
    $parent = Get-Item -LiteralPath $Folder -Force
    if (!$parent.PSIsContainer -or ($parent.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'PrivatePlugins 위치에 일반 폴더가 필요합니다. 링크는 사용할 수 없습니다.'
    }
    $destination = Join-Path $Folder $Spec.File
    if (!(Test-Path -LiteralPath $destination)) { return $false }
    if ((Get-Item -LiteralPath $destination -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "기존 $($Spec.File) 링크를 변경하지 않았습니다."
    }
    try { Assert-Digest $destination $Spec.Hash }
    catch { throw "$($Spec.File) 이름으로 다른 파일이 있습니다. 기존 파일은 유지했습니다." }
    return $true
}

function Copy-VerifiedPlugin($Spec, [string]$Source, [string]$Folder) {
    Assert-Digest $Source $Spec.Hash
    [void][IO.Directory]::CreateDirectory($Folder)
    if (Test-ExistingPlugin $Spec $Folder) { return }
    $stage = Join-Path $Folder ([Guid]::NewGuid().ToString('N') + '.tmp')
    try {
        [IO.File]::Copy($Source, $stage, $false)
        Assert-Digest $stage $Spec.Hash
        [IO.File]::Move($stage, (Join-Path $Folder $Spec.File))
    } finally {
        if ([IO.File]::Exists($stage)) { [IO.File]::Delete($stage) }
    }
}

function Show-Consent($Spec) {
    $window = New-Object Windows.Forms.Form
    try {
        $window.Text = '화또루  ·  플러그인 연결'
        $window.Font = New-Object Drawing.Font('Malgun Gothic', 10)
        $window.AutoScaleMode = 'Dpi'
        $window.StartPosition = 'CenterScreen'
        $window.FormBorderStyle = 'FixedDialog'
        $window.MaximizeBox = $false
        $window.MinimizeBox = $false
        $window.ClientSize = New-Object Drawing.Size(590, 320)
        $intro = New-Object Windows.Forms.Label
        $intro.SetBounds(22, 18, 550, 120)
        $intro.Text = @"
$($Spec.Title)  ·  Windows x64

제작사의 사용 약관(EULA)을 먼저 확인하고 동의해 주세요.
공식 파일과 $($Spec.Extractor) 도구를 받아 VST3만 추출합니다.
설치 프로그램은 실행하지 않습니다. 화또루 폴더의 PrivatePlugins에
보관하며, 다른 사람에게 이 폴더를 공유하지 마세요.
"@
        $window.Controls.Add($intro)
        $link = New-Object Windows.Forms.LinkLabel
        $link.SetBounds(22, 145, 370, 26)
        $link.Text = $Spec.TermsLabel
        $link.Add_LinkClicked({ Start-Process -FilePath $Spec.Terms })
        $window.Controls.Add($link)
        if ($Spec.Terms -ne $Spec.Product) {
            $product = New-Object Windows.Forms.LinkLabel
            $product.SetBounds(408, 145, 155, 26)
            $product.Text = '공식 제품 페이지'
            $product.Add_LinkClicked({ Start-Process -FilePath $Spec.Product })
            $window.Controls.Add($product)
        }
        $agree = New-Object Windows.Forms.CheckBox
        $agree.SetBounds(22, 182, 546, 44)
        $agree.Text = '제작사의 사용 약관에 동의하며 이 플러그인을 사용할 권한이 있습니다.'
        $window.Controls.Add($agree)
        $download = New-Object Windows.Forms.Button
        $download.SetBounds(22, 255, 220, 42)
        $download.Text = '공식 파일 다운로드'
        $download.Enabled = $false
        $download.DialogResult = 'Yes'
        $window.Controls.Add($download)
        $local = New-Object Windows.Forms.Button
        $local.SetBounds(252, 255, 190, 42)
        $local.Text = '내 VST3 파일 선택'
        $local.Enabled = $false
        $local.DialogResult = 'No'
        $window.Controls.Add($local)
        $cancel = New-Object Windows.Forms.Button
        $cancel.SetBounds(452, 255, 116, 42)
        $cancel.Text = '취소'
        $cancel.DialogResult = 'Cancel'
        $window.Controls.Add($cancel)
        $window.CancelButton = $cancel
        $agree.Add_CheckedChanged({
            $download.Enabled = $agree.Checked
            $local.Enabled = $agree.Checked
        })
        $answer = $window.ShowDialog()
        if (!$agree.Checked) { return 'Cancel' }
        return $answer.ToString()
    } finally { $window.Dispose() }
}

function Select-OriginalFile($Spec) {
    $picker = New-Object Windows.Forms.OpenFileDialog
    try {
        $picker.Title = "$($Spec.Title) 공식 VST3 파일 선택"
        $picker.Filter = "$($Spec.Title)|$($Spec.File)"
        $picker.RestoreDirectory = $true
        $picker.CheckFileExists = $true
        if ($picker.ShowDialog() -ne 'OK') { return $null }
        return $picker.FileName
    } finally { $picker.Dispose() }
}

function Add-PrivatePlugin($Spec, [string]$Folder) {
    if (Test-ExistingPlugin $Spec $Folder) {
        Write-Host "$($Spec.Title) 준비 완료"
        return 0
    }
    $choice = Show-Consent $Spec
    if ($choice -notin 'Yes','No') { return 2 }
    $tempFolder = $null
    try {
        if ($choice -eq 'Yes') {
            $tempFolder = Join-Path ([IO.Path]::GetTempPath()) ('Hwaddoru-' + [Guid]::NewGuid().ToString('N'))
            [void][IO.Directory]::CreateDirectory($tempFolder)
            try { $sourceFile = Get-OriginalPlugin $Spec $tempFolder }
            catch {
                $reason = $_.Exception.Message
                $question = @"
다운로드 또는 추출에 실패했습니다.
$reason

직접 보유한 $($Spec.File) 파일을 선택하시겠어요?
$($Spec.Title) Windows x64 버전만 사용할 수 있습니다.
"@
                if ([Windows.Forms.MessageBox]::Show($question, $Spec.Title, 'YesNo', 'Warning', 'Button2') -ne 'Yes') { return 1 }
                $sourceFile = Select-OriginalFile $Spec
            }
        } else { $sourceFile = Select-OriginalFile $Spec }
        if (!$sourceFile) { return 2 }
        Copy-VerifiedPlugin $Spec $sourceFile $Folder
    } finally {
        if ($tempFolder -and [IO.Directory]::Exists($tempFolder)) {
            try { [IO.Directory]::Delete($tempFolder, $true) }
            catch { Write-Warning "임시 폴더를 정리하지 못했습니다. $tempFolder" }
        }
    }
    [void][Windows.Forms.MessageBox]::Show("$($Spec.Title) 준비 완료. 화또루에서 플러그인을 다시 확인해 주세요.", '화또루', 'OK', 'Information')
    return 0
}

# Dot sourcing exposes helper functions for offline verification without opening the UI.
if ($MyInvocation.InvocationName -eq '.') { return }
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.IO.Compression.FileSystem
[Windows.Forms.Application]::EnableVisualStyles()
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
if (!(Test-Path -LiteralPath (Join-Path $PSScriptRoot 'Hwaddoru.exe') -PathType Leaf)) {
    [void][Windows.Forms.MessageBox]::Show('Hwaddoru.exe와 같은 폴더에서 실행해 주세요.', '화또루', 'OK', 'Error')
    exit 1
}
$folder = Join-Path $PSScriptRoot 'PrivatePlugins'
$names = if ($Plugin -eq 'both') { 'supermassive', 'ott' } else { $Plugin }
$status = 0
foreach ($name in $names) {
    $spec = Get-PluginSpec $name
    try { $code = Add-PrivatePlugin $spec $folder }
    catch {
        [void][Windows.Forms.MessageBox]::Show($_.Exception.Message, $spec.Title, 'OK', 'Error')
        $code = 1
    }
    if ($code -eq 1 -or $status -eq 0) { $status = $code }
}
exit $status
