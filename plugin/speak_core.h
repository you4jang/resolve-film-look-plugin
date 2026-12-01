// Speak — film-reconstruction core (the CPU reference and single source of
// truth for the algorithm). The two GPU kernels (SpeakMetalKernel.mm,
// SpeakOpenCLKernel.cpp) are line-by-line ports of this
// file; ANY change to the math must be applied to all three and verified with
// test/test_speak_metal (parity ~2e-5 mean). Keep constants, curve formulas
// and loop order textually parallel — same discipline as Hush's nr_core.h.
//
// Phase 1 — the density spine:
//   color-manage in  ->  Log-Exposure Spine (log2, 18% gray = 0)
//                    ->  per-channel Negative H&D characteristic curves
//                    ->  Printer Lights (per-channel logE offset, in the gap)
//                    ->  per-channel Print H&D characteristic curves
//                    ->  positive transmittance  ->  color-manage out
//   + a live, deterministic H&D curve scope rendered INTO the image.
//
// Every look is gated behind `strength`: at strength 0 the node is a bit-exact
// pass-through (identity), and for a gray-balanced profile a neutral input maps
// to a neutral output exactly, by construction (see processPixel).
//
// MIT License.

#ifndef OPENNR_SPEAK_CORE_H
#define OPENNR_SPEAK_CORE_H

#include <cmath>
#include <cstdint>
#include <vector>

#include "SpeakParams.h"

