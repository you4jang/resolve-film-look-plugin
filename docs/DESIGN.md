# resolve-film-look-plugin 설계 문서

DaVinci Resolve 무료판에서 Studio 전용 Film Look Creator에 버금가는 필름 룩을 노드 하나로 만드는 오픈소스 OFX 플러그인의 설계입니다.

- 작성일: 2026-11-29
- 상태: 초안(v0.2, 2026-11-29 소스 대조 검토 반영)

> **2026-12-01 범위 변경(플러그인 v0.2.0):** 모던 필름 룩으로 범위를 좁혔습니다. 할레이션, 블룸, 그레인, Film Gauge, 비네팅, 색수차, gate weave, flicker, 그레인 매트와 Setup Guide는 코드에서 뺐습니다. 이 문서의 해당 설계 내용은 v0.1.0 기록으로 남겨 둡니다. 현재 구성은 [CHANGELOG.md](../CHANGELOG.md)와 [USAGE.md](USAGE.md)를 기준으로 합니다.

## 1. 목표와 범위

### 1-1. 목표

1. **노드 하나로 완성:** 필름 스톡 색, 톤, 할레이션, 블룸, 그레인, 렌즈 특성(비네팅, 색수차, 소프트닝), 시간 특성(gate weave, flicker)을 한 플러그인에서 처리합니다.
2. **무료판 동작:** Resolve 무료판에서 OFX로 로드되고 렌더되어야 합니다.
3. **실시간:** 1080p 24fps를 모든 모듈을 켠 상태로 실시간 재생합니다. UHD 실시간은 목표이며 아직 측정하지 않았습니다.
4. **AI 영상 대응:** AI 생성 영상(8bit, 압축 MP4)에서 밴딩과 플라스틱 같은 질감을 줄이는 쪽으로 기본값을 잡습니다. 근거는 `ai-contents/guides/필름_룩_가이드.md` 4~5장입니다.
5. **오픈소스 배포:** 소스, 빌드 방법, 스톡 데이터 출처를 모두 공개합니다.

### 1-2. 범위 밖

- 레터박스(2.39:1): Resolve 무료판의 Timeline > Output Blanking으로 처리할 수 있으므로 플러그인에 넣지 않습니다.
- 업스케일, 노이즈 제거: 다른 도구(Topaz, Hush 등)의 영역입니다.
- 심도 보완(Depth Map + Lens Blur): 깊이 추정 모델이 필요해 1차 범위에서 제외합니다.

## 2. 핵심 결정

