// Look preset gate (M4). The presets live in plugin/speak_looks.h, the same
// table the plugin's Look applier writes from and its parameters are defined
// from; speaklook::toParams is the one mapping to SpeakParams both use. This
// suite renders every preset with the CPU reference and the real baked stock
// tables:
//   L1 every value a preset writes is inside its parameter's range, and the
//      Look menu is (leave as set) + 6 presets + Reset (neutral)
//   L2 each preset's stock is the design table's, and Diffusion is on
//      exactly when the preset writes a Softening amount
//   L3 Highlight Rebuild: 2.5 for a Rec.709 input, 0 for scene-referred ones
//   L5 Reset (neutral) is every default, and renders bit-identical to the input
//   L6 per preset: no NaN / Inf on a stress chart; an 18% grey Rec.709 input
//      lands at 0.42..0.48 Rec.709 luma (and an 18% grey LogC3 input baked to
//      Rec.709 too); the render on flat grey is flat (no grain or other
//      noise: the modern film look)
//
// Build: c++ -O2 -std=c++14 -I../plugin test_looks.cpp -o test_looks  (run from test/)

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "speak_core.h"
#include "speak_stock.h"
#include "speak_looks.h"

using namespace speaklook;

static int g_fail = 0;
static void check(bool ok, const char* name, const std::string& detail = "")
{
    printf("  [%s] %s %s\n", ok ? "PASS" : "FAIL", name, detail.c_str());
    if (!ok) ++g_fail;
}

// The design table (docs: M4 Look presets).
struct Expect { const char* label; const char* stockLabel; };
static const Expect kExpect[kPresetCount] = {
    { "35mm Tungsten Night", "Kodak Vision3 500T" },
    { "35mm Daylight",       "Kodak Vision3 250D" },
    { "Portrait Soft",       "Kodak Portra 400" },
    { "Slide Vivid",         "Kodak Ektachrome E100" },
    { "Mono Classic",        "Kodak Tri-X 400" },
    { "Subtle Finish",       "Kodak Portra 160" },
};

static void gateRanges()
{
    printf("L1 values inside the parameter ranges, menu size\n");
    check(kLookOptionCount == 8 && kResetIndex == 7, "L1 Look menu: leave + 6 presets + Reset");
    const int spaces[] = { SPEAK_CS_REC709_G24, SPEAK_CS_DWG_INTERMEDIATE, SPEAK_CS_ARRI_LOGC3 };
    for (int i = 1; i <= kResetIndex; ++i)
        for (int cs : spaces) {
            const LookValues v = presetValues(i, cs);
            std::string bad;
            for (int k = 0; k < kFieldCount; ++k) {
                const double x = getAsDouble(v, kFields[k]);
                if (!(x >= kFields[k].mn && x <= kFields[k].mx)) bad += std::string(kFields[k].id) + " ";
            }
            char what[96];
            snprintf(what, sizeof(what), "L1 option %d (cs %d) inside every range", i, cs);
            check(bad.empty(), what, bad);
        }
}

static void gateCombos()
{
    printf("L2 stock and softening per preset\n");
    for (int i = 0; i < kPresetCount; ++i) {
        const PresetDef& d = kPresets[i];
        const LookValues v = presetValues(i + 1, SPEAK_CS_REC709_G24);
        const bool label = !std::strcmp(d.label, kExpect[i].label);
        const bool stock = v.filmStock > 0 &&
                           !std::strcmp(speakstock::kStocks[v.filmStock - 1].label, kExpect[i].stockLabel);
        const bool diffusion = (v.enableDiffusion == 1) == (d.soften > 0.0) && v.soften == d.soften;
        char what[128];
        snprintf(what, sizeof(what), "L2 %s = %s", kExpect[i].label, kExpect[i].stockLabel);
        check(label && stock, what);
        snprintf(what, sizeof(what), "L2 %s Diffusion on iff Softening %.2f > 0", kExpect[i].label, d.soften);
        check(diffusion, what);
    }
}

