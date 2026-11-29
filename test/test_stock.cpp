// KeeKee Resolver Film Look — M2 stock LUT gate suite (CPU reference).
//
//   S1  binary16 decode is exact for every finite pattern
//   S2  tetrahedral sampling: grid nodes exact, affine tables exact, the neutral
//       diagonal walks only diagonal nodes (catches a wrong axis ordering)
//   S3  push/pull slot weights equal Fixer's (filmemu/lut.py slot_weights)
//   S4  Parametric mode is bit-identical to M1 (output hashes recorded from the
//       M1 build before any M2 change), whatever the stock fields hold
//   S5  every shipped stock loads, with the menu label and the table sizes; a
//       missing table is reported, not replaced
//   S6  Stock LUT mode at strength 0 is a bit-exact pass-through
//   S7  halation works in Stock LUT mode (without Film Tone) and its re-exposure
//       enters the NEGATIVE table input
//   S8  printer lights and push/pull move the picture the way Fixer's do
//   S9  neutral ramp monotone (between 0.1% and 95% of the print's white;
//       Fixer's own tables dip ~1e-5 at both ends), outputs finite and non-negative (+-8 stops,
//       push -2..+2, printer lights +-12, Rec.709 and DWG/DI nodes)
//   S10 black-and-white stays neutral; reversal and B&W stock.json state which
//       printer controls apply
//   S11 granularity entries: measured where the data sheet publishes it
//   S12 accuracy against Fixer: dE2000 median <= 0.5 and p95 <= 2.0 per
//       condition (test/fixtures/stock_ref.bin, tools/bake/make_fixture.py)
//   S13 Rec.709, ACEScct and DWG/DI nodes render the same scene alike
//   S14 with every M3 field at its default, Stock LUT mode is bit-identical
//       to M2 (output hashes recorded from the M2 build before any M3 change)
//   S15 Exposure +1 stop in Stock LUT mode == the scene light x2
//   S16 Highlight Rebuild: a Rec.709 white patch prints brighter, 18% gray
//       holds, nothing clips or goes NaN
//
// Build (from test/):
//   c++ -O2 -std=c++14 -I../plugin test_stock.cpp -o test_stock && ./test_stock
// The repository root defaults to ".."; pass another as argv[1].

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "speak_core.h"
#include "speak_stock.h"

using namespace speakcore;

static int g_fail = 0;
static std::string g_root = "..";
static void check(bool ok, const char* name, const std::string& detail = "")
{
    printf("  [%s] %s %s\n", ok ? "PASS" : "FAIL", name, detail.c_str());
    if (!ok) g_fail++;
}
static std::string fmt(const char* f, double a, double b = 0.0, double c = 0.0)
{
    char buf[160];
    snprintf(buf, sizeof(buf), f, a, b, c);
    return buf;
}

// M1 golden configurations (shared verbatim by the generator and test_stock.cpp).
static std::vector<float> goldenFrame(int W, int H)
{
    std::vector<float> f(static_cast<size_t>(W) * H * 4);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const float u = static_cast<float>(x) / (W - 1);
            const float v = static_cast<float>(y) / (H - 1);
            f[i + 0] = 0.02f + 1.10f * u * u;
            f[i + 1] = 0.04f + 0.85f * v;
            f[i + 2] = 0.03f + 0.75f * (0.5f * u + 0.5f * (1.0f - v));
            f[i + 3] = 0.3f + 0.6f * u;
            const float dx = x - 0.4f * W, dy = y - 0.5f * H;
            if (dx * dx + dy * dy < 16.0f) { f[i + 0] = 0.98f; f[i + 1] = 0.95f; f[i + 2] = 0.9f; }
        }
    return f;
}
static SpeakParams goldenParams(int k)
{
    SpeakParams p = {};
    p.inputColorSpace = SPEAK_CS_REC709_G24;
    p.outputMode = SPEAK_OUT_WORKING;
    p.viewMode = SPEAK_VIEW_RESULT;
    p.enableTone = 1; p.enableDye = 1; p.enableSplit = 1; p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 0;
    p.profile = speakcore::stockProfile(SPEAK_STOCK_NEUTRAL);
    p.frameIndex = 7;
    switch (k) {
    case 0: p.strength = 0.0f; break;                                     // plugin defaults: identity
    case 1: p.strength = 1.0f; p.inputColorSpace = SPEAK_CS_DWG_INTERMEDIATE; break;
    case 2: p.strength = 0.7f; p.profile = speakcore::stockProfile(SPEAK_STOCK_PUNCH);
            p.profile.printerLights[0] = 3.0f; p.profile.printerLights[2] = -2.0f; p.profile.printerMaster = 1.0f;
            for (int c = 0; c < 3; ++c) { p.profile.subSat[c] = 0.6f; p.profile.subSatKnee[c] = 2.2f; }
            speakcore::setDyeCoupler(p.profile, 0.8f);
            p.profile.splitShadow[2] = 0.05f; p.profile.splitHigh[0] = -0.04f; break;
    case 3: p.strength = 1.0f; p.inputColorSpace = SPEAK_CS_DWG_INTERMEDIATE; p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1;
            p.profile.halAmount = 0.8f; p.profile.halRadius = 3.0f; p.profile.halThresh = 0.3f;
            p.enableGrain = 1; p.profile.grainAmount = 1.5f; p.profile.grainRough = 0.3f;
            p.profile.bloomAmount = 0.3f; p.profile.vignAmount = 0.5f; break;
    case 4: p.strength = 1.0f; p.inputColorSpace = SPEAK_CS_ACESCCT; p.outputMode = SPEAK_OUT_BAKE_REC709;
            p.profile = speakcore::stockProfile(SPEAK_STOCK_CHROME); break;
    case 5: p.strength = 1.0f; p.scopeHD = 1; p.scopeDensity = 1; p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1;
            p.profile.weaveAmount = 0.2f; p.profile.halAmount = 0.5f; break;
    case 6: p.strength = 1.0f; p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile.halAmount = 1.0f; p.profile.halThresh = 0.2f;
            p.viewMode = SPEAK_VIEW_SCATTER; break;
    case 7: p.strength = 1.0f; p.enableGrain = 1; p.profile.grainAmount = 2.0f; p.viewMode = SPEAK_VIEW_GRAIN; break;
    default: p.strength = 0.5f; p.enableTone = 0; p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile.bloomAmount = 0.5f;
             p.viewMode = SPEAK_VIEW_BLOOM; break;
    }
    return p;
}
static const int kGoldenCount = 9;
static uint64_t goldenHash(const std::vector<float>& v)
{
    uint64_t h = 1469598103934665603ull;
    for (float f : v) {
        uint32_t b; std::memcpy(&b, &f, 4);
        for (int k = 0; k < 4; ++k) { h ^= (b >> (8 * k)) & 0xFFu; h *= 1099511628211ull; }
    }
    return h;
}

// ------------------------------------------------------------------ helpers
static std::vector<speakstock::Tables> g_tables;

