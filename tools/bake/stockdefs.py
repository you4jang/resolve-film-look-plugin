"""The stocks this repository bakes, in plugin menu order.

Each entry is (stock id, plugin label, kind, print material id). The ids are
Fixer's data file names (data/stocks/<id>.json). The print materials follow
Fixer's pairing: cinema negatives print on Kodak 2383, still negatives on
Kodak Endura paper, black-and-white on Ilford Multigrade IV RC, and reversal
film is viewed directly (no print stage of its own).

The plugin carries the same table in plugin/speak_stock.h; test/test_stock.cpp
checks that the two agree through the baked stock.json files.
"""

STOCKS = (
    ("kodak-vision3-50d", "Kodak Vision3 50D", "negative", "kodak-2383"),
    ("kodak-vision3-250d", "Kodak Vision3 250D", "negative", "kodak-2383"),
    ("kodak-vision3-200t", "Kodak Vision3 200T", "negative", "kodak-2383"),
    ("kodak-vision3-500t", "Kodak Vision3 500T", "negative", "kodak-2383"),
    ("fuji-eterna-vivid500", "Fuji Eterna Vivid 500", "negative", "kodak-2383"),
    ("kodak-portra160", "Kodak Portra 160", "negative", "kodak-endura"),
    ("kodak-portra400", "Kodak Portra 400", "negative", "kodak-endura"),
    ("kodak-portra800", "Kodak Portra 800", "negative", "kodak-endura"),
    ("kodak-gold200", "Kodak Gold 200", "negative", "kodak-endura"),
    ("kodak-ektar100", "Kodak Ektar 100", "negative", "kodak-endura"),
    ("kodak-ektachrome-e100", "Kodak Ektachrome E100", "reversal", None),
    ("kodak-trix400", "Kodak Tri-X 400", "bw", "ilford-multigrade-iv-rc"),
)

PRINTS = (
    ("kodak-2383", "Kodak Vision Color Print Film 2383"),
    ("kodak-endura", "Kodak Professional Supra Endura VC Digital Paper"),
    ("ilford-multigrade-iv-rc", "Ilford Multigrade IV RC"),
)

# Box speeds, used only for the granularity estimate of stocks whose data
# sheet publishes no RMS granularity (see bake_stocks.granularity_entry).
ISO = {
    "kodak-vision3-50d": 50, "kodak-vision3-250d": 250, "kodak-vision3-200t": 200,
    "kodak-vision3-500t": 500, "fuji-eterna-vivid500": 500, "kodak-portra160": 160,
    "kodak-portra400": 400, "kodak-portra800": 800, "kodak-gold200": 200,
    "kodak-ektar100": 100, "kodak-ektachrome-e100": 100, "kodak-trix400": 400,
}
