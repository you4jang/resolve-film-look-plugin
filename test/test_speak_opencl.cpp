// Speak GPU parity test (OpenCL) — runs the REAL RunOpenCLSpeak entry point
// against the CPU reference (speak_core.h). OpenCL is Resolve's render path on
// AMD/Intel/NVIDIA and the primary Windows/Linux path, so this gives a THIRD
// verified backend (CPU + Metal + OpenCL).
//
// Build (macOS): c++ -O2 -std=c++14 -I../plugin test_speak_opencl.cpp \
//     ../plugin/SpeakOpenCLKernel.cpp -framework OpenCL -o test_speak_opencl

#ifdef __APPLE__
#include <OpenCL/cl.h>
#else
#include <CL/cl.h>
#endif

#include <cstdio>
#include <cmath>
#include <limits>
#include <vector>

#include "SpeakParams.h"
#include "speak_core.h"
#include "speak_stock.h"

extern void RunOpenCLSpeak(void* p_CmdQ, int p_Width, int p_Height,
                           const SpeakParams& p_Params, const float* p_Src, float* p_Dst,
                           const SpeakStockTables* p_Stock);

// The stock tables the current case renders with (Stock LUT mode cases only).
static SpeakStockTables g_stock = { nullptr, 0, -1 };

static int g_fail = 0;

static std::vector<float> makeFrame(int W, int H)
{
    std::vector<float> f(static_cast<size_t>(W) * H * 4);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = (static_cast<size_t>(y) * W + x) * 4;
            const float u = static_cast<float>(x) / (W - 1);
            const float v = static_cast<float>(y) / (H - 1);
            f[i + 0] = 0.02f + 1.15f * u * u;
            f[i + 1] = 0.05f + 0.9f * v;
            f[i + 2] = 0.03f + 0.8f * (0.5f * u + 0.5f * (1.0f - v));
            f[i + 3] = 0.25f + 0.5f * u;
        }
    return f;
}

static SpeakParams baseParams()
{
    SpeakParams p = {};
    p.inputColorSpace = SPEAK_CS_DWG_INTERMEDIATE;
    p.outputMode = SPEAK_OUT_WORKING;
    p.enableTone = 1; p.strength = 1.0f; p.viewMode = SPEAK_VIEW_RESULT;
    p.profile = speakcore::neutralProfile();
    return p;
}
static SpeakProfile stockProfile()
{
    SpeakProfile p = speakcore::neutralProfile();
    p.negGamma[0] = 0.66f; p.negGamma[2] = 0.58f; p.prnGamma[1] = 2.8f;
    p.negSpeed[2] = -1.35f; p.printerLights[0] = 2.5f; p.printerLights[2] = -1.5f;
    p.printerMaster = 0.8f;
    return p;
}
// Softening on: the blur pyramid is live, so the extra passes and the
// size-dependent arena/softening buffers all get exercised.
static SpeakParams softParams(float soften = 1.0f)
{
    SpeakParams p = baseParams();
    p.inputColorSpace = SPEAK_CS_LINEAR;   // scene-linear in: the disc is a real highlight
    p.profile = stockProfile();
    p.enableDiffusion = 1;
    p.soften = soften;
    return p;
}

static cl_context g_ctx; static cl_command_queue g_q; static cl_device_id g_dev;

