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
    const size_t profFields = 67;   // see SpeakParams.h; keep in sync
    // 11 runtime fields + statusText[28] = 39 ahead of the profile, then the
    // 7 M2 stock fields (stockMode .. stockPrintInv), then the 4 M3 fields
    // (exposure, sceneWhite, soften, enableDiffusion).
    const size_t parFields  = 39 + 7 + 4 + profFields;
    check(sizeof(float) == 4 && sizeof(int) == 4, "float/int are 4 bytes");
    check(sizeof(SpeakProfile) == profFields * 4, "sizeof(SpeakProfile)==268",
          (std::to_string(sizeof(SpeakProfile))).c_str());
    check(sizeof(SpeakParams) == parFields * 4, "sizeof(SpeakParams)==468",
          (std::to_string(sizeof(SpeakParams))).c_str());
    check(offsetof(SpeakParams, profile) == 39 * 4, "profile offset==156",
          (std::to_string(offsetof(SpeakParams, profile))).c_str());
    check(offsetof(SpeakParams, statusText) == 11 * 4, "statusText offset==44",
          (std::to_string(offsetof(SpeakParams, statusText))).c_str());
    check(offsetof(SpeakParams, stockMode) == 106 * 4, "stockMode offset==424",
          (std::to_string(offsetof(SpeakParams, stockMode))).c_str());
    check(offsetof(SpeakParams, stockPrintInv) == 112 * 4, "stockPrintInv offset==448",
          (std::to_string(offsetof(SpeakParams, stockPrintInv))).c_str());
    check(offsetof(SpeakParams, exposure) == 113 * 4, "exposure offset==452",
          (std::to_string(offsetof(SpeakParams, exposure))).c_str());
    check(offsetof(SpeakParams, soften) == 115 * 4, "soften offset==460",
          (std::to_string(offsetof(SpeakParams, soften))).c_str());
    check(offsetof(SpeakParams, enableDiffusion) == 116 * 4, "enableDiffusion offset==464",
          (std::to_string(offsetof(SpeakParams, enableDiffusion))).c_str());
    // A few anchor offsets the GPU struct declarations must match.
    check(offsetof(SpeakProfile, printerLights) == 18 * 4, "printerLights offset==72");
    check(offsetof(SpeakProfile, prnDmin) == 22 * 4, "prnDmin offset==88");
    check(offsetof(SpeakProfile, dyeCouple) == 40 * 4, "dyeCouple offset==160");
    check(offsetof(SpeakProfile, systemGamma) == 63 * 4, "systemGamma offset==252",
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
    pv.enableDiffusion = 1; pv.soften = 0.0f;             // diffusion enabled, amount 0
    pv.statusStrip = 1;                                   // strip ON (worst case; ships OFF)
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
            processPixel(enc, enc, enc, 0.0f, 0.0f, 0.0f, 4, 4, 100, 100, pr, kNoStats, nullptr, oR, oG, oB); // the REAL pixel path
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
        processPixel(enc, enc, enc, 0.0f, 0.0f, 0.0f, 4, 4, 100, 100, pr, kNoStats, nullptr, oR, oG, oB);
        maxChroma = std::fmax(maxChroma, std::fmax(std::fabs(oR - oG), std::fabs(oG - oB)));
    }
    check(maxChroma < 2e-3f, "DWG neutral bakes to Rec.709 neutral",
          (std::string("maxChroma=") + std::to_string(maxChroma)).c_str());

    // 18% gray bakes to the correct Rec.709 code value (pow(0.18, 1/2.4)).
    {
        const float enc = diEncode(k18Gray);
        float oR, oG, oB;
        processPixel(enc, enc, enc, 0.0f, 0.0f, 0.0f, 4, 4, 100, 100, pr, kNoStats, nullptr, oR, oG, oB);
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
    processPixel(encGray, encGray, encGray, 0.0f, 0.0f, 0.0f, 4, 4, 100, 100, pr, kNoStats, nullptr, oR, oG, oB);
    check(std::fabs(oR - rec709Gray) < 3e-3f, "bake+Input shows input in Rec.709",
          (std::string("got=") + std::to_string(oR) + " want=" + std::to_string(rec709Gray)).c_str());
    check(std::fabs(oR - encGray) > 0.1f, "bake+Input is NOT the raw DI buffer");

    // Working + Input view: bit-exact raw input pass-through.
    pr.outputMode = SPEAK_OUT_WORKING;
    processPixel(encGray, encGray, encGray, 0.0f, 0.0f, 0.0f, 4, 4, 100, 100, pr, kNoStats, nullptr, oR, oG, oB);
    check(oR == encGray, "working+Input is bit-exact raw input");

    // Bake + Split: left half (input) and right half (result) share Rec.709 —
    // the left-half pixel equals the delivered input, the right-half is baked.
    pr.outputMode = SPEAK_OUT_BAKE_REC709; pr.viewMode = SPEAK_VIEW_SPLIT;
    float lR, lG, lB, rR, rG, rB;
    processPixel(encGray, encGray, encGray, 0.0f, 0.0f, 0.0f, 10, 4, 100, 100, pr, kNoStats, nullptr, lR, lG, lB);  // x<W/2 -> input
    processPixel(encGray, encGray, encGray, 0.0f, 0.0f, 0.0f, 90, 4, 100, 100, pr, kNoStats, nullptr, rR, rG, rB);  // x>=W/2 -> result
    check(std::fabs(lR - rec709Gray) < 3e-3f, "bake+Split left half is delivered input (Rec.709)");
    check(std::fabs(rR - rec709Gray) < 6e-3f, "bake+Split right half is result (Rec.709, same space)");
}

