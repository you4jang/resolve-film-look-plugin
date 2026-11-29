// Speak — CPU gate suite. Validates the density-spine math against the Phase-1
// control arms BEFORE the GPU ports:
//   G1 struct layout parity (the cardinal-rule layout check)
//   G2 color-management round-trip is lossless (the CST scaffold gate)
//   G3 identity at default (strength 0 => bit-exact pass-through)
//   G4 neutral-in => neutral-out is exact for a gray-balanced profile
//   G5 H&D curve + tone scale are monotone
//   G6 gray pivots to gray (18% in => 18% out) by construction
//   G7 the on-screen scope curve is sampled from the production kernel
//      (plot == pixels)
//
// Build:
//   c++ -O2 -std=c++14 -I../plugin test_speak.cpp -o test_speak && ./test_speak

#include <cstdio>
#include <cstddef>
#include <cmath>
#include <vector>
#include <cstdint>

#include "speak_core.h"

using namespace speakcore;

static int g_fail = 0;
// Gates that probe the pixel transform directly pass an empty stats block (the
// scope is off in those cases, so it is never read).
static uint32_t kNoStats[SPEAK_STATS_UINTS] = { 0 };
static void check(bool ok, const char* name, const char* detail = "")
{
    printf("  [%s] %s %s\n", ok ? "PASS" : "FAIL", name, detail);
    if (!ok) g_fail++;
}

// ----------------------------------------------------------------- G1 layout
static void gateLayout()
{
    printf("G1 struct layout parity\n");
    // All-4-byte-field invariant: sizeof must equal the field count * 4.
    const size_t profFields = 82;   // see SpeakParams.h; keep in sync (+3 hal +5 grain +3 bloom +2 vign +2 weave)
    // v1.0: 16 v0.3 runtime fields + matteKeyMissing + statusStrip +
    // statusText[28] = 46 ahead of the profile, then maskExternal after it,
    // then the 7 M2 stock fields (stockMode .. stockPrintInv), then the 6 M3
    // fields (exposure .. chromaAb), then the 3 M4 group enables
    // (enableHalation, enableDiffusion, enableTemporal).
    const size_t parFields  = 47 + 7 + 6 + 3 + profFields;
    check(sizeof(float) == 4 && sizeof(int) == 4, "float/int are 4 bytes");
    check(sizeof(SpeakProfile) == profFields * 4, "sizeof(SpeakProfile)==328",
          (std::to_string(sizeof(SpeakProfile))).c_str());
    check(sizeof(SpeakParams) == parFields * 4, "sizeof(SpeakParams)==580",
          (std::to_string(sizeof(SpeakParams))).c_str());
    check(offsetof(SpeakParams, profile) == 46 * 4, "profile offset==184",
          (std::to_string(offsetof(SpeakParams, profile))).c_str());
    check(offsetof(SpeakParams, matteSource) == 14 * 4, "matteSource offset==56",
          (std::to_string(offsetof(SpeakParams, matteSource))).c_str());
    check(offsetof(SpeakParams, statusText) == 18 * 4, "statusText offset==72",
          (std::to_string(offsetof(SpeakParams, statusText))).c_str());
    check(offsetof(SpeakParams, maskExternal) == 128 * 4, "maskExternal offset==512",
          (std::to_string(offsetof(SpeakParams, maskExternal))).c_str());
    check(offsetof(SpeakParams, stockMode) == 129 * 4, "stockMode offset==516",
          (std::to_string(offsetof(SpeakParams, stockMode))).c_str());
    check(offsetof(SpeakParams, stockPrintInv) == 135 * 4, "stockPrintInv offset==540",
          (std::to_string(offsetof(SpeakParams, stockPrintInv))).c_str());
    check(offsetof(SpeakParams, exposure) == 136 * 4, "exposure offset==544",
          (std::to_string(offsetof(SpeakParams, exposure))).c_str());
    check(offsetof(SpeakParams, flickerAmount) == 138 * 4, "flickerAmount offset==552",
          (std::to_string(offsetof(SpeakParams, flickerAmount))).c_str());
    check(offsetof(SpeakParams, chromaAb) == 141 * 4, "chromaAb offset==564",
          (std::to_string(offsetof(SpeakParams, chromaAb))).c_str());
    check(offsetof(SpeakParams, enableHalation) == 142 * 4, "enableHalation offset==568",
          (std::to_string(offsetof(SpeakParams, enableHalation))).c_str());
    check(offsetof(SpeakParams, enableTemporal) == 144 * 4, "enableTemporal offset==576",
          (std::to_string(offsetof(SpeakParams, enableTemporal))).c_str());
    // A few anchor offsets the GPU struct declarations must match.
    check(offsetof(SpeakProfile, printerLights) == 18 * 4, "printerLights offset==72");
    check(offsetof(SpeakProfile, prnDmin) == 22 * 4, "prnDmin offset==88");
    check(offsetof(SpeakProfile, dyeCouple) == 40 * 4, "dyeCouple offset==160");
    check(offsetof(SpeakProfile, grainRough) == 68 * 4, "grainRough offset==272",
          (std::to_string(offsetof(SpeakProfile, grainRough))).c_str());
    check(offsetof(SpeakProfile, grainSoft) == 69 * 4, "grainSoft offset==276",
          (std::to_string(offsetof(SpeakProfile, grainSoft))).c_str());
    check(offsetof(SpeakProfile, grainColor) == 70 * 4, "grainColor offset==280",
          (std::to_string(offsetof(SpeakProfile, grainColor))).c_str());
    check(offsetof(SpeakProfile, bloomAmount) == 71 * 4, "bloomAmount offset==284",
          (std::to_string(offsetof(SpeakProfile, bloomAmount))).c_str());
    check(offsetof(SpeakProfile, vignAmount) == 74 * 4, "vignAmount offset==296",
          (std::to_string(offsetof(SpeakProfile, vignAmount))).c_str());
    check(offsetof(SpeakProfile, weaveAmount) == 76 * 4, "weaveAmount offset==304",
          (std::to_string(offsetof(SpeakProfile, weaveAmount))).c_str());
    check(offsetof(SpeakProfile, systemGamma) == 78 * 4, "systemGamma offset==312",
          (std::to_string(offsetof(SpeakProfile, systemGamma))).c_str());
}

// ------------------------------------------------------------ G2 round-trip
static void gateRoundTrip()
{
    printf("G2 color-management round-trip is lossless\n");
    const int spaces[] = { SPEAK_CS_DWG_INTERMEDIATE, SPEAK_CS_REC709_G24,
                           SPEAK_CS_ACESCCT, SPEAK_CS_LINEAR };
    for (int si = 0; si < 4; ++si) {
        const int cs = spaces[si];
        float maxErr = 0.0f;
        for (int i = 0; i <= 4000; ++i) {
            const float L = std::pow(10.0f, -4.0f + 8.0f * (i / 4000.0f)); // 1e-4..1e4
            const float v = encodeFromLinear(cs, L);
            const float L2 = decodeToLinear(cs, v);
            const float rel = std::fabs(L2 - L) / (std::fabs(L) + 1e-6f);
            if (rel > maxErr) maxErr = rel;
        }
        char buf[64]; snprintf(buf, sizeof(buf), "cs=%d maxRelErr=%.2e", cs, maxErr);
        check(maxErr < 1e-4f, "encode->decode round-trips", buf);
    }
    // Verify DI continuity at the segment cut (encode branches must meet).
    const float aLin = kDI_LIN_CUT * kDI_M;
    const float aLog = (std::log2(kDI_LIN_CUT + kDI_A) + kDI_B) * kDI_C;
    check(std::fabs(aLin - aLog) < 2e-4f, "DI encode is continuous at the cut");
}

// ----------------------------------------------------------- G3 identity
static void gateIdentity()
{
    printf("G3 identity at default (strength 0)\n");
    SpeakParams pr = {};
    pr.inputColorSpace = SPEAK_CS_DWG_INTERMEDIATE;
    pr.enableTone = 1;
    pr.strength = 0.0f;               // default: no look
    pr.profile = neutralProfile();
    // A deterministic pseudo-random-ish tile of values.
    const int W = 17, H = 11;
    std::vector<float> src(W * H * 4), dst(W * H * 4);
    for (int i = 0; i < W * H * 4; ++i)
        src[i] = std::fmod(std::sin(i * 12.9898f) * 43758.5453f, 1.0f) * 0.5f + 0.5f;
    speakFrame(src.data(), W, H, pr, dst.data());
    float maxAbs = 0.0f;
    for (int i = 0; i < W * H * 4; ++i)
        maxAbs = std::fmax(maxAbs, std::fabs(dst[i] - src[i]));
    check(maxAbs == 0.0f, "strength 0 => bit-exact pass-through",
          (std::string("maxAbs=") + std::to_string(maxAbs)).c_str());

    // enableTone 0 with strength 1 is also identity.
    pr.strength = 1.0f; pr.enableTone = 0;
    speakFrame(src.data(), W, H, pr, dst.data());
    maxAbs = 0.0f;
    for (int i = 0; i < W * H * 4; ++i) maxAbs = std::fmax(maxAbs, std::fabs(dst[i] - src[i]));
    check(maxAbs == 0.0f, "enableTone 0 => bit-exact pass-through");

    // v1.0 invariant: the NEW surfaces cannot break identity. Here the status
    // strip is forced ON (the ship default is OFF since M0 — ON is the harder
    // case) and a stock family is selected — but with no stage
    // active (and no composed text) the frame must still be bit-exact. This is
    // the audit's identity concern, made a gate that can fail: if the strip
    // ever drew at idle, or a stock preset leaked into the identity branch,
    // maxAbs != 0 here.
    SpeakParams pv = {};
    pv.inputColorSpace = SPEAK_CS_DWG_INTERMEDIATE;
    pv.enableTone = 1; pv.strength = 0.0f;
    pv.enableGrain = 1; pv.profile.grainAmount = 0.0f;   // grain enabled, amount 0
    pv.statusStrip = 1;                                   // strip ON (worst case; ships OFF)
    pv.matteSource = SPEAK_MATTE_OFF;
    pv.profile = stockProfile(SPEAK_STOCK_PUNCH);         // a non-neutral family selected
    speakFrame(src.data(), W, H, pv, dst.data());
    maxAbs = 0.0f;
    for (int i = 0; i < W * H * 4; ++i) maxAbs = std::fmax(maxAbs, std::fabs(dst[i] - src[i]));
    check(maxAbs == 0.0f, "strip forced on, stock selected, all stages off => identity",
          (std::string("maxAbs=") + std::to_string(maxAbs)).c_str());
}

// ----------------------------------------------------------- G4 neutral
static void gateNeutral()
{
    printf("G4 neutral-in => neutral-out is exact (gray-balanced profile)\n");
    SpeakProfile p = neutralProfile();
    float maxChroma = 0.0f;
    for (int i = 0; i <= 500; ++i) {
        const float lin = std::pow(10.0f, -3.0f + 5.0f * (i / 500.0f)); // 1e-3..1e2
        const float oR = toneChannel(lin, 0, p);
        const float oG = toneChannel(lin, 1, p);
        const float oB = toneChannel(lin, 2, p);
        maxChroma = std::fmax(maxChroma, std::fmax(std::fabs(oR - oG), std::fabs(oG - oB)));
    }
    check(maxChroma < 1e-6f, "R==G==B out for R==G==B in",
          (std::string("maxChroma=") + std::to_string(maxChroma)).c_str());
}

// ----------------------------------------------------------- G5 monotone
static void gateMonotone()
{
    printf("G5 H&D curve + tone scale are monotone\n");
    SpeakProfile p = neutralProfile();
    // H&D curve monotone in logH.
    float prev = -1e30f; bool mono = true;
    for (int i = 0; i <= 6000; ++i) {
        const float logH = -6.0f + 12.0f * (i / 6000.0f);
        const float D = hdCurve(logH, p.negDmin[0], p.negDmax[0], p.negGamma[0],
                                p.negToe[0], p.negShoulder[0], p.negSpeed[0]);
        if (D < prev - 1e-6f) { mono = false; break; }
        prev = D;
    }
    check(mono, "hdCurve is non-decreasing in logH");

    // Full tone scale monotone in scene-linear.
    prev = -1e30f; mono = true;
    for (int i = 0; i <= 6000; ++i) {
        const float lin = std::pow(10.0f, -4.0f + 8.0f * (i / 6000.0f));
        const float o = toneChannel(lin, 0, p);
        if (o < prev - 1e-7f) { mono = false; break; }
        prev = o;
    }
    check(mono, "toneChannel is non-decreasing in scene-linear");

    // The curve is a real S (has contrast), not a straight identity. Measure
    // the mid-gray slope over a tight +/-0.25 stop window (the design contrast;
    // a wide window dips into toe/shoulder and reads lower, as real film does).
    const float dS = 0.25f;
    const float sysGamma = (std::log2(toneChannel(k18Gray * std::exp2(dS), 0, p) / k18Gray) -
                            std::log2(toneChannel(k18Gray * std::exp2(-dS), 0, p) / k18Gray)) / (2.0f * dS);
    char buf[48]; snprintf(buf, sizeof(buf), "systemGamma~%.2f", sysGamma);
    check(sysGamma > 1.15f && sysGamma < 2.4f, "system gamma is filmic (~1.6)", buf);
}

// ----------------------------------------------------------- G6 gray pivot
static void gateGrayPivot()
{
    printf("G6 gray pivots to gray (18%% in => 18%% out)\n");
    SpeakProfile p = neutralProfile();
    // Also test an intentionally un-balanced (per-channel) profile: the pivot
    // is per-channel, so gray still maps to 0.18 on every channel.
    p.negGamma[0] = 0.70f; p.prnGamma[2] = 2.9f; p.negSpeed[1] = -2.2f;
    float maxErr = 0.0f;
    for (int ch = 0; ch < 3; ++ch)
        maxErr = std::fmax(maxErr, std::fabs(toneChannel(k18Gray, ch, p) - k18Gray));
    check(maxErr < 1e-5f, "each channel maps 0.18 -> 0.18",
          (std::string("maxErr=") + std::to_string(maxErr)).c_str());
}

// ----------------------------------------------------------- G7 scope==kernel
static void gateScopeMatchesKernel()
{
    printf("G7 scope curve tracks the pixels at every strength (plot == pixels)\n");
    SpeakProfile prof = neutralProfile();
    prof.negGamma[0] = 0.66f; prof.prnGamma[1] = 2.7f;  // non-trivial, per-channel
    const float strengths[] = { 0.0f, 0.5f, 1.0f };     // incl. identity (s=0)
    float maxErr = 0.0f;
    for (int si = 0; si < 3; ++si) {
        SpeakParams pr = {};
        pr.inputColorSpace = SPEAK_CS_DWG_INTERMEDIATE;
        pr.enableTone = 1; pr.strength = strengths[si]; pr.viewMode = SPEAK_VIEW_RESULT;
        pr.scopeHD = 0;                                  // measure the transform, not the overlay
        pr.profile = prof;
        for (int i = 0; i <= 200; ++i) {
            const float inStops = -6.0f + 12.0f * (i / 200.0f);
            const float lin = k18Gray * std::exp2(inStops);
            const float enc = diEncode(lin);
            float oR, oG, oB;
            processPixel(enc, enc, enc, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 4, 4, 100, 100, pr, kNoStats, nullptr, 1, oR, oG, oB); // the REAL pixel path
            for (int ch = 0; ch < 3; ++ch) {
                const float scopeOut = scopeYStops(inStops, ch, pr, nullptr);
                const float outCh = (ch == 0) ? oR : (ch == 1) ? oG : oB;
                const float pxLin = decodeToLinear(pr.inputColorSpace, outCh);
                const float pxStops = std::log2((pxLin < kLinTiny ? kLinTiny : pxLin) / k18Gray);
                maxErr = std::fmax(maxErr, std::fabs(scopeOut - pxStops));
            }
        }
    }
    // Bounded by the CST encode/decode round-trip (~1e-6), not a scope discrepancy.
    check(maxErr < 1e-4f, "scope value == pixel value at every strength",
          (std::string("maxErr=") + std::to_string(maxErr)).c_str());
}

// -------------------------------------------------------------- G8 bake CST
static void gateBakeCST()
{
    printf("G8 Bake-to-Rec.709 CST scaffold (neutral-identity + round-trip)\n");
    SpeakParams pr = {};
    pr.inputColorSpace = SPEAK_CS_DWG_INTERMEDIATE;
    pr.outputMode = SPEAK_OUT_BAKE_REC709;
    pr.enableTone = 0; pr.strength = 0.0f;      // pure CST, no look
    pr.profile = neutralProfile();

    // Neutral in -> neutral out: a DWG gray ramp bakes to Rec.709 with equal
    // channels (bounded by the published matrix's own rounding).
    float maxChroma = 0.0f;
    for (int i = 0; i <= 400; ++i) {
        const float lin = std::pow(10.0f, -3.0f + 5.0f * (i / 400.0f));
        const float enc = diEncode(lin);
        float oR, oG, oB;
        processPixel(enc, enc, enc, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 4, 4, 100, 100, pr, kNoStats, nullptr, 1, oR, oG, oB);
        maxChroma = std::fmax(maxChroma, std::fmax(std::fabs(oR - oG), std::fabs(oG - oB)));
    }
    check(maxChroma < 2e-3f, "DWG neutral bakes to Rec.709 neutral",
          (std::string("maxChroma=") + std::to_string(maxChroma)).c_str());

    // 18% gray bakes to the correct Rec.709 code value (pow(0.18, 1/2.4)).
    {
        const float enc = diEncode(k18Gray);
        float oR, oG, oB;
        processPixel(enc, enc, enc, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 4, 4, 100, 100, pr, kNoStats, nullptr, 1, oR, oG, oB);
        const float expect = std::pow(k18Gray, 1.0f / 2.4f);
        check(std::fabs(oR - expect) < 3e-3f, "18% gray -> correct Rec.709 code",
              (std::string("got=") + std::to_string(oR) + " want=" + std::to_string(expect)).c_str());
    }

    // Round-trip DWG-linear -> Rec.709-linear -> DWG-linear ~ identity (proves
    // the forward matrices are internally consistent).
    const float XYZ_to_DWG[9] = {
        1.51667205f,-0.28147806f,-0.14696364f,
       -0.46491710f, 1.25142377f, 0.17488461f,
        0.06484904f, 0.10913935f, 0.76141462f };
    const float Rec709_to_XYZ[9] = {
        0.41245643f, 0.35757608f, 0.18043748f,
        0.21267285f, 0.71515217f, 0.07217500f,
        0.01933390f, 0.11919203f, 0.95030407f };
    const float cols[4][3] = { {0.2f,0.2f,0.2f}, {0.4f,0.1f,0.05f}, {0.05f,0.3f,0.2f}, {0.6f,0.5f,0.1f} };
    float maxErr = 0.0f;
    for (int t = 0; t < 4; ++t) {
        float rr, rg, rb;
        gamutToRec709Lin(SPEAK_CS_DWG_LINEAR, cols[t][0], cols[t][1], cols[t][2], rr, rg, rb);
        float X, Y, Z, br, bg, bb;
        mul3(Rec709_to_XYZ, rr, rg, rb, X, Y, Z);
        mul3(XYZ_to_DWG, X, Y, Z, br, bg, bb);
        maxErr = std::fmax(maxErr, std::fmax(std::fabs(br - cols[t][0]),
                           std::fmax(std::fabs(bg - cols[t][1]), std::fabs(bb - cols[t][2]))));
    }
    check(maxErr < 1e-4f, "DWG->Rec.709->DWG round-trips",
          (std::string("maxErr=") + std::to_string(maxErr)).c_str());
}

// ------------------------------------------------------ G9 view delivery CST
static void gateViewDelivery()
{
    printf("G9 view overrides deliver through the output CST\n");
    const float encGray = diEncode(k18Gray);              // DI 18% gray ~= 0.336
    const float rec709Gray = std::pow(k18Gray, 1.0f / 2.4f); // Rec.709 ~= 0.489

    // Bake + Input view: shows the input DELIVERED to Rec.709 (no look) — a
    // valid "before" in the same space as the result, NOT the raw DI buffer
    // (that would put the two Split halves in different color spaces).
    SpeakParams pr = {};
    pr.inputColorSpace = SPEAK_CS_DWG_INTERMEDIATE;
    pr.outputMode = SPEAK_OUT_BAKE_REC709;
    pr.enableTone = 1; pr.strength = 1.0f;                // look on, but Input shows input w/o look
    pr.viewMode = SPEAK_VIEW_INPUT;
    pr.profile = neutralProfile();
    float oR, oG, oB;
    processPixel(encGray, encGray, encGray, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 4, 4, 100, 100, pr, kNoStats, nullptr, 1, oR, oG, oB);
    check(std::fabs(oR - rec709Gray) < 3e-3f, "bake+Input shows input in Rec.709",
          (std::string("got=") + std::to_string(oR) + " want=" + std::to_string(rec709Gray)).c_str());
    check(std::fabs(oR - encGray) > 0.1f, "bake+Input is NOT the raw DI buffer");

    // Working + Input view: bit-exact raw input pass-through.
    pr.outputMode = SPEAK_OUT_WORKING;
    processPixel(encGray, encGray, encGray, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 4, 4, 100, 100, pr, kNoStats, nullptr, 1, oR, oG, oB);
    check(oR == encGray, "working+Input is bit-exact raw input");

    // Bake + Split: left half (input) and right half (result) share Rec.709 —
    // the left-half pixel equals the delivered input, the right-half is baked.
    pr.outputMode = SPEAK_OUT_BAKE_REC709; pr.viewMode = SPEAK_VIEW_SPLIT;
    float lR, lG, lB, rR, rG, rB;
    processPixel(encGray, encGray, encGray, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 10, 4, 100, 100, pr, kNoStats, nullptr, 1, lR, lG, lB);  // x<W/2 -> input
    processPixel(encGray, encGray, encGray, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 90, 4, 100, 100, pr, kNoStats, nullptr, 1, rR, rG, rB);  // x>=W/2 -> result
    check(std::fabs(lR - rec709Gray) < 3e-3f, "bake+Split left half is delivered input (Rec.709)");
    check(std::fabs(rR - rec709Gray) < 6e-3f, "bake+Split right half is result (Rec.709, same space)");
}

// ------------------------------------------------- G12..G16 halation / pyramid
//
// These are BEHAVIOURAL gates, not parity gates. The scatter pyramid is the kind
// of module where every backend can agree on the same wrong answer (lesson L3):
// a wrong sigma ladder, a leaked normalisation, a threshold applied after the
// downsample, or a scatter-blind density scope would all keep parity green at
// ~2e-5 while shipping a wrong halo. Each gate below is written so that it FAILS
// on a specific plausible defect, and several assert the failure explicitly.

