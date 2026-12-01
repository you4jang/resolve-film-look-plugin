# 사용 설명서

KeeKee Resolver Film Look의 파라미터를 Resolve 인스펙터의 그룹 순서대로 설명합니다. 설치와 기본 사용법은 [README.md](../README.md)를 참고해 주세요.

- 모든 파라미터는 기본값에서 효과가 없습니다. 노드를 처음 넣으면 입력이 그대로 나오고, Look 프리셋을 고르거나 값을 올려야 효과가 생깁니다.
- 모든 효과는 **Strength**를 따릅니다. Strength가 0이면 모든 단계가 꺼집니다.
- v0.2.0부터 모던 필름 룩(최신 필름의 색감과 톤만)으로 범위를 좁혔습니다. 그레인, 할레이션, 블룸, 비네팅, 색수차, gate weave, flicker, Film Gauge, 매트 연동은 없습니다.
- 기본값과 모델 값(측정값이 아니라 직접 정한 값)은 각 파라미터의 툴팁에도 적혀 있습니다.
- 스톡 이름은 어떤 공개 자료로 계산했는지 설명하는 용도입니다. Kodak, Fujifilm, Ilford와 관계없는 참고용 에뮬레이션이며, 제조사가 제공하거나 보증한 데이터가 아닙니다.

## 1 · Look

| 파라미터 | 범위 (기본값) | 설명 |
| --- | --- | --- |
| Look | 목록 (`— (leave as set)`) | 프리셋을 고르면 아래 그룹의 값을 한꺼번에 써 줍니다. 값을 쓴 뒤에는 자유롭게 조정할 수 있습니다. `Reset (neutral)`은 모든 look 파라미터를 기본값으로 되돌립니다(입력 그대로) |
| Strength | 0~1 (0) | 전체 효과와 입력을 섞는 비율입니다. 0이면 입력 그대로, 1이면 효과 전체입니다 |

프리셋은 입력 색공간에 따라 Highlight Rebuild를 다르게 씁니다. 그래서 **Input Color Space를 먼저 맞춘 뒤 프리셋을 골라 주세요.** 프리셋을 고른 뒤 입력 색공간을 바꾸면 Highlight Rebuild는 다시 써지지 않습니다.

## 2 · Input / Output

| 파라미터 | 범위 (기본값) | 설명 |
| --- | --- | --- |
| Input Color Space | 목록 (Rec.709 (Gamma 2.4)) | 이 노드가 받는 영상의 색공간입니다. OFX는 색공간을 알려 주지 않으므로 직접 골라야 합니다 |
| Output | Working space / Bake to Rec.709 (Working space) | Working space는 입력과 같은 색공간으로 돌려줍니다. Bake to Rec.709는 Rec.709 Gamma 2.4로 변환해 내보냅니다(색 관리를 하지 않는 프로젝트에서 마지막 노드로 쓸 때) |
| Highlight Rebuild (experimental) | 0~5 stop (0) | Rec.709 같은 화면용 소스의 흰색을 2^값만큼 밝은 장면 하이라이트로 넓힌 뒤 필름에 넣습니다. 18% 회색 이하는 바뀌지 않습니다. 원본에 없는 하이라이트를 추정해 만드는 실험 기능이라 클립마다 결과가 다를 수 있습니다. log 입력에서는 0으로 두세요 |

입력 색공간 목록입니다. 카메라 log 항목은 제조사가 공개한 전달 함수와 색역을 따릅니다.

| 항목 | 18% 회색 코드값 | 용도 |
| --- | --- | --- |
| DaVinci Wide Gamut / Intermediate | 0.336 | DaVinci Wide Gamut 색 관리 타임라인 |
| Rec.709 (Gamma 2.4) | 0.490 | Resolve 기본 프로젝트, AI 영상 대부분 |
| DaVinci Wide Gamut (Linear) | 0.18 | DWG linear 노드 |
| ACEScct | 0.414 | ACES 타임라인 |
| Linear | 0.18 | scene linear (색역 변환 없음) |
| ARRI LogC3 (EI 800) / AWG3 | 0.391 | ARRI ALEXA 계열 LogC3 원본 |
| ARRI LogC4 / AWG4 | 0.278 | ARRI ALEXA 35 LogC4 원본 |
| Sony S-Log3 / S-Gamut3.Cine | 0.411 | Sony S-Log3 원본 |
| Apple Log / Rec.2020 | 0.488 | iPhone Apple Log 원본 |
| Blackmagic Film Gen 5 / BMD Wide Gamut Gen 5 | 0.384 | Blackmagic 카메라 Gen 5 원본 |