static SpeakParams stockParams(int index, int cs)
{
    SpeakParams p = {};
    p.inputColorSpace = cs;
    p.outputMode = SPEAK_OUT_WORKING;
    p.viewMode = SPEAK_VIEW_RESULT;
    p.enableTone = 0; p.enableDye = 1; p.enableSplit = 1; p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 0;
    p.strength = 1.0f;
    p.profile = stockProfile(SPEAK_STOCK_NEUTRAL);
    p.stockMode = SPEAK_STOCKMODE_LUT;
    g_tables[index].applyTo(p);
    return p;
}
// One row of colours through the whole CPU frame path.
static std::vector<float> runRow(const SpeakParams& p, const float* lut, const std::vector<float>& rgb)
{
    const int W = static_cast<int>(rgb.size() / 3);
    std::vector<float> src(static_cast<size_t>(W) * 4), dst(src.size());
    for (int i = 0; i < W; ++i) {
        src[4 * i + 0] = rgb[3 * i + 0]; src[4 * i + 1] = rgb[3 * i + 1];
        src[4 * i + 2] = rgb[3 * i + 2]; src[4 * i + 3] = 1.0f;
    }
    speakFrame(src.data(), W, 1, p, dst.data(), lut);
    std::vector<float> out(rgb.size());
    for (int i = 0; i < W; ++i)
        for (int c = 0; c < 3; ++c) out[3 * i + c] = dst[4 * i + c];
    return out;
}
static int stockIndex(const char* id)
{
    for (int i = 0; i < speakstock::kStockCount; ++i)
        if (!std::strcmp(speakstock::kStocks[i].id, id)) return i;
    return -1;
}
static double lumaDWG(float r, float g, float b)   // DWG -> Y (the XYZ row)
{
    return kDWG_to_XYZ[3] * r + kDWG_to_XYZ[4] * g + kDWG_to_XYZ[5] * b;
}

// CIEDE2000 (Sharma, Wu, Dalal 2005).
static double deltaE2000(double L1, double a1, double b1, double L2, double a2, double b2)
{
    const double kPi = 3.14159265358979323846;
    const double rad = kPi / 180.0;
    const double C1 = std::sqrt(a1 * a1 + b1 * b1), C2 = std::sqrt(a2 * a2 + b2 * b2);
    const double Cb = 0.5 * (C1 + C2);
    const double Cb7 = std::pow(Cb, 7.0);
    const double G = 0.5 * (1.0 - std::sqrt(Cb7 / (Cb7 + std::pow(25.0, 7.0))));
    const double ap1 = (1.0 + G) * a1, ap2 = (1.0 + G) * a2;
    const double Cp1 = std::sqrt(ap1 * ap1 + b1 * b1), Cp2 = std::sqrt(ap2 * ap2 + b2 * b2);
    double hp1 = (ap1 == 0.0 && b1 == 0.0) ? 0.0 : std::atan2(b1, ap1) / rad;
    double hp2 = (ap2 == 0.0 && b2 == 0.0) ? 0.0 : std::atan2(b2, ap2) / rad;
    if (hp1 < 0.0) hp1 += 360.0;
    if (hp2 < 0.0) hp2 += 360.0;
    const double dL = L2 - L1, dC = Cp2 - Cp1;
    double dh = 0.0;
    if (Cp1 * Cp2 != 0.0) {
        dh = hp2 - hp1;
        if (dh > 180.0) dh -= 360.0; else if (dh < -180.0) dh += 360.0;
    }
    const double dH = 2.0 * std::sqrt(Cp1 * Cp2) * std::sin(0.5 * dh * rad);
    const double Lb = 0.5 * (L1 + L2), Cpb = 0.5 * (Cp1 + Cp2);
    double hb = hp1 + hp2;
    if (Cp1 * Cp2 != 0.0) {
        if (std::fabs(hp1 - hp2) <= 180.0) hb *= 0.5;
        else hb = (hb < 360.0) ? 0.5 * (hb + 360.0) : 0.5 * (hb - 360.0);
    }
    const double T = 1.0 - 0.17 * std::cos((hb - 30.0) * rad) + 0.24 * std::cos(2.0 * hb * rad)
                   + 0.32 * std::cos((3.0 * hb + 6.0) * rad) - 0.20 * std::cos((4.0 * hb - 63.0) * rad);
    const double dTh = 30.0 * std::exp(-((hb - 275.0) / 25.0) * ((hb - 275.0) / 25.0));
    const double Cpb7 = std::pow(Cpb, 7.0);
    const double RC = 2.0 * std::sqrt(Cpb7 / (Cpb7 + std::pow(25.0, 7.0)));
    const double SL = 1.0 + 0.015 * (Lb - 50.0) * (Lb - 50.0) / std::sqrt(20.0 + (Lb - 50.0) * (Lb - 50.0));
    const double SC = 1.0 + 0.045 * Cpb, SH = 1.0 + 0.015 * Cpb * T;
    const double RT = -std::sin(2.0 * dTh * rad) * RC;
    const double tl = dL / SL, tc = dC / SC, th = dH / SH;
    return std::sqrt(tl * tl + tc * tc + th * th + RT * tc * th);
}
static double deltaE2000DWG(const float* x, const float* y)
{
    float L1, a1, b1, L2, a2, b2;
    dwgLinToLab(x[0], x[1], x[2], L1, a1, b1);
    dwgLinToLab(y[0], y[1], y[2], L2, a2, b2);
    return deltaE2000(L1, a1, b1, L2, a2, b2);
}
static double quantile(std::vector<double> v, double q)
{
    std::sort(v.begin(), v.end());
    const double pos = q * (v.size() - 1);
    const size_t i = static_cast<size_t>(pos);
    const double f = pos - i;
    return i + 1 < v.size() ? v[i] * (1.0 - f) + v[i + 1] * f : v[i];
}

// ---------------------------------------------------------------- S1 half
static void gateHalf()
{
    printf("S1 binary16 decode\n");
    long bad = 0;
    for (uint32_t h = 0; h < 65536u; ++h) {
        const uint32_t e = (h >> 10) & 0x1Fu, m = h & 0x3FFu;
        if (e == 0x1Fu) continue;
        const double mag = e == 0 ? std::ldexp(static_cast<double>(m), -24)
                                  : std::ldexp(1.0 + m / 1024.0, static_cast<int>(e) - 15);
        const double want = (h & 0x8000u) ? -mag : mag;
        const float got = speakstock::halfToFloat(static_cast<uint16_t>(h));
        if (static_cast<double>(got) != want || std::signbit(got) != ((h & 0x8000u) != 0)) ++bad;
    }
    check(bad == 0, "every finite binary16 pattern decodes exactly", fmt("(%.0f mismatches)", bad));
    check(speakstock::halfToFloat(0x3C00) == 1.0f && speakstock::halfToFloat(0xC000) == -2.0f &&
          speakstock::halfToFloat(0x7BFF) == 65504.0f && speakstock::halfToFloat(0x0001) == std::ldexp(1.0f, -24),
          "spot values 1, -2, 65504, 2^-24");
    check(std::isinf(speakstock::halfToFloat(0x7C00)) && std::isnan(speakstock::halfToFloat(0x7E00)),
          "inf and NaN keep their class");
}