// Apple's DEPRECATED OpenCL runtime miscompiles global int32 atomics: a minimal
// 1000-work-item atomic_inc over 4 bins returns ~1.7e9 in every bin instead of
// 250, even though the device advertises cl_khr_global_int32_base_atomics (plain
// __global writes on the same buffer are fine). The scope's measurement pass
// bins the frame with atomics, so on such a device its result is meaningless.
//
// We probe for it and SKIP the stats-dependent cases loudly rather than silently
// passing them or reporting a false parity failure — the kernel source is
// correct and IS verified here on CPU + Metal, and OpenCL's real targets
// (NVIDIA/AMD/Intel on Windows/Linux) have working atomics. macOS production
// renders via Metal, so no shipping path depends on this.
// (This very likely also explains Hush's long-standing ~2e-3 Apple-OpenCL
// divergence — its noise estimator accumulates histograms with atomics too.)
static bool atomicsWork()
{
    static const char* K =
        "__kernel void probe(volatile __global uint* s){ atomic_inc(&s[get_global_id(0) % 4]); }\n";
    cl_int e;
    cl_program pr = clCreateProgramWithSource(g_ctx, 1, &K, NULL, &e);
    if (clBuildProgram(pr, 1, &g_dev, NULL, NULL, NULL) != CL_SUCCESS) return false;
    cl_kernel k = clCreateKernel(pr, "probe", &e);
    cl_mem b = clCreateBuffer(g_ctx, CL_MEM_READ_WRITE, 16, NULL, &e);
    cl_uint z = 0, out[4] = { 0, 0, 0, 0 };
    clEnqueueFillBuffer(g_q, b, &z, sizeof(cl_uint), 0, 16, 0, NULL, NULL);
    clSetKernelArg(k, 0, sizeof(cl_mem), &b);
    size_t g = 1000;
    clEnqueueNDRangeKernel(g_q, k, 1, NULL, &g, NULL, 0, NULL, NULL);
    clFinish(g_q);
    clEnqueueReadBuffer(g_q, b, CL_TRUE, 0, 16, out, 0, NULL, NULL);
    clReleaseMemObject(b); clReleaseKernel(k); clReleaseProgram(pr);
    return (out[0] + out[1] + out[2] + out[3]) == 1000u;
}

// A frame with a REAL HIGHLIGHT (mirrors test_speak_metal.mm): a hot disc plus a
// saturated blue lamp on a dim field. The smooth gradient in makeFrame barely
// exercises a scatter pyramid — no sharp highlight edge to reveal a wrong
// octave, no saturated source to reveal a per-channel scatter error.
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
            else if (db <= brad) { f[i + 0] = 0.02f; f[i + 1] = 0.05f; f[i + 2] = 6.0f; }
            else                 { f[i + 0] = 0.05f + 0.20f * (static_cast<float>(x) / (W - 1));
                                   f[i + 1] = 0.07f;
                                   f[i + 2] = 0.12f + 0.10f * (static_cast<float>(y) / (H - 1)); }
            f[i + 3] = 1.0f;
        }
    return f;
}

static void runSrc(int W, int H, const SpeakParams& p, const char* label, int mode,
                   const std::vector<float>& src)
{
    const size_t n = static_cast<size_t>(W) * H * 4;
    const size_t bytes = n * sizeof(float);

    std::vector<float> cpu(n);
    speakcore::speakFrame(src.data(), W, H, p, cpu.data(), g_stock.data);

    cl_int err;
    cl_mem srcBuf = clCreateBuffer(g_ctx, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, bytes,
                                   const_cast<float*>(src.data()), &err);
    cl_mem dstBuf = clCreateBuffer(g_ctx, CL_MEM_WRITE_ONLY, bytes, NULL, &err);

    RunOpenCLSpeak((void*)g_q, W, H, p, (const float*)srcBuf, (float*)dstBuf, &g_stock);
    clFinish(g_q);

    std::vector<float> gpu(n);
    clEnqueueReadBuffer(g_q, dstBuf, CL_TRUE, 0, bytes, gpu.data(), 0, NULL, NULL);

    double maxd = 0.0, sumd = 0.0; size_t nOver = 0, badCpu = 0, badGpu = 0;
    for (size_t i = 0; i < n; ++i) {
        // mode 3 (a deliberately non-finite input pixel): non-finite values are
        // counted per backend instead of compared, finite ones strictly
        if (mode == 3 && (!std::isfinite(cpu[i]) || !std::isfinite(gpu[i]))) {
            badCpu += !std::isfinite(cpu[i]); badGpu += !std::isfinite(gpu[i]); continue;
        }
        const double d = std::fabs(static_cast<double>(gpu[i]) - cpu[i]);
        if (d > maxd) maxd = d; sumd += d; if (d > 5e-3) nOver++;
    }
    const double meand = sumd / n;
    bool pass;
    if (mode == 3)      pass = (maxd < 5e-3) && (meand < 1e-4) && (badGpu == badCpu) && (badCpu <= 4);
    else if (mode == 1) pass = (meand < 5e-5) && (nOver <= 400);                 // scope: hudOK
    else if (mode == 2) pass = (meand < 1e-5) && (nOver <= 64) && (maxd < 0.30); // bake gamut-edge boundary flips
    else                pass = (maxd < 5e-3) && (meand < 1e-4);                  // strict
    printf("  [%s] %-30s max %.2e  mean %.2e  over %zu\n", pass ? "PASS" : "FAIL", label, maxd, meand, nOver);
    if (!pass) g_fail++;
    clReleaseMemObject(srcBuf); clReleaseMemObject(dstBuf);
}

