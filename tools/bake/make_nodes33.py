"""Derive the 33^3 Jakob 2019 spectral-upsampling node table from Fixer's 65^3 one.

Fixer (AllastorV/Fixer, Apache 2.0) ships ``bake/data/jakob_nodes_65.npz``: the
Jakob 2019 sigmoid-polynomial coefficients of every node of its 65^3 LUT grid
(about 12 MB, about 40 minutes to solve with ``gen_jakob_nodes.py``). The 33^3
grid of this repository is exactly every second node of that grid
(``linspace(0, 1, 33)[i] == linspace(0, 1, 65)[2 * i]``), so its table is a
subsample, not a new solve. Only the 33^3 table is kept in the repository.

Usage:
    python make_nodes33.py <path to Fixer's jakob_nodes_65.npz>
"""

import pathlib
import sys

import numpy as np

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from filmemu import spaces, spectral

FINE, COARSE = 65, 33
OUT = HERE / "data" / f"jakob_nodes_{COARSE}.npz"


def grid_units(n):
    axis = np.linspace(0.0, 1.0, n)
    b, g, r = np.meshgrid(axis, axis, axis, indexing="ij")
    lin = spaces.di_decode(np.stack([r, g, b], axis=-1).reshape(-1, 3))
    return spectral.upsampling_units(lin)[0]


def main(fine_path):
    d = np.load(fine_path)
    fine = d["coefficients"][d["inverse"]].reshape(FINE, FINE, FINE, 3)
    step = (FINE - 1) // (COARSE - 1)
    coarse = np.ascontiguousarray(fine[::step, ::step, ::step]).reshape(-1, 3)
    # The subsample is only valid if the coarse nodes are the same colours.
    fine_units = grid_units(FINE).reshape(FINE, FINE, FINE, 3)[::step, ::step, ::step].reshape(-1, 3)
    coarse_units = grid_units(COARSE)
    err = float(np.abs(fine_units - coarse_units).max())
    if err > 1e-12:
        raise SystemExit(f"node colours differ between grids (max {err:.3e})")
    np.savez_compressed(OUT, size=COARSE, coefficients=coarse,
                        inverse=np.arange(len(coarse), dtype=np.int64))
    print(f"wrote {OUT} ({len(coarse)} nodes, unit mismatch {err:.1e})")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    main(sys.argv[1])
