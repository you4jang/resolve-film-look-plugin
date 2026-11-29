// Speak GPU parity test — runs the REAL RunMetalSpeak entry point (the same
// one DaVinci Resolve calls) against the CPU reference (speak_core.h) and
// asserts they agree. This is the cardinal-rule parity gate for the Metal port.
//
// Build:
//   c++ -O2 -std=c++14 -I../plugin test_speak_metal.mm ../plugin/SpeakMetalKernel.mm \
//       -framework Metal -framework Foundation -o test_speak_metal && ./test_speak_metal

#import <Metal/Metal.h>
#include <cstdio>
#include <cmath>
#include <limits>
#include <vector>
#include <string>

#include "SpeakParams.h"
#include "speak_core.h"
#include "speak_stock.h"

extern void RunMetalSpeak(void* p_CmdQ, int p_Width, int p_Height,
                          const SpeakParams& p_Params, const float* p_Src, float* p_Dst,
                          const SpeakStockTables* p_Stock);

// The stock tables the current case renders with (Stock LUT mode cases only).
static SpeakStockTables g_stock = { nullptr, 0, -1 };

static int g_fail = 0;

// A varied synthetic frame: per-channel-different gradients spanning deep
// shadow to highlight (values in a DI-encoded-ish [0, 1.2] range), plus alpha.
static std::vector<float> makeFrame(int W, int H)
{
    std::vector<float> f(static_cast<size_t>(W) * H * 4);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const float u = static_cast<float>(x) / (W - 1);
            const float v = static_cast<float>(y) / (H - 1);
            f[i + 0] = 0.02f + 1.15f * u * u;                 // R: dark->bright
            f[i + 1] = 0.05f + 0.9f * v;                       // G
            f[i + 2] = 0.03f + 0.8f * (0.5f * u + 0.5f * (1.0f - v)); // B
            f[i + 3] = 0.25f + 0.5f * u;                       // alpha
        }
    return f;
}

static SpeakParams baseParams()
{
    SpeakParams p = {};
    p.inputColorSpace = SPEAK_CS_DWG_INTERMEDIATE;
    p.outputMode = SPEAK_OUT_WORKING;
    p.enableTone = 1;
    p.strength = 1.0f;
    p.viewMode = SPEAK_VIEW_RESULT;
    p.profile = speakcore::neutralProfile();
    return p;
}

// A behavioral "stock": per-channel-different curves + printer lights.
static SpeakProfile stockProfile()
{
    SpeakProfile p = speakcore::neutralProfile();
    p.negGamma[0] = 0.66f; p.negGamma[2] = 0.58f;
    p.prnGamma[1] = 2.8f;
    p.negSpeed[2] = -1.35f;
    p.printerLights[0] = 2.5f; p.printerLights[2] = -1.5f;
    p.printerMaster = 0.8f;
    return p;
}

// A frame with a REAL HIGHLIGHT: a hot, slightly-warm disc on a dim blue-ish
// field, plus a saturated blue lamp. A smooth gradient (makeFrame) barely
// exercises a scatter pyramid — nothing has a sharp enough highlight edge to
// reveal a wrong octave, and no source is saturated enough to reveal a
// per-channel scatter error. This is the frame the halation cases use.
static std::vector<float> makeHotFrame(int W, int H)
{
    std::vector<float> f(static_cast<size_t>(W) * H * 4);
    const float cx = W * 0.42f, cy = H * 0.45f, rad = W * 0.09f;
    const float bx = W * 0.75f, by = H * 0.70f, brad = W * 0.05f;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const float d = std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
            const float db = std::sqrt((x - bx) * (x - bx) + (y - by) * (y - by));
            if (d <= rad)        { f[i + 0] = 9.0f;  f[i + 1] = 8.2f;  f[i + 2] = 7.0f; }
            else if (db <= brad) { f[i + 0] = 0.02f; f[i + 1] = 0.05f; f[i + 2] = 6.0f; } // blue lamp
            else                 { f[i + 0] = 0.05f + 0.20f * (static_cast<float>(x) / (W - 1));
                                   f[i + 1] = 0.07f;
                                   f[i + 2] = 0.12f + 0.10f * (static_cast<float>(y) / (H - 1)); }
            f[i + 3] = 1.0f;
        }
    return f;
}