// Render a frame's scatter field through the real production builder.
static void buildScatterFor(const std::vector<float>& src, int W, int H,
                            const SpeakParams& pr, std::vector<float>& scat)
{
    std::vector<float> arena(static_cast<size_t>(halArenaPixels(W, H)) * 3, 0.0f);
    scat.assign(static_cast<size_t>(W) * H * 3, 0.0f);
    buildHalScatter(src.data(), W, H, pr, arena.data(), scat.data());
}
// A linear-space frame with a single bright impulse at the centre.
static std::vector<float> impulseFrame(int W, int H, float v)
{
    std::vector<float> f(static_cast<size_t>(W) * H * 4, 0.0f);
    const size_t i = ((static_cast<size_t>(H / 2)) * W + (W / 2)) * 4;
    f[i + 0] = v; f[i + 1] = v; f[i + 2] = v; f[i + 3] = 1.0f;
    return f;
}
static SpeakParams halParams(int cs, float amount, float radius, float thresh)
{
    SpeakParams pr = {};
    pr.inputColorSpace = cs;
    pr.outputMode = SPEAK_OUT_WORKING;
    pr.strength = 1.0f;
    pr.viewMode = SPEAK_VIEW_RESULT;
    pr.enableTone = 1; pr.enableDye = 1; pr.enableSplit = 1; pr.enableOptics = pr.enableHalation = pr.enableDiffusion = pr.enableTemporal = 1;
    pr.profile = neutralProfile();
    pr.profile.halAmount = amount;
    pr.profile.halRadius = radius;
    pr.profile.halThresh = thresh;
    return pr;
}

static void gateHalIdentity()
{
    printf("G12 halation identity + the enable gates\n");
    const int W = 64, H = 64;
    std::vector<float> src(static_cast<size_t>(W) * H * 4);
    for (size_t i = 0; i < src.size(); i += 4) {
        src[i + 0] = 0.3f + 0.5f * ((i / 4) % 7) / 7.0f;
        src[i + 1] = 0.9f; src[i + 2] = 0.2f; src[i + 3] = 1.0f;
    }
    std::vector<float> a(src.size()), b(src.size());

    // amount 0 must be BIT-EXACT with the pre-halation path.
    SpeakParams p0 = halParams(SPEAK_CS_LINEAR, 0.0f, 1.0f, 0.6f);
    SpeakParams p1 = halParams(SPEAK_CS_LINEAR, 0.8f, 1.0f, 0.6f);
    speakFrame(src.data(), W, H, p0, a.data());
    speakFrame(src.data(), W, H, p1, b.data());
    float maxD = 0.0f;
    for (size_t i = 0; i < a.size(); ++i) maxD = std::fmax(maxD, std::fabs(a[i] - b[i]));
    check(maxD > 1e-4f, "G12a halation at amount 0.8 actually CHANGES the frame (not a no-op)",
          (std::string("maxDelta=") + std::to_string(maxD)).c_str());

    // enableHalation off must be bit-exact with amount 0 — the toggle must be real.
    SpeakParams p2 = p1; p2.enableHalation = 0;
    speakFrame(src.data(), W, H, p2, b.data());
    float mx = 0.0f;
    for (size_t i = 0; i < a.size(); ++i) mx = std::fmax(mx, std::fabs(a[i] - b[i]));
    check(mx == 0.0f, "G12b enableHalation=0 is BIT-EXACT with amount 0",
          (std::string("maxAbs=") + std::to_string(mx)).c_str());

    // strength 0 must stay bit-exact identity WITH halation cranked. This is the
    // trap: injecting into the dry side of the lerp would leave raw scatter added
    // in linear with no curve downstream — the end-chain overlay the arm rejected.
    SpeakParams p3 = halParams(SPEAK_CS_LINEAR, 1.0f, 2.0f, 0.6f);
    p3.strength = 0.0f; p3.enableDye = 0; p3.enableSplit = 0;
    speakFrame(src.data(), W, H, p3, b.data());
    float mi = 0.0f;
    for (size_t i = 0; i < src.size(); ++i) mi = std::fmax(mi, std::fabs(src[i] - b[i]));
    check(mi == 0.0f, "G12c strength 0 stays BIT-EXACT identity with halation at full",
          (std::string("maxAbs=") + std::to_string(mi)).c_str());

    // halRadius 0 must not produce NaN (the sigma floor).
    SpeakParams p4 = halParams(SPEAK_CS_LINEAR, 1.0f, 0.0f, 0.6f);
    speakFrame(src.data(), W, H, p4, b.data());
    bool finite = true;
    for (size_t i = 0; i < b.size(); ++i) if (!std::isfinite(b[i])) finite = false;
    check(finite, "G12d halRadius=0 renders finite (the sigma floor holds)");
}

// Half-width at half maximum of the scatter PSF, along +x from an impulse at the
// centre. HWHM, not the second moment: the mixture's skirt is a power law, so
// <r^2> is dominated by the widest level and estimates nothing about the halo's
// actual size (the first version of G13 made exactly that mistake and failed on
// correct code).
static double halHWHM(int W, int H, float radiusPct)
{
    std::vector<float> src = impulseFrame(W, H, 4000.0f);
    SpeakParams pr = halParams(SPEAK_CS_LINEAR, 1.0f, radiusPct, 0.6f);
    std::vector<float> scat;
    buildScatterFor(src, W, H, pr, scat);
    auto at = [&](int x) { return static_cast<double>(scat[(static_cast<size_t>(H / 2) * W + x) * 3]); };
    const double peak = at(W / 2);
    if (peak <= 0.0) return 0.0;
    for (int x = W / 2; x < W - 1; ++x)
        if (at(x) <= peak * 0.5) {   // linear interpolation onto the half-max crossing
            const double a = at(x - 1), b = at(x);
            const double t = (a - peak * 0.5) / ((a - b) + 1e-30);
            return (x - 1) + t - W / 2.0;
        }
    return -1.0;
}

static void gateHalRadiusContract()
{
    printf("G13 the halo's size tracks the Radius control (the shipped contract)\n");
    // WHAT THIS PINS: the tooltip promises Radius is "how far the light spreads,
    // as a percentage of frame HEIGHT". So the PSF's half-width must be LINEAR in
    // halRadius with a fixed constant. That is the user-facing contract, and an
    // octave error in the level ladder — which nothing else in the suite would
    // notice, and parity never would — breaks it.
    //
    // This replaced a gate that measured one arena level at a time. That premise
    // died with the coarse-to-fine accumulate: buildHalScatter now accumulates IN
    // PLACE, so after it returns arena[L] holds the accumulated mixture, not the
    // raw decimated level. The gate caught its own obsolescence (it read a level-1
    // sigma of 18.17 against a nominal 1.19) rather than silently measuring the
    // wrong thing.
    // TWO honest limits, both measured, neither claimed away:
    //  1. A SMALL-SIGMA FLOOR. HWHM/sigma converges to ~0.95 from below as sigma
    //     grows (0.59 at sigma 1.3 px -> 0.95 at 20 px, at CONSTANT fractional
    //     level position, so it is not an octave error). A pyramid cannot resolve
    //     a halo a few pixels wide; below ~10 px of sigma it undersizes. This is
    //     the architecture's floor, and the Radius hint does not claim otherwise
    //     — it does not promise HWHM == radius% * H.
    //  2. A ~8% RIPPLE as the target level bracket slides between octaves
    //     (visible at fractional Lt ~0.6). Inherent to a discrete octave mixture,
    //     and far below visibility.
    // So this gate pins what IS true and what an octave slip WOULD break:
    // monotonicity, and the asymptotic constant in the well-resolved range.
    const int W = 1920, H = 1080;   // a real delivery size, not a toy
    const float radii[4] = { 0.5f, 1.0f, 2.0f, 4.0f };
    double hw[4], ratio[4];
    for (int i = 0; i < 4; ++i) {
        hw[i] = halHWHM(W, H, radii[i]);
        const double sigma = radii[i] * 0.01 * H;
        ratio[i] = hw[i] / sigma;
        printf("    radius %.1f%% (sigma %5.2f px) -> HWHM %6.2f px   HWHM/sigma = %.3f\n",
               radii[i], sigma, hw[i], ratio[i]);
    }
    bool mono = true;
    for (int i = 1; i < 4; ++i) if (hw[i] <= hw[i - 1]) mono = false;
    check(mono, "G13a the halo grows monotonically with Radius (the control responds)");
    // The asymptote pins the octave: a ladder off by one gives ~0.5x or ~2x here
    // and nothing else in the suite — and no parity test — would notice.
    check(ratio[3] > 0.75 && ratio[3] < 1.30,
          "G13b HWHM/sigma converges to the pinned ~0.95 (catches an octave slip)",
          (std::string("HWHM/sigma at 4% = ") + std::to_string(ratio[3])).c_str());
    // ...and the well-resolved range is linear to within the ripple.
    const double spread = std::fabs(ratio[3] - ratio[2]) / ratio[3];
    check(spread < 0.15, "G13c the well-resolved range is linear in Radius (within the octave ripple)",
          (std::string("|d(HWHM/sigma)| between 2% and 4% = ") + std::to_string(spread)).c_str());
}

// A scatter PSF must be RADIALLY SYMMETRIC — light does not know about the pixel
// grid. This is the gate that was MISSING: the first pyramid sampled every level
// directly at full res with a bilinear tap, and the C0 derivative discontinuity
// at each coarse texel boundary rendered the skirt as hard rectangular BLOCKS.
// It passed the energy, ladder, skirt and resolution gates — all of them — and
// was obvious the instant the scatter field was actually rendered and looked at.
static void gateHalIsotropy()
{
    printf("G18 the scatter PSF is radially symmetric (no pyramid blocks)\n");
    const int W = 512, H = 512;
    std::vector<float> src = impulseFrame(W, H, 4000.0f), scat;
    SpeakParams pr = halParams(SPEAK_CS_LINEAR, 1.0f, 1.0f, 0.6f);
    buildScatterFor(src, W, H, pr, scat);
    auto at = [&](double x, double y) {
        const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
        const double tx = x - x0, ty = y - y0;
        auto g = [&](int a, int b) {
            a = a < 0 ? 0 : (a >= W ? W - 1 : a); b = b < 0 ? 0 : (b >= H ? H - 1 : b);
            return static_cast<double>(scat[(static_cast<size_t>(b) * W + a) * 3]);
        };
        return (g(x0, y0) * (1 - tx) + g(x0 + 1, y0) * tx) * (1 - ty) +
               (g(x0, y0 + 1) * (1 - tx) + g(x0 + 1, y0 + 1) * tx) * ty;
    };
    double worst = 0.0; int worstR = 0;
    for (int r = 4; r <= 64; r *= 2) {
        double s = 0.0, s2 = 0.0; int n = 0;
        for (int a = 0; a < 720; ++a) {
            const double th = a * 3.14159265358979 / 360.0;
            const double v = at(W / 2 + r * std::cos(th), H / 2 + r * std::sin(th));
            s += v; s2 += v * v; n++;
        }
        const double m = s / n, sd = std::sqrt(std::fmax(0.0, s2 / n - m * m));
        const double cv = m > 1e-12 ? sd / m : 0.0;
        printf("    r=%-4d mean %-11.5f sd %-11.5f  cv=%.4f\n", r, m, sd, cv);
        if (cv > worst) { worst = cv; worstR = r; }
    }
    // Measured 0.09 (and 3.72 in the far skirt) with the full-res bilinear reads;
    // 0.07 worst here with the coarse-to-fine B-spline accumulate.
    check(worst < 0.10, "G18 the PSF's angular variation is small at every radius",
          (std::string("worst cv=") + std::to_string(worst) +
           " at r=" + std::to_string(worstR)).c_str());
}

static void gateHalEnergy()
{
    printf("G14 the scatter pyramid conserves energy (interior)\n");
    // The mixture is a convex combination (sum w = 1) of mean-preserving levels,
    // so total scattered energy must equal total excess. Measured in the INTERIOR
    // only: clamp-to-edge loses energy at the border with no closed form to
    // compensate, so a whole-frame gate would fail on correct code.
    const int W = 512, H = 512;
    std::vector<float> src = impulseFrame(W, H, 100.0f), scat;
    SpeakParams pr = halParams(SPEAK_CS_LINEAR, 1.0f, 1.0f, 0.6f);
    buildScatterFor(src, W, H, pr, scat);
    const float excess = halExcess(100.0f, 0.6f);
    double sum = 0.0;
    for (size_t k = 0; k < static_cast<size_t>(W) * H; ++k) sum += scat[k * 3];
    const double rel = std::fabs(sum - excess) / excess;
    printf("    sum(scatter)=%.4f  excess=%.4f  rel=%.2e\n", sum, excess, rel);
    check(rel < 5e-3, "G14a scattered energy == source excess (impulse, interior)",
          (std::string("rel=") + std::to_string(rel)).c_str());

    // Sensitivity: an UNNORMALISED mixture would fail. Assert the normalisation
    // is load-bearing by checking the weights actually sum to something != 1.
    float wsum = 0.0f;
    const int nLev = halLevelCount(W, H);
    for (int L = 0; L < nLev; ++L)
        wsum += halLevelWeight(L, halSigmaPx(H, pr), kHalCoreFall, kHalSkirtFall);
    check(wsum > 1.5f, "G14b the raw level weights do NOT sum to 1 (so G14a is a real gate)",
          (std::string("raw wsum=") + std::to_string(wsum)).c_str());
}

static void gateHalTail()
{
    printf("G15 multi-scale scatter has a wider skirt than a matched Gaussian\n");
    // THE CLAIM: an octave mixture gives a bright core PLUS a wide faint skirt,
    // which a single Gaussian cannot do at any sigma. Measure it — do not cite
    // glare literature for it (that models the eye, not an emulsion).
    const int W = 1024, H = 1024;
    std::vector<float> src = impulseFrame(W, H, 4000.0f), scat;
    SpeakParams pr = halParams(SPEAK_CS_LINEAR, 1.0f, 0.5f, 0.6f);
    buildScatterFor(src, W, H, pr, scat);

    // Radial profile of the mixture.
    auto radial = [&](float r0, float r1) {
        double s = 0.0; int n = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const float dx = x - W / 2.0f, dy = y - H / 2.0f;
                const float d = std::sqrt(dx * dx + dy * dy);
                if (d >= r0 && d < r1) { s += scat[(static_cast<size_t>(y) * W + x) * 3]; n++; }
            }
        return n ? s / n : 0.0;
    };
    // Match a Gaussian to the mixture's CORE, then compare far-field.
    const double core = radial(0.0f, 2.0f);
    const double near = radial(4.0f, 6.0f);
    const double far  = radial(48.0f, 64.0f);
    // Fit sigma from the core:near ratio of a Gaussian, then predict its far field.
    const double r1 = 5.0, r2 = 56.0;
    const double sig2 = (r1 * r1) / (2.0 * std::log(core / (near > 0 ? near : 1e-30)));
    const double gaussFar = core * std::exp(-(r2 * r2) / (2.0 * sig2));
    printf("    core=%.3e  near(5px)=%.3e  far(56px)=%.3e | matched Gaussian far=%.3e\n",
           core, near, far, gaussFar);
    check(far > gaussFar * 100.0,
          "G15 the mixture's far field is >>100x a core-matched Gaussian's (a real skirt)",
          (std::string("ratio=") + std::to_string(far / (gaussFar > 0 ? gaussFar : 1e-300))).c_str());
}

static void gateHalResolution()
{
    printf("G16 the halo is resolution-independent (proxy == full res)\n");
    // Speak's radius is a % of frame HEIGHT precisely so a colourist can grade on
    // a proxy and deliver at full res. If the level bracket quantised the radius,
    // the halo would JUMP between resolutions — measure it instead of asserting.
    auto haloProfile = [](int W, int H) {
        std::vector<float> src(static_cast<size_t>(W) * H * 4, 0.0f);
        const int rad = H / 10;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const float dx = x - W / 2.0f, dy = y - H / 2.0f;
                const size_t i = (static_cast<size_t>(y) * W + x) * 4;
                const float v = (std::sqrt(dx * dx + dy * dy) <= rad) ? 40.0f : 0.0f;
                src[i] = v; src[i + 1] = v; src[i + 2] = v; src[i + 3] = 1.0f;
            }
        SpeakParams pr = halParams(SPEAK_CS_LINEAR, 1.0f, 2.0f, 0.6f);
        std::vector<float> scat;
        std::vector<float> arena(static_cast<size_t>(halArenaPixels(W, H)) * 3, 0.0f);
        scat.assign(static_cast<size_t>(W) * H * 3, 0.0f);
        buildHalScatter(src.data(), W, H, pr, arena.data(), scat.data());
        // Sample the scatter at fixed FRACTIONS of frame height along +x, with
        // BILINEAR interpolation. Integer sampling made this gate measure its
        // own rounding: at H=270 the k=5 probe truncated 33.75 -> 33, landing
        // 0.75 px nearer the disc, and on the halo's steepest gradient that
        // alone read as a 12% "resolution dependence" in correct code.
        std::vector<double> prof;
        for (int k = 1; k <= 6; ++k) {
            const double fx = W / 2.0 + (static_cast<double>(H) * k) / 40.0;
            const int py = H / 2;
            const int x0 = static_cast<int>(std::floor(fx));
            const double tx = fx - x0;
            const double a = scat[(static_cast<size_t>(py) * W + x0) * 3];
            const double b = scat[(static_cast<size_t>(py) * W + x0 + 1) * 3];
            prof.push_back(a * (1.0 - tx) + b * tx);
        }
        return prof;
    };
    std::vector<double> lo = haloProfile(480, 270);     // proxy
    std::vector<double> hi = haloProfile(1920, 1080);   // full res
    double worst = 0.0;
    for (size_t k = 0; k < lo.size(); ++k) {
        const double rel = std::fabs(lo[k] - hi[k]) / (std::fabs(hi[k]) + 1e-9);
        printf("    r=%.3fH  proxy=%.4f  full=%.4f  rel=%.3f\n",
               (k + 1) / 40.0, lo[k], hi[k], rel);
        if (rel > worst) worst = rel;
    }
    check(worst < 0.06, "G16a the halo profile matches across a 4x resolution change",
          (std::string("worst rel=") + std::to_string(worst)).c_str());
}

// G16b — the invariant G16a CANNOT see, asserted directly as arithmetic.
//
// An adversarial review caught this: G16a was credited with catching the
// SPEAK_HAL_MAXLEV=9 bug, and it CANNOT. Reverting MAXLEV 14 -> 9 leaves the
// whole suite byte-identically GREEN, because G16a's probes (480x270 -> nLev 7,
// 1920x1080 -> nLev 9) never reach the bind — the defect only manifests at UHD,
// which G16a never renders. The bug was actually found with a throwaway probe,
// and then the gate took the credit. That is precisely the "gate that cannot
// fail" this project treats as worthless.
//
// The property is a statement about halLevelCount's ARITHMETIC, so assert it as
// arithmetic, over every delivery size that matters — O(1), no rendering:
// MAXLEV must be a runaway guard only; MINDIM must be what binds. That is what
// makes (nLev - L_target) independent of frame height, which is in turn what
// makes the halo resolution-independent.
static void gateHalMaxlevNeverBinds()
{
    printf("G16b MAXLEV is a runaway guard only — MINDIM must bind\n");
    const int sizes[][2] = { { 480, 270 }, { 640, 360 }, { 960, 540 }, { 1280, 720 },
                             { 1920, 1080 }, { 2048, 1080 }, { 3840, 2160 }, { 4096, 2160 },
                             { 7680, 4320 }, { 333, 197 }, { 31, 19 } };
    bool ok = true;
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        const int W = sizes[i][0], H = sizes[i][1];
        const int n = halLevelCount(W, H);
        // The precise test is NOT "n reached MAXLEV" — at some sizes both limits
        // land on the same level and MAXLEV is then irrelevant (1920x1080 stops
        // at an 8x5 level either way). What must never happen is the loop
        // stopping while both dims are still ABOVE MINDIM: that is MAXLEV, and
        // only MAXLEV, cutting the pyramid short.
        int lw, lh, off;
        halLevelInfo(W, H, n - 1, lw, lh, off);
        const bool mindimBound = (lw <= SPEAK_HAL_MINDIM) || (lh <= SPEAK_HAL_MINDIM);
        if (!mindimBound) {
            printf("    %5dx%-5d nLev=%2d last level %dx%d  <-- MAXLEV CUT IT SHORT\n",
                   W, H, n, lw, lh);
            ok = false;
        }
    }
    check(ok, "G16b MAXLEV never binds at any delivery size (up to 8K)",
          "MINDIM governs => nLev - L_target is height-independent");

    // And the consequence, stated as the thing a user would actually feel: the
    // fraction of the mixture's weight that the available levels can carry must
    // be the SAME at proxy and at UHD. With MAXLEV=9 this read 93.7% vs 87.6%,
    // i.e. UHD rendered a different halo than the proxy the shot was graded on.
    double worst = 0.0;
    for (int i = 0; i < 2; ++i) {
        const int H = (i == 0) ? 270 : 2160, W = (i == 0) ? 480 : 3840;
        SpeakParams pr = halParams(SPEAK_CS_LINEAR, 1.0f, 2.0f, 0.6f);
        const float sig = halSigmaPx(H, pr);
        const int n = halLevelCount(W, H);
        float avail = 0.0f, full = 0.0f;
        for (int L = 0; L < n; ++L)  avail += halLevelWeight(L, sig, kHalCoreFall, kHalSkirtFall);
        for (int L = 0; L < 20; ++L) full += halLevelWeight(L, sig, kHalCoreFall, kHalSkirtFall);
        const double carried = avail / full;
        printf("    %5dx%-5d nLev=%2d  carries %.1f%% of the mixture's weight\n",
               W, H, n, carried * 100.0);
        worst = (i == 0) ? carried : std::fabs(carried - worst);
    }
    check(worst < 0.02, "G16b' proxy and UHD carry the same share of the mixture",
          (std::string("difference=") + std::to_string(worst)).c_str());
}

