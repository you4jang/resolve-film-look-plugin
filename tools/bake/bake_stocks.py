"""Bake the stock LUTs that ship with the plugin.

Writes, at the repository root:
    stocks/<id>/neg_under.bin, neg_normal.bin, neg_over.bin, stock.json
    stocks/<id>/view.bin              (reversal only: the slide viewed directly)
    prints/<id>/print.bin, print.json (shared by every stock printed on <id>)

The numbers are Fixer's (AllastorV/Fixer, Apache 2.0) two-stage film model,
computed by the unmodified filmemu package and Fixer's own bake functions
(bake_luts.bake_two_stage / bake_stage_b): the slot contrasts 0.85 / 1 / 1.15,
the print domain x0 +/- 3 (print_lo / print_hi), the DWG/DI input axis and
the family grey balance of the print LUT are all Fixer's. The profile is the
one Fixer's plugin renders with Grey balance OFF and Lab scan look OFF (the
manufacturer data only), because the scan look is per stock and would make
the print LUT per stock as well.

Only the storage differs from Fixer's 65^3 float32 files:
    * 33^3 nodes per table (every second node of Fixer's grid);
    * IEEE binary16, little-endian, R fastest, 3 channels per node;
    * negative tables store (print log exposure - value_bias), with
      value_bias = (print_lo + print_hi) / 2 (= Fixer's x0), so the values sit
      around 0 where binary16 is finest. The plugin adds value_bias back.

Usage:
    python bake_stocks.py [--print-size N]
"""

import argparse
import json
import pathlib
import sys
import warnings

warnings.simplefilter("ignore")

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))

import numpy as np

import bake_luts
import stockdefs
from filmemu import stocks

SCHEMA_VERSION = 1
NEG_SIZE = 33
SLOT_FILES = {"under": "neg_under.bin", "normal": "neg_normal.bin", "over": "neg_over.bin"}


def system_for(neg, paper):
    """Fixer's system_for_slot for a (negative, print) pair (bake_luts.two_stage_profiles)."""
    return lambda slot, balanced=False: stocks.system(neg, paper, bake_luts.SLOT_CONTRAST[slot], balanced)


def family_for(neg, paper):
    """Fixer's print grey balance: the print's family balance for colour negatives only."""
    if stocks.is_bw(neg) or stocks.is_reversal(neg):
        return False
    return stocks.family_balance(paper)


def bake_tables(neg, paper, n_neg, n_print):
    """Fixer's two-stage bake at the requested node counts (float64 values)."""
    sfs = system_for(neg, paper)
    family = family_for(neg, paper)
    stage_a, stage_b, lo, hi = bake_luts.bake_two_stage(sfs, n=n_neg, grey_balance=family)
    if n_print != n_neg:
        stage_b = bake_luts.bake_stage_b(stocks.make_chain(sfs("normal")), lo, hi, family, n_print)
    return stage_a, stage_b, lo, hi


def to_half(table, bias=0.0):
    values = np.asarray(table, np.float64) - bias
    if not np.all(np.isfinite(values)):
        raise ValueError("non-finite LUT values")
    half = values.astype("<f2")
    if not np.all(np.isfinite(half)):
        raise ValueError("LUT values overflow binary16")
    return half, float(np.abs(half.astype(np.float64) - values).max())


def write_half(path, table, bias=0.0):
    half, err = to_half(table, bias)
    path.write_bytes(np.ascontiguousarray(half).tobytes())
    return err


def lut_meta(n, value, value_bias=None):
    meta = {"lut_size": n, "lut_dtype": "float16", "lut_byte_order": "little",
            "lut_axis_order": "r_fastest", "lut_channels": 3, "lut_value": value}
    if value_bias is not None:
        meta["value_bias"] = value_bias
    return meta


def green_rms_at_grey(gran):
    ch = gran["channels"]["g"]
    return 1000.0 * float(10.0 ** np.interp(0.0, ch["x"], ch["log10_sigma"]))


def measured_vision3():
    """Green diffuse RMS granularity (x1000) at 18% grey of the Kodak Vision3 curves."""
    out = {}
    for sid, *_ in stockdefs.STOCKS:
        data = stocks.load(sid)
        if sid.startswith("kodak-vision3") and "granularity" in data:
            out[sid] = green_rms_at_grey(data["granularity"])
    return out


def granularity_entry(sid, vision3_fit):
    data = stocks.load(sid)
    gran = data.get("granularity")
    if gran and "channels" in gran:
        return {"status": "measured", "rms_x1000": round(green_rms_at_grey(gran), 2),
                "metric": "diffuse RMS granularity x 1000, green layer at 18% grey (48 um aperture)",
                "source": "data sheet granularity curve, per layer (" + ", ".join(sorted(gran["channels"])) + ")"}
    if gran and "diffuse_rms" in gran:
        return {"status": "measured", "rms_x1000": float(gran["diffuse_rms"]),
                "metric": "diffuse RMS granularity x 1000 at diffuse visual density 1.0 (48 um aperture)",
                "source": "data sheet single published value"}
    if "rms_granularity" in data:
        return {"status": "measured", "rms_x1000": float(data["rms_granularity"]),
                "metric": "RMS granularity x 1000 as published",
                "source": "data sheet single published value"}
    a, b = vision3_fit
    iso = stockdefs.ISO[sid]
    entry = {"status": "estimated", "rms_x1000": round(a * iso ** b, 2),
             "metric": "diffuse RMS granularity x 1000, green layer at 18% grey (48 um aperture)",
             "basis": (f"ISO-based estimate: rms = {a:.4f} * ISO^{b:.4f}, a power law fitted to the measured "
                       f"Kodak Vision3 values above; ISO {iso}. The data sheet publishes no RMS granularity.")}
    if "print_grain_index" in data:
        entry["print_grain_index"] = data["print_grain_index"]
    return entry


