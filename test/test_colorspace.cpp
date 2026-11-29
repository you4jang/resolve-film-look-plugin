// Camera log input gate (M4). The five camera inputs in speak_core.h ("CAMERA
// LOG INPUTS") are written from the manufacturers' published formulas and
// primaries; this gate holds them against colour-science, computed
// independently by tools/colorspace/make_colorspace_fixture.py into
// test/fixtures/colorspace_ref.h (no Python needed to run it):
//
//   C1 transfer: the log encoding of every fixture sample (and so the 18% grey
//      code value) matches colour-science, the decode of colour-science's code
//      values returns the sample, and decode(encode(x)) round-trips 1e-4..1e3
//   C2 gamut: unit primaries and 18% grey -> linear Rec.709 (Bake to Rec.709)
//      and -> DaVinci Wide Gamut (the Film Stock tables' input) match; the
//      DWG -> camera matrix inverts the camera -> DWG one
//   C3 luminance: Highlight Rebuild's level reads the gamut's own Y row
//   C4 identity at default: strength 0, and strength 1 with every stage off,
//      are bit-exact pass-through for every new input
//   C5 an 18% grey camera code bakes to Rec.709 18% grey (0.18^(1/2.4))
//
// Build: c++ -O2 -std=c++14 -I../plugin test_colorspace.cpp -o test_colorspace

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "speak_core.h"
#include "fixtures/colorspace_ref.h"

using namespace speakcore;

static int g_fail = 0;
static void check(bool ok, const char* name, const std::string& detail = "")
{
    printf("  [%s] %s %s\n", ok ? "PASS" : "FAIL", name, detail.c_str());
    if (!ok) ++g_fail;
}
static std::string fmtE(const char* k, double v)
{
    char b[64]; snprintf(b, sizeof(b), "%s=%.2e", k, v); return b;
}

// Worst error over all fixture spaces, for the report line per gate.
struct Worst { double v = 0.0; void take(double x) { if (x > v) v = x; } };

static void gateTransfer(const CsRef& r)
{
    double encErr = 0.0, decErr = 0.0, rtErr = 0.0;
    for (int i = 0; i < kCsRefSamples; ++i) {
        const float L = kCsRefLinear[i];
        encErr = std::fmax(encErr, std::fabs(encodeFromLinear(r.cs, L) - r.code[i]));
        const float back = decodeToLinear(r.cs, r.code[i]);
        decErr = std::fmax(decErr, std::fabs(back - L) / (std::fabs(L) + 1e-3));
    }
    for (int i = 0; i <= 4000; ++i) {
        const float L = std::pow(10.0f, -4.0f + 7.0f * (i / 4000.0f));   // 1e-4 .. 1e3
        const float L2 = decodeToLinear(r.cs, encodeFromLinear(r.cs, L));
        rtErr = std::fmax(rtErr, std::fabs(L2 - L) / (std::fabs(L) + 1e-6));
    }
    const double grayErr = std::fabs(encodeFromLinear(r.cs, 0.18f) - r.gray18);
    check(encErr < 2e-6, "C1 encode matches colour-science", fmtE("maxAbs", encErr));
    check(grayErr < 2e-6, "C1 18% grey code value", fmtE("abs", grayErr) +
          " code=" + std::to_string(encodeFromLinear(r.cs, 0.18f)));
    check(decErr < 2e-5, "C1 decode of colour-science codes", fmtE("maxRel", decErr));
    check(rtErr < 1e-4, "C1 decode(encode(x)) 1e-4..1e3", fmtE("maxRel", rtErr));
}