static void gateHalScopeSeesScatter()
{
    printf("G17 the density scope measures the HALATED result (the L3 trap)\n");
    // If the scope's measurement pass were scatter-blind, all four backends would
    // agree on the same wrong parade and parity would stay green at 2e-5. The
    // failure is directional: halation raises exposure, so density FALLS — a
    // blind scope would draw the halo darker than the pixels are.
    const int W = 128, H = 128;
    std::vector<float> src(static_cast<size_t>(W) * H * 4, 0.0f);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const bool hot = (x > 40 && x < 88 && y > 40 && y < 88);
            const float v = hot ? 60.0f : 0.02f;
            src[i] = v; src[i + 1] = v * 0.9f; src[i + 2] = v * 0.8f; src[i + 3] = 1.0f;
        }
    SpeakParams pr = halParams(SPEAK_CS_LINEAR, 1.0f, 3.0f, 0.6f);
    pr.scopeDensity = 1; pr.enableDye = 0; pr.enableSplit = 0;

    std::vector<float> arena(static_cast<size_t>(halArenaPixels(W, H)) * 3, 0.0f);
    std::vector<float> scat(static_cast<size_t>(W) * H * 3, 0.0f);
    buildHalScatter(src.data(), W, H, pr, arena.data(), scat.data());

    std::vector<uint32_t> withScat(SPEAK_STATS_UINTS), blind(SPEAK_STATS_UINTS);
    computeStats(src.data(), scat.data(), nullptr, nullptr, W, H, pr, nullptr, withScat.data());
    computeStats(src.data(), nullptr, nullptr, nullptr, W, H, pr, nullptr, blind.data());   // the bug, simulated
    int diff = 0;
    for (int k = 0; k < SPEAK_WF_COLS * SPEAK_WF_ROWS * 3; ++k)
        if (withScat[SPEAK_STATS_WF + k] != blind[SPEAK_STATS_WF + k]) diff++;
    printf("    parade cells that differ when the scope is scatter-blind: %d\n", diff);
    check(diff > 0, "G17 a scatter-blind density parade is measurably WRONG (so passing scatter matters)",
          (std::string("cells=") + std::to_string(diff)).c_str());
}

// ------------------------------------------------- G19..G24 grain / the handoff
//
// The design is the whitepaper's (amplitude on the shadow-loud curve, bandpass
// spectrum, RGB dye layers, temporally independent) — referenced, not
// redesigned. These gates enforce each measurable claim, and each is written so
// a specific plausible defect turns it red: a flat amplitude ships past G20, a
// frame-correlated hash past G21, an additive (non-density) grain past G22's
// negative-value check, a matte that leaks when off past G23, shared channel
// salts past G24.

// A flat frame at linear value v with alpha a, grain-only params.
static SpeakParams grainParams(float amount, float sizePct)
{
    SpeakParams pr = {};
    pr.inputColorSpace = SPEAK_CS_LINEAR;
    pr.outputMode = SPEAK_OUT_WORKING;
    pr.viewMode = SPEAK_VIEW_RESULT;
    pr.enableGrain = 1;
    pr.frameIndex = 7;
    pr.profile = neutralProfile();
    pr.profile.grainAmount = amount;
    pr.profile.grainSize = sizePct;
    return pr;
}
static std::vector<float> flatFrame(int W, int H, float v, float a)
{
    std::vector<float> f(static_cast<size_t>(W) * H * 4);
    for (size_t k = 0; k < f.size(); k += 4) { f[k] = v; f[k + 1] = v; f[k + 2] = v; f[k + 3] = a; }
    return f;
}
// RMS of the DENSITY increment the grain applied, over the frame, one channel.
static double grainRmsD(const std::vector<float>& src, const std::vector<float>& dst, int ch)
{
    double s2 = 0.0; size_t n = 0;
    for (size_t k = 0; k < src.size(); k += 4) {
        const double d = density10(dst[k + ch]) - density10(src[k + ch]);
        s2 += d * d; n++;
    }
    return std::sqrt(s2 / n);
}

static void gateGrainIdentity()
{
    printf("G19 grain identity + the enable gates\n");
    const int W = 96, H = 96;
    std::vector<float> src = flatFrame(W, H, 0.18f, 1.0f);
    std::vector<float> a(src.size()), b(src.size());

    SpeakParams p0 = grainParams(0.0f, 0.10f);
    speakFrame(src.data(), W, H, p0, a.data());
    float mx = 0.0f;
    for (size_t k = 0; k < src.size(); ++k) mx = std::fmax(mx, std::fabs(a[k] - src[k]));
    check(mx == 0.0f, "G19a grainAmount 0 is BIT-EXACT identity",
          (std::string("maxAbs=") + std::to_string(mx)).c_str());

    SpeakParams p1 = grainParams(0.6f, 0.10f);
    speakFrame(src.data(), W, H, p1, b.data());
    float md = 0.0f;
    for (size_t k = 0; k < src.size(); ++k) md = std::fmax(md, std::fabs(b[k] - src[k]));
    check(md > 1e-4f, "G19b grain at 0.6 actually CHANGES the frame",
          (std::string("maxDelta=") + std::to_string(md)).c_str());

    SpeakParams p2 = p1; p2.enableGrain = 0;
    speakFrame(src.data(), W, H, p2, b.data());
    mx = 0.0f;
    for (size_t k = 0; k < src.size(); ++k) mx = std::fmax(mx, std::fabs(b[k] - src[k]));
    check(mx == 0.0f, "G19c enableGrain 0 is BIT-EXACT with amount up");

    // Grain is multiplicative in light (density noise): it can NEVER produce a
    // negative value, which an additive video grain does at the first dark pixel.
    std::vector<float> dark = flatFrame(W, H, 0.004f, 1.0f), o(dark.size());
    SpeakParams p3 = grainParams(1.0f, 0.10f);
    speakFrame(dark.data(), W, H, p3, o.data());
    bool nonneg = true;
    for (size_t k = 0; k < o.size(); k += 4)
        if (o[k] < 0.0f || o[k + 1] < 0.0f || o[k + 2] < 0.0f) nonneg = false;
    check(nonneg, "G19d grain never pushes a value negative (multiplicative by construction)");
}

static void gateGrainShadowLoud()
{
    printf("G20 grain amplitude follows the density curve (shadow-loud on a print)\n");
    // sigma_D = k*sqrt(D): the RMS density increment over sqrt(D) must be the
    // SAME constant at every gray level (that is what "follows the curve"
    // means), and paper white must be near-grainless. A flat-amplitude grain —
    // what cheap plugins ship — fails both.
    const int W = 128, H = 128;
    const float lins[4] = { 0.70f, 0.18f, 0.05f, 0.013f };   // D = 0.15 .. 1.9
    double ratio[4];
    for (int i = 0; i < 4; ++i) {
        std::vector<float> src = flatFrame(W, H, lins[i], 1.0f), dst(src.size());
        SpeakParams pr = grainParams(1.0f, 0.10f);
        speakFrame(src.data(), W, H, pr, dst.data());
        const double rms = grainRmsD(src, dst, 0);
        const double D = density10(lins[i]);
        ratio[i] = rms / std::sqrt(D);
        printf("    lin %.3f (D=%.3f): rmsD=%.5f  rmsD/sqrt(D)=%.5f\n", lins[i], D, rms, ratio[i]);
    }
    double lo = ratio[0], hi = ratio[0];
    for (int i = 1; i < 4; ++i) { lo = std::fmin(lo, ratio[i]); hi = std::fmax(hi, ratio[i]); }
    check((hi - lo) / ((hi + lo) * 0.5) < 0.20,
          "G20a rmsD/sqrt(D) is constant across 2 decades of density (the declared curve)",
          (std::string("spread=") + std::to_string((hi - lo) / ((hi + lo) * 0.5))).c_str());

    // Paper white: D -> 0 => sigma -> 0 falls out of the physics.
    std::vector<float> w = flatFrame(W, H, 0.995f, 1.0f), wo(w.size());
    SpeakParams pw = grainParams(1.0f, 0.10f);
    speakFrame(w.data(), W, H, pw, wo.data());
    const double rmsW = grainRmsD(w, wo, 0);
    check(rmsW < ratio[1] * 0.25,
          "G20b near paper white the grain nearly vanishes (no dye, no clouds)",
          (std::string("rmsD(white)=") + std::to_string(rmsW)).c_str());
}

static void gateGrainTemporal()
{
    printf("G21 grain is temporally INDEPENDENT (it boils; correlation is anti-film)\n");
    const int W = 128, H = 128;
    std::vector<float> src = flatFrame(W, H, 0.18f, 1.0f), f0(src.size()), f1(src.size());
    SpeakParams pr = grainParams(1.0f, 0.10f);
    pr.frameIndex = 100; speakFrame(src.data(), W, H, pr, f0.data());
    pr.frameIndex = 101; speakFrame(src.data(), W, H, pr, f1.data());
    double s0 = 0, s1 = 0, s01 = 0, v0 = 0, v1 = 0; size_t n = 0;
    for (size_t k = 0; k < src.size(); k += 4) {
        const double a = f0[k] - src[k], b = f1[k] - src[k];
        s0 += a; s1 += b; s01 += a * b; v0 += a * a; v1 += b * b; n++;
    }
    const double corr = (s01 / n - (s0 / n) * (s1 / n)) /
                        (std::sqrt(v0 / n - (s0 / n) * (s0 / n)) * std::sqrt(v1 / n - (s1 / n) * (s1 / n)) + 1e-30);
    printf("    corr(frame 100, frame 101) = %.4f\n", corr);
    check(std::fabs(corr) < 0.05, "G21 consecutive frames' grain fields are uncorrelated",
          (std::string("corr=") + std::to_string(corr)).c_str());
}

static void gateGrainMean()
{
    printf("G22 the exposure bias of multiplicative grain is small and bounded\n");
    // Density noise has a POSITIVE Jensen bias (~0.5*(sigma*ln10)^2). Real film
    // has it too; it is documented at applyGrain, measured here, and NOT
    // silently removed. This also pins that grain stays multiplicative — an
    // additive implementation would show ~zero bias and G19d would fail first.
    const int W = 256, H = 256;
    std::vector<float> src = flatFrame(W, H, 0.18f, 1.0f), dst(src.size());
    SpeakParams pr = grainParams(1.0f, 0.10f);
    speakFrame(src.data(), W, H, pr, dst.data());
    double m0 = 0, m1 = 0; size_t n = 0;
    for (size_t k = 0; k < src.size(); k += 4) { m0 += src[k]; m1 += dst[k]; n++; }
    const double bias = m1 / m0 - 1.0;
    printf("    mean shift at 18%% gray, amount 1.0: %+.4f%%\n", bias * 100.0);
    check(bias > -1e-4 && bias < 0.01, "G22 exposure bias at amount 1.0 is positive and < 1%",
          (std::string("bias=") + std::to_string(bias)).c_str());
}

static void gateGrainMatte()
{
    printf("G23 the Hush handoff: the chosen matte source keys the grain\n");
    const int W = 128, H = 128;
    // Incoming-alpha source (the opt-in in-band path). Alpha = 1 (fully
    // cleaned) vs alpha = 0 (protected motion), floor 0.3: the RMS ratio must
    // be ~ the floor. Then source OFF must ignore alpha entirely.
    SpeakParams pr = grainParams(1.0f, 0.10f);
    pr.matteSource = SPEAK_MATTE_ALPHA; pr.grainMatteFloor = 0.3f;
    std::vector<float> a1 = flatFrame(W, H, 0.18f, 1.0f), o1(a1.size());
    std::vector<float> a0 = flatFrame(W, H, 0.18f, 0.0f), o0(a0.size());
    speakFrame(a1.data(), W, H, pr, o1.data());
    speakFrame(a0.data(), W, H, pr, o0.data());
    const double r1 = grainRmsD(a1, o1, 0), r0 = grainRmsD(a0, o0, 0);
    printf("    rms(alpha=1)=%.5f  rms(alpha=0)=%.5f  ratio=%.3f (floor 0.3)\n", r1, r0, r0 / r1);
    check(std::fabs(r0 / r1 - 0.3) < 0.05, "G23a matte on: alpha 0 grain = the floor of alpha 1 grain",
          (std::string("ratio=") + std::to_string(r0 / r1)).c_str());
    check(r1 > r0 * 2.0, "G23b matte on: cleaned regions get decisively more grain");

    // A mid ramp: alpha 0.5 must land between, at lerp(floor,1,0.5) = 0.65.
    std::vector<float> ah = flatFrame(W, H, 0.18f, 0.5f), oh(ah.size());
    speakFrame(ah.data(), W, H, pr, oh.data());
    const double rh = grainRmsD(ah, oh, 0);
    check(std::fabs(rh / r1 - 0.65) < 0.05, "G23c matte on: alpha 0.5 lands at lerp(floor,1,0.5)",
          (std::string("ratio=") + std::to_string(rh / r1)).c_str());

    // Source OFF: alpha is not read at all — outputs bit-identical.
    SpeakParams po = pr; po.matteSource = SPEAK_MATTE_OFF;
    std::vector<float> x1(a1.size()), x0(a0.size());
    speakFrame(a1.data(), W, H, po, x1.data());
    speakFrame(a0.data(), W, H, po, x0.data());
    bool same = true;
    for (size_t k = 0; k < x1.size(); k += 4)
        if (x1[k] != x0[k] || x1[k + 1] != x0[k + 1] || x1[k + 2] != x0[k + 2]) same = false;
    check(same, "G23d matte off: alpha is ignored entirely (RGB bit-identical across alpha)");

    // Kernel alpha contract, both halves. maskExternal=0 (source off in the
    // plugin): alpha passes through. maskExternal=1 (any active source —
    // consume-on-use): output alpha forced opaque, the matte never rides
    // past its consumer.
    bool aPass = true;
    for (size_t k = 3; k < x0.size(); k += 4) if (x0[k] != 0.0f) aPass = false;
    for (size_t k = 3; k < x1.size(); k += 4) if (x1[k] != 1.0f) aPass = false;
    check(aPass, "G23e no matte: alpha passes through untouched");
    SpeakParams pc = pr; pc.maskExternal = 1;
    std::vector<float> oc(a0.size());
    speakFrame(a0.data(), W, H, pc, oc.data());
    bool opaque = true;
    for (size_t k = 3; k < oc.size(); k += 4) if (oc[k] != 1.0f) opaque = false;
    check(opaque, "G23f consume-on-use: active source forces output alpha opaque");
}

// ---------------------------------------------------- G30 explicit key floor
static void gateMatteKeyMissing()
{
    printf("G43 key selected but unwired: absence means absence (SPEC-1.0 S1)\n");
    const int W = 128, H = 128;
    // v0.3's trap: no key wired, incoming alpha opaque => FULL grain. v1.0:
    // Key input + matteKeyMissing must sit AT THE FLOOR regardless of alpha.
    SpeakParams pk = grainParams(1.0f, 0.10f);
    pk.matteSource = SPEAK_MATTE_KEY; pk.matteKeyMissing = 1; pk.grainMatteFloor = 0.3f;
    std::vector<float> a1 = flatFrame(W, H, 0.18f, 1.0f), ok(a1.size());
    speakFrame(a1.data(), W, H, pk, ok.data());
    SpeakParams pa = pk; pa.matteSource = SPEAK_MATTE_ALPHA; pa.matteKeyMissing = 0;
    std::vector<float> a0 = flatFrame(W, H, 0.18f, 0.0f), o0(a0.size());
    speakFrame(a0.data(), W, H, pa, o0.data());
    const double rk = grainRmsD(a1, ok, 0), r0 = grainRmsD(a0, o0, 0);
    printf("    rms(key missing, alpha=1)=%.5f  rms(matte=0)=%.5f\n", rk, r0);
    check(std::fabs(rk / r0 - 1.0) < 0.02,
          "G43a unwired key == matte 0 == the Floor (opaque alpha cannot inflate it)",
          (std::string("ratio=") + std::to_string(rk / r0)).c_str());
    // Sabotage arm: the OLD fallback (reading alpha) would have given full
    // grain. Prove the gate can fail by measuring what v0.3 did.
    SpeakParams pv = pk; pv.matteKeyMissing = 0; pv.matteSource = SPEAK_MATTE_ALPHA;
    std::vector<float> ov(a1.size());
    speakFrame(a1.data(), W, H, pv, ov.data());
    const double rv = grainRmsD(a1, ov, 0);
    check(rv / rk > 2.5, "G43b the v0.3 fallback WOULD have blown grain to full (measured)",
          (std::string("v0.3/v1.0=") + std::to_string(rv / rk)).c_str());
}

// ------------------------------------------------------- G31 status strip
static void gateStatusStrip()
{
    printf("G44 the status strip: plugin-composed text, kernel-drawn chrome\n");
    const int W = 640, H = 360;
    // Round-trip the packer (the plugin's writer vs the kernel's reader).
    SpeakParams pr = grainParams(0.5f, 0.10f);
    pr.statusStrip = 1;
    packStatusText(pr, "6\x02grain | matte: key \x01 mean 0.31");
    check(statusCharAt(pr, 0) == '6' && statusCharAt(pr, 1) == 2 &&
          statusCharAt(pr, 8) == '|' && statusLen(pr) == 32,
          "G44a packStatusText/statusCharAt round-trip");
    std::vector<float> src = flatFrame(W, H, 0.18f, 1.0f);
    std::vector<float> on(src.size()), off(src.size()), on2(src.size());
    speakFrame(src.data(), W, H, pr, on.data());
    speakFrame(src.data(), W, H, pr, on2.data());
    SpeakParams po = pr; po.statusStrip = 0;
    speakFrame(src.data(), W, H, po, off.data());
    // The strip changes pixels ONLY in its bottom-left box; deterministic.
    const int sc = 1, stripH = 7 * sc + 8 * sc, margin = 12 * sc;
    long diffIn = 0, diffOut = 0, diffRun = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const bool d = on[i] != off[i] || on[i+1] != off[i+1] || on[i+2] != off[i+2];
            const int yd = H - 1 - y;
            const bool inBox = x >= margin && yd >= H - margin - stripH && yd < H - margin;
            if (d && inBox) diffIn++;
            if (d && !inBox) diffOut++;
            if (on[i] != on2[i]) diffRun++;
        }
    printf("    strip pixels changed=%ld outside box=%ld rerun diff=%ld\n", diffIn, diffOut, diffRun);
    check(diffIn > 200, "G44b the strip draws (text pixels present in its box)");
    check(diffOut == 0, "G44c the strip touches NOTHING outside its box");
    check(diffRun == 0, "G44d deterministic: identical frames, bit-identical strip");
    // Different text must draw differently (a gate that can fail).
    SpeakParams p2 = pr;
    packStatusText(p2, "6\x02grain | matte: key not connected");
    std::vector<float> t2(src.size());
    speakFrame(src.data(), W, H, p2, t2.data());
    bool textMatters = false;
    for (size_t k = 0; k < t2.size(); k += 4) if (t2[k] != on[k]) { textMatters = true; break; }
    check(textMatters, "G44e the text is really rasterized (different text, different pixels)");
    // Empty text = no strip at all (identity-at-default stays honest).
    SpeakParams pe = pr;
    packStatusText(pe, "");
    std::vector<float> te(src.size());
    speakFrame(src.data(), W, H, pe, te.data());
    bool empty = true;
    for (size_t k = 0; k < te.size(); ++k) if (te[k] != off[k]) { empty = false; break; }
    check(empty, "G44f empty text draws nothing");
    // Weave-pinned: the strip is chrome. With weave displacing the picture,
    // the strip must sit on exactly the same pixels as with weave off.
    SpeakParams pw = pr; pw.enableOptics = pw.enableHalation = pw.enableDiffusion = pw.enableTemporal = 1; pw.strength = 1.0f;
    pw.profile.weaveAmount = 0.4f; pw.profile.weaveSpeed = 1.0f; pw.frameIndex = 7;
    SpeakParams pwOff = pw; pwOff.statusStrip = 0;
    std::vector<float> w1(src.size()), w0(src.size());
    speakFrame(src.data(), W, H, pw, w1.data());
    speakFrame(src.data(), W, H, pwOff, w0.data());
    long wIn = 0, wOut = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const bool d = w1[i] != w0[i] || w1[i+1] != w0[i+1] || w1[i+2] != w0[i+2];
            const int yd = H - 1 - y;
            const bool inBox = x >= margin && yd >= H - margin - stripH && yd < H - margin;
            if (d && inBox) wIn++;
            if (d && !inBox) wOut++;
        }
    check(wIn > 200 && wOut == 0, "G44g weave-pinned: the strip does not weave",
          (std::string("in=") + std::to_string(wIn) + " out=" + std::to_string(wOut)).c_str());
}

// ------------------------------------------------------- G46 stock presets
static void gateStockPresets()
{
    printf("G46 stock families: neutral, monotone, on-curve gray, honest gamma\n");
    // The stated system-gamma anchors, in order neutral < ... The gate MEASURES
    // the hint's claim (an honesty gate); the profiles were tuned to these.
    const float targets[4] = { 1.36f, 1.15f, 1.69f, 1.79f };
    for (int ps = 0; ps < 4; ++ps) {
        SpeakParams pr = {};
        pr.inputColorSpace = SPEAK_CS_LINEAR;
        pr.enableTone = 1; pr.strength = 1.0f;
        pr.profile = stockProfile(ps);
        char nm[64];
        // (a) gray-balanced by construction: equal channels in => equal out.
        float r = 0.0f, g = 0.0f, b = 0.0f;
        bool neutral = true;
        for (int i = -5; i <= 5; ++i) {
            const float lin = 0.18f * std::exp2(static_cast<float>(i));
            r = toneChannel(lin, 0, pr.profile);
            g = toneChannel(lin, 1, pr.profile);
            b = toneChannel(lin, 2, pr.profile);
            if (r != g || g != b) neutral = false;
        }
        snprintf(nm, sizeof(nm), "G46a preset %d neutral in => neutral out", ps);
        check(neutral, nm);
        // (b) monotone across +/-6 stops.
        bool mono = true;
        float prev = -1.0f;
        for (int i = 0; i <= 240; ++i) {
            const float stops = -6.0f + 12.0f * (i / 240.0f);
            const float o = toneChannel(0.18f * std::exp2(stops), 0, pr.profile);
            if (o < prev) mono = false;
            prev = o;
        }
        snprintf(nm, sizeof(nm), "G46b preset %d monotone over 12 stops", ps);
        check(mono, nm);
        // (c) gray sits in the USABLE STRAIGHT REGION: its local gamma is at
        // least 85% of the curve's peak local gamma over +/-3 stops (the
        // honest definition of "gray is mid-curve" — a knee would drop it far
        // below peak). Gray-out staying near 0 is checked by G6 already.
        const float d = 0.25f;
        auto localGamma = [&](float s) {
            const float y1 = std::log2(toneChannel(0.18f * std::exp2(s + d), 0, pr.profile));
            const float y0 = std::log2(toneChannel(0.18f * std::exp2(s - d), 0, pr.profile));
            return (y1 - y0) / (2.0f * d);
        };
        const float g0 = localGamma(0.0f);
        float peak = 0.0f;
        for (float s = -3.0f; s <= 3.0f; s += 0.25f) peak = std::max(peak, localGamma(s));
        snprintf(nm, sizeof(nm), "G46c preset %d gray sits in the straight region", ps);
        check(g0 >= 0.85f * peak, nm,
              (std::string("gray/peak=") + std::to_string(g0 / peak)).c_str());
        // (d) measured system gamma at gray matches the family's STATED value
        // (the hint's claim, measured — an honesty gate, +/-10%).
        const float gamma = g0;
        snprintf(nm, sizeof(nm), "G46d preset %d system gamma matches stated", ps);
        check(std::fabs(gamma - targets[ps]) < 0.10f * targets[ps], nm,
              (std::string("gamma=") + std::to_string(gamma) +
               " stated=" + std::to_string(targets[ps])).c_str());
    }
    // (e) presets change the curve (a selector that did nothing would pass
    // everything above): each family must differ from Neutral measurably.
    bool differ = true;
    for (int ps = 1; ps < 4; ++ps) {
        const SpeakProfile a = stockProfile(0), c = stockProfile(ps);
        float dmax = 0.0f;
        for (int i = -5; i <= 5; ++i) {
            const float lin = 0.18f * std::exp2(static_cast<float>(i));
            dmax = std::max(dmax, std::fabs(std::log2(std::max(toneChannel(lin, 0, c), 1e-6f))
                                          - std::log2(std::max(toneChannel(lin, 0, a), 1e-6f))));
        }
        if (dmax < 0.2f) differ = false;
    }
    check(differ, "G46e every family is measurably its own curve (>0.2 stop somewhere)");
    // (f) the families are ORDERED by contrast: latitude < neutral < punch <
    // chrome (the hint promises softest..steepest — a claim the gate pins).
    auto sysGamma = [](int ps) {
        const SpeakProfile p = stockProfile(ps);
        const float d = 0.25f;
        return (std::log2(toneChannel(0.18f * std::exp2(d), 0, p)) -
                std::log2(toneChannel(0.18f * std::exp2(-d), 0, p))) / (2.0f * d);
    };
    const float gL = sysGamma(SPEAK_STOCK_LATITUDE), gN = sysGamma(SPEAK_STOCK_NEUTRAL);
    const float gP = sysGamma(SPEAK_STOCK_PUNCH), gC = sysGamma(SPEAK_STOCK_CHROME);
    check(gL < gN && gN < gP && gP < gC,
          "G46f families ordered softest..steepest (latitude<neutral<punch<chrome)",
          (std::to_string(gL) + "<" + std::to_string(gN) + "<" +
           std::to_string(gP) + "<" + std::to_string(gC)).c_str());
}