// ----------------------------------------------------------- S2 tetrahedral
static void gateTetra()
{
    printf("S2 tetrahedral sampling\n");
    const int n = 9;
    std::vector<float> aff(static_cast<size_t>(n) * n * n * 3), rnd(aff.size());
    uint32_t seed = 12345u;
    auto urand = [&seed]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) * (1.0f / 16777216.0f); };
    for (int b = 0; b < n; ++b)
        for (int g = 0; g < n; ++g)
            for (int r = 0; r < n; ++r) {
                const size_t i = ((static_cast<size_t>(b) * n + g) * n + r) * 3;
                const float x = r / float(n - 1), y = g / float(n - 1), z = b / float(n - 1);
                aff[i + 0] = 0.2f + 0.7f * x - 0.3f * y + 0.1f * z;
                aff[i + 1] = -0.1f + 0.2f * x + 0.9f * y + 0.4f * z;
                aff[i + 2] = 0.5f - 0.6f * x + 0.25f * y + 1.1f * z;
                rnd[i + 0] = urand(); rnd[i + 1] = urand(); rnd[i + 2] = urand();
            }
    double errNode = 0.0, errAff = 0.0, errDiag = 0.0;
    for (int b = 0; b < n; ++b)
        for (int g = 0; g < n; ++g)
            for (int r = 0; r < n; ++r) {
                float o[3];
                stockTetra(rnd.data(), n, r / float(n - 1), g / float(n - 1), b / float(n - 1), o);
                const size_t i = ((static_cast<size_t>(b) * n + g) * n + r) * 3;
                for (int c = 0; c < 3; ++c) errNode = std::max(errNode, (double)std::fabs(o[c] - rnd[i + c]));
            }
    for (int k = 0; k < 4000; ++k) {
        const float x = urand(), y = urand(), z = urand();
        float o[3];
        stockTetra(aff.data(), n, x, y, z, o);
        const double w[3] = { 0.2 + 0.7 * x - 0.3 * y + 0.1 * z, -0.1 + 0.2 * x + 0.9 * y + 0.4 * z,
                              0.5 - 0.6 * x + 0.25 * y + 1.1 * z };
        for (int c = 0; c < 3; ++c) errAff = std::max(errAff, std::fabs(o[c] - w[c]));
        // the neutral diagonal: only nodes (i,i,i) and (i+1,i+1,i+1) may contribute
        const float t = x;
        stockTetra(rnd.data(), n, t, t, t, o);
        const float p = t * (n - 1);
        int i0 = static_cast<int>(p); if (i0 > n - 2) i0 = n - 2;
        const float f = p - i0;
        const size_t a = ((static_cast<size_t>(i0) * n + i0) * n + i0) * 3;
        const size_t bq = ((static_cast<size_t>(i0 + 1) * n + (i0 + 1)) * n + (i0 + 1)) * 3;
        for (int c = 0; c < 3; ++c)
            errDiag = std::max(errDiag, (double)std::fabs(o[c] - (rnd[a + c] + f * (rnd[bq + c] - rnd[a + c]))));
    }
    check(errNode == 0.0, "grid nodes reproduce exactly", fmt("(max %.2e)", errNode));
    check(errAff < 2e-6, "an affine table interpolates exactly", fmt("(max %.2e)", errAff));
    check(errDiag < 2e-6, "the neutral diagonal reads only diagonal nodes", fmt("(max %.2e)", errDiag));
    float lo[3], hi[3], nanO[3];
    stockTetra(rnd.data(), n, -0.5f, -3.0f, -1.0f, lo);
    stockTetra(rnd.data(), n, 1.5f, 7.0f, 1.0001f, hi);
    stockTetra(rnd.data(), n, std::nanf(""), 0.0f, 0.0f, nanO);
    const size_t last = rnd.size() - 3;
    check(lo[0] == rnd[0] && lo[1] == rnd[1] && lo[2] == rnd[2] &&
          hi[0] == rnd[last] && hi[1] == rnd[last + 1] && hi[2] == rnd[last + 2],
          "out-of-domain coordinates clamp to the edge nodes");
    check(nanO[0] == rnd[0] && nanO[1] == rnd[1] && nanO[2] == rnd[2], "a NaN coordinate reads the first node");
}

// --------------------------------------------------------- S3 slot weights
static void gateSlotWeights()
{
    printf("S3 push/pull slot weights (Fixer lut.slot_weights)\n");
    struct Case { float p, u, n, o; };
    const Case cs[] = { { 0.0f, 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.5f, 0.5f }, { -1.0f, 0.5f, 0.5f, 0.0f },
                        { 2.0f, 0.0f, 0.0f, 1.0f }, { -2.0f, 1.0f, 0.0f, 0.0f }, { 3.0f, 0.0f, 0.0f, 1.0f },
                        { 0.5f, 0.0f, 0.84375f, 0.15625f }, { -1.5f, 0.84375f, 0.15625f, 0.0f } };
    bool ok = true;
    for (const Case& c : cs) {
        float w[3];
        stockSlotWeights(c.p, w);
        ok = ok && std::fabs(w[0] - c.u) < 1e-7f && std::fabs(w[1] - c.n) < 1e-7f && std::fabs(w[2] - c.o) < 1e-7f;
    }
    check(ok, "weights at p = 0, +-0.5, +-1, +-1.5, +-2, 3 match Fixer's smoothstep partition");
}

// ------------------------------------------------- S4 Parametric == M1
static const uint64_t kGoldenM1[kGoldenCount] = {
    0x141886af73233261ull, 0xd68d9308f938ad9bull, 0x9989060bcaa641f3ull,
    0xb8df2e2af6a3c4f4ull, 0x1d99a4dee7f7bd48ull, 0xe591e57704cd63fdull,
    0xfcf0341e265a94f2ull, 0xeab314f219b43d93ull, 0xbef610db9e868ca8ull,
};
static void gateParametricM1()
{
    printf("S4 Parametric mode is bit-identical to M1\n");
    const int W = 64, H = 40;
    std::vector<float> src = goldenFrame(W, H), dst(src.size());
    int same = 0, sameJunk = 0;
    for (int k = 0; k < kGoldenCount; ++k) {
        SpeakParams p = goldenParams(k);
        speakFrame(src.data(), W, H, p, dst.data());
        if (goldenHash(dst) == kGoldenM1[k]) ++same;
        // the stock fields must be inert while stockMode is Parametric
        p.stockLutSize = 33; p.stockPrintSize = 41; p.stockPush = 1.3f;
        p.stockNegBias = 0.7f; p.stockPrintLo = -2.0f; p.stockPrintInv = 0.2f;
        speakFrame(src.data(), W, H, p, dst.data(), g_tables.empty() ? nullptr : g_tables[3].data.data());
        if (goldenHash(dst) == kGoldenM1[k]) ++sameJunk;
    }
    check(same == kGoldenCount, "9 M1 configurations reproduce their recorded output hash", fmt("(%.0f/9)", same));
    check(sameJunk == kGoldenCount, "... and stay identical with stock fields and tables set", fmt("(%.0f/9)", sameJunk));
}

