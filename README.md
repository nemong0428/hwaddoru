<h1 align="center">
  <img src="app/Assets/icon.png" width="150" alt="HWADDORU 아이콘">
  <br>
  HWADDORU
</h1>

<p align="center">
  <a href="https://github.com/nemong0428/hwaddoru/releases/latest"><img src="https://img.shields.io/github/v/release/nemong0428/hwaddoru?style=flat&color=4b80ca" alt="최신 릴리즈"></a>
  <img src="https://img.shields.io/badge/macOS-12%2B-68c2d3?style=flat&logo=apple&logoColor=white" alt="macOS 12 이상">
  <img src="https://img.shields.io/badge/Windows-x64-68c2d3?style=flat" alt="Windows x64">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-AGPL--3.0-a2dcc7?style=flat" alt="AGPL-3.0 라이선스"></a>
</p>

<p align="center">
  화또루는 macOS와 Windows에서 사용할 수 있는 한국어 작곡 프로그램입니다.<br>
  MIDI를 편집하고 오디오를 녹음한 뒤, 믹싱한 곡을 WAV, FLAC, MP3로 내보낼 수 있습니다.
</p>

<p align="center">
  <a href="#설치">설치</a> ·
  <a href="#주요-기능">주요 기능</a> ·
  <a href="#문서">문서</a> ·
  <a href="#소스에서-빌드">빌드</a> ·
  <a href="#라이선스">라이선스</a>
</p>

<p align="center">
  <img src="docs/readme/playlist.png" width="100%" alt="트랙 아홉 개짜리 곡을 재생하는 Playlist 화면">
</p>

## 주요 기능

| 작업 | 할 수 있는 일 |
| --- | --- |
| **Step Grid** | 트랙을 건반별로 펼쳐 스텝 입력, Velocity와 재생 확률 편집 |
| **Drum Sampler** | 내 샘플로 만드는 128패드 드럼 키트, 패드별 음정과 재생 구간, 초크 그룹 |
| **Piano Roll** | Scale Snap, Ghost 노트, 여러 파트 동시 편집, MPE 표현 |
| **Layer** | 한 트랙에 음색을 네 개까지 겹치고 음역과 Velocity로 나누기 |
| **녹음** | 테이크 녹음과 Comp, 여러 입력 동시 녹음 |
| **오디오 편집** | Warp, Slice, Time Stretch, Formant, 스펙트럼 편집과 노이즈 감소 |
| **Mixer** | Bus 최대 16개, Send, Sidechain, 트랙별 Insert 8개, 믹스 A/B와 레퍼런스 비교 |
| **Automation** | Touch, Latch, Trim 기록과 MIDI Learn |
| **플러그인** | VST3 악기와 이펙트를 독립 프로세스에서 실행 |
| **내보내기** | WAV, FLAC, MP3와 트랙별·Bus별 스템 |

<table>
  <tr>
    <td width="50%"><img src="docs/readme/piano-roll.png" alt="코러스 피아노를 연 Piano Roll"><br><p align="center"><b>Piano Roll</b></p></td>
    <td width="50%"><img src="docs/readme/eq.png" alt="피아노 트랙에 건 Parametric EQ와 실시간 스펙트럼"><br><p align="center"><b>Parametric EQ</b></p></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/readme/mixer.png" alt="재생 중인 Mixer"><br><p align="center"><b>Mixer</b></p></td>
    <td width="50%"><img src="docs/readme/layer.png" alt="글로켄슈필에 비브라폰과 뮤직 박스를 겹친 Layer 창"><br><p align="center"><b>Layer</b></p></td>
  </tr>
</table>

### Step Grid

<p align="center">
  <img src="docs/readme/step-grid.png" width="100%" alt="드럼 트랙을 소리별로 펼쳐 두 마디를 보여 주는 Step Grid">
</p>

`F6`으로 엽니다. 트랙을 펼치면 건반마다 한 줄이 생기고, 칸을 클릭해 음표를 찍습니다. Piano Roll과 같은 음표를 편집하므로 두 창을 오가며 작업할 수 있습니다.

- 드럼은 물론 피아노와 신스 트랙도 펼칩니다. 쓰는 건반만 골라 이름과 순서를 바꿀 수 있습니다.
- 최대 8마디를 한 화면에서 보고, 여러 줄을 한꺼번에 선택해 다른 마디로 복사합니다.
- 스텝마다 Velocity와 재생 확률을 정합니다.

### Drum Sampler