// ------------------------------------------------------ G47 film gauges
// The M1 reference condition for grain STRENGTH: a 1080p frame of uniform 18%
// gray, Rec.709 Gamma 2.4 in, Neutral Film Tone at strength 1, working-space
// out (so the output is Rec.709-encoded code values), grain only. Returns the
// per-channel standard deviation of the output code values, averaged over
// R/G/B. Width does not change the statistic, so the frame is narrow for speed.
static double refGrainSd(float amount, float sizePct, float rough, float soft,
                         int frame = 3, double* lumaSd = nullptr, float colour = 0.3f)
{
    const int W = 640, H = 1080;
    const float cv = encodeFromLinear(SPEAK_CS_REC709_G24, 0.18f);
    std::vector<float> src(static_cast<size_t>(W) * H * 4), dst(src.size());
    for (size_t k = 0; k < src.size(); k += 4) { src[k] = src[k + 1] = src[k + 2] = cv; src[k + 3] = 1.0f; }
    SpeakParams pr = {};
    pr.inputColorSpace = SPEAK_CS_REC709_G24;
    pr.outputMode = SPEAK_OUT_WORKING;
    pr.enableTone = 1; pr.strength = 1.0f;
    pr.enableGrain = 1; pr.frameIndex = frame;
    pr.profile = stockProfile(SPEAK_STOCK_NEUTRAL);
    pr.profile.grainAmount = amount;
    pr.profile.grainSize = sizePct;
    pr.profile.grainRough = rough;
    pr.profile.grainSoft = soft;
    pr.profile.grainColor = colour;
    speakFrame(src.data(), W, H, pr, dst.data());
    double sum = 0.0;
    for (int c = 0; c < 3; ++c) {
        double s = 0.0, s2 = 0.0; size_t n = 0;
        for (size_t k = 0; k < dst.size(); k += 4) { s += dst[k + c]; s2 += double(dst[k + c]) * dst[k + c]; n++; }
        const double m = s / n;
        sum += std::sqrt(s2 / n - m * m);
    }
    if (lumaSd) {
        double s = 0.0, s2 = 0.0; size_t n = 0;
        for (size_t k = 0; k < dst.size(); k += 4) {
            const double y = 0.2126 * dst[k] + 0.7152 * dst[k + 1] + 0.0722 * dst[k + 2];
            s += y; s2 += y * y; n++;
        }
        const double m = s / n;
        *lumaSd = std::sqrt(s2 / n - m * m);
    }
    return sum / 3.0;
}

static void gateGrainReference()
{
    printf("G49 grain reference strength: 35mm at Grain 1.0 reads at the modelled level\n");
    // MODELLED target (not a measurement of any stock): at the reference
    // condition the Super 35 gauge at Grain 1.0 (Colour at its 0.3 default)
    // moves Rec.709 code values by an RMS of 0.012 (~3 of 255), per channel. The pitch is the gauge's
    // effective clump size, ~1.6 px at 1080p — at or above the pixel grid, so
    // the bandpass is not truncated by the 1 px floor.
    float gs, hr, ga, gr;
    formatDefaults(SPEAK_FMT_S35, gs, hr, ga, gr);
    check(neutralProfile().grainColor == 0.3f, "G49c the engine default Colour is 0.3 (the measured condition)");
    SpeakParams pp = {}; pp.profile.grainSize = gs;
    const float px = grainSizePx(1080, pp);
    printf("    Super 35: size %.4f%%H = %.3f px at 1080p, amount %.3f\n", gs, px, ga);
    check(px > 1.5f && px < 1.7f, "G49a 35mm grain pitch is ~1.6 px at 1080p (above the 1 px floor)",
          std::to_string(px).c_str());
    double luma = 0.0;
    const double sd = refGrainSd(ga, gs, gr, 0.0f, 3, &luma);
    printf("    output code-value sd: per-channel mean %.5f, luma %.5f (target 0.012 +-15%%)\n", sd, luma);
    check(std::fabs(sd / 0.012 - 1.0) < 0.15, "G49b Super 35, Grain 1.0: output sd == 0.012 +-15%",
          std::to_string(sd).c_str());
}

static void gateFormatPresets()
{
    printf("G47 film gauge presets: modelled size/amount/roughness, physical halation\n");
    // Halation radius is a PHYSICAL ring, so size% x frameHeight stays
    // CONSTANT across gauges (a table typo breaks it). The grain columns are
    // MODELLED: amount G = (18.66 / h)^0.8, size% = 0.148 * G (the same
    // softened exponent — physical 1/h scaling only grew soft blobs on big
    // magnifications), roughness = min(0.8, 0.3 * (G - 1)), 0 for G <= 1.
    const int fmts[6] = { SPEAK_FMT_S8, SPEAK_FMT_16MM, SPEAK_FMT_S16,
                          SPEAK_FMT_2PERF, SPEAK_FMT_S35, SPEAK_FMT_65MM };
    const char* names[6] = { "Super 8", "16mm", "Super 16", "35mm 2-perf", "Super 35", "65mm" };
    const float heights[6] = { 4.01f, 7.49f, 7.41f, 9.35f, 18.66f, 23.01f };
    float gs[6], hr[6], ga[6], gr[6];
    bool hOK = true, gOK = true, hConst = true, aOK = true, rOK = true, rangeOK = true;
    for (int i = 0; i < 6; ++i) formatDefaults(fmts[i], gs[i], hr[i], ga[i], gr[i]);
    for (int i = 0; i < 6; ++i) {
        const float h = formatHeightMm(fmts[i]);
        if (std::fabs(h - heights[i]) > 1e-4f) hOK = false;
        const float G = std::pow(18.66f / heights[i], 0.8f);
        if (std::fabs(ga[i] - G) > 1e-4f) aOK = false;
        if (std::fabs(gs[i] - 0.148f * G) > 1e-4f) gOK = false;
        const float wantR = G <= 1.0f ? 0.0f : std::fmin(0.8f, 0.3f * (G - 1.0f));
        if (std::fabs(gr[i] - wantR) > 1e-4f) rOK = false;
        if (std::fabs(hr[i] * h / (hr[4] * heights[4]) - 1.0f) > 1e-3f) hConst = false;
        // The values stay inside the sliders' UI ranges (an applier that writes
        // out-of-range values gets silently clamped into a lie).
        if (gs[i] < 0.05f || gs[i] > 1.5f || hr[i] < 0.05f || hr[i] > 8.0f ||
            ga[i] < 0.0f || ga[i] > 4.0f || gr[i] < 0.0f || gr[i] > 1.0f) rangeOK = false;
        printf("    %-12s h=%5.2f mm  amount %.3f  grain %.3f%%H (%.2f px@1080)  rough %.3f  hal %.2f%%H\n",
               names[i], h, ga[i], gs[i], gs[i] * 10.8f, gr[i], hr[i]);
    }
    check(hOK, "G47a aperture heights match the stated table");
    check(gOK, "G47b grain size == 0.148 x (18.66 / h)^0.8 on every gauge");
    check(hConst, "G47c halation: same physical ring on every gauge");
    check(aOK, "G47d grain amount == (18.66 / h)^0.8 on every gauge");
    check(rOK, "G47e roughness == min(0.8, 0.3 x (G - 1)), 0 at G <= 1");
    check(rangeOK, "G47f every written value is inside its slider range");
    check(std::fabs(ga[4] - 1.0f) < 1e-6f && std::fabs(gs[4] - 0.148f) < 1e-6f && gr[4] == 0.0f && gr[5] == 0.0f,
          "G47g Super 35 is the reference (1.0, 0.148%, rough 0); 65mm rough 0");
    check(std::fabs(ga[0] - 3.42f) < 0.02f && std::fabs(ga[1] - 2.08f) < 0.02f &&
          std::fabs(ga[5] - 0.85f) < 0.02f && std::fabs(gs[0] - 0.506f) < 0.005f &&
          std::fabs(gr[0] - 0.73f) < 0.01f && std::fabs(gr[1] - 0.32f) < 0.01f,
          "G47h spot values: Super 8 3.4 / 0.506% / rough 0.73, 16mm 2.1 / rough 0.32, 65mm 0.85");
    bool mono = true;   // smaller frame => bigger grain, more roughness (S16 < 16mm < S8 by height)
    const int byH[6] = { 0, 2, 1, 3, 4, 5 };   // ascending height
    for (int k = 0; k + 1 < 6; ++k)
        if (!(gs[byH[k]] > gs[byH[k + 1]] && ga[byH[k]] > ga[byH[k + 1]] && gr[byH[k]] >= gr[byH[k + 1]]))
            mono = false;
    check(mono, "G47i size, amount and roughness fall monotonically with frame height");
    float lgs, lhr, lga, lgr;
    formatDefaults(SPEAK_FMT_LEAVE, lgs, lhr, lga, lgr);
    check(formatHeightMm(SPEAK_FMT_LEAVE) == 0.0f && lgs == 0.0f && lhr == 0.0f && lga == 0.0f && lgr == 0.0f,
          "G47j (leave as set) has no frame height and writes nothing meaningful");

    // The visible claim: at the reference condition (preset values incl.
    // roughness, Colour 0.3) the output grain gets louder as the gauge gets
    // smaller. Super 8 > 16mm > Super 35 > 65mm.
    const int order[4] = { 0, 1, 4, 5 };
    double sd[4];
    for (int k = 0; k < 4; ++k) {
        const int i = order[k];
        sd[k] = refGrainSd(ga[i], gs[i], gr[i], 0.0f);
        printf("    %-12s output sd %.5f\n", names[i], sd[k]);
    }
    check(sd[0] > sd[1] && sd[1] > sd[2] && sd[2] > sd[3],
          "G47k output grain RMS is monotone: Super 8 > 16mm > Super 35 > 65mm");
}

// ------------------------------------------------------ G32 setup guide view
static void gateSetupGuide()
{
    printf("G45 the Setup Guide view: the recipe card the kernel draws\n");
    const int W = 960, H = 540;
    SpeakParams pr = grainParams(0.5f, 0.10f);
    pr.viewMode = SPEAK_VIEW_SETUP;
    std::vector<float> srcA = flatFrame(W, H, 0.18f, 1.0f);
    std::vector<float> srcB = flatFrame(W, H, 0.72f, 0.0f);
    std::vector<float> oa(srcA.size()), ob(srcB.size());
    speakFrame(srcA.data(), W, H, pr, oa.data());
    speakFrame(srcB.data(), W, H, pr, ob.data());
    // The card owns the frame: independent of the picture (RGB identical for
    // two different inputs), card background where there is no text.
    bool indep = true;
    for (size_t k = 0; k < oa.size(); k += 4)
        if (oa[k] != ob[k] || oa[k+1] != ob[k+1] || oa[k+2] != ob[k+2]) { indep = false; break; }
    check(indep, "G45a the card ignores the picture (documentation, not a view of it)");
    check(oa[0] == 0.045f, "G45b corner pixel is the card background");
    long lit = 0, blue = 0;
    for (size_t k = 0; k < oa.size(); k += 4) {
        if (oa[k] > 0.5f) lit++;
        if (oa[k+2] > 0.9f && oa[k] < 0.4f) blue++;
    }
    printf("    text pixels=%ld blue-wire pixels=%ld\n", lit, blue);
    check(lit > 5000, "G45c the recipe text is rasterized (thousands of lit pixels)");
    check(blue > 100, "G45d the BLUE key wire row is drawn blue");
    // Alpha contract holds in this view too (srcB's alpha is 0 — a forced-
    // opaque bug would read 1 here, so this check can actually fail).
    bool aPass = true;
    for (size_t k = 3; k < ob.size(); k += 4) if (ob[k] != 0.0f) aPass = false;
    check(aPass, "G45e alpha passthrough in the guide view");
}

static void gateGrainStructure()
{
    printf("G24 dye layers are independent and the grain has a SIZE\n");
    const int W = 192, H = 192;
    std::vector<float> src = flatFrame(W, H, 0.18f, 1.0f), dst(src.size());
    SpeakParams pr = grainParams(1.0f, 0.10f);
    pr.profile.grainColor = 1.0f;   // full colour: the layers fully independent (G51 covers < 1)
    speakFrame(src.data(), W, H, pr, dst.data());
    // R and G grain must be uncorrelated (separate emulsion layers).
    double sr = 0, sg = 0, srg = 0, vr = 0, vg = 0; size_t n = 0;
    for (size_t k = 0; k < src.size(); k += 4) {
        const double a = dst[k] - src[k], b = dst[k + 1] - src[k + 1];
        sr += a; sg += b; srg += a * b; vr += a * a; vg += b * b; n++;
    }
    const double corrRG = (srg / n - (sr / n) * (sg / n)) /
                          (std::sqrt(vr / n - (sr / n) * (sr / n)) * std::sqrt(vg / n - (sg / n) * (sg / n)) + 1e-30);
    printf("    corr(R grain, G grain) = %.4f\n", corrRG);
    check(std::fabs(corrRG) < 0.05, "G24a RGB dye layers are decorrelated (Colour 1)",
          (std::string("corr=") + std::to_string(corrRG)).c_str());

    // Size: at a coarse pitch (2% of H ~ 3.8px) neighbouring pixels must be
    // strongly correlated (the field is smooth at that scale); at the 1px floor
    // they must be nearly independent. A per-pixel white noise fails the first;
    // a blurred-only (lowpass, no bandpass) noise would ALSO pass this — the
    // bandpass half of the claim is the octave difference, asserted by the
    // near-zero MEAN of the field (DC killed), checked here too.
    auto lag1corr = [&](float sizePct) {
        std::vector<float> d2(src.size());
        SpeakParams p2 = grainParams(1.0f, sizePct);
        speakFrame(src.data(), W, H, p2, d2.data());
        double s = 0, s2 = 0, sl = 0; size_t m = 0;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x + 1 < W; ++x) {
                const size_t i = (static_cast<size_t>(y) * W + x) * 4;
                const double a = d2[i] - src[i], b = d2[i + 4] - src[i + 4];
                s += a; s2 += a * a; sl += a * b; m++;
            }
        const double mean = s / m;
        return std::make_pair((sl / m - mean * mean) / (s2 / m - mean * mean + 1e-30), mean);
    };
    const std::pair<double,double> fine = lag1corr(0.10f);   // ~1 px pitch
    const std::pair<double,double> coarse = lag1corr(2.0f);  // ~3.8 px pitch
    printf("    lag-1 correlation: fine %.3f, coarse %.3f; field mean %.2e\n",
           fine.first, coarse.first, coarse.second);
    check(coarse.first > 0.5, "G24b coarse grain is spatially smooth at its pitch (it has a size)",
          (std::string("corr=") + std::to_string(coarse.first)).c_str());
    // The expected fine-pitch value is NOT zero, and asserting < 0.35 failed on
    // correct code: at the 1 px floor the first octave is pure per-pixel hash
    // (lag-1 corr 0), but the SECOND octave sits at 2 px pitch and its smooth
    // field carries ~0.7 lag-1 correlation; the variance-weighted mix is
    // (0 * 1/3 + 0.7 * 1/3) / (2/3) ~ 0.35 — which is the bandpass DOING ITS
    // JOB, and 0.359 measured. Gate the honest claims: well below the coarse
    // pitch (size responds), and below the derived 0.35 + margin.
    check(fine.first < 0.45 && fine.first < coarse.first - 0.4,
          "G24c fine grain decorrelates fast (octave mix ~0.35 by derivation)",
          (std::string("corr=") + std::to_string(fine.first)).c_str());
    check(std::fabs(coarse.second) < 2e-3, "G24d the grain field has ~zero DC (the bandpass claim)",
          (std::string("mean=") + std::to_string(coarse.second)).c_str());
}

// ------------------------------------------------- G50 grain shape (M1)
// Roughness mixes per-pixel noise into the bandpass (spectrum moves UP),
// Softness mixes the band one octave lower (spectrum moves DOWN). Both are
// equal-power mixes of unit-variance fields, so the RMS holds while the
// spectrum moves. At 0/0 the field is the pre-M1 bandpass, bit for bit.
static void grainLag1(const std::vector<float>& src, const std::vector<float>& dst,
                      int W, int H, double& lag1, double& rmsD)
{
    double s = 0, s2 = 0, sl = 0; size_t m = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x + 1 < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const double a = density10(dst[i]) - density10(src[i]);
            const double b = density10(dst[i + 4]) - density10(src[i + 4]);
            s += a; s2 += a * a; sl += a * b; m++;
        }
    const double mean = s / m;
    lag1 = (sl / m - mean * mean) / (s2 / m - mean * mean + 1e-30);
    rmsD = std::sqrt(s2 / m);
}

static void gateGrainShape()
{
    printf("G50 grain shape: Roughness / Softness move the spectrum, not the RMS\n");
    const int W = 256, H = 256;
    // (a) 0/0 is the pre-M1 grain BIT FOR BIT: recompute the old formula
    // (D + a*sqrt(Dc)*grainBand) here on a gradient and compare exactly.
    std::vector<float> src(static_cast<size_t>(W) * H * 4), dst(src.size());
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            src[i] = 0.01f + 0.9f * x / (W - 1); src[i + 1] = 0.02f + 0.7f * y / (H - 1);
            src[i + 2] = 0.18f; src[i + 3] = 1.0f;
        }
    SpeakParams p0 = grainParams(1.3f, 0.30f);
    p0.profile.grainRough = 0.0f; p0.profile.grainSoft = 0.0f;
    p0.profile.grainColor = 1.0f;   // per-channel fields only (G51a pins c=1)
    speakFrame(src.data(), W, H, p0, dst.data());
    const float sz = grainSizePx(H, p0);
    const float a = p0.profile.grainAmount * kGrainScale;
    bool exact = true;
    for (int y = 0; y < H && exact; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            for (int c = 0; c < 3; ++c) {
                const float D = density10(src[i + c]);
                const float Dc = D < 0.0f ? 0.0f : (D > kGrainDCap ? kGrainDCap : D);
                const float n = grainBand(static_cast<float>(x), static_cast<float>(y), sz,
                                          static_cast<uint32_t>(p0.frameIndex), static_cast<uint32_t>(c));
                const float want = pow10f(-(D + a * std::sqrt(Dc) * n));
                if (dst[i + c] != want) { exact = false; break; }
            }
        }
    check(exact, "G50a Roughness 0 + Softness 0 (Colour 1) == the pre-M1 bandpass grain, bit for bit");

    // (b)(c)(d) spectrum moves, RMS holds. Flat 18% gray at the 35mm
    // reference pitch (~1.6 px — 0.625% of 256), where lag-1 correlation is
    // neither saturated nor zero, so it can move both ways.
    std::vector<float> flat = flatFrame(W, H, 0.18f, 1.0f), out(flat.size());
    auto run = [&](float r, float sft, double& lag1, double& rms) {
        SpeakParams pr = grainParams(1.0f, 0.625f);
        pr.profile.grainRough = r; pr.profile.grainSoft = sft;
        speakFrame(flat.data(), W, H, pr, out.data());
        grainLag1(flat, out, W, H, lag1, rms);
    };
    double l0, r0, lr, rr, ls, rs, lb, rb, lh, rh;
    run(0.0f, 0.0f, l0, r0);
    run(1.0f, 0.0f, lr, rr);
    run(0.0f, 1.0f, ls, rs);
    run(1.0f, 1.0f, lb, rb);
    run(0.5f, 0.5f, lh, rh);
    printf("    lag-1 corr / rmsD:  base %.3f / %.5f   rough1 %.3f / %.5f   soft1 %.3f / %.5f\n"
           "                        both1 %.3f / %.5f   half %.3f / %.5f\n",
           l0, r0, lr, rr, ls, rs, lb, rb, lh, rh);
    check(lr < l0 - 0.15, "G50b Roughness 1 moves the spectrum UP (neighbours decorrelate)",
          (std::to_string(l0) + " -> " + std::to_string(lr)).c_str());
    check(ls > l0 + 0.05, "G50c Softness 1 moves the spectrum DOWN (neighbours correlate)",
          (std::to_string(l0) + " -> " + std::to_string(ls)).c_str());
    const double worst = std::fmax(std::fmax(std::fabs(rr / r0 - 1.0), std::fabs(rs / r0 - 1.0)),
                                   std::fmax(std::fabs(rb / r0 - 1.0), std::fabs(rh / r0 - 1.0)));
    check(worst < 0.10, "G50d RMS holds within +-10% at every Roughness/Softness setting",
          std::to_string(worst).c_str());

    // (e)(f) the shaped grain keeps the module's other claims: dye layers
    // independent, frames independent.
    SpeakParams pb = grainParams(1.0f, 0.625f);
    pb.profile.grainRough = 1.0f; pb.profile.grainSoft = 1.0f; pb.profile.grainColor = 1.0f;
    speakFrame(flat.data(), W, H, pb, out.data());
    double sr = 0, sg = 0, srg = 0, vr = 0, vg = 0; size_t n = 0;
    for (size_t k = 0; k < flat.size(); k += 4) {
        const double x = out[k] - flat[k], y = out[k + 1] - flat[k + 1];
        sr += x; sg += y; srg += x * y; vr += x * x; vg += y * y; n++;
    }
    const double cRG = (srg / n - (sr / n) * (sg / n)) /
                       (std::sqrt(vr / n - (sr / n) * (sr / n)) * std::sqrt(vg / n - (sg / n) * (sg / n)) + 1e-30);
    check(std::fabs(cRG) < 0.05, "G50e shaped grain at Colour 1: RGB dye layers stay decorrelated",
          std::to_string(cRG).c_str());
    std::vector<float> out2(flat.size());
    pb.frameIndex = 8;
    speakFrame(flat.data(), W, H, pb, out2.data());
    double s0 = 0, s1 = 0, s01 = 0, v0 = 0, v1 = 0; n = 0;
    for (size_t k = 0; k < flat.size(); k += 4) {
        const double x = out[k] - flat[k], y = out2[k] - flat[k];
        s0 += x; s1 += y; s01 += x * y; v0 += x * x; v1 += y * y; n++;
    }
    const double cT = (s01 / n - (s0 / n) * (s1 / n)) /
                      (std::sqrt(v0 / n - (s0 / n) * (s0 / n)) * std::sqrt(v1 / n - (s1 / n) * (s1 / n)) + 1e-30);
    check(std::fabs(cT) < 0.05, "G50f shaped grain: consecutive frames stay uncorrelated",
          std::to_string(cT).c_str());
}

