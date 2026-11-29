// KeeKee Resolver Film Look — stock table loader (host side, M2).
//
// Reads the baked stock tables that tools/bake/bake_stocks.py writes and the
// build copies into the bundle (Contents/Resources/stocks, .../prints):
//   stocks/<id>/stock.json, neg_under.bin, neg_normal.bin, neg_over.bin
//   stocks/<id>/view.bin                      (reversal: the slide itself)
//   prints/<print id>/print.bin               (shared by the stocks printed on it)
// Every .bin is n^3 RGB triplets of IEEE binary16, little-endian, R fastest.
// The loader widens them to float32 once, into the single buffer layout the
// kernels read (SpeakStockTables in SpeakParams.h).
//
// A table that cannot be read is an ERROR the caller must surface: there is no
// substitute table and no silent return to the Parametric spine.
//
// The stock names are those of the emulated reference stocks, used only to say
// what the data describes. The data is an approximate digitization of the
// manufacturers' published technical data (via AllastorV/Fixer, Apache 2.0),
// not supplied or endorsed by Kodak, Fujifilm or Ilford.
//
// MIT License.

#ifndef KEEKEE_SPEAK_STOCK_H
#define KEEKEE_SPEAK_STOCK_H

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "SpeakParams.h"

namespace speakstock {

enum StockKind { kKindNegative = 0, kKindReversal = 1, kKindBW = 2 };

struct StockDef {
    const char* id;      // directory name under stocks/
    const char* label;   // the menu label; must equal stock.json "label"
    int kind;            // StockKind
};

// Menu order of the Film Stock choice (index 0 there is Parametric, so the
// choice value k selects kStocks[k - 1]). Mirrors tools/bake/stockdefs.py.
static const int kStockCount = 12;
static const StockDef kStocks[kStockCount] = {
    { "kodak-vision3-50d",     "Kodak Vision3 50D",     kKindNegative },
    { "kodak-vision3-250d",    "Kodak Vision3 250D",    kKindNegative },
    { "kodak-vision3-200t",    "Kodak Vision3 200T",    kKindNegative },
    { "kodak-vision3-500t",    "Kodak Vision3 500T",    kKindNegative },
    { "fuji-eterna-vivid500",  "Fuji Eterna Vivid 500", kKindNegative },
    { "kodak-portra160",       "Kodak Portra 160",      kKindNegative },
    { "kodak-portra400",       "Kodak Portra 400",      kKindNegative },
    { "kodak-portra800",       "Kodak Portra 800",      kKindNegative },
    { "kodak-gold200",         "Kodak Gold 200",        kKindNegative },
    { "kodak-ektar100",        "Kodak Ektar 100",       kKindNegative },
    { "kodak-ektachrome-e100", "Kodak Ektachrome E100", kKindReversal },
    { "kodak-trix400",         "Kodak Tri-X 400",       kKindBW },
};

// IEEE 754 binary16 -> binary32, exact for every finite pattern (subnormals
// included). Infinity and NaN map to their float equivalents.
static inline float halfToFloat(uint16_t h)
{
    const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    const uint32_t expo = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x3FFu;
    uint32_t bits;
    if (expo == 0x1Fu) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else if (expo != 0) {
        bits = sign | ((expo + 112u) << 23) | (mant << 13);
    } else if (mant == 0) {
        bits = sign;
    } else {
        int e = -1;
        do { mant <<= 1; ++e; } while ((mant & 0x400u) == 0);
        bits = sign | (static_cast<uint32_t>(112 - e) << 23) | ((mant & 0x3FFu) << 13);
    }
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

// The raw text of a top-level JSON value ("key": value). The stock files are
// written by bake_stocks.py with every key this reads at the top level and
// unique, so a key search is exact for them; it is not a general JSON reader.
static inline bool jsonValue(const std::string& text, const char* key, std::string& out)
{
    const std::string k = std::string("\"") + key + "\"";
    const size_t at = text.find(k);
    if (at == std::string::npos) return false;
    size_t p = text.find(':', at + k.size());
    if (p == std::string::npos) return false;
    ++p;
    while (p < text.size() && (text[p] == ' ' || text[p] == '\n' || text[p] == '\r' || text[p] == '\t')) ++p;
    if (p >= text.size()) return false;
    if (text[p] == '"') {
        const size_t e = text.find('"', p + 1);
        if (e == std::string::npos) return false;
        out = text.substr(p + 1, e - p - 1);
        return true;
    }
    size_t e = p;
    while (e < text.size() && text[e] != ',' && text[e] != '}' && text[e] != '\n' && text[e] != '\r') ++e;
    out = text.substr(p, e - p);
    return !out.empty();
}

static inline bool readText(const std::string& path, std::string& out)
{
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

// Appends one n^3 binary16 table to `dst` as float32. The file must hold
// exactly n^3 * 3 values.
static inline bool readTable(const std::string& path, int n, std::vector<float>& dst, std::string& err)
{
    std::ifstream f(path.c_str(), std::ios::binary | std::ios::ate);
    if (!f) { err = "cannot open " + path; return false; }
    const size_t count = static_cast<size_t>(n) * n * n * 3;
    const std::streamoff size = f.tellg();
    if (size != static_cast<std::streamoff>(count * 2)) {
        err = path + " has " + std::to_string(static_cast<long long>(size)) + " bytes, expected " +
              std::to_string(static_cast<long long>(count * 2));
        return false;
    }
    std::vector<unsigned char> raw(count * 2);
    f.seekg(0);
    if (!f.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()))) {
        err = "cannot read " + path;
        return false;
    }
    const size_t base = dst.size();
    dst.resize(base + count);
    for (size_t i = 0; i < count; ++i)
        dst[base + i] = halfToFloat(static_cast<uint16_t>(raw[2 * i] | (raw[2 * i + 1] << 8)));
    return true;
}

// One loaded stock: the four tables in kernel layout plus what the kernels
// need to read them (copied into SpeakParams by applyTo).
struct Tables {
    std::vector<float> data;
    int negSize = 0;
    int printSize = 0;
    float negBias = 0.0f;
    float printLo = 0.0f;
    float printHi = 0.0f;
    int kind = kKindNegative;
    std::string label;
    std::string printId;    // empty for reversal