- 카메라 log를 고르면 Film Stock은 카메라 색역을 DaVinci Wide Gamut으로 바꿔 스톡 테이블에 넣고, 결과를 다시 카메라 색역으로 돌려놓습니다. Bake to Rec.709는 카메라 색역을 Rec.709로 변환합니다.
- ACEScct와 Linear는 Bake to Rec.709에서 전달 함수만 바꾸고 색역은 바꾸지 않습니다.
- 카메라 log 항목의 공식과 행렬은 colour-science로 계산한 기준값과 대조해 확인했습니다(`test/test_colorspace`). 실제 카메라 파일로 Resolve에서 비교한 것은 아닙니다.

## 3 · Stock

| 파라미터 | 범위 (기본값) | 설명 |
| --- | --- | --- |
| Film Stock | Parametric + 12종 (Parametric) | 톤 단계를 고릅니다. 스톡을 고르면 해당 스톡의 네거·프린트 테이블로 처리합니다 |
| Exposure | -4~+4 stop (0) | 입력을 linear로 푼 직후의 장면 빛에 2^값을 곱합니다. 스톡과 톤 곡선, 스코프가 모두 이 값을 봅니다 |
| Enable Film Tone | 켜짐/꺼짐 (켜짐) | Parametric 톤 곡선을 켜고 끕니다. Film Stock을 고르면 쓰지 않습니다 |
| Stock Family | 4종 (Neutral) | Parametric 모드의 곡선 출발점(Neutral, Long latitude, Punchy print, Chrome)입니다. 고르면 아래 세 값을 그 계열의 값으로 써 줍니다 |
| Contrast (Print Gamma) | 0.5~2 (1) | Parametric 모드의 프린트 대비 배율입니다 |
| Print Shoulder | 0.5~8 (2.2) | Parametric 모드의 하이라이트 어깨 날카로움입니다 |
| Print Toe | 0.5~8 (3.5) | Parametric 모드의 암부 발 날카로움입니다 |

스톡 목록과 프린트 재료입니다.

| 분류 | 스톡 | 프린트 |
| --- | --- | --- |
| 시네마 네거 | Kodak Vision3 50D, 250D, 200T, 500T, Fuji Eterna Vivid 500 | Kodak 2383 |
| 스틸 네거 | Kodak Portra 160, 400, 800, Kodak Gold 200, Kodak Ektar 100 | Kodak Endura 인화지 |
| 리버설 | Kodak Ektachrome E100 | 없음(슬라이드를 직접 봄) |
| 흑백 | Kodak Tri-X 400 | Ilford Multigrade IV RC |

스톡 결과에는 프린트의 톤 매핑이 이미 들어 있습니다. 이 노드 뒤에 DRT·ODT로 톤 매핑을 다시 넣지 마세요.

## 4 · Develop / Finish