// ------------------------------------------------- G51 grain colour (M1)
// Colour c mixes a SHARED (mono) field into every dye layer, equal-power:
// n = sqrt(1-c) n_mono + sqrt(c) n_channel. Per-channel variance is
// unchanged, the inter-channel correlation is 1-c, and c = 1 is the
// per-channel grain bit for bit.
static double corrOf(const std::vector<float>& src, const std::vector<float>& a, int ca,
                     const std::vector<float>& b, int cb)
{
    double sa = 0, sb = 0, sab = 0, va = 0, vb = 0; size_t n = 0;
    for (size_t k = 0; k < src.size(); k += 4) {
        const double x = density10(a[k + ca]) - density10(src[k + ca]);
        const double y = density10(b[k + cb]) - density10(src[k + cb]);
        sa += x; sb += y; sab += x * y; va += x * x; vb += y * y; n++;
    }
    return (sab / n - (sa / n) * (sb / n)) /
           (std::sqrt(va / n - (sa / n) * (sa / n)) * std::sqrt(vb / n - (sb / n) * (sb / n)) + 1e-30);
}

static void gateGrainColour()
{
    printf("G51 grain colour: mono <-> independent dye layers, variance held\n");
    const int W = 256, H = 256;
    // (a) Colour 1 == the per-channel field, bit for bit (shaped grain too).
    std::vector<float> src(static_cast<size_t>(W) * H * 4), dst(src.size());
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            src[i] = 0.01f + 0.9f * x / (W - 1); src[i + 1] = 0.02f + 0.7f * y / (H - 1);
            src[i + 2] = 0.18f; src[i + 3] = 1.0f;
        }
    SpeakParams p1 = grainParams(1.3f, 0.30f);
    p1.profile.grainRough = 0.4f; p1.profile.grainSoft = 0.3f; p1.profile.grainColor = 1.0f;
    speakFrame(src.data(), W, H, p1, dst.data());
    const float sz = grainSizePx(H, p1);
    const float a = p1.profile.grainAmount * kGrainScale;
    bool exact = true;
    for (int y = 0; y < H && exact; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            for (int c = 0; c < 3; ++c) {
                const float D = density10(src[i + c]);
                const float Dc = D < 0.0f ? 0.0f : (D > kGrainDCap ? kGrainDCap : D);
                const float n = grainField(static_cast<float>(x), static_cast<float>(y), sz,
                                           static_cast<uint32_t>(p1.frameIndex), static_cast<uint32_t>(c),
                                           0.4f, 0.3f);
                if (dst[i + c] != pow10f(-(D + a * std::sqrt(Dc) * n))) { exact = false; break; }
            }
        }
    check(exact, "G51a Colour 1 == the per-channel grain, bit for bit");

    // (b) inter-channel correlation == 1 - c.
    std::vector<float> flat = flatFrame(W, H, 0.18f, 1.0f), out(flat.size());
    const float cs[3] = { 0.0f, 0.3f, 1.0f };
    double crg[3], cgb[3];
    for (int k = 0; k < 3; ++k) {
        SpeakParams pr = grainParams(1.0f, 0.625f);
        pr.profile.grainColor = cs[k];
        speakFrame(flat.data(), W, H, pr, out.data());
        crg[k] = corrOf(flat, out, 0, out, 1);
        cgb[k] = corrOf(flat, out, 1, out, 2);
        printf("    colour %.1f: corr(R,G) %.4f  corr(G,B) %.4f  (want %.1f)\n", cs[k], crg[k], cgb[k], 1.0 - cs[k]);
    }
    check(crg[0] > 0.99 && cgb[0] > 0.99, "G51b Colour 0: one shared field (monochrome grain)");
    check(std::fabs(crg[1] - 0.7) < 0.05 && std::fabs(cgb[1] - 0.7) < 0.05, "G51c Colour 0.3: channel correlation ~0.7");
    check(std::fabs(crg[2]) < 0.05 && std::fabs(cgb[2]) < 0.05, "G51d Colour 1: channels independent");

    // (e) per-channel sd does not depend on c; luma sd rises as c falls.
    double l0, l3, l1;
    const double s0 = refGrainSd(1.0f, 0.148f, 0.0f, 0.0f, 3, &l0, 0.0f);
    const double s3 = refGrainSd(1.0f, 0.148f, 0.0f, 0.0f, 3, &l3, 0.3f);
    const double s1 = refGrainSd(1.0f, 0.148f, 0.0f, 0.0f, 3, &l1, 1.0f);
    printf("    reference sd per channel / luma:  c0 %.5f / %.5f   c0.3 %.5f / %.5f   c1 %.5f / %.5f\n",
           s0, l0, s3, l3, s1, l1);
    const double spread = (std::fmax(s0, std::fmax(s3, s1)) - std::fmin(s0, std::fmin(s3, s1))) / s3;
    check(spread < 0.03, "G51e per-channel sd is independent of Colour (within 3%)", std::to_string(spread).c_str());
    check(l0 > l3 * 1.05 && l3 > l1 * 1.05, "G51f luma sd rises as Colour falls (channels move together)");

    // (g) the shared field still boils.
    SpeakParams pt = grainParams(1.0f, 0.625f);
    pt.profile.grainColor = 0.0f;
    std::vector<float> o1(flat.size()), o2(flat.size());
    pt.frameIndex = 40; speakFrame(flat.data(), W, H, pt, o1.data());
    pt.frameIndex = 41; speakFrame(flat.data(), W, H, pt, o2.data());
    const double ct = corrOf(flat, o1, 0, o2, 0);
    check(std::fabs(ct) < 0.05, "G51g Colour 0: consecutive frames stay uncorrelated", std::to_string(ct).c_str());
}

// =========================================================================
// BLOOM GATES (G25-G31). The module's claims, each measured; the control-arm
// duties live inside them: G26 proves the ADDITIVE strawman (video-game
// screen bloom) fails conservation by construction, and G29 pins the veil's
// lerp structure — the frame-luminance floor a plain Gaussian mix cannot
// produce at any sigma.
// =========================================================================
static SpeakParams bloomParams(float amount, float radiusPct, float veil)
{
    SpeakParams pr = {};
    pr.inputColorSpace = SPEAK_CS_LINEAR;   // identity spine: bloom acts on raw linear
    pr.outputMode = SPEAK_OUT_WORKING;
    pr.strength = 1.0f;
    pr.viewMode = SPEAK_VIEW_RESULT;
    pr.enableTone = 0; pr.enableDye = 0; pr.enableSplit = 0; pr.enableOptics = pr.enableHalation = pr.enableDiffusion = pr.enableTemporal = 1;
    pr.profile = neutralProfile();
    pr.profile.halAmount = 0.0f;
    pr.profile.bloomAmount = amount;
    pr.profile.bloomRadius = radiusPct;
    pr.profile.bloomVeil   = veil;
    return pr;
}

// Interior disc scene: RGBA, dark floor + a bright disc at centre, zero near
// the borders so clamp-to-edge losses stay out of the energy ledger.
static void bloomScene(std::vector<float>& img, int W, int H,
                       float discR, float floorLin,
                       float vr, float vg, float vb)
{
    img.assign(static_cast<size_t>(W) * H * 4, 0.0f);
    const float cx = W * 0.5f, cy = H * 0.5f;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const float dx = x - cx, dy = y - cy;
            const bool in = (dx * dx + dy * dy) <= discR * discR;
            img[i + 0] = in ? vr : floorLin;
            img[i + 1] = in ? vg : floorLin;
            img[i + 2] = in ? vb : floorLin;
            img[i + 3] = 1.0f;
        }
}

static double frameEnergy(const std::vector<float>& img)
{
    double s = 0.0;
    for (size_t k = 0; k < img.size(); k += 4)
        s += static_cast<double>(img[k]) + img[k + 1] + img[k + 2];
    return s;
}

static void gateBloomIdentity()
{
    printf("G25 bloom identity + the enable gates\n");
    const int W = 96, H = 64;
    std::vector<float> src, a, b;
    bloomScene(src, W, H, 6.0f, 0.05f, 2.0f, 2.0f, 2.0f);
    a.resize(src.size()); b.resize(src.size());

    // amount 0 == a params block with the whole optics group disabled, with a
    // REAL look running (tone on): the bloom branch must be provably dead.
    SpeakParams p1 = bloomParams(0.0f, 4.0f, 0.5f);
    p1.enableTone = 1; p1.inputColorSpace = SPEAK_CS_DWG_INTERMEDIATE;
    SpeakParams p2 = p1; p2.enableDiffusion = 0;
    speakFrame(src.data(), W, H, p1, a.data());
    speakFrame(src.data(), W, H, p2, b.data());
    check(std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0,
          "G25a amount=0 is bit-exact (vs Diffusion group off, look running)");

    // enableDiffusion=0 kills a live amount; strength=0 kills it too.
    SpeakParams p3 = bloomParams(0.8f, 4.0f, 0.3f); p3.enableDiffusion = 0;
    speakFrame(src.data(), W, H, p3, a.data());
    check(std::memcmp(a.data(), src.data(), a.size() * sizeof(float)) == 0,
          "G25b enableDiffusion=0 -> bit-exact pass-through (linear identity spine)");
    SpeakParams p4 = bloomParams(0.8f, 4.0f, 0.3f); p4.strength = 0.0f;
    speakFrame(src.data(), W, H, p4, a.data());
    check(std::memcmp(a.data(), src.data(), a.size() * sizeof(float)) == 0,
          "G25c strength=0 -> bit-exact pass-through");
}

static void gateBloomEnergy()
{
    printf("G26 bloom conserves total linear energy (and the additive strawman does not)\n");
    const int W = 192, H = 128;
    std::vector<float> src, dst;
    // disc sigma at radius 2% of H = 2.56 px; keep everything >= 8 sigma from
    // borders so decimation clamp losses stay negligible in the ledger.
    bloomScene(src, W, H, 5.0f, 0.02f, 4.0f, 4.0f, 4.0f);
    dst.resize(src.size());
    const double e0 = frameEnergy(src);

    const float configs[][3] = { {1.0f, 2.0f, 0.0f}, {0.5f, 2.0f, 0.0f},
                                 {1.0f, 6.0f, 0.0f}, {1.0f, 2.0f, 0.5f},
                                 {0.7f, 4.0f, 0.9f} };
    for (int k = 0; k < 5; ++k) {
        SpeakParams pr = bloomParams(configs[k][0], configs[k][1], configs[k][2]);
        speakFrame(src.data(), W, H, pr, dst.data());
        const double e1 = frameEnergy(dst);
        const double rel = std::fabs(e1 - e0) / e0;
        char label[128];
        std::snprintf(label, sizeof label,
                      "G26a energy conserved (a=%.1f r=%.0f%% v=%.1f) rel=%.5f",
                      configs[k][0], configs[k][1], configs[k][2], rel);
        check(rel < 0.002, label, (std::string("rel=") + std::to_string(rel)).c_str());
    }

    // THE STRAWMAN MUST FAIL. Additive screen bloom (out = L + a*S) — the
    // model this module deliberately is not — violates the ledger by roughly
    // the whole scattered fraction. If this ever PASSES the same tolerance,
    // the energy gate has lost its teeth.
    {
        SpeakParams pr = bloomParams(1.0f, 2.0f, 0.0f);
        std::vector<float> lookBuf(static_cast<size_t>(W) * H * 3),
                           arena(static_cast<size_t>(halArenaPixels(W, H)) * 3),
                           scat(static_cast<size_t>(W) * H * 3);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const size_t i = (static_cast<size_t>(y) * W + x) * 4;
                const size_t j = (static_cast<size_t>(y) * W + x) * 3;
                lookBuf[j + 0] = src[i + 0]; lookBuf[j + 1] = src[i + 1]; lookBuf[j + 2] = src[i + 2];
            }
        buildBloomScatter(lookBuf.data(), W, H, pr, arena.data(), scat.data());
        double eAdd = 0.0;
        for (size_t j = 0; j < scat.size(); ++j) eAdd += lookBuf[j] + scat[j]; // out = L + 1.0*S
        const double relAdd = std::fabs(eAdd - e0) / e0;
        check(relAdd > 0.5, "G26b the ADDITIVE strawman fails the same ledger (gate has teeth)",
              (std::string("additive rel=") + std::to_string(relAdd)).c_str());
    }
}

static void gateBloomBorrow()
{
    printf("G27 bloom borrows: source dims, surround lifts\n");
    const int W = 192, H = 128;
    std::vector<float> src, dst;
    bloomScene(src, W, H, 5.0f, 0.02f, 4.0f, 4.0f, 4.0f);
    dst.resize(src.size());
    SpeakParams pr = bloomParams(0.6f, 2.0f, 0.0f);
    speakFrame(src.data(), W, H, pr, dst.data());
    const float sig = bloomSigmaPx(H, pr);
    const float cx = W * 0.5f, cy = H * 0.5f;
    const size_t ic = (static_cast<size_t>(cy) * W + static_cast<size_t>(cx)) * 4;
    check(dst[ic] < src[ic], "G27a the disc centre LOST light (borrowed, not copied)",
          (std::to_string(src[ic]) + " -> " + std::to_string(dst[ic])).c_str());
    double lift = 0.0; int n = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const float dx = x - cx, dy = y - cy;
            const float r = std::sqrt(dx * dx + dy * dy);
            if (r > 5.0f + sig && r < 5.0f + 3.0f * sig) {
                const size_t i = (static_cast<size_t>(y) * W + x) * 4;
                lift += dst[i] - src[i]; n++;
            }
        }
    check(n > 0 && lift / n > 1e-4, "G27b the annulus GAINED the borrowed light",
          (std::string("mean lift=") + std::to_string(n ? lift / n : 0.0)).c_str());
}

static void gateBloomNeutral()
{
    printf("G28 bloom is spectrally neutral (a blue lamp blooms BLUE — halation's inverse)\n");
    const int W = 192, H = 128;
    std::vector<float> src, dst;
    bloomScene(src, W, H, 5.0f, 0.01f, 0.0f, 0.0f, 4.0f);   // saturated blue disc
    dst.resize(src.size());
    SpeakParams pr = bloomParams(0.8f, 2.0f, 0.0f);
    speakFrame(src.data(), W, H, pr, dst.data());
    const float sig = bloomSigmaPx(H, pr);
    const float cx = W * 0.5f, cy = H * 0.5f;
    double liftR = 0.0, liftB = 0.0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const float dx = x - cx, dy = y - cy;
            const float r = std::sqrt(dx * dx + dy * dy);
            if (r > 5.0f + sig && r < 5.0f + 3.0f * sig) {
                const size_t i = (static_cast<size_t>(y) * W + x) * 4;
                liftR += dst[i + 0] - src[i + 0];
                liftB += dst[i + 2] - src[i + 2];
            }
        }
    check(liftB > 0.0 && liftB > 20.0 * std::fabs(liftR),
          "G28 blue halo, no red tint (glass has no AH layer)",
          (std::string("liftB/liftR=") + std::to_string(liftR != 0.0 ? liftB / liftR : 1e9)).c_str());
}

static void gateBloomVeil()
{
    printf("G29 the veiling floor: exact lerp structure + luminance-scaled black lift\n");
    const int W = 192, H = 128;
    std::vector<float> src;
    bloomScene(src, W, H, 5.0f, 0.02f, 4.0f, 4.0f, 4.0f);
    std::vector<float> lookBuf(static_cast<size_t>(W) * H * 3),
                       arena(static_cast<size_t>(halArenaPixels(W, H)) * 3),
                       s0(static_cast<size_t>(W) * H * 3),
                       s25(static_cast<size_t>(W) * H * 3),
                       s50(static_cast<size_t>(W) * H * 3);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const size_t j = (static_cast<size_t>(y) * W + x) * 3;
            lookBuf[j + 0] = src[i + 0]; lookBuf[j + 1] = src[i + 1]; lookBuf[j + 2] = src[i + 2];
        }
    buildBloomScatter(lookBuf.data(), W, H, bloomParams(1, 2, 0.00f), arena.data(), s0.data());
    buildBloomScatter(lookBuf.data(), W, H, bloomParams(1, 2, 0.25f), arena.data(), s25.data());
    buildBloomScatter(lookBuf.data(), W, H, bloomParams(1, 2, 0.50f), arena.data(), s50.data());
    // S_v = (1-v)*S_0 + v*C with C independent of v: recover C from two veil
    // settings and demand they agree pixel-for-pixel. This pins "bloomVeil is
    // the veil's SHARE" as arithmetic, not vibes.
    float maxDiff = 0.0f, maxC = 0.0f;
    for (size_t j = 0; j < s0.size(); ++j) {
        const float c25 = (s25[j] - 0.75f * s0[j]) / 0.25f;
        const float c50 = (s50[j] - 0.50f * s0[j]) / 0.50f;
        maxDiff = std::fmax(maxDiff, std::fabs(c25 - c50));
        maxC = std::fmax(maxC, std::fabs(c50));
    }
    check(maxDiff < 1e-4f * std::fmax(maxC, 1.0f),
          "G29a S_v == (1-v)S_0 + v*C exactly (C the coarsest level)",
          (std::string("max residual=") + std::to_string(maxDiff)).c_str());
    // The far floor rises with v (black-lift), and the veil light scales with
    // the frame's own luminance: doubling the scene doubles C.
    const size_t far0 = (static_cast<size_t>(4) * W + 4) * 3;
    check(s50[far0] > s0[far0] + 1e-5f, "G29b far-corner floor rises with veil",
          (std::to_string(s0[far0]) + " -> " + std::to_string(s50[far0])).c_str());
    std::vector<float> look2(lookBuf);
    for (size_t j = 0; j < look2.size(); ++j) look2[j] *= 2.0f;
    std::vector<float> s50x2(s50.size());
    buildBloomScatter(look2.data(), W, H, bloomParams(1, 2, 0.50f), arena.data(), s50x2.data());
    const float ratio = s50x2[far0] / std::fmax(s50[far0], 1e-9f);
    check(std::fabs(ratio - 2.0f) < 1e-3f,
          "G29c the veil scales with frame luminance (x2 scene -> x2 floor)",
          (std::string("ratio=") + std::to_string(ratio)).c_str());
}

static void gateBloomResolution()
{
    printf("G30 bloom radius is format-relative (proxy holds its scale)\n");
    // Same fractional scene at two sizes; compare the annulus lift profile at
    // matched FRACTIONAL radii (the G16 contract, applied to the bloom read).
    const int sizes[2][2] = { {480, 270}, {960, 540} };
    double prof[2][3];
    for (int s = 0; s < 2; ++s) {
        const int W = sizes[s][0], H = sizes[s][1];
        std::vector<float> src, dst;
        bloomScene(src, W, H, 0.02f * H, 0.02f, 4.0f, 4.0f, 4.0f);
        dst.resize(src.size());
        SpeakParams pr = bloomParams(0.8f, 3.0f, 0.2f);
        speakFrame(src.data(), W, H, pr, dst.data());
        const float cx = W * 0.5f, cy = H * 0.5f;
        const float fr[3] = { 0.05f, 0.10f, 0.20f };   // fractions of H
        for (int k = 0; k < 3; ++k) {
            double lift = 0.0; int n = 0;
            const float rLo = fr[k] * H * 0.9f, rHi = fr[k] * H * 1.1f;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const float dx = x - cx, dy = y - cy;
                    const float r = std::sqrt(dx * dx + dy * dy);
                    if (r >= rLo && r <= rHi) {
                        const size_t i = (static_cast<size_t>(y) * W + x) * 4;
                        lift += dst[i] - src[i]; n++;
                    }
                }
            prof[s][k] = n ? lift / n : 0.0;
        }
    }
    for (int k = 0; k < 3; ++k) {
        const double rel = std::fabs(prof[0][k] - prof[1][k]) /
                           std::fmax(std::fabs(prof[1][k]), 1e-9);
        char label[96];
        std::snprintf(label, sizeof label,
                      "G30 lift at r=%d%%H matches across 2x resolution (rel=%.3f)",
                      static_cast<int>((k == 0 ? 5 : k == 1 ? 10 : 20)), rel);
        check(rel < 0.10, label);
    }
}

static void gateBloomScopeSeesBloom()
{
    printf("G31 the density parade measures bloom (the L3 rule, third module)\n");
    const int W = 192, H = 128;
    std::vector<float> src;
    bloomScene(src, W, H, 8.0f, 0.02f, 4.0f, 4.0f, 4.0f);
    SpeakParams pr = bloomParams(1.0f, 4.0f, 0.5f);
    pr.scopeDensity = 1;
    std::vector<float> lookBuf(static_cast<size_t>(W) * H * 3),
                       arena(static_cast<size_t>(halArenaPixels(W, H)) * 3),
                       scat(static_cast<size_t>(W) * H * 3);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const size_t j = (static_cast<size_t>(y) * W + x) * 3;
            lookBuf[j + 0] = src[i + 0]; lookBuf[j + 1] = src[i + 1]; lookBuf[j + 2] = src[i + 2];
        }
    buildBloomScatter(lookBuf.data(), W, H, pr, arena.data(), scat.data());
    std::vector<uint32_t> withB(SPEAK_STATS_UINTS), blind(SPEAK_STATS_UINTS);
    computeStats(src.data(), nullptr, nullptr, scat.data(), W, H, pr, nullptr, withB.data());
    computeStats(src.data(), nullptr, nullptr, nullptr,     W, H, pr, nullptr, blind.data());
    int diff = 0;
    for (int k = 0; k < SPEAK_WF_COLS * SPEAK_WF_ROWS * 3; ++k)
        if (withB[SPEAK_STATS_WF + k] != blind[SPEAK_STATS_WF + k]) diff++;
    check(diff > 0, "G31 a bloom-blind parade differs (so the wiring is load-bearing)",
          (std::string("cells differing=") + std::to_string(diff)).c_str());
}