static void run(int W, int H, const SpeakParams& p, const char* label, int mode)
{
    runSrc(W, H, p, label, mode, makeFrame(W, H));
}
static void runHot(int W, int H, const SpeakParams& p, const char* label, int mode)
{
    runSrc(W, H, p, label, mode, makeHotFrame(W, H));
}

int main()
{
    printf("=== Speak OpenCL parity ===\n");
    cl_platform_id plat; if (clGetPlatformIDs(1, &plat, NULL) != CL_SUCCESS) { printf("no platform\n"); return 0; }
    cl_device_id dev;
    if (clGetDeviceIDs(plat, CL_DEVICE_TYPE_GPU, 1, &dev, NULL) != CL_SUCCESS &&
        clGetDeviceIDs(plat, CL_DEVICE_TYPE_ALL, 1, &dev, NULL) != CL_SUCCESS) { printf("no device\n"); return 0; }
    cl_int err;
    g_dev = dev;
    g_ctx = clCreateContext(NULL, 1, &dev, NULL, NULL, &err);
    g_q = clCreateCommandQueue(g_ctx, dev, 0, &err);
    const bool atomicsOK = atomicsWork();
    if (!atomicsOK) {
        char nm[128] = { 0 };
        clGetDeviceInfo(dev, CL_DEVICE_NAME, sizeof(nm) - 1, nm, NULL);
        printf("  NOTE: this device's OpenCL global int32 atomics are BROKEN (%s).\n"
               "        The scope's measurement pass depends on them, so stats-dependent\n"
               "        cases are SKIPPED here. The kernel is verified on CPU + Metal;\n"
               "        OpenCL's real targets (Win/Linux NVIDIA/AMD/Intel) are unaffected.\n", nm);
    }
    const int W = 640, H = 480;

    { SpeakParams p = baseParams(); p.strength = 0.0f; run(W, H, p, "identity (strength 0)", 0); }
    { SpeakParams p = baseParams(); run(W, H, p, "tone neutral s1.0", 0); }
    { SpeakParams p = baseParams(); p.profile = stockProfile(); p.strength = 0.7f; run(W, H, p, "stock + printerLights s0.7", 0); }
    { SpeakParams p = baseParams(); p.inputColorSpace = SPEAK_CS_REC709_G24; p.profile = stockProfile(); run(W, H, p, "stock Rec709-in s1.0", 0); }
    { SpeakParams p = baseParams(); p.viewMode = SPEAK_VIEW_SPLIT; p.profile = stockProfile(); run(W, H, p, "split view s1.0", 0); }
    { SpeakParams p = baseParams(); p.outputMode = SPEAK_OUT_BAKE_REC709; p.profile = stockProfile(); run(W, H, p, "bake Rec.709 s1.0", 2); }
    { SpeakParams p = baseParams(); p.outputMode = SPEAK_OUT_BAKE_REC709; p.strength = 0.0f; run(W, H, p, "bake Rec.709 CST-only", 2); }
    { SpeakParams p = baseParams(); p.outputMode = SPEAK_OUT_BAKE_REC709; p.viewMode = SPEAK_VIEW_SPLIT; p.profile = stockProfile(); run(W, H, p, "bake + split view", 2); }
    { SpeakParams p = baseParams(); p.strength = 0.0f; p.enableDye = 1;
      p.profile.subSat[0] = p.profile.subSat[1] = p.profile.subSat[2] = 0.55f;
      speakcore::setDyeCoupler(p.profile, 1.0f);
      p.profile.subSatKnee[0] = p.profile.subSatKnee[1] = p.profile.subSatKnee[2] = 2.2f;
      run(W, H, p, "subtractive color standalone", 0); }
    { SpeakParams p = baseParams(); p.profile = stockProfile(); p.enableDye = 1;
      p.profile.subSat[0] = p.profile.subSat[1] = p.profile.subSat[2] = 0.8f;
      speakcore::setDyeCoupler(p.profile, 0.7f);
      p.profile.subSatKnee[0] = p.profile.subSatKnee[1] = p.profile.subSatKnee[2] = 2.2f;
      run(W, H, p, "tone + subtractive color", 0); }
    // ---- softening: the blur pyramid (atomics-free, so it runs everywhere) ----
    { SpeakParams p = softParams(0.0f); runHot(W, H, p, "softening 0 (skip path)", 0); }
    { SpeakParams p = softParams(); runHot(W, H, p, "softening 1", 0); }
    { SpeakParams p = softParams(); p.enableDye = 1; p.enableSplit = 1;
      p.profile.subSat[0] = p.profile.subSat[1] = p.profile.subSat[2] = 0.6f;
      speakcore::setDyeCoupler(p.profile, 0.8f);
      p.profile.subSatKnee[0] = p.profile.subSatKnee[1] = p.profile.subSatKnee[2] = 2.2f;
      p.profile.splitShadow[2] = -0.09f; p.profile.splitHigh[0] = -0.07f;
      runHot(W, H, p, "softening + full stack", 0); }
    { SpeakParams p = softParams(); runHot(333, 197, p, "softening odd dims 333x197", 0); }
    // SIZE CHANGES on ONE queue: the realloc path.
    { SpeakParams p = softParams();
      runHot(320, 240,  p, "softening size 320x240", 0);
      runHot(1280, 720, p, "softening size 1280x720", 0);
      runHot(320, 240,  p, "softening size back to 320x240", 0);
      runHot(960, 540,  p, "softening size 960x540", 0); }
    { SpeakParams p = softParams(0.7f); p.statusStrip = 1;
      speakcore::packStatusText(p, "film tone \x02 softening");
      run(W, H, p, "softening + status strip", 0); }
    if (atomicsOK) {
        { SpeakParams p = baseParams(); p.scopeHD = 1; p.strength = 0.6f; p.profile = stockProfile(); runHot(W, H, p, "scope H&D on s0.6", 1); }
        // The parade must measure the SOFTENED result.
        { SpeakParams p = softParams(); p.scopeDensity = 1; runHot(W, H, p, "density scope + softening", 1); }
        { SpeakParams p = baseParams(); p.scopeDensity = 1; p.strength = 0.7f; p.profile = stockProfile(); runHot(W, H, p, "density scope on", 1); }
        { SpeakParams p = baseParams(); p.scopeHD = 1; p.scopeDensity = 1; p.strength = 0.7f; p.profile = stockProfile(); runHot(W, H, p, "both scopes on", 1); }
        // W and H both == 1 (mod 32): the stats dispatch needs ceil(W/2) sample
        // threads; floor(W/2) falls one sample column short at these sizes.
        { SpeakParams p = softParams(); p.scopeDensity = 1; p.scopeHD = 1;
          runHot(353, 225, p, "scopes at 353x225 (W,H = 1 mod 32)", 1); }
    } else {
        printf("  [SKIP] scope H&D / density / both    (device's OpenCL atomics are broken)\n");
    }

    // ------------------------------------------------- Stock LUT mode (M2)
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
                printf("  [FAIL] load %s: %s\n", ids[k], err.c_str()); g_fail++;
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
          run(W, H, p, "stock 500T Rec709-in", 0); }
        { SpeakParams p = baseParams(); p.enableTone = 0; use(1, p);
          run(W, H, p, "stock Portra 400 DWG/DI-in", 0); }
        { SpeakParams p = baseParams(); p.enableTone = 0; use(0, p); p.stockPush = 1.0f;
          run(W, H, p, "stock 500T push +1", 0); }
        { SpeakParams p = baseParams(); p.enableTone = 0; use(1, p); p.stockPush = -1.3f;
          p.profile.printerLights[0] = 4.0f; p.profile.printerLights[2] = -3.0f; p.profile.printerMaster = 1.5f;
          run(W, H, p, "stock Portra 400 pull -1.3 + printer lights", 0); }
        { SpeakParams p = baseParams(); p.enableTone = 0; p.inputColorSpace = SPEAK_CS_ACESCCT; use(2, p);
          p.strength = 0.6f;
          run(W, H, p, "stock E100 ACEScct-in s0.6", 0); }
        { SpeakParams p = baseParams(); p.enableTone = 0; use(3, p); p.stockPush = 0.5f; p.profile.printerMaster = -2.0f;
          run(W, H, p, "stock Tri-X push 0.5 master -2", 0); }
        { SpeakParams p = softParams(); p.enableTone = 0; p.profile = speakcore::neutralProfile(); use(0, p);
          runHot(W, H, p, "stock 500T + softening (no Film Tone)", 0); }
        { SpeakParams p = softParams(0.8f); p.enableTone = 0; p.profile = speakcore::neutralProfile(); use(1, p);
          p.enableDye = 1; p.enableSplit = 1;
          p.profile.subSat[0] = p.profile.subSat[1] = p.profile.subSat[2] = 0.4f;
          p.profile.splitShadow[2] = -0.05f;
          runHot(W, H, p, "stock Portra + softening + dye + split", 0); }
        if (atomicsOK) {
            SpeakParams p = baseParams(); p.enableTone = 0; use(0, p); p.scopeHD = 1; p.scopeDensity = 1;
            run(W, H, p, "stock 500T + scopes", 1);
        } else {
            printf("  [SKIP] stock 500T + scopes   (device's OpenCL atomics are broken)\n");
        }
        { SpeakParams p = baseParams(); p.enableTone = 0; p.outputMode = SPEAK_OUT_BAKE_REC709; use(1, p);
          run(W, H, p, "stock Portra bake Rec.709", 2); }

        // M3 in Stock LUT mode
        printf("  -- M3 in stock LUT mode --\n");
        { SpeakParams p = baseParams(); p.enableTone = 0; p.inputColorSpace = SPEAK_CS_REC709_G24; use(0, p);
          p.exposure = 0.7f;
          run(W, H, p, "stock 500T + exposure +0.7", 0); }
        { SpeakParams p = baseParams(); p.enableTone = 0; p.inputColorSpace = SPEAK_CS_REC709_G24; use(0, p);
          p.sceneWhite = 2.5f;
          run(W, H, p, "stock 500T + highlight rebuild 2.5", 0); }
        if (atomicsOK) {
            SpeakParams p = baseParams(); p.enableTone = 0; p.inputColorSpace = SPEAK_CS_REC709_G24; use(1, p);
            p.sceneWhite = 4.0f; p.exposure = -0.5f; p.scopeHD = 1; p.scopeDensity = 1;
            run(W, H, p, "stock Portra + rebuild 4 + exposure + scopes", 1);
        } else {
            printf("  [SKIP] stock Portra + rebuild 4 + exposure + scopes   (device's OpenCL atomics are broken)\n");
        }
        { SpeakParams p = softParams(); p.enableTone = 0; use(0, p); p.exposure = 1.0f;
          runHot(W, H, p, "stock 500T + exposure + softening", 0); }
        { SpeakParams p = softParams(0.7f); p.enableTone = 0; use(1, p); p.sceneWhite = 2.5f;
          runHot(353, 225, p, "stock Portra + rebuild + soften, 353x225", 0); }
        // M4: camera log inputs through the stock tables (gamut to DWG and back)
        printf("  -- M4: camera log inputs, Stock LUT mode --\n");
        {
            const int cams[5] = { SPEAK_CS_ARRI_LOGC3, SPEAK_CS_ARRI_LOGC4, SPEAK_CS_SONY_SLOG3,
                                  SPEAK_CS_APPLE_LOG, SPEAK_CS_BMD_FILM_GEN5 };
            const char* names[5] = { "stock 500T LogC3-in", "stock 500T LogC4-in", "stock 500T S-Log3-in",
                                     "stock 500T Apple Log-in", "stock 500T BMD Film Gen5-in" };
            for (int k = 0; k < 5; ++k) {
                SpeakParams p = baseParams(); p.enableTone = 0; p.inputColorSpace = cams[k]; use(0, p);
                run(W, H, p, names[k], 0);
            }
            SpeakParams p = baseParams(); p.enableTone = 0; p.inputColorSpace = SPEAK_CS_SONY_SLOG3; use(1, p);
            p.outputMode = SPEAK_OUT_BAKE_REC709;
            run(W, H, p, "stock Portra S-Log3-in bake Rec.709", 2);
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
            run(W, H, p, tone[k], 0);
            SpeakParams q = baseParams(); q.inputColorSpace = cams[k]; q.profile = stockProfile();
            q.outputMode = SPEAK_OUT_BAKE_REC709;
            run(W, H, q, bake[k], 2);
        }
    }

    // ------------------------------------------------------------ M3 (Parametric)
    printf("  -- M3: exposure, highlight rebuild, softening --\n");
    { SpeakParams p = baseParams(); p.inputColorSpace = SPEAK_CS_REC709_G24; p.exposure = 1.3f;
      run(W, H, p, "exposure +1.3 (tone)", 0); }
    { SpeakParams p = baseParams(); p.enableTone = 0; p.exposure = -2.0f;
      run(W, H, p, "exposure -2 standalone", 0); }
    { SpeakParams p = softParams(); p.exposure = 0.8f;
      runHot(W, H, p, "exposure + softening", 0); }
    { SpeakParams p = baseParams(); p.inputColorSpace = SPEAK_CS_REC709_G24; p.sceneWhite = 2.5f;
      run(W, H, p, "highlight rebuild 2.5 (tone)", 0); }
    { SpeakParams p = baseParams(); p.enableTone = 0; p.inputColorSpace = SPEAK_CS_REC709_G24; p.sceneWhite = 4.0f;
      p.strength = 0.6f;
      run(W, H, p, "highlight rebuild 4 standalone s0.6", 0); }
    { SpeakParams p = softParams(); p.enableDiffusion = 0;
      runHot(W, H, p, "softening amount set, group off", 0); }
    { SpeakParams p = softParams();
      runHot(1280, 720, p, "softening 1 at 1280x720", 0); }
    { SpeakParams p = softParams(0.8f); p.exposure = 0.5f; p.sceneWhite = 1.5f;
      p.enableDye = 1; p.enableSplit = 1;
      p.profile.subSat[0] = p.profile.subSat[1] = p.profile.subSat[2] = 0.5f;
      p.profile.splitShadow[2] = -0.06f;
      runHot(353, 225, p, "everything at once, 353x225", 0); }

    // One non-finite input pixel must stay one pixel through the softening
    // pyramid (its source is bloomFinite-guarded): mode 3 counts the
    // non-finite values on each backend and requires the same <= 4.
    printf("  -- non-finite input containment (softening) --\n");
    for (int kind = 0; kind < 2; ++kind) {
        std::vector<float> f = makeHotFrame(W, H);
        f[(static_cast<size_t>(H / 2) * W + W / 3) * 4 + 1] =
            kind == 0 ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
        SpeakParams p = softParams();
        runSrc(W, H, p, kind == 0 ? "softening 1, one NaN pixel" : "softening 1, one Inf pixel", 3, f);
    }

    printf("\n%s (%d failures)\n", g_fail ? "PARITY FAILED" : "PARITY GREEN", g_fail);
    return g_fail ? 1 : 0;
}