// ---------------------------------------------------------------- S5 load
static bool gateLoad()
{
    printf("S5 shipped stocks load\n");
    g_tables.assign(speakstock::kStockCount, speakstock::Tables());
    int ok = 0;
    std::string firstErr;
    for (int i = 0; i < speakstock::kStockCount; ++i) {
        std::string err;
        if (speakstock::loadStock(g_root, i, g_tables[i], err)) {
            const speakstock::Tables& t = g_tables[i];
            const size_t want = 3u * t.negSize * t.negSize * t.negSize * 3 +
                                static_cast<size_t>(t.printSize) * t.printSize * t.printSize * 3;
            if (t.negSize == 33 && t.printSize == 41 && t.data.size() == want &&
                t.label == speakstock::kStocks[i].label) ++ok;
        } else if (firstErr.empty()) {
            firstErr = err;
        }
    }
    check(ok == speakstock::kStockCount, "12 stocks: label = menu label, negative 33^3 x3, print/view 41^3",
          fmt("(%.0f/12) ", ok) + firstErr);
    // The built bundle carries the same tables where the plugin reads them.
    const std::string res = g_root + "/plugin/KeeKeeResolverFilmLook.ofx.bundle/Contents/Resources";
    std::string probe;
    if (speakstock::readText(res + "/stocks/kodak-vision3-500t/stock.json", probe)) {
        int same = 0;
        for (int i = 0; i < speakstock::kStockCount; ++i) {
            speakstock::Tables b;
            std::string e;
            if (speakstock::loadStock(res, i, b, e) && b.data == g_tables[i].data) ++same;
        }
        check(same == speakstock::kStockCount, "the built bundle's Contents/Resources holds the same 12 stocks",
              fmt("(%.0f/12)", same));
    } else {
        printf("  [SKIP] built bundle not found (run make in plugin/ first)\n");
    }
    speakstock::Tables t;
    std::string err;
    const bool loaded = speakstock::loadStock(g_root + "/test/no-such-dir", 3, t, err);
    check(!loaded && err.find("stock.json") != std::string::npos, "a missing stock is an error with the path in it",
          "(" + err + ")");
    return ok == speakstock::kStockCount;
}

// ------------------------------------------------------- S6 strength 0
static void gateIdentity()
{
    printf("S6 Stock LUT mode at strength 0 is identity\n");
    const int W = 64, H = 40;
    std::vector<float> src = goldenFrame(W, H), dst(src.size());
    SpeakParams p = stockParams(3, SPEAK_CS_REC709_G24);
    p.strength = 0.0f;
    p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile.halAmount = 1.0f;
    speakFrame(src.data(), W, H, p, dst.data(), g_tables[3].data.data());
    check(std::memcmp(src.data(), dst.data(), src.size() * sizeof(float)) == 0, "bit-exact pass-through");
    p.strength = 1.0f;
    speakFrame(src.data(), W, H, p, dst.data(), g_tables[3].data.data());
    check(std::memcmp(src.data(), dst.data(), src.size() * sizeof(float)) != 0, "strength 1 changes the frame");
}

// ------------------------------------------------------------ S7 halation
static void gateHalation()
{
    printf("S7 halation in Stock LUT mode\n");
    const int W = 96, H = 64;
    const int idx = stockIndex("kodak-vision3-500t");
    std::vector<float> src(static_cast<size_t>(W) * H * 4);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const float d2 = float((x - 40) * (x - 40) + (y - 32) * (y - 32));
            const float v = d2 < 9.0f ? 16.0f : 0.05f;
            src[i + 0] = v; src[i + 1] = v; src[i + 2] = v; src[i + 3] = 1.0f;
        }
    SpeakParams p = stockParams(idx, SPEAK_CS_LINEAR);
    p.enableTone = 0;                       // no Parametric spine
    p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile.halAmount = 1.0f; p.profile.halRadius = 3.0f; p.profile.halThresh = 0.6f;
    check(halActive(p), "halActive with Film Tone off in Stock LUT mode");
    SpeakParams p0 = p;
    p0.profile.halAmount = 0.0f;
    const float* lut = g_tables[idx].data.data();
    std::vector<float> a(src.size()), b(src.size());
    speakFrame(src.data(), W, H, p, a.data(), lut);
    speakFrame(src.data(), W, H, p0, b.data(), lut);
    const size_t ring = (static_cast<size_t>(32) * W + 48) * 4;   // 8 px right of the source
    check(a[ring] > b[ring] * 1.05f && a[ring] - b[ring] > a[ring + 2] - b[ring + 2],
          "amount 1 brightens the surround, red more than blue",
          fmt("(R %.4f vs %.4f, B gain %.4f)", a[ring], b[ring], a[ring + 2] - b[ring + 2]));
    // the re-exposure is the NEGATIVE's input: out == stockLook(lin + a w scat)
    std::vector<float> arena(static_cast<size_t>(halArenaPixels(W, H)) * 3), scat(static_cast<size_t>(W) * H * 3);
    buildHalScatter(src.data(), W, H, p, arena.data(), scat.data());
    const size_t j = (static_cast<size_t>(32) * W + 48) * 3;
    float o[3];
    stockLook(lut, p, src[ring] + kHalWeight[0] * scat[j], src[ring + 1] + kHalWeight[1] * scat[j + 1],
              src[ring + 2] + kHalWeight[2] * scat[j + 2], o[0], o[1], o[2]);
    const double d = std::max(std::fabs(o[0] - a[ring]), std::max(std::fabs(o[1] - a[ring + 1]), std::fabs(o[2] - a[ring + 2])));
    check(d < 1e-6, "pixel == stock tables applied to (scene + scatter)", fmt("(max diff %.2e)", d));
    SpeakParams pv = p;
    pv.viewMode = SPEAK_VIEW_SCATTER;
    std::vector<float> v(src.size());
    speakFrame(src.data(), W, H, pv, v.data(), lut);
    check(v[ring] > 0.0f, "the isolated scatter view shows the halo in Stock LUT mode");
}

