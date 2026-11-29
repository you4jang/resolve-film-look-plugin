"""Write the Fixer reference fixture for the plugin's stock accuracy gate.

The reference is Fixer's own render path at its own resolution: the 65^3
float32 two-stage LUTs baked by Fixer's functions from Fixer's 65^3 Jakob node
table, evaluated by filmemu.pipeline.render (exact trilinear sampling, slot
weights, printer-light offset, print LUT), with DWG linear in and out. The
plugin's CPU reference (33^3 binary16 tables, tetrahedral sampling) is then
compared against it in test/test_stock.cpp, which needs no Python.

Inputs (DWG linear, scene-referred): a neutral ramp from -8 to +8 stops around
18% grey, the 24 ColorChecker patches (2014 values, Bradford-adapted to D65),
and 200 seeded random scene colours across 10 stops.

Conditions: every stock at push 0 with no printer lights; Kodak Vision3 500T
and Kodak Portra 400 also at push +1 and -1 and with printer lights
(+4, -4, +4) and (-4, +4, -4) points.

Output (little-endian):
    test/fixtures/stock_ref.bin   magic "SPKSTREF", int32 version, nColors, nConds,
                                  float32 inputs[nColors][3], then per condition
                                  int32 stock index, float32 push, float32 points[3],
                                  float32 outputs[nColors][3]
    test/fixtures/stock_ref.json  the same metadata, readable

Usage:
    python make_fixture.py <path to Fixer's jakob_nodes_65.npz>
"""

import json
import pathlib
import struct
import sys
import warnings

warnings.simplefilter("ignore")

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))

import colour
import numpy as np

import bake_stocks
import stockdefs
from filmemu import pipeline, spectral

FIXER_SIZE = 65
SEED = 20261129
N_RANDOM = 200
DETAIL = ("kodak-vision3-500t", "kodak-portra400")
DETAIL_CONDITIONS = ((1.0, (0.0, 0.0, 0.0)), (-1.0, (0.0, 0.0, 0.0)),
                     (0.0, (4.0, -4.0, 4.0)), (0.0, (-4.0, 4.0, -4.0)))


def load_fixer_nodes(path):
    d = np.load(path)
    spectral._NODES[FIXER_SIZE] = d["coefficients"][d["inverse"]]


def inputs():
    ramp = 0.18 * 2.0 ** np.arange(-8.0, 8.0001, 0.5)
    ramp = np.repeat(ramp[:, None], 3, axis=1)
    cc = colour.CCS_COLOURCHECKERS["ColorChecker24 - After November 2014"]
    dwg = colour.RGB_COLOURSPACES["DaVinci Wide Gamut"]
    xyz = colour.xyY_to_XYZ(np.array(list(cc.data.values())))
    xyz = colour.chromatic_adaptation(xyz, colour.xy_to_XYZ(cc.illuminant), colour.xy_to_XYZ(dwg.whitepoint),
                                      method="Von Kries", transform="Bradford")
    patches = xyz @ np.linalg.inv(dwg.matrix_RGB_to_XYZ).T
    rng = np.random.default_rng(SEED)
    chroma = rng.uniform(0.0, 1.0, (N_RANDOM, 3)) ** 1.5
    chroma = chroma / np.maximum(chroma.max(axis=1, keepdims=True), 1e-9)
    level = 0.18 * 2.0 ** rng.uniform(-6.0, 4.0, (N_RANDOM, 1))
    return np.concatenate([ramp, patches, chroma * level]).astype(np.float32)


def fixer_luts(neg, paper):
    stage_a, stage_b, lo, hi = bake_stocks.bake_tables(neg, paper, FIXER_SIZE, FIXER_SIZE)
    luts = {slot: np.asarray(stage_a[slot], np.float32) for slot in ("under", "normal", "over")}
    luts["print"] = np.asarray(stage_b, np.float32)
    luts["print_domain"] = (lo, hi)
    return luts


def render(luts, x, push, points):
    rgba = np.concatenate([x, np.ones((len(x), 1), np.float32)], axis=1)[None]
    p = pipeline.Params(in_space="dwg_linear", out_space="dwg_linear", push_pull=push,
                        print_log_offset=tuple(0.025 * v for v in points))
    return pipeline.render(rgba, luts, p)[0, :, :3].astype(np.float32)


def main(nodes_path):
    load_fixer_nodes(nodes_path)
    x = inputs()
    conds = []
    for k, (sid, _, _, paper) in enumerate(stockdefs.STOCKS):
        luts = fixer_luts(sid, paper)
        todo = [(0.0, (0.0, 0.0, 0.0))] + (list(DETAIL_CONDITIONS) if sid in DETAIL else [])
        for push, points in todo:
            conds.append((k, push, points, render(luts, x, push, points)))
        print(sid, "done", flush=True)
    out = ROOT / "test" / "fixtures"
    out.mkdir(parents=True, exist_ok=True)
    with open(out / "stock_ref.bin", "wb") as f:
        f.write(b"SPKSTREF" + struct.pack("<iii", 1, len(x), len(conds)))
        f.write(np.ascontiguousarray(x, "<f4").tobytes())
        for k, push, points, y in conds:
            f.write(struct.pack("<i4f", k, push, *points))
            f.write(np.ascontiguousarray(y, "<f4").tobytes())
    meta = {"reference": "Fixer filmemu pipeline.render, 65^3 float32 two-stage LUTs, trilinear",
            "fixer_options": {"grey_balance": "off", "lab_scan_look": "off"},
            "in_space": "dwg_linear", "out_space": "dwg_linear", "seed": SEED,
            "inputs": {"ramp_stops": [-8.0, 8.0, 0.5], "colorchecker24": 24, "random": N_RANDOM, "total": len(x)},
            "conditions": [{"stock": stockdefs.STOCKS[k][0], "push": push, "printer_points": list(points)}
                           for k, push, points, _ in conds]}
    (out / "stock_ref.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
    print(f"wrote {len(conds)} conditions x {len(x)} colours")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    main(sys.argv[1])
