# Resolve를 MCP로 연결해 플러그인 적용하기

AI 에이전트(Claude Code 등)가 MCP로 DaVinci Resolve를 조작해, 여러 클립에 KeeKee Resolver Film Look을 일괄 적용하는 방법입니다.

> **검증 상태:** 이 문서의 MCP 연결과 DRX 일괄 적용 절차는 이 저장소에서 실제로 실행해 확인하지 않았습니다. MCP 서버 설치 방법은 [samuelgursky/davinci-resolve-mcp](https://github.com/samuelgursky/davinci-resolve-mcp) README(2026-11-29 확인) 기준이고, 서버가 업데이트되면 달라질 수 있습니다. 처음 쓸 때는 5장의 "먼저 확인할 것"부터 진행해 주세요.

## 1. 먼저 알아둘 제약

1. **Resolve 스크립팅 API에는 노드에 OFX 플러그인을 추가하거나 플러그인 파라미터를 바꾸는 기능이 없습니다.** MCP 서버는 이 스크립팅 API를 쓰므로, 에이전트가 "노드에 플러그인을 넣고 Look을 35mm Tungsten Night로 바꿔"를 직접 수행할 수 없습니다.
2. 그래서 **플러그인이 들어간 그레이드를 `.drx` 파일로 한 번 저장해 두고, 에이전트는 그 파일을 클립에 적용**하는 방식으로 씁니다. 플러그인 설정은 사람이 Resolve 화면에서 한 번 만들고, 반복 적용만 에이전트가 맡습니다.
3. **Resolve 무료판은 외부 스크립팅이 막혀 있습니다.** MCP 서버가 제공하는 in-app bridge(Resolve 안에서 도는 스크립트)를 써야 합니다. MCP 서버 README에 따르면 이 bridge는 Resolve 21.0.x까지 확인되었고, 21.1부터는 Python 스크립팅이 Studio 전용으로 바뀌어 무료판에서 동작하지 않을 수 있습니다. Resolve > About에서 버전을 확인해 주세요.
4. 플러그인은 Resolve가 도는 컴퓨터에 미리 설치되어 있어야 합니다([README 설치 장](../README.md#설치)).

## 2. MCP 서버 설치

필요한 것: DaVinci Resolve 18.5 이상, Python 3.10~3.12 권장, Node.js(`npx` 사용 시).

```sh
npx davinci-resolve-mcp setup
```

설치 프로그램이 가상환경을 만들고, 사용할 MCP 클라이언트(Claude Code, Claude Desktop 등)의 설정에 서버를 등록합니다. 클라이언트별 설정 위치와 수동 등록 방법은 MCP 서버 저장소의 `docs/install.md`를 따라 주세요.

### Resolve Studio인 경우

Resolve에서 **Preferences > General > External scripting using**을 **Local**로 바꾼 뒤 Resolve를 다시 시작합니다.

### Resolve 무료판인 경우 (in-app bridge)

1. MCP 서버를 소스로 받아 bridge를 설치합니다.

   ```sh
   git clone https://github.com/samuelgursky/davinci-resolve-mcp.git
   cd davinci-resolve-mcp
   python install.py
   python scripts/install_resolve_bridge.py
   ```

2. macOS에서는 Resolve가 Python 3를 `PYTHON3HOME` 환경 변수와 `/usr/local/bin/python3` 두 곳에서만 찾습니다. Homebrew·uv 등으로 설치한 Python은 아래처럼 알려 줘야 Scripts 메뉴에 bridge가 보입니다. 이 설정은 재부팅하면 사라집니다.

   ```sh
   launchctl setenv PYTHON3HOME "$(python3 -c 'import sys; print(sys.prefix)')"
   ```

3. Resolve를 다시 시작하고 프로젝트를 연 뒤 **Workspace > Scripts > resolve_bridge**를 실행합니다. Resolve를 켤 때마다 다시 실행해야 합니다.

### 연결 확인

MCP 클라이언트를 다시 시작한 뒤 에이전트에게 "Resolve에 연결해서 현재 프로젝트 이름과 타임라인 클립 수를 알려 줘"라고 요청합니다. 값이 돌아오면 연결된 것입니다.

## 3. Look을 DRX 파일로 저장하기 (사람이 한 번만)

1. Color 페이지에서 클립 하나를 고르고, **마지막 노드**에 Effects > OpenFX > KeeKee > **KeeKee Resolver Film Look**을 끌어다 놓습니다.
2. Input Color Space를 소스에 맞게 고르고(AI 영상은 대부분 Rec.709), Look 프리셋을 고른 뒤 필요하면 값을 조정합니다.
3. 뷰어에서 우클릭 > **Grab Still**로 Gallery에 스틸을 저장합니다.
4. Gallery의 스틸을 우클릭 > **Export**로 내보냅니다. 이미지 파일과 함께 같은 이름의 `.drx` 파일이 저장됩니다. 프로젝트 폴더 안에 `looks/` 같은 폴더를 만들어 두면 관리하기 쉽습니다.
5. Look마다 반복합니다. 파일 이름에 Look과 입력 색공간을 넣어 주세요. 예: `tungsten-night_rec709.drx`, `portrait-soft_rec709.drx`

DRX에는 노드 구성과 플러그인 설정이 함께 저장됩니다. 플러그인 버전이 바뀌어 파라미터 구성이 달라지면 DRX를 다시 만들어 주세요.

## 4. 에이전트 작업지침 프롬프트

아래 내용을 프로젝트의 `CLAUDE.md`(또는 에이전트 지침 파일)에 넣거나, 작업을 시킬 때 함께 붙여 넣습니다. `<...>` 부분은 환경에 맞게 바꿔 주세요.

```markdown
## Resolve 필름 룩 적용 지침

### 환경
- DaVinci Resolve는 davinci-resolve-mcp MCP 서버로 연결한다.
- 필름 룩은 OFX 플러그인 "KeeKee Resolver Film Look"(식별자 com.keekee.ResolverFilmLook)으로 낸다.
- Resolve 스크립팅 API로는 노드에 OFX 플러그인을 추가하거나 플러그인 파라미터를 바꿀 수 없다. 플러그인 설정이 들어 있는 DRX 파일을 클립에 적용하는 방식만 쓴다.
- Look DRX 파일 위치: <프로젝트 경로>/looks/
  - tungsten-night_rec709.drx : 야간·실내
  - daylight_rec709.drx       : 주간 표준
  - portrait-soft_rec709.drx  : 인물, 부드러운 톤
  - (실제로 만들어 둔 파일 목록으로 바꿀 것)

### 작업 순서
1. 연결 확인: 현재 프로젝트 이름, 타임라인 이름, 타임라인의 비디오 클립 목록(이름, 트랙, 시작 타임코드)을 읽어 보고한다. 연결이 안 되면 작업을 멈추고 알린다(무료판이면 Workspace > Scripts > resolve_bridge 실행 여부를 확인해 달라고 한다).
2. 대상 확정: 어떤 클립에 어떤 Look을 적용할지 표로 정리해 사용자에게 보여 주고 확인을 받는다. 사용자가 Look을 지정하지 않은 클립은 추측해서 적용하지 않는다.
3. 사전 점검: 적용할 DRX 파일이 실제로 있는지 확인한다. 없으면 만들지 말고 사용자에게 알린다.
4. 보존: 대상 클립의 기존 그레이드를 덮어쓰게 되므로, 적용 전에 각 클립에 새 color version을 만들고 그 version에 적용한다. 기존 version은 지우거나 바꾸지 않는다.
5. 적용: 각 클립의 노드 그래프에 DRX를 적용한다(스크립팅 API의 ApplyGradeFromDRX에 해당하는 MCP 도구 사용). 한 번에 한 클립씩 적용하고 결과를 확인한다.
6. 검증: 적용 후 각 클립의 노드 그래프를 읽어 노드 수가 DRX와 맞는지 확인하고, 가능하면 대표 프레임을 내보내 눈으로 확인한다.
7. 보고: 클립별 적용 결과(성공·실패, 적용한 Look, 만든 version 이름)를 표로 보고한다. 실패한 클립은 오류 내용을 그대로 적는다.

### 하지 말 것
- 플러그인 파라미터를 스크립트로 바꾸려고 시도하지 않는다(API에 없다). 값 조정이 필요하면 어떤 값을 어떻게 바꿔야 하는지 사용자에게 안내한다.
- 기존 color version, 타임라인, 미디어 풀 항목을 삭제하지 않는다.
- 렌더(Deliver)는 사용자가 요청할 때만 시작한다.
- 입력 색공간이 DRX와 다른 클립(예: log 소스에 rec709용 DRX)에는 적용하지 않고 사용자에게 알린다.

### 필름 룩 품질 기준
- 그레인은 항상 포함한다. 할레이션·블룸은 약하게 둔다.
- 여러 클립이 이어지는 씬에는 같은 Look DRX를 써서 톤을 맞춘다.
- 2.39:1 레터박스가 필요하면 플러그인이 아니라 Timeline > Output Blanking으로 처리하도록 안내한다.
```

## 5. 먼저 확인할 것

이 절차를 실제 작업에 쓰기 전에 클립 하나로 아래를 확인해 주세요.

1. DRX를 내보낸 뒤 다른 클립에 적용했을 때 플러그인 노드와 Look 설정이 그대로 따라오는지
2. 에이전트가 MCP로 DRX를 적용할 수 있는지(무료판 bridge에서 해당 API가 동작하는지)
3. 새 color version에 적용되고 기존 그레이드가 남아 있는지

어느 하나라도 되지 않으면 일괄 적용은 Resolve 화면에서 직접 하는 방법으로 대체할 수 있습니다: Gallery 스틸을 우클릭 > Apply Grade, 또는 클립을 여러 개 선택한 뒤 스틸을 가운데 클릭합니다.