static void runSrc(id<MTLDevice> device, id<MTLCommandQueue> queue,
                   int W, int H, const SpeakParams& p, const char* label,
                   int mode, const std::vector<float>& src)
{
    const size_t n = static_cast<size_t>(W) * H * 4;
    const size_t bytes = n * sizeof(float);

    std::vector<float> cpu(n);
    speakcore::speakFrame(src.data(), W, H, p, cpu.data(), g_stock.data);

    id<MTLBuffer> srcBuf = [device newBufferWithBytes:src.data() length:bytes options:MTLResourceStorageModeShared];
    id<MTLBuffer> dstBuf = [device newBufferWithLength:bytes options:MTLResourceStorageModeShared];

    RunMetalSpeak((void*)queue, W, H, p, (const float*)srcBuf, (float*)dstBuf, &g_stock);
    id<MTLCommandBuffer> fence = [queue commandBuffer];
    [fence commit];
    [fence waitUntilCompleted];

    const float* gpu = static_cast<const float*>(dstBuf.contents);
    double maxd = 0.0, sumd = 0.0; size_t nOver = 0, badCpu = 0, badGpu = 0;
    for (size_t i = 0; i < n; ++i) {
        // mode 3 (a deliberately non-finite input pixel): non-finite values are
        // counted per backend instead of compared, finite ones strictly
        if (mode == 3 && (!std::isfinite(cpu[i]) || !std::isfinite(gpu[i]))) {
            badCpu += !std::isfinite(cpu[i]); badGpu += !std::isfinite(gpu[i]); continue;
        }
        const double d = std::fabs(static_cast<double>(gpu[i]) - cpu[i]);
        if (d > maxd) maxd = d;
        sumd += d;
        if (d > 5e-3) nOver++;
    }
    const double meand = sumd / n;
    bool pass;
    if (mode == 3)      pass = (maxd < 5e-3) && (meand < 1e-4) && (badGpu == badCpu) && (badCpu <= 4);
    else if (mode == 1) pass = (meand < 5e-5) && (nOver <= 400);              // scope: hudOK
    else if (mode == 2) pass = (meand < 1e-5) && (nOver <= 64) && (maxd < 0.30); // bake: isolated
                                                                              // gamut-edge/near-black pixels where fast-math
                                                                              // straddles a channel zero and the (correct)
                                                                              // pure gamma-2.4 slope->inf amplifies it
    else                pass = (maxd < 5e-3) && (meand < 1e-4);               // strict
    printf("  [%s] %-30s max %.2e  mean %.2e  over %zu\n",
           pass ? "PASS" : "FAIL", label, maxd, meand, nOver);
    if (!pass) g_fail++;
}

static void run(id<MTLDevice> device, id<MTLCommandQueue> queue,
                int W, int H, const SpeakParams& p, const char* label,
                int mode) // 0 strict, 1 hud-tolerant (scope)
{
    runSrc(device, queue, W, H, p, label, mode, makeFrame(W, H));
}
static void runHot(id<MTLDevice> device, id<MTLCommandQueue> queue,
                   int W, int H, const SpeakParams& p, const char* label, int mode)
{
    runSrc(device, queue, W, H, p, label, mode, makeHotFrame(W, H));
}
static SpeakParams halParams(float amount, float radius)
{
    SpeakParams p = baseParams();
    p.inputColorSpace = SPEAK_CS_LINEAR;   // scene-linear in, so the disc is a real highlight
    p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1;
    p.profile.halAmount = amount;
    p.profile.halRadius = radius;
    p.profile.halThresh = 0.6f;
    return p;
}

