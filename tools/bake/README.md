# 스톡 LUT bake 도구

플러그인의 스톡 LUT 모드가 읽는 테이블(`stocks/`, `prints/`)과 정확도 게이트의 기준값(`test/fixtures/stock_ref.*`)을 만드는 도구입니다. 플러그인을 빌드할 때는 Python이 필요 없습니다. 테이블을 다시 구울 때만 이 문서의 절차를 따라 주세요.

## 구성

| 경로 | 내용 | 출처 |
| --- | --- | --- |
| `filmemu/`, `bake_luts.py` | 스펙트럼 기반 네거→프린트 시뮬레이션과 Fixer의 bake 함수 | [AllastorV/Fixer](https://github.com/AllastorV/Fixer) (Apache 2.0). 출처 헤더만 추가하고 코드는 그대로 둡니다 |
| `data/stocks/*.json` | 제조사 datasheet를 디지타이즈한 스톡·프린트 데이터 28개 | Fixer. 1차 스톡 12종, 프린트 재료 3종, Fixer의 family grey balance 계산에 필요한 컬러 네거 전부입니다 |
| `data/jakob_nodes_33.npz` | 33³ 격자의 스펙트럼 업샘플링 계수 | Fixer의 `jakob_nodes_65.npz`에서 짝수 번째 노드만 골라 만든 값입니다(`make_nodes33.py`) |
| `stockdefs.py` | 스톡 목록, 표시 이름, 프린트 재료 짝 | 새로 작성 |
| `bake_stocks.py` | 배포용 테이블 생성 | 새로 작성 |
| `make_fixture.py` | Fixer 원본 경로(65³ float32, trilinear) 기준값 생성 | 새로 작성 |
| `make_nodes33.py` | 33³ 노드 계수 생성 | 새로 작성 |

Fixer에서 가져온 파일은 upstream과 비교하기 쉽도록 수정하지 않으며, `ruff.toml`에서 lint 대상에서 제외합니다.

## 환경 준비

Python 3.12와 `numpy`, `scipy`, `colour-science`가 필요합니다. 저장소 루트의 `.venv`는 `.gitignore`에 들어 있습니다.

```sh
uv venv --python 3.12 .venv
VIRTUAL_ENV=.venv uv pip install numpy scipy colour-science ruff
```

2026-11-29 기준으로 numpy 2.5.5, scipy 1.18.1, colour-science 0.4.7에서 구웠습니다.

## 배포용 테이블 굽기

```sh
cd tools/bake
../../.venv/bin/python bake_stocks.py --print-size 41
```

- 결과는 저장소 루트의 `stocks/<id>/`(네거 3장, `stock.json`, 리버설은 `view.bin`)와 `prints/<id>/`(`print.bin`, `print.json`)에 씁니다.
- 처음 실행할 때 Kodak Endura 계열 family grey balance를 계산하느라 몇 분 걸립니다. 전체는 약 5분입니다.
- 네거 테이블은 33³, 프린트와 리버설 뷰 테이블은 41³입니다. 프린트 테이블을 33³로 구우면 Fixer 대비 색차 중앙값이 0.5를 넘는 스톡이 생겨(Gold 200 0.58, Portra 160 0.51) 41³로 정했습니다.
- 굽고 나면 `plugin/`에서 `make`를 다시 실행해 번들에 복사해 주세요.

### 테이블 형식

- 모든 `.bin`은 n³ 노드 × RGB 3채널의 IEEE binary16이며, little-endian이고 R 축이 가장 빠르게 변합니다.
- 네거 테이블 입력은 DaVinci Wide Gamut scene linear를 DaVinci Intermediate로 인코딩한 값(0~1)입니다. 출력은 프린트 log10 노광에서 `value_bias`를 뺀 값입니다. `value_bias`는 Fixer의 x0(= (print_lo + print_hi) / 2)입니다.
- 프린트 테이블 입력은 `(log 노광 - print_lo) / (print_hi - print_lo)`, 출력은 DWG 디스플레이 linear를 DI로 인코딩한 값입니다. 프린트 화이트가 최대 채널 1.0입니다.
- 슬롯 대비 0.85 / 1 / 1.15, 프린트 범위 x0 ± 3, push/pull 가중 함수는 Fixer의 정의를 그대로 씁니다.
- Fixer 플러그인의 Grey balance OFF, Lab scan look OFF(제조사 데이터만 쓰는 모드)에 해당합니다. Lab scan look은 스톡마다 다르기 때문에, 켜면 프린트 테이블을 스톡 간에 공유할 수 없습니다.

## 정확도 기준값 만들기

Fixer의 65³ 노드 계수 파일(`bake/data/jakob_nodes_65.npz`, 약 12MB)이 필요합니다. 용량이 커서 이 저장소에는 넣지 않았습니다. Fixer 저장소에서 받거나 Fixer의 `gen_jakob_nodes.py 65 <출력 경로>`로 다시 계산해 주세요(약 40분).

```sh
cd tools/bake
../../.venv/bin/python make_fixture.py <Fixer>/src/bake/data/jakob_nodes_65.npz
```

`test/fixtures/stock_ref.bin`과 `stock_ref.json`을 씁니다. 입력은 중립 램프(-8~+8 stop), ColorChecker 24색, 무작위 scene 색 200개입니다. 조건은 12종 전부의 기본값과, Vision3 500T·Portra 400의 push ±1과 printer light (+4, -4, +4), (-4, +4, -4) point입니다. `test/test_stock`이 이 파일을 읽어 dE2000을 비교하므로, 테스트를 돌릴 때는 Python이 필요 없습니다.

33³ 노드 계수를 다시 만들 때는 다음을 실행합니다.

```sh
../../.venv/bin/python make_nodes33.py <Fixer>/src/bake/data/jakob_nodes_65.npz
```

## Lint

```sh
.venv/bin/ruff check tools/bake
```

## 데이터 출처와 면책

스톡 데이터는 제조사(Eastman Kodak, Kodak Alaris, FUJIFILM, HARMAN technology / Ilford)의 공개 technical data를 디지타이즈한 근사값입니다. 제조사가 제공하거나 보증한 데이터가 아니며, 이 플러그인의 스톡은 제조사와 관계없는 참고용 에뮬레이션입니다. 각 `stocks/<id>/stock.json`의 `data_source`에 원본 문서가 적혀 있습니다.