namespace speakcore {

// ---------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------
static const float kLog10_2    = 0.301029996f; // log10(2): stops -> log10 exposure
static const float k18Gray     = 0.18f;        // scene-linear middle gray datum
static const float kPrinterPt  = 0.025f;       // 1 printer point = 0.025 log10 E
static const float kLinTiny    = 1e-8f;        // floor before log2 (avoids -inf)
static const float kKneeMin    = 0.05f;        // min toe/shoulder sharpness

// DaVinci Intermediate transfer (verified against the colour-science reference
// and Blackmagic's DWG/DI white paper). Encode/decode are exact inverses, so
// the working round-trip is lossless by construction.
static const float kDI_A       = 0.0075f;
static const float kDI_B       = 7.0f;
static const float kDI_C       = 0.07329248f;
static const float kDI_M       = 10.44426855f;
static const float kDI_LIN_CUT = 0.00262409f;
static const float kDI_LOG_CUT = 0.02740668f;

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static inline float pow10f(float x) { return std::exp2(x * 3.32192809f); } // 10^x via exp2

// Numerically stable softplus: log(1 + e^z) = max(z,0) + log(1 + e^-|z|).
// Written with primitives every backend has (no log1p) so the four ports are
// textually identical. Monotone increasing, C-infinity; the H&D building block.
static inline float softplusf(float z)
{
    const float az = z < 0.0f ? -z : z;
    return (z > 0.0f ? z : 0.0f) + std::log(1.0f + std::exp(-az));
}

// ---------------------------------------------------------------------------
// Color management — per-channel transfer only (gamut is preserved: the tone
// spine operates per channel, so no gamut matrix is needed here). The declared
// working space is DaVinci Wide Gamut / Intermediate.
// ---------------------------------------------------------------------------
static inline float diDecode(float v)   // DI -> scene-linear
{
    return (v <= kDI_LOG_CUT) ? (v / kDI_M)
                              : (std::exp2(v / kDI_C - kDI_B) - kDI_A);
}
static inline float diEncode(float L)   // scene-linear -> DI
{
    return (L <= kDI_LIN_CUT) ? (L * kDI_M)
                              : ((std::log2(L + kDI_A) + kDI_B) * kDI_C);
}

// ACEScct (used only when the user declares an ACES timeline).
static inline float acesCctDecode(float v)
{
    if (v <= 0.155251141552511f) return (v - 0.0729055341958355f) / 10.5402377416545f;
    return std::exp2(v * 17.52f - 9.72f);
}
static inline float acesCctEncode(float L)
{
    if (L <= 0.0078125f) return 10.5402377416545f * L + 0.0729055341958355f;
    return (std::log2(L) + 9.72f) / 17.52f;
}

// ---------------------------------------------------------------------------
// CAMERA LOG INPUTS (M4). Each is the manufacturer's published transfer
// function with its own gamut (the gamut tables are under "Gamut colorimetry"
// below). Scene linear is the camera's own: 18% grey = 0.18. Every constant is
// the published one; test/test_colorspace.cpp holds encode, decode, the 18%
// grey code value and the gamut conversions against colour-science
// (tools/colorspace/make_colorspace_fixture.py).
//   ARRI LogC3, EI 800 (ARRI "ALEXA Log C Curve" white paper, SUP 3.x, linear
//     scene exposure factor): t = c log10(a x + b) + d above cut, e x + f below.
//   ARRI LogC4 (ARRI "LogC4 Logarithmic Color Space" specification).
//   Sony S-Log3 (Sony "Technical Summary for S-Gamut3.Cine/S-Log3"), full-range
//     normalised code values (0.18 -> 420/1023).
//   Apple Log (Apple "Apple Log Profile" white paper): a quadratic toe from R0
//     to Rt, log2 above. Values below R0 encode to 0 (the curve's own floor),
//     so the decode of 0 is R0, not the value that went in.
//   Blackmagic Film Generation 5 (Blackmagic "Generation 5 Color Science" white
//     paper): linear below 0.005, natural log above.
// ---------------------------------------------------------------------------
static const float kLC3_CUT = 0.010591f, kLC3_A = 5.555556f, kLC3_B = 0.052272f;
static const float kLC3_C = 0.247190f, kLC3_D = 0.385537f, kLC3_E = 5.367655f, kLC3_F = 0.092809f;
static const float kLC4_A = 2231.82630907f, kLC4_B = 0.90713587f, kLC4_C = 0.09286413f;
static const float kLC4_S = 0.11359721f, kLC4_T = -0.01805700f;
static const float kSL3_CUT = 0.01125f, kSL3_CODE_CUT = 0.16736099f;   // 171.2102946929 / 1023
static const float kAPL_R0 = -0.05641088f, kAPL_RT = 0.01f, kAPL_SIGMA = 47.28711236f;
static const float kAPL_BETA = 0.00964052f, kAPL_GAMMA = 0.08550479f, kAPL_DELTA = 0.69336945f;
static const float kAPL_PT = 0.20855532f;                              // sigma (Rt - R0)^2
static const float kBMD_A = 0.08692876f, kBMD_B = 0.00549407f, kBMD_C = 0.53001334f;
static const float kBMD_D = 8.28360593f, kBMD_E = 0.09246575f, kBMD_LIN_CUT = 0.005f;
static const float kBMD_LOG_CUT = 0.13388378f;                         // D * LIN_CUT + E

static inline float logC3Decode(float v)
{
    if (v > kLC3_E * kLC3_CUT + kLC3_F) return (pow10f((v - kLC3_D) / kLC3_C) - kLC3_B) / kLC3_A;
    return (v - kLC3_F) / kLC3_E;
}
static inline float logC3Encode(float L)
{
    if (L > kLC3_CUT) return kLC3_C * std::log10(kLC3_A * L + kLC3_B) + kLC3_D;
    return kLC3_E * L + kLC3_F;
}
static inline float logC4Decode(float v)
{
    if (v >= 0.0f) return (std::exp2(14.0f * (v - kLC4_C) / kLC4_B + 6.0f) - 64.0f) / kLC4_A;
    return v * kLC4_S + kLC4_T;
}
static inline float logC4Encode(float L)
{
    if (L >= kLC4_T) return (std::log2(kLC4_A * L + 64.0f) - 6.0f) / 14.0f * kLC4_B + kLC4_C;
    return (L - kLC4_T) / kLC4_S;
}
static inline float sLog3Decode(float v)
{
    if (v >= kSL3_CODE_CUT) return pow10f((v * 1023.0f - 420.0f) / 261.5f) * 0.19f - 0.01f;
    return (v * 1023.0f - 95.0f) * kSL3_CUT / (171.2102946929f - 95.0f);
}
static inline float sLog3Encode(float L)
{
    if (L >= kSL3_CUT) return (420.0f + std::log10((L + 0.01f) / 0.19f) * 261.5f) / 1023.0f;
    return (L * (171.2102946929f - 95.0f) / kSL3_CUT + 95.0f) / 1023.0f;
}
static inline float appleLogDecode(float v)
{
    if (v >= kAPL_PT) return std::exp2((v - kAPL_DELTA) / kAPL_GAMMA) - kAPL_BETA;
    if (v >= 0.0f) return std::sqrt(v / kAPL_SIGMA) + kAPL_R0;
    return kAPL_R0;
}
static inline float appleLogEncode(float L)
{
    if (L >= kAPL_RT) return kAPL_GAMMA * std::log2(L + kAPL_BETA) + kAPL_DELTA;
    if (L > kAPL_R0) return kAPL_SIGMA * (L - kAPL_R0) * (L - kAPL_R0);
    return 0.0f;
}
static inline float bmdGen5Decode(float v)
{
    if (v < kBMD_LOG_CUT) return (v - kBMD_E) / kBMD_D;
    return std::exp((v - kBMD_C) / kBMD_A) - kBMD_B;
}
static inline float bmdGen5Encode(float L)
{
    if (L < kBMD_LIN_CUT) return kBMD_D * L + kBMD_E;
    return kBMD_A * std::log(L + kBMD_B) + kBMD_C;
}

static inline float decodeToLinear(int cs, float v)
{
    switch (cs) {
        case SPEAK_CS_DWG_INTERMEDIATE: return diDecode(v);
        case SPEAK_CS_REC709_G24:       return v <= 0.0f ? 0.0f : std::pow(v, 2.4f);
        case SPEAK_CS_ACESCCT:          return acesCctDecode(v);
        case SPEAK_CS_ARRI_LOGC3:       return logC3Decode(v);
        case SPEAK_CS_ARRI_LOGC4:       return logC4Decode(v);
        case SPEAK_CS_SONY_SLOG3:       return sLog3Decode(v);
        case SPEAK_CS_APPLE_LOG:        return appleLogDecode(v);
        case SPEAK_CS_BMD_FILM_GEN5:    return bmdGen5Decode(v);
        case SPEAK_CS_DWG_LINEAR:
        case SPEAK_CS_LINEAR:
        default:                        return v;
    }
}
static inline float encodeFromLinear(int cs, float L)
{
    switch (cs) {
        case SPEAK_CS_DWG_INTERMEDIATE: return diEncode(L);
        case SPEAK_CS_REC709_G24:       return L <= 0.0f ? 0.0f : std::pow(L, 1.0f / 2.4f);
        case SPEAK_CS_ACESCCT:          return acesCctEncode(L);
        case SPEAK_CS_ARRI_LOGC3:       return logC3Encode(L);
        case SPEAK_CS_ARRI_LOGC4:       return logC4Encode(L);
        case SPEAK_CS_SONY_SLOG3:       return sLog3Encode(L);
        case SPEAK_CS_APPLE_LOG:        return appleLogEncode(L);
        case SPEAK_CS_BMD_FILM_GEN5:    return bmdGen5Encode(L);
        case SPEAK_CS_DWG_LINEAR:
        case SPEAK_CS_LINEAR:
        default:                        return L;
    }
}

// ---------------------------------------------------------------------------
// Gamut colorimetry (for the Bake-to-Rec.709 output mode). DaVinci Wide Gamut
// -> CIE XYZ (D65) is the published white-paper / colour-science matrix; XYZ ->
// linear Rec.709 is the standard D65 matrix. Both share D65 so a neutral maps
// to a neutral (the tiny residual is the published matrix's own rounding). The
// inverse matrices used by the round-trip CST gate live in the test.
// ---------------------------------------------------------------------------
static const float kDWG_to_XYZ[9] = {
    0.70062239f, 0.14877482f, 0.10105872f,
    0.27411851f, 0.87363190f,-0.14775041f,
   -0.09896291f,-0.13789533f, 1.32591599f };
static const float kXYZ_to_Rec709[9] = {
    3.24045420f,-1.53713850f,-0.49853140f,
   -0.96926600f, 1.87601080f, 0.04155600f,
    0.05564340f,-0.20402590f, 1.05722520f };

static inline void mul3(const float* m, float r, float g, float b,
                        float& oR, float& oG, float& oB)
{
    oR = m[0] * r + m[1] * g + m[2] * b;
    oG = m[3] * r + m[4] * g + m[5] * b;
    oB = m[6] * r + m[7] * g + m[8] * b;
}

// Working-space linear RGB -> linear Rec.709. Bake targets the DaVinci Wide
// Gamut working space (the documented use); Rec.709 in is a gamut-identity, and
// other declared spaces get a transfer-only bake (gamut left as-is) — stated in
// the UI hint so the mode never claims a conversion it does not perform.
// Camera gamuts (M4), one 3x3 per SPEAK_CS_* from SPEAK_CS_CAMERA_FIRST, in
// order: ARRI Wide Gamut 3, ARRI Wide Gamut 4, S-Gamut3.Cine, Rec.2020 (Apple
// Log), Blackmagic Wide Gamut Gen 5. colour-science matrix_RGB_to_RGB with
// Bradford adaptation, exactly as Fixer's spaces._matrix (all are D65 apart
// from Blackmagic's 0.3127170, 0.3290312 white, which is adapted). Printed by
// tools/colorspace/make_colorspace_fixture.py --matrices.
//   kCamToDWG  camera linear -> DaVinci Wide Gamut linear (Film Stock tables)
//   kDWGtoCam  its inverse (the stock's print back to the camera gamut)
//   kCamTo709  camera linear -> linear Rec.709 (Bake to Rec.709)
//   kCamLumaY  the gamut's RGB -> CIE Y row (Highlight Rebuild's level)
static const float kCamToDWG[45] = {
    0.88505905f, 0.103593958f, 0.0113470662f,
    0.0692266742f, 0.919431439f, 0.0113418968f,
    0.0753683169f, 0.0527961481f, 0.871835729f,
    0.99739594f, -0.0231650148f, 0.025769075f,
    -0.00918308127f, 0.917632035f, 0.0915510467f,
    0.073487992f, 0.0937047984f, 0.83280721f,
    0.852787225f, 0.132475794f, 0.0147369805f,
    -0.0149811886f, 0.98702901f, 0.0279521785f,
    0.0379078486f, 0.0916788748f, 0.870413277f,
    0.892112121f, 0.0243691759f, 0.0835187032f,
    0.0326166018f, 0.786137517f, 0.181245881f,
    0.0699770512f, 0.104749492f, 0.825273457f,
    0.84879563f, 0.112622316f, 0.0385820539f,
    0.0482317041f, 0.924458288f, 0.0273100077f,
    0.0461585154f, 0.0392036339f, 0.914637851f };
static const float kDWGtoCam[45] = {
    1.1409883f, -0.127799585f, -0.0131886529f,
    -0.0847550054f, 1.0979349f, -0.0131804914f,
    -0.0935040389f, -0.055440222f, 1.14894293f,
    1.00540286f, 0.0288817323f, -0.0342845909f,
    0.0191274485f, 1.10268308f, -0.121810529f,
    -0.0908702158f, -0.126618928f, 1.21748914f,
    1.17054833f, -0.155730854f, -0.01481748f,
    0.0192678351f, 1.01360911f, -0.0328769487f,
    -0.0530086381f, -0.0999790833f, 1.15298772f,
    1.13030218f, -0.0203928523f, -0.109909329f,
    -0.0255470571f, 1.31084932f, -0.28530226f,
    -0.0925986068f, -0.164653022f, 1.25725163f,
    1.18875351f, -0.142874539f, -0.0458789753f,
    -0.060324881f, 1.09033636f, -0.0300114812f,
    -0.0574064836f, -0.0395241361f, 1.09693062f };
static const float kCamTo709[45] = {
    1.61752447f, -0.53728621f, -0.0802381471f,
    -0.0705727069f, 1.33461286f, -0.264040208f,
    -0.0211020469f, -0.22695361f, 1.24805592f,
    1.89312344f, -0.780881504f, -0.112241939f,
    -0.205700358f, 1.34025749f, -0.134557131f,
    -0.0127057429f, -0.152184876f, 1.16489062f,
    1.62694741f, -0.540138539f, -0.0868088707f,
    -0.178515527f, 1.41794093f, -0.2394254f,
    -0.044436115f, -0.195919966f, 1.24035608f,
    1.660491f, -0.587641139f, -0.0728498633f,
    -0.124550475f, 1.1328999f, -0.0083494226f,
    -0.0181507634f, -0.100578898f, 1.11872966f,
    1.56841497f, -0.522680215f, -0.0457347537f,
    -0.0863591234f, 1.34492235f, -0.25856323f,
    -0.0520477815f, -0.249173129f, 1.30122091f };
static const float kCamLumaY[15] = {
    0.291954f, 0.823841f, -0.115795f,
    0.254524176f, 0.781477733f, -0.0360019091f,
    0.21507582f, 0.885068502f, -0.100144322f,
    0.262700212f, 0.677998072f, 0.0593017165f,
    0.267989407f, 0.832730879f, -0.100720286f };

static inline void gamutToRec709Lin(int cs, float r, float g, float b,
                                    float& oR, float& oG, float& oB)
{
    if (cs == SPEAK_CS_DWG_INTERMEDIATE || cs == SPEAK_CS_DWG_LINEAR) {
        float X, Y, Z;
        mul3(kDWG_to_XYZ, r, g, b, X, Y, Z);
        mul3(kXYZ_to_Rec709, X, Y, Z, oR, oG, oB);
    } else if (cs >= SPEAK_CS_CAMERA_FIRST) {
        mul3(kCamTo709 + 9 * (cs - SPEAK_CS_CAMERA_FIRST), r, g, b, oR, oG, oB);
    } else {
        oR = r; oG = g; oB = b;
    }
}

// CIE L*a*b* (D65) — the perceptual metric the Phase-2 control arm scores in.
// Used by the Macbeth gate and (later) the subtractive-sat vector scope.
static inline float labF(float t)
{
    const float d = 6.0f / 29.0f;
    return (t > d * d * d) ? std::cbrt(t) : (t / (3.0f * d * d) + 4.0f / 29.0f);
}
static inline void xyzToLab(float X, float Y, float Z, float& L, float& a, float& b)
{
    const float Xn = 0.95047f, Yn = 1.0f, Zn = 1.08883f;
    const float fx = labF(X / Xn), fy = labF(Y / Yn), fz = labF(Z / Zn);
    L = 116.0f * fy - 16.0f;
    a = 500.0f * (fx - fy);
    b = 200.0f * (fy - fz);
}
static inline void dwgLinToLab(float r, float g, float b, float& L, float& aa, float& bb)
{
    float X, Y, Z;
    mul3(kDWG_to_XYZ, r, g, b, X, Y, Z);
    xyzToLab(X, Y, Z, L, aa, bb);
}

// ---------------------------------------------------------------------------
// The closed-form Hurter-Driffield characteristic curve  D(logH).
//
// Two stable softplus segments give independently tunable toe and shoulder
// while staying strictly monotone increasing for all inputs:
//   d1 = Dmin + (gamma/toe) * softplus( toe * (logH - speed) )   -- toe -> straight
//   D  = Dmax - (1/shoulder) * softplus( shoulder * (Dmax - d1) ) -- straight -> shoulder
// As toe,shoulder -> large this approaches a hard-clipped straight line of
// slope gamma between Dmin and Dmax; as they shrink the knees lengthen. The
// params ARE the plotted curve — no LUT, no interpolation drift.
// ---------------------------------------------------------------------------
static inline float hdCurve(float logH, float Dmin, float Dmax, float gamma,
                            float toe, float shoulder, float speed)
{
    const float t = toe      < kKneeMin ? kKneeMin : toe;
    const float s = shoulder < kKneeMin ? kKneeMin : shoulder;
    const float d1 = Dmin + (gamma / t) * softplusf(t * (logH - speed));
    return Dmax - (1.0f / s) * softplusf(s * (Dmax - d1));
}

// The full negative -> printer-light -> print cascade for one channel, in
// density. `stops` is the scene log2-exposure relative to 18% gray (the
// canonical Log-Exposure Spine datum). Returns the PRINT density D_prn.
static inline float chainDensity(float stops, int ch, const SpeakProfile& p)
{
    const float logH = stops * kLog10_2;
    // Negative characteristic curve.
    const float Dneg = hdCurve(logH, p.negDmin[ch], p.negDmax[ch], p.negGamma[ch],
                               p.negToe[ch], p.negShoulder[ch], p.negSpeed[ch]);
    // Print exposure = light through the negative (transmittance 10^-Dneg, i.e.
    // log10 exposure -Dneg) plus the printer-light timing offset, in the gap.
    const float printerOff = (p.printerMaster + p.printerLights[ch]) * kPrinterPt;
    const float logHprn = -Dneg + printerOff;
    // Print characteristic curve.
    return hdCurve(logHprn, p.prnDmin[ch], p.prnDmax[ch], p.prnGamma[ch],
                   p.prnToe[ch], p.prnShoulder[ch], p.prnSpeed[ch]);
}

// One channel of the density spine: scene-linear in -> scene-linear out.
// The positive is pivoted at 18% gray so the reference gray maps to itself
// (each channel divides out its own gray-reference density) — this is what
// makes a gray-balanced profile neutral-preserving by construction.
static inline float toneChannel(float lin, int ch, const SpeakProfile& p)
{
    const float stops = std::log2((lin < kLinTiny ? kLinTiny : lin) / k18Gray);
    const float Dprn  = chainDensity(stops, ch, p);
    const float Dref  = chainDensity(0.0f, ch, p);   // print density at 18% gray
    return k18Gray * pow10f(-(Dprn - Dref));
}

// ---------------------------------------------------------------------------
// Density-Space Subtractive Saturation + inter-image coupler (Phase 2). This
// is *why film looks like film*: it works in log-density (where dye density
// adds and transmittance multiplies), not in linear or HSL. Converting to
// density, amplifying each dye's deviation from the neutral (gray) density, and
// viewing back through 10^-D produces two structural signatures a linear 3x3
// saturation cannot fake — highlight chroma self-compresses toward base white,
// and hues skew toward the dye axes (from the asymmetric coupler). Neutral is
// invariant by construction: the transform acts on deviations from D-bar, which
// are zero on the gray axis. Standalone (usable on any grade).
// ---------------------------------------------------------------------------
static inline float density10(float lin)   // linear -> optical density (log10)
{
    return -std::log2(lin < 1e-6f ? 1e-6f : lin) * kLog10_2;  // log10 via log2 (parity-safe)
}
static inline float softCapKnee(float d, float cap)  // soft cap density at `cap`
{
    if (cap <= 0.0f) return d;                          // disabled
    return cap - (1.0f / 8.0f) * softplusf(8.0f * (cap - d));
}
static inline void subtractiveColor(float r, float g, float b, const SpeakProfile& p,
                                    float& oR, float& oG, float& oB)
{
    const float DR = density10(r), DG = density10(g), DB = density10(b);
    const float Dbar = (DR + DG + DB) * (1.0f / 3.0f);
    const float devR = DR - Dbar, devG = DG - Dbar, devB = DB - Dbar;
    // diagonal = per-dye subtractive saturation; off-diagonals = inter-image
    // coupler (unwanted-absorption cross terms). dyeCouple diagonal is unused.
    const float cR = (1.0f + p.subSat[0]) * devR - (p.dyeCouple[1] * devG + p.dyeCouple[2] * devB);
    const float cG = (1.0f + p.subSat[1]) * devG - (p.dyeCouple[3] * devR + p.dyeCouple[5] * devB);
    const float cB = (1.0f + p.subSat[2]) * devB - (p.dyeCouple[6] * devR + p.dyeCouple[7] * devG);
    const float DpR = softCapKnee(Dbar + cR, p.subSatKnee[0]);
    const float DpG = softCapKnee(Dbar + cG, p.subSatKnee[1]);
    const float DpB = softCapKnee(Dbar + cB, p.subSatKnee[2]);
    oR = pow10f(-DpR); oG = pow10f(-DpG); oB = pow10f(-DpB);
}
static inline bool dyeActive(const SpeakProfile& p)
{
    return p.subSat[0] != 0.0f || p.subSat[1] != 0.0f || p.subSat[2] != 0.0f ||
           p.dyeCouple[1] != 0.0f || p.dyeCouple[2] != 0.0f || p.dyeCouple[3] != 0.0f ||
           p.dyeCouple[5] != 0.0f || p.dyeCouple[6] != 0.0f || p.dyeCouple[7] != 0.0f;
}

// ---------------------------------------------------------------------------
// Split toning / film-referred tonal-zone balance (Phase 3) — the lift-gamma-
// gain replacement, done in the density domain.
//
// Per-channel density offsets weighted by a 3-zone partition of unity (toe /
// mid / shoulder) anchored to the WORKING H&D CURVE rather than fixed luma
// cuts: the tone position is the pixel's own neutral density, and the spine
// pivots 18% gray to D = -log10(0.18) = 0.745, so that IS the mid anchor.
//
// Two structural properties fall out, both of which LGG cannot offer:
//  - MIDS STAY NEUTRAL BY CONSTRUCTION: at the pivot both zone weights are
//    exactly 0, so the mid tone receives no offset at all — you cannot tint
//    shadows and highlights and accidentally drag mid-gray.
//  - HUE-STABLE: additive in density == MULTIPLICATIVE in linear, so a tint
//    scales a channel rather than offsetting it the way LGG's lift does (which
//    is what desaturates and swings hue in the shadows).
// Chromogenic crossover (cool shadows / warm highlights) is simply opposite
// shadow and highlight offsets; cross-process is a more extreme pair.
// ---------------------------------------------------------------------------
static inline float smooth01(float t)
{
    t = clampf(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
static inline void splitWeights(float Dbar, const SpeakProfile& p, float& wShadow, float& wHigh)
{
    const float grayD  = 0.744727f;                          // D of 18% gray (the spine's pivot)
    const float pivotD = grayD - p.splitPivot * kLog10_2;    // pivot: stops -> density
    const float halfW  = 0.25f + 1.5f * clampf(p.splitBalance, 0.0f, 1.0f);
    const float x = (Dbar - pivotD) / halfW;                 // signed: + = darker, - = brighter
    wShadow = smooth01(x);        // -> 1 into the toe (shadows)
    wHigh   = smooth01(-x);       // -> 1 into the shoulder (highlights)
}                                 // at the pivot both are 0 => the mid zone is untouched
static inline void splitTone(float r, float g, float b, const SpeakProfile& p,
                             float& oR, float& oG, float& oB)
{
    const float DR = density10(r), DG = density10(g), DB = density10(b);
    const float Dbar = (DR + DG + DB) * (1.0f / 3.0f);
    float wS, wH;
    splitWeights(Dbar, p, wS, wH);
    oR = pow10f(-(DR + wS * p.splitShadow[0] + wH * p.splitHigh[0]));
    oG = pow10f(-(DG + wS * p.splitShadow[1] + wH * p.splitHigh[1]));
    oB = pow10f(-(DB + wS * p.splitShadow[2] + wH * p.splitHigh[2]));
}
static inline bool splitActive(const SpeakProfile& p)
{
    return p.splitShadow[0] != 0.0f || p.splitShadow[1] != 0.0f || p.splitShadow[2] != 0.0f ||
           p.splitHigh[0] != 0.0f || p.splitHigh[1] != 0.0f || p.splitHigh[2] != 0.0f;
}

// The generic dye cross-absorption pattern. The hue skew lives ENTIRELY in the
// within-row asymmetry (the density deviations sum to zero, so equal cross terms
// in a row would collapse to a plain saturation boost). Follows the classic
// published unwanted absorptions — cyan absorbs mostly green, magenta mostly
// blue, yellow mostly green — behavior-named, cloning no stock. Verified by the
// Macbeth CIELAB control arm (test/test_speak_macbeth.cpp).
static const float kCouplerRG = 0.28f, kCouplerRB = 0.06f;
static const float kCouplerGR = 0.08f, kCouplerGB = 0.30f;
static const float kCouplerBR = 0.04f, kCouplerBG = 0.22f;
static inline void setDyeCoupler(SpeakProfile& p, float amount)
{
    p.dyeCouple[1] = kCouplerRG * amount; p.dyeCouple[2] = kCouplerRB * amount;
    p.dyeCouple[3] = kCouplerGR * amount; p.dyeCouple[5] = kCouplerGB * amount;
    p.dyeCouple[6] = kCouplerBR * amount; p.dyeCouple[7] = kCouplerBG * amount;
}

// ---------------------------------------------------------------------------
// SCATTER PYRAMID — the multi-scale blur machinery the Softening module reads.
// An energy-normalized decimate / accumulate pyramid; see SpeakParams.h for
// why it is a pyramid (flat cost in radius) and why MINDIM must bind.
// ---------------------------------------------------------------------------

// ---- pyramid geometry (identical arithmetic in all four backends) ----
static inline int halLevelCount(int W, int H)
{
    int n = 1, w = W, h = H;
    while (n < SPEAK_HAL_MAXLEV && w > SPEAK_HAL_MINDIM && h > SPEAK_HAL_MINDIM) {
        w = (w + 1) / 2; h = (h + 1) / 2; n++;
    }
    return n;
}
// Dimensions and the packed arena offset (in PIXELS, x3 for RGB) of level L.
static inline void halLevelInfo(int W, int H, int L, int& lw, int& lh, int& off)
{
    int w = W, h = H, o = 0;
    for (int i = 0; i < L; ++i) { o += w * h; w = (w + 1) / 2; h = (h + 1) / 2; }
    lw = w; lh = h; off = o;
}
static inline int halArenaPixels(int W, int H)
{
    int lw, lh, off;
    const int n = halLevelCount(W, H);
    halLevelInfo(W, H, n, lw, lh, off);   // offset just past the last level
    return off;
}

// Level L's effective full-res sigma. Two terms, and BOTH are load-bearing:
//   1. DECIMATION. The [1,3,3,1]/8 kernel has variance 0.75 in its own level's
//      pixel units, so going from level j to j+1 adds 0.75*(2^j)^2 full-res
//      px^2:   sum_{j<L} 0.75*4^j = 0.25*(4^L - 1).
//   2. UPSAMPLE. Reading level L back at full res bilinearly interpolates
//      samples 2^L px apart, and a tent filter of spacing h has variance h^2/6,
//      adding 4^L/6. (Level 0 needs no interpolation, so it takes no such term.)
//   var_L = 0.25*(4^L - 1) + [L>0] * 4^L/6      =>   sigma_L -> 0.6455 * 2^L
//
// Term 2 was missing from the first draft and the ladder came out 1.29x low at
// EVERY level — a constant scale error, so the octave spacing still looked
// perfect and only an absolute measurement could catch it. G13 caught it:
// predicted 15.99 vs 20.65 measured at level 5. It is PINNED THERE against the
// real impulse response, because a wrong ladder silently resizes the shipped
// halo and parity would never see it.
static const float kHalSigmaC = 0.645497f;   // sqrt(0.25 + 1/6): sigma_L / 2^L
static inline float halLevelSigma(int L)
{
    const float q = std::exp2(2.0f * static_cast<float>(L));   // 4^L
    const float up = (L > 0) ? (q * (1.0f / 6.0f)) : 0.0f;
    return std::sqrt(0.25f * (q - 1.0f) + up);
}

// The mixture weights. Level L contributes a Gaussian of sigma_L ~ 2^(L-1);
// levels tighter than the target fall off at coreFall octaves, broader ones at
// skirtFall. Softening passes a steep skirt (kSoftSkirtFall), so the mixture
// is a fine blur with no glow.
static const float kHalCoreFall  = 3.0f;   // octaves tighter than target: fast cut

static inline float halLevelWeight(int L, float sigmaTarget,
                                   float coreFall, float skirtFall)
{
    // Target level from sigma_L -> kHalSigmaC * 2^L  =>  L_t = log2(sigma/C).
    // Continuous in L_t, so the radius slider is smooth: it does NOT snap to
    // octaves as the level bracket moves (gated by G16 across a 4x resolution
    // change, which is the same machinery).
    const float s = sigmaTarget < SPEAK_HAL_SIGMA_MIN ? SPEAK_HAL_SIGMA_MIN : sigmaTarget;
    const float Lt = std::log2(s / kHalSigmaC);
    const float d = static_cast<float>(L) - Lt;
    return (d <= 0.0f) ? std::exp2(coreFall * d) : std::exp2(-skirtFall * d);
}

// ---- pyramid taps (per-pixel, so the GPU kernels are textual ports) ----
// Clamp-to-edge fetch. NOTE the consequence, which is stated in the UI rather
// than hidden: a highlight AT the frame edge scatters against a clamped border,
// so its halo carries slightly less energy than one in frame centre. There is
// no closed form to compensate; the energy gate (G15) therefore measures the
// INTERIOR, at least 2 sigma from every border, where the identity is exact.
static inline float halFetch(const float* arena, int off, int lw, int lh, int x, int y, int c)
{
    const int xx = x < 0 ? 0 : (x >= lw ? lw - 1 : x);
    const int yy = y < 0 ? 0 : (y >= lh ? lh - 1 : y);
    return arena[(static_cast<size_t>(off) + static_cast<size_t>(yy) * lw + xx) * 3 + c];
}

// The [1,3,3,1]/8 separable binomial decimation. Its taps sum to 1 on each axis,
// so it is MEAN-PRESERVING: every level carries the same total energy as level 0
// once upsampled, which is what makes the mixture energy-normalized by Sum(w)=1
// alone. Deterministic and atomics-free (lesson: Apple's OpenCL miscompiles
// global int32 atomics, so no spatial pass may depend on them).
static const float kHalDec[4] = { 0.125f, 0.375f, 0.375f, 0.125f };
static inline void halDecimatePixel(const float* arena, int sOff, int sW, int sH,
                                    int dx, int dy, float* out)
{
    for (int c = 0; c < 3; ++c) {
        float acc = 0.0f;
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 4; ++i)
                acc += kHalDec[i] * kHalDec[j] *
                       halFetch(arena, sOff, sW, sH, 2 * dx - 1 + i, 2 * dy - 1 + j, c);
        out[c] = acc;
    }
}

// Cubic B-spline read of one level onto a (W,H) grid.
//
// B-spline, NOT bilinear and NOT Catmull-Rom, for two reasons that both matter
// here: it is C2 (bilinear is only C0, and its derivative discontinuity at every
// texel boundary is what made the skirt read as hard rectangular BLOCKS), and
// its weights are NON-NEGATIVE and sum to 1 (Catmull-Rom's overshoot would
// undershoot a scatter field below zero and break energy conservation). It is
// approximating rather than interpolating — it blurs slightly — which for a
// light-scatter field is exactly what is wanted.
static inline void halBSpline(float t, float* w)
{
    const float t2 = t * t, t3 = t2 * t;
    w[0] = (1.0f - 3.0f * t + 3.0f * t2 - t3) * (1.0f / 6.0f);
    w[1] = (4.0f - 6.0f * t2 + 3.0f * t3) * (1.0f / 6.0f);
    w[2] = (1.0f + 3.0f * t + 3.0f * t2 - 3.0f * t3) * (1.0f / 6.0f);
    w[3] = t3 * (1.0f / 6.0f);
}
static inline float halSampleLevel(const float* arena, int off, int lw, int lh,
                                   int W, int H, int x, int y, int c)
{
    const float fx = (static_cast<float>(x) + 0.5f) * static_cast<float>(lw) / static_cast<float>(W) - 0.5f;
    const float fy = (static_cast<float>(y) + 0.5f) * static_cast<float>(lh) / static_cast<float>(H) - 0.5f;
    const int x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
    float wx[4], wy[4];
    halBSpline(fx - static_cast<float>(x0), wx);
    halBSpline(fy - static_cast<float>(y0), wy);
    float acc = 0.0f;
    for (int j = 0; j < 4; ++j) {
        float row = 0.0f;
        for (int i = 0; i < 4; ++i)
            row += wx[i] * halFetch(arena, off, lw, lh, x0 - 1 + i, y0 - 1 + j, c);
        acc += wy[j] * row;
    }
    return acc;
}

// The mixture's total weight — the normalizer that makes the pyramid
// energy-preserving (each level is mean-preserving, so a convex combination of
// them carries exactly the source's energy). Same loop on every backend.
static inline float halWeightSum(int nLev, float sigmaTarget,
                                 float coreFall, float skirtFall)
{
    float wsum = 0.0f;
    for (int L = 0; L < nLev; ++L)
        wsum += halLevelWeight(L, sigmaTarget, coreFall, skirtFall);
    return wsum;
}

// COARSE-TO-FINE ACCUMULATE — one pixel of level L.
//     acc_L = w_L * level_L + upsample_2x(acc_{L+1})
// running L = nLev-1 down to 0, in place in the arena. acc_0 is then the whole
// (unnormalized) mixture at full resolution.
//
// WHY NOT SAMPLE EVERY LEVEL DIRECTLY AT FULL RES (what this replaced): reading
// a coarse level at full res interpolates between texels 2^L px apart, and
// bilinear is only C0 — the derivative discontinuity at every texel boundary
// reads as VISIBLE RECTANGULAR BLOCKS, worst on exactly the coarse levels that
// carry the skirt. It shipped past every numeric gate (energy, ladder, tail,
// resolution) because none of them measured isotropy, and it was plainly visible
// the moment the scatter field was rendered: the PSF had ~9% angular variation
// at every radius and 372% at r=128 (G18 now measures this; it read 3.72 before
// this change and ~0.02 after).
//
// Going one octave at a time fixes it because each step interpolates only
// between ADJACENT samples and is then re-filtered by every step below it. It is
// also strictly CHEAPER: the total work is sum_L (level L's pixels) = 4/3 N,
// against nLev*N for the full-res reads.
//
// In-place is safe: a thread reads its OWN (x,y) at level L and a neighbourhood
// at level L+1 (a disjoint region), and writes only its own (x,y) at level L.
static inline void halAccumPixel(float* arena, int W, int H, int L, int nLev,
                                 float sigmaTarget, float coreFall, float skirtFall,
                                 int x, int y, float* out)
{
    int lw, lh, off;
    halLevelInfo(W, H, L, lw, lh, off);
    const float wl = halLevelWeight(L, sigmaTarget, coreFall, skirtFall);
    if (L >= nLev - 1) {                       // the coarsest level: nothing above it
        for (int c = 0; c < 3; ++c) out[c] = wl * halFetch(arena, off, lw, lh, x, y, c);
        return;
    }
    int cw, ch, coff;
    halLevelInfo(W, H, L + 1, cw, ch, coff);
    for (int c = 0; c < 3; ++c)
        out[c] = wl * halFetch(arena, off, lw, lh, x, y, c)
               + halSampleLevel(arena, coff, cw, ch, lw, lh, x, y, c);
}

// ---------------------------------------------------------------------------
// SOFTENING (M3, DESIGN 5-6) — a weak diffusion against over-sharp sources.
//
// AI and heavily sharpened video carries edge contrast no film print has.
// Softening mixes the look toward a SMALL blur of itself,
//     out = mix(L, S[L], kSoftMix * soften * strength),
// with S the shared scatter-pyramid machinery (decimate / B-spline
// accumulate / weights) read at a target sigma of kSoftRadiusPct of the frame
// HEIGHT (~1.2 px at 1080p, so it holds its look from proxy to full res; G55)
// and a steep profile on both sides (no skirt: this is a fine blur, not a
// glow). S is normalized by its weight sum, so the mix conserves the mean
// and a flat field is untouched.
//
// kSoftMix and kSoftRadiusPct are MODELLED defaults (G55g pins the strength
// band they produce: visibly softer at 1, not mush).
// ---------------------------------------------------------------------------
static const float kSoftRadiusPct  = 0.0773f; // pyramid target, % of frame HEIGHT: measures sigma 1.2 px at 1080p (G55h)
static const float kSoftSkirtFall  = 3.0f;    // broader levels fall as fast as tighter ones: no skirt
static const float kSoftMix        = 0.6f;    // the mix at Softening 1 (MODELLED)

static inline float softAmountOf(const SpeakParams& pr)
{
    return (pr.enableDiffusion != 0) ? pr.soften : 0.0f;
}
static inline bool softActive(const SpeakParams& pr)
{
    return (pr.strength > 0.0f) && (softAmountOf(pr) > 0.0f);
}
static inline float softSigmaPx(int H)
{
    const float s = kSoftRadiusPct * 0.01f * static_cast<float>(H);
    return s < SPEAK_HAL_SIGMA_MIN ? SPEAK_HAL_SIGMA_MIN : s;
}
// The mix at one pixel; `s*` is the normalized soft blur at this pixel.
static inline void softApplyPixel(float& r, float& g, float& b,
                                  float sR, float sG, float sB,
                                  const SpeakParams& pr)
{
    if (!softActive(pr)) return;
    const float a = kSoftMix * softAmountOf(pr) * clampf(pr.strength, 0.0f, 1.0f);
    r = lerpf(r, sR, a);
    g = lerpf(g, sG, a);
    b = lerpf(b, sB, a);
}

// ---------------------------------------------------------------------------
// EXPOSURE STAGE (M3) — Highlight Rebuild, Exposure.
//
// Everything here acts on the SCENE light right after decode, ahead of the
// stock tables and the Parametric spine — so a stop of exposure is a stop for
// every stage that reads scene light (the pixel path, the scopes; G52 / S15
// pin it as x2). The order is: decode -> Highlight Rebuild -> x 2^exposure.
//
// HIGHLIGHT REBUILD. A Rec.709 (display-referred) source decodes to at most
// 1.0, only ~2.5 stops over 18% gray, and a film print renders that as a
// light grey, not white — so a Rec.709 picture through a stock comes out dim
// and flat. Rebuild re-expands the top of the range toward a scene white of
// P = 2^sceneWhite: with d = sqrt(min(R, G, B) * Y) of the decoded pixel
// (Y the working gamut's luminance; see rebuildLevel),
//     g(d) = 1                                     d <= 0.18
//     g(d) = 1 + (P - 1) * ((d - 0.18) / 0.82)^2   0.18 < d <= 1
//     g(d) = g(1) + g'(1) * (d - 1)                d > 1 (C1 linear extension of g)
// and all three channels are multiplied by the same g(d): hue and saturation
// ratios are kept, neutral 18% gray and below is untouched, neutral white
// lands on P, the curve is monotone and C1 along the neutral axis, and pure
// primaries are not expanded at all (G53). It ESTIMATES highlight detail the
// clipped source no longer holds — it invents a scene range, it does not
// recover one — so the UI says so. g is applied to the decoded value, so it
// is defined for any input space; it is meant for display-referred ones.
//
// Every amount rides the global Strength (stops x strength), so strength 0 is
// bit-exact identity. Exposure and Highlight Rebuild work in any mode.
// ---------------------------------------------------------------------------
static const float kRebuildKnee = 0.18f;   // the rebuild never touches 18% gray or below

static inline bool exposureActive(const SpeakParams& pr)
{
    return (pr.strength > 0.0f)
        && ((pr.exposure != 0.0f) || (pr.sceneWhite > 0.0f));
}
// g(d) above, for a scene white P (linear).
static inline float rebuildGain(float d, float P)
{
    const float span = 1.0f - kRebuildKnee;
    if (d <= kRebuildKnee) return 1.0f;
    if (d <= 1.0f) {
        const float u = (d - kRebuildKnee) / span;
        return 1.0f + (P - 1.0f) * u * u;
    }
    return P + 2.0f * (P - 1.0f) / span * (d - 1.0f);
}
// The level d the rebuild gain is read at: sqrt(min(R,G,B) * Y), negatives as
// 0, with Y the luminance of the node's working gamut (Rec.709; ACES AP1 for
// ACEScct; DaVinci Wide Gamut otherwise — the rows sum to 1). On the neutral
// axis d is the value itself (white -> P, 18% and below untouched); a pure
// primary has min 0 and is not expanded at all, and a pastel is expanded less
// than a neutral of the same brightest channel — saturated highlights no longer
// wash out toward white (a max(R,G,B) level pushed them up like white).
static inline float rebuildLevel(int cs, float r, float g, float b)
{
    float Y;
    if (cs == SPEAK_CS_REC709_G24)  Y = 0.2126f * r + 0.7152f * g + 0.0722f * b;
    else if (cs == SPEAK_CS_ACESCCT) Y = 0.27222872f * r + 0.67408177f * g + 0.05368952f * b;
    else if (cs >= SPEAK_CS_CAMERA_FIRST) {
        const float* yw = kCamLumaY + 3 * (cs - SPEAK_CS_CAMERA_FIRST);
        Y = yw[0] * r + yw[1] * g + yw[2] * b;
    }
    else                             Y = 0.27411851f * r + 0.87363190f * g - 0.14775041f * b;
    float mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    mn = mn < 0.0f ? 0.0f : mn;
    Y = Y < 0.0f ? 0.0f : Y;
    return std::sqrt(mn * Y);
}
// The scene light the negative receives, per pixel: decode, rebuild,
// exposure. Shared by the pixel path (lookLinear) and the scope histogram, so
// both see one exposure.
static inline void sceneLinear(int cs, float r, float g, float b, const SpeakParams& pr,
                               float& lr, float& lg, float& lb)
{
    lr = decodeToLinear(cs, r);
    lg = decodeToLinear(cs, g);
    lb = decodeToLinear(cs, b);
    if (exposureActive(pr)) {
        const float s = clampf(pr.strength, 0.0f, 1.0f);
        if (pr.sceneWhite > 0.0f) {
            const float d = rebuildLevel(cs, lr, lg, lb);
            const float k = rebuildGain(d, std::exp2(pr.sceneWhite * s));
            lr *= k; lg *= k; lb *= k;
        }
        const float e = std::exp2(pr.exposure * s);
        lr *= e; lg *= e; lb *= e;
    }
}

// ---------------------------------------------------------------------------
// STOCK LUT MODE (M2) — Fixer's two-stage film model, baked.
//
// tools/bake runs AllastorV/Fixer's spectral negative -> print simulation
// (Apache 2.0) and stores, per stock, three NEGATIVE tables and one PRINT table
// (speak_stock.h loads them; the layout is in SpeakParams.h SpeakStockTables).
// This is a line-for-line restatement of Fixer's film_eval
// (engine/src/render.cu) with tetrahedral instead of trilinear sampling:
//   1. coords = DI-encode(scene linear, DaVinci Wide Gamut)
//   2. acc    = sum_s w_s * NEG_s(coords)   (s = under/normal/over; w from push)
//              NEG values are PRINT LOG10 EXPOSURE (stored minus stockNegBias)
//   3. q_c    = (acc_c + printer offset_c - print_lo) * print_inv
//              printer offset = (master + light_c) points * 0.025 logE;
//              +points = more light in the printer = denser print = LESS of
//              that colour on screen (Fixer W01 §3, the same sign as
//              chainDensity's printerOff)
//   4. out    = DI-decode(PRINT(q))
//
// WHAT THE OUTPUT IS (Fixer bake_luts.bake_stage_b, filmemu/spectral.py
// Chain.display_linear): the print's dye densities seen through the
// projector (2383) or viewing illuminant (Endura, Multigrade, the slide),
// converted CIE XYZ -> DaVinci Wide Gamut and scaled so that print white
// (3 log E above the print's mid-grey point) is 1.0 in its largest channel.
// So it is DISPLAY-REFERRED linear light in DWG: the tone mapping is IN the
// table (the print's toe and shoulder). Fixer's own contract (docs/USER-
// GUIDE.md "the plugin is the display transform") is that nothing after it
// tone-maps again; Fixer then only gamut-converts and encodes (rec709_g24 is a
// pure 2.4 power, W01 §2).
//
// HOW IT IS WIRED HERE, so contrast is applied exactly once: the stock REPLACES
// toneChannel (the Parametric spine is skipped entirely in this mode). The
// working-space linear value (the negative's exposure) is matrixed to DWG, run through the tables, matrixed
// back to the working gamut and handed on as the look's linear light. The
// output encode that follows (encodeFromLinear(input space), or the Rec.709
// bake) is the same gamut-convert + transfer Fixer applies to its film value,
// so a Rec.709 node returns Fixer's "Output: Rec.709 / Gamma 2.4" picture and a
// DWG/DI node returns Fixer's "Output: DWG / Intermediate" picture (deliver it
// with no further DRT, as Fixer requires). Subtractive colour and split tone
// then act on that print-referred light, as they do on the Parametric spine's
// output.
//
// Gamut matrices: colour-science matrix_RGB_to_RGB with Bradford adaptation,
// exactly as Fixer's spaces._matrix (Rec.709 and DWG share D65, so that pair
// is a plain primaries change; ACES AP1's D60 white is Bradford-adapted).
// Linear and DWG linear inputs are DWG already.
// ---------------------------------------------------------------------------
static const float kStock709toDWG[9] = {
    0.56276746f, 0.32351659f, 0.11371596f,
    0.07775464f, 0.74957735f, 0.17266802f,
    0.06466920f, 0.19199869f, 0.74333211f };
static const float kStockDWGto709[9] = {
    1.89861490f,-0.79217618f,-0.10643872f,
   -0.16894879f, 1.48897575f,-0.32002697f,
   -0.12153916f,-0.31567585f, 1.43721501f };
static const float kStockAP1toDWG[9] = {
    0.91467753f, 0.00447906f, 0.08084341f,
    0.03079375f, 0.78450535f, 0.18470090f,
    0.06741276f, 0.08295544f, 0.84963181f };
static const float kStockDWGtoAP1[9] = {
    1.10091538f, 0.00490402f,-0.10581940f,
   -0.02318102f, 1.30457632f,-0.28139529f,
   -0.08508715f,-0.12776392f, 1.21285107f };

static inline bool stockActive(const SpeakParams& pr)
{
    return (pr.stockMode != 0) && (pr.strength > 0.0f);
}

static inline void stockToDWG(int cs, float r, float g, float b, float& oR, float& oG, float& oB)
{
    if (cs == SPEAK_CS_REC709_G24)  mul3(kStock709toDWG, r, g, b, oR, oG, oB);
    else if (cs == SPEAK_CS_ACESCCT) mul3(kStockAP1toDWG, r, g, b, oR, oG, oB);
    else if (cs >= SPEAK_CS_CAMERA_FIRST) mul3(kCamToDWG + 9 * (cs - SPEAK_CS_CAMERA_FIRST), r, g, b, oR, oG, oB);
    else { oR = r; oG = g; oB = b; }
}
static inline void stockFromDWG(int cs, float r, float g, float b, float& oR, float& oG, float& oB)
{
    if (cs == SPEAK_CS_REC709_G24)  mul3(kStockDWGto709, r, g, b, oR, oG, oB);
    else if (cs == SPEAK_CS_ACESCCT) mul3(kStockDWGtoAP1, r, g, b, oR, oG, oB);
    else if (cs >= SPEAK_CS_CAMERA_FIRST) mul3(kDWGtoCam + 9 * (cs - SPEAK_CS_CAMERA_FIRST), r, g, b, oR, oG, oB);
    else { oR = r; oG = g; oB = b; }
}

// Fixer's slot weights (filmemu/lut.py slot_weights, render.cu slot_weights):
// a C1 partition of unity in push p, |p| clamped to 2; p = 0 is exactly the
// normal slot.
static inline void stockSlotWeights(float push, float* w)
{
    const float a = push < 0.0f ? -push : push;
    const float t = (a < 2.0f ? a : 2.0f) * 0.5f;
    const float s = t * t * (3.0f - 2.0f * t);
    w[0] = push < 0.0f ? s : 0.0f;
    w[1] = 1.0f - s;
    w[2] = push >= 0.0f ? s : 0.0f;
}

// Tetrahedral sample of one n^3 RGB table (R fastest), coordinates clamped to
// [0,1] — Fixer's sample_match ordering (render.cu): walk from the base corner
// along the axes in descending order of their fractions. The clamp is written
// so a NaN coordinate reads the first node, as fminf/fmaxf do in Fixer's CUDA.
static inline void stockTetra(const float* t, int n, float cr, float cg, float cb, float* out)
{
    const float co[3] = { cr, cg, cb };
    int c[3];
    float f[3];
    for (int k = 0; k < 3; ++k) {
        const float v = co[k] > 0.0f ? (co[k] < 1.0f ? co[k] : 1.0f) : 0.0f;
        const float p = v * static_cast<float>(n - 1);
        int i = static_cast<int>(p);
        if (i > n - 2) i = n - 2;
        c[k] = i;
        f[k] = p - static_cast<float>(i);
    }
    int o[3] = { 0, 1, 2 };
    for (int i = 0; i < 2; ++i)
        for (int j = i + 1; j < 3; ++j)
            if (f[o[j]] > f[o[i]]) { const int s = o[i]; o[i] = o[j]; o[j] = s; }
    int idx = ((c[2] * n + c[1]) * n + c[0]) * 3;
    float p0 = t[idx + 0], p1 = t[idx + 1], p2 = t[idx + 2];
    out[0] = p0; out[1] = p1; out[2] = p2;
    for (int i = 0; i < 3; ++i) {
        c[o[i]] += 1;
        idx = ((c[2] * n + c[1]) * n + c[0]) * 3;
        const float w = f[o[i]];
        const float q0 = t[idx + 0], q1 = t[idx + 1], q2 = t[idx + 2];
        out[0] += w * (q0 - p0); out[1] += w * (q1 - p1); out[2] += w * (q2 - p2);
        p0 = q0; p1 = q1; p2 = q2;
    }
}

// The two-stage evaluation: DWG scene linear in , DWG
// display linear out. `lut` is the SpeakStockTables buffer.
static inline void stockEval(const float* lut, const SpeakParams& pr,
                             float r, float g, float b, float& oR, float& oG, float& oB)
{
    const SpeakProfile& p = pr.profile;
    const int n = pr.stockLutSize;
    const int tab = n * n * n * 3;
    float w[3];
    stockSlotWeights(pr.stockPush, w);
    const float cr = diEncode(r), cg = diEncode(g), cb = diEncode(b);
    float acc[3] = { 0.0f, 0.0f, 0.0f };
    for (int s = 0; s < 3; ++s) {
        if (w[s] == 0.0f) continue;
        float v[3];
        stockTetra(lut + s * tab, n, cr, cg, cb, v);
        acc[0] += w[s] * v[0]; acc[1] += w[s] * v[1]; acc[2] += w[s] * v[2];
    }
    float q[3];
    for (int c = 0; c < 3; ++c)
        q[c] = (acc[c] + pr.stockNegBias + (p.printerMaster + p.printerLights[c]) * kPrinterPt
                - pr.stockPrintLo) * pr.stockPrintInv;
    float d[3];
    stockTetra(lut + 3 * tab, pr.stockPrintSize, q[0], q[1], q[2], d);
    oR = diDecode(d[0]); oG = diDecode(d[1]); oB = diDecode(d[2]);
}

// The stock look for one working-space linear value (gamut in, tables, gamut
// back). Used by the pixel path and the H&D scope alike.
static inline void stockLook(const float* lut, const SpeakParams& pr,
                             float r, float g, float b, float& oR, float& oG, float& oB)
{
    const int cs = pr.inputColorSpace;
    float dr, dg, db, fr, fg, fb;
    stockToDWG(cs, r, g, b, dr, dg, db);
    stockEval(lut, pr, dr, dg, db, fr, fg, fb);
    stockFromDWG(cs, fr, fg, fb, oR, oG, oB);
}

// ---------------------------------------------------------------------------
// Live H&D curve scope (deterministic — a pure function of the params, so it is
// parity-trivial). The curves are drawn by evaluating the SAME production
// hdCurve()/chainDensity() the pixels use, so the plot can never disagree with
// the filter (the "measured-transfer renderer" discipline). Panel anchors in
// DISPLAY space (yd = H-1-y) exactly like Hush's scopes.
//
// Slice 1 draws the applied per-channel system curve (input stops -> output
// stops, i.e. the whole negative->printer->print tone scale) on a stops grid,
// with an 18% gray crosshair and R/G/B legend swatches. Text labels and the
// live exposure histogram land in the next increment.
// ---------------------------------------------------------------------------
// The LOOK in working-space linear: decode, halation re-exposure, tone spine,
// subtractive color. Shared by the pixel path and the density scope's
// measurement pass, so the scope measures exactly what the pixels became — it
// cannot drift from them.
//
// The look in working-space linear: exposure stage, then the stock tables or
// the Parametric spine, then subtractive colour and split tone. The density
// scope calls this same function, so the parade measures the pixels.
static inline void lookLinear(float r, float g, float b,
                              const SpeakParams& pr, const float* stockLut,
                              float& oR, float& oG, float& oB)
{
    const SpeakProfile& p = pr.profile;
    const int cs = pr.inputColorSpace;
    float lr, lg, lb;
    sceneLinear(cs, r, g, b, pr, lr, lg, lb);
    float mr = lr, mg = lg, mb = lb;
    if (stockActive(pr)) {
        // STOCK LUT MODE: the baked negative -> print tables take the tone
        // spine's place (never both — that would apply contrast twice). The
        // dry side of the strength mix stays lr so strength 0 is identity.
        const float s = clampf(pr.strength, 0.0f, 1.0f);
        float tr, tg, tb;
        stockLook(stockLut, pr, lr, lg, lb, tr, tg, tb);
        mr = lerpf(lr, tr, s);
        mg = lerpf(lg, tg, s);
        mb = lerpf(lb, tb, s);
    } else if ((pr.enableTone != 0) && (pr.strength > 0.0f)) {
        const float s = clampf(pr.strength, 0.0f, 1.0f);
        mr = lerpf(lr, toneChannel(lr, 0, p), s);
        mg = lerpf(lg, toneChannel(lg, 1, p), s);
        mb = lerpf(lb, toneChannel(lb, 2, p), s);
    }
    if ((pr.enableDye != 0) && dyeActive(p)) subtractiveColor(mr, mg, mb, p, mr, mg, mb);
    if ((pr.enableSplit != 0) && splitActive(p)) splitTone(mr, mg, mb, p, mr, mg, mb);
    oR = mr; oG = mg; oB = mb;
}

// ---------------------------------------------------------------------------
// Scope statistics — the frame's own exposure distribution, and the Status-M
// density waveform of the RESULT, measured on a stride-2 grid and binned with
// integer counts (order-independent, so all four backends land on identical
// bins).
// ---------------------------------------------------------------------------
static inline int wfColOf(int x, int W)
{
    const int c = x * SPEAK_WF_COLS / (W > 0 ? W : 1);
    return c < 0 ? 0 : (c >= SPEAK_WF_COLS ? SPEAK_WF_COLS - 1 : c);
}
static inline int wfRowOf(float D)
{
    const int r = static_cast<int>(D / SPEAK_WF_DMAX * SPEAK_WF_ROWS);
    return r < 0 ? 0 : (r >= SPEAK_WF_ROWS ? SPEAK_WF_ROWS - 1 : r);
}
static inline int wfIdx(int ch, int col, int row)
{
    return SPEAK_STATS_WF + ch * (SPEAK_WF_COLS * SPEAK_WF_ROWS) + col * SPEAK_WF_ROWS + row;
}
static inline int expBinOf(float stops)
{
    const int b = static_cast<int>((stops + 6.0f) / 12.0f * SPEAK_EXP_BINS);
    return b < 0 ? 0 : (b >= SPEAK_EXP_BINS ? SPEAK_EXP_BINS - 1 : b);
}
// A pixel's scene exposure in stops (mean of the linear channels — color-space
// agnostic, so the histogram means the same thing in any declared input space).
// M3: it is the scene light AFTER the exposure stage (sceneLinear), i.e.
// where the pixel actually sits on the plotted curve.
static inline float pixelStops(const SpeakParams& pr, float r, float g, float b)
{
    float lr, lg, lb;
    sceneLinear(pr.inputColorSpace, r, g, b, pr, lr, lg, lb);
    const float m = (lr + lg + lb) * (1.0f / 3.0f);
    return std::log2((m < kLinTiny ? kLinTiny : m) / k18Gray);
}
// `sscat` is the softening blur (null when Softening is off). The density
// parade MUST see it, so it measures the picture the pixels became.
inline void computeStats(const float* src, const float* sscat,
                         int W, int H, const SpeakParams& pr, const float* stockLut, uint32_t* stats)
{
    for (int i = 0; i < SPEAK_STATS_UINTS; ++i) stats[i] = 0u;
    if (pr.scopeHD == 0 && pr.scopeDensity == 0) return;   // only measured when shown
    for (int y = 0; y < H; y += 2)
        for (int x = 0; x < W; x += 2) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const size_t j = (static_cast<size_t>(y) * W + x) * 3;
            if (pr.scopeHD != 0)
                stats[SPEAK_STATS_HIST_EXP + expBinOf(pixelStops(pr, src[i], src[i + 1], src[i + 2]))]++;
            if (pr.scopeDensity != 0) {
                float mr, mg, mb;
                lookLinear(src[i], src[i + 1], src[i + 2], pr, stockLut, mr, mg, mb);
                if (sscat)
                    softApplyPixel(mr, mg, mb, sscat[j + 0], sscat[j + 1], sscat[j + 2], pr);
                const int col = wfColOf(x, W);
                stats[wfIdx(0, col, wfRowOf(density10(mr)))]++;
                stats[wfIdx(1, col, wfRowOf(density10(mg)))]++;
                stats[wfIdx(2, col, wfRowOf(density10(mb)))]++;
            }
        }
    uint32_t mx = 0u;
    for (int b = 0; b < SPEAK_EXP_BINS; ++b)
        if (stats[SPEAK_STATS_HIST_EXP + b] > mx) mx = stats[SPEAK_STATS_HIST_EXP + b];
    stats[SPEAK_STATS_HIST_MAX] = mx;
    uint32_t wmx = 0u;
    for (int k = 0; k < SPEAK_WF_COLS * SPEAK_WF_ROWS * 3; ++k)
        if (stats[SPEAK_STATS_WF + k] > wmx) wmx = stats[SPEAK_STATS_WF + k];
    stats[SPEAK_STATS_WF_MAX] = wmx;
}

// The APPLIED TONE SCALE for one input exposure, in stops — the Strength mix and
// the enable toggle included, so the plot cannot drift from the curve the pixels
// use (at strength 0 it collapses to the y=x diagonal, matching the identity
// pass-through). Output encode is a display transform applied equally to curve
// and diagonal, so it cancels in stops.
//
// Softening is spatial, so it is not part of this per-exposure curve; the
// density parade measures it.
static inline float scopeYStops(float inStops, int ch, const SpeakParams& pr, const float* stockLut)
{
    const float lin = k18Gray * std::exp2(inStops);
    float outLin = lin;
    if (stockActive(pr)) {
        // Stock LUT mode: the curve is the tables' response to a NEUTRAL
        // input of this exposure (per channel), through the same stockLook
        // the pixels use.
        const float s = clampf(pr.strength, 0.0f, 1.0f);
        float o[3];
        stockLook(stockLut, pr, lin, lin, lin, o[0], o[1], o[2]);
        outLin = lerpf(lin, o[ch], s);
    } else if ((pr.enableTone != 0) && (pr.strength > 0.0f)) {
        const float s = clampf(pr.strength, 0.0f, 1.0f);
        outLin = lerpf(lin, toneChannel(lin, ch, pr.profile), s);
    }
    return std::log2((outLin < kLinTiny ? kLinTiny : outLin) / k18Gray);
}

// Returns true and writes an (r,g,b) display-space color if (x,y) is a scope
// pixel. `out*` are only touched when it returns true.
static inline bool hdScopePixel(int x, int y, int W, int H, const SpeakParams& pr, const float* stockLut,
                                const uint32_t* stats,
                                float& outR, float& outG, float& outB)
{
    if (pr.scopeHD == 0) return false;

    const int sc = (H / 540) > 1 ? (H / 540) : 1;      // panel scale (as Hush)
    const int panelW = 220 * sc, panelH = 150 * sc;
    const int margin = 12 * sc;
    const int px0 = margin, py0 = margin;              // top-left in DISPLAY space
    const int yd = H - 1 - y;                          // display row
    const int lx = x - px0, ly = yd - py0;             // panel-local coords
    if (lx < 0 || ly < 0 || lx >= panelW || ly >= panelH) return false;

    // Plot area inside a small inset.
    const int pad = 6 * sc;
    const int plotW = panelW - 2 * pad, plotH = panelH - 2 * pad;
    const int gx = lx - pad, gy = ly - pad;            // plot-local (gy down)

    // Opaque dark panel with a 1px border.
    outR = outG = outB = 0.06f;
    if (lx < sc || ly < sc || lx >= panelW - sc || ly >= panelH - sc) {
        outR = outG = outB = 0.30f; return true;
    }
    if (gx < 0 || gy < 0 || gx >= plotW || gy >= plotH) return true;

    // gy runs DOWN the plot; convert to an output-stops value at this row.
    const float rowStops = 6.0f - 12.0f * (static_cast<float>(gy) / (plotH - 1));

    // Grid every 2 stops + the 18% gray crosshair (input & output = 0 stops).
    const int gcol0 = static_cast<int>((0.0f + 6.0f) / 12.0f * (plotW - 1) + 0.5f);
    const int grow0 = static_cast<int>((6.0f - 0.0f) / 12.0f * (plotH - 1) + 0.5f);
    if (gx == gcol0 || gy == grow0) { outR = outG = outB = 0.24f; return true; }
    if ((gx % (plotW / 6)) == 0 || (gy % (plotH / 6)) == 0) { outR = outG = outB = 0.13f; }

    // The frame's own exposure histogram, projected onto the logE axis under
    // the curves — so you can see where THIS shot's tones sit on the curve.
    const uint32_t hmax = stats[SPEAK_STATS_HIST_MAX];
    if (hmax > 0u) {
        const int hb = expBinOf(-6.0f + 12.0f * (static_cast<float>(gx) / (plotW - 1)));
        const float f = static_cast<float>(stats[SPEAK_STATS_HIST_EXP + hb]) / static_cast<float>(hmax);
        const int barH = static_cast<int>(std::sqrt(f) * (plotH * 0.45f) + 0.5f);
        if (gy >= plotH - barH) { outR = 0.16f; outG = 0.19f; outB = 0.24f; }
    }

    // The three applied per-channel curves. A column is "on" a curve when the
    // row's output-stops straddles the curve value between this and the next
    // column (so the trace stays connected on steep segments).
    const int chR[3] = { 1, 0, 0 }, chG[3] = { 0, 1, 0 }, chB[3] = { 0, 0, 1 };
    for (int ch = 0; ch < 3; ++ch) {
        const float inS  = -6.0f + 12.0f * (static_cast<float>(gx)     / (plotW - 1));
        const float inS2 = -6.0f + 12.0f * (static_cast<float>(gx + 1) / (plotW - 1));
        float y0 = scopeYStops(inS,  ch, pr, stockLut);
        float y1 = scopeYStops(inS2, ch, pr, stockLut);
        if (y0 > y1) { const float t = y0; y0 = y1; y1 = t; }
        const float lo = y1 < y0 ? y1 : y0, hi = y1 > y0 ? y1 : y0;
        if (rowStops <= hi + 0.09f && rowStops >= lo - 0.09f) {
            outR = 0.10f + 0.85f * chR[ch];
            outG = 0.10f + 0.85f * chG[ch];
            outB = 0.10f + 0.85f * chB[ch];
            return true;
        }
    }

    // Legend swatches, bottom-left of the plot.
    if (gy >= plotH - 5 * sc && gy < plotH - 1 * sc) {
        const int sw = gx / (6 * sc);
        if (gx % (6 * sc) < 4 * sc) {
            if (sw == 0) { outR = 0.95f; outG = 0.10f; outB = 0.10f; return true; }
            if (sw == 1) { outR = 0.10f; outG = 0.95f; outB = 0.10f; return true; }
            if (sw == 2) { outR = 0.10f; outG = 0.10f; outB = 0.95f; return true; }
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Status-M density scope: an RGB parade of the RESULT's film density, measured
// from the frame by the same look the pixels get. Vertical axis is optical
// density (0 = paper white at the top, SPEAK_WF_DMAX at the bottom) with
// markers at paper white and 18% gray (D = -log10(0.18) = 0.745). Anchored
// top-RIGHT in display space, so it sits beside the H&D scope.
// ---------------------------------------------------------------------------
static inline bool densityScopePixel(int x, int y, int W, int H, const SpeakParams& pr,
                                     const uint32_t* stats,
                                     float& outR, float& outG, float& outB)
{
    if (pr.scopeDensity == 0) return false;

    const int sc = (H / 540) > 1 ? (H / 540) : 1;
    const int panelW = 220 * sc, panelH = 150 * sc;
    const int margin = 12 * sc;
    const int px0 = W - margin - panelW, py0 = margin;   // top-right, display space
    const int yd = H - 1 - y;
    const int lx = x - px0, ly = yd - py0;
    if (lx < 0 || ly < 0 || lx >= panelW || ly >= panelH) return false;

    const int pad = 6 * sc;
    const int plotW = panelW - 2 * pad, plotH = panelH - 2 * pad;
    const int gx = lx - pad, gy = ly - pad;

    outR = outG = outB = 0.06f;
    if (lx < sc || ly < sc || lx >= panelW - sc || ly >= panelH - sc) {
        outR = outG = outB = 0.30f; return true;
    }
    if (gx < 0 || gy < 0 || gx >= plotW || gy >= plotH) return true;

    // Density markers: paper white (D=0, the top) and 18% gray.
    const int rowGray = static_cast<int>(0.744727f / SPEAK_WF_DMAX * (plotH - 1) + 0.5f);
    if (gy == 0) { outR = 0.35f; outG = 0.35f; outB = 0.35f; return true; }
    if (gy == rowGray) { outR = 0.30f; outG = 0.26f; outB = 0.12f; return true; }

    // The parade: three channel panes side by side.
    const int chW = plotW / 3;
    int ch = gx / (chW > 0 ? chW : 1);
    if (ch > 2) ch = 2;
    if (gx - ch * chW == 0 && ch > 0) { outR = outG = outB = 0.16f; return true; }  // pane divider

    const uint32_t wmax = stats[SPEAK_STATS_WF_MAX];
    if (wmax > 0u) {
        const int within = gx - ch * chW;
        const int wcol = within * SPEAK_WF_COLS / (chW > 0 ? chW : 1);
        const int wrow = gy * SPEAK_WF_ROWS / plotH;
        const uint32_t c = stats[wfIdx(ch, wcol < SPEAK_WF_COLS ? wcol : SPEAK_WF_COLS - 1,
                                       wrow < SPEAK_WF_ROWS ? wrow : SPEAK_WF_ROWS - 1)];
        if (c > 0u) {
            const float inten = std::sqrt(static_cast<float>(c) / static_cast<float>(wmax));
            const float v = 0.12f + 0.88f * (inten > 1.0f ? 1.0f : inten);
            outR = (ch == 0) ? v : 0.05f;
            outG = (ch == 1) ? v : 0.05f;
            outB = (ch == 2) ? v : 0.05f;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// ON-IMAGE TEXT (v1.0, SPEC-1.0 §2) — the status strip.
//
// The kernels RASTERIZE, they never compose: the strip's text is written by
// the plugin into SpeakParams.statusText (packed 4 chars/int), so message
// logic lives exactly once, in C++.
//
// 5x7 glyphs on a 6x9 cell, bit = row*5+col (row 0 top, col 0 left). ASCII
// 32..126 at [0..94]; specials at [95..106] for text codes 1..8, 11, 12, 14,
// 15 = check, middot, emdash, arrow, hline, vline, TL, TR, teeDown, teeUp,
// BL, BR. Line-drawing glyphs (index >= 99) replicate their edge row/col
// into the cell's spacing gap so wires CONNECT; text keeps its kerning.
// Table generated by the scratch gen_font.py master.
// ---------------------------------------------------------------------------
#define SPEAK_FONT_GLYPHS 107
static const uint64_t kSpeakFontBits[SPEAK_FONT_GLYPHS] = {
    0x000000000ull, 0x100421084ull, 0x00000294aull, 0x295f57d4aull,
    0x11f0707c4ull, 0x632222263ull, 0x593511526ull, 0x000001084ull,
    0x208210888ull, 0x088842082ull, 0x009575480ull, 0x0084f9080ull,
    0x088c00000ull, 0x0000f8000ull, 0x318000000ull, 0x002222200ull,
    0x3a33ae62eull, 0x3884210c4ull, 0x7c444422eull, 0x3a304111full,
    0x211f4a988ull, 0x3a3083c3full, 0x3a317844cull, 0x08422221full,
    0x3a317462eull, 0x1910f462eull, 0x018c03180ull, 0x088c03180ull,
    0x208208888ull, 0x001f07c00ull, 0x088882082ull, 0x10044422eull,
    0x3ab5b422eull, 0x4631fc62eull, 0x3e317c62full, 0x3a210862eull,
    0x1d318c527ull, 0x7c217843full, 0x04217843full, 0x7a31e862eull,
    0x4631fc631ull, 0x38842108eull, 0x19284211cull, 0x452519531ull,
    0x7c2108421ull, 0x4631ad771ull, 0x4631cd671ull, 0x3a318c62eull,
    0x04217c62full, 0x59358c62eull, 0x45257c62full, 0x3e107043eull,
    0x10842109full, 0x3a318c631ull, 0x11518c631ull, 0x4775ac631ull,
    0x462a22a31ull, 0x108422a31ull, 0x7c222221full, 0x38421084eull,
    0x020820820ull, 0x39084210eull, 0x000004544ull, 0x7c0000000ull,
    0x000000082ull, 0x7a3e83800ull, 0x3e318bc21ull, 0x3a210b800ull,
    0x7a318fa10ull, 0x383f8b800ull, 0x084238a4cull, 0x3a1e8c7c0ull,
    0x46318bc21ull, 0x388421804ull, 0x192843008ull, 0x24a32a421ull,
    0x388421086ull, 0x56b5aac00ull, 0x46318bc00ull, 0x3a318b800ull,
    0x042f8c5e0ull, 0x421e8c7c0ull, 0x04219b400ull, 0x3e0e0f800ull,
    0x324211c42ull, 0x5b318c400ull, 0x11518c400ull, 0x2ab58c400ull,
    0x454454400ull, 0x3a1e8c400ull, 0x7c4447c00ull, 0x608411098ull,
    0x108421084ull, 0x0c8441083ull, 0x0008a8800ull, 0x10c944200ull,
    0x000c60000ull, 0x0000f8000ull, 0x0088fa080ull, 0x0000f8000ull,
    0x108421084ull, 0x1084e0000ull, 0x108438000ull, 0x1084f8000ull,
    0x0000f9084ull, 0x0000e1084ull, 0x000039084ull,
};

static inline int fontIndexOf(int c)
{
    if (c >= 32 && c < 127) return c - 32;
    if (c >= 1 && c <= 8)   return 94 + c;   // check middot emdash arrow hline vline TL TR
    if (c == 11 || c == 12) return 92 + c;   // teeDown teeUp
    if (c == 14 || c == 15) return 91 + c;   // BL BR
    return 0;                                // anything else draws as space
}

// One glyph-cell sample: is (cellRow 0..8, cellCol 0..5) of char c lit?
static inline bool fontBit(int c, int cellRow, int cellCol)
{
    const int gi = fontIndexOf(c);
    int r = cellRow, cc = cellCol;
    if (gi >= 99) {                          // line-drawing: bridge the gaps
        if (cc == 5) cc = 4;
        if (r >= 7) r = 6;
    }
    if (r > 6 || cc > 4 || r < 0 || cc < 0) return false;
    return ((kSpeakFontBits[gi] >> (r * 5 + cc)) & 1) != 0;
}

static inline int statusCharAt(const SpeakParams& pr, int k)
{
    return (pr.statusText[k >> 2] >> ((k & 3) * 8)) & 0xFF;
}
static inline int statusLen(const SpeakParams& pr)
{
    for (int k = 0; k < 112; ++k) if (statusCharAt(pr, k) == 0) return k;
    return 112;
}

// The one-line status strip (SPEC-1.0 §2): bottom-left, panel chrome like
// the scopes — same scale rule, same palette. Returns true when (x,y) belongs to the strip.
static inline bool statusStripPixel(int x, int y, int W, int H, const SpeakParams& pr,
                             float& outR, float& outG, float& outB)
{
    if (pr.statusStrip == 0) return false;
    const int n = statusLen(pr);
    if (n <= 0) return false;
    const int sc = (H / 540) > 1 ? (H / 540) : 1;
    const int pad = 4 * sc, margin = 12 * sc;
    const int stripH = 7 * sc + 2 * pad;
    int stripW = n * 6 * sc + 2 * pad;
    if (stripW > W - 2 * margin) stripW = W - 2 * margin;   // clip, never wrap
    const int yd = H - 1 - y;                               // display row
    const int lx = x - margin, ly = yd - (H - margin - stripH);
    if (lx < 0 || ly < 0 || lx >= stripW || ly >= stripH) return false;
    outR = outG = outB = 0.06f;
    if (lx < sc || ly < sc || lx >= stripW - sc || ly >= stripH - sc) {
        outR = outG = outB = 0.30f; return true;
    }
    const int tx = lx - pad, ty = ly - pad;
    if (tx < 0 || ty < 0) return true;
    const int k = tx / (6 * sc);
    if (k >= n) return true;
    const int c = statusCharAt(pr, k);
    if (fontBit(c, ty / sc, (tx - k * 6 * sc) / sc)) {
        if (c == 1) { outR = 0.25f; outG = 0.90f; outB = 0.40f; }  // the check earns green
        else        { outR = outG = outB = 0.82f; }
    }
    return true;
}

// Host-side helper: pack a composed status line into params (the kernels are
// pure consumers). ASCII plus the font's special codes; truncates at 111.
static inline void packStatusText(SpeakParams& pr, const char* s)
{
    for (int i = 0; i < 28; ++i) pr.statusText[i] = 0;
    for (int k = 0; k < 111 && s[k] != 0; ++k) {
        const uint32_t b = static_cast<uint32_t>(static_cast<unsigned char>(s[k]));
        pr.statusText[k >> 2] = static_cast<int>(
            static_cast<uint32_t>(pr.statusText[k >> 2]) | (b << ((k & 3) * 8)));
    }
}

// The INPUT pixel delivered through the same output CST as the result (no look
// applied). Split/Input views use this so both halves of a comparison are in
// the SAME space: in Bake mode both are Rec.709 (a valid look A/B), in Working
// mode both are the untouched working space (bit-identical to the raw input).
static inline void deliverInput(const SpeakParams& pr, float r, float g, float b,
                                float& oR, float& oG, float& oB)
{
    if (pr.outputMode == SPEAK_OUT_BAKE_REC709) {
        const int cs = pr.inputColorSpace;
        const float lr = decodeToLinear(cs, r);
        const float lg = decodeToLinear(cs, g);
        const float lb = decodeToLinear(cs, b);
        float rr, rg, rb;
        gamutToRec709Lin(cs, lr, lg, lb, rr, rg, rb);
        rr = rr < 0.0f ? 0.0f : rr;
        rg = rg < 0.0f ? 0.0f : rg;
        rb = rb < 0.0f ? 0.0f : rb;
        oR = encodeFromLinear(SPEAK_CS_REC709_G24, rr);
        oG = encodeFromLinear(SPEAK_CS_REC709_G24, rg);
        oB = encodeFromLinear(SPEAK_CS_REC709_G24, rb);
    } else {
        oR = r; oG = g; oB = b;
    }
}

// ---------------------------------------------------------------------------
// The whole per-pixel operation. `x,y` are buffer coords (y up, OFX-native);
// the scope converts to display space internally. RGBA in -> RGBA out (alpha
// passes through). This is the ONE function the four backends must agree on.
// ---------------------------------------------------------------------------
static inline void processPixel(float r, float g, float b,
                                float softR, float softG, float softB,
                                int x, int y, int W, int H,
                                const SpeakParams& pr, const uint32_t* stats,
                                const float* stockLut,
                                float& outR, float& outG, float& outB)
{
    const SpeakProfile& p = pr.profile;
    const int cs = pr.inputColorSpace;
    const bool toneOn  = (pr.enableTone != 0) && (pr.strength > 0.0f);
    const bool stockOn = stockActive(pr);
    const bool dyeOn   = (pr.enableDye != 0) && dyeActive(p);
    const bool splitOn = (pr.enableSplit != 0) && splitActive(p);
    const bool expOn   = exposureActive(pr);
    const bool softOn  = softActive(pr);
    const bool bake    = (pr.outputMode == SPEAK_OUT_BAKE_REC709);

    if (!toneOn && !stockOn && !dyeOn && !splitOn && !expOn && !softOn && !bake) {
        // Working space + no look: bit-exact pass-through (identity). Scopes
        // may still overwrite below.
        outR = r; outG = g; outB = b;
    } else {
        // The look in working-space linear (exposure + tone spine + subtractive
        // color + softening) — the SAME functions the density scope measures.
        float mr, mg, mb;
        lookLinear(r, g, b, pr, stockLut, mr, mg, mb);
        softApplyPixel(mr, mg, mb, softR, softG, softB, pr);
        if (bake) {
            // Output CST: gamut-convert to Rec.709 and encode gamma 2.4. Applies
            // regardless of the look (it is delivery, not a look) — a hard gamut
            // clip for now (the constant-hue soft guardrail is a later module).
            float rr, rg, rb;
            gamutToRec709Lin(cs, mr, mg, mb, rr, rg, rb);
            rr = rr < 0.0f ? 0.0f : rr;
            rg = rg < 0.0f ? 0.0f : rg;
            rb = rb < 0.0f ? 0.0f : rb;
            outR = encodeFromLinear(SPEAK_CS_REC709_G24, rr);
            outG = encodeFromLinear(SPEAK_CS_REC709_G24, rg);
            outB = encodeFromLinear(SPEAK_CS_REC709_G24, rb);
        } else {
            // Working space: re-encode to the input space and let RCM deliver.
            outR = encodeFromLinear(cs, mr);
            outG = encodeFromLinear(cs, mg);
            outB = encodeFromLinear(cs, mb);
        }
    }

    // View modes (Split / Input): show the input delivered through the same
    // output CST, so a Split isolates the LOOK, not the color space.
    if (pr.viewMode == SPEAK_VIEW_INPUT ||
        (pr.viewMode == SPEAK_VIEW_SPLIT && x < W / 2))
        deliverInput(pr, r, g, b, outR, outG, outB);

    // Scopes and the status strip render last, over any view (each owns its
    // own corner).
    {
        float sr, sg, sb;
        if (hdScopePixel(x, y, W, H, pr, stockLut, stats, sr, sg, sb)) { outR = sr; outG = sg; outB = sb; }
        if (densityScopePixel(x, y, W, H, pr, stats, sr, sg, sb)) { outR = sr; outG = sg; outB = sb; }
        if (statusStripPixel(x, y, W, H, pr, sr, sg, sb)) { outR = sr; outG = sg; outB = sb; }
    }
}

// ---------------------------------------------------------------------------
// Whole-frame CPU entry point (the reference the GPU kernels are ported from).
// Interleaved RGBA float, row-major, y up (OFX-native buffer order).
// ---------------------------------------------------------------------------
// Builds the softening pyramid for a frame. `arena` must hold
// halArenaPixels(W,H)*3 floats and `scat` W*H*3.
inline float bloomFinite(float v)
{
    // One EXR hole or upstream divide must stay ONE bad pixel. Without this,
    // the pyramid's mean-preserving decimation carries a NaN into every
    // level and the softening mix blanks most of the frame.
    return (v == v && v <= 3.402823e38f && v >= -3.402823e38f) ? v : 0.0f;
}

// Builds the SOFTENING blur (M3) on the look (`lookBuf`, W*H*3): the scatter
// pyramid at softSigmaPx with the steep kSoftSkirtFall profile, normalized by
// the weight sum so the blur is mean-preserving. The source passes through
// bloomFinite: unguarded, one NaN/Inf pixel reaches every coarse level and the
// mixture blanks most of the frame (measured: 14884/24576 pixels from one NaN;
// G58). Only called when Softening is live — see speakFrame.
inline void buildSoftScatter(const float* lookBuf, int W, int H, const SpeakParams& pr,
                             float* arena, float* scat)
{
    (void)pr;
    const size_t n0 = static_cast<size_t>(W) * H * 3;
    for (size_t k = 0; k < n0; ++k) arena[k] = bloomFinite(lookBuf[k]);
    const int nLev = halLevelCount(W, H);
    for (int L = 1; L < nLev; ++L) {
        int sw, sh, so, dw, dh, doff;
        halLevelInfo(W, H, L - 1, sw, sh, so);
        halLevelInfo(W, H, L,     dw, dh, doff);
        for (int y = 0; y < dh; ++y)
            for (int x = 0; x < dw; ++x) {
                float v[3];
                halDecimatePixel(arena, so, sw, sh, x, y, v);
                const size_t o = (static_cast<size_t>(doff) + static_cast<size_t>(y) * dw + x) * 3;
                arena[o + 0] = v[0]; arena[o + 1] = v[1]; arena[o + 2] = v[2];
            }
    }
    const float sig = softSigmaPx(H);
    for (int L = nLev - 1; L >= 0; --L) {
        int lw, lh, off;
        halLevelInfo(W, H, L, lw, lh, off);
        for (int y = 0; y < lh; ++y)
            for (int x = 0; x < lw; ++x) {
                float v[3];
                halAccumPixel(arena, W, H, L, nLev, sig,
                              kHalCoreFall, kSoftSkirtFall, x, y, v);
                const size_t o = (static_cast<size_t>(off) + static_cast<size_t>(y) * lw + x) * 3;
                arena[o + 0] = v[0]; arena[o + 1] = v[1]; arena[o + 2] = v[2];
            }
    }
    const float inv = 1.0f / halWeightSum(nLev, sig, kHalCoreFall, kSoftSkirtFall);
    for (size_t k = 0; k < n0; ++k) scat[k] = arena[k] * inv;
}

// `stockLut` is the loaded stock's SpeakStockTables buffer; it is read only
// in Stock LUT mode (stockMode != 0) and may be null otherwise.
inline void speakFrame(const float* src, int W, int H, const SpeakParams& pr, float* dst,
                       const float* stockLut = nullptr)
{
    // Heap, not stack: SPEAK_STATS_UINTS is 36994 uints = ~148 KB, which is at
    // or past the default stack limit on some hosts' worker threads.
    std::vector<uint32_t> stats(SPEAK_STATS_UINTS, 0u);

    // Softening (M3) blurs the look, so it builds its pyramid on that field
    // first. The per-pixel look is recomputed in processPixel rather than read
    // back from this buffer — a pure function of the same inputs, so the two
    // cannot disagree, and the GPU ports keep the same shape.
    std::vector<float> arena, lookBuf, softScat;
    const bool soft = softActive(pr);
    if (soft) {
        lookBuf.assign(static_cast<size_t>(W) * H * 3, 0.0f);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const size_t i = (static_cast<size_t>(y) * W + x) * 4;
                const size_t j = (static_cast<size_t>(y) * W + x) * 3;
                float lr, lg, lb;
                lookLinear(src[i + 0], src[i + 1], src[i + 2], pr, stockLut, lr, lg, lb);
                lookBuf[j + 0] = lr; lookBuf[j + 1] = lg; lookBuf[j + 2] = lb;
            }
        arena.assign(static_cast<size_t>(halArenaPixels(W, H)) * 3, 0.0f);
        softScat.assign(static_cast<size_t>(W) * H * 3, 0.0f);
        buildSoftScatter(lookBuf.data(), W, H, pr, arena.data(), softScat.data());
    }
    const float* ss = soft ? softScat.data() : nullptr;

    computeStats(src, ss, W, H, pr, stockLut, stats.data());   // measure the frame, then render
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const size_t j = (static_cast<size_t>(y) * W + x) * 3;
            float oR, oG, oB;
            processPixel(src[i + 0], src[i + 1], src[i + 2],
                         ss ? ss[j + 0] : 0.0f, ss ? ss[j + 1] : 0.0f, ss ? ss[j + 2] : 0.0f,
                         x, y, W, H, pr, stats.data(), stockLut, oR, oG, oB);
            dst[i + 0] = oR;
            dst[i + 1] = oG;
            dst[i + 2] = oB;
            dst[i + 3] = src[i + 3];   // alpha passes through
        }
    }
}

// A canonical "Neutral" gray-balanced profile: three identical channels, a mild
// negative + a stronger print, zero printer lights. Neutral-preserving by
// construction (identical channels => equal outputs for equal inputs). Built-in
// stock families and Shoot-a-Chart calibration emit the SAME struct.
static inline SpeakProfile neutralProfile()
{
    // The negative and print stages are registered so that 18% gray (stops=0)
    // lands in the STRAIGHT region of BOTH curves: the negative maps gray to
    // D_neg ~= 1.05, and the print's speed point is set below that print
    // exposure so gray sits mid-straight on the print (full print gamma). The
    // product neg_gamma * print_gamma gives the ~1.5 system gamma of a film
    // print. Printer lights slide this operating point at use time.
    SpeakProfile p;
    for (int c = 0; c < 3; ++c) {
        p.negDmin[c] = 0.15f; p.negDmax[c] = 2.90f; p.negGamma[c] = 0.62f;
        p.negToe[c]  = 2.5f;  p.negShoulder[c] = 2.5f; p.negSpeed[c] = -1.5f;
        p.prnDmin[c] = 0.10f; p.prnDmax[c] = 3.30f; p.prnGamma[c] = 2.60f;
        p.prnToe[c]  = 3.5f;  p.prnShoulder[c] = 2.2f; p.prnSpeed[c] = -1.75f;
        p.printerLights[c] = 0.0f;
        p.subSat[c] = 0.0f; p.subSatKnee[c] = 0.0f;   // 0 = subtractive color off / knee disabled
        p.splitShadow[c] = 0.0f; p.splitHigh[c] = 0.0f;
    }
    for (int k = 0; k < 9; ++k) p.dyeCouple[k] = 0.0f;
    p.printerMaster = 0.0f;
    p.splitPivot = 0.0f; p.splitBalance = 0.5f;
    p.systemGamma = 1.6f; p.residualLUT = 0; p.profileVersion = 2; p._pad0 = 0;
    return p;
}

// ---------------------------------------------------------------------------
// STOCK PRESETS (v1.0, SPEC-1.0 §3) — tone-spine starting points.
//
// Three behavioural families shaped from PUBLISHED sensitometry (data-sheet
// H&D curve families: modern camera negatives publish gamma ~0.5-0.6 with
// long straight-line latitude; classic release-print curves publish gamma
// ~2.6-3.1 with hard toes; reversal stocks publish overall gamma ~1.7-1.9
// with deep Dmax and abrupt shoulders). No commercial profile is cloned and
// no trademarked stock is named — these are FAMILY SHAPES, stated as such,
// gray-balanced by construction (identical channels). The UI macro handles
// (contrast / shoulder / toe / printer lights) are written by the plugin on
// preset selection, so the preset is transparent: the user SEES the handles
// move and can trim from there. Gated: G46 (neutrality, monotonicity, gray
// operating point, measured system gamma per family).
// ---------------------------------------------------------------------------
#define SPEAK_STOCK_NEUTRAL   0
#define SPEAK_STOCK_LATITUDE  1   // modern negative: long latitude, soft knee
#define SPEAK_STOCK_PUNCH     2   // classic punchy print: hard toe, fast climb
#define SPEAK_STOCK_CHROME    3   // reversal-like: steep, deep, unforgiving

static inline SpeakProfile stockProfile(int preset)
{
    SpeakProfile p = neutralProfile();
    switch (preset) {
    default:
        break;
    case SPEAK_STOCK_LATITUDE:
        // Modern camera negative + standard print: the negative carries the
        // latitude (low gamma, gentle shoulder far out), the print carries
        // the contrast. The SOFTEST family — measured system gamma 1.15 at
        // gray (the whole point of latitude is a flatter, wider curve). Gray
        // sits at the local-gamma peak (G46, gray/peak 0.99).
        for (int c = 0; c < 3; ++c) {
            p.negGamma[c] = 0.58f; p.negShoulder[c] = 1.6f; p.negToe[c] = 2.0f;
            p.negDmax[c] = 3.10f;  p.negSpeed[c] = -1.8f;
            p.prnGamma[c] = 2.65f; p.prnShoulder[c] = 1.9f; p.prnToe[c] = 3.0f;
        }
        p.systemGamma = 1.15f;
        break;
    case SPEAK_STOCK_PUNCH:
        // Classic negative through a punchy release print: harder print toe
        // (published classic print curves), quicker shoulder. Measured system
        // gamma 1.69 at gray, gray at the peak (G46, gray/peak 0.99).
        for (int c = 0; c < 3; ++c) {
            p.negGamma[c] = 0.69f; p.negShoulder[c] = 2.6f; p.negToe[c] = 2.8f;
            p.prnGamma[c] = 2.70f; p.prnShoulder[c] = 2.6f; p.prnToe[c] = 5.0f;
            p.prnDmax[c] = 3.40f;
        }
        p.systemGamma = 1.69f;
        break;
    case SPEAK_STOCK_CHROME:
        // Reversal-like: one unforgiving stage in spirit — here the mild
        // negative leaves the print to do the work. The STEEPEST family —
        // measured system gamma 1.79 at gray, deep Dmax, abrupt shoulder, the
        // classic chrome shadow drop. Gray sits just below the local-gamma
        // peak (G46, gray/peak 0.97 — chrome IS shoulder-heavy at gray).
        for (int c = 0; c < 3; ++c) {
            p.negGamma[c] = 0.70f; p.negShoulder[c] = 3.2f; p.negToe[c] = 3.0f;
            p.prnGamma[c] = 2.78f; p.prnShoulder[c] = 3.4f; p.prnToe[c] = 6.0f;
            p.prnDmax[c] = 3.60f;  p.prnSpeed[c] = -1.65f;
        }
        p.systemGamma = 1.79f;
        break;
    }
    return p;
}

// The UI macro-handle values each preset writes (plugin-side, on selection):
// contrast is a trim on the preset's own print gamma, so it resets to 1;
// shoulder and toe SET the print curve absolutely, so they carry the
// preset's values. Kept beside stockProfile so the two cannot drift.
static inline void stockHandleDefaults(int preset, float& contrast,
                                       float& shoulder, float& toe)
{
    const SpeakProfile p = stockProfile(preset);
    contrast = 1.0f;
    shoulder = p.prnShoulder[0];
    toe      = p.prnToe[0];
}

} // namespace speakcore

#endif // OPENNR_SPEAK_CORE_H