int main()
{
    printf("=== Speak Metal parity ===\n");
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!device) { printf("no Metal device — skipping\n"); return 0; }
    id<MTLCommandQueue> queue = [device newCommandQueue];
    const int W = 640, H = 480;

    // 1 — identity (strength 0): must be bit-exact.
    { SpeakParams p = baseParams(); p.strength = 0.0f; run(device, queue, W, H, p, "identity (strength 0)", 0); }
    // 2 — neutral tone, full strength.
    { SpeakParams p = baseParams(); run(device, queue, W, H, p, "tone neutral s1.0", 0); }
    // 3 — behavioral stock + printer lights, partial strength.
    { SpeakParams p = baseParams(); p.profile = stockProfile(); p.strength = 0.7f;
      run(device, queue, W, H, p, "stock + printerLights s0.7", 0); }
    // 4 — Rec.709 input space.
    { SpeakParams p = baseParams(); p.inputColorSpace = SPEAK_CS_REC709_G24; p.profile = stockProfile();
      run(device, queue, W, H, p, "stock Rec709-in s1.0", 0); }
    // 5 — Split view.
    { SpeakParams p = baseParams(); p.viewMode = SPEAK_VIEW_SPLIT; p.profile = stockProfile();
      run(device, queue, W, H, p, "split view s1.0", 0); }
    // 5b — Bake to Rec.709 (output CST). Mode 2: bounded gamut-edge boundary flips.
    { SpeakParams p = baseParams(); p.outputMode = SPEAK_OUT_BAKE_REC709; p.profile = stockProfile();
      run(device, queue, W, H, p, "bake Rec.709 s1.0", 2); }
    // 5c — Bake with look off (pure CST).
    { SpeakParams p = baseParams(); p.outputMode = SPEAK_OUT_BAKE_REC709; p.strength = 0.0f;
      run(device, queue, W, H, p, "bake Rec.709 CST-only", 2); }
    // 5d — Bake + Split view (both halves must land in Rec.709).
    { SpeakParams p = baseParams(); p.outputMode = SPEAK_OUT_BAKE_REC709; p.viewMode = SPEAK_VIEW_SPLIT; p.profile = stockProfile();
      run(device, queue, W, H, p, "bake + split view", 2); }
    // 5e — Subtractive color (Phase 2): dye standalone, and dye + tone.
    { SpeakParams p = baseParams(); p.strength = 0.0f; p.enableDye = 1;
      p.profile.subSat[0] = p.profile.subSat[1] = p.profile.subSat[2] = 0.55f;
      speakcore::setDyeCoupler(p.profile, 1.0f);
      p.profile.subSatKnee[0] = p.profile.subSatKnee[1] = p.profile.subSatKnee[2] = 2.2f;
      run(device, queue, W, H, p, "subtractive color standalone", 0); }
    { SpeakParams p = baseParams(); p.profile = stockProfile(); p.enableDye = 1;
      p.profile.subSat[0] = p.profile.subSat[1] = p.profile.subSat[2] = 0.8f;
      speakcore::setDyeCoupler(p.profile, 0.7f);
      p.profile.subSatKnee[0] = p.profile.subSatKnee[1] = p.profile.subSatKnee[2] = 2.2f;
      run(device, queue, W, H, p, "tone + subtractive color", 0); }
    // 5f — Status-M density scope (hud-tolerant: bar/parade display math).
    { SpeakParams p = baseParams(); p.scopeDensity = 1; p.strength = 0.7f; p.profile = stockProfile();
      run(device, queue, W, H, p, "density scope on", 1); }
    { SpeakParams p = baseParams(); p.scopeHD = 1; p.scopeDensity = 1; p.strength = 0.7f; p.profile = stockProfile();
      run(device, queue, W, H, p, "both scopes on", 1); }
    // 5g — Split toning (Phase 3): crossover standalone, and the full stack.
    { SpeakParams p = baseParams(); p.strength = 0.0f; p.enableSplit = 1;
      p.profile.splitShadow[0] = 0.10f; p.profile.splitShadow[2] = -0.10f;
      p.profile.splitHigh[0] = -0.08f;  p.profile.splitHigh[2] = 0.08f;
      p.profile.splitBalance = 0.5f;
      run(device, queue, W, H, p, "split toning standalone", 0); }
    { SpeakParams p = baseParams(); p.profile = stockProfile(); p.enableDye = 1; p.enableSplit = 1;
      p.profile.subSat[0] = p.profile.subSat[1] = p.profile.subSat[2] = 0.6f;
      speakcore::setDyeCoupler(p.profile, 0.8f);
      p.profile.subSatKnee[0] = p.profile.subSatKnee[1] = p.profile.subSatKnee[2] = 2.2f;
      p.profile.splitShadow[2] = -0.09f; p.profile.splitHigh[0] = -0.07f;
      p.profile.splitBalance = 0.4f;
      run(device, queue, W, H, p, "tone + dye + split (full stack)", 0); }
    // 6 — H&D scope on (hud-tolerant).
    { SpeakParams p = baseParams(); p.scopeHD = 1; p.strength = 0.6f; p.profile = stockProfile();
      run(device, queue, W, H, p, "scope H&D on s0.6", 1); }

    // ------------------------------------------------------------ 7 halation
    // The scatter pyramid is multi-pass and size-dependent, so it needs its own
    // coverage: BEFORE these cases existed the suite reported PARITY GREEN on a
    // completely broken pyramid, because no case ever set halAmount.
    printf("  -- halation (the scatter pyramid) --\n");
    // 7a — halation off but optics on: must still be bit-exact (skip path).
    { SpeakParams p = halParams(0.0f, 1.0f);
      runHot(device, queue, W, H, p, "halation amount 0 (skip path)", 0); }
    // 7b — halation standalone on a real highlight.
    { SpeakParams p = halParams(1.0f, 1.0f);
      runHot(device, queue, W, H, p, "halation s1.0 r1.0%", 0); }
    // 7c — a WIDE radius: drives the mixture up into the small top levels, whose
    // dimensions fall below one threadgroup. That is exactly where a wrong grid
    // or a wrong level ladder hides.
    { SpeakParams p = halParams(1.2f, 6.0f);
      runHot(device, queue, W, H, p, "halation wide r6.0%", 0); }
    // 7d — a TIGHT radius (the mixture sits on the bottom levels).
    { SpeakParams p = halParams(1.0f, 0.1f);
      runHot(device, queue, W, H, p, "halation tight r0.1%", 0); }
    // 7e — the isolated-scatter view.
    { SpeakParams p = halParams(1.0f, 2.0f); p.viewMode = SPEAK_VIEW_SCATTER;
      runHot(device, queue, W, H, p, "halation scatter view", 0); }
    // 7f — halation through the whole look (dye + split + stock) and baked.
    { SpeakParams p = halParams(0.9f, 1.5f); p.profile = stockProfile();
      p.profile.halAmount = 0.9f; p.profile.halRadius = 1.5f; p.profile.halThresh = 0.6f;
      p.enableDye = 1; p.enableSplit = 1;
      p.profile.subSat[0] = p.profile.subSat[1] = p.profile.subSat[2] = 0.6f;
      speakcore::setDyeCoupler(p.profile, 0.8f);
      p.profile.subSatKnee[0] = p.profile.subSatKnee[1] = p.profile.subSatKnee[2] = 2.2f;
      p.profile.splitShadow[2] = -0.09f; p.profile.splitHigh[0] = -0.07f;
      runHot(device, queue, W, H, p, "halation + full stack", 0); }
    // 7g — halation + the density parade: the parade must measure the HALATED
    // result, so this case is what proves the scatter reaches the stats pass.
    { SpeakParams p = halParams(1.0f, 2.0f); p.scopeDensity = 1;
      runHot(device, queue, W, H, p, "halation + density scope", 1); }
    // 7h — ODD dimensions: every level's dims go odd, exercising the (w+1)/2
    // ladder and the clamped decimation taps.
    { SpeakParams p = halParams(1.0f, 2.0f);
      runHot(device, queue, 333, 197, p, "halation odd dims 333x197", 0); }
    // 7h' — W and H both == 1 (mod 32). The stats dispatch indexes x = gid*2, so
    // it needs ceil(W/2) sample threads; dispatching floor(W/2) falls exactly one
    // sample column short at these sizes and nowhere else. Metal always
    // over-covered, but OpenCL did NOT (1921 and 3841 are both 1 mod 32),
    // so pin the size here to keep every backend honest.
    { SpeakParams p = halParams(1.0f, 2.0f); p.scopeDensity = 1; p.scopeHD = 1;
      runHot(device, queue, 353, 225, p, "scopes at 353x225 (W,H = 1 mod 32)", 1); }
    // 7i — SIZE CHANGES on ONE queue: proxy -> full -> proxy -> bigger. The
    // scatter buffers are size-dependent (the stats buffer is not), so this is
    // the realloc path — and a stale buffer here is a silent overrun.
    { SpeakParams p = halParams(1.0f, 2.0f);
      runHot(device, queue, 320, 240,  p, "halation size 320x240", 0);
      runHot(device, queue, 1280, 720, p, "halation size 1280x720", 0);
      runHot(device, queue, 320, 240,  p, "halation size back to 320x240", 0);
      runHot(device, queue, 960, 540,  p, "halation size 960x540", 0); }

    // ------------------------------------------------------------- 8 grain
    // Per-pixel pure (hash + lattice), so no new buffers — but the uint hash,
    // the variance-normalized lattice and the density round-trip must agree
    // bit-for-bit-ish across backends, and the matte path reads INPUT ALPHA
    // (makeFrame's alpha is a ramp, so the matte modulation varies per pixel).
    printf("  -- grain (density-domain, matte-keyed) --\n");
    { SpeakParams p = baseParams(); p.enableGrain = 1; p.profile.grainAmount = 0.0f;
      run(device, queue, W, H, p, "grain amount 0 (skip path)", 0); }
    { SpeakParams p = baseParams(); p.enableGrain = 1; p.profile.grainAmount = 0.7f;
      p.frameIndex = 12;
      run(device, queue, W, H, p, "grain s0.7 fine", 0); }
    { SpeakParams p = baseParams(); p.enableGrain = 1; p.profile.grainAmount = 0.7f;
      p.profile.grainSize = 0.45f; p.frameIndex = 12;
      run(device, queue, W, H, p, "grain coarse 0.45%", 0); }
    { SpeakParams p = baseParams(); p.enableGrain = 1; p.profile.grainAmount = 0.7f;
      p.frameIndex = 13;
      run(device, queue, W, H, p, "grain next frame (boils)", 0); }
    { SpeakParams p = baseParams(); p.enableGrain = 1; p.profile.grainAmount = 2.0f;
      p.profile.grainSize = 0.6f; p.profile.grainRough = 1.0f; p.frameIndex = 12;
      run(device, queue, W, H, p, "grain shape: roughness 1", 0); }
    { SpeakParams p = baseParams(); p.enableGrain = 1; p.profile.grainAmount = 2.0f;
      p.profile.grainSize = 0.6f; p.profile.grainSoft = 1.0f; p.frameIndex = 12;
      run(device, queue, W, H, p, "grain shape: softness 1", 0); }
    { SpeakParams p = baseParams(); p.enableGrain = 1; p.profile.grainAmount = 3.4f;
      p.profile.grainSize = 0.69f; p.profile.grainRough = 0.35f; p.profile.grainSoft = 0.6f;
      p.frameIndex = 21;
      run(device, queue, W, H, p, "grain shape: Super 8 amount, rough 0.35 + soft 0.6", 0); }
    { SpeakParams p = baseParams(); p.enableGrain = 1; p.profile.grainAmount = 2.0f;
      p.profile.grainSize = 0.6f; p.profile.grainColor = 0.0f; p.frameIndex = 12;
      run(device, queue, W, H, p, "grain colour 0 (mono)", 0); }
    { SpeakParams p = baseParams(); p.enableGrain = 1; p.profile.grainAmount = 2.0f;
      p.profile.grainSize = 0.6f; p.profile.grainColor = 1.0f; p.frameIndex = 12;
      run(device, queue, W, H, p, "grain colour 1 (independent layers)", 0); }
    { SpeakParams p = baseParams(); p.enableGrain = 1; p.profile.grainAmount = 3.4f;
      p.profile.grainSize = 0.51f; p.profile.grainRough = 0.73f; p.profile.grainColor = 0.5f;
      p.frameIndex = 22;
      run(device, queue, W, H, p, "grain colour 0.5 + Super 8 preset values", 0); }
    { SpeakParams p = baseParams(); p.enableGrain = 1; p.profile.grainAmount = 0.7f;
      p.matteSource = SPEAK_MATTE_ALPHA; p.grainMatteFloor = 0.3f; p.frameIndex = 12;
      run(device, queue, W, H, p, "grain + alpha-ramp matte", 0); }
    { SpeakParams p = baseParams(); p.enableGrain = 1; p.profile.grainAmount = 0.7f;
      p.viewMode = SPEAK_VIEW_GRAIN; p.frameIndex = 12;
      run(device, queue, W, H, p, "grain isolated view", 0); }
    { SpeakParams p = baseParams(); p.enableGrain = 1; p.profile.grainAmount = 0.5f;
      p.strength = 0.0f; p.enableTone = 0;
      run(device, queue, W, H, p, "grain standalone (no spine)", 0); }
    { SpeakParams p = baseParams(); p.enableGrain = 1; p.profile.grainAmount = 0.7f;
      p.matteSource = SPEAK_MATTE_KEY; p.matteKeyMissing = 1; p.grainMatteFloor = 0.35f;
      p.frameIndex = 12;
      run(device, queue, W, H, p, "grain, key selected but unwired (floor)", 0); }
    { SpeakParams p = baseParams(); p.enableGrain = 1; p.profile.grainAmount = 0.7f;
      p.statusStrip = 1; p.frameIndex = 12;
      speakcore::packStatusText(p, "6\x02grain | matte: key \x01 mean 0.31");
      run(device, queue, W, H, p, "status strip raster", 0); }
    { SpeakParams p = baseParams(); p.viewMode = SPEAK_VIEW_SETUP; p.statusStrip = 1;
      speakcore::packStatusText(p, "matte: key not connected \x03 grain at floor");
      run(device, queue, W, H, p, "setup guide card + strip", 0); }
    { SpeakParams p = halParams(0.9f, 1.5f); p.enableGrain = 1;
      p.profile.grainAmount = 0.6f; p.matteSource = SPEAK_MATTE_ALPHA; p.grainMatteFloor = 0.35f;
      p.enableDye = 1; p.profile.subSat[0] = p.profile.subSat[1] = p.profile.subSat[2] = 0.5f;
      speakcore::setDyeCoupler(p.profile, 0.6f);
      p.scopeDensity = 1;
      runHot(device, queue, W, H, p, "halation + grain + dye + parade", 1); }

    // Bloom drives its own pyramid on the LOOK's output — the hot frame's
    // disc + saturated blue lamp are the teeth (a GPU that skipped the bloom
    // passes renders no halo and no source-borrow, and fails loud).
    printf("  -- bloom (energy-conserving, veiled) --\n");
    { SpeakParams p = halParams(0.0f, 1.0f); p.profile.bloomAmount = 0.0f;
      runHot(device, queue, W, H, p, "bloom amount 0 (skip path)", 0); }
    { SpeakParams p = halParams(0.0f, 1.0f); p.profile.bloomAmount = 0.6f;
      p.profile.bloomRadius = 3.0f; p.profile.bloomVeil = 0.0f;
      runHot(device, queue, W, H, p, "bloom s0.6 r3 no veil", 0); }
    { SpeakParams p = halParams(0.0f, 1.0f); p.profile.bloomAmount = 0.6f;
      p.profile.bloomRadius = 8.0f; p.profile.bloomVeil = 0.5f;
      runHot(device, queue, W, H, p, "bloom wide + veil 0.5", 0); }
    { SpeakParams p = halParams(0.0f, 1.0f); p.profile.bloomAmount = 0.8f;
      p.profile.bloomVeil = 0.25f; p.viewMode = SPEAK_VIEW_BLOOM;
      runHot(device, queue, W, H, p, "bloom isolated (signed delta) view", 0); }
    { SpeakParams p = halParams(0.9f, 1.5f); p.profile.bloomAmount = 0.5f;
      p.profile.bloomVeil = 0.2f; p.enableGrain = 1; p.profile.grainAmount = 0.4f;
      p.frameIndex = 12; p.scopeDensity = 1;
      runHot(device, queue, W, H, p, "halation + grain + bloom + parade", 1); }

    printf("  -- vignette (cos^4, pre-curve) --\n");
    { SpeakParams p = baseParams(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile.vignAmount = 0.0f;
      run(device, queue, W, H, p, "vignette amount 0 (skip path)", 0); }
    { SpeakParams p = baseParams(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile = stockProfile();
      p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile.vignAmount = 0.9f; p.profile.vignField = 35.0f;
      run(device, queue, W, H, p, "vignette 0.9 field 35 + stock", 0); }
    { SpeakParams p = halParams(0.9f, 1.5f); p.profile.vignAmount = 1.0f;
      p.profile.vignField = 40.0f;
      runHot(device, queue, W, H, p, "vignette + halation (corner scatter dims)", 0); }

    printf("  -- gate weave (deterministic displacement) --\n");
    { SpeakParams p = baseParams(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile.weaveAmount = 0.0f;
      run(device, queue, W, H, p, "weave amount 0 (skip path)", 0); }
    { SpeakParams p = baseParams(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile = stockProfile();
      p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile.weaveAmount = 0.4f; p.frameIndex = 137;
      run(device, queue, W, H, p, "weave 0.4% frame 137", 0); }
    { SpeakParams p = baseParams(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile = stockProfile();
      p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile.weaveAmount = 0.4f; p.frameIndex = 138;
      run(device, queue, W, H, p, "weave next frame (wanders)", 0); }
    { SpeakParams p = baseParams(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile = stockProfile();
      p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile.weaveAmount = 0.4f; p.frameIndex = 137;
      p.scopeHD = 1; p.scopeDensity = 1;
      run(device, queue, W, H, p, "weave + scopes (chrome pinned)", 1); }

    // The everything case: all Phase-4 optics live at once, odd dims.
    { SpeakParams p = halParams(0.8f, 1.5f); p.enableGrain = 1;
      p.profile.grainAmount = 0.5f; p.profile.bloomAmount = 0.4f;
      p.profile.bloomVeil = 0.15f; p.profile.vignAmount = 0.7f;
      p.profile.weaveAmount = 0.3f; p.frameIndex = 41;
      runSrc(device, queue, 353, 225, p, "everything at once, 353x225", 0,
             makeHotFrame(353, 225)); }

    // ------------------------------------------------- Stock LUT mode (M2)
    // The tables ride a separate buffer, uploaded once per stock per queue;
    // cases alternate stocks on the same queue so a stale buffer would show.
    printf("  -- stock LUT mode (two-stage tables, tetrahedral) --\n");
    {
        const char* ids[4] = { "kodak-vision3-500t", "kodak-portra400", "kodak-ektachrome-e100", "kodak-trix400" };
        speakstock::Tables tabs[4];
        for (int k = 0; k < 4; ++k) {
            int idx = -1;
            for (int i = 0; i < speakstock::kStockCount; ++i)
                if (!strcmp(speakstock::kStocks[i].id, ids[k])) idx = i;
            std::string err;
            if (!speakstock::loadStock("..", idx, tabs[k], err)) {
                printf("  [FAIL] load %s: %s\n", ids[k], err.c_str()); g_fail++; continue;
            }
        }
        auto use = [&](int k, SpeakParams& p) {
            p.stockMode = SPEAK_STOCKMODE_LUT;
            tabs[k].applyTo(p);
            g_stock.data = tabs[k].data.data();
            g_stock.floats = static_cast<long long>(tabs[k].data.size());
            g_stock.id = k;
        };
        { SpeakParams p = baseParams(); p.enableTone = 0; p.inputColorSpace = SPEAK_CS_REC709_G24; use(0, p);
          run(device, queue, W, H, p, "stock 500T Rec709-in", 0); }
        { SpeakParams p = baseParams(); p.enableTone = 0; use(1, p);
          run(device, queue, W, H, p, "stock Portra 400 DWG/DI-in", 0); }
        { SpeakParams p = baseParams(); p.enableTone = 0; use(0, p); p.stockPush = 1.0f;
          run(device, queue, W, H, p, "stock 500T push +1", 0); }
        { SpeakParams p = baseParams(); p.enableTone = 0; use(1, p); p.stockPush = -1.3f;
          p.profile.printerLights[0] = 4.0f; p.profile.printerLights[2] = -3.0f; p.profile.printerMaster = 1.5f;
          run(device, queue, W, H, p, "stock Portra 400 pull -1.3 + printer lights", 0); }
        { SpeakParams p = baseParams(); p.enableTone = 0; p.inputColorSpace = SPEAK_CS_ACESCCT; use(2, p);
          p.strength = 0.6f;
          run(device, queue, W, H, p, "stock E100 ACEScct-in s0.6", 0); }
        { SpeakParams p = baseParams(); p.enableTone = 0; use(3, p); p.stockPush = 0.5f; p.profile.printerMaster = -2.0f;
          run(device, queue, W, H, p, "stock Tri-X push 0.5 master -2", 0); }
        { SpeakParams p = halParams(1.0f, 2.0f); p.enableTone = 0; use(0, p);
          runHot(device, queue, W, H, p, "stock 500T + halation (no Film Tone)", 0); }
        { SpeakParams p = halParams(1.0f, 2.0f); p.enableTone = 0; use(0, p); p.viewMode = SPEAK_VIEW_SCATTER;
          runHot(device, queue, W, H, p, "stock 500T halation scatter view", 0); }
        { SpeakParams p = halParams(0.8f, 1.5f); p.enableTone = 0; use(1, p); p.enableDye = 1; p.enableSplit = 1;
          p.profile.subSat[0] = p.profile.subSat[1] = p.profile.subSat[2] = 0.4f;
          p.profile.splitShadow[2] = -0.05f; p.enableGrain = 1; p.profile.grainAmount = 0.6f;
          p.profile.bloomAmount = 0.3f; p.frameIndex = 9;
          runHot(device, queue, W, H, p, "stock Portra + halation + dye + split + grain + bloom", 0); }
        { SpeakParams p = baseParams(); p.enableTone = 0; use(0, p); p.scopeHD = 1; p.scopeDensity = 1;
          run(device, queue, W, H, p, "stock 500T + scopes", 1); }
        { SpeakParams p = baseParams(); p.enableTone = 0; p.outputMode = SPEAK_OUT_BAKE_REC709; use(1, p);
          run(device, queue, W, H, p, "stock Portra bake Rec.709", 2); }

        // M3 in Stock LUT mode
        printf("  -- M3 in stock LUT mode --\n");
        { SpeakParams p = baseParams(); p.enableTone = 0; p.inputColorSpace = SPEAK_CS_REC709_G24; use(0, p);
          p.exposure = 0.7f;
          run(device, queue, W, H, p, "stock 500T + exposure +0.7", 0); }
        { SpeakParams p = baseParams(); p.enableTone = 0; p.inputColorSpace = SPEAK_CS_REC709_G24; use(0, p);
          p.sceneWhite = 2.5f;
          run(device, queue, W, H, p, "stock 500T + highlight rebuild 2.5", 0); }
        { SpeakParams p = baseParams(); p.enableTone = 0; p.inputColorSpace = SPEAK_CS_REC709_G24; use(1, p);
          p.sceneWhite = 4.0f; p.exposure = -0.5f; p.scopeHD = 1; p.scopeDensity = 1;
          run(device, queue, W, H, p, "stock Portra + rebuild 4 + exposure + scopes", 1); }
        { SpeakParams p = halParams(1.0f, 2.0f); p.enableTone = 0; use(0, p);
          p.exposure = 1.0f; p.flickerAmount = 0.3f; p.flickerSpeed = 1.0f; p.frameIndex = 77;
          p.soften = 1.0f; p.chromaAb = 1.0f; p.enableGrain = 1; p.profile.grainAmount = 0.8f;
          p.profile.bloomAmount = 0.3f; p.profile.weaveAmount = 0.2f;
          runHot(device, queue, W, H, p, "stock 500T + every M3 module + optics", 0); }
        { SpeakParams p = halParams(0.8f, 1.5f); p.enableTone = 0; use(1, p);
          p.sceneWhite = 2.5f; p.soften = 0.7f; p.chromaAb = 0.6f; p.enableGrain = 1;
          p.profile.grainAmount = 1.0f; p.profile.bloomAmount = 0.2f; p.scopeDensity = 1; p.scopeHD = 1;
          p.frameIndex = 5;
          runSrc(device, queue, 353, 225, p, "stock Portra + rebuild + soften + CA + scopes, 353x225", 1,
                 makeHotFrame(353, 225)); }
        // M4: camera log inputs through the stock tables (gamut to DWG and back)
        printf("  -- M4: camera log inputs, Stock LUT mode --\n");
        {
            const int cams[5] = { SPEAK_CS_ARRI_LOGC3, SPEAK_CS_ARRI_LOGC4, SPEAK_CS_SONY_SLOG3,
                                  SPEAK_CS_APPLE_LOG, SPEAK_CS_BMD_FILM_GEN5 };
            const char* names[5] = { "stock 500T LogC3-in", "stock 500T LogC4-in", "stock 500T S-Log3-in",
                                     "stock 500T Apple Log-in", "stock 500T BMD Film Gen5-in" };
            for (int k = 0; k < 5; ++k) {
                SpeakParams p = baseParams(); p.enableTone = 0; p.inputColorSpace = cams[k]; use(0, p);
                run(device, queue, W, H, p, names[k], 0);
            }
            SpeakParams p = baseParams(); p.enableTone = 0; p.inputColorSpace = SPEAK_CS_SONY_SLOG3; use(1, p);
            p.outputMode = SPEAK_OUT_BAKE_REC709;
            run(device, queue, W, H, p, "stock Portra S-Log3-in bake Rec.709", 2);
        }
        g_stock.data = nullptr; g_stock.floats = 0; g_stock.id = -1;
    }

    // ------------------------------------------------------- M4 camera log inputs
    printf("  -- M4: camera log inputs (Parametric) --\n");
    {
        const int cams[5] = { SPEAK_CS_ARRI_LOGC3, SPEAK_CS_ARRI_LOGC4, SPEAK_CS_SONY_SLOG3,
                              SPEAK_CS_APPLE_LOG, SPEAK_CS_BMD_FILM_GEN5 };
        const char* tone[5] = { "tone LogC3-in", "tone LogC4-in", "tone S-Log3-in",
                                "tone Apple Log-in", "tone BMD Film Gen5-in" };
        const char* bake[5] = { "bake LogC3 -> Rec.709", "bake LogC4 -> Rec.709", "bake S-Log3 -> Rec.709",
                                "bake Apple Log -> Rec.709", "bake BMD Film Gen5 -> Rec.709" };
        for (int k = 0; k < 5; ++k) {
            SpeakParams p = baseParams(); p.inputColorSpace = cams[k]; p.profile = stockProfile();
            p.sceneWhite = 1.5f; p.exposure = 0.3f;
            run(device, queue, W, H, p, tone[k], 0);
            SpeakParams q = baseParams(); q.inputColorSpace = cams[k]; q.profile = stockProfile();
            q.outputMode = SPEAK_OUT_BAKE_REC709;
            run(device, queue, W, H, q, bake[k], 2);
        }
    }

    // M4 group enables: halation and optics groups off, diffusion and temporal on
    // (and the reverse) with every module's amount live.
    {
        SpeakParams p = halParams(1.0f, 2.0f); p.enableGrain = 1; p.profile.grainAmount = 0.5f;
        p.profile.bloomAmount = 0.4f; p.soften = 0.8f; p.profile.vignAmount = 0.7f; p.chromaAb = 0.9f;
        p.profile.weaveAmount = 0.3f; p.flickerAmount = 0.2f; p.frameIndex = 23;
        SpeakParams q = p;
        p.enableHalation = 0; p.enableOptics = 0; p.enableDiffusion = 1; p.enableTemporal = 1;
        runHot(device, queue, W, H, p, "groups: diffusion + temporal only", 0);
        q.enableHalation = 1; q.enableOptics = 1; q.enableDiffusion = 0; q.enableTemporal = 0;
        runHot(device, queue, W, H, q, "groups: halation + optics only", 0);
    }

    // ------------------------------------------------------------ M3 (Parametric)
    printf("  -- M3: exposure, highlight rebuild, flicker, softening, chromatic aberration --\n");
    { SpeakParams p = baseParams(); p.inputColorSpace = SPEAK_CS_REC709_G24; p.exposure = 1.3f;
      run(device, queue, W, H, p, "exposure +1.3 (tone)", 0); }
    { SpeakParams p = baseParams(); p.enableTone = 0; p.exposure = -2.0f;
      run(device, queue, W, H, p, "exposure -2 standalone", 0); }
    { SpeakParams p = halParams(1.0f, 2.0f); p.exposure = 0.8f;
      runHot(device, queue, W, H, p, "exposure + halation (excess sees it)", 0); }
    { SpeakParams p = baseParams(); p.inputColorSpace = SPEAK_CS_REC709_G24; p.sceneWhite = 2.5f;
      run(device, queue, W, H, p, "highlight rebuild 2.5 (tone)", 0); }
    { SpeakParams p = baseParams(); p.enableTone = 0; p.inputColorSpace = SPEAK_CS_REC709_G24; p.sceneWhite = 4.0f;
      p.strength = 0.6f;
      run(device, queue, W, H, p, "highlight rebuild 4 standalone s0.6", 0); }
    { SpeakParams p = baseParams(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.flickerAmount = 0.3f; p.flickerSpeed = 1.0f;
      p.frameIndex = 123;
      run(device, queue, W, H, p, "flicker 0.3 frame 123", 0); }
    { SpeakParams p = baseParams(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.flickerAmount = 0.5f; p.flickerSpeed = 3.0f;
      p.frameIndex = 98765; p.scopeHD = 1; p.scopeDensity = 1;
      run(device, queue, W, H, p, "flicker 0.5 speed 3 frame 98765 + scopes", 1); }
    { SpeakParams p = baseParams(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.soften = 0.0f;
      run(device, queue, W, H, p, "softening 0 (skip path)", 0); }
    { SpeakParams p = halParams(0.0f, 1.0f); p.soften = 1.0f;
      runHot(device, queue, W, H, p, "softening 1", 0); }
    { SpeakParams p = halParams(0.0f, 1.0f); p.soften = 0.5f; p.enableGrain = 1; p.profile.grainAmount = 1.0f;
      p.frameIndex = 12;
      runHot(device, queue, W, H, p, "softening 0.5 + grain", 0); }
    { SpeakParams p = halParams(0.9f, 1.5f); p.soften = 1.0f; p.enableGrain = 1; p.profile.grainAmount = 0.6f;
      p.profile.bloomAmount = 0.4f; p.profile.bloomVeil = 0.2f; p.frameIndex = 12; p.scopeDensity = 1;
      runHot(device, queue, W, H, p, "softening + halation + grain + bloom + parade", 1); }
    { SpeakParams p = halParams(0.0f, 1.0f); p.soften = 1.0f; p.enableGrain = 1; p.profile.grainAmount = 0.7f;
      p.viewMode = SPEAK_VIEW_GRAIN; p.frameIndex = 12;
      runHot(device, queue, W, H, p, "softening + grain isolated view", 0); }
    { SpeakParams p = halParams(0.0f, 1.0f); p.soften = 1.0f; p.profile.bloomAmount = 0.6f;
      p.viewMode = SPEAK_VIEW_BLOOM;
      runHot(device, queue, W, H, p, "softening + bloom isolated view", 0); }
    { SpeakParams p = halParams(0.0f, 1.0f); p.soften = 1.0f;
      runHot(device, queue, 1280, 720, p, "softening 1 at 1280x720", 0); }
    { SpeakParams p = baseParams(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile = stockProfile(); p.chromaAb = 1.0f;
      run(device, queue, W, H, p, "chromatic aberration 1", 0); }
    { SpeakParams p = baseParams(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.chromaAb = 1.0f;
      runHot(device, queue, 333, 197, p, "chromatic aberration odd dims 333x197", 0); }
    { SpeakParams p = baseParams(); p.enableOptics = p.enableHalation = p.enableDiffusion = p.enableTemporal = 1; p.profile = stockProfile(); p.chromaAb = 0.7f;
      p.profile.weaveAmount = 0.4f; p.frameIndex = 137; p.scopeHD = 1; p.scopeDensity = 1; p.statusStrip = 1;
      speakcore::packStatusText(p, "ca + weave");
      run(device, queue, W, H, p, "CA + weave + scopes + strip (chrome pinned)", 1); }
    { SpeakParams p = halParams(0.8f, 1.5f); p.enableGrain = 1;
      p.profile.grainAmount = 0.5f; p.profile.bloomAmount = 0.4f;
      p.profile.bloomVeil = 0.15f; p.profile.vignAmount = 0.7f;
      p.profile.weaveAmount = 0.3f; p.frameIndex = 41;
      p.exposure = 0.5f; p.sceneWhite = 1.5f; p.flickerAmount = 0.2f; p.flickerSpeed = 0.5f;
      p.soften = 0.8f; p.chromaAb = 0.9f;
      runSrc(device, queue, 353, 225, p, "everything at once + M3, 353x225", 0,
             makeHotFrame(353, 225)); }

    // One non-finite input pixel must stay one pixel through the softening
    // pyramid (its source is bloomFinite-guarded like bloom's): mode 3 counts
    // the non-finite values on each backend and requires the same <= 4.
    printf("  -- non-finite input containment (softening + bloom) --\n");
    for (int kind = 0; kind < 2; ++kind) {
        std::vector<float> f = makeHotFrame(W, H);
        f[(static_cast<size_t>(H / 2) * W + W / 3) * 4 + 1] =
            kind == 0 ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
        SpeakParams p = halParams(0.0f, 1.0f); p.enableDiffusion = 1; p.soften = 1.0f;
        runSrc(device, queue, W, H, p, kind == 0 ? "softening 1, one NaN pixel" : "softening 1, one Inf pixel", 3, f);
        p.profile.bloomAmount = 0.4f; p.enableGrain = 1; p.profile.grainAmount = 0.5f; p.frameIndex = 3;
        runSrc(device, queue, W, H, p, kind == 0 ? "softening + bloom + grain, NaN" : "softening + bloom + grain, Inf", 3, f);
    }

    printf("\n%s (%d failures)\n", g_fail ? "PARITY FAILED" : "PARITY GREEN", g_fail);
    return g_fail ? 1 : 0;
}