| 항목 | 결정 | 근거 |
| --- | --- | --- |
| 기반 코드 | [amateurmenace/Speak](https://github.com/amateurmenace/Speak) v1.0.0 fork | MIT, macOS Metal 지원, 무료판 동작 확인, CPU·Metal·OpenCL·CUDA 4개 backend와 parity 테스트 160개 이상 보유 |
| 스톡 색 데이터 | [AllastorV/Fixer](https://github.com/AllastorV/Fixer)의 datasheet 디지타이즈 데이터와 bake 파이프라인 | Apache 2.0, 제조사 datasheet에서 읽은 특성 곡선·분광 감도·염료 농도 포함. RMS granularity는 일부 스톡에만 있습니다(5-5장) |
| 라이선스 | MIT + `NOTICE`(Speak MIT, Fixer Apache 2.0 고지) | 두 원본과 호환됩니다 |
| 제외 | filmlab-resolve(GPL-3.0, LUT CC BY-SA), OpenEmulsion(MPL-2.0) 코드 | copyleft가 섞이면 배포 조건이 복잡해집니다. 정확도 비교 기준으로만 씁니다 |
| 1차 플랫폼 | macOS(Metal, universal arm64+x86_64) | 현재 장비에서 빌드와 Resolve 검증이 가능합니다. Windows는 OpenCL 경로를 유지합니다 |
| 스톡 이름 | 실제 스톡 이름 사용(예: `Kodak Vision3 500T`) | 무엇을 흉내 냈는지 설명하는 용도이고, 상용 제품(FilmConvert, Dehancer)도 같은 방식을 씁니다. 로고·브랜드 디자인은 쓰지 않고 면책 문구를 명시합니다(9장) |
| OFX 플러그인 식별자 | `com.keekee.ResolverFilmLook` | Resolve가 플러그인을 구분하는 고유 ID입니다. 배포 후에는 바꾸면 기존 프로젝트의 노드가 깨지므로 M0에서 확정합니다 |
| upstream 추적 | Speak의 파일 이름(`speak_core.h`, `SpeakParams.h` 등)과 함수 이름을 유지 | Speak의 이후 수정 사항을 diff로 가져오기 쉽게 하기 위해서입니다. 표시 이름·식별자·번들 이름만 바꿉니다 |
| OFX 그룹 이름 | `KeeKee` | Effects > OpenFX 목록에서 플러그인이 들어가는 폴더 이름입니다 |
| backend | CPU·Metal·OpenCL 3개. CUDA는 삭제 | CUDA는 macOS에서 실행 검증을 할 수 없고, NVIDIA에서도 OpenCL로 동작합니다. 필요해지면 Speak 원본에서 다시 가져옵니다 |
| Windows | CI로 빌드만 확인하고 "미검증"으로 표시 | 실행 검증 장비가 없습니다. Resolve 안에서의 동작은 사용자 제보로 확인합니다 |
| macOS 배포 | Apple 서명·notarization 없이 배포 | 사용자는 소스를 직접 빌드하거나, 빌드된 파일의 차단을 터미널 명령으로 해제합니다. README에 방법을 안내합니다 |
| 플러그인 표시 이름 | `KeeKee Resolver Film Look` | Resolve Effects > OpenFX 목록에 보이는 이름입니다. 레포 이름(`resolve-film-look-plugin`)과는 별개입니다 |

## 3. 기반 코드 분석 요약

### 3-1. Speak 구조

- `plugin/speak_core.h`(약 2,200줄)가 알고리즘의 단일 기준입니다. Metal·OpenCL·CUDA 커널은 이 파일을 줄 단위로 옮긴 것이고, parity 테스트로 오차 약 2e-5 이내를 보장합니다.
- `plugin/SpeakParams.h`의 `SpeakProfile`·`SpeakParams`는 모든 필드가 4바이트이고, Metal·OpenCL 커널 문자열 안에서도 같은 구조체를 다시 선언합니다. 필드를 추가하면 모든 선언과 레이아웃 테스트(G1)를 함께 고쳐야 합니다. 따라서 새 모듈은 처음부터 구조체 선언을 4개 backend에 모두 반영해야 하고, 수식 포팅만 뒤로 미룰 수 있습니다.
- 할레이션은 Film Tone이 켜져 있을 때만 동작합니다(`halActive`가 `enableTone`과 `strength > 0`을 요구). 톤 곡선의 입력에 빛을 더하는 방식이기 때문입니다.
- gate weave 샘플링은 모든 처리가 끝난 결과에 적용하는 마지막 공간 연산입니다.
- CUDA 커널은 macOS에서 문법 검사만 가능하고 실행 검증은 할 수 없습니다.
- 픽셀 처리 순서(`processPixel`): decode → 비네팅 → 할레이션 재노광 → H&D 톤(네거→프린트) → 감산 컬러 → split tone → 그레인(농도 영역) → 블룸(에너지 보존) → encode.
- 공간 처리 패스(Metal): 할레이션 excess → decimate 피라미드 → accumulate → normalize, 블룸 mean, gate weave 샘플링, 스코프 오버레이.
- 3D LUT 자리(`SpeakProfile.residualLUT`)는 필드만 있고 구현은 없습니다.

### 3-2. Speak 실측 결과 (2026-11-29, MacBook Mac15,6, Resolve 21 무료판)

| 항목 | 결과 |
| --- | --- |
| 로드·적용 | 정상. Effects > OpenFX > Hush > Speak Film |
| 재생 | 1080p 24fps, 톤·할레이션·그레인 모두 켠 상태로 실시간 |
| 렌더 | 1080p 약 8초 분량을 H.264 1~2초, ProRes 422 HQ 1초 |
| 문제 1 | Status Strip이 기본으로 켜져 있어 렌더 출력에 디버그 텍스트가 찍힙니다 |
| 문제 2 | 그레인이 최대값(Grain 1.0, Size 0.4)에서도 1:1로 거의 보이지 않습니다. ProRes와 H.264가 같아 압축 탓이 아닙니다. 강도 상수 `kGrainScale = 0.045`와 슬라이더 상한 1.0이 원인입니다 |
| 부족 | 스톡 계열이 톤 3종뿐이고 스톡별 색 특성이 없습니다. flicker, 색수차, 소프트닝이 없습니다 |

### 3-3. Fixer 데이터

- `bake/data/stocks/*.json`: 42종 스톡과 프린트 재료 3종(`kodak-2383`, `kodak-endura`, `ilford-multigrade-iv-rc`)의 특성 곡선, 분광 감도, 염료 농도를 제조사 datasheet PDF에서 읽은 값입니다. 각 파일에 출처 문서 번호와 해석 방법이 적혀 있습니다.
- granularity 데이터는 45개 파일 중 25개에만 있습니다.
- 렌더 구조는 2단계입니다: 네거 LUT 3장(under·normal·over, push/pull 값으로 가중 혼합) → printer light 오프셋(log 노광) → 프린트 LUT. 그레인은 네거 농도 단계에서 더합니다.
- `bake/filmemu/`: 스펙트럼 기반 네거→프린트 시뮬레이션(Python, colour-science)으로 DWG/DI 입력·출력 3D LUT(65³, float32)를 굽습니다.
- 65³ float LUT는 스톡 하나·슬롯 하나에 약 3.3MB라 42종 × 3슬롯을 그대로 넣으면 400MB가 넘습니다. 그대로 쓰지 않고 다시 굽습니다(6장).

## 4. 처리 파이프라인

```text
입력(카메라 log / Rec.709 / DWG)
  │ decode → scene linear
  ├─ [Exposure]   비네팅 · flicker(프레임 단위 노광 흔들림)
  ├─ [Halation]   하이라이트 excess 피라미드 → scene 노광에 재주입
  ├─ [Stock]      ① 스톡 LUT 모드(2단계):
  │                  네거 LUT 3장(push/pull로 혼합) → printer light → 프린트 LUT
  │               ② 파라메트릭 모드: Speak H&D 톤 + 감산 컬러 (기존)
  ├─ [Finish]     split tone, 채도·richness
  ├─ [Grain]      농도 영역 그레인(스톡·gauge 기반)
  ├─ [Diffusion]  블룸(에너지 보존) · 소프트닝(디퓨전 필터)
  ├─ [Sampling]   gate weave · 색수차(마지막 공간 연산)
  │ encode → 작업 공간 그대로 / Rec.709 Gamma 2.4 bake
  ▼
출력
```

- 할레이션은 필름에서 일어나는 위치대로 스톡 변환 **앞**에, 그레인·블룸·디퓨전은 **뒤**에 둡니다. Speak의 기존 순서를 그대로 따릅니다.
- 스톡 LUT 모드에서는 Speak의 톤·감산 컬러 단계를 건너뜁니다. 두 단계가 겹치면 대비가 두 번 들어갑니다.
- 스톡 LUT 모드에서도 할레이션이 동작하도록, 할레이션 빛을 네거 LUT 입력(scene 노광)에 더하고 활성 조건(`halActive`)을 "톤 또는 스톡 LUT가 켜져 있을 때"로 바꿉니다.

## 5. 모듈 설계

### 5-1. 입력·출력 색공간

- Speak의 기존 입력(DWG/DI, Rec.709 Gamma 2.4, DWG linear, ACEScct, Linear)에 카메라 log를 추가합니다: ARRI LogC3/LogC4, Sony S-Log3, Apple Log, Blackmagic Film Gen 5.
- AI 영상은 대부분 Rec.709이므로 **기본 입력을 Rec.709 Gamma 2.4**로 둡니다. Speak 기본값(DWG/DI)은 Resolve 기본 프로젝트 설정(DaVinci YRGB, Rec.709)과 맞지 않습니다.
- Rec.709 입력은 scene linear로 역변환할 때 하이라이트를 확장하는 inverse tone map 옵션을 둡니다. 클리핑된 하이라이트가 할레이션·블룸 피라미드에 들어갈 에너지를 확보하기 위해서입니다. 원본에 없는 밝기 정보를 추정해 만드는 처리라 클립마다 결과가 다를 수 있으므로, 기본은 끄고 UI에 실험 기능으로 표시합니다.

### 5-2. Stock (신규 핵심)

- **스톡 LUT 모드**
  - Fixer의 2단계 구조를 그대로 따릅니다. push/pull은 네거 현상 단계, printer light는 네거와 프린트 사이에서 일어나므로 LUT 하나로 합치면 정확히 적용할 수 없습니다.
    1. **네거 LUT 3장**(under·normal·over): scene → 네거 농도. push/pull 값으로 세 장을 가중 혼합합니다.
    2. **printer light:** 네거 농도에 R/G/B log 노광 오프셋을 더합니다(1 printer point = 0.025 logE).
    3. **프린트 LUT 1장:** 프린트 노광 → 표시 값. 프린트 재료별로 한 장을 여러 스톡이 공유합니다.
  - LUT 입력 축은 log 인코딩(DaVinci Intermediate)으로 둡니다. linear 값에 격자를 그대로 걸면 암부 해상도가 부족합니다. 커널에서 scene linear → DI 인코딩 → LUT 조회 순서로 처리합니다.
  - LUT 크기는 33³, half float(`binary16`)로 한 장에 약 215KB입니다. 스톡당 네거 3장(약 650KB), 1차 12종 약 7.8MB에 프린트 LUT 3장(약 0.65MB)을 더해 합계 약 8.4MB를 번들에 넣습니다.
  - 리버설(Ektachrome)은 프린트 단계 없이 네거 LUT 자리의 결과를 바로 표시 값으로 씁니다.
  - 샘플링은 tetrahedral 보간을 씁니다. Fixer `lut.py`의 `sample_tetrahedral`을 커널로 옮깁니다.
- **1차 스톡 12종**

  | 분류 | 플러그인 표시 이름 | 용도 |
  | --- | --- | --- |
  | 시네마 네거 | Kodak Vision3 50D / Kodak Vision3 250D | 주간 |
  | 시네마 네거 | Kodak Vision3 200T / Kodak Vision3 500T | 실내·야간 |
  | 시네마 네거 | Fuji Eterna Vivid 500 | 채도 높은 룩 |
  | 스틸 네거 | Kodak Portra 160 / 400 / 800 | 인물, 부드러운 피부 |
  | 스틸 네거 | Kodak Gold 200 / Kodak Ektar 100 | 따뜻한 소비자 필름, 고채도 |
  | 리버설 | Kodak Ektachrome E100 | 선명한 슬라이드 |
  | 흑백 | Kodak Tri-X 400 | 흑백 |

- **프린트 재료:** 시네마 네거는 Kodak 2383 프린트, 스틸 네거는 Kodak Endura 인화지, 흑백은 Ilford Multigrade IV RC로 고정합니다(Fixer와 같은 조합). 사용자 선택은 2차로 미룹니다.
- **파라메트릭 모드:** Speak의 Neutral, Latitude, Punch, Chrome을 그대로 유지합니다. LUT 없이 곡선을 직접 조정하려는 사용자를 위한 모드입니다.

### 5-3. Develop·Finish

- **Develop(스톡 단계 안):** push/pull은 네거 LUT 3장의 혼합 비율로, printer light R/G/B는 네거와 프린트 사이의 log 노광 오프셋으로 적용합니다(5-2장). push/pull 범위는 Fixer가 구운 슬롯 범위 안으로 제한합니다.
- **Finish(스톡 단계 뒤):** 채도, richness(감산 채도), split tone은 Speak의 기존 구현을 프린트 결과에 적용합니다.
- 파라메트릭 모드에서는 Speak의 기존 printer light·톤 조절을 그대로 씁니다.

### 5-4. Halation

- Speak의 다중 스케일 피라미드를 그대로 씁니다. 실측에서 품질과 속도가 충분했습니다.
- 스톡별 기본값을 둡니다. 예: 500T는 할레이션이 강하고, 리버설과 흑백은 약하게 둡니다(antihalation 층 차이). Fixer 데이터에는 할레이션 값이 없으므로 이 기본값은 측정값이 아니라 직접 정한 모델 값이며, 문서와 툴팁에 그렇게 표기합니다.
- 스톡 LUT 모드와의 연결은 4장을 따릅니다.

### 5-5. Grain (개선)

- Speak의 농도 영역 그레인(채널별, 농도에 따라 증가, 프레임마다 변화)은 유지하고, 강도 범위만 넓힙니다.
  - 기준 강도를 스톡 granularity와 gauge 확대율로 정합니다. 1차 12종의 데이터 보유 현황은 다음과 같습니다.

    | 데이터 | 스톡 | 기준 강도 산출 |
    | --- | --- | --- |
    | 있음 | Vision3 50D·250D·200T·500T, Ektachrome E100 | datasheet granularity 값 사용 |
    | 없음 | Eterna Vivid 500, Portra 160·400·800, Gold 200, Ektar 100, Tri-X 400 | ISO 감도 기반 추정값 사용. UI 툴팁과 `stock.json`에 "추정값"으로 표시 |

  - 데이터가 없는 스톡은 이후 제조사 datasheet(Print Grain Index 등)에서 값을 추가로 읽어 추정값을 대체합니다.
  - 슬라이더 범위를 0~1에서 0~4로 넓힙니다. 1.0은 선택한 스톡·gauge의 기준 강도입니다.
- **Gauge 프리셋:** Super 8, 16mm, Super 16, 35mm, 65mm. 크기·강도 배율은 [pg0/rcs-film-grain](https://github.com/pg0/rcs-film-grain)(MIT)의 확대율 표를 참고합니다(Super 8 기준 크기 ×3.8, 강도 ×3.2).
- 그레인 모양에 거칠기(roughness)와 부드러움(softness)을 추가합니다. rcs-film-grain의 particle shaper 방식을 참고하되, 농도 영역 적용은 유지합니다.
- **AI 영상 대응:** 그레인을 마지막 단계 근처에 두어 8bit 밴딩을 디더링하는 효과를 노립니다(필름 룩 가이드 5장).

### 5-6. Diffusion (블룸 + 소프트닝)

- 블룸은 Speak의 에너지 보존 구현을 유지합니다.
- **소프트닝(신규):** AI 영상의 과한 샤프니스를 줄이는 약한 디퓨전입니다. 블룸 피라미드의 가장 미세한 레벨을 재사용해 `out = mix(L, blur_fine(L), amount)` 형태로 섞습니다. 피라미드를 공유하므로 추가 비용이 작습니다.
- Pro-Mist 계열 디퓨전 필터 느낌을 프리셋으로 둡니다(블룸 + 소프트닝 + 약한 black lift).

### 5-7. Optics (색수차·비네팅)

- 비네팅은 Speak의 기존 구현(scene 노광 감쇠)을 씁니다.
- **색수차(신규):** 화면 중심에서 R·B 채널을 반대 방향으로 방사형 스케일합니다. gate weave의 샘플링 패스(`weaveSamplePixel`, Catmull-Rom)를 재사용하므로 처리 위치는 맨 마지막입니다. 실제 렌즈의 색수차는 필름에 닿기 전에 생기지만, 앞단에 두려면 공간 패스를 하나 더 만들어야 해서 1차에서는 마지막 단계로 구현합니다. 이 때문에 그레인도 색수차와 함께 가장자리에서 채널이 어긋납니다. 기본값은 0(끔)이고, 상한을 낮게 두어 이 부작용이 눈에 띄지 않게 합니다.

### 5-8. Temporal (gate weave·flicker)

- gate weave는 Speak의 구현을 씁니다.
- **Flicker(신규):** 프레임 번호 기반 저주파 노이즈로 노광을 ±0.1 stop 안에서 흔듭니다. 결정적(deterministic)이라 렌더할 때마다 같은 결과가 나와야 합니다. 노출 단계(스톡 변환 앞)에 넣어 필름처럼 톤 곡선을 거치게 합니다.

### 5-9. Look 프리셋

- 스톡, gauge, 할레이션, 그레인, 디퓨전을 묶은 프리셋을 제공합니다. 예: `35mm Tungsten Night`, `16mm Documentary`, `Super 8 Home Movie`, `Portrait Soft`.
- 필름 룩 가이드의 기준(채도·콘트라스트 낮게, 그레인 필수, 할레이션·블룸 약하게)을 기본 프리셋 값에 반영합니다.

## 6. 스톡 데이터 파이프라인

```text
Fixer bake/data/stocks/*.json  (datasheet 디지타이즈 값, Apache 2.0)
  │ tools/bake/ (Fixer filmemu fork, Python 3.12 + numpy + scipy + colour-science)
  ▼
stocks/<id>/neg_{under,normal,over}.bin  (scene DI 인코딩 → 네거 농도, half float, 33³)
stocks/<id>/stock.json     (표시 이름, 프린트 재료, granularity와 측정·추정 구분, 할레이션 기본값, 출처)
prints/<id>/print.bin      (프린트 노광 → 표시 값, half float, 33³, 스톡 간 공유)
  │ CMake 빌드 시 번들 Resources/stocks/로 복사
  ▼
플러그인 로드 시 선택된 스톡의 네거 LUT 3장과 프린트 LUT 1장만 GPU 버퍼로 업로드
```

- 굽는 스크립트와 결과 LUT를 모두 저장소에 넣습니다. 사용자는 Python 없이 빌드할 수 있고, 개발자는 다시 구울 수 있습니다.
- 굽기 검증: 같은 입력을 Fixer 원본(65³ float, 2단계)과 이 플러그인의 CPU 기준 구현(33³ half, 2단계)에 통과시켜 최종 표시 값의 색차 dE2000 중앙값 0.5 이하를 기준으로 둡니다. push/pull ±1, printer light 변화 조건도 포함합니다.

## 7. 파라미터 UI

Resolve 인스펙터 그룹 순서:

1. **Look:** 프리셋, 전체 강도(Mix)
2. **Input/Output:** 입력 색공간, 출력 모드, Rec.709 하이라이트 확장
3. **Stock:** 모드(LUT / 파라메트릭), 스톡, 노광
4. **Develop·Finish:** push/pull, printer light, 채도, richness, split tone
5. **Halation:** 강도, 반경, threshold, 색
6. **Grain:** gauge, 강도, 크기, 거칠기, 부드러움, 컬러 그레인
7. **Diffusion:** 블룸, 소프트닝
8. **Optics:** 비네팅, 색수차
9. **Temporal:** gate weave, flicker (UI 묶음 기준이며 처리 순서는 4장을 따릅니다)
10. **Inspect:** 보기 모드(결과·분할·할레이션만·그레인만), 스코프, Status Strip

기본값 원칙:

- **Status Strip은 꺼 둡니다.** 실측에서 렌더 출력에 찍히는 문제가 확인되었습니다.
- 플러그인을 처음 넣었을 때는 Speak처럼 효과가 없는 상태(identity)로 시작하고, 프리셋을 고르면 값이 채워집니다. 기존 노드 트리에 넣자마자 화면이 바뀌는 것을 막기 위해서입니다.

## 8. 테스트·검증

| 단계 | 내용 |
| --- | --- |
| CPU 게이트 | Speak 기존 게이트 유지 + 신규 모듈별 게이트(스톡 LUT 정확도, flicker 결정성, 색수차 중심 불변, 그레인 RMS가 설정값과 일치) |
| GPU parity | Metal·OpenCL이 CPU 기준과 평균 2e-5 이내로 일치 |
| Describe 스모크 | OFX describe·load·unload가 크래시 없이 끝남 |
| Resolve 실측 | 무료판에서 로드, 1080p·UHD 재생 fps 측정(UHD는 아직 측정 전), Deliver 렌더(H.264, ProRes) 1:1 크롭 비교 |
| 시각 비교 | 같은 AI 영상 클립에 Film Look Creator를 적용한 결과와 비교(Studio 사용 환경을 확보할 수 있을 때) |

## 9. 라이선스·상표

- 저장소 라이선스는 MIT입니다. `NOTICE`에 Speak(MIT), Fixer(Apache 2.0), rcs-film-grain(MIT, 참고만 할 경우 표기) 출처를 적습니다.
- Fixer에서 가져온 파일은 Apache 2.0 헤더를 유지합니다.
- 스톡 데이터는 제조사 datasheet를 디지타이즈한 값이며 제조사가 제공하거나 보증한 것이 아니라고 README에 명시합니다.
- Kodak, Fujifilm, Ilford, Blackmagic Design과 관계없음을 명시합니다.
- 스톡 이름은 실제 이름을 텍스트로만 씁니다. 제조사 로고, 브랜드 글꼴·디자인은 쓰지 않습니다.
- 플러그인 이름과 레포 이름에는 제조사 브랜드를 넣지 않습니다.
- README, 플러그인 설명(OFX description), 툴팁에 "제조사와 관계없는 참고용 에뮬레이션"임을 명시합니다.

## 10. 로드맵

| 단계 | 내용 | 완료 기준 |
| --- | --- | --- |
| M0 | Speak fork, 이름·식별자·그룹·번들 이름 변경, CUDA 삭제, Status Strip 기본값 끔, 기본 입력 Rec.709 | 빌드·테스트 통과, Resolve 로드 |
| M1 | 그레인 개선(범위 확대, gauge 프리셋, 거칠기·부드러움) | 1:1 크롭에서 16mm·Super 8 그레인이 눈에 보임 |
| M2 | 스톡 LUT 모드(2단계 bake 파이프라인, 12종, tetrahedral 커널, 할레이션 연결, CPU·Metal·OpenCL) | Fixer 원본 대비 dE 기준 통과, LUT 모드에서 할레이션 동작, 1080p 실시간 유지 |
| M3 | 소프트닝, 색수차, flicker | 모듈별 게이트 통과 |
| M4 | Look 프리셋, Rec.709 하이라이트 확장, 카메라 log 입력 | AI 영상 샘플 3개로 시각 검증 |
| M5 | Windows 빌드 CI(GitHub Actions), README 설치 안내(직접 빌드, 차단 해제 방법), 공개 배포 | 릴리스 노트, macOS 빌드 파일, Windows "미검증" 표기 |

- OpenCL은 macOS에서도 parity 테스트를 돌릴 수 있으므로 각 단계에서 Metal과 함께 맞춥니다. 뒤로 미루면 구조체 레이아웃 테스트(G1)가 깨집니다.
- 서명·notarization된 설치 파일(.pkg)이 필요해지면 Apple Developer Program(유료)에 가입해 추가합니다.

## 11. 미결정 사항

현재 없습니다. 2026-11-29에 OFX 그룹 이름, Windows 검증 방식, CUDA 삭제, macOS 배포 방식을 결정해 2장에 반영했습니다.