// =========================================================================
// VIGNETTE GATES (G32-G34): closed-form cos^4, injection site, halation
// coupling. WEAVE GATES (G35-G38): identity/determinism, Catmull-Rom
// correctness, displacement statistics, pinned scopes. REVIEW GATES
// (G39-G42): the adversarial round's teeth — NaN containment, matte-domain
// alpha, profile/share/anisotropy pins, and the views nobody had gated.
// =========================================================================
static void gateVignette()
{
    printf("G32 vignette: identity, closed form, symmetry\n");
    const int W = 192, H = 108;
    SpeakParams pr = bloomParams(0.0f, 4.0f, 0.0f);   // linear identity spine
    pr.profile.vignAmount = 0.0f;
    std::vector<float> src, dst;
    bloomScene(src, W, H, 8.0f, 0.10f, 1.0f, 1.0f, 1.0f);
    dst.resize(src.size());
    speakFrame(src.data(), W, H, pr, dst.data());
    check(std::memcmp(dst.data(), src.data(), src.size() * sizeof(float)) == 0,
          "G32a amount=0 is bit-exact pass-through");

    pr.profile.vignAmount = 1.0f; pr.profile.vignField = 27.0f;
    // centre gain is exactly 1 at ANY amount (r=0 -> cos^4(0)=1)
    const float gc = vignGain(W / 2, H / 2, W + 1, H + 1, pr); // odd dims: exact centre
    check(std::fabs(gc - 1.0f) < 1e-6f, "G32b centre gain == 1 exactly",
          (std::to_string(gc)).c_str());
    // corner matches the closed form
    const float t = std::tan(27.0f * 0.017453293f);
    const float c2 = 1.0f / (1.0f + t * t);
    const float want = c2 * c2;
    const float g00 = vignGain(0, 0, W, H, pr);
    check(std::fabs(g00 - want) < 1e-5f, "G32c corner gain == cos^4(field) closed form",
          (std::to_string(g00) + " want " + std::to_string(want)).c_str());
    // four corners identical (radial symmetry), monotone along the top row
    const float g10 = vignGain(W - 1, 0, W, H, pr);
    const float g01 = vignGain(0, H - 1, W, H, pr);
    const float g11 = vignGain(W - 1, H - 1, W, H, pr);
    check(std::fabs(g00 - g10) < 1e-6f && std::fabs(g00 - g01) < 1e-6f &&
          std::fabs(g00 - g11) < 1e-6f, "G32d four corners identical");
    bool mono = true;
    for (int x = 1; x <= W / 2; ++x)
        if (vignGain(x, H / 2, W, H, pr) < vignGain(x - 1, H / 2, W, H, pr) - 1e-7f)
            mono = false;
    check(mono, "G32e gain rises monotonically toward centre");
}

static void gateVignetteSite()
{
    printf("G33 vignette sits BEFORE the curve (corners ride the toe)\n");
    // The claim as arithmetic: a corner pixel through the full look must
    // equal a centre pixel whose SCENE light was pre-scaled by the same
    // gain. Only a pre-curve injection site has that property; a post-look
    // dim would fail it on any nonlinear curve.
    SpeakParams pr = {};
    pr.inputColorSpace = SPEAK_CS_LINEAR;
    pr.outputMode = SPEAK_OUT_WORKING;
    pr.strength = 1.0f;
    pr.enableTone = 1; pr.enableOptics = pr.enableHalation = pr.enableDiffusion = pr.enableTemporal = 1;
    pr.profile = neutralProfile();
    pr.profile.vignAmount = 0.8f;
    const int W = 200, H = 120;
    float maxErr = 0.0f;
    for (int k = 0; k < 20; ++k) {
        const float lin = 0.02f * std::pow(1.5f, static_cast<float>(k));
        const float g = vignGain(3, 5, W, H, pr);     // a deep corner pixel
        float aR, aG, aB, bR, bG, bB;
        lookLinear(lin, lin, lin, 0, 0, 0, g,   pr, nullptr, aR, aG, aB);
        lookLinear(g * lin, g * lin, g * lin, 0, 0, 0, 1.0f, pr, nullptr, bR, bG, bB);
        maxErr = std::fmax(maxErr, std::fabs(aR - bR));
    }
    check(maxErr < 1e-6f, "G33 corner == centre with pre-scaled scene light",
          (std::string("max err ") + std::to_string(maxErr)).c_str());
}

static void gateVignetteHalation()
{
    printf("G34 light the lens never delivered cannot halate\n");
    // A corner highlight under heavy vignette must scatter LESS than the
    // same highlight at centre — the excess is extracted from vignetted
    // light. Compare total scatter energy of one disc placed both ways.
    const int W = 192, H = 128;
    SpeakParams pr = halParams(SPEAK_CS_LINEAR, 1.0f, 2.0f, 0.6f);
    pr.profile.vignAmount = 1.0f; pr.profile.vignField = 40.0f;
    std::vector<float> arena(static_cast<size_t>(halArenaPixels(W, H)) * 3),
                       scat(static_cast<size_t>(W) * H * 3);
    double e[2];
    for (int mode = 0; mode < 2; ++mode) {
        std::vector<float> img(static_cast<size_t>(W) * H * 4, 0.0f);
        const int cx = mode == 0 ? W / 2 : 6, cy = mode == 0 ? H / 2 : 6;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const size_t i = (static_cast<size_t>(y) * W + x) * 4;
                const bool in = (x - cx) * (x - cx) + (y - cy) * (y - cy) <= 16;
                img[i] = img[i + 1] = img[i + 2] = in ? 4.0f : 0.0f;
                img[i + 3] = 1.0f;
            }
        buildHalScatter(img.data(), W, H, pr, arena.data(), scat.data());
        double s = 0.0;
        for (size_t k = 0; k < scat.size(); ++k) s += scat[k];
        e[mode] = s;
    }
    check(e[1] < 0.6 * e[0], "G34 corner disc scatters less than centre disc",
          (std::to_string(e[1]) + " vs " + std::to_string(e[0])).c_str());
}

static void gateWeaveIdentity()
{
    printf("G35 weave: identity, determinism, view discipline\n");
    const int W = 160, H = 96;
    std::vector<float> src, a, b;
    bloomScene(src, W, H, 7.0f, 0.05f, 2.0f, 1.0f, 0.5f);
    a.resize(src.size()); b.resize(src.size());
    SpeakParams pr = bloomParams(0.0f, 4.0f, 0.0f);
    pr.profile.weaveAmount = 0.0f;
    speakFrame(src.data(), W, H, pr, a.data());
    check(std::memcmp(a.data(), src.data(), a.size() * sizeof(float)) == 0,
          "G35a amount=0 is bit-exact pass-through");

    pr.profile.weaveAmount = 0.3f; pr.frameIndex = 137;
    speakFrame(src.data(), W, H, pr, a.data());
    speakFrame(src.data(), W, H, pr, b.data());
    check(std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0,
          "G35b same frame index -> bit-identical output (deterministic)");
    check(std::memcmp(a.data(), src.data(), a.size() * sizeof(float)) != 0,
          "G35c the picture actually moved (weave is not a no-op)");

    // alpha moved WITH the picture — probed ACROSS A HARD MATTE EDGE (the
    // constant-alpha version of this check could not fail: review finding).
    // The delivered matte must equal the clamped resample AND stay in [0,1]
    // everywhere, every frame: CR's negative lobes invent confidences no
    // input had, and the clamp in weaveSamplePixel is the fix under test.
    {
        std::vector<float> esrc(src);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                esrc[(static_cast<size_t>(y) * W + x) * 4 + 3] = (x < W / 2) ? 0.0f : 1.0f;
        std::vector<float> edst(esrc.size());
        float aMin = 1e9f, aMax = -1e9f;
        for (int f = 0; f < 24; ++f) {
            pr.frameIndex = f;
            speakFrame(esrc.data(), W, H, pr, edst.data());
            for (size_t k = 3; k < edst.size(); k += 4) {
                aMin = std::fmin(aMin, edst[k]);
                aMax = std::fmax(aMax, edst[k]);
            }
        }
        check(aMin >= 0.0f && aMax <= 1.0f,
              "G35d delivered matte stays in [0,1] across a hard edge, 24 frames",
              (std::to_string(aMin) + ".." + std::to_string(aMax)).c_str());
        pr.frameIndex = 137;
        speakFrame(esrc.data(), W, H, pr, edst.data());
        float wdx, wdy; weaveDisp(pr, H, wdx, wdy);
        float ref[4];
        weaveSamplePixel(esrc.data(), W, H, (W / 2 - 1) - wdx, 50.0f - wdy, ref);
        const size_t ip = (static_cast<size_t>(50) * W + (W / 2 - 1)) * 4;
        check(std::fabs(edst[ip + 3] - ref[3]) < 1e-6f,
              "G35e alpha equals the (clamped) resample at the edge");
    }

    // diagnostics hold still: the isolated views are not displaced
    pr.viewMode = SPEAK_VIEW_INPUT;
    speakFrame(src.data(), W, H, pr, a.data());
    pr.profile.weaveAmount = 0.0f;
    speakFrame(src.data(), W, H, pr, b.data());
    check(std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0,
          "G35e Input view is pinned (weave is RESULT-only)");
}

// The render-vs-playback contract (SPEC-1.0 §3): the whole frame is a PURE
// function of frameIndex, so a shot rendered in sequence and the same shot
// scrubbed to any frame land bit-identical. Renders frames in a scrambled
// order and checks each against its canonical in-order render — a gate that
// fails the instant any hidden per-instance/temporal state leaks in.
static void gateWeaveRenderPlayback()
{
    printf("G48 weave: render == playback (frame is a pure function of index)\n");
    const int W = 160, H = 96;
    std::vector<float> src;
    bloomScene(src, W, H, 7.0f, 0.05f, 2.0f, 1.0f, 0.5f);
    SpeakParams pr = bloomParams(0.0f, 4.0f, 0.0f);
    pr.profile.weaveAmount = 0.35f; pr.profile.weaveSpeed = 1.3f;
    pr.enableGrain = 1; pr.profile.grainAmount = 0.5f;   // grain is per-frame too
    const int N = 12;
    std::vector<std::vector<float>> canon(N, std::vector<float>(src.size()));
    for (int f = 0; f < N; ++f) {                        // "render": in order
        pr.frameIndex = f;
        speakFrame(src.data(), W, H, pr, canon[f].data());
    }
    const int order[N] = { 7, 0, 11, 3, 9, 1, 5, 8, 2, 10, 4, 6 };  // "playback": scrubbed
    bool allMatch = true, allMoved = true;
    std::vector<float> tmp(src.size());
    for (int k = 0; k < N; ++k) {
        const int f = order[k];
        pr.frameIndex = f;
        speakFrame(src.data(), W, H, pr, tmp.data());
        if (std::memcmp(tmp.data(), canon[f].data(), tmp.size() * sizeof(float)) != 0)
            allMatch = false;
    }
    for (int f = 1; f < N; ++f)                           // distinct frames actually differ
        if (std::memcmp(canon[f].data(), canon[f - 1].data(), src.size() * sizeof(float)) == 0)
            allMoved = false;
    check(allMatch, "G48a scrubbed order == sequential order, every frame bit-identical");
    check(allMoved, "G48b consecutive frames DO differ (so the check above can fail)");
}

static void gateWeaveCR()
{
    printf("G36 Catmull-Rom: partition of unity, exact on linear ramps\n");
    const int W = 64, H = 48;
    std::vector<float> img(static_cast<size_t>(W) * H * 4);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            img[i + 0] = 0.7f;                          // flat
            img[i + 1] = 0.01f * static_cast<float>(x); // linear in x
            img[i + 2] = 0.02f * static_cast<float>(y); // linear in y
            img[i + 3] = 1.0f;
        }
    float out[4];
    float maxFlat = 0.0f, maxLinX = 0.0f, maxLinY = 0.0f;
    for (int k = 0; k < 50; ++k) {
        const float sx = 8.0f + 0.37f * static_cast<float>(k);
        const float sy = 6.0f + 0.29f * static_cast<float>(k);
        if (sx > W - 8 || sy > H - 8) break;
        weaveSamplePixel(img.data(), W, H, sx, sy, out);
        maxFlat = std::fmax(maxFlat, std::fabs(out[0] - 0.7f));
        maxLinX = std::fmax(maxLinX, std::fabs(out[1] - 0.01f * sx));
        maxLinY = std::fmax(maxLinY, std::fabs(out[2] - 0.02f * sy));
    }
    check(maxFlat < 1e-6f, "G36a flat field reproduced exactly (sum w == 1)");
    check(maxLinX < 1e-5f && maxLinY < 1e-5f,
          "G36b linear ramps reproduced exactly (interpolating kernel)",
          (std::to_string(maxLinX) + "/" + std::to_string(maxLinY)).c_str());
}

static void gateWeaveStats()
{
    printf("G37 weave displacement: bounded, centred, drift-dominated, format-relative\n");
    SpeakParams pr = bloomParams(0.0f, 4.0f, 0.0f);
    pr.profile.weaveAmount = 0.1f;   // 0.1% of H
    const int H1 = 1080;
    const float amp = 0.1f * 0.01f * H1;
    double sum = 0.0, sumAbs = 0.0, lag1 = 0.0, var = 0.0;
    float prev = 0.0f, dmax = 0.0f;
    const int N = 4096;
    std::vector<float> ys(N);
    for (int f = 0; f < N; ++f) {
        pr.frameIndex = f;
        float dx, dy;
        weaveDisp(pr, H1, dx, dy);
        dmax = std::fmax(dmax, std::fmax(std::fabs(dx) / amp, std::fabs(dy) / (1.4f * amp)));
        ys[f] = dy; sum += dy; sumAbs += std::fabs(dy);
    }
    const double mean = sum / N;
    for (int f = 0; f < N; ++f) var += (ys[f] - mean) * (ys[f] - mean);
    for (int f = 1; f < N; ++f) lag1 += (ys[f] - mean) * (ys[f - 1] - mean);
    lag1 /= (var > 0 ? var : 1);
    check(dmax <= 1.0f + 1e-4f, "G37a |displacement| bounded by the stated amplitude",
          (std::to_string(dmax)).c_str());
    check(std::fabs(mean) < 0.2 * (sumAbs / N),
          "G37b long-run mean ~ 0 (weave wanders, it does not drift away)");
    check(lag1 > 0.5, "G37c lag-1 autocorrelation > 0.5 (drift-dominated, not white)",
          (std::to_string(lag1)).c_str());
    // format-relative: same %, double the height, double the pixels — exact
    pr.frameIndex = 977;
    float dx1, dy1, dx2, dy2;
    weaveDisp(pr, 1080, dx1, dy1);
    weaveDisp(pr, 2160, dx2, dy2);
    check(std::fabs(dx2 - 2.0f * dx1) < 1e-4f && std::fabs(dy2 - 2.0f * dy1) < 1e-4f,
          "G37d displacement scales with frame height exactly");
}

static void gateWeaveScopesPinned()
{
    printf("G38 scopes are pinned under weave (chrome does not weave)\n");
    const int W = 640, H = 480;   // scope layout size used elsewhere in suite
    std::vector<float> src, a, b;
    bloomScene(src, W, H, 20.0f, 0.05f, 2.0f, 2.0f, 2.0f);
    a.resize(src.size()); b.resize(src.size());
    SpeakParams pr = bloomParams(0.0f, 4.0f, 0.0f);
    pr.enableTone = 1; pr.inputColorSpace = SPEAK_CS_DWG_INTERMEDIATE;
    pr.scopeHD = 1; pr.scopeDensity = 1;
    pr.profile.weaveAmount = 0.4f; pr.frameIndex = 55;
    speakFrame(src.data(), W, H, pr, a.data());
    pr.profile.weaveAmount = 0.0f;
    speakFrame(src.data(), W, H, pr, b.data());
    // every pixel the SCOPES own must be identical weave-on vs weave-off
    std::vector<uint32_t> zstats(SPEAK_STATS_UINTS, 0u);   // scope fns read stats
    int scopeDiff = 0, scopePix = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float sr, sg, sb;
            const bool inScope =
                hdScopePixel(x, y, W, H, pr, nullptr, zstats.data(), sr, sg, sb) ||
                densityScopePixel(x, y, W, H, pr, zstats.data(), sr, sg, sb);
            if (!inScope) continue;
            scopePix++;
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            if (a[i] != b[i] || a[i + 1] != b[i + 1] || a[i + 2] != b[i + 2])
                scopeDiff++;
        }
    check(scopePix > 1000, "G38a the scope region exists at this size",
          (std::to_string(scopePix)).c_str());
    check(scopeDiff == 0, "G38b scope pixels identical under weave",
          (std::to_string(scopeDiff) + " differed").c_str());
}

static void gateNaNContainment()
{
    printf("G39 one bad pixel stays one bad pixel (bloom must not spread NaN)\n");
    const int W = 192, H = 128;
    std::vector<float> src, dst;
    bloomScene(src, W, H, 5.0f, 0.18f, 1.0f, 1.0f, 1.0f);
    src[(static_cast<size_t>(64) * W + 96) * 4 + 0] = std::numeric_limits<float>::quiet_NaN();
    dst.resize(src.size());
    SpeakParams pr = bloomParams(0.3f, 4.0f, 0.10f);   // DEFAULT veil: the worst case
    speakFrame(src.data(), W, H, pr, dst.data());
    int bad = 0;
    for (size_t k = 0; k < dst.size(); k += 4)
        for (int c = 0; c < 3; ++c)
            if (!(dst[k + c] == dst[k + c])) { bad++; break; }
    check(bad <= 1, "G39a NaN input -> at most the one source pixel is bad",
          (std::to_string(bad) + " bad pixels").c_str());
    src[(static_cast<size_t>(64) * W + 96) * 4 + 0] = std::numeric_limits<float>::infinity();
    speakFrame(src.data(), W, H, pr, dst.data());
    bad = 0;
    for (size_t k = 0; k < dst.size(); k += 4)
        for (int c = 0; c < 3; ++c)
            if (!std::isfinite(dst[k + c])) { bad++; break; }
    check(bad <= 1, "G39b Inf input -> at most the one source pixel is non-finite",
          (std::to_string(bad) + " bad pixels").c_str());
}

static void gateProfilePins()
{
    printf("G40 the pyramid profiles and the veil share are pinned END TO END\n");
    // The fall rates became ARGUMENTS; these pins are what keep them from
    // being an ungated degree of freedom (review: halation running on
    // bloom's skirt passed the whole suite).
    const float sig = 40.0f;
    float maxHal = 0.0f, maxBlm = 0.0f, halVsBlm = 0.0f;
    for (int L = 0; L < 12; ++L) {
        const float Lt = std::log2(sig / kHalSigmaC);
        const float d = static_cast<float>(L) - Lt;
        const float wantHal = (d <= 0.0f) ? std::exp2(3.0f * d) : std::exp2(-1.0f * d);
        const float wantBlm = (d <= 0.0f) ? std::exp2(3.0f * d) : std::exp2(-0.5f * d);
        maxHal = std::fmax(maxHal, std::fabs(halLevelWeight(L, sig, kHalCoreFall, kHalSkirtFall) - wantHal));
        maxBlm = std::fmax(maxBlm, std::fabs(halLevelWeight(L, sig, kHalCoreFall, kBloomSkirtFall) - wantBlm));
        if (d > 0.0f)
            halVsBlm = std::fmax(halVsBlm,
                halLevelWeight(L, sig, kHalCoreFall, kHalSkirtFall) /
                halLevelWeight(L, sig, kHalCoreFall, kBloomSkirtFall));
    }
    check(maxHal < 1e-6f, "G40a halation weights == closed form (skirt 1.0)",
          std::to_string(maxHal).c_str());
    check(maxBlm < 1e-6f, "G40b bloom weights == closed form (skirt 0.5)",
          std::to_string(maxBlm).c_str());
    check(halVsBlm < 1.0f, "G40c bloom's skirt is strictly broader at every coarse level");

    // The veil's SHARE is exactly v — as arithmetic through the real
    // functions (review: a rescaled veilAdd passed G29a's structure check).
    for (float v : { 0.25f, 0.5f, 0.9f }) {
        SpeakParams pr = bloomParams(1.0f, 3.0f, v);
        const int nLev = halLevelCount(192, 128);
        const float s2 = bloomSigmaPx(128, pr);
        const float base = halWeightSum(nLev, s2, kHalCoreFall, kBloomSkirtFall);
        const float add = bloomVeilAdd(nLev, s2, pr);
        const float share = add / (base + add);
        check(std::fabs(share - v) < 1e-5f, "G40d veil share == v exactly",
              (std::to_string(share) + " want " + std::to_string(v)).c_str());
    }

    // The transport-axis anisotropy is a stated 1.4x — pin it statistically
    // (dx and dy draw from the same construction, differing only by the
    // factor), so a silent constant change goes red.
    SpeakParams pr = bloomParams(0.0f, 4.0f, 0.0f);
    pr.profile.weaveAmount = 0.2f;
    double sx2 = 0.0, sy2 = 0.0;
    for (int f = 0; f < 65536; ++f) {   // >=1024 draws of the slowest octave
        pr.frameIndex = f;
        float dx, dy; weaveDisp(pr, 1080, dx, dy);
        sx2 += static_cast<double>(dx) * dx;
        sy2 += static_cast<double>(dy) * dy;
    }
    const double ratio = std::sqrt(sy2 / sx2);
    check(std::fabs(ratio - 1.4) < 0.12,
          "G40e transport anisotropy RMS(dy)/RMS(dx) ~= the stated 1.4",
          std::to_string(ratio).c_str());
}

static void gateCRIsNotBilinear()
{
    printf("G41 the resampler is Catmull-Rom, not the bilinear strawman\n");
    // G36's flat/linear reproduction is satisfied by bilinear too (review).
    // CR's negative lobes are the distinguishing signature: pin the weights.
    float w[4];
    weaveCRw(0.5f, w);
    check(std::fabs(w[0] + 0.0625f) < 1e-7f && std::fabs(w[1] - 0.5625f) < 1e-7f &&
          std::fabs(w[2] - 0.5625f) < 1e-7f && std::fabs(w[3] + 0.0625f) < 1e-7f,
          "G41a CR weights at t=0.5 (negative lobes present)");
    // and behaviourally: a step edge OVERSHOOTS under CR, never under bilinear
    const int W = 32, H = 8;
    std::vector<float> img(static_cast<size_t>(W) * H * 4, 0.0f);
    for (int y = 0; y < H; ++y)
        for (int x = W / 2; x < W; ++x)
            img[(static_cast<size_t>(y) * W + x) * 4 + 0] = 1.0f;
    float out[4];
    float mx = -1e9f, mn = 1e9f;
    for (float t = 0.1f; t < 1.0f; t += 0.2f) {
        weaveSamplePixel(img.data(), W, H, W / 2 + t, 4.0f, out);       // taps straddle: 0|1 1 1
        mx = std::fmax(mx, out[0]);
        weaveSamplePixel(img.data(), W, H, W / 2 - 2 + t, 4.0f, out);   // taps: 0 0 0|1
        mn = std::fmin(mn, out[0]);
    }
    check(mx > 1.0f + 1e-4f && mn < -1e-4f,
          "G41b step edge over/undershoots on RGB (interpolating kernel, not a tent)",
          (std::to_string(mn) + ".." + std::to_string(mx)).c_str());
}

