# KeeKee Resolver Film Look

DaVinci Resolve용 오픈소스 필름 룩 OpenFX 플러그인입니다. Resolve 무료판에서 노드 하나로 필름 스톡의 색과 톤, 할레이션, 그레인, 디퓨전, 렌즈·시간 특성을 적용합니다. AI로 만든 Rec.709 영상에 필름 질감을 입히는 용도를 우선으로 기본값과 프리셋을 정했습니다.

- Resolve에 보이는 이름: **KeeKee Resolver Film Look** (Effects > OpenFX > KeeKee)
- 버전: 0.1.0 ([CHANGELOG.md](CHANGELOG.md))
- 라이선스: MIT ([LICENSE](LICENSE), [NOTICE](NOTICE))
- 기반: [Speak](https://github.com/amateurmenace/Speak) v1.0.0 (MIT), 스톡 데이터는 [AllastorV/Fixer](https://github.com/AllastorV/Fixer) (Apache 2.0)

## 주요 기능

- **Look 프리셋 8종:** 35mm Tungsten Night, 35mm Daylight, 16mm Documentary, Super 8 Home Movie, Portrait Soft, Slide Vivid, Mono Classic, Subtle Finish. 고르면 관련 값을 한꺼번에 써 주고, 이후에는 자유롭게 조정할 수 있습니다. `Reset (neutral)`로 모든 값을 기본값으로 되돌릴 수 있습니다.
- **필름 스톡 12종:** 네거 → printer light → 프린트로 이어지는 2단계 모델을 테이블로 구워 넣었습니다. Push / Pull과 printer light를 조정할 수 있습니다.
- **입력 색공간:** Rec.709 (Gamma 2.4, 기본값), DaVinci Wide Gamut / Intermediate, DWG Linear, ACEScct, Linear, 카메라 log 5종(ARRI LogC3·LogC4, Sony S-Log3, Apple Log, Blackmagic Film Gen 5).
- **그레인:** 농도 영역 그레인, Film Gauge 프리셋(Super 8~65mm), 거칠기·부드러움·컬러 조절.
- **할레이션, 블룸, 소프트닝, 비네팅, 색수차, gate weave, flicker**
- **Highlight Rebuild (실험 기능):** Rec.709 소스의 잘린 하이라이트 범위를 추정해 넓힙니다. 원본에 없는 정보를 만드는 처리라 클립마다 결과가 다를 수 있습니다.
- 처음 넣었을 때는 입력이 그대로 나옵니다(모든 효과의 기본값이 0).
- 렌더 backend: CPU, Metal(macOS), OpenCL

파라미터별 설명, 프리셋 값, 스톡 그레인 계수는 [docs/USAGE.md](docs/USAGE.md)에 정리했습니다.

## 필름 스톡

| 분류 | 스톡 | 프린트 |
| --- | --- | --- |
| 시네마 네거 | Kodak Vision3 50D, 250D, 200T, 500T, Fuji Eterna Vivid 500 | Kodak 2383 |
| 스틸 네거 | Kodak Portra 160, 400, 800, Kodak Gold 200, Kodak Ektar 100 | Kodak Endura 인화지 |
| 리버설 | Kodak Ektachrome E100 | 없음(슬라이드를 직접 봄) |
| 흑백 | Kodak Tri-X 400 | Ilford Multigrade IV RC |

> 제조사와 관계없는 참고용 에뮬레이션입니다. 스톡 데이터는 제조사가 공개한 technical data를 디지타이즈한 근사값이며, Kodak, Fujifilm, Ilford가 제공하거나 보증한 것이 아닙니다. 스톡 이름은 어떤 자료로 계산했는지 설명하는 용도로만 씁니다. 할레이션 강도, 그레인 계수, 프리셋 값은 측정값이 아니라 직접 정한 모델 값입니다.

## 플랫폼 지원

| 플랫폼 | 상태 |
| --- | --- |
| macOS (Apple Silicon, Metal) | 빌드와 자동 테스트(CPU 게이트, Metal·OpenCL parity, describe)를 확인했습니다(Apple M3 Pro). 0.1.0을 Resolve 안에서 실행한 검증은 아직 하지 않았습니다. 기반인 Speak 원본은 Resolve 21 무료판에서 로드·재생을 확인했습니다 |
| macOS (Intel) | universal 바이너리(x86_64 포함)로 빌드하지만 실행은 검증하지 않았습니다 |
| Windows | GitHub Actions에서 빌드와 번들 조립만 확인했습니다. Resolve에서 실행은 검증하지 않았습니다 |
| Linux | `plugin/Makefile`에 빌드 설정은 있지만 빌드·실행 모두 검증하지 않았습니다 |

## 설치

### 다른 컴퓨터에서 쓰려면

플러그인은 컴퓨터마다 따로 설치해야 합니다. Resolve 프로젝트에는 플러그인 설정값만 저장되므로, 프로젝트를 옮겨도 그 컴퓨터에 플러그인이 없으면 노드가 동작하지 않습니다. 컴퓨터 종류에 맞는 방법을 골라 주세요.

| 대상 컴퓨터 | 방법 | 안내 |
| --- | --- | --- |
| Mac (Apple Silicon·Intel, macOS 11 이상) | 소스를 받아 직접 빌드 (권장) | 아래 "macOS: 소스에서 직접 빌드하는 경우" |
| Mac | 이미 빌드한 번들을 복사 | 아래 "macOS: 빌드된 번들을 다른 Mac으로 옮기는 경우" |
| Mac | 릴리스 zip 사용 | 아래 "macOS: 릴리스 zip을 받은 경우". GitHub Releases에 zip이 게시된 경우에만 해당합니다 |
| Windows | 소스를 받아 CMake로 빌드 | 아래 "Windows (미검증)" |
| Linux | `plugin/Makefile`로 빌드 | 빌드와 실행 모두 검증하지 않았습니다 |

어느 방법이든 마지막에는 `KeeKeeResolverFilmLook.ofx.bundle` 폴더가 통째로 OFX 플러그인 폴더에 들어가야 합니다.

- macOS: `/Library/OFX/Plugins`
- Windows: `C:\Program Files\Common Files\OFX\Plugins`
- Linux: `/usr/OFX/Plugins`

스톡 테이블이 번들 안(`Contents/Resources`)에 들어 있으므로 `.ofx` 파일 하나만 옮기면 Film Stock을 고를 때 오류가 납니다. 설치한 뒤에는 Resolve를 다시 시작하고, Color 페이지의 Effects > OpenFX > KeeKee에서 플러그인을 확인해 주세요.

같은 프로젝트를 여러 컴퓨터에서 열 때는 **같은 버전의 플러그인**을 설치해 주세요. 버전이 다르면 파라미터 구성이 달라 결과가 달라질 수 있습니다.

### macOS: 빌드된 번들을 다른 Mac으로 옮기는 경우

한 Mac에서 빌드한 번들은 universal 바이너리(arm64 + x86_64)라서 다른 Mac에서도 그대로 쓸 수 있습니다.

1. 빌드한 Mac의 `plugin/KeeKeeResolverFilmLook.ofx.bundle` 폴더를 zip으로 묶어 옮깁니다(USB, AirDrop, 공유 폴더 등).
2. 옮긴 Mac에서 압축을 풀고, 차단 표시(quarantine)를 지운 뒤 복사합니다. AirDrop이나 인터넷으로 받은 파일에는 차단 표시가 붙기 때문입니다.

   ```sh
   xattr -dr com.apple.quarantine ~/Downloads/KeeKeeResolverFilmLook.ofx.bundle
   sudo mkdir -p /Library/OFX/Plugins
   sudo rm -rf /Library/OFX/Plugins/KeeKeeResolverFilmLook.ofx.bundle
   sudo cp -R ~/Downloads/KeeKeeResolverFilmLook.ofx.bundle /Library/OFX/Plugins/
   ```

3. Resolve를 다시 시작합니다.

### macOS: 릴리스 zip을 받은 경우

릴리스 zip(`KeeKeeResolverFilmLook-0.1.0-macOS-unsigned.zip`)은 Apple 서명·notarization을 하지 않은 빌드입니다. 그대로 설치하면 macOS가 플러그인을 차단하므로, 압축을 푼 뒤 차단 표시(quarantine)를 먼저 지워 주세요.

1. zip을 풀면 `KeeKeeResolverFilmLook-0.1.0-macOS-unsigned` 폴더가 생깁니다.
2. 터미널에서 차단 표시를 지웁니다. 경로는 압축을 푼 위치에 맞게 바꿔 주세요.

   ```sh
   xattr -dr com.apple.quarantine ~/Downloads/KeeKeeResolverFilmLook-0.1.0-macOS-unsigned
   ```

3. 번들을 `/Library/OFX/Plugins`에 복사합니다. 관리자 암호를 묻습니다.

   ```sh
   cd ~/Downloads/KeeKeeResolverFilmLook-0.1.0-macOS-unsigned
   sudo mkdir -p /Library/OFX/Plugins
   sudo rm -rf /Library/OFX/Plugins/KeeKeeResolverFilmLook.ofx.bundle
   sudo cp -R KeeKeeResolverFilmLook.ofx.bundle /Library/OFX/Plugins/
   ```

   같은 폴더의 `Install KeeKee Resolver Film Look (macOS).command`를 더블클릭해도 같은 위치에 복사됩니다. 2번을 먼저 해야 이 스크립트도 실행됩니다.

4. Resolve를 다시 시작합니다.

### macOS: 소스에서 직접 빌드하는 경우

Xcode 없이 Command Line Tools만으로 빌드할 수 있습니다. 직접 빌드한 파일에는 차단 표시가 붙지 않으므로 `xattr` 단계가 필요 없습니다.

```sh
xcode-select --install          # Command Line Tools가 없을 때만
git clone https://github.com/you4jang/resolve-film-look-plugin.git
cd resolve-film-look-plugin/plugin
make
sudo mkdir -p /Library/OFX/Plugins
sudo rm -rf /Library/OFX/Plugins/KeeKeeResolverFilmLook.ofx.bundle
sudo cp -R KeeKeeResolverFilmLook.ofx.bundle /Library/OFX/Plugins/
```

`sudo make install`로도 같은 위치에 복사됩니다. 번들 안의 `Contents/Resources`에 스톡 테이블이 들어 있으므로 번들 폴더를 통째로 옮겨 주세요.

### Windows (미검증)

Windows 빌드는 CI에서 컴파일만 확인했고, Resolve 안에서의 동작은 확인하지 않았습니다.

**소스에서 빌드하는 경우** (Visual Studio 2022 C++ 빌드 도구, CMake, vcpkg 필요)

```bat
git clone https://github.com/you4jang/resolve-film-look-plugin.git
cd resolve-film-look-plugin
vcpkg install opencl:x64-windows
cmake -B build -A x64 -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
```

빌드 폴더에 만들어진 `KeeKeeResolverFilmLook.ofx.bundle` 폴더를 `C:\Program Files\Common Files\OFX\Plugins`에 통째로 복사해 주세요. vcpkg 경로는 설치 위치에 맞게 바꿔 주세요.

**릴리스 zip을 받은 경우** (GitHub Releases에 게시된 경우에만 해당)

`KeeKeeResolverFilmLook-0.1.0-Windows-untested.zip`을 풀고 `Install KeeKee Resolver Film Look (Windows).bat`를 실행하거나, `KeeKeeResolverFilmLook.ofx.bundle` 폴더를 위 경로에 복사해 주세요. zip 안의 `INSTALL-WINDOWS.txt`에 자세한 방법이 있습니다.

### 플러그인이 목록에 보이지 않을 때

Resolve는 OFX 플러그인 목록을 캐시합니다. Resolve를 완전히 종료한 뒤 캐시 파일을 지우고 다시 실행해 주세요.

- macOS: `~/Library/Application Support/Blackmagic Design/DaVinci Resolve/OFXPluginCacheV2.xml`
- Windows: `%APPDATA%\Blackmagic Design\DaVinci Resolve\Support\OFXPluginCacheV2.xml`

```sh
rm ~/Library/Application\ Support/Blackmagic\ Design/DaVinci\ Resolve/OFXPluginCacheV2.xml
```

## Resolve에서 쓰는 법

1. Color 페이지에서 노드 트리의 **마지막 노드**에 적용합니다(Effects > OpenFX > KeeKee > KeeKee Resolver Film Look). 다른 보정은 앞 노드에서 끝내 주세요.
2. **Input Color Space**를 이 노드가 받는 영상의 색공간에 맞춥니다. OFX는 색공간을 알려 주지 않으므로 직접 골라야 합니다.
   - Resolve 기본 프로젝트(DaVinci YRGB, Rec.709)와 AI 영상: `Rec.709 (Gamma 2.4)`(기본값)
   - DaVinci Wide Gamut 색 관리 타임라인: `DaVinci Wide Gamut / Intermediate`
   - 카메라 log 원본을 CST 없이 바로 받는 경우: 해당 카메라 항목
3. **Look**에서 프리셋을 고릅니다. 프리셋은 입력 색공간에 따라 Highlight Rebuild를 다르게 쓰므로, 입력 색공간을 먼저 맞춰 주세요.
4. **Strength**로 전체 강도를 조절하고, 필요한 값을 다듬습니다.
5. **Output**은 보통 `Working space`로 둡니다. 색 관리를 하지 않는 프로젝트에서 log 입력을 Rec.709로 바로 내보낼 때만 `Bake to Rec.709`를 씁니다.
6. Status Strip과 스코프는 렌더 결과에 그대로 찍히므로 출력 전에 꺼 주세요(기본값은 꺼짐).

Film Stock을 쓰면 결과에 프린트의 톤 매핑이 이미 들어 있습니다. 이 노드 뒤에 DRT·ODT로 톤 매핑을 다시 넣지 마세요.

## MCP로 Resolve를 연결해 쓰기

AI 에이전트가 MCP로 Resolve를 조작해 여러 클립에 Look을 일괄 적용하는 방법과, 에이전트에게 줄 작업지침 프롬프트는 [docs/MCP.md](docs/MCP.md)에 있습니다. Resolve 스크립팅 API로는 노드에 플러그인을 직접 추가할 수 없어서, 플러그인 설정을 DRX 파일로 저장해 두고 적용하는 방식을 씁니다. 이 절차는 아직 실제로 검증하지 않았습니다.

## AI 영상 권장 워크플로

AI 영상은 대부분 8bit Rec.709 MP4입니다. 다음 순서를 권장합니다.

1. **입력:** Input Color Space를 `Rec.709 (Gamma 2.4)`로 둡니다(기본값).
2. **Look 프리셋:** 처음에는 `Subtle Finish`(전체 강도를 낮춘 마무리용)나 `35mm Daylight`에서 시작하는 것을 권장합니다. 프리셋이 Highlight Rebuild를 2.5로 써서 흰색이 회색으로 뜨는 것을 막습니다.
3. **Exposure:** 장면 밝기에 맞춰 Exposure(Stock 그룹)를 조정합니다. 프리셋은 18% 회색이 출력 약 0.45에 오도록 맞춰 두었습니다.
4. **그레인은 마지막까지 유지:** 그레인은 8bit 소스의 밴딩을 가리는 역할도 합니다. 강도를 줄이더라도 끄지 않는 것을 권장합니다. 이 노드 뒤에 노이즈 제거나 샤픈을 넣지 마세요.
5. **2.39:1 레터박스:** 플러그인에는 없습니다. Resolve의 **Timeline > Output Blanking**에서 비율을 고르세요(무료판에서 사용할 수 있습니다).

필름 룩 기준은 채도와 대비를 낮추고, 그레인은 넣고, 할레이션·블룸은 약하게, 샤픈은 빼고 살짝 소프트닝하는 것입니다. 프리셋 값도 이 기준으로 잡았습니다.

## 개발자용: 빌드와 테스트

### 빌드

```sh
cd plugin
make clean && make
```

`plugin/KeeKeeResolverFilmLook.ofx.bundle`이 만들어집니다(arm64 + x86_64 universal). 헤더(`speak_core.h`, `SpeakParams.h`, `speak_looks.h` 등)를 고친 뒤에는 `make clean && make`로 다시 빌드해 주세요. Makefile이 헤더 의존성을 추적하지 않습니다.

Windows는 `CMakeLists.txt`(MSVC, OpenCL)로 빌드합니다.

```sh
cmake -B build -A x64 -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
```

### 테스트

`test/` 디렉터리에서 실행합니다. 스톡 테이블을 읽는 테스트가 있으므로 반드시 `test/`에서 실행해 주세요. 각 테스트는 마지막 줄에 결과를 출력합니다.

```sh
cd test

# CPU 게이트와 control arm
c++ -O2 -std=c++14 -I../plugin test_speak.cpp -o test_speak && ./test_speak
c++ -O2 -std=c++14 -I../plugin test_speak_macbeth.cpp -o test_speak_macbeth && ./test_speak_macbeth
c++ -O2 -std=c++14 -I../plugin test_speak_split.cpp -o test_speak_split && ./test_speak_split
c++ -O2 -std=c++14 -I../plugin proto_halation.cpp -o proto_halation && ./proto_halation

# 스톡 LUT (Fixer 대비 정확도), 카메라 log 입력 (colour-science 기준값), Look 프리셋
c++ -O2 -std=c++14 -I../plugin test_stock.cpp -o test_stock && ./test_stock
c++ -O2 -std=c++14 -I../plugin test_colorspace.cpp -o test_colorspace && ./test_colorspace
c++ -O2 -std=c++14 -I../plugin test_looks.cpp -o test_looks && ./test_looks

# GPU parity (Metal, OpenCL)
c++ -O2 -std=c++14 -I../plugin test_speak_metal.mm ../plugin/SpeakMetalKernel.mm \
    -framework Metal -framework Foundation -o test_speak_metal && ./test_speak_metal
c++ -O2 -std=c++14 -I../plugin test_speak_opencl.cpp ../plugin/SpeakOpenCLKernel.cpp \
    -framework OpenCL -o test_speak_opencl && ./test_speak_opencl

# OpenCL 커널 오프라인 컴파일
c++ -O2 -std=c++14 compile_opencl.cpp -framework OpenCL -o compile_opencl
awk '/R"CLC\(/{flag=1;next} /^\)CLC";/{flag=0} flag' ../plugin/SpeakOpenCLKernel.cpp > /tmp/speak.cl
./compile_opencl /tmp/speak.cl

# Describe 스모크 테스트 (먼저 plugin/에서 make)
c++ -O2 -std=c++14 -I../ofx/include test_describe.cpp -o test_describe
./test_describe ../plugin/KeeKeeResolverFilmLook.ofx.bundle/Contents/MacOS/KeeKeeResolverFilmLook.ofx
```

- `test_colorspace`는 카메라 log 입력의 전달 함수, 18% 회색 코드값, 색역 변환을 `test/fixtures/colorspace_ref.h`와 대조합니다. 기준값은 `tools/colorspace/make_colorspace_fixture.py`가 colour-science로 계산합니다.
- `test_looks`는 프리셋 값이 파라미터 범위 안에 있는지, 스톡·게이지 조합, 18% 회색 출력, 게이지별 그레인 크기 순서, Reset (neutral)의 입력 보존을 확인합니다.
- `test_describe`는 플러그인 식별자, 파라미터 그룹 구성, 기본값과 범위가 `plugin/speak_looks.h`와 같은지 확인합니다.
- Apple의 OpenCL 런타임에서는 atomics 문제로 일부 스코프 케이스가 SKIP으로 표시됩니다. 테스트 실패가 아닙니다.

Python 도구(`tools/`)는 Python 3.12와 colour-science가 필요합니다. 환경 준비는 [tools/bake/README.md](tools/bake/README.md)를 참고해 주세요. lint는 `ruff check tools`입니다.

### 릴리스 zip 만들기

```sh
./build_release.sh
```

플러그인을 다시 빌드하고 ad-hoc 서명한 뒤 `release/KeeKeeResolverFilmLook-0.1.0-macOS-unsigned.zip`을 만듭니다. Apple Developer ID 서명과 notarization은 하지 않습니다. zip에는 번들, 설치 스크립트, README, USAGE, CHANGELOG, LICENSE, NOTICE, licenses/가 들어갑니다.

## 라이선스와 고지

- 이 저장소는 MIT 라이선스입니다([LICENSE](LICENSE)).
- [Speak](https://github.com/amateurmenace/Speak)(MIT)를 fork했습니다. 원본 문서는 [docs/speak/](docs/speak/)에 있습니다.
- 스톡 데이터와 bake 도구는 [AllastorV/Fixer](https://github.com/AllastorV/Fixer)(Apache 2.0)에서 가져왔습니다. 라이선스 전문은 [licenses/Apache-2.0.txt](licenses/Apache-2.0.txt)에 있습니다.
- 자세한 고지는 [NOTICE](NOTICE)를 참고해 주세요.
- Kodak, Fujifilm, Ilford, ARRI, Sony, Apple, Blackmagic Design 등 필름·장비 제조사와 관계없는 프로젝트입니다. DaVinci Resolve는 Blackmagic Design Pty. Ltd.의 상표입니다.
- 설계 문서는 [docs/DESIGN.md](docs/DESIGN.md)에 있습니다.