// ------------------------------------------------------------ S8 directions
static void greyOut(const SpeakParams& p, const float* lut, float lin, float* o)
{
    float r, g, b;
    stockLook(lut, p, lin, lin, lin, r, g, b);
    o[0] = r; o[1] = g; o[2] = b;
}
static void gateDirections()
{
    printf("S8 printer lights and push/pull follow Fixer\n");
    // Fixer reference numbers (65^3 float, trilinear, the same profile):
    // slope of log2 Y over -1..+1 stops at push -1 / 0 / +1.
    struct Ref { const char* id; double s[3]; };
    const Ref refs[] = { { "kodak-vision3-500t", { 1.317, 1.419, 1.520 } },
                         { "kodak-portra400",    { 1.503, 1.621, 1.724 } } };
    for (const Ref& rf : refs) {
        const int idx = stockIndex(rf.id);
        const float* lut = g_tables[idx].data.data();
        SpeakParams p = stockParams(idx, SPEAK_CS_DWG_LINEAR);
        float base[3], o[3];
        greyOut(p, lut, 0.18f, base);
        // +points in channel c: that channel loses the most (the dyes'
        // cross-absorption moves the others a little too, as in Fixer).
        bool lights = true;
        for (int c = 0; c < 3; ++c) {
            SpeakParams q = p;
            q.profile.printerLights[c] = 4.0f;
            greyOut(q, lut, 0.18f, o);
            lights = lights && o[c] < base[c] * 0.85f;
            for (int k = 0; k < 3; ++k) if (k != c) lights = lights && o[k] / base[k] > o[c] / base[c] + 0.1f;
        }
        SpeakParams m = p;
        m.profile.printerMaster = 4.0f;
        greyOut(m, lut, 0.18f, o);
        lights = lights && o[0] < base[0] && o[1] < base[1] && o[2] < base[2];
        check(lights, (std::string(rf.id) + ": +4 points in a channel removes that channel; +master darkens all").c_str());
        double s[3];
        for (int k = 0; k < 3; ++k) {
            SpeakParams q = p;
            q.stockPush = static_cast<float>(k - 1);
            float lo3[3], hi3[3];
            greyOut(q, lut, 0.09f, lo3);
            greyOut(q, lut, 0.36f, hi3);
            s[k] = std::log2(lumaDWG(hi3[0], hi3[1], hi3[2]) / lumaDWG(lo3[0], lo3[1], lo3[2])) / 2.0;
        }
        const double err = std::max(std::fabs(s[0] - rf.s[0]), std::max(std::fabs(s[1] - rf.s[1]), std::fabs(s[2] - rf.s[2])));
        check(s[0] < s[1] && s[1] < s[2] && err < 0.03,
              (std::string(rf.id) + ": pull lowers and push raises mid-tone contrast, as Fixer").c_str(),
              fmt("(%.3f %.3f %.3f", s[0], s[1], s[2]) + fmt(" vs Fixer %.3f %.3f %.3f)", rf.s[0], rf.s[1], rf.s[2]));
    }
}

// ------------------------------------------------ S9 monotone, finite, >= 0
static void gateSanity()
{
    printf("S9 neutral ramp monotone, outputs finite and non-negative\n");
    int nonMono = 0, bad = 0, runs = 0;
    std::vector<float> ramp;
    for (int k = 0; k <= 160; ++k) {
        const float v = 0.18f * std::exp2(-8.0f + 0.1f * k);
        ramp.push_back(v); ramp.push_back(v); ramp.push_back(v);
    }
    std::vector<float> colours;
    uint32_t seed = 777u;
    auto urand = [&seed]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) * (1.0f / 16777216.0f); };
    for (int k = 0; k < 400; ++k) {
        const float level = 0.18f * std::exp2(-8.0f + 16.0f * urand());
        for (int c = 0; c < 3; ++c) colours.push_back(level * urand());
    }
    const float pushes[] = { -2.0f, -1.0f, 0.0f, 1.0f, 2.0f };
    const float lights[] = { -12.0f, 0.0f, 12.0f };
    for (int i = 0; i < speakstock::kStockCount; ++i)
        for (float push : pushes)
            for (float pl : lights) {
                SpeakParams p = stockParams(i, SPEAK_CS_DWG_LINEAR);
                p.stockPush = push;
                p.profile.printerMaster = pl;
                p.profile.printerLights[0] = -0.5f * pl;
                const float* lut = g_tables[i].data.data();
                // Monotone below the paper-white plateau (Y < 95% of the
                // ramp's own white); on the plateau and at the black floor only
                // a drawdown of <= 0.1% of the running maximum is allowed.
                // Fixer's own 65^3 float tables are not strictly monotone
                // there either (dips up to ~2.6e-5 in Y, measured).
                std::vector<float> o = runRow(p, lut, ramp);
                double white = 0.0;
                for (size_t k = 0; k < o.size(); k += 3) white = std::max(white, lumaDWG(o[k], o[k + 1], o[k + 2]));
                double runMax = lumaDWG(o[0], o[1], o[2]);
                for (size_t k = 3; k < o.size(); k += 3) {
                    const double y1 = lumaDWG(o[k], o[k + 1], o[k + 2]), y0 = lumaDWG(o[k - 3], o[k - 2], o[k - 1]);
                    const bool body = y1 < 0.95 * white && y0 < 0.95 * white && y0 > 1e-3 * white;
                    if ((body && y1 < y0 - 1e-6) || y1 < runMax * (1.0 - 1e-3)) { ++nonMono; break; }
                    runMax = std::max(runMax, y1);
                }
                std::vector<float> o2 = runRow(p, lut, colours);
                SpeakParams r = p;
                r.inputColorSpace = SPEAK_CS_REC709_G24;   // Rec.709 node: matrices + clamp in the encode
                std::vector<float> enc(colours.size());
                for (size_t k = 0; k < colours.size(); ++k) enc[k] = encodeFromLinear(SPEAK_CS_REC709_G24, colours[k]);
                std::vector<float> o3 = runRow(r, lut, enc);
                SpeakParams di = p;
                di.inputColorSpace = SPEAK_CS_DWG_INTERMEDIATE;
                for (size_t k = 0; k < colours.size(); ++k) enc[k] = diEncode(colours[k]);
                std::vector<float> o4 = runRow(di, lut, enc);
                for (const std::vector<float>* v : { &o, &o2, &o3, &o4 })
                    for (float x : *v) if (!(x >= 0.0f) || !std::isfinite(x)) { ++bad; break; }
                ++runs;
            }
    check(nonMono == 0, "neutral ramp -8..+8 stops monotone in Y between 0.1% and 95% of white, drawdown <= 0.1% beyond (180 runs)",
          fmt("(%.0f of %.0f runs not monotone)", nonMono, runs));
    check(bad == 0, "no NaN, Inf or negative output (DWG linear, Rec.709 and DWG/DI nodes)", fmt("(%.0f bad runs)", bad));
}

// ------------------------------------------------------ S10 B&W, reversal
static void gateKinds()
{
    printf("S10 black-and-white and reversal specifics\n");
    const int bw = stockIndex("kodak-trix400");
    SpeakParams p = stockParams(bw, SPEAK_CS_DWG_LINEAR);
    std::vector<float> c = { 0.5f, 0.05f, 0.02f, 0.01f, 0.3f, 0.02f, 0.02f, 0.03f, 0.6f, 0.18f, 0.18f, 0.18f };
    std::vector<float> o = runRow(p, g_tables[bw].data.data(), c);
    double spread = 0.0;
    for (size_t k = 0; k < o.size(); k += 3)
        spread = std::max(spread, (double)std::max(std::fabs(o[k] - o[k + 1]), std::fabs(o[k + 2] - o[k + 1])));
    check(spread < 1e-3, "Tri-X renders saturated colours as neutral greys", fmt("(max channel spread %.2e)", spread));
    std::string text;
    speakstock::readText(g_root + "/stocks/kodak-trix400/stock.json", text);
    std::string v1, v2;
    speakstock::jsonValue(text, "printer_lights", v1);
    speakstock::readText(g_root + "/stocks/kodak-ektachrome-e100/stock.json", text);
    speakstock::jsonValue(text, "printer_lights", v2);
    std::string pr;
    const bool noPrint = speakstock::jsonValue(text, "print", pr) && pr == "null";
    check(v1 == "master" && v2 == "none" && noPrint && g_tables[stockIndex("kodak-ektachrome-e100")].printId.empty(),
          "stock.json: B&W uses the master light only, reversal has no print stage", "(" + v1 + ", " + v2 + ")");
}