static std::vector<float> flatFrame(int W, int H, float v, float a)
{
    std::vector<float> f(static_cast<size_t>(W) * H * 4);
    for (size_t k = 0; k < f.size(); k += 4) { f[k] = v; f[k + 1] = v; f[k + 2] = v; f[k + 3] = a; }
    return f;
}
static double frameEnergy(const std::vector<float>& img)
{
    double s = 0.0;
    for (size_t k = 0; k < img.size(); k += 4)
        s += static_cast<double>(img[k]) + img[k + 1] + img[k + 2];
    return s;
}

// Integer hash noise in [-1,1] for the test card's texture (the same
// arithmetic the removed grain module used, so the card is unchanged).
static float cardHash(uint32_t ix, uint32_t iy, uint32_t f, uint32_t ch)
{
    uint32_t h = ix * 374761393u + iy * 668265263u + f * 2246822519u + ch * 3266489917u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (static_cast<float>(h & 0xFFFFFFu) / 16777215.0f) * 2.0f - 1.0f;
}

static void gateStatusStrip()
{
    printf("G44 the status strip: plugin-composed text, kernel-drawn chrome\n");
    const int W = 640, H = 360;
    // Round-trip the packer (the plugin's writer vs the kernel's reader).
    SpeakParams pr = {};
    pr.inputColorSpace = SPEAK_CS_REC709_G24;
    pr.enableTone = 1; pr.strength = 0.5f;
    pr.profile = neutralProfile();
    pr.statusStrip = 1;
    packStatusText(pr, "3\x02tone 4\x02split | 5\x02" "diffuse");
    check(statusCharAt(pr, 0) == '3' && statusCharAt(pr, 1) == 2 &&
          statusCharAt(pr, 15) == '|' && statusLen(pr) == 26,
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
    packStatusText(p2, "3\x02stock 4\x02" "dye");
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
            const float n = 0.5f + 0.5f * cardHash(static_cast<uint32_t>(x), static_cast<uint32_t>(y), 3u, 77u);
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
    // the full Parametric look: tone, dye and softening
    SpeakParams p = m3Params();
    p.enableTone = 1; p.enableDye = 1; p.enableDiffusion = 1; p.soften = 0.6f;
    p.profile.subSat[0] = p.profile.subSat[1] = p.profile.subSat[2] = 0.5f;
    SpeakParams pe = p;
    pe.exposure = 1.0f;
    speakFrame(src.data(), W, H, pe, a.data());
    speakFrame(dbl.data(), W, H, p, b.data());
    const float d = maxAbsDiff(a, b);
    check(d < 1e-6f, "G52a Parametric: exposure +1 on the card == the card x2 (tone, dye, softening on)",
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
        SpeakParams q = p; q.inputColorSpace = SPEAK_CS_REC709_G24;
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
        SpeakParams s = p; s.soften = 0.0f; s.scopeHD = 1; s.scopeDensity = 1;
        SpeakParams se = s; se.exposure = 1.0f;
        std::vector<uint32_t> stE(SPEAK_STATS_UINTS), stD(SPEAK_STATS_UINTS), stBlind(SPEAK_STATS_UINTS);
        computeStats(src.data(), nullptr, W, H, se, nullptr, stE.data());
        computeStats(dbl.data(), nullptr, W, H, s, nullptr, stD.data());
        computeStats(src.data(), nullptr, W, H, s, nullptr, stBlind.data());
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
        sceneLinear(SPEAK_CS_LINEAR, 0.2f, 0.2f, 0.2f, h, lr, lg, lb);
        check(std::fabs(lr / 0.2f - std::exp2(0.25f)) < 1e-6f, "G52g Exposure rides Strength (0.5 stop at strength 0.5 = 2^0.25)",
              std::to_string(lr / 0.2f).c_str());
    }
}

static void gateHighlightRebuild()
{
    printf("G53 Highlight Rebuild: 18%% and below untouched, white -> 2^stops, monotone, C1, hue-safe\n");
    const float sw = 2.5f, P = std::exp2(sw);
    SpeakParams p = m3Params(); p.sceneWhite = sw;
    auto f = [&](float d) { float r, g, b; sceneLinear(SPEAK_CS_LINEAR, d, d, d, p, r, g, b); return r; };
    bool below = true;
    for (int i = 0; i <= 1800; ++i) {
        const float d = 0.18f * i / 1800.0f;
        float r, g, b;
        sceneLinear(SPEAK_CS_LINEAR, d, 0.5f * d, 0.25f * d, p, r, g, b);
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
        sceneLinear(SPEAK_CS_LINEAR, 0.9f, 0.45f, 0.2f, p, r, g, b);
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
            sceneLinear(cs, e0, e1, e2, q, r, g, b);
            float r0, g0, b0;
            SpeakParams off = q; off.sceneWhite = 0.0f;
            sceneLinear(cs, e0, e1, e2, off, r0, g0, b0);
            pure = pure && r == r0 && g == g0 && b == b0;
        }
        auto gainOf = [&](float lr, float lg, float lb) {
            float r, g, b;
            sceneLinear(cs, encodeFromLinear(cs, lr), encodeFromLinear(cs, lg), encodeFromLinear(cs, lb), q, r, g, b);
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
        SpeakParams q = m3Params(); q.enableTone = 1; q.enableDiffusion = 1; q.soften = 0.6f;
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
        sceneLinear(SPEAK_CS_LINEAR, 1.0f, 1.0f, 1.0f, s, r, g, b);
        check(std::fabs(r - std::exp2(1.25f)) < 1e-5f, "G53h rides Strength (white -> 2^1.25 at strength 0.5)",
              std::to_string(r).c_str());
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
    SpeakParams p = m3Params(); p.enableDiffusion = 1; p.soften = 1.0f;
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
    printf("G55 Softening: mean-preserving, monotone, small and format-relative\n");
    const int W = 256, H = 1080;   // sigma is % of HEIGHT: test at the 1080p datum
    std::vector<float> chk = checkerFrame(W, H, 6, 0.05f, 0.6f), a(chk.size()), b(chk.size());
    SpeakParams p = m3Params(); p.enableDiffusion = 1;
    // identity
    {
        p.soften = 0.0f;
        speakFrame(chk.data(), W, H, p, a.data());
        check(sameBits(a, chk), "G55a Softening 0 is bit-exact pass-through");
        SpeakParams q = p; q.soften = 1.0f; q.enableDiffusion = 0;
        speakFrame(chk.data(), W, H, q, a.data());
        check(sameBits(a, chk), "G55b Enable Diffusion off is bit-exact pass-through");
        q.enableDiffusion = 1; q.strength = 0.0f;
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
    // the density parade measures the softened result
    {
        SpeakParams q = p; q.soften = 1.0f; q.scopeDensity = 1;
        std::vector<float> look(static_cast<size_t>(W) * H * 3), ss(look.size());
        for (size_t k = 0, j = 0; k < chk.size(); k += 4, j += 3)
            for (int c = 0; c < 3; ++c) look[j + c] = chk[k + c];
        std::vector<float> arena(static_cast<size_t>(halArenaPixels(W, H)) * 3);
        buildSoftScatter(look.data(), W, H, q, arena.data(), ss.data());
        std::vector<uint32_t> withS(SPEAK_STATS_UINTS), blind(SPEAK_STATS_UINTS);
        computeStats(chk.data(), ss.data(), W, H, q, nullptr, withS.data());
        SpeakParams q0 = q; q0.soften = 0.0f;
        computeStats(chk.data(), nullptr, W, H, q0, nullptr, blind.data());
        int diff = 0;
        for (int k = 0; k < SPEAK_STATS_UINTS; ++k) diff += withS[k] != blind[k];
        check(diff > 0, "G55m the density parade sees the softening", (std::to_string(diff) + " slots").c_str());
    }
}

// G58 — Softening's pyramid must contain a non-finite input pixel: its
// source passes through bloomFinite.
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
    SpeakParams p = m3Params(); p.enableDiffusion = 1;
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
    gateStatusStrip();
    gateStockPresets();
    gateExposure();
    gateHighlightRebuild();
    gateSoften();
    gateSoftNaN();
    printf("\n%s (%d failures)\n", g_fail ? "FAILED" : "ALL GATES GREEN", g_fail);
    return g_fail ? 1 : 0;
}