| 파라미터 | 범위 (기본값) | 설명 |
| --- | --- | --- |
| Push / Pull | -2~+2 stop (0) | 현상 조건입니다. +는 대비가 커지고, -는 작아집니다. Film Stock에서만 동작합니다 |
| Printer Light R / G / B | -12~+12 point (0) | 네거와 프린트 사이의 색 타이밍입니다(1 point = 0.025 logE). + 값이면 그 색이 줄어듭니다. Tri-X는 Master만, Ektachrome은 쓰지 않습니다 |
| Printer Light Master | -12~+12 point (0) | 프린트 전체 밝기입니다. +면 어두워집니다 |
| Enable Subtractive Color | 켜짐/꺼짐 (켜짐) | 감산 컬러 단계를 켜고 끕니다 |
| Subtractive Saturation | 0~1.5 (0) | 농도 영역에서 채도를 높입니다. 중립색은 바뀌지 않습니다 |
| Color Coupler (Punch) | 0~1.5 (0) | 염료 사이의 간섭을 더해 색 분리를 강하게 합니다 |
| Dye Dmax Knee | 0~4 (2.2) | 염료 농도의 부드러운 상한입니다 |
| Enable Split Toning | 켜짐/꺼짐 (켜짐) | split toning 단계를 켜고 끕니다 |
| Shadow / Highlight Tint R·G·B | -0.3~+0.3 (0) | 암부·하이라이트에 더할 채널별 농도입니다. +면 그 색이 줄어듭니다 |
| Split Pivot | -3~+3 stop (0) | 색을 입히지 않는 중간 영역의 위치입니다 |
| Zone Width | 0~1 (0.5) | 색을 입히지 않는 중간 영역의 폭입니다 |

Film Stock 모드에서 Subtractive Saturation을 올리면 밝고 채도 높은 주황색 영역에 계단 모양 경계가 생기는 경우를 확인했습니다. 프리셋에서는 쓰지 않으며, 쓸 때는 낮은 값에서 확인해 주세요.

## 5 · Diffusion

| 파라미터 | 범위 (기본값) | 설명 |
| --- | --- | --- |
| Enable Diffusion | 켜짐/꺼짐 (꺼짐) | 소프트닝을 켜고 끕니다 |
| Softening | 0~1 (0) | AI 영상처럼 지나치게 선명한 화면을 약하게 흐립니다. 평평한 영역은 바뀌지 않습니다 |

## 6 · Inspect

| 파라미터 | 설명 |
| --- | --- |
| View | Result, Split(입력 · 결과), Input |
| Status Strip | 화면 왼쪽 아래에 켜진 단계를 표시합니다. 렌더에 그대로 찍히므로 출력 전에 꺼 주세요 |
| Scope: H&D Curves / Density | 화면 위에 톤 곡선과 농도 파형을 그립니다. 출력 전에 꺼 주세요 |

## Look 프리셋 값

프리셋이 쓰는 주요 값입니다(Rec.709 입력 기준). 모던 필름 룩 기준(스톡의 색감과 톤, 샤픈 대신 약한 소프트닝, 그레인·할레이션 등 옛날 필름 흔적 없음)에 맞춰 직접 정한 모델 값입니다.

| 프리셋 | 스톡 | Strength | Exposure | Push / Pull | Softening |
| --- | --- | --- | --- | --- | --- |
| 35mm Tungsten Night | Kodak Vision3 500T | 1.00 | +0.26 | -0.30 | 0.25 |
| 35mm Daylight | Kodak Vision3 250D | 1.00 | +0.25 | -0.20 | 0.25 |
| Portrait Soft | Kodak Portra 400 | 0.75 | -0.41 | -1.00 | 0.50 |
| Slide Vivid | Kodak Ektachrome E100 | 1.00 | +0.37 | +0.30 | 0.15 |
| Mono Classic | Kodak Tri-X 400 | 1.00 | -0.48 | -0.80 | 0.25 |
| Subtle Finish | Kodak Portra 160 | 0.60 | -0.51 | 0 | 0.20 |

- 모든 프리셋은 Highlight Rebuild를 Rec.709 입력에서 2.5, 그 밖의 입력에서 0으로 씁니다. Printer Light, Subtractive Saturation, Split Toning은 기본값(0)으로 둡니다.
- Exposure는 18% 회색 Rec.709 입력(코드값 0.490)이 출력 Rec.709 코드값 약 0.45(밝기 Y 기준)에 오도록 맞춘 값입니다. 화면 중앙에서 0.449~0.451이며, `test/test_looks`가 0.42~0.48 범위를 확인합니다. ARRI LogC3 18% 회색을 Bake to Rec.709로 내보낸 경우도 같은 범위입니다.
- Strength가 1보다 작은 프리셋(Portrait Soft, Subtle Finish)은 Exposure도 Strength 비율만큼 적용됩니다.