// ------------------------------------------------------- S11 granularity
static void gateGranularity()
{
    printf("S11 granularity data in stock.json\n");
    const char* measured[] = { "kodak-vision3-50d", "kodak-vision3-250d", "kodak-vision3-200t", "kodak-vision3-500t",
                               "fuji-eterna-vivid500", "kodak-ektachrome-e100", "kodak-trix400" };
    const char* estimated[] = { "kodak-portra160", "kodak-portra400", "kodak-portra800", "kodak-gold200", "kodak-ektar100" };
    int ok = 0;
    for (const char* id : measured) {
        std::string t, s;
        speakstock::readText(g_root + "/stocks/" + id + "/stock.json", t);
        if (speakstock::jsonValue(t, "status", s) && s == "measured") ++ok;
    }
    for (const char* id : estimated) {
        std::string t, s, basis;
        speakstock::readText(g_root + "/stocks/" + id + "/stock.json", t);
        if (speakstock::jsonValue(t, "status", s) && s == "estimated" &&
            speakstock::jsonValue(t, "basis", basis) && basis.find("ISO") != std::string::npos) ++ok;
    }
    check(ok == 12, "7 measured (data sheet values), 5 estimated with an ISO basis", fmt("(%.0f/12)", ok));
}

// ------------------------------------------------------- S12 accuracy
static void gateAccuracy()
{
    printf("S12 accuracy against Fixer (65^3 float, trilinear) - dE2000\n");
    std::ifstream f((g_root + "/test/fixtures/stock_ref.bin").c_str(), std::ios::binary);
    char magic[8] = { 0 };
    int32_t hdr[3] = { 0, 0, 0 };
    f.read(magic, 8);
    f.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
    if (!f || std::memcmp(magic, "SPKSTREF", 8) != 0 || hdr[0] != 1) {
        check(false, "fixture test/fixtures/stock_ref.bin readable");
        return;
    }
    const int nc = hdr[1], nk = hdr[2];
    std::vector<float> in(static_cast<size_t>(nc) * 3), ref(in.size());
    f.read(reinterpret_cast<char*>(in.data()), in.size() * 4);
    int passed = 0;
    double worstMed = 0.0, worstP95 = 0.0;
    printf("      %-24s %5s %-17s %7s %7s %7s\n", "stock", "push", "printer pts", "median", "p95", "max");
    for (int k = 0; k < nk; ++k) {
        int32_t si = 0;
        float pp[4];
        f.read(reinterpret_cast<char*>(&si), 4);
        f.read(reinterpret_cast<char*>(pp), 16);
        f.read(reinterpret_cast<char*>(ref.data()), ref.size() * 4);
        if (!f) { check(false, "fixture truncated"); return; }
        SpeakParams p = stockParams(si, SPEAK_CS_DWG_LINEAR);
        p.stockPush = pp[0];
        for (int c = 0; c < 3; ++c) p.profile.printerLights[c] = pp[1 + c];
        std::vector<float> out = runRow(p, g_tables[si].data.data(), in);
        std::vector<double> de(nc);
        for (int i = 0; i < nc; ++i) de[i] = deltaE2000DWG(&ref[3 * i], &out[3 * i]);
        const double med = quantile(de, 0.5), p95 = quantile(de, 0.95), mx = quantile(de, 1.0);
        printf("      %-24s %+5.1f (%+3.0f,%+3.0f,%+3.0f)     %7.3f %7.3f %7.3f\n", speakstock::kStocks[si].id,
               pp[0], pp[1], pp[2], pp[3], med, p95, mx);
        if (med <= 0.5 && p95 <= 2.0) ++passed;
        worstMed = std::max(worstMed, med);
        worstP95 = std::max(worstP95, p95);
    }
    check(passed == nk && nk == 20, "every condition: median <= 0.5 and p95 <= 2.0 (12 stocks + 2 x 4 conditions)",
          fmt("(%.0f/%.0f; worst median %.3f", passed, nk, worstMed) + fmt(", worst p95 %.3f)", worstP95));
    // the metric itself, on Sharma 2005's published pairs
    const double s1 = deltaE2000(50.0, 2.6772, -79.7751, 50.0, 0.0, -82.7485);
    const double s2 = deltaE2000(50.0, 2.5, 0.0, 50.0, 0.0, -2.5);
    const double s3 = deltaE2000(60.2574, -34.0099, 36.2677, 60.4626, -34.1751, 39.4387);
    check(std::fabs(s1 - 2.0425) < 1e-4 && std::fabs(s2 - 4.3065) < 1e-4 && std::fabs(s3 - 1.2644) < 1e-4,
          "dE2000 reproduces Sharma's test pairs", fmt("(%.4f %.4f %.4f)", s1, s2, s3));
}

// ------------------------------------------- S13 input spaces agree
// The tables are DWG; a Rec.709 or ACEScct node reaches them through the
// gamut matrices. The same scene colour must render the same picture from
// every input space (compared back in DWG; dE2000).
static void gateInputSpaces()
{
    printf("S13 the same scene renders the same from every input space\n");
    const int idx = stockIndex("kodak-portra400");
    const float* lut = g_tables[idx].data.data();
    std::vector<float> dwg, in709, inCct, inDi;
    uint32_t seed = 4242u;
    auto urand = [&seed]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) * (1.0f / 16777216.0f); };
    for (int k = 0; k < 200; ++k) {
        // a colour inside Rec.709 (positive there), expressed in DWG linear
        const float level = 0.18f * std::exp2(-5.0f + 8.0f * urand());
        float r709[3] = { level * (0.05f + urand()), level * (0.05f + urand()), level * (0.05f + urand()) };
        float d[3], a[3];
        mul3(kStock709toDWG, r709[0], r709[1], r709[2], d[0], d[1], d[2]);
        mul3(kStockDWGtoAP1, d[0], d[1], d[2], a[0], a[1], a[2]);
        for (int c = 0; c < 3; ++c) {
            dwg.push_back(d[c]);
            in709.push_back(encodeFromLinear(SPEAK_CS_REC709_G24, r709[c]));
            inCct.push_back(acesCctEncode(a[c]));
            inDi.push_back(diEncode(d[c]));
        }
    }
    const std::vector<float> ref = runRow(stockParams(idx, SPEAK_CS_DWG_LINEAR), lut, dwg);
    const std::vector<float> o709 = runRow(stockParams(idx, SPEAK_CS_REC709_G24), lut, in709);
    const std::vector<float> oCct = runRow(stockParams(idx, SPEAK_CS_ACESCCT), lut, inCct);
    const std::vector<float> oDi = runRow(stockParams(idx, SPEAK_CS_DWG_INTERMEDIATE), lut, inDi);
    double w709 = 0.0, wCct = 0.0, wDi = 0.0;
    for (size_t i = 0; i < ref.size(); i += 3) {
        float a[3], b[3], c3[3];
        float l[3] = { decodeToLinear(SPEAK_CS_REC709_G24, o709[i]), decodeToLinear(SPEAK_CS_REC709_G24, o709[i + 1]),
                       decodeToLinear(SPEAK_CS_REC709_G24, o709[i + 2]) };
        mul3(kStock709toDWG, l[0], l[1], l[2], a[0], a[1], a[2]);
        float m[3] = { acesCctDecode(oCct[i]), acesCctDecode(oCct[i + 1]), acesCctDecode(oCct[i + 2]) };
        mul3(kStockAP1toDWG, m[0], m[1], m[2], b[0], b[1], b[2]);
        for (int c = 0; c < 3; ++c) c3[c] = diDecode(oDi[i + c]);
        // a print colour outside Rec.709 is clipped by the Rec.709 encode: skip those
        float t709[3];
        mul3(kStockDWGto709, ref[i], ref[i + 1], ref[i + 2], t709[0], t709[1], t709[2]);
        if (t709[0] >= 0.0f && t709[1] >= 0.0f && t709[2] >= 0.0f) w709 = std::max(w709, deltaE2000DWG(&ref[i], a));
        wCct = std::max(wCct, deltaE2000DWG(&ref[i], b));
        wDi = std::max(wDi, deltaE2000DWG(&ref[i], c3));
    }
    check(w709 < 0.05 && wCct < 0.05 && wDi < 0.05, "Rec.709, ACEScct and DWG/DI nodes match the DWG linear node",
          fmt("(max dE2000 %.4f, %.4f, %.4f)", w709, wCct, wDi));
}

