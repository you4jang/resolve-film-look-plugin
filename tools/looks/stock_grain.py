"""Compute the Look presets' stock grain coefficients from the baked stock.json.

A Look preset writes Grain = (the Film Gauge's grain amount) x (the stock's
grain coefficient). The coefficient is a MODELLED relative value, Kodak Vision3
250D = 1.0, derived here from the granularity entry tools/bake wrote into each
stocks/<id>/stock.json:

    r    = rms_x1000 when the entry is on the Vision3 scale (diffuse RMS
           granularity x 1000 of the green layer at 18% grey, 48 um aperture):
           the measured Vision3 curves and the ISO-based estimates fitted to
           them;
         = the same ISO-based estimate (1.7597 * ISO^0.2414, tools/bake) when
           the published figure uses another convention (Ektachrome E100 at
           visual density 1.0 on the slide, Eterna Vivid 500 and Tri-X 400 as
           published), because those figures cannot be placed on the Vision3
           scale;
    coef = clamp(sqrt(r / r_250D), 0.6, 1.8).

The square root keeps the spread gentle (granularity ratios read as larger
differences than they look on screen); the clamp is the preset range. Prints
the C++ table carried by plugin/speak_looks.h and the Markdown table in
docs/USAGE.md.

Usage (from the repository root):
    .venv/bin/python tools/looks/stock_grain.py
"""

import json
import math
import pathlib

ROOT = pathlib.Path(__file__).resolve().parents[2]
REF = "kodak-vision3-250d"
VISION3_METRIC = "diffuse RMS granularity x 1000, green layer at 18% grey (48 um aperture)"
FIT_A, FIT_B = 1.7597, 0.2414   # tools/bake/bake_stocks.py granularity_entry (the Vision3 fit)

# Menu order (plugin/speak_stock.h kStocks) and box speeds (tools/bake/stockdefs.py).
STOCKS = (
    ("kodak-vision3-50d", 50), ("kodak-vision3-250d", 250), ("kodak-vision3-200t", 200),
    ("kodak-vision3-500t", 500), ("fuji-eterna-vivid500", 500), ("kodak-portra160", 160),
    ("kodak-portra400", 400), ("kodak-portra800", 800), ("kodak-gold200", 200),
    ("kodak-ektar100", 100), ("kodak-ektachrome-e100", 100), ("kodak-trix400", 400),
)


def entry(sid, iso):
    meta = json.loads((ROOT / "stocks" / sid / "stock.json").read_text())
    gran = meta["granularity"]
    if gran["metric"] == VISION3_METRIC:
        return meta["label"], gran["status"], gran["rms_x1000"], gran["rms_x1000"], gran["status"]
    est = round(FIT_A * iso ** FIT_B, 2)
    return meta["label"], gran["status"], gran["rms_x1000"], est, "ISO estimate (other convention)"


def main():
    ref = entry(REF, 250)[3]
    rows = []
    for sid, iso in STOCKS:
        label, status, published, r, basis = entry(sid, iso)
        coef = min(1.8, max(0.6, math.sqrt(r / ref)))
        rows.append((sid, label, status, published, r, basis, round(coef, 3)))
    print("// C++ (plugin/speak_looks.h kStockGrain)")
    for sid, label, status, published, r, basis, coef in rows:
        print(f'    {{ "{sid}", {r:.2f}f, {coef:.3f}f }},   // {label}: {basis}')
    print()
    print("| 스톡 | stock.json 값 | 상태 | 계산에 쓴 값 r | 근거 | 계수 |")
    print("| --- | --- | --- | --- | --- | --- |")
    for sid, label, status, published, r, basis, coef in rows:
        print(f"| {label} | {published:.2f} | {status} | {r:.2f} | {basis} | {coef:.3f} |")


if __name__ == "__main__":
    main()
