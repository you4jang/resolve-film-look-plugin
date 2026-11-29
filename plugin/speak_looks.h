// KeeKee Resolver Film Look — the look controls as one table, and the Look
// presets (M4).
//
// LookValues is every control a Look preset writes, in plugin units (the
// slider values the user sees). kFields names each one by its OFX parameter
// id with its default and range, so ONE table serves three readers:
//   * SpeakPlugin.cpp defines the parameters from it (default, range) and
//     reads / writes them through it (gatherParams, the Look applier);
//   * toParams() is the single mapping from those values to the kernels'
//     SpeakParams, used by the plugin AND by test/test_looks.cpp — so a preset
//     rendered by the test is the preset the plugin renders;
//   * test/test_describe.cpp checks the built plugin's defaults and ranges
//     against it.
// Reset (neutral) is neutral(): every field at its default, which is identity
// (Strength 0, every amount 0).
//
// The presets are MODELLED starting points, not measurements of any stock or
// camera. Grain = the Film Gauge's grain amount x the stock's grain
// coefficient (kStockGrain, tools/looks/stock_grain.py). Exposure is the value
// that puts an 18% grey Rec.709 input at ~0.45 Rec.709 out (measured by
// test/test_looks.cpp, which holds it inside 0.42..0.48).
//
// Reference emulations only: the stock names say what the data describes; the
// data is not supplied or endorsed by Kodak, Fujifilm or Ilford.
//
// MIT License.

#ifndef KEEKEE_SPEAK_LOOKS_H
#define KEEKEE_SPEAK_LOOKS_H

#include <cmath>
#include <cstddef>
#include <cstring>

#include "SpeakParams.h"
#include "speak_core.h"
#include "speak_stock.h"