// ------------------------------------------- S14 M3 fields at 0 == M2
// M2 golden Stock LUT configurations (shared verbatim by the generator and test_stock.cpp).
// Indices into speakstock::kStocks: 3 = Vision3 500T, 6 = Portra 400, 10 = Ektachrome E100, 11 = Tri-X 400.
static const int kGoldenStockCount = 7;
static int goldenStockIndex(int k)
{
    static const int idx[kGoldenStockCount] = { 3, 3, 6, 11, 10, 3, 6 };
    return idx[k];
}
static SpeakParams goldenStockParams(int k, const speakstock::Tables& t)
{
    SpeakParams p = {};
    p.inputColorSpace = SPEAK_CS_REC709_G24;
    p.outputMode = SPEAK_OUT_WORKING;
    p.viewMode = SPEAK_VIEW_RESULT;
    p.enableTone = 0; p.enableDye = 1; p.enableSplit = 1; p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 0;
    p.profile = speakcore::stockProfile(SPEAK_STOCK_NEUTRAL);
    p.strength = 1.0f;
    p.frameIndex = 7;
    p.stockMode = SPEAK_STOCKMODE_LUT;
    t.applyTo(p);
    switch (k) {
    case 0: break;                                                        // 500T, plain
    case 1: p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.enableGrain = 1;                        // 500T, every optics module
            p.profile.halAmount = 0.8f; p.profile.halRadius = 2.0f; p.profile.halThresh = 0.4f;
            p.profile.grainAmount = 1.2f; p.profile.grainRough = 0.2f;
            p.profile.bloomAmount = 0.3f; p.profile.bloomVeil = 0.1f;
            p.profile.vignAmount = 0.5f; p.profile.vignField = 30.0f;
            p.profile.weaveAmount = 0.2f; p.stockPush = 0.5f;
            p.profile.printerLights[0] = 2.0f; p.profile.printerLights[2] = -1.0f; p.profile.printerMaster = 0.5f; break;
    case 2: p.inputColorSpace = SPEAK_CS_DWG_INTERMEDIATE; p.strength = 0.8f;   // Portra, scopes, dye + split
            p.scopeHD = 1; p.scopeDensity = 1;
            for (int c = 0; c < 3; ++c) { p.profile.subSat[c] = 0.5f; p.profile.subSatKnee[c] = 2.2f; }
            p.profile.splitShadow[2] = 0.05f; p.profile.splitHigh[0] = -0.04f; break;
    case 3: p.inputColorSpace = SPEAK_CS_ACESCCT; p.outputMode = SPEAK_OUT_BAKE_REC709;   // Tri-X baked, grain
            p.enableGrain = 1; p.profile.grainAmount = 2.0f; p.profile.grainColor = 0.0f; break;
    case 4: p.viewMode = SPEAK_VIEW_SPLIT; p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1;          // E100 split view (weave pinned)
            p.profile.weaveAmount = 0.3f; p.profile.vignAmount = 0.6f; break;
    case 5: p.viewMode = SPEAK_VIEW_GRAIN; p.enableGrain = 1; p.profile.grainAmount = 1.0f; break;
    default: p.viewMode = SPEAK_VIEW_BLOOM; p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile.bloomAmount = 0.5f;
             p.profile.halAmount = 0.6f; p.profile.halThresh = 0.5f; break;
    }
    return p;
}
// Recorded from the M2 build (commit c9e569a) before any M3 change.
static const uint64_t kGoldenM2Stock[kGoldenStockCount] = {
    0x8d185f8f56716d3cull, 0xc8e7a3c2c0e6a895ull, 0xf4c42a4b2125ac90ull,
    0x7c7e75b2cf1bf041ull, 0x7033e05e7e4a0cecull, 0x29f6ce3bbbda0dd3ull,
    0x27b56630f20a8c13ull,
};
static void gateStockM2()
{
    printf("S14 M3 fields at their defaults: Stock LUT mode is bit-identical to M2\n");
    const int W = 64, H = 40;
    std::vector<float> src = goldenFrame(W, H), dst(src.size());
    int same = 0, sameInert = 0;
    for (int k = 0; k < kGoldenStockCount; ++k) {
        const speakstock::Tables& t = g_tables[goldenStockIndex(k)];
        SpeakParams p = goldenStockParams(k, t);
        speakFrame(src.data(), W, H, p, dst.data(), t.data.data());
        if (goldenHash(dst) == kGoldenM2Stock[k]) ++same;
        // the speed control is inert while its amount is 0 (it has no default effect)
        p.flickerSpeed = 3.7f;
        speakFrame(src.data(), W, H, p, dst.data(), t.data.data());
        if (goldenHash(dst) == kGoldenM2Stock[k]) ++sameInert;
    }
    check(same == kGoldenStockCount, "7 M2 Stock LUT configurations reproduce their recorded output hash",
          fmt("(%.0f/7)", same));
    check(sameInert == kGoldenStockCount, "... and Flicker Speed alone changes nothing", fmt("(%.0f/7)", sameInert));
}