static void gateVignetteParadeAndBloomView()
{
    printf("G42 the parade sees vignette; the bloom view is honest\n");
    const int W = 192, H = 128;
    std::vector<float> src;
    bloomScene(src, W, H, 8.0f, 0.10f, 2.0f, 2.0f, 2.0f);
    // vignette-blind parade would draw corner columns brighter than the
    // pixels — same L3 class as the scatter-blind scope (G17's rule).
    SpeakParams pr = bloomParams(0.0f, 4.0f, 0.0f);
    pr.enableTone = 1; pr.inputColorSpace = SPEAK_CS_LINEAR;
    pr.profile.vignAmount = 1.0f; pr.profile.vignField = 45.0f;
    pr.scopeDensity = 1;
    std::vector<uint32_t> withV(SPEAK_STATS_UINTS), blind(SPEAK_STATS_UINTS);
    computeStats(src.data(), nullptr, nullptr, nullptr, W, H, pr, nullptr, withV.data());
    SpeakParams pr0 = pr; pr0.profile.vignAmount = 0.0f;
    computeStats(src.data(), nullptr, nullptr, nullptr, W, H, pr0, nullptr, blind.data());
    int diff = 0;
    for (int k = 0; k < SPEAK_WF_COLS * SPEAK_WF_ROWS * 3; ++k)
        if (withV[SPEAK_STATS_WF + k] != blind[SPEAK_STATS_WF + k]) diff++;
    check(diff > 0, "G42a the parade measures the vignetted result",
          (std::to_string(diff) + " cells differ").c_str());

    // VIEW_BLOOM: a no-bloom pixel shows EXACTLY 18% gray (never auto-
    // gained), and the frame's mean delta is ~0 (the signed view shows a
    // conserving trade, not a glow overlay).
    // dim disc: the view sits on 18% gray, so borrows deeper than -0.18
    // clip at black and would bias this mean — representable deltas only
    std::vector<float> vsrc;
    bloomScene(vsrc, W, H, 8.0f, 0.05f, 0.35f, 0.35f, 0.35f);
    std::vector<float> view(vsrc.size());
    SpeakParams pv = bloomParams(0.6f, 3.0f, 0.2f);
    pv.viewMode = SPEAK_VIEW_BLOOM;
    speakFrame(vsrc.data(), W, H, pv, view.data());
    double meanDelta = 0.0;
    for (size_t k = 0; k < view.size(); k += 4)
        meanDelta += (view[k] - k18Gray);
    meanDelta /= (view.size() / 4);
    check(std::fabs(meanDelta) < 2e-3,
          "G42b bloom view's mean delta ~ 0 (borrowed == redistributed, on screen)",
          std::to_string(meanDelta).c_str());
    SpeakParams pOff = pv; pOff.profile.bloomAmount = 0.0f;
    speakFrame(vsrc.data(), W, H, pOff, view.data());
    float worst = 0.0f;
    for (size_t k = 0; k < view.size(); k += 4)
        worst = std::fmax(worst, std::fabs(view[k] - k18Gray));
    check(worst < 1e-6f, "G42c bloom off -> the view is exactly flat gray (no auto-gain)",
          std::to_string(worst).c_str());
}

// =========================================================================
// M3 — the exposure stage (Exposure, Highlight Rebuild, Flicker), Softening
// and Chromatic Aberration. Stock-mode halves of these gates (and the M2
// output hashes every new field must reproduce at 0) live in test_stock.cpp.
// =========================================================================
// Linear in, no spine, no optics: the pixel path is the bare transform, so a
// gate reads exactly what the new stage did.
static SpeakParams m3Params()
{
    SpeakParams pr = {};
    pr.inputColorSpace = SPEAK_CS_LINEAR;
    pr.outputMode = SPEAK_OUT_WORKING;
    pr.strength = 1.0f;
    pr.viewMode = SPEAK_VIEW_RESULT;
    pr.profile = neutralProfile();
    pr.flickerSpeed = 1.0f;
    return pr;
}
static float maxAbsDiff(const std::vector<float>& a, const std::vector<float>& b)
{
    float m = 0.0f;
    for (size_t k = 0; k < a.size(); ++k) m = std::fmax(m, std::fabs(a[k] - b[k]));
    return m;
}
static bool sameBits(const std::vector<float>& a, const std::vector<float>& b)
{
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
}
// Scene-linear test card: per-channel gradients, a hot disc (halates) and a
// hash texture, so every spatial stage has something to act on.
static std::vector<float> m3Card(int W, int H)
{
    std::vector<float> f(static_cast<size_t>(W) * H * 4);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const float u = static_cast<float>(x) / (W - 1), v = static_cast<float>(y) / (H - 1);
            const float n = 0.5f + 0.5f * grainHash(static_cast<uint32_t>(x), static_cast<uint32_t>(y), 3u, 77u);
            f[i + 0] = 0.01f + 0.9f * u * u + 0.05f * n;
            f[i + 1] = 0.02f + 0.6f * v + 0.05f * n;
            f[i + 2] = 0.03f + 0.4f * (1.0f - u) + 0.05f * n;
            f[i + 3] = 0.3f + 0.6f * u;
            const float dx = x - 0.4f * W, dy = y - 0.5f * H;
            if (dx * dx + dy * dy < 0.01f * W * W) { f[i + 0] = 6.0f; f[i + 1] = 5.0f; f[i + 2] = 4.0f; }
        }
    return f;
}

static void gateExposure()
{
    printf("G52 Exposure: +1 stop == scene light x2, wherever the look reads scene light\n");
    const int W = 96, H = 64;
    std::vector<float> src = m3Card(W, H), dbl(src.size()), a(src.size()), b(src.size());
    for (size_t k = 0; k < src.size(); k += 4) {
        dbl[k] = 2.0f * src[k]; dbl[k + 1] = 2.0f * src[k + 1]; dbl[k + 2] = 2.0f * src[k + 2]; dbl[k + 3] = src[k + 3];
    }
    // the full Parametric look: halation (its excess must see the exposure),
    // vignette, dye, split, grain and bloom
    SpeakParams p = halParams(SPEAK_CS_LINEAR, 0.8f, 2.0f, 0.6f);
    p.flickerSpeed = 1.0f;
    p.profile.subSat[0] = p.profile.subSat[1] = p.profile.subSat[2] = 0.5f;
    p.profile.vignAmount = 0.5f; p.profile.bloomAmount = 0.3f;
    p.enableGrain = 1; p.profile.grainAmount = 0.8f;
    SpeakParams pe = p;
    pe.exposure = 1.0f;
    speakFrame(src.data(), W, H, pe, a.data());
    speakFrame(dbl.data(), W, H, p, b.data());
    const float d = maxAbsDiff(a, b);
    check(d < 1e-6f, "G52a Parametric: exposure +1 on the card == the card x2 (halation, vignette, grain, bloom on)",
          std::to_string(d).c_str());

    // Rec.709 node: the doubled card is re-encoded, so allow the CST round trip
    {
        std::vector<float> s7(src.size()), d7(src.size());
        for (size_t k = 0; k < src.size(); k += 4) {
            for (int c = 0; c < 3; ++c) {
                const float l = std::fmin(src[k + c], 0.45f);
                s7[k + c] = encodeFromLinear(SPEAK_CS_REC709_G24, l);
                d7[k + c] = encodeFromLinear(SPEAK_CS_REC709_G24, 2.0f * l);
            }
            s7[k + 3] = d7[k + 3] = src[k + 3];
        }
        SpeakParams q = p; q.inputColorSpace = SPEAK_CS_REC709_G24; q.profile.halThresh = 0.3f;
        SpeakParams qe = q; qe.exposure = 1.0f;
        speakFrame(s7.data(), W, H, qe, a.data());
        speakFrame(d7.data(), W, H, q, b.data());
        const float d2 = maxAbsDiff(a, b);
        check(d2 < 2e-5f, "G52b Rec.709 node: exposure +1 == input re-encoded at x2 (CST round-trip bound)",
              std::to_string(d2).c_str());
    }

    // The scopes read the same exposure: the histogram and the density parade
    // of the exposed card are those of the doubled card, bin for bin.
    {
        SpeakParams s = p; s.profile.bloomAmount = 0.0f; s.scopeHD = 1; s.scopeDensity = 1;
        SpeakParams se = s; se.exposure = 1.0f;
        std::vector<float> scE, scD;
        buildScatterFor(src, W, H, se, scE);
        buildScatterFor(dbl, W, H, s, scD);
        std::vector<uint32_t> stE(SPEAK_STATS_UINTS), stD(SPEAK_STATS_UINTS), stBlind(SPEAK_STATS_UINTS);
        computeStats(src.data(), scE.data(), nullptr, nullptr, W, H, se, nullptr, stE.data());
        computeStats(dbl.data(), scD.data(), nullptr, nullptr, W, H, s, nullptr, stD.data());
        computeStats(src.data(), scD.data(), nullptr, nullptr, W, H, s, nullptr, stBlind.data());
        int diff = 0, blind = 0;
        for (int k = 0; k < SPEAK_STATS_UINTS; ++k) { diff += stE[k] != stD[k]; blind += stE[k] != stBlind[k]; }
        check(diff == 0, "G52c histogram + density parade of exposure +1 == those of the x2 card",
              (std::to_string(diff) + " slots differ").c_str());
        check(blind > 10, "G52d an exposure-blind measurement differs (so the wiring is load-bearing)",
              (std::to_string(blind) + " slots").c_str());
    }

    // identity: exposure alone at strength 0, and finite over the whole range
    {
        SpeakParams z = m3Params(); z.strength = 0.0f; z.exposure = 3.0f;
        speakFrame(src.data(), W, H, z, a.data());
        check(sameBits(a, src), "G52e strength 0 stays bit-exact identity with Exposure +3");
        bool finite = true;
        for (float ev = -4.0f; ev <= 4.0f; ev += 1.0f) {
            SpeakParams q = p; q.exposure = ev;
            speakFrame(src.data(), W, H, q, a.data());
            for (float v : a) finite = finite && std::isfinite(v);
        }
        check(finite, "G52f Exposure -4..+4 renders finite");
        SpeakParams h = m3Params(); h.exposure = 0.5f; h.strength = 0.5f;
        float lr, lg, lb;
        sceneLinear(SPEAK_CS_LINEAR, 0.2f, 0.2f, 0.2f, 1.0f, h, lr, lg, lb);
        check(std::fabs(lr / 0.2f - std::exp2(0.25f)) < 1e-6f, "G52g Exposure rides Strength (0.5 stop at strength 0.5 = 2^0.25)",
              std::to_string(lr / 0.2f).c_str());
    }
}

static void gateHighlightRebuild()
{
    printf("G53 Highlight Rebuild: 18%% and below untouched, white -> 2^stops, monotone, C1, hue-safe\n");
    const float sw = 2.5f, P = std::exp2(sw);
    SpeakParams p = m3Params(); p.sceneWhite = sw;
    auto f = [&](float d) { float r, g, b; sceneLinear(SPEAK_CS_LINEAR, d, d, d, 1.0f, p, r, g, b); return r; };
    bool below = true;
    for (int i = 0; i <= 1800; ++i) {
        const float d = 0.18f * i / 1800.0f;
        float r, g, b;
        sceneLinear(SPEAK_CS_LINEAR, d, 0.5f * d, 0.25f * d, 1.0f, p, r, g, b);
        below = below && r == d && g == 0.5f * d && b == 0.25f * d;
    }
    check(below, "G53a every pixel whose max channel is <= 0.18 is bit-exact untouched");
    check(std::fabs(f(1.0f) - P) < 1e-5f * P, "G53b display white 1.0 -> 2^2.5",
          (std::to_string(f(1.0f)) + " want " + std::to_string(P)).c_str());
    bool mono = true;
    float prev = f(0.0f);
    for (int i = 1; i <= 4000; ++i) {
        const float d = 4.0f * i / 4000.0f, v = f(d);
        if (!(v > prev)) mono = false;
        prev = v;
    }
    check(mono, "G53c strictly increasing over 0..4 (display white and beyond)");
    // C1 at both joins: one-sided difference quotients agree. A C0-only join
    // (e.g. holding g at P past white) jumps the slope by ~67% at d = 1.
    const float h = 1e-3f;
    double worst = 0.0;
    for (float k : { 0.18f, 1.0f }) {
        const double sL = (static_cast<double>(f(k)) - f(k - h)) / h;
        const double sR = (static_cast<double>(f(k + h)) - f(k)) / h;
        worst = std::fmax(worst, std::fabs(sL - sR) / sR);
    }
    check(worst < 0.01, "G53d C1 at 0.18 and at 1.0 (one-sided slopes agree within 1%)", std::to_string(worst).c_str());
    {
        float r, g, b;
        sceneLinear(SPEAK_CS_LINEAR, 0.9f, 0.45f, 0.2f, 1.0f, p, r, g, b);
        const double k0 = r / 0.9, k1 = g / 0.45, k2 = b / 0.2;
        const double spread = std::fmax(std::fabs(k0 - k1), std::fabs(k0 - k2)) / k0;
        check(spread < 1e-6 && k0 > 1.05, "G53e one gain for all three channels (hue and saturation ratios kept)",
              (std::to_string(k0) + " spread " + std::to_string(spread)).c_str());
    }
    // The level is sqrt(min(R,G,B) * Y): pure primaries and secondaries are not
    // expanded, a pastel less than a neutral of the same brightest channel (a
    // max(R,G,B) level washed saturated highlights out toward white).
    for (int cs : { SPEAK_CS_LINEAR, SPEAK_CS_REC709_G24, SPEAK_CS_ACESCCT }) {
        SpeakParams q = p; q.inputColorSpace = cs;
        const float prim[3][3] = { { 1, 0, 0 }, { 0, 0, 1 }, { 1, 1, 0 } };
        bool pure = true;
        for (auto& c : prim) {
            const float e0 = encodeFromLinear(cs, c[0]), e1 = encodeFromLinear(cs, c[1]), e2 = encodeFromLinear(cs, c[2]);
            float r, g, b;
            sceneLinear(cs, e0, e1, e2, 1.0f, q, r, g, b);
            float r0, g0, b0;
            SpeakParams off = q; off.sceneWhite = 0.0f;
            sceneLinear(cs, e0, e1, e2, 1.0f, off, r0, g0, b0);
            pure = pure && r == r0 && g == g0 && b == b0;
        }
        auto gainOf = [&](float lr, float lg, float lb) {
            float r, g, b;
            sceneLinear(cs, encodeFromLinear(cs, lr), encodeFromLinear(cs, lg), encodeFromLinear(cs, lb), 1.0f, q, r, g, b);
            return r / decodeToLinear(cs, encodeFromLinear(cs, lr));
        };
        const float gN = gainOf(1.0f, 1.0f, 1.0f), gP = gainOf(1.0f, 0.8f, 0.7f);
        char nm[120], dt[120];
        snprintf(nm, sizeof(nm), "G53i cs %d: pure (1,0,0) (0,0,1) (1,1,0) gain exactly 1.0 at Rebuild 2.5", cs);
        check(pure, nm);
        snprintf(nm, sizeof(nm), "G53j cs %d: pastel (1,0.8,0.7) gain is > 1 but below the neutral's", cs);
        snprintf(dt, sizeof(dt), "(pastel %.3f, neutral %.3f)", gP, gN);
        check(gP > 1.05f && gP < gN - 0.5f, nm, dt);
    }
    {
        const int W = 64, H = 40;
        std::vector<float> src = m3Card(W, H), a(src.size()), b(src.size());
        SpeakParams q = halParams(SPEAK_CS_LINEAR, 0.8f, 2.0f, 0.6f); q.flickerSpeed = 1.0f;
        speakFrame(src.data(), W, H, q, a.data());
        q.sceneWhite = 0.0f;
        speakFrame(src.data(), W, H, q, b.data());
        check(sameBits(a, b), "G53f Highlight Rebuild 0 is bit-exact (the stage is skipped)");
        SpeakParams z = m3Params(); z.strength = 0.0f; z.sceneWhite = 4.0f;
        speakFrame(src.data(), W, H, z, a.data());
        check(sameBits(a, src), "G53g strength 0 stays bit-exact identity with Highlight Rebuild 4");
    }
    {
        SpeakParams s = p; s.strength = 0.5f;
        float r, g, b;
        sceneLinear(SPEAK_CS_LINEAR, 1.0f, 1.0f, 1.0f, 1.0f, s, r, g, b);
        check(std::fabs(r - std::exp2(1.25f)) < 1e-5f, "G53h rides Strength (white -> 2^1.25 at strength 0.5)",
              std::to_string(r).c_str());
    }
}

static void gateFlicker()
{
    printf("G54 Flicker: deterministic, bounded, smooth, centred, frame-uniform\n");
    SpeakParams p = m3Params(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.flickerAmount = 0.3f; p.flickerSpeed = 1.0f;
    const int N = 20000;
    std::vector<double> s(N);
    for (int f = 0; f < N; ++f) { p.frameIndex = f; s[f] = flickerStops(p); }
    bool det = true;
    for (int f = 0; f < 200; ++f) { p.frameIndex = 199 - f; det = det && flickerStops(p) == static_cast<float>(s[199 - f]); }
    check(det, "G54a same frame -> same value, in any order");
    double mx = 0.0, step = 0.0, mean = 0.0, c1 = 0.0, c0 = 0.0;
    for (int f = 0; f < N; ++f) { mx = std::fmax(mx, std::fabs(s[f])); mean += s[f]; }
    mean /= N;
    for (int f = 0; f + 1 < N; ++f) {
        step = std::fmax(step, std::fabs(s[f + 1] - s[f]));
        c1 += (s[f] - mean) * (s[f + 1] - mean);
    }
    for (int f = 0; f < N; ++f) c0 += (s[f] - mean) * (s[f] - mean);
    const double lag1 = c1 / c0;
    check(mx <= 0.3 + 1e-6 && mx > 0.15, "G54b |flicker| <= Amount and it uses its range",
          ("max " + std::to_string(mx)).c_str());
    check(step < 0.5 * 0.3, "G54c adjacent frames differ by < half the Amount (smooth, not per-frame noise)",
          ("max step " + std::to_string(step)).c_str());
    check(lag1 > 0.5, "G54d lag-1 autocorrelation > 0.5 (low-frequency)", std::to_string(lag1).c_str());
    check(std::fabs(mean) < 0.03, "G54e long-run mean ~ 0 stops over 20000 frames", std::to_string(mean).c_str());
    {
        SpeakParams q = p; q.flickerAmount = 0.5f;
        double m5 = 0.0;
        for (int f = 0; f < N; ++f) { q.frameIndex = f; m5 = std::fmax(m5, std::fabs(flickerStops(q))); }
        check(m5 <= 0.5 + 1e-6, "G54f bound holds at the 0.5 stop ceiling", std::to_string(m5).c_str());
    }
    // frame-uniform: the whole picture gets ONE gain
    {
        const int W = 64, H = 40;
        std::vector<float> src = m3Card(W, H), a(src.size()), b(src.size());
        p.frameIndex = 1234;
        const float want = std::exp2(flickerStops(p));
        speakFrame(src.data(), W, H, p, a.data());
        double worst = 0.0;
        for (size_t k = 0; k < src.size(); k += 4)
            for (int c = 0; c < 3; ++c) worst = std::fmax(worst, std::fabs(a[k + c] / src[k + c] - want));
        check(worst < 1e-6 && std::fabs(want - 1.0f) > 1e-3f, "G54g one gain over the whole frame (position-independent)",
              (std::to_string(want) + " dev " + std::to_string(worst)).c_str());
        speakFrame(src.data(), W, H, p, b.data());
        check(sameBits(a, b), "G54h re-render of the same frame is bit-identical");
        SpeakParams z = p; z.flickerAmount = 0.0f;
        speakFrame(src.data(), W, H, z, a.data());
        check(sameBits(a, src), "G54i Amount 0 is bit-exact pass-through");
        z = p; z.enableTemporal = 0;
        speakFrame(src.data(), W, H, z, a.data());
        check(sameBits(a, src), "G54j Enable Temporal off is bit-exact pass-through");
    }
}

// Mean squared horizontal neighbour difference: the high-frequency energy.
static double hfEnergy(const std::vector<float>& img, int W, int H)
{
    double s = 0.0; size_t n = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x + 1 < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            for (int c = 0; c < 3; ++c) { const double d = img[i + 4 + c] - img[i + c]; s += d * d; n++; }
        }
    return s / n;
}
// Checkerboard of `cell`-px squares between lo and hi (linear), opaque.
static std::vector<float> checkerFrame(int W, int H, int cell, float lo, float hi)
{
    std::vector<float> f(static_cast<size_t>(W) * H * 4);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const float v = (((x / cell) + (y / cell)) & 1) ? hi : lo;
            f[i + 0] = v; f[i + 1] = v; f[i + 2] = v; f[i + 3] = 1.0f;
        }
    return f;
}
// sigma (px) of the production soft blur, from the impulse response's second moment
static double softImpulseSigma(int W, int H)
{
    SpeakParams p = m3Params(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.soften = 1.0f;
    std::vector<float> look(static_cast<size_t>(W) * H * 3, 0.0f), scat(look.size());
    std::vector<float> arena(static_cast<size_t>(halArenaPixels(W, H)) * 3, 0.0f);
    const int cx = W / 2, cy = H / 2;
    look[(static_cast<size_t>(cy) * W + cx) * 3] = 1.0f;
    buildSoftScatter(look.data(), W, H, p, arena.data(), scat.data());
    double m0 = 0.0, m2 = 0.0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const double w = scat[(static_cast<size_t>(y) * W + x) * 3];
            m0 += w; m2 += w * (static_cast<double>(x - cx) * (x - cx));
        }
    return std::sqrt(m2 / m0);
}