static void gateGamut(const CsRef& r)
{
    const float probe[4][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0.18f, 0.18f, 0.18f } };
    double e709 = 0.0, eDWG = 0.0, eInv = 0.0;
    for (int k = 0; k < 4; ++k) {
        float o[3], d[3], c[3];
        gamutToRec709Lin(r.cs, probe[k][0], probe[k][1], probe[k][2], o[0], o[1], o[2]);
        stockToDWG(r.cs, probe[k][0], probe[k][1], probe[k][2], d[0], d[1], d[2]);
        stockFromDWG(r.cs, d[0], d[1], d[2], c[0], c[1], c[2]);
        for (int j = 0; j < 3; ++j) {
            e709 = std::fmax(e709, std::fabs(o[j] - r.to709[k][j]));
            eDWG = std::fmax(eDWG, std::fabs(d[j] - r.toDWG[k][j]));
            eInv = std::fmax(eInv, std::fabs(c[j] - probe[k][j]));
        }
    }
    check(e709 < 1e-5, "C2 camera -> Rec.709 linear (primaries, grey)", fmtE("maxAbs", e709));
    check(eDWG < 1e-5, "C2 camera -> DWG linear (primaries, grey)", fmtE("maxAbs", eDWG));
    check(eInv < 1e-5, "C2 DWG -> camera inverts camera -> DWG", fmtE("maxAbs", eInv));
}

static void gateLuma(const CsRef& r)
{
    const float px[3][3] = { { 0.9f, 0.6f, 0.3f }, { 0.3f, 0.9f, 0.6f }, { 0.6f, 0.3f, 0.9f } };
    double err = 0.0;
    for (const auto& p : px) {
        const double Y = r.lumaY[0] * p[0] + r.lumaY[1] * p[1] + r.lumaY[2] * p[2];
        const double mn = std::fmin(p[0], std::fmin(p[1], p[2]));
        const double want = std::sqrt(mn * (Y < 0.0 ? 0.0 : Y));
        err = std::fmax(err, std::fabs(rebuildLevel(r.cs, p[0], p[1], p[2]) - want));
    }
    check(err < 1e-6, "C3 Highlight Rebuild reads the gamut's Y row", fmtE("maxAbs", err));
}

static void gateIdentity(const CsRef& r)
{
    const int W = 17, H = 11;
    std::vector<float> src(W * H * 4), dst(W * H * 4);
    for (int i = 0; i < W * H * 4; ++i)
        src[i] = std::fmod(std::sin(i * 12.9898f) * 43758.5453f, 1.0f) * 0.5f + 0.5f;
    SpeakParams pr = {};
    pr.inputColorSpace = r.cs;
    pr.enableTone = 1;
    pr.strength = 0.0f;
    pr.profile = neutralProfile();
    speakFrame(src.data(), W, H, pr, dst.data());
    float mx = 0.0f;
    for (int i = 0; i < W * H * 4; ++i) mx = std::fmax(mx, std::fabs(dst[i] - src[i]));
    check(mx == 0.0f, "C4 strength 0 => bit-exact pass-through");
    pr.strength = 1.0f; pr.enableTone = 0;
    speakFrame(src.data(), W, H, pr, dst.data());
    mx = 0.0f;
    for (int i = 0; i < W * H * 4; ++i) mx = std::fmax(mx, std::fabs(dst[i] - src[i]));
    check(mx == 0.0f, "C4 every stage off => bit-exact pass-through");
}

static void gateBakeGray(const CsRef& r)
{
    const int W = 4, H = 4;
    std::vector<float> src(W * H * 4), dst(W * H * 4);
    for (int i = 0; i < W * H; ++i) {
        src[i * 4 + 0] = src[i * 4 + 1] = src[i * 4 + 2] = r.gray18;
        src[i * 4 + 3] = 1.0f;
    }
    SpeakParams pr = {};
    pr.inputColorSpace = r.cs;
    pr.outputMode = SPEAK_OUT_BAKE_REC709;
    pr.strength = 1.0f;
    pr.profile = neutralProfile();
    speakFrame(src.data(), W, H, pr, dst.data());
    const float want = std::pow(0.18f, 1.0f / 2.4f);
    double err = 0.0;
    for (int c = 0; c < 3; ++c) err = std::fmax(err, std::fabs(dst[c] - want));
    check(err < 2e-5, "C5 18% grey code bakes to Rec.709 18% grey", fmtE("maxAbs", err));
}

int main()
{
    printf("Camera log input gate (colour-science fixture)\n");
    for (const CsRef& r : kCsRef) {
        printf("%s (cs %d)\n", r.name, r.cs);
        gateTransfer(r);
        gateGamut(r);
        gateLuma(r);
        gateIdentity(r);
        gateBakeGray(r);
    }
    printf(g_fail ? "COLORSPACE GATES: %d FAILED\n" : "ALL COLORSPACE GATES GREEN (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}