<p align="center">
  <img src="docs/readme/drum-sampler.png" width="100%" alt="열한 개 패드에 드럼 샘플을 담은 Drum Sampler">
</p>

가지고 있는 드럼 샘플을 패드에 담아 트랙 하나로 연주합니다. Step Grid에서 `+ Drum Sampler`를 누르고 파일을 패드로 끌어 놓으면 됩니다. 여러 파일을 놓으면 빈 패드에 차례로 들어갑니다.

- 패드마다 음량, 팬, 음정, 재생 구간을 따로 정합니다.
- 초크 그룹으로 묶으면 닫힌 하이햇이 열린 하이햇의 울림을 끊습니다.
- 완성한 키트는 `.hwkit` 파일로 저장합니다. 프로젝트를 저장하면 사용한 샘플도 `.media` 폴더에 함께 모입니다.

### 내장 악기

| 악기 | 용도 |
| --- | --- |
| **Monginst** | 새 피아노 트랙의 기본 음색 Hikari Grand |
| **SANA 8BIT** | 파형을 직접 그리는 칩튠 신스 |
| **Vial** | 웨이브테이블 신스 |
| **General MIDI** | 기본 악기 128종과 드럼 키트 |
| **Drum Sampler** | 직접 준비한 샘플을 건반별로 배치하는 드럼 키트 |

## 설치