static void gateSoften()
{
    printf("G55 Softening: mean-preserving, monotone, small and format-relative, grain survives\n");
    const int W = 256, H = 1080;   // sigma is % of HEIGHT: test at the 1080p datum
    std::vector<float> chk = checkerFrame(W, H, 6, 0.05f, 0.6f), a(chk.size()), b(chk.size());
    SpeakParams p = m3Params(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1;
    // identity
    {
        p.soften = 0.0f;
        speakFrame(chk.data(), W, H, p, a.data());
        check(sameBits(a, chk), "G55a Softening 0 is bit-exact pass-through");
        SpeakParams q = p; q.soften = 1.0f; q.enableDiffusion = 0;
        speakFrame(chk.data(), W, H, q, a.data());
        check(sameBits(a, chk), "G55b Enable Diffusion off is bit-exact pass-through");
        q.enableOptics = q.enableHalation = q.enableDiffusion = q.enableTemporal = 1; q.strength = 0.0f;
        speakFrame(chk.data(), W, H, q, a.data());
        check(sameBits(a, chk), "G55c strength 0 stays bit-exact identity");
    }
    // flat field untouched, mean held on a textured one
    {
        std::vector<float> flat = flatFrame(W, H, 0.3f, 1.0f), fo(flat.size());
        SpeakParams q = p; q.soften = 1.0f;
        speakFrame(flat.data(), W, H, q, fo.data());
        const float d = maxAbsDiff(fo, flat);
        check(d < 1e-6f, "G55d a flat field is untouched", std::to_string(d).c_str());
        speakFrame(chk.data(), W, H, q, a.data());
        const double rel = std::fabs(frameEnergy(a) / frameEnergy(chk) - 1.0);
        check(rel < 1e-4, "G55e frame mean preserved (energy-conserving mix)", std::to_string(rel).c_str());
    }
    // high frequencies fall monotonically with the control
    {
        double prev = hfEnergy(chk, W, H), r1 = 0.0;
        bool mono = true;
        const double e0 = prev;
        for (float s : { 0.25f, 0.5f, 0.75f, 1.0f }) {
            SpeakParams q = p; q.soften = s;
            speakFrame(chk.data(), W, H, q, a.data());
            const double e = hfEnergy(a, W, H);
            if (!(e < prev)) mono = false;
            prev = e; r1 = e / e0;
        }
        check(mono, "G55f HF energy falls strictly as Softening rises 0 -> 0.25 -> ... -> 1");
        check(r1 > 0.25 && r1 < 0.75, "G55g at 1 the HF energy is visibly cut but not mushed (0.25..0.75 of input)",
              std::to_string(r1).c_str());
    }
    // the blur is small and scales with frame height
    {
        const double s1 = softImpulseSigma(64, 1080), s2 = softImpulseSigma(64, 2160);
        check(std::fabs(s1 - 1.2) < 0.15, "G55h blur sigma ~1.2 px at 1080p (impulse second moment)", std::to_string(s1).c_str());
        check(std::fabs(s2 / s1 - 2.0) < 0.2, "G55i ... and ~2x at 2160p (format-relative)", std::to_string(s2 / s1).c_str());
    }
    // Grain is added AFTER the softening, so it keeps its RMS. Two ledgers:
    //  - the grain FIELD: each pixel's density increment divided by the
    //    sigma its own (grain-free) density calls for, on the dense 6 px
    //    checker — this is what blurring the grain would cut;
    //  - the raw density-increment RMS on a card of large cells (64 px), where
    //    softening barely changes which densities exist. (On the 6 px checker
    //    the raw RMS moves ~13% because grain follows density and the blur
    //    pulls edge pixels toward mid density — a property of the picture,
    //    not of the grain.)
    {
        SpeakParams g = p; g.enableGrain = 1; g.profile.grainAmount = 1.5f; g.frameIndex = 11;
        // field RMS (normalized) and raw RMS of the grain increment, green channel
        auto grainLedger = [&](const std::vector<float>& with, const std::vector<float>& without,
                               double& field, double& raw) {
            double f2 = 0.0, r2 = 0.0; size_t n = 0;
            for (size_t k = 0; k < with.size(); k += 4) {
                const double D = density10(without[k + 1]);
                const double Dc = D < 0.0 ? 0.0 : (D > 4.0 ? 4.0 : D);
                const double d = density10(with[k + 1]) - D;
                if (Dc > 0.05) { f2 += d * d / Dc; n++; }
                r2 += d * d;
            }
            field = std::sqrt(f2 / n);
            raw = std::sqrt(r2 / (with.size() / 4));
        };
        auto run = [&](const std::vector<float>& img, float soft, double& field, double& raw) {
            SpeakParams on = g, off = g; on.soften = soft; off.soften = soft; off.enableGrain = 0;
            speakFrame(img.data(), W, H, on, a.data());
            speakFrame(img.data(), W, H, off, b.data());
            grainLedger(a, b, field, raw);
        };
        double f0, f1, raw0, raw1, unused;
        run(chk, 0.0f, f0, unused);
        run(chk, 1.0f, f1, unused);
        check(std::fabs(f1 / f0 - 1.0) < 0.05, "G55j grain field RMS at Softening 1 within +-5% of Softening 0 (6 px checker)",
              std::to_string(f1 / f0).c_str());
        std::vector<float> big = checkerFrame(W, H, 64, 0.05f, 0.6f);
        run(big, 0.0f, unused, raw0);
        run(big, 1.0f, unused, raw1);
        check(std::fabs(raw1 / raw0 - 1.0) < 0.05, "G55k raw grain RMS at Softening 1 within +-5% of Softening 0 (64 px cells)",
              std::to_string(raw1 / raw0).c_str());
        // the strawman: soften the GRAINY picture (blur after grain) — it must fail the field ledger
        SpeakParams on = g; on.soften = 0.0f;
        SpeakParams off = on; off.enableGrain = 0;
        speakFrame(chk.data(), W, H, on, a.data());
        speakFrame(chk.data(), W, H, off, b.data());
        std::vector<float> la(static_cast<size_t>(W) * H * 3), lb(la.size()), sa(la.size()), sb(la.size());
        for (size_t k = 0, j = 0; k < a.size(); k += 4, j += 3)
            for (int c = 0; c < 3; ++c) { la[j + c] = a[k + c]; lb[j + c] = b[k + c]; }
        SpeakParams sp = p; sp.soften = 1.0f;
        std::vector<float> arena(static_cast<size_t>(halArenaPixels(W, H)) * 3);
        buildSoftScatter(la.data(), W, H, sp, arena.data(), sa.data());
        buildSoftScatter(lb.data(), W, H, sp, arena.data(), sb.data());
        std::vector<float> wa(a.size()), wb(a.size());
        for (size_t j = 0, k = 0; j < la.size(); j += 3, k += 4) {
            float ra = la[j], ga = la[j + 1], ba = la[j + 2], rb = lb[j], gb = lb[j + 1], bb = lb[j + 2];
            softApplyPixel(ra, ga, ba, sa[j], sa[j + 1], sa[j + 2], sp);
            softApplyPixel(rb, gb, bb, sb[j], sb[j + 1], sb[j + 2], sp);
            wa[k + 1] = ga; wb[k + 1] = gb;
        }
        double fs;
        grainLedger(wa, wb, fs, unused);
        check(fs / f0 < 0.9, "G55l the blur-after-grain strawman DOES lose grain (so G55j can fail)",
              std::to_string(fs / f0).c_str());
    }
    // the density parade measures the softened result
    {
        SpeakParams q = p; q.soften = 1.0f; q.scopeDensity = 1;
        std::vector<float> look(static_cast<size_t>(W) * H * 3), ss(look.size());
        for (size_t k = 0, j = 0; k < chk.size(); k += 4, j += 3)
            for (int c = 0; c < 3; ++c) look[j + c] = chk[k + c];
        std::vector<float> arena(static_cast<size_t>(halArenaPixels(W, H)) * 3);
        buildSoftScatter(look.data(), W, H, q, arena.data(), ss.data());
        std::vector<uint32_t> withS(SPEAK_STATS_UINTS), blind(SPEAK_STATS_UINTS);
        computeStats(chk.data(), nullptr, ss.data(), nullptr, W, H, q, nullptr, withS.data());
        SpeakParams q0 = q; q0.soften = 0.0f;
        computeStats(chk.data(), nullptr, nullptr, nullptr, W, H, q0, nullptr, blind.data());
        int diff = 0;
        for (int k = 0; k < SPEAK_STATS_UINTS; ++k) diff += withS[k] != blind[k];
        check(diff > 0, "G55m the density parade sees the softening", (std::to_string(diff) + " slots").c_str());
    }
}

// Intensity centroid of one channel inside a window.
static void centroid(const std::vector<float>& img, int W, int x0, int y0, int x1, int y1, int c,
                     double& cx, double& cy)
{
    double s = 0.0, sx = 0.0, sy = 0.0;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            const double v = img[(static_cast<size_t>(y) * W + x) * 4 + c];
            s += v; sx += v * x; sy += v * y;
        }
    cx = sx / s; cy = sy / s;
}

// G58 — Softening's pyramid must contain a non-finite input pixel the way
// bloom's does (G39): its source passes through the same bloomFinite.
static uint64_t frameHash(const std::vector<float>& v)
{
    uint64_t h = 1469598103934665603ull;
    for (float f : v) {
        uint32_t b; std::memcpy(&b, &f, 4);
        for (int k = 0; k < 4; ++k) { h ^= (b >> (8 * k)) & 0xFFu; h *= 1099511628211ull; }
    }
    return h;
}
static void gateSoftNaN()
{
    printf("G58 one bad pixel stays one bad pixel with Softening on\n");
    const int W = 192, H = 128;
    std::vector<float> src = m3Card(W, H), dst(src.size());
    SpeakParams p = m3Params(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1;
    auto badCount = [&](float soft) {
        SpeakParams q = p; q.soften = soft;
        speakFrame(src.data(), W, H, q, dst.data());
        int bad = 0;
        for (size_t k = 0; k < dst.size(); k += 4)
            for (int c = 0; c < 3; ++c)
                if (!std::isfinite(dst[k + c])) { bad++; break; }
        return bad;
    };
    // finite input: the output is bit-identical to the unguarded M3 build
    // (hash recorded from that build; bloomFinite passes finite values as-is)
    {
        SpeakParams q = p; q.soften = 1.0f;
        speakFrame(src.data(), W, H, q, dst.data());
        const uint64_t h = frameHash(dst);
        check(h == 0x9b8c6f46eff8ae47ull, "G58a finite input: Softening 1 output is bit-identical to the unguarded build",
              std::to_string(h).c_str());
    }
    const size_t at = (static_cast<size_t>(64) * W + 96) * 4;
    for (int kind = 0; kind < 2; ++kind) {
        src = m3Card(W, H);
        src[at + 1] = kind == 0 ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
        const int b0 = badCount(0.0f), b1 = badCount(1.0f);
        char nm[120], dt[80];
        snprintf(nm, sizeof(nm), "G58%c %s input: non-finite pixels with Softening 1 == with Softening 0",
                 kind == 0 ? 'b' : 'c', kind == 0 ? "NaN" : "Inf");
        snprintf(dt, sizeof(dt), "(%d vs %d of %d)", b1, b0, W * H);
        check(b1 == b0 && b0 <= 1, nm, dt);
    }
}

static void gateChromaticAberration()
{
    printf("G56 Chromatic aberration: centre fixed, R out / B in by the stated amount, G untouched, adds to weave\n");
    const int W = 321, H = 181;   // odd: the centre is a pixel
    const float cxf = 0.5f * (W - 1), cyf = 0.5f * (H - 1);
    // a soft blob near the top-right corner on black
    const float bx = cxf + 0.85f * (W - 1 - cxf), by = cyf + 0.85f * (H - 1 - cyf);
    std::vector<float> src(static_cast<size_t>(W) * H * 4, 0.0f), a(src.size()), b(src.size()), w(src.size());
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const float d2 = (x - bx) * (x - bx) + (y - by) * (y - by);
            const float v = std::exp(-d2 / (2.0f * 2.5f * 2.5f));
            const float n = 0.01f * (0.5f + 0.5f * grainHash(static_cast<uint32_t>(x), static_cast<uint32_t>(y), 1u, 5u));
            src[i + 0] = v; src[i + 1] = v; src[i + 2] = v; src[i + 3] = 0.5f + 20.0f * n;
        }
    SpeakParams p = m3Params(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1;
    speakFrame(src.data(), W, H, p, a.data());
    check(sameBits(a, src), "G56a Chromatic Aberration 0 is bit-exact pass-through");
    p.chromaAb = 1.0f;
    speakFrame(src.data(), W, H, p, a.data());
    const size_t ic = (static_cast<size_t>(cyf) * W + static_cast<size_t>(cxf)) * 4;
    check(a[ic] == src[ic] && a[ic + 1] == src[ic + 1] && a[ic + 2] == src[ic + 2] && a[ic + 3] == src[ic + 3],
          "G56b the centre pixel is bit-exact (all four channels)");
    bool gSame = true;
    for (size_t k = 0; k < src.size(); k += 4) gSame = gSame && a[k + 1] == src[k + 1] && a[k + 3] == src[k + 3];
    check(gSame, "G56c green and alpha are untouched everywhere (weave off)");
    const float k = caScale(W, H, p);
    const float rhd = std::sqrt(cxf * cxf + cyf * cyf);
    check(std::fabs(k * rhd - 0.003f * H) < 1e-5f * H, "G56d at 1.0 the corner shift is 0.3% of frame height",
          (std::to_string(k * rhd) + " px").c_str());
    const int x0 = static_cast<int>(bx) - 14, x1 = static_cast<int>(bx) + 14;
    const int y0 = static_cast<int>(by) - 14, y1 = static_cast<int>(by) + 14;
    double s0x, s0y, rx, ry, gx, gy, bxm, bym;
    centroid(src, W, x0, y0, x1, y1, 1, s0x, s0y);
    centroid(a, W, x0, y0, x1, y1, 0, rx, ry);
    centroid(a, W, x0, y0, x1, y1, 1, gx, gy);
    centroid(a, W, x0, y0, x1, y1, 2, bxm, bym);
    const double ex = k * (bx - cxf), ey = k * (by - cyf), em = std::sqrt(ex * ex + ey * ey);
    const double rErr = std::sqrt((rx - s0x - ex) * (rx - s0x - ex) + (ry - s0y - ey) * (ry - s0y - ey)) / em;
    const double bErr = std::sqrt((bxm - s0x + ex) * (bxm - s0x + ex) + (bym - s0y + ey) * (bym - s0y + ey)) / em;
    char buf[200];
    snprintf(buf, sizeof(buf), "(R %+.3f,%+.3f  B %+.3f,%+.3f  want +-%.3f,%.3f px)",
             rx - s0x, ry - s0y, bxm - s0x, bym - s0y, ex, ey);
    check(rErr < 0.10 && bErr < 0.10, "G56e R moves outward, B inward, each by the designed shift +-10%", buf);
    check(std::fabs(gx - s0x) < 1e-9 && std::fabs(gy - s0y) < 1e-9, "G56f green's centroid does not move");
    // combined with weave: the displacements add
    {
        SpeakParams pw = p; pw.chromaAb = 0.0f; pw.profile.weaveAmount = 0.3f; pw.frameIndex = 137;
        SpeakParams pb = pw; pb.chromaAb = 1.0f;
        speakFrame(src.data(), W, H, pw, w.data());
        speakFrame(src.data(), W, H, pb, b.data());
        double wx, wy, cbx, cby, cgx, cgy;
        centroid(w, W, x0, y0, x1, y1, 0, wx, wy);
        centroid(b, W, x0, y0, x1, y1, 0, cbx, cby);
        centroid(b, W, x0, y0, x1, y1, 1, cgx, cgy);
        const double sumErr = std::sqrt((cbx - (wx + ex)) * (cbx - (wx + ex)) + (cby - (wy + ey)) * (cby - (wy + ey)));
        const double wm = std::sqrt((wx - s0x) * (wx - s0x) + (wy - s0y) * (wy - s0y));
        snprintf(buf, sizeof(buf), "(weave %.3f px, err %.4f px)", wm, sumErr);
        check(wm > 0.2 && sumErr < 0.05, "G56g with gate weave: R shift == weave shift + CA shift", buf);
        check(std::fabs(cgx - wx) < 1e-3 && std::fabs(cgy - wy) < 1e-3, "G56h ... and green follows the weave alone");
    }
    // diagnostic views and the scopes hold still
    {
        SpeakParams v = p; v.viewMode = SPEAK_VIEW_GRAIN;
        SpeakParams v0 = v; v0.chromaAb = 0.0f;
        speakFrame(src.data(), W, H, v, a.data());
        speakFrame(src.data(), W, H, v0, b.data());
        check(sameBits(a, b), "G56i isolated views are not displaced (Result view only)");
        const int SW = 640, SH = 480;
        std::vector<float> s2, o1, o2;
        bloomScene(s2, SW, SH, 20.0f, 0.05f, 2.0f, 2.0f, 2.0f);
        o1.resize(s2.size()); o2.resize(s2.size());
        SpeakParams sc = m3Params(); sc.enableOptics = sc.enableHalation = sc.enableDiffusion = sc.enableTemporal = 1; sc.enableTone = 1;
        sc.inputColorSpace = SPEAK_CS_DWG_INTERMEDIATE; sc.scopeHD = 1; sc.scopeDensity = 1;
        sc.chromaAb = 1.0f;
        speakFrame(s2.data(), SW, SH, sc, o1.data());
        sc.chromaAb = 0.0f;
        speakFrame(s2.data(), SW, SH, sc, o2.data());
        std::vector<uint32_t> zstats(SPEAK_STATS_UINTS, 0u);
        int diff = 0, pix = 0;
        for (int y = 0; y < SH; ++y)
            for (int x = 0; x < SW; ++x) {
                float sr, sg, sb;
                if (!(hdScopePixel(x, y, SW, SH, sc, nullptr, zstats.data(), sr, sg, sb) ||
                      densityScopePixel(x, y, SW, SH, sc, zstats.data(), sr, sg, sb))) continue;
                pix++;
                const size_t i = (static_cast<size_t>(y) * SW + x) * 4;
                diff += (o1[i] != o2[i] || o1[i + 1] != o2[i + 1] || o1[i + 2] != o2[i + 2]);
            }
        check(pix > 1000 && diff == 0, "G56j scope pixels identical with CA on (chrome is drawn after the shift)",
              (std::to_string(diff) + " differed").c_str());
    }
}


// ------------------------------------------------- G57 group enables (M4)
// M4 split the old single "Enable Light" toggle into one enable per UI group:
// Halation (halation), Diffusion (bloom + softening), Optics (vignette +
// chromatic aberration) and Temporal (gate weave + flicker). Each toggle must
// kill EXACTLY its own modules: with every module live, turning one group off
// renders bit-identically to zeroing that group's amounts, and leaves the
// other groups' modules running (the frame still differs from that with
// every group off).
static void setGroups(SpeakParams& p, int hal, int dif, int opt, int tmp)
{
    p.enableHalation = hal; p.enableDiffusion = dif; p.enableOptics = opt; p.enableTemporal = tmp;
}
static void zeroGroup(SpeakParams& p, int g)
{
    if (g == 0) p.profile.halAmount = 0.0f;
    if (g == 1) { p.profile.bloomAmount = 0.0f; p.soften = 0.0f; }
    if (g == 2) { p.profile.vignAmount = 0.0f; p.chromaAb = 0.0f; }
    if (g == 3) { p.profile.weaveAmount = 0.0f; p.flickerAmount = 0.0f; }
}
static void gateGroupEnables()
{
    printf("G57 group enables: each kills exactly its own modules\n");
    const int W = 160, H = 96;
    std::vector<float> src = m3Card(W, H), a(src.size()), b(src.size()), none(src.size());
    SpeakParams p = m3Params();
    p.enableTone = 1; p.frameIndex = 11;
    p.profile.halAmount = 1.0f; p.profile.halRadius = 2.0f; p.profile.halThresh = 0.6f;
    p.profile.bloomAmount = 0.4f; p.profile.bloomRadius = 4.0f; p.profile.bloomVeil = 0.1f;
    p.soften = 1.0f;
    p.profile.vignAmount = 0.8f; p.profile.vignField = 30.0f; p.chromaAb = 1.0f;
    p.profile.weaveAmount = 0.3f; p.profile.weaveSpeed = 1.0f;
    p.flickerAmount = 0.3f; p.flickerSpeed = 1.0f;
    const char* names[4] = { "Halation", "Diffusion", "Optics", "Temporal" };
    SpeakParams off = p; setGroups(off, 0, 0, 0, 0);
    speakFrame(src.data(), W, H, off, none.data());
    for (int g = 0; g < 4; ++g) {
        SpeakParams q = p; setGroups(q, g != 0, g != 1, g != 2, g != 3);
        speakFrame(src.data(), W, H, q, a.data());
        SpeakParams z = p; setGroups(z, 1, 1, 1, 1); zeroGroup(z, g);
        speakFrame(src.data(), W, H, z, b.data());
        char what[96];
        snprintf(what, sizeof(what), "G57 Enable %s off == its amounts at 0 (bit-exact)", names[g]);
        check(sameBits(a, b), what);
        SpeakParams only = p; setGroups(only, g == 0, g == 1, g == 2, g == 3);
        speakFrame(src.data(), W, H, only, a.data());
        snprintf(what, sizeof(what), "G57 Enable %s alone changes the frame", names[g]);
        check(maxAbsDiff(a, none) > 1e-3f, what, std::to_string(maxAbsDiff(a, none)).c_str());
    }
}

int main()
{
    printf("=== Speak CPU gate suite ===\n");
    gateLayout();
    gateRoundTrip();
    gateIdentity();
    gateNeutral();
    gateMonotone();
    gateGrayPivot();
    gateScopeMatchesKernel();
    gateBakeCST();
    gateViewDelivery();
    gateHalIdentity();
    gateHalRadiusContract();
    gateHalEnergy();
    gateHalTail();
    gateHalResolution();
    gateHalMaxlevNeverBinds();
    gateHalScopeSeesScatter();
    gateHalIsotropy();
    gateGrainIdentity();
    gateGrainShadowLoud();
    gateGrainTemporal();
    gateGrainMean();
    gateGrainMatte();
    gateMatteKeyMissing();
    gateStatusStrip();
    gateSetupGuide();
    gateStockPresets();
    gateFormatPresets();
    gateGrainReference();
    gateGrainStructure();
    gateGrainShape();
    gateGrainColour();
    gateBloomIdentity();
    gateBloomEnergy();
    gateBloomBorrow();
    gateBloomNeutral();
    gateBloomVeil();
    gateBloomResolution();
    gateBloomScopeSeesBloom();
    gateVignette();
    gateVignetteSite();
    gateVignetteHalation();
    gateWeaveIdentity();
    gateWeaveRenderPlayback();
    gateWeaveCR();
    gateWeaveStats();
    gateWeaveScopesPinned();
    gateNaNContainment();
    gateProfilePins();
    gateCRIsNotBilinear();
    gateVignetteParadeAndBloomView();
    gateExposure();
    gateHighlightRebuild();
    gateFlicker();
    gateSoften();
    gateSoftNaN();
    gateChromaticAberration();
    gateGroupEnables();
    printf("\n%s (%d failures)\n", g_fail ? "FAILED" : "ALL GATES GREEN", g_fail);
    return g_fail ? 1 : 0;
}