static void gateRebuildRule()
{
    printf("L3 Highlight Rebuild follows the input space\n");
    for (int i = 1; i <= kPresetCount; ++i) {
        bool ok = presetValues(i, SPEAK_CS_REC709_G24).highlightRebuild == 2.5;
        for (int cs = 0; cs < SPEAK_CS_COUNT; ++cs)
            if (cs != SPEAK_CS_REC709_G24) ok = ok && presetValues(i, cs).highlightRebuild == 0.0;
        char what[96];
        snprintf(what, sizeof(what), "L3 %s: 2.5 for Rec.709, 0 for scene-referred", kPresets[i - 1].label);
        check(ok, what);
    }
}

// ---------------------------------------------------------------- rendering
static speakstock::Tables g_tabs[speakstock::kStockCount];
static bool g_loaded[speakstock::kStockCount];

static bool render(const LookValues& v, int cs, int out, const std::vector<float>& src, int W, int H,
                   std::vector<float>& dst)
{
    SpeakParams p = {};
    p.inputColorSpace = cs;
    p.outputMode = out;
    p.viewMode = SPEAK_VIEW_RESULT;
    toParams(v, p);
    const float* lut = nullptr;
    if (v.filmStock > 0) {
        const int k = v.filmStock - 1;
        if (!g_loaded[k]) {
            std::string err;
            if (!speakstock::loadStock("..", k, g_tabs[k], err)) {
                check(false, "load stock", err);
                return false;
            }
            g_loaded[k] = true;
        }
        g_tabs[k].applyTo(p);
        lut = g_tabs[k].data.data();
    }
    dst.assign(src.size(), 0.0f);
    speakcore::speakFrame(src.data(), W, H, p, dst.data(), lut);
    return true;
}

static std::vector<float> flat(int W, int H, float v)
{
    std::vector<float> f(static_cast<size_t>(W) * H * 4, v);
    for (size_t i = 3; i < f.size(); i += 4) f[i] = 1.0f;
    return f;
}

// A Rec.709 stress chart: ramps, saturated primaries, near-black, clipped
// white and a few out-of-range values (negative, above 1).
static std::vector<float> stressChart(int W, int H)
{
    std::vector<float> f(static_cast<size_t>(W) * H * 4);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float* q = &f[(static_cast<size_t>(y) * W + x) * 4];
            const float u = static_cast<float>(x) / (W - 1), t = static_cast<float>(y) / (H - 1);
            const int band = static_cast<int>(t * 6.0f);
            if (band == 0)      { q[0] = q[1] = q[2] = u; }
            else if (band == 1) { q[0] = u; q[1] = 0.0f; q[2] = 0.0f; }
            else if (band == 2) { q[0] = 0.0f; q[1] = u; q[2] = 0.0f; }
            else if (band == 3) { q[0] = 0.0f; q[1] = 0.0f; q[2] = u; }
            else if (band == 4) { q[0] = 1.0f; q[1] = 1.0f; q[2] = u < 0.5f ? 1.0f : 1.2f; }
            else                { q[0] = u - 0.05f; q[1] = 0.5f * u; q[2] = 1.0f - u; }
            q[3] = 1.0f;
        }
    return f;
}

struct Patch { double mean, rms; };
// Rec.709 luma (on code values) over the centre 40% of the frame.
static Patch centrePatch(const std::vector<float>& img, int W, int H)
{
    double s = 0.0, s2 = 0.0; long n = 0;
    for (int y = static_cast<int>(H * 0.3); y < static_cast<int>(H * 0.7); ++y)
        for (int x = static_cast<int>(W * 0.3); x < static_cast<int>(W * 0.7); ++x) {
            const float* q = &img[(static_cast<size_t>(y) * W + x) * 4];
            const double l = 0.2126 * q[0] + 0.7152 * q[1] + 0.0722 * q[2];
            s += l; s2 += l * l; ++n;
        }
    const double m = s / n;
    return { m, std::sqrt(std::fmax(0.0, s2 / n - m * m)) };
}