    void applyTo(SpeakParams& p) const
    {
        p.stockLutSize   = negSize;
        p.stockPrintSize = printSize;
        p.stockNegBias   = negBias;
        p.stockPrintLo   = printLo;
        p.stockPrintInv  = 1.0f / (printHi - printLo);
    }
};

static inline bool parseNumber(const std::string& text, const char* key, double& v, std::string& err,
                               const std::string& file)
{
    std::string s;
    if (!jsonValue(text, key, s)) { err = file + ": missing \"" + key + "\""; return false; }
    char* end = nullptr;
    v = std::strtod(s.c_str(), &end);
    if (end == s.c_str()) { err = file + ": \"" + key + "\" is not a number"; return false; }
    return true;
}

// Loads kStocks[index] from `resources` (the bundle's Contents/Resources
// directory, with or without a trailing separator). Returns false with a
// human-readable reason in `err` on any problem.
static inline bool loadStock(const std::string& resources, int index, Tables& t, std::string& err)
{
    if (index < 0 || index >= kStockCount) { err = "stock index out of range"; return false; }
    const StockDef& def = kStocks[index];
    std::string root = resources;
    if (!root.empty() && root.back() != '/' && root.back() != '\\') root += "/";
    const std::string dir = root + "stocks/" + def.id + "/";
    const std::string metaPath = dir + "stock.json";
    std::string meta;
    if (!readText(metaPath, meta)) { err = "cannot open " + metaPath; return false; }

    std::string label, kind, dtype, order, axis;
    if (!jsonValue(meta, "label", label) || label != def.label) {
        err = metaPath + ": label is not \"" + def.label + "\""; return false;
    }
    if (!jsonValue(meta, "kind", kind)) { err = metaPath + ": missing \"kind\""; return false; }
    const int k = kind == "negative" ? kKindNegative : kind == "reversal" ? kKindReversal
                : kind == "bw" ? kKindBW : -1;
    if (k != def.kind) { err = metaPath + ": kind \"" + kind + "\" does not match the stock table"; return false; }
    if (!jsonValue(meta, "lut_dtype", dtype) || dtype != "float16" ||
        !jsonValue(meta, "lut_byte_order", order) || order != "little" ||
        !jsonValue(meta, "lut_axis_order", axis) || axis != "r_fastest") {
        err = metaPath + ": tables are not float16 / little-endian / r_fastest"; return false;
    }
    double n = 0.0, bias = 0.0, lo = 0.0, hi = 0.0;
    if (!parseNumber(meta, "lut_size", n, err, metaPath) ||
        !parseNumber(meta, "value_bias", bias, err, metaPath) ||
        !parseNumber(meta, "print_lo", lo, err, metaPath) ||
        !parseNumber(meta, "print_hi", hi, err, metaPath)) return false;
    if (n < 2.0 || !(hi > lo)) { err = metaPath + ": invalid lut_size or print domain"; return false; }

    Tables out;
    out.negSize = static_cast<int>(n);
    out.negBias = static_cast<float>(bias);
    out.printLo = static_cast<float>(lo);
    out.printHi = static_cast<float>(hi);
    out.kind = k;
    out.label = label;
    const char* slots[3] = { "neg_under.bin", "neg_normal.bin", "neg_over.bin" };
    for (int s = 0; s < 3; ++s)
        if (!readTable(dir + slots[s], out.negSize, out.data, err)) return false;

    std::string secondPath;
    double pn = 0.0;
    if (k == kKindReversal) {
        if (!parseNumber(meta, "view_lut_size", pn, err, metaPath)) return false;
        secondPath = dir + "view.bin";
    } else {
        if (!jsonValue(meta, "print", out.printId) || out.printId.empty()) {
            err = metaPath + ": missing \"print\""; return false;
        }
        const std::string pdir = root + "prints/" + out.printId + "/";
        std::string pmeta;
        if (!readText(pdir + "print.json", pmeta)) { err = "cannot open " + pdir + "print.json"; return false; }
        double plo = 0.0, phi = 0.0;
        if (!parseNumber(pmeta, "lut_size", pn, err, pdir + "print.json") ||
            !parseNumber(pmeta, "print_lo", plo, err, pdir + "print.json") ||
            !parseNumber(pmeta, "print_hi", phi, err, pdir + "print.json")) return false;
        if (plo != lo || phi != hi) {
            err = pdir + "print.json: print domain differs from " + metaPath; return false;
        }
        secondPath = pdir + "print.bin";
    }
    if (pn < 2.0) { err = "invalid print table size for " + std::string(def.id); return false; }
    out.printSize = static_cast<int>(pn);
    if (!readTable(secondPath, out.printSize, out.data, err)) return false;
    t = std::move(out);
    return true;
}

} // namespace speakstock

#endif // KEEKEE_SPEAK_STOCK_H
