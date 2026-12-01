# 변경 기록

## v0.2.0 (2026-12-01)

모던 필름 룩으로 범위를 좁혔습니다. 최신 필름(Kodak Vision3 등)으로 찍고 깨끗하게 스캔한 영화의 색감과 톤만 남기고, 옛날 필름 느낌을 내던 기능은 UI·프리셋·CPU/Metal/OpenCL 커널·테스트에서 코드째 뺐습니다. 플러그인 버전은 OFX 기준 0.2입니다.

### 뺀 기능

- 그레인(Grain, Size, Roughness, Softness, Colour)과 Film Gauge 프리셋, 스톡 그레인 계수
- 할레이션, 블룸·Veiling Floor, 비네팅, 색수차, gate weave, flicker
- 그레인 매트(Matte Source, Matte Floor, Hush 연동 key 입력)와 Setup Guide 화면
- 할레이션·그레인·블룸 분리 보기(View)
- Look 프리셋 16mm Documentary, Super 8 Home Movie(그레인·흔들림이 핵심인 빈티지 프리셋)

### 바뀐 것

- 파라미터 그룹이 Look, Input / Output, Stock, Develop / Finish, Diffusion(Softening만), Inspect 6개가 됐습니다.
- 남은 Look 프리셋 6종은 스톡, Exposure, Push / Pull, Softening만 씁니다. 18% 회색 출력은 이전과 같습니다.
- 색·톤 경로의 출력은 이전 빌드와 비트 단위로 같습니다(`test_stock`의 M1·M2 골든 해시, `test_speak`의 G58a 해시로 확인).

## v0.1.0 (2026-11-29)

첫 공개 버전입니다. [Speak](https://github.com/amateurmenace/Speak) v1.0.0(MIT)을 바탕으로 했습니다. macOS(Apple Silicon, Metal)에서 빌드와 테스트를 확인했고, Windows는 빌드만 확인했습니다. 플러그인 버전은 OFX 기준 0.1입니다.

### M0: Speak 가져오기

- 플러그인 식별자 `com.keekee.ResolverFilmLook`, 표시 이름 `KeeKee Resolver Film Look`, OFX 그룹 `KeeKee`로 바꿨습니다.
- CUDA 경로를 지우고 CPU·Metal·OpenCL 3개 backend만 남겼습니다.
- 기본 입력 색공간을 Rec.709 (Gamma 2.4)로, Status Strip 기본값을 꺼짐으로 바꿨습니다.

### M1: 그레인

- Grain 범위를 0~4로 넓히고 1.0을 Super 35 기준 강도로 다시 맞췄습니다.
- Film Gauge 프리셋(Super 8, 16mm, Super 16, 35mm 2-perf, Super 35, 65mm)을 추가했습니다. 고르면 Grain, Grain Size, Grain Roughness, Halation Radius를 함께 써 줍니다.
- Grain Roughness, Grain Softness, Grain Colour를 추가했습니다.

### M2: 스톡 LUT 모드

- Film Stock에서 12종 스톡(Kodak Vision3 50D·250D·200T·500T, Fuji Eterna Vivid 500, Kodak Portra 160·400·800, Gold 200, Ektar 100, Ektachrome E100, Tri-X 400)을 고를 수 있습니다.
- [AllastorV/Fixer](https://github.com/AllastorV/Fixer)(Apache 2.0)의 2단계 모델(네거 3장 → printer light → 프린트)을 33³/41³ 테이블로 구웠습니다. Push / Pull과 printer light를 지원합니다.
- 스톡 모드에서도 할레이션이 동작합니다.

### M3: 노광과 렌즈·시간 특성

- Exposure, Highlight Rebuild(Rec.709 소스의 하이라이트 확장, 실험 기능), Softening, Chromatic Aberration, Flicker를 추가했습니다.
- Softening을 켠 상태에서 입력의 NaN·Inf 픽셀 하나가 화면 대부분으로 번지던 문제를 고쳤습니다. 블룸과 같은 방식으로 비정상 값은 그 픽셀 하나에만 남습니다.

### M4: Look 프리셋, 카메라 log 입력, 파라미터 그룹 재구성

- **Look 프리셋 8종**을 추가했습니다: 35mm Tungsten Night, 35mm Daylight, 16mm Documentary, Super 8 Home Movie, Portrait Soft, Slide Vivid, Mono Classic, Subtle Finish. 고르면 관련 파라미터를 써 주고, 이후에는 자유롭게 조정할 수 있습니다. 모든 look 파라미터를 기본값으로 되돌리는 `Reset (neutral)`도 있습니다.
  - 그레인 강도는 게이지 강도 × 스톡 그레인 계수(Kodak Vision3 250D = 1.0 기준 모델 값)입니다.
  - Highlight Rebuild는 입력이 Rec.709면 2.5, scene-referred 입력이면 0으로 씁니다.
  - 18% 회색 입력이 Rec.709 출력 약 0.45에 오도록 프리셋별 Exposure를 맞췄습니다.
- **카메라 log 입력 5종**을 추가했습니다: ARRI LogC3 (EI 800) / AWG3, ARRI LogC4 / AWG4, Sony S-Log3 / S-Gamut3.Cine, Apple Log / Rec.2020, Blackmagic Film Gen 5 / BMD Wide Gamut Gen 5. colour-science로 계산한 기준값과 대조하는 테스트(`test/test_colorspace`)를 추가했습니다.
- **파라미터 그룹**을 설계 문서 7장 순서(Look, Input / Output, Stock, Develop / Finish, Halation, Grain, Diffusion, Optics, Temporal, Inspect)로 다시 묶었습니다. 파라미터 id는 바뀌지 않았습니다.
- **Enable 토글 변경(호환성 변경):** 할레이션·블룸·소프트닝·비네팅·색수차·gate weave·flicker를 한꺼번에 켜고 끄던 `enableOptics`(Enable Light)를 그룹별 토글로 나눴습니다.
  - `enableHalation`(새로 추가): 할레이션
  - `enableDiffusion`(새로 추가): 블룸, 소프트닝
  - `enableOptics`(의미 변경, 표시 이름 Enable Optics): 비네팅, 색수차
  - `enableTemporal`(새로 추가): gate weave, flicker
- Highlight Rebuild의 표시 이름을 `Highlight Rebuild (experimental)`로 바꿨습니다.

### 배포

- Apple 서명·notarization 없이 배포합니다. `build_release.sh`는 ad-hoc 서명한 macOS zip을 만듭니다. .pkg 설치 파일과 Developer ID 서명 경로는 없앴습니다.
- GitHub Actions에서 macOS 빌드·테스트와 Windows 빌드·번들 조립을 확인합니다. Windows 빌드는 Resolve에서 실행 검증을 하지 않았습니다.