static void gateReset()
{
    printf("L5 Reset (neutral)\n");
    const LookValues r = presetValues(kResetIndex, SPEAK_CS_REC709_G24);
    bool defaults = true;
    for (int k = 0; k < kFieldCount; ++k) defaults = defaults && getAsDouble(r, kFields[k]) == kFields[k].def;
    check(defaults, "L5 Reset writes every look control's default");
    float ct, sh, toe;
    speakcore::stockHandleDefaults(SPEAK_STOCK_NEUTRAL, ct, sh, toe);
    check(static_cast<double>(ct) == field("contrast")->def &&
          std::fabs(sh - field("printShoulder")->def) < 1e-6 && std::fabs(toe - field("toe")->def) < 1e-6,
          "L5 the defaults are the Neutral family's own handles");
    const int W = 96, H = 54;
    const std::vector<float> src = stressChart(W, H);
    std::vector<float> dst;
    const int spaces[] = { SPEAK_CS_REC709_G24, SPEAK_CS_DWG_INTERMEDIATE, SPEAK_CS_ACESCCT,
                           SPEAK_CS_SONY_SLOG3, SPEAK_CS_APPLE_LOG };
    for (int cs : spaces) {
        render(r, cs, SPEAK_OUT_WORKING, src, W, H, dst);
        char what[80];
        snprintf(what, sizeof(what), "L5 Reset renders bit-identical to the input (cs %d)", cs);
        check(std::memcmp(dst.data(), src.data(), src.size() * sizeof(float)) == 0, what);
    }
}

static void gateRenders()
{
    printf("L6 per-preset renders (CPU reference)\n");
    const int W = 480, H = 270;
    const std::vector<float> chart = stressChart(W, H);
    const float grey709 = std::pow(0.18f, 1.0f / 2.4f);
    const std::vector<float> grey = flat(W, H, grey709);
    const std::vector<float> greyLog = flat(W, H, speakcore::encodeFromLinear(SPEAK_CS_ARRI_LOGC3, 0.18f));
    std::vector<float> out;
    for (int i = 0; i < kPresetCount; ++i) {
        const char* name = kPresets[i].label;
        const LookValues v = presetValues(i + 1, SPEAK_CS_REC709_G24);
        render(v, SPEAK_CS_REC709_G24, SPEAK_OUT_WORKING, chart, W, H, out);
        bool finite = true;
        for (float x : out) finite = finite && std::isfinite(x);
        char what[128];
        snprintf(what, sizeof(what), "L6 %s: no NaN / Inf on the stress chart", name);
        check(finite, what);

        render(v, SPEAK_CS_REC709_G24, SPEAK_OUT_WORKING, grey, W, H, out);
        const Patch g = centrePatch(out, W, H);
        snprintf(what, sizeof(what), "L6 %s: 18%% grey -> Rec.709 %.3f (0.42..0.48)", name, g.mean);
        check(g.mean >= 0.42 && g.mean <= 0.48, what);
        snprintf(what, sizeof(what), "L6 %s: flat grey stays flat, RMS %.2e (no grain or noise)", name, g.rms);
        check(g.rms < 1e-6, what);

        const LookValues vl = presetValues(i + 1, SPEAK_CS_ARRI_LOGC3);
        render(vl, SPEAK_CS_ARRI_LOGC3, SPEAK_OUT_BAKE_REC709, greyLog, W, H, out);
        const Patch gl = centrePatch(out, W, H);
        snprintf(what, sizeof(what), "L6 %s: LogC3 18%% grey baked -> Rec.709 %.3f (0.42..0.48)", name, gl.mean);
        check(gl.mean >= 0.42 && gl.mean <= 0.48, what);
    }
}

int main()
{
    printf("Look preset gate\n");
    gateRanges();
    gateCombos();
    gateRebuildRule();
    gateReset();
    gateRenders();
    printf(g_fail ? "LOOK GATES: %d FAILED\n" : "ALL LOOK GATES GREEN (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}