// ------------------------------------------- S15 exposure in Stock LUT mode
static void gateStockExposure()
{
    printf("S15 Exposure in Stock LUT mode: +1 stop == scene light x2 (halation included)\n");
    const int idx = stockIndex("kodak-vision3-500t");
    const float* lut = g_tables[idx].data.data();
    const int W = 96, H = 64;
    std::vector<float> src(static_cast<size_t>(W) * H * 4), dbl(src.size()), a(src.size()), b(src.size());
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const float d2 = float((x - 40) * (x - 40) + (y - 32) * (y - 32));
            const float u = float(x) / (W - 1);
            src[i + 0] = d2 < 9.0f ? 8.0f : 0.02f + 0.3f * u;
            src[i + 1] = d2 < 9.0f ? 7.0f : 0.03f + 0.2f * u;
            src[i + 2] = d2 < 9.0f ? 6.0f : 0.05f + 0.1f * (1.0f - u);
            src[i + 3] = 1.0f;
            for (int c = 0; c < 3; ++c) dbl[i + c] = 2.0f * src[i + c];
            dbl[i + 3] = 1.0f;
        }
    SpeakParams p = stockParams(idx, SPEAK_CS_LINEAR);
    p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile.halAmount = 1.0f; p.profile.halRadius = 2.0f; p.profile.halThresh = 0.6f;
    p.enableGrain = 1; p.profile.grainAmount = 1.0f; p.profile.bloomAmount = 0.2f; p.flickerSpeed = 1.0f;
    SpeakParams pe = p; pe.exposure = 1.0f;
    speakFrame(src.data(), W, H, pe, a.data(), lut);
    speakFrame(dbl.data(), W, H, p, b.data(), lut);
    double d = 0.0;
    for (size_t k = 0; k < a.size(); ++k) d = std::max(d, static_cast<double>(std::fabs(a[k] - b[k])));
    check(d < 1e-6, "linear node: exposure +1 == the scene x2 through the stock (halation, grain, bloom on)",
          fmt("(max diff %.2e)", d));
    // Rec.709 node, no spatial modules: per-pixel against the re-encoded x2 input
    SpeakParams q = stockParams(idx, SPEAK_CS_REC709_G24);
    q.flickerSpeed = 1.0f;
    SpeakParams qe = q; qe.exposure = 1.0f;
    std::vector<float> in, in2;
    for (int k = 0; k <= 64; ++k) {
        const float l = 0.45f * k / 64.0f;
        for (int c = 0; c < 3; ++c) {
            in.push_back(encodeFromLinear(SPEAK_CS_REC709_G24, l * (c == 0 ? 1.0f : c == 1 ? 0.8f : 0.6f)));
            in2.push_back(encodeFromLinear(SPEAK_CS_REC709_G24, 2.0f * l * (c == 0 ? 1.0f : c == 1 ? 0.8f : 0.6f)));
        }
    }
    const std::vector<float> o1 = runRow(qe, lut, in), o2 = runRow(q, lut, in2);
    double d2 = 0.0;
    for (size_t k = 0; k < o1.size(); ++k) d2 = std::max(d2, static_cast<double>(std::fabs(o1[k] - o2[k])));
    check(d2 < 2e-5, "Rec.709 node: exposure +1 == input re-encoded at x2 (CST round-trip bound)", fmt("(max diff %.2e)", d2));
}

// ------------------------------------------- S16 Highlight Rebuild through a stock
static void gateStockRebuild()
{
    printf("S16 Highlight Rebuild: a Rec.709 white patch through the stock prints brighter, never clips\n");
    const float white = 1.0f, gray = encodeFromLinear(SPEAK_CS_REC709_G24, 0.18f);
    const float sws[3] = { 0.0f, 2.5f, 4.0f };
    // 500T (2383 print) is the stated target. Portra (Endura paper) is shown
    // for comparison: its print is already near paper white at Rebuild 0, so
    // its white gains less.
    for (const char* id : { "kodak-vision3-500t", "kodak-portra400" }) {
        const bool target = std::strcmp(id, "kodak-vision3-500t") == 0;
        const int idx = stockIndex(id);
        const float* lut = g_tables[idx].data.data();
        float wOut[3], gOut[3], rOut[3][3], mx = 0.0f;
        bool finite = true;
        for (int s = 0; s < 3; ++s) {
            SpeakParams p = stockParams(idx, SPEAK_CS_REC709_G24);
            p.sceneWhite = sws[s];
            std::vector<float> in = { white, white, white, gray, gray, gray };
            // plus a full code-value ramp and saturated primaries for NaN / clip
            for (int k = 0; k <= 255; ++k) { const float v = k / 255.0f; in.push_back(v); in.push_back(v * 0.7f); in.push_back(v * 0.2f); }
            const float prim[6][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 1, 1, 0 }, { 0, 1, 1 }, { 1, 0, 1 } };
            for (auto& c : prim) { in.push_back(c[0]); in.push_back(c[1]); in.push_back(c[2]); }
            const std::vector<float> o = runRow(p, lut, in);
            wOut[s] = o[1]; gOut[s] = o[4];
            const size_t ir = 6 + 256 * 3;   // the pure red primary
            rOut[s][0] = o[ir]; rOut[s][1] = o[ir + 1]; rOut[s][2] = o[ir + 2];
            for (size_t k = 0; k < o.size(); ++k) {
                finite = finite && std::isfinite(o[k]);
                mx = std::max(mx, o[k]);
            }
        }
        printf("    %-20s white out G %.4f / %.4f / %.4f   18%% gray out G %.4f / %.4f / %.4f  (Rebuild 0 / 2.5 / 4), max code %.4f\n",
               id, wOut[0], wOut[1], wOut[2], gOut[0], gOut[1], gOut[2], mx);
        const float gain = target ? 0.05f : 0.0f;
        check(wOut[1] > wOut[0] + gain && wOut[2] > wOut[1],
              (std::string(id) + (target ? ": white prints clearly brighter (+0.05 code) with Rebuild 2.5, more at 4"
                                         : ": white prints brighter with Rebuild 2.5, more at 4")).c_str(),
              fmt("(%.4f -> %.4f -> %.4f)", wOut[0], wOut[1], wOut[2]));
        printf("    %-20s pure red (1,0,0) out RGB %.4f %.4f %.4f / %.4f %.4f %.4f  (Rebuild 0 / 2.5)\n",
               id, rOut[0][0], rOut[0][1], rOut[0][2], rOut[1][0], rOut[1][1], rOut[1][2]);
        check(gOut[0] == gOut[1] && gOut[1] == gOut[2], (std::string(id) + ": 18% gray is unchanged by Rebuild").c_str());
        check(rOut[0][0] == rOut[1][0] && rOut[0][1] == rOut[1][1] && rOut[0][2] == rOut[1][2] &&
              rOut[1][0] == rOut[2][0], (std::string(id) + ": a pure red patch is not expanded (saturated colour does not wash out)").c_str());
        check(finite, (std::string(id) + ": no NaN or Inf anywhere (ramp, primaries, white)").c_str());
        check(mx < 1.0f, (std::string(id) + ": every output below 1.0 (the print shoulder, not a clip)").c_str(),
                  fmt("(max %.4f)", mx));
    }
}

int main(int argc, char** argv)
{
    if (argc > 1) g_root = argv[1];
    gateHalf();
    gateTetra();
    gateSlotWeights();
    const bool loaded = gateLoad();
    gateParametricM1();
    if (loaded) {
        gateIdentity();
        gateHalation();
        gateDirections();
        gateSanity();
        gateKinds();
        gateGranularity();
        gateAccuracy();
        gateInputSpaces();
        gateStockM2();
        gateStockExposure();
        gateStockRebuild();
    } else {
        check(false, "stock gates S6..S12 need the shipped tables (run tools/bake/bake_stocks.py)");
    }
    printf("\n%s (%d failures)\n", g_fail ? "FAILED" : "ALL STOCK GATES GREEN", g_fail);
    return g_fail ? 1 : 0;
}
