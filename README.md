# resolve-film-look-plugin

DaVinci Resolve용 오픈소스 필름 룩 OpenFX 플러그인입니다. Resolve 무료판에서 노드 하나로 필름 스톡 색, 할레이션, 블룸, 그레인, 렌즈·시간 특성을 적용하는 것을 목표로 합니다.

Resolve에 보이는 플러그인 이름은 **KeeKee Resolver Film Look**입니다.

## 현재 상태

M0 단계입니다. [Speak](https://github.com/amateurmenace/Speak) v1.0.0을 가져와 이름·식별자를 바꾸고, CUDA 경로를 지우고, 기본값 두 가지를 바꿨습니다. 필름 톤·할레이션·블룸·그레인·gate weave 같은 처리는 Speak와 같습니다.

- 기본 입력 색공간: Rec.709 (Gamma 2.4)
- Status Strip: 기본으로 꺼져 있습니다
- 렌더 backend: CPU, Metal(macOS), OpenCL

스톡 LUT 모드, 그레인 개선, 소프트닝·색수차·flicker, Look 프리셋은 아직 없으며 이후 단계에서 추가할 예정입니다. 전체 계획은 [docs/DESIGN.md](docs/DESIGN.md)를 참고해 주세요.

## macOS 빌드

Xcode 없이 Command Line Tools만으로 빌드할 수 있습니다.

```sh
cd plugin
make
```

빌드가 끝나면 `plugin/KeeKeeResolverFilmLook.ofx.bundle`이 만들어집니다. 바이너리는 arm64와 x86_64를 함께 담은 universal 형식입니다.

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

# GPU parity (Metal, OpenCL)
c++ -O2 -std=c++14 -I../plugin test_speak_metal.mm ../plugin/SpeakMetalKernel.mm \
    -framework Metal -framework Foundation -o test_speak_metal && ./test_speak_metal
c++ -O2 -std=c++14 -I../plugin test_speak_opencl.cpp ../plugin/SpeakOpenCLKernel.cpp \
    -framework OpenCL -o test_speak_opencl && ./test_speak_opencl

# Describe 스모크 테스트 (먼저 plugin/에서 make를 실행해 주세요)
c++ -O2 -std=c++14 -I../ofx/include test_describe.cpp -o test_describe
./test_describe ../plugin/KeeKeeResolverFilmLook.ofx.bundle/Contents/MacOS/KeeKeeResolverFilmLook.ofx
```

`test_describe`는 플러그인 식별자(`com.keekee.ResolverFilmLook`), 표시 이름, OFX 그룹(`KeeKee`), CUDA 미지원 선언, Status Strip·입력 색공간 기본값도 함께 확인합니다.

Apple의 OpenCL 런타임에서는 일부 스코프 케이스가 SKIP으로 표시될 수 있습니다. 런타임의 atomics 문제 때문이며 테스트 실패가 아닙니다.

## Windows·Linux

Windows는 `CMakeLists.txt`(OpenCL), Linux는 `plugin/Makefile`(OpenCL)로 빌드하도록 되어 있습니다. 두 플랫폼 모두 아직 빌드·실행 검증을 하지 않았습니다.

## 기반 프로젝트

- [amateurmenace/Speak](https://github.com/amateurmenace/Speak) (MIT): 필름 톤·할레이션·그레인 엔진. 원본 문서는 [docs/speak/](docs/speak/)에 보관합니다.
- [AllastorV/Fixer](https://github.com/AllastorV/Fixer) (Apache 2.0): 필름 스톡 datasheet 데이터와 스펙트럼 시뮬레이션(도입 예정)

라이선스는 MIT입니다. 자세한 고지는 [LICENSE](LICENSE)와 [NOTICE](NOTICE)를 참고해 주세요.

Kodak, Fujifilm, Ilford, Blackmagic Design 등 필름·장비 제조사와 관계없는 프로젝트입니다.