def fit_power_law(measured):
    iso = np.array([stockdefs.ISO[s] for s in measured], np.float64)
    rms = np.array(list(measured.values()), np.float64)
    b, log_a = np.polyfit(np.log(iso), np.log(rms), 1)
    return float(np.exp(log_a)), float(b)


def data_source(neg, paper):
    if paper is None:
        return (f"approximate digitization of manufacturer technical data ({stocks.load(neg)['source']}); "
                "not supplied or endorsed by the manufacturer")
    return (f"approximate digitization of manufacturer technical data ({stocks.load(neg)['source']}) and "
            f"{stocks.load(paper)['source']}; not supplied or endorsed by the manufacturers")


def main(print_size):
    measured = measured_vision3()
    fit = fit_power_law(measured)
    prints = {}
    total = 0
    for sid, label, kind, paper in stockdefs.STOCKS:
        stage_a, stage_b, lo, hi = bake_tables(sid, paper, NEG_SIZE, print_size)
        bias = 0.5 * (lo + hi)
        out = ROOT / "stocks" / sid
        out.mkdir(parents=True, exist_ok=True)
        err = 0.0
        for slot, name in SLOT_FILES.items():
            err = max(err, write_half(out / name, stage_a[slot], bias))
        meta = {"schema_version": SCHEMA_VERSION, "id": sid, "label": label, "kind": kind,
                "print": paper, "print_lo": lo, "print_hi": hi}
        meta.update(lut_meta(NEG_SIZE, "print_log_exposure", bias))
        meta["lut_input"] = "dwg_di"
        meta["slots"] = SLOT_FILES
        meta["slot_contrast"] = bake_luts.SLOT_CONTRAST
        meta["push_range"] = [-2.0, 2.0]
        meta["printer_lights"] = {"negative": "rgb", "bw": "master", "reversal": "none"}[kind]
        if kind == "reversal":
            # Fixer's reversal profile is still two-stage: the second table maps
            # the slide's own log exposure to the projected display value.
            meta["view"] = "view.bin"
            meta["view_lut_size"] = print_size
            meta["view_lut_input"] = "print_log_exposure normalized by (x - print_lo) / (print_hi - print_lo)"
            meta["view_lut_value"] = "dwg_di"
            err = max(err, write_half(out / "view.bin", stage_b))
        else:
            if paper in prints:
                if not np.array_equal(prints[paper][0], stage_b) or prints[paper][1:] != (lo, hi):
                    raise SystemExit(f"{sid}: print table for {paper} differs from the one baked before")
            else:
                prints[paper] = (stage_b, lo, hi)
        meta["data_source"] = data_source(sid, paper)
        meta["granularity"] = granularity_entry(sid, fit)
        meta["fixer"] = {"profile": sid if paper is None else f"{sid}-{paper.removeprefix('kodak-')}",
                         "grey_balance": "off", "lab_scan_look": "off"}
        (out / "stock.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
        size = sum(f.stat().st_size for f in out.glob("*.bin"))
        total += size
        print(f"{sid}: {size} bytes, x0 {bias:.4f}, binary16 max abs error {err:.2e}", flush=True)
    labels = dict(stockdefs.PRINTS)
    for pid, (table, lo, hi) in prints.items():
        out = ROOT / "prints" / pid
        out.mkdir(parents=True, exist_ok=True)
        err = write_half(out / "print.bin", table)
        meta = {"schema_version": SCHEMA_VERSION, "id": pid, "label": labels[pid],
                "print_lo": lo, "print_hi": hi}
        meta.update(lut_meta(print_size, "dwg_di"))
        meta["lut_input"] = "print_log_exposure normalized by (x - print_lo) / (print_hi - print_lo)"
        meta["grey_balance"] = "fixer family balance" if pid != "ilford-multigrade-iv-rc" else "none (black and white)"
        meta["data_source"] = (f"approximate digitization of manufacturer technical data ({stocks.load(pid)['source']}); "
                               "not supplied or endorsed by the manufacturer")
        (out / "print.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
        size = (out / "print.bin").stat().st_size
        total += size
        print(f"{pid}: {size} bytes, binary16 max abs error {err:.2e}", flush=True)
    print(f"total LUT bytes: {total}")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--print-size", type=int, default=NEG_SIZE, help="node count of the print / view tables")
    main(ap.parse_args().print_size)