namespace speaklook {

struct LookValues {
    // 1 · Look
    double strength;
    // 2 · Input / Output (the look-side control only; the spaces are the footage's)
    double highlightRebuild;
    // 3 · Stock
    int    filmStock;          // 0 Parametric, k = speakstock::kStocks[k - 1]
    double exposure;
    int    enableTone;
    int    stockPreset;        // SPEAK_STOCK_* (Parametric family)
    double contrast, printShoulder, toe;
    // 4 · Develop / Finish
    double pushPull;
    double printerR, printerG, printerB, printerMaster;
    int    enableDye;
    double subSat, dyeCoupler, dyeKnee;
    int    enableSplit;
    double splitShadowR, splitShadowG, splitShadowB;
    double splitHighR, splitHighG, splitHighB;
    double splitPivot, splitBalance;
    // 5 · Halation
    int    enableHalation;
    double halAmount, halRadius, halThresh;
    // 6 · Grain
    int    enableGrain;
    int    formatPreset;       // SPEAK_FMT_* (an applier; presets leave it at "leave as set")
    double grainAmount, grainSize, grainRough, grainSoft, grainColor;
    // 7 · Diffusion
    int    enableDiffusion;
    double bloomAmount, bloomRadius, bloomVeil, soften;
    // 8 · Optics
    int    enableOptics;
    double vignAmount, vignField, chromaAb;
    // 9 · Temporal
    int    enableTemporal;
    double weaveAmount, weaveSpeed, flickerAmount, flickerSpeed;
};

enum FieldType { kDouble = 0, kBool = 1, kChoice = 2 };

struct Field {
    const char* id;     // the OFX parameter id
    int type;           // FieldType
    size_t off;         // offsetof(LookValues, ...)
    double def, mn, mx; // default and range (choices: option index range)
};

#define SPEAK_LF(name, type, def, mn, mx) { #name, type, offsetof(LookValues, name), def, mn, mx }
// Write order matters for the applier: Stock Family's own applier rewrites
// Contrast / Shoulder / Toe, so it comes before them; Film Gauge's before the
// grain sliders.
static const Field kFields[] = {
    SPEAK_LF(strength,         kDouble, 0.0,  0.0,  1.0),
    SPEAK_LF(highlightRebuild, kDouble, 0.0,  0.0,  5.0),
    SPEAK_LF(filmStock,        kChoice, 0,    0,    speakstock::kStockCount),
    SPEAK_LF(exposure,         kDouble, 0.0, -4.0,  4.0),
    SPEAK_LF(enableTone,       kBool,   1,    0,    1),
    SPEAK_LF(stockPreset,      kChoice, SPEAK_STOCK_NEUTRAL, 0, 3),
    SPEAK_LF(contrast,         kDouble, 1.0,  0.5,  2.0),
    SPEAK_LF(printShoulder,    kDouble, 2.2,  0.5,  8.0),
    SPEAK_LF(toe,              kDouble, 3.5,  0.5,  8.0),
    SPEAK_LF(pushPull,         kDouble, 0.0, -2.0,  2.0),
    SPEAK_LF(printerR,         kDouble, 0.0, -12.0, 12.0),
    SPEAK_LF(printerG,         kDouble, 0.0, -12.0, 12.0),
    SPEAK_LF(printerB,         kDouble, 0.0, -12.0, 12.0),
    SPEAK_LF(printerMaster,    kDouble, 0.0, -12.0, 12.0),
    SPEAK_LF(enableDye,        kBool,   1,    0,    1),
    SPEAK_LF(subSat,           kDouble, 0.0,  0.0,  1.5),
    SPEAK_LF(dyeCoupler,       kDouble, 0.0,  0.0,  1.5),
    SPEAK_LF(dyeKnee,          kDouble, 2.2,  0.0,  4.0),
    SPEAK_LF(enableSplit,      kBool,   1,    0,    1),
    SPEAK_LF(splitShadowR,     kDouble, 0.0, -0.3,  0.3),
    SPEAK_LF(splitShadowG,     kDouble, 0.0, -0.3,  0.3),
    SPEAK_LF(splitShadowB,     kDouble, 0.0, -0.3,  0.3),
    SPEAK_LF(splitHighR,       kDouble, 0.0, -0.3,  0.3),
    SPEAK_LF(splitHighG,       kDouble, 0.0, -0.3,  0.3),
    SPEAK_LF(splitHighB,       kDouble, 0.0, -0.3,  0.3),
    SPEAK_LF(splitPivot,       kDouble, 0.0, -3.0,  3.0),
    SPEAK_LF(splitBalance,     kDouble, 0.5,  0.0,  1.0),
    SPEAK_LF(enableHalation,   kBool,   0,    0,    1),
    SPEAK_LF(halAmount,        kDouble, 0.0,  0.0,  2.0),
    SPEAK_LF(halRadius,        kDouble, 1.0,  0.05, 8.0),
    SPEAK_LF(halThresh,        kDouble, 0.6,  0.0,  8.0),
    SPEAK_LF(enableGrain,      kBool,   0,    0,    1),
    SPEAK_LF(formatPreset,     kChoice, SPEAK_FMT_LEAVE, 0, 6),
    SPEAK_LF(grainAmount,      kDouble, 0.0,  0.0,  4.0),
    SPEAK_LF(grainSize,        kDouble, 0.15, 0.05, 1.5),
    SPEAK_LF(grainRough,       kDouble, 0.0,  0.0,  1.0),
    SPEAK_LF(grainSoft,        kDouble, 0.0,  0.0,  1.0),
    SPEAK_LF(grainColor,       kDouble, 0.3,  0.0,  1.0),
    SPEAK_LF(enableDiffusion,  kBool,   0,    0,    1),
    SPEAK_LF(bloomAmount,      kDouble, 0.0,  0.0,  1.0),
    SPEAK_LF(bloomRadius,      kDouble, 4.0,  0.1,  16.0),
    SPEAK_LF(bloomVeil,        kDouble, 0.10, 0.0,  0.9),
    SPEAK_LF(soften,           kDouble, 0.0,  0.0,  1.0),
    SPEAK_LF(enableOptics,     kBool,   0,    0,    1),
    SPEAK_LF(vignAmount,       kDouble, 0.0,  0.0,  1.0),
    SPEAK_LF(vignField,        kDouble, 27.0, 5.0,  60.0),
    SPEAK_LF(chromaAb,         kDouble, 0.0,  0.0,  1.0),
    SPEAK_LF(enableTemporal,   kBool,   0,    0,    1),
    SPEAK_LF(weaveAmount,      kDouble, 0.0,  0.0,  0.5),
    SPEAK_LF(weaveSpeed,       kDouble, 1.0,  0.1,  4.0),
    SPEAK_LF(flickerAmount,    kDouble, 0.0,  0.0,  0.5),
    SPEAK_LF(flickerSpeed,     kDouble, 1.0,  0.25, 4.0),
};
#undef SPEAK_LF
static const int kFieldCount = static_cast<int>(sizeof(kFields) / sizeof(kFields[0]));

static inline const Field* field(const char* id)
{
    for (int i = 0; i < kFieldCount; ++i)
        if (!std::strcmp(kFields[i].id, id)) return &kFields[i];
    return nullptr;
}
static inline double& dbl(LookValues& v, const Field& f)
{
    return *reinterpret_cast<double*>(reinterpret_cast<char*>(&v) + f.off);
}
static inline int& itg(LookValues& v, const Field& f)
{
    return *reinterpret_cast<int*>(reinterpret_cast<char*>(&v) + f.off);
}
static inline double getAsDouble(const LookValues& v, const Field& f)
{
    LookValues& m = const_cast<LookValues&>(v);
    return f.type == kDouble ? dbl(m, f) : static_cast<double>(itg(m, f));
}

// Reset (neutral): every look control at its default — identity.
static inline LookValues neutral()
{
    LookValues v;
    std::memset(&v, 0, sizeof(v));
    for (int i = 0; i < kFieldCount; ++i) {
        const Field& f = kFields[i];
        if (f.type == kDouble) dbl(v, f) = f.def;
        else itg(v, f) = static_cast<int>(f.def);
    }
    return v;
}

// ---------------------------------------------------------------------------
// Stock grain coefficients (MODELLED, Kodak Vision3 250D = 1.0). Printed by
// tools/looks/stock_grain.py from stocks/<id>/stock.json:
//   r = rms_x1000 when it is on the Vision3 scale (diffuse RMS granularity x
//       1000, green layer at 18% grey, 48 um: the measured Vision3 curves and
//       the ISO-based estimates fitted to them); for the stocks whose published
//       figure uses another convention (Ektachrome E100 at visual density 1.0
//       on the slide, Eterna Vivid 500 and Tri-X 400 as published) the same
//       ISO-based estimate 1.7597 * ISO^0.2414 instead;
//   coef = clamp(sqrt(r / 6.19), 0.6, 1.8).
// ---------------------------------------------------------------------------
struct StockGrain { const char* id; float r; float coef; };
static const StockGrain kStockGrain[speakstock::kStockCount] = {
    { "kodak-vision3-50d",     4.50f, 0.853f },   // measured
    { "kodak-vision3-250d",    6.19f, 1.000f },   // measured (the reference)
    { "kodak-vision3-200t",    6.78f, 1.047f },   // measured
    { "kodak-vision3-500t",    7.97f, 1.135f },   // measured
    { "fuji-eterna-vivid500",  7.89f, 1.129f },   // ISO estimate (published 3.5 is another convention)
    { "kodak-portra160",       5.99f, 0.984f },   // ISO estimate
    { "kodak-portra400",       7.47f, 1.099f },   // ISO estimate
    { "kodak-portra800",       8.84f, 1.195f },   // ISO estimate
    { "kodak-gold200",         6.32f, 1.010f },   // ISO estimate
    { "kodak-ektar100",        5.35f, 0.930f },   // ISO estimate
    { "kodak-ektachrome-e100", 5.35f, 0.930f },   // ISO estimate (published 8.0 is at D 1.0 on the slide)
    { "kodak-trix400",         7.47f, 1.099f },   // ISO estimate (published 17 is another convention)
};
static const float kGrainRefR = 6.19f;          // Kodak Vision3 250D

// The Film Stock choice index of a stock id (0 when unknown — Parametric).
static inline int stockChoice(const char* id)
{
    for (int i = 0; i < speakstock::kStockCount; ++i)
        if (!std::strcmp(speakstock::kStocks[i].id, id)) return i + 1;
    return 0;
}
static inline float stockGrainCoef(const char* id)
{
    for (int i = 0; i < speakstock::kStockCount; ++i)
        if (!std::strcmp(kStockGrain[i].id, id)) return kStockGrain[i].coef;
    return 1.0f;
}

// ---------------------------------------------------------------------------
// The Look presets. Choice index 0 is "(leave as set)", 1..kPresetCount the
// presets below, kPresetCount + 1 "Reset (neutral)".
// ---------------------------------------------------------------------------
#define SPEAK_LOOK_LEAVE 0

struct PresetDef {
    const char* label;
    const char* stock;      // speakstock::kStocks id
    int gauge;              // SPEAK_FMT_*: grain size, roughness, halation radius, grain amount base
    double strength, exposure, pushPull;
    double subSat;          // > 0 turns Subtractive Color on
    double halAmount, halThresh;
    double grainSoft, grainColor, grainRoughAdd;
    double bloomAmount, bloomRadius, bloomVeil, soften;
    double vignAmount, vignField, chromaAb;
    double weaveAmount, flickerAmount;
};

// Restrained on purpose (the film-look guide: saturation and contrast down,
// grain always, halation / bloom / chromatic aberration / flicker weak, no
// sharpening, a little softening). Exposure is the measured 18% grey
// calibration (see the header).
static const int kPresetCount = 8;
static const PresetDef kPresets[kPresetCount] = {
    // label                  stock                    gauge            str   exp    push
    //   sat   hal   thr   gSoft gCol  gRough  bloom bRad  veil  soft   vign  field  ca     weave  flick
    { "35mm Tungsten Night",  "kodak-vision3-500t",    SPEAK_FMT_S35,   1.0,  0.26, -0.30,
        0.0,  0.60, 0.60, 0.0,  0.30, 0.00,   0.12, 4.0,  0.10, 0.25,  0.25, 27.0,  0.00,  0.000, 0.000 },
    { "35mm Daylight",        "kodak-vision3-250d",    SPEAK_FMT_S35,   1.0,  0.25, -0.20,
        0.0,  0.30, 0.60, 0.0,  0.30, 0.00,   0.08, 4.0,  0.10, 0.25,  0.15, 27.0,  0.00,  0.000, 0.000 },
    { "16mm Documentary",     "kodak-vision3-250d",    SPEAK_FMT_16MM,  1.0,  0.25, -0.20,
        0.0,  0.35, 0.60, 0.0,  0.35, 0.00,   0.06, 4.0,  0.10, 0.35,  0.30, 27.0,  0.00,  0.030, 0.000 },
    { "Super 8 Home Movie",   "kodak-gold200",         SPEAK_FMT_S8,    0.75, -0.37, -0.60,
        0.0,  0.30, 0.60, 0.0,  0.30, 0.00,   0.15, 6.0,  0.12, 0.50,  0.35, 35.0,  0.40,  0.120, 0.040 },
    { "Portrait Soft",        "kodak-portra400",       SPEAK_FMT_S35,   0.75, -0.41, -1.00,
        0.0,  0.25, 0.60, 0.2,  0.25, 0.00,   0.20, 5.0,  0.15, 0.50,  0.15, 27.0,  0.00,  0.000, 0.000 },
    { "Slide Vivid",          "kodak-ektachrome-e100", SPEAK_FMT_S35,   1.0,  0.37,  0.30,
        0.0,  0.15, 0.80, 0.2,  0.25, 0.00,   0.05, 4.0,  0.10, 0.15,  0.10, 27.0,  0.00,  0.000, 0.000 },
    { "Mono Classic",         "kodak-trix400",         SPEAK_FMT_S35,   1.0, -0.48, -0.80,
        0.0,  0.15, 0.80, 0.0,  0.00, 0.20,   0.08, 4.0,  0.10, 0.25,  0.30, 27.0,  0.00,  0.000, 0.000 },
    { "Subtle Finish",        "kodak-portra160",       SPEAK_FMT_65MM,  0.6, -0.51,  0.00,
        0.0,  0.15, 0.80, 0.0,  0.25, 0.00,   0.05, 4.0,  0.10, 0.20,  0.10, 27.0,  0.00,  0.000, 0.000 },
};
static const int kResetIndex = kPresetCount + 1;   // the "Reset (neutral)" option
static const int kLookOptionCount = kPresetCount + 2;

// Highlight Rebuild a preset writes for the node's input: display-referred
// Rec.709 has no highlights above white to give the stock, so it is rebuilt;
// scene-referred inputs (camera log, DWG, ACEScct, linear) already carry them.
static const double kPresetRebuildRec709 = 2.5;
static inline double presetRebuild(int inputColorSpace)
{
    return inputColorSpace == SPEAK_CS_REC709_G24 ? kPresetRebuildRec709 : 0.0;
}

// The values Look option `choice` writes, for a node whose input is
// `inputColorSpace`. Options outside 1..kResetIndex (and "leave as set")
// return neutral() — the caller does not apply those.
static inline LookValues presetValues(int choice, int inputColorSpace)
{
    LookValues v = neutral();
    if (choice < 1 || choice > kPresetCount) return v;
    const PresetDef& d = kPresets[choice - 1];
    float gs = 0.0f, hr = 0.0f, ga = 0.0f, gr = 0.0f;
    speakcore::formatDefaults(d.gauge, gs, hr, ga, gr);
    v.strength = d.strength;
    v.highlightRebuild = presetRebuild(inputColorSpace);
    v.filmStock = stockChoice(d.stock);
    v.exposure = d.exposure;
    v.pushPull = d.pushPull;
    v.enableDye = 1;
    v.subSat = d.subSat;
    v.enableSplit = 1;
    v.enableHalation = d.halAmount > 0.0 ? 1 : 0;
    v.halAmount = d.halAmount;
    v.halRadius = static_cast<double>(hr);
    v.halThresh = d.halThresh;
    v.enableGrain = 1;
    v.formatPreset = SPEAK_FMT_LEAVE;
    v.grainAmount = static_cast<double>(ga * stockGrainCoef(d.stock));
    v.grainSize = static_cast<double>(gs);
    v.grainRough = static_cast<double>(gr) + d.grainRoughAdd;
    v.grainSoft = d.grainSoft;
    v.grainColor = d.grainColor;
    v.enableDiffusion = (d.bloomAmount > 0.0 || d.soften > 0.0) ? 1 : 0;
    v.bloomAmount = d.bloomAmount;
    v.bloomRadius = d.bloomRadius;
    v.bloomVeil = d.bloomVeil;
    v.soften = d.soften;
    v.enableOptics = (d.vignAmount > 0.0 || d.chromaAb > 0.0) ? 1 : 0;
    v.vignAmount = d.vignAmount;
    v.vignField = d.vignField;
    v.chromaAb = d.chromaAb;
    v.enableTemporal = (d.weaveAmount > 0.0 || d.flickerAmount > 0.0) ? 1 : 0;
    v.weaveAmount = d.weaveAmount;
    v.flickerAmount = d.flickerAmount;
    return v;
}

// ---------------------------------------------------------------------------
// The look values -> the kernels' SpeakParams (the look side only: the input
// and output spaces, views, scopes, the matte and the status strip are set by
// the caller). The stock table geometry is filled once the tables are loaded.
// ---------------------------------------------------------------------------
static inline void toParams(const LookValues& v, SpeakParams& p)
{
    p.strength       = static_cast<float>(v.strength);
    p.enableTone     = v.enableTone ? 1 : 0;
    p.enableDye      = v.enableDye ? 1 : 0;
    p.enableSplit    = v.enableSplit ? 1 : 0;
    p.enableHalation = v.enableHalation ? 1 : 0;
    p.enableGrain    = v.enableGrain ? 1 : 0;
    p.enableDiffusion = v.enableDiffusion ? 1 : 0;
    p.enableOptics   = v.enableOptics ? 1 : 0;
    p.enableTemporal = v.enableTemporal ? 1 : 0;

    // The tone spine: the selected stock family's base with the macro handles
    // on top. Every preset emits this SAME struct and hits ONE kernel path.
    SpeakProfile prof = speakcore::stockProfile(v.stockPreset);
    const float contrast = static_cast<float>(v.contrast);
    const float shoulder = static_cast<float>(v.printShoulder);
    const float toe      = static_cast<float>(v.toe);
    for (int c = 0; c < 3; ++c) {
        prof.prnGamma[c]   *= contrast;
        prof.prnShoulder[c] = shoulder;
        prof.prnToe[c]      = toe;
    }
    prof.printerLights[0] = static_cast<float>(v.printerR);
    prof.printerLights[1] = static_cast<float>(v.printerG);
    prof.printerLights[2] = static_cast<float>(v.printerB);
    prof.printerMaster    = static_cast<float>(v.printerMaster);

    // Subtractive colour: one knob drives the per-dye saturation, one scales
    // the shared dye cross-absorption pattern.
    const float sat  = static_cast<float>(v.subSat);
    const float knee = static_cast<float>(v.dyeKnee);
    for (int c = 0; c < 3; ++c) { prof.subSat[c] = sat; prof.subSatKnee[c] = knee; }
    speakcore::setDyeCoupler(prof, static_cast<float>(v.dyeCoupler));

    prof.splitShadow[0] = static_cast<float>(v.splitShadowR);
    prof.splitShadow[1] = static_cast<float>(v.splitShadowG);
    prof.splitShadow[2] = static_cast<float>(v.splitShadowB);
    prof.splitHigh[0]   = static_cast<float>(v.splitHighR);
    prof.splitHigh[1]   = static_cast<float>(v.splitHighG);
    prof.splitHigh[2]   = static_cast<float>(v.splitHighB);
    prof.splitPivot     = static_cast<float>(v.splitPivot);
    prof.splitBalance   = static_cast<float>(v.splitBalance);

    prof.halAmount = static_cast<float>(v.halAmount);
    prof.halRadius = static_cast<float>(v.halRadius);
    prof.halThresh = static_cast<float>(v.halThresh);

    prof.grainAmount = static_cast<float>(v.grainAmount);
    prof.grainSize   = static_cast<float>(v.grainSize);
    prof.grainRough  = static_cast<float>(v.grainRough);
    prof.grainSoft   = static_cast<float>(v.grainSoft);
    prof.grainColor  = static_cast<float>(v.grainColor);

    prof.bloomAmount = static_cast<float>(v.bloomAmount);
    prof.bloomRadius = static_cast<float>(v.bloomRadius);
    prof.bloomVeil   = static_cast<float>(v.bloomVeil);
    prof.vignAmount  = static_cast<float>(v.vignAmount);
    prof.vignField   = static_cast<float>(v.vignField);
    prof.weaveAmount = static_cast<float>(v.weaveAmount);
    prof.weaveSpeed  = static_cast<float>(v.weaveSpeed);

    p.exposure      = static_cast<float>(v.exposure);
    p.sceneWhite    = static_cast<float>(v.highlightRebuild);
    p.flickerAmount = static_cast<float>(v.flickerAmount);
    p.flickerSpeed  = static_cast<float>(v.flickerSpeed);
    p.soften        = static_cast<float>(v.soften);
    p.chromaAb      = static_cast<float>(v.chromaAb);

    // Film Stock: 0 is Parametric (stockMode 0); k > 0 selects kStocks[k - 1].
    // A slide has no print stage (no printer lights); black and white reads
    // Master only (Fixer's B&W print is one channel).
    p.stockMode = SPEAK_STOCKMODE_PARAMETRIC;
    p.stockPush = 0.0f;
    if (v.filmStock > 0 && v.filmStock <= speakstock::kStockCount) {
        p.stockMode = SPEAK_STOCKMODE_LUT;
        p.stockPush = static_cast<float>(v.pushPull);
        const int kind = speakstock::kStocks[v.filmStock - 1].kind;
        if (kind != speakstock::kKindNegative) {
            prof.printerLights[0] = prof.printerLights[1] = prof.printerLights[2] = 0.0f;
            if (kind == speakstock::kKindReversal) prof.printerMaster = 0.0f;
        }
    }
    p.profile = prof;
}

} // namespace speaklook

#endif // KEEKEE_SPEAK_LOOKS_H