[최신 릴리즈](https://github.com/nemong0428/hwaddoru/releases/latest)에서 운영체제에 맞는 ZIP을 받으세요. 처음 설치와 업데이트에 같은 파일을 씁니다.

| | macOS | Windows |
| --- | --- | --- |
| **지원 환경** | macOS 12 이상, Apple Silicon | 64비트(x64) |
| **다운로드** | `Hwaddoru-1.0.0-macOS.zip` | `Hwaddoru-1.0.0-Windows-x64.zip` |

- **macOS**에서 ZIP을 풀고 `Hwaddoru.app`만 응용 프로그램으로 옮긴 뒤 엽니다. 폴더째로 옮기면 앱에서 업데이트하지 못할 수 있습니다.
- **Windows**에서 쓰기 가능한 로컬 폴더에 ZIP 전체를 풀고 `Hwaddoru.exe`를 실행합니다. `Instruments`와 `Encoders` 폴더는 실행 파일 옆에 둡니다.

> [!NOTE]
> 아직 개발자 서명이 없어 처음 열 때 운영체제가 실행을 막을 수 있습니다. 이 저장소의 릴리즈에서 받은 파일인지 먼저 확인하세요.
>
> **macOS**
> 1. 경고 창을 닫고 `시스템 설정` → `개인정보 보호 및 보안`을 엽니다.
> 2. `확인 없이 열기`를 누릅니다.
>
> **Windows**
> 1. `추가 정보`를 누르고 앱 이름을 확인합니다.
> 2. `실행`을 누릅니다.

새 버전은 `도움말 → 업데이트…`에서 받을 수 있습니다. 앱을 업데이트해도 사용자 폴더에 설치한 VCSL과 추가 라이브러리를 그대로 사용합니다.

### 첫 음표 찍기

1. `기본 트랙으로 시작`을 누르고 맨 위의 `Piano 01` 파트를 더블클릭합니다.
2. Piano Roll 왼쪽의 흰 건반을 눌러 Monginst의 Hikari Grand 소리를 들어 봅니다.
3. 같은 줄의 첫 칸을 클릭해 음표를 찍고 <kbd>Space</kbd>를 눌러 재생합니다.

트랙 없이 시작하려면 `빈 프로젝트`를 고르세요. 기존 작업은 `파일 열기…` 또는 최근 프로젝트 목록에서 엽니다.

### 추천 설정

시작 화면의 `추천 설정` 또는 `창 → 추천 설정…`을 여세요. `모두 설치`를 누르면 아래 다섯 항목 중 설치하지 않은 항목만 받습니다. 필요한 항목만 하나씩 설치해도 됩니다.

- **VCSL**은 건반과 타악기 등 183개 음색을 추가합니다. 다운로드는 약 4.04 GB, 설치 후 약 6.12 GB입니다.
- **[Kilohearts Essentials](https://kilohearts.com/products/kilohearts_essentials)**는 효과 34개를 추가합니다.
- **[ValhallaSupermassive](https://valhalladsp.com/shop/reverb/valhalla-supermassive/)**는 딜레이와 리버브 효과입니다.
- **Xfer OTT**는 주파수 대역별로 소리의 강약을 조절하는 컴프레서입니다.
- **FAMISYNTH-II**는 옛 게임기 소리를 내는 신시사이저입니다. macOS에서 사용하려면 Rosetta가 필요합니다.

ValhallaSupermassive, Xfer OTT, FAMISYNTH-II를 새로 받기 전에 각 항목의 `사용 조건`을 확인하세요. 일괄 설치 버튼을 누르면 세 제품 중 새로 받는 항목의 사용 조건에 동의하게 됩니다.

Kilohearts Installer가 열리면 제작사 계정으로 로그인해 VST3 설치를 마치세요.

### 소리 라이브러리

Salamander Grand Piano와 VSCO 2 CE는 `창 → 소리 라이브러리…`에서 따로 설치하세요. 여기서 VCSL만 설치할 수도 있습니다. 기존 샘플팩은 `폴더 연결`로 지정하고, 누락되거나 손상된 파일은 `검사·복구`로 복원하세요.

| 추가 라이브러리 | 다운로드 | 설치 후 |
| --- | ---: | ---: |
| VCSL · 건반과 타악기 등 183개 음색 | 약 4.04 GB | 약 6.12 GB |
| Salamander Grand Piano · 피아노 음색 2개 | 약 0.67 GB | 약 1.20 GB |
| VSCO 2 CE · 관현악 음색 75개 | 약 1.55 GB | 약 2.24 GB |

**오프라인에서 VCSL을 설치하려면** 옮긴 앱 옆에 `libraries` 폴더를 두고 분할 ZIP 13개를 압축 상태로 넣으세요. 소리 라이브러리에서 VCSL의 `설치`를 누릅니다.

## 문서

- 처음이라면 앱에서 <kbd>F1</kbd>을 누르고 `작곡 입문`을 여세요. 〈작은별〉을 입력하면서 기본 조작을 익힐 수 있습니다.
- 전체 기능과 단축키는 [사용 설명서](app/USERGUIDE.ko.txt)에 있습니다.
- 설치가 막히면 [macOS 안내](app/macos/먼저%20읽어주세요.txt)나 [Windows 안내](app/windows/먼저%20읽어주세요.txt)를 확인하세요.

## 버그 신고와 제안

[Issues](https://github.com/nemong0428/hwaddoru/issues)에 남겨 주세요. 버그라면 화또루 버전, 운영체제, 문제가 생기는 순서를 함께 적어 주세요. 소리가 끊기는 문제는 `창` → `오디오 진단`에서 `보고서 복사`를 누른 뒤 그 내용을 붙이면 원인을 찾기 쉽습니다.

## 소스에서 빌드

C++20, [JUCE](https://github.com/juce-framework/JUCE) 9, CMake로 만듭니다. macOS에서는 Xcode Command Line Tools, Ninja, Python 3.10 이상이 필요합니다.

소스와 `work/deps`의 JUCE, SANA가 준비된 폴더에서 실행하세요.

```bash
cmake -S app -B build/mac -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0
cmake --build build/mac --target Hwaddoru --parallel 4
```

의존성 준비, Windows 빌드와 배포 파일 만들기는 [빌드 문서](app/BUILD.txt)를 참고하세요.

## 라이선스

화또루의 소스 코드는 [GNU AGPL v3](LICENSE)와 [추가 조건](ADDITIONAL-TERMS.txt)에 따라 배포합니다. 수정하거나 다시 배포할 때는 원작자와 이 저장소 주소를 남기고, 수정판임을 표시해 주세요.

악기, 샘플, 글꼴에는 각각의 라이선스가 적용됩니다. 전체 목록은 [서드파티 고지](app/THIRD_PARTY_NOTICES.txt)에 있습니다.

## 고마운 프로젝트

[JUCE](https://github.com/juce-framework/JUCE) · [SANA 8BIT VST](https://github.com/m-masaki72/SANA_8BIT_VST) · [Vital](https://github.com/mtytel/vital) · [Salamander Grand Piano](https://freepats.zenvoid.org/Piano/acoustic-grand-piano.html) · [VCSL](https://github.com/sgossner/VCSL) · [VSCO 2 CE](https://github.com/sgossner/VSCO-2-CE) · [Galmuri](https://github.com/quiple/galmuri)

<br>

<p align="center">
  <a href="https://github.com/nemong0428/hwaddoru/releases/latest"><img src="docs/readme/hwaddoru.svg" width="100%" alt="화또루 최신 릴리즈 받기"></a>
</p>

<p align="center">
  Created by <a href="https://github.com/nemong0428">nemong</a>
</p>
