# resolve-film-look-plugin

DaVinci Resolve용 오픈소스 필름 룩 OpenFX 플러그인입니다. Resolve 무료판에서 노드 하나로 필름 스톡 색, 할레이션, 블룸, 그레인, 렌즈·시간 특성을 적용하는 것을 목표로 합니다.

Resolve에 보이는 플러그인 이름은 **KeeKee Resolver Film Look**입니다.

## 현재 상태

M3 단계입니다. [Speak](https://github.com/amateurmenace/Speak) v1.0.0을 가져와 이름·식별자를 바꾸고 CUDA 경로를 지운 M0, 그레인을 개선한 M1, 스톡 LUT 모드를 추가한 M2에 이어 노광(Exposure)·하이라이트 복원(Highlight Rebuild)·소프트닝·색수차·flicker를 추가했습니다. 할레이션·블룸·gate weave는 Speak와 같습니다.

- 기본 입력 색공간: Rec.709 (Gamma 2.4)
- Status Strip: 기본으로 꺼져 있습니다
- 렌더 backend: CPU, Metal(macOS), OpenCL

### 그레인 (M1)

- **Grain 범위 0~4:** 1.0은 Super 35 기준 강도입니다. 1080p, Rec.709 18% 회색, Grain Colour 기본값(0.3)에서 출력 코드값을 채널당 RMS 약 0.012(8bit 기준 약 3단계) 흔드는 수준으로 맞췄습니다. 측정한 필름 값이 아니라 직접 정한 모델 값입니다.
- **Film Gauge 프리셋:** Super 8, 16mm, Super 16, 35mm 2-perf, Super 35 (4-perf), 65mm 중에서 고르면 Grain, Grain Size, Grain Roughness, Halation Radius 슬라이더 값을 함께 써 주고 Grain Softness는 0으로 둡니다. 값을 쓴 뒤에는 슬라이더를 자유롭게 조정할 수 있습니다. Enable Grain·Enable Light와 Grain Colour는 바꾸지 않습니다.
  - 그레인 값은 G = (18.66 / 프레임 높이)^0.8로 정한 모델 값입니다. 프레임 높이는 Super 8 4.01, 16mm 7.49, Super 16 7.41, 35mm 2-perf 9.35, Super 35 18.66, 65mm 23.01mm입니다. 작은 프레임일수록 더 크게 확대되어 그레인이 강하고 굵어지는 것을 완화해 반영했습니다.
  - Grain = G (Super 8 약 3.4, 16mm 약 2.1, 65mm 약 0.85), Grain Size = 0.148 × G % (Super 35는 1080p에서 약 1.6px, Super 8은 약 5.5px), Roughness = 0.3 × (G − 1), 최대 0.8 (Super 35·65mm는 0, Super 8 약 0.73)입니다.
  - Halation Radius는 약 0.23mm 할레이션 링을 프레임 높이로 나눈 물리 비례 값입니다.
- **Grain Roughness·Softness (0~1, 기본 0):** Roughness는 픽셀 단위 노이즈를 섞어 그레인을 거칠게, Softness는 한 옥타브 큰 그레인을 섞어 부드럽고 뭉글하게 만듭니다. 전체 RMS는 ±10% 안에서 유지되고 공간 주파수 분포만 바뀝니다. 두 값이 0이면 그레인 모양은 기존(Speak) bandpass 그레인과 같습니다.
- **Grain Colour (0~1, 기본 0.3):** 0이면 세 채널이 같은 노이즈를 쓰는 흑백 그레인, 1이면 채널별로 완전히 독립된 컬러 그레인(기존 Speak 방식)입니다. 중간 값에서는 채널 간 상관이 1 − Colour가 됩니다. 채널별 그레인 세기는 값과 관계없이 같고, 값이 낮을수록 밝기 그레인이 강해 보입니다. 기본값 0.3은 모델 값입니다.
- 농도 영역 적용(어두운 부분에서 강함), 프레임마다 변하는 성질은 그대로입니다.

### 스톡 LUT 모드 (M2)

**Film Stock**(2 · Film Tone 그룹)에서 스톡을 고르면 톤 단계가 실제 필름 스톡의 2단계 모델로 바뀝니다. 기본값 `Parametric (curves)`는 기존 Speak 톤 곡선이며 M1과 비트 단위로 같은 결과를 냅니다.

| 분류 | 스톡 | 프린트 |
| --- | --- | --- |
| 시네마 네거 | Kodak Vision3 50D, 250D, 200T, 500T, Fuji Eterna Vivid 500 | Kodak 2383 |
| 스틸 네거 | Kodak Portra 160, 400, 800, Kodak Gold 200, Kodak Ektar 100 | Kodak Endura 인화지 |
| 리버설 | Kodak Ektachrome E100 | 없음(슬라이드를 직접 봄) |
| 흑백 | Kodak Tri-X 400 | Ilford Multigrade IV RC |

- 처리 순서: scene linear(비네팅, 할레이션 재노광 포함) → DaVinci Wide Gamut / Intermediate 인코딩 → 네거 테이블 3장(under·normal·over)을 **Push / Pull**(-2~+2 stop)로 혼합 → **Printer Light**(1 point = 0.025 logE, + 값이면 그 색이 줄어듭니다) → 프린트 테이블 → 감산 컬러·split tone·그레인·블룸.
- 결과는 프로젝터나 조명으로 본 프린트의 디스플레이 값입니다. 톤 매핑이 이미 들어 있으므로 이 노드 뒤에 출력 DRT·ODT로 톤 매핑을 다시 넣지 마세요. Rec.709 노드는 Rec.709 Gamma 2.4 그대로, DWG/DI 노드는 RCM이 톤 매핑 없이 변환하도록 설정해 주세요.
- 할레이션은 스톡 모드에서도 동작합니다. Enable Film Tone을 켜지 않아도 됩니다.
- Printer Light는 컬러 네거에서 R/G/B와 Master를 모두 쓰고, Tri-X는 Master만, Ektachrome은 프린트 단계가 없어 쓰지 않습니다. Strength는 입력과 스톡 결과를 섞습니다.
- 테이블은 [AllastorV/Fixer](https://github.com/AllastorV/Fixer)(Apache 2.0)의 스펙트럼 모델과 datasheet 데이터로 구웠습니다. 네거 33³, 프린트 41³, binary16 형식이며 합계 약 9.4MB입니다. Fixer 원본 경로(65³ float32) 대비 색차 dE2000은 20개 조건 모두 중앙값 0.39 이하, p95 1.15 이하입니다(`test/test_stock`).
- 할레이션 강도 같은 스톡별 기본값과 그레인-granularity 연동은 M4 Look 프리셋에서 다룹니다. 스톡의 granularity 값은 `stocks/<id>/stock.json`에 측정값·추정값 표시와 함께 들어 있습니다.
- 다시 굽는 방법은 [tools/bake/README.md](tools/bake/README.md)를 참고해 주세요.

> Kodak, Fujifilm, Ilford와 관계없는 참고용 에뮬레이션입니다. 스톡 데이터는 제조사가 공개한 technical data를 디지타이즈한 근사값이며, 제조사가 제공하거나 보증한 것이 아닙니다. 스톡 이름은 어떤 자료를 바탕으로 계산했는지 설명하는 용도로만 씁니다.

### 노광·소프트닝·색수차·flicker (M3)

새 파라미터 6개는 모두 기본값에서 효과가 없고(M2와 비트 단위로 같은 출력), 다른 단계처럼 Strength를 따릅니다(Strength 0이면 원본 그대로입니다).

- **Exposure (stops, -4~+4, 1 · Color 그룹):** 입력을 linear로 푼 직후의 장면 빛에 2^Exposure를 곱합니다. 비네팅·할레이션·스톡 LUT·파라메트릭 톤과 스코프가 모두 이 값을 보므로, +1 stop은 입력 빛을 두 배로 한 결과와 같습니다.
- **Highlight Rebuild (stops, 0~5, 1 · Color 그룹):** Rec.709 같은 화면용 소스는 흰색이 18% 회색보다 약 2.5 stop밖에 밝지 않아, 스톡을 걸면 흰색이 밝은 회색으로 찍혀 화면이 어둡고 탁해집니다. 이 값을 올리면 화면 흰색(1.0)을 2^값만큼 밝은 장면 하이라이트로 넓힌 뒤 필름에 넣습니다.
  - 기준값 d = √(min(R,G,B) × Y)(Y는 작업 색역의 휘도, 음수는 0)로 이득 g(d)를 정해 세 채널에 같이 곱합니다. g는 d ≤ 0.18에서 1, 0.18~1에서 1 + (P − 1)·((d − 0.18)/0.82)², 1 위에서는 1에서의 기울기로 이어지는 직선입니다(P = 2^값). 중립색에서는 d가 값 그대로라 18% 회색 이하는 바뀌지 않고 흰색은 P가 되며, 단조·C1 연속입니다. 색상·채도 비율은 유지됩니다.
  - 채도가 높은 색은 가장 작은 채널이 작아 거의 넓혀지지 않습니다. 순색(빨강·파랑·노랑 등)은 이득이 정확히 1이고, 파스텔은 같은 밝기의 중립색보다 적게 넓혀지므로 채도 높은 하이라이트가 하얗게 뜨지 않습니다.
  - Rec.709 흰색 패치를 Kodak Vision3 500T에 통과시킨 출력 코드값(G)은 Highlight Rebuild 0 / 2.5 / 4에서 0.792 / 0.963 / 0.976이고, 18% 회색은 세 경우 모두 0.408, 순색 빨강(1, 0, 0)은 세 경우 모두 RGB 0.710 / 0.250 / 0.394입니다.
  - 원본에 없는 하이라이트 범위를 추정해 만드는 처리입니다. 잘린 정보를 되살리는 것이 아니므로 클립마다 결과가 다를 수 있습니다.
- **Softening (0~1, 5 · Light 그룹):** AI 영상처럼 지나치게 선명한 소스를 약하게 흐리는 디퓨전입니다. 그레인을 더하기 전의 화면을 작은 블러(1080p에서 sigma 약 1.2px, 프레임 높이에 비례)와 섞습니다(1에서 섞는 비율 0.6, 모델 값). 평균 밝기와 평탄한 영역은 그대로이고, 1080p에서 1px 선·2px 격자의 대비는 약 76%, 8px 주기는 약 87%가 남습니다. 그레인은 소프트닝 뒤에 더하므로 흐려지지 않습니다.
- **Chromatic Aberration (0~1, 5 · Light 그룹):** 화면 중심을 기준으로 R은 바깥쪽, B는 안쪽으로 방사형으로 늘리고 G는 그대로 둡니다. 1에서 모서리가 프레임 높이의 0.3%(1080p에서 약 3.2px)씩 어긋납니다. gate weave와 같은 마지막 리샘플링 단계에서 처리하므로 가장자리에서는 그레인도 함께 어긋납니다. Result 보기에서만 적용됩니다.
- **Flicker (stops, 0~0.5) / Flicker Speed (0.25~4, 5 · Light 그룹):** 프레임 번호로 정해지는 부드러운 노이즈(2·4·8프레임 주기)로 화면 전체의 노광을 ±Flicker stop 안에서 흔듭니다. 같은 프레임은 항상 같은 값이며, 장기 평균은 0 stop입니다. 노광 단계에 들어가므로 스톡이나 톤 곡선을 거칩니다.
- Softening, Chromatic Aberration, Flicker는 Enable Light를 켜야 동작합니다. Exposure와 Highlight Rebuild는 다른 단계를 켜지 않아도 동작합니다.
- Metal, 1080p에서 스톡 + 할레이션 + 그레인 + 블룸(M2 기준 구성)은 5.5ms, 여기에 M3 모듈과 weave·비네팅까지 모두 켜면 9.8ms입니다(Apple M3 Pro).

Look 프리셋은 아직 없으며 이후 단계에서 추가할 예정입니다. 파라미터 그룹은 아직 Speak의 7개 그룹 구성을 따르며, [docs/DESIGN.md](docs/DESIGN.md) 7장의 그룹 구성은 이후 단계에서 반영할 예정입니다. 전체 계획은 [docs/DESIGN.md](docs/DESIGN.md)를 참고해 주세요.

## macOS 빌드

Xcode 없이 Command Line Tools만으로 빌드할 수 있습니다.

```sh
cd plugin
make
```

빌드가 끝나면 `plugin/KeeKeeResolverFilmLook.ofx.bundle`이 만들어집니다. 바이너리는 arm64와 x86_64를 함께 담은 universal 형식입니다.

```text
KeeKeeResolverFilmLook.ofx.bundle/Contents/
  Info.plist
  MacOS/KeeKeeResolverFilmLook.ofx
  Resources/stocks/<스톡 id>/   네거 테이블 3장, stock.json (Ektachrome은 view.bin 포함)
  Resources/prints/<프린트 id>/ print.bin, print.json
```

플러그인은 Resources의 테이블을 스톡을 처음 고를 때 한 번 읽습니다. 파일이 없거나 읽을 수 없으면 다른 처리로 대신하지 않고 렌더를 실패로 돌린 뒤 이유를 메시지로 표시합니다. 번들을 옮길 때는 Resources 폴더까지 함께 옮겨 주세요.

## 설치

만들어진 번들을 `/Library/OFX/Plugins`에 복사한 뒤 Resolve를 다시 시작해 주세요. 관리자 권한이 필요합니다.

```sh
sudo mkdir -p /Library/OFX/Plugins
sudo cp -R plugin/KeeKeeResolverFilmLook.ofx.bundle /Library/OFX/Plugins/
```

`cd plugin && sudo make install`로도 같은 위치에 복사됩니다.

Resolve에서는 **Effects > OpenFX > KeeKee > KeeKee Resolver Film Look**에서 찾을 수 있습니다.

서명·notarization을 하지 않은 빌드입니다. 직접 빌드한 파일은 그대로 쓸 수 있으며, 다른 곳에서 받은 빌드 파일의 차단 해제 방법은 이후 배포 단계에서 안내할 예정입니다.

## 테스트

`test/` 디렉터리에서 실행합니다. 각 테스트는 마지막 줄에 결과를 출력합니다.

```sh
cd test

# CPU 게이트와 control arm
c++ -O2 -std=c++14 -I../plugin test_speak.cpp -o test_speak && ./test_speak
c++ -O2 -std=c++14 -I../plugin test_speak_macbeth.cpp -o test_speak_macbeth && ./test_speak_macbeth
c++ -O2 -std=c++14 -I../plugin test_speak_split.cpp -o test_speak_split && ./test_speak_split
c++ -O2 -std=c++14 -I../plugin proto_halation.cpp -o proto_halation && ./proto_halation

# 스톡 LUT 게이트 (Fixer 대비 정확도 포함, Python 불필요)
c++ -O2 -std=c++14 -I../plugin test_stock.cpp -o test_stock && ./test_stock

# GPU parity (Metal, OpenCL)
c++ -O2 -std=c++14 -I../plugin test_speak_metal.mm ../plugin/SpeakMetalKernel.mm \
    -framework Metal -framework Foundation -o test_speak_metal && ./test_speak_metal
c++ -O2 -std=c++14 -I../plugin test_speak_opencl.cpp ../plugin/SpeakOpenCLKernel.cpp \
    -framework OpenCL -o test_speak_opencl && ./test_speak_opencl

# Describe 스모크 테스트 (먼저 plugin/에서 make를 실행해 주세요)
c++ -O2 -std=c++14 -I../ofx/include test_describe.cpp -o test_describe
./test_describe ../plugin/KeeKeeResolverFilmLook.ofx.bundle/Contents/MacOS/KeeKeeResolverFilmLook.ofx
```

`test_describe`는 플러그인 식별자(`com.keekee.ResolverFilmLook`), 표시 이름, OFX 그룹(`KeeKee`), CUDA 미지원 선언, Status Strip·입력 색공간 기본값, 그레인 파라미터 범위(Grain 0~4, Roughness·Softness·Colour, Film Gauge 항목), Film Stock 항목 13개와 기본값, Push / Pull 범위, M3 파라미터 6개(Exposure, Highlight Rebuild, Flicker, Flicker Speed, Softening, Chromatic Aberration)의 범위와 기본값도 함께 확인합니다.

`test_stock`의 S14는 M3 파라미터가 기본값일 때 스톡 LUT 모드 출력이 M2와 비트 단위로 같은지를, M2 빌드에서 미리 기록한 해시로 확인합니다. M3 모듈별 게이트는 `test_speak`의 G52~G56(Exposure, Highlight Rebuild, Flicker, Softening, Chromatic Aberration)과 `test_stock`의 S15·S16(스톡 모드의 Exposure, Highlight Rebuild)입니다.

`test_speak_metal`, `test_speak_opencl`, `test_stock`은 저장소 루트의 `stocks/`, `prints/`를 읽으므로 `test/` 디렉터리에서 실행해 주세요.

Apple의 OpenCL 런타임에서는 일부 스코프 케이스가 SKIP으로 표시될 수 있습니다. 런타임의 atomics 문제 때문이며 테스트 실패가 아닙니다.

## Windows·Linux

Windows는 `CMakeLists.txt`(OpenCL), Linux는 `plugin/Makefile`(OpenCL)로 빌드하도록 되어 있습니다. 두 플랫폼 모두 아직 빌드·실행 검증을 하지 않았습니다.

## 기반 프로젝트

- [amateurmenace/Speak](https://github.com/amateurmenace/Speak) (MIT): 필름 톤·할레이션·그레인 엔진. 원본 문서는 [docs/speak/](docs/speak/)에 보관합니다.
- [AllastorV/Fixer](https://github.com/AllastorV/Fixer) (Apache 2.0): 필름 스톡 datasheet 데이터와 스펙트럼 시뮬레이션. bake 도구는 [tools/bake/](tools/bake/), 라이선스 전문은 [licenses/Apache-2.0.txt](licenses/Apache-2.0.txt)에 있습니다

라이선스는 MIT입니다. 자세한 고지는 [LICENSE](LICENSE)와 [NOTICE](NOTICE)를 참고해 주세요.

Kodak, Fujifilm, Ilford, Blackmagic Design 등 필름·장비 제조사와 관계없는 프로젝트입니다. 스톡은 제조사와 관계없는 참고용 에뮬레이션입니다.
