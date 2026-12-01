// Speak — OpenCL implementation of the film-reconstruction pipeline.
// Line-by-line port of plugin/speak_core.h; keep the two in sync. This is the
// render path Resolve uses on NVIDIA/AMD/Intel, and the primary path on
// Windows/Linux.

#ifdef _WIN64
#include <Windows.h>
#else
#include <pthread.h>
#endif

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>

#ifdef __APPLE__
#include <OpenCL/cl.h>
#else
#include <CL/cl.h>
#endif

#include "SpeakParams.h"

static const char* kSpeakKernelSource = R"CLC(

typedef struct SpeakProfile
{
    float negDmin[3];   float negDmax[3];   float negGamma[3];
    float negToe[3];    float negShoulder[3]; float negSpeed[3];
    float printerLights[3]; float printerMaster;
    float prnDmin[3];   float prnDmax[3];   float prnGamma[3];
    float prnToe[3];    float prnShoulder[3]; float prnSpeed[3];
    float dyeCouple[9]; float subSat[3];    float subSatKnee[3];
    float splitShadow[3]; float splitHigh[3]; float splitPivot; float splitBalance;
    float systemGamma;  int residualLUT;    int profileVersion; int _pad0;
} SpeakProfile;

typedef struct SpeakParams
{
    int inputColorSpace; int outputMode; float strength; int viewMode;
    int enableTone; int enableDye; int enableSplit;
    int scopeHD; int scopeDensity; int scopeVector;
    int statusStrip; int statusText[28];
    SpeakProfile profile;
    int stockMode; int stockLutSize; int stockPrintSize; float stockPush;
    float stockNegBias; float stockPrintLo; float stockPrintInv;
    float exposure; float sceneWhite; float soften; int enableDiffusion;
} SpeakParams;

#define kLog10_2 0.301029996f
#define k18Gray  0.18f
#define kPrinterPt 0.025f
#define kLinTiny 1e-8f
#define kKneeMin 0.05f
#define kDI_A 0.0075f
#define kDI_B 7.0f
#define kDI_C 0.07329248f
#define kDI_M 10.44426855f
#define kDI_LIN_CUT 0.00262409f
#define kDI_LOG_CUT 0.02740668f

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline float pow10f(float x) { return exp2(x * 3.32192809f); }

inline float softplusf(float z)
{
    float az = z < 0.0f ? -z : z;
    return (z > 0.0f ? z : 0.0f) + log(1.0f + exp(-az));
}

inline float diDecode(float v)
{
    return (v <= kDI_LOG_CUT) ? (v / kDI_M) : (exp2(v / kDI_C - kDI_B) - kDI_A);
}
inline float diEncode(float L)
{
    return (L <= kDI_LIN_CUT) ? (L * kDI_M) : ((log2(L + kDI_A) + kDI_B) * kDI_C);
}
inline float acesCctDecode(float v)
{
    if (v <= 0.155251141552511f) return (v - 0.0729055341958355f) / 10.5402377416545f;
    return exp2(v * 17.52f - 9.72f);
}
inline float acesCctEncode(float L)
{
    if (L <= 0.0078125f) return 10.5402377416545f * L + 0.0729055341958355f;
    return (log2(L) + 9.72f) / 17.52f;
}
/* ---- CAMERA LOG INPUTS (M4) — see speak_core.h "CAMERA LOG INPUTS" ---- */
#define kLC3_CUT 0.010591f
#define kLC3_A 5.555556f
#define kLC3_B 0.052272f
#define kLC3_C 0.247190f
#define kLC3_D 0.385537f
#define kLC3_E 5.367655f
#define kLC3_F 0.092809f
#define kLC4_A 2231.82630907f
#define kLC4_B 0.90713587f
#define kLC4_C 0.09286413f
#define kLC4_S 0.11359721f
#define kLC4_T -0.01805700f
#define kSL3_CUT 0.01125f
#define kSL3_CODE_CUT 0.16736099f
#define kAPL_R0 -0.05641088f
#define kAPL_RT 0.01f
#define kAPL_SIGMA 47.28711236f
#define kAPL_BETA 0.00964052f
#define kAPL_GAMMA 0.08550479f
#define kAPL_DELTA 0.69336945f
#define kAPL_PT 0.20855532f
#define kBMD_A 0.08692876f
#define kBMD_B 0.00549407f
#define kBMD_C 0.53001334f
#define kBMD_D 8.28360593f
#define kBMD_E 0.09246575f
#define kBMD_LIN_CUT 0.005f
#define kBMD_LOG_CUT 0.13388378f

inline float logC3Decode(float v)
{
    if (v > kLC3_E * kLC3_CUT + kLC3_F) return (pow10f((v - kLC3_D) / kLC3_C) - kLC3_B) / kLC3_A;
    return (v - kLC3_F) / kLC3_E;
}
inline float logC3Encode(float L)
{
    if (L > kLC3_CUT) return kLC3_C * log10(kLC3_A * L + kLC3_B) + kLC3_D;
    return kLC3_E * L + kLC3_F;
}
inline float logC4Decode(float v)
{
    if (v >= 0.0f) return (exp2(14.0f * (v - kLC4_C) / kLC4_B + 6.0f) - 64.0f) / kLC4_A;
    return v * kLC4_S + kLC4_T;
}
inline float logC4Encode(float L)
{
    if (L >= kLC4_T) return (log2(kLC4_A * L + 64.0f) - 6.0f) / 14.0f * kLC4_B + kLC4_C;
    return (L - kLC4_T) / kLC4_S;
}
inline float sLog3Decode(float v)
{
    if (v >= kSL3_CODE_CUT) return pow10f((v * 1023.0f - 420.0f) / 261.5f) * 0.19f - 0.01f;
    return (v * 1023.0f - 95.0f) * kSL3_CUT / (171.2102946929f - 95.0f);
}
inline float sLog3Encode(float L)
{
    if (L >= kSL3_CUT) return (420.0f + log10((L + 0.01f) / 0.19f) * 261.5f) / 1023.0f;
    return (L * (171.2102946929f - 95.0f) / kSL3_CUT + 95.0f) / 1023.0f;
}
inline float appleLogDecode(float v)
{
    if (v >= kAPL_PT) return exp2((v - kAPL_DELTA) / kAPL_GAMMA) - kAPL_BETA;
    if (v >= 0.0f) return sqrt(v / kAPL_SIGMA) + kAPL_R0;
    return kAPL_R0;
}
inline float appleLogEncode(float L)
{
    if (L >= kAPL_RT) return kAPL_GAMMA * log2(L + kAPL_BETA) + kAPL_DELTA;
    if (L > kAPL_R0) return kAPL_SIGMA * (L - kAPL_R0) * (L - kAPL_R0);
    return 0.0f;
}
inline float bmdGen5Decode(float v)
{
    if (v < kBMD_LOG_CUT) return (v - kBMD_E) / kBMD_D;
    return exp((v - kBMD_C) / kBMD_A) - kBMD_B;
}
inline float bmdGen5Encode(float L)
{
    if (L < kBMD_LIN_CUT) return kBMD_D * L + kBMD_E;
    return kBMD_A * log(L + kBMD_B) + kBMD_C;
}

__constant float kCamToDWG[45] = {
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
__constant float kDWGtoCam[45] = {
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
__constant float kCamTo709[45] = {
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
__constant float kCamLumaY[15] = {
    0.291954f, 0.823841f, -0.115795f,
    0.254524176f, 0.781477733f, -0.0360019091f,
    0.21507582f, 0.885068502f, -0.100144322f,
    0.262700212f, 0.677998072f, 0.0593017165f,
    0.267989407f, 0.832730879f, -0.100720286f };
inline float decodeToLinear(int cs, float v)
{
    if (cs == 0) return diDecode(v);
    if (cs == 1) return v <= 0.0f ? 0.0f : pow(v, 2.4f);
    if (cs == 3) return acesCctDecode(v);
    if (cs == 5) return logC3Decode(v);        // ARRI LogC3 (EI 800)
    if (cs == 6) return logC4Decode(v);        // ARRI LogC4
    if (cs == 7) return sLog3Decode(v);        // Sony S-Log3
    if (cs == 8) return appleLogDecode(v);     // Apple Log
    if (cs == 9) return bmdGen5Decode(v);      // Blackmagic Film Gen 5
    return v;
}
inline float encodeFromLinear(int cs, float L)
{
    if (cs == 0) return diEncode(L);
    if (cs == 1) return L <= 0.0f ? 0.0f : pow(L, 1.0f / 2.4f);
    if (cs == 3) return acesCctEncode(L);
    if (cs == 5) return logC3Encode(L);
    if (cs == 6) return logC4Encode(L);
    if (cs == 7) return sLog3Encode(L);
    if (cs == 8) return appleLogEncode(L);
    if (cs == 9) return bmdGen5Encode(L);
    return L;
}

/* ---- EXPOSURE STAGE (M3) — Highlight Rebuild, Exposure; see speak_core.h ---- */
#define kRebuildKnee 0.18f
inline bool exposureActive(const SpeakParams* pr)
{
    return (pr->strength > 0.0f)
        && ((pr->exposure != 0.0f) || (pr->sceneWhite > 0.0f));
}
inline float rebuildGain(float d, float P)
{
    float span = 1.0f - kRebuildKnee;
    if (d <= kRebuildKnee) return 1.0f;
    if (d <= 1.0f) {
        float u = (d - kRebuildKnee) / span;
        return 1.0f + (P - 1.0f) * u * u;
    }
    return P + 2.0f * (P - 1.0f) / span * (d - 1.0f);
}
inline float rebuildLevel(int cs, float r, float g, float b)
{
    float Y;
    if (cs == 1)      Y = 0.2126f * r + 0.7152f * g + 0.0722f * b;
    else if (cs == 3) Y = 0.27222872f * r + 0.67408177f * g + 0.05368952f * b;
    else if (cs >= 5) {
        __constant float* yw = kCamLumaY + 3 * (cs - 5);
        Y = yw[0] * r + yw[1] * g + yw[2] * b;
    }
    else              Y = 0.27411851f * r + 0.87363190f * g - 0.14775041f * b;
    float mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    mn = mn < 0.0f ? 0.0f : mn;
    Y = Y < 0.0f ? 0.0f : Y;
    return sqrt(mn * Y);
}
inline void sceneLinear(int cs, float r, float g, float b, const SpeakParams* pr,
                        float* lr, float* lg, float* lb)
{
    float xr = decodeToLinear(cs, r);
    float xg = decodeToLinear(cs, g);
    float xb = decodeToLinear(cs, b);
    if (exposureActive(pr)) {
        float s = clampf(pr->strength, 0.0f, 1.0f);
        if (pr->sceneWhite > 0.0f) {
            float d = rebuildLevel(cs, xr, xg, xb);
            float k = rebuildGain(d, exp2(pr->sceneWhite * s));
            xr *= k; xg *= k; xb *= k;
        }
        float e = exp2(pr->exposure * s);
        xr *= e; xg *= e; xb *= e;
    }
    *lr = xr;
    *lg = xg;
    *lb = xb;
}

__constant float kDWG_to_XYZ[9] = {
    0.70062239f, 0.14877482f, 0.10105872f,
    0.27411851f, 0.87363190f,-0.14775041f,
   -0.09896291f,-0.13789533f, 1.32591599f };
__constant float kXYZ_to_Rec709[9] = {
    3.24045420f,-1.53713850f,-0.49853140f,
   -0.96926600f, 1.87601080f, 0.04155600f,
    0.05564340f,-0.20402590f, 1.05722520f };
inline void mul3(__constant float* m, float r, float g, float b,
                 float* oR, float* oG, float* oB)
{
    *oR = m[0] * r + m[1] * g + m[2] * b;
    *oG = m[3] * r + m[4] * g + m[5] * b;
    *oB = m[6] * r + m[7] * g + m[8] * b;
}
inline void gamutToRec709Lin(int cs, float r, float g, float b,
                             float* oR, float* oG, float* oB)
{
    if (cs == 0 || cs == 2) {
        float X, Y, Z;
        mul3(kDWG_to_XYZ, r, g, b, &X, &Y, &Z);
        mul3(kXYZ_to_Rec709, X, Y, Z, oR, oG, oB);
    } else if (cs >= 5) {
        mul3(kCamTo709 + 9 * (cs - 5), r, g, b, oR, oG, oB);
    } else {
        *oR = r; *oG = g; *oB = b;
    }
}

inline float hdCurve(float logH, float Dmin, float Dmax, float gamma,
                     float toe, float shoulder, float speed)
{
    float t = toe < kKneeMin ? kKneeMin : toe;
    float s = shoulder < kKneeMin ? kKneeMin : shoulder;
    float d1 = Dmin + (gamma / t) * softplusf(t * (logH - speed));
    return Dmax - (1.0f / s) * softplusf(s * (Dmax - d1));
}
inline float chainDensity(float stops, int ch, const SpeakProfile* p)
{
    float logH = stops * kLog10_2;
    float Dneg = hdCurve(logH, p->negDmin[ch], p->negDmax[ch], p->negGamma[ch],
                         p->negToe[ch], p->negShoulder[ch], p->negSpeed[ch]);
    float printerOff = (p->printerMaster + p->printerLights[ch]) * kPrinterPt;
    float logHprn = -Dneg + printerOff;
    return hdCurve(logHprn, p->prnDmin[ch], p->prnDmax[ch], p->prnGamma[ch],
                   p->prnToe[ch], p->prnShoulder[ch], p->prnSpeed[ch]);
}
inline float toneChannel(float lin, int ch, const SpeakProfile* p)
{
    float stops = log2((lin < kLinTiny ? kLinTiny : lin) / k18Gray);
    float Dprn = chainDensity(stops, ch, p);
    float Dref = chainDensity(0.0f, ch, p);
    return k18Gray * pow10f(-(Dprn - Dref));
}

/* ---- Stock LUT mode (M2) — see speak_core.h "STOCK LUT MODE" ---- */
__constant float kStock709toDWG[9] = {
    0.56276746f, 0.32351659f, 0.11371596f,
    0.07775464f, 0.74957735f, 0.17266802f,
    0.06466920f, 0.19199869f, 0.74333211f };
__constant float kStockDWGto709[9] = {
    1.89861490f,-0.79217618f,-0.10643872f,
   -0.16894879f, 1.48897575f,-0.32002697f,
   -0.12153916f,-0.31567585f, 1.43721501f };
__constant float kStockAP1toDWG[9] = {
    0.91467753f, 0.00447906f, 0.08084341f,
    0.03079375f, 0.78450535f, 0.18470090f,
    0.06741276f, 0.08295544f, 0.84963181f };
__constant float kStockDWGtoAP1[9] = {
    1.10091538f, 0.00490402f,-0.10581940f,
   -0.02318102f, 1.30457632f,-0.28139529f,
   -0.08508715f,-0.12776392f, 1.21285107f };

inline bool stockActive(const SpeakParams* pr)
{
    return (pr->stockMode != 0) && (pr->strength > 0.0f);
}
inline void stockToDWG(int cs, float r, float g, float b, float* oR, float* oG, float* oB)
{
    if (cs == 1)      mul3(kStock709toDWG, r, g, b, oR, oG, oB);
    else if (cs == 3) mul3(kStockAP1toDWG, r, g, b, oR, oG, oB);
    else if (cs >= 5) mul3(kCamToDWG + 9 * (cs - 5), r, g, b, oR, oG, oB);
    else { *oR = r; *oG = g; *oB = b; }
}
inline void stockFromDWG(int cs, float r, float g, float b, float* oR, float* oG, float* oB)
{
    if (cs == 1)      mul3(kStockDWGto709, r, g, b, oR, oG, oB);
    else if (cs == 3) mul3(kStockDWGtoAP1, r, g, b, oR, oG, oB);
    else if (cs >= 5) mul3(kDWGtoCam + 9 * (cs - 5), r, g, b, oR, oG, oB);
    else { *oR = r; *oG = g; *oB = b; }
}
inline void stockSlotWeights(float push, float* w)
{
    float a = push < 0.0f ? -push : push;
    float t = (a < 2.0f ? a : 2.0f) * 0.5f;
    float s = t * t * (3.0f - 2.0f * t);
    w[0] = push < 0.0f ? s : 0.0f;
    w[1] = 1.0f - s;
    w[2] = push >= 0.0f ? s : 0.0f;
}
inline void stockTetra(__global const float* t, int n, float cr, float cg, float cb, float* out)
{
    float co[3] = { cr, cg, cb };
    int c[3];
    float f[3];
    for (int k = 0; k < 3; ++k) {
        float v = co[k] > 0.0f ? (co[k] < 1.0f ? co[k] : 1.0f) : 0.0f;
        float p = v * (float)(n - 1);
        int i = (int)p;
        if (i > n - 2) i = n - 2;
        c[k] = i;
        f[k] = p - (float)i;
    }
    int o[3] = { 0, 1, 2 };
    for (int i = 0; i < 2; ++i)
        for (int j = i + 1; j < 3; ++j)
            if (f[o[j]] > f[o[i]]) { int s = o[i]; o[i] = o[j]; o[j] = s; }
    int idx = ((c[2] * n + c[1]) * n + c[0]) * 3;
    float p0 = t[idx + 0], p1 = t[idx + 1], p2 = t[idx + 2];
    out[0] = p0; out[1] = p1; out[2] = p2;
    for (int i = 0; i < 3; ++i) {
        c[o[i]] += 1;
        idx = ((c[2] * n + c[1]) * n + c[0]) * 3;
        float w = f[o[i]];
        float q0 = t[idx + 0], q1 = t[idx + 1], q2 = t[idx + 2];
        out[0] += w * (q0 - p0); out[1] += w * (q1 - p1); out[2] += w * (q2 - p2);
        p0 = q0; p1 = q1; p2 = q2;
    }
}
inline void stockEval(__global const float* lut, const SpeakParams* pr,
                      float r, float g, float b, float* oR, float* oG, float* oB)
{
    int n = pr->stockLutSize;
    int tab = n * n * n * 3;
    float w[3];
    stockSlotWeights(pr->stockPush, w);
    float cr = diEncode(r), cg = diEncode(g), cb = diEncode(b);
    float acc[3] = { 0.0f, 0.0f, 0.0f };
    for (int s = 0; s < 3; ++s) {
        if (w[s] == 0.0f) continue;
        float v[3];
        stockTetra(lut + s * tab, n, cr, cg, cb, v);
        acc[0] += w[s] * v[0]; acc[1] += w[s] * v[1]; acc[2] += w[s] * v[2];
    }
    float q[3];
    for (int c = 0; c < 3; ++c)
        q[c] = (acc[c] + pr->stockNegBias + (pr->profile.printerMaster + pr->profile.printerLights[c]) * kPrinterPt
                - pr->stockPrintLo) * pr->stockPrintInv;
    float d[3];
    stockTetra(lut + 3 * tab, pr->stockPrintSize, q[0], q[1], q[2], d);
    *oR = diDecode(d[0]); *oG = diDecode(d[1]); *oB = diDecode(d[2]);
}
inline void stockLook(__global const float* lut, const SpeakParams* pr,
                      float r, float g, float b, float* oR, float* oG, float* oB)
{
    int cs = pr->inputColorSpace;
    float dr, dg, db, fr, fg, fb;
    stockToDWG(cs, r, g, b, &dr, &dg, &db);
    stockEval(lut, pr, dr, dg, db, &fr, &fg, &fb);
    stockFromDWG(cs, fr, fg, fb, oR, oG, oB);
}
#define SPEAK_EXP_BINS       128
#define SPEAK_STATS_HIST_EXP 0
#define SPEAK_STATS_HIST_MAX 128
#define SPEAK_WF_COLS        128
#define SPEAK_WF_ROWS        96
#define SPEAK_WF_DMAX        3.0f
#define SPEAK_STATS_WF       129
#define SPEAK_STATS_WF_MAX   (129 + 36864)

inline int wfColOf(int x, int W)
{
    int c = x * SPEAK_WF_COLS / (W > 0 ? W : 1);
    return c < 0 ? 0 : (c >= SPEAK_WF_COLS ? SPEAK_WF_COLS - 1 : c);
}
inline int wfRowOf(float D)
{
    int r = (int)(D / SPEAK_WF_DMAX * SPEAK_WF_ROWS);
    return r < 0 ? 0 : (r >= SPEAK_WF_ROWS ? SPEAK_WF_ROWS - 1 : r);
}
inline int wfIdx(int ch, int col, int row)
{
    return SPEAK_STATS_WF + ch * (SPEAK_WF_COLS * SPEAK_WF_ROWS) + col * SPEAK_WF_ROWS + row;
}

inline int expBinOf(float stops)
{
    int b = (int)((stops + 6.0f) / 12.0f * SPEAK_EXP_BINS);
    return b < 0 ? 0 : (b >= SPEAK_EXP_BINS ? SPEAK_EXP_BINS - 1 : b);
}
inline float pixelStops(const SpeakParams* pr, float r, float g, float b)
{
    float lr, lg, lb;
    sceneLinear(pr->inputColorSpace, r, g, b, pr, &lr, &lg, &lb);
    float m = (lr + lg + lb) * (1.0f / 3.0f);
    return log2((m < kLinTiny ? kLinTiny : m) / k18Gray);
}

inline float density10(float lin)
{
    return -log2(lin < 1e-6f ? 1e-6f : lin) * kLog10_2;
}
inline float softCapKnee(float d, float cap)
{
    if (cap <= 0.0f) return d;
    return cap - (1.0f / 8.0f) * softplusf(8.0f * (cap - d));
}
inline void subtractiveColor(float r, float g, float b, const SpeakProfile* p,
                             float* oR, float* oG, float* oB)
{
    float DR = density10(r), DG = density10(g), DB = density10(b);
    float Dbar = (DR + DG + DB) * (1.0f / 3.0f);
    float devR = DR - Dbar, devG = DG - Dbar, devB = DB - Dbar;
    float cR = (1.0f + p->subSat[0]) * devR - (p->dyeCouple[1] * devG + p->dyeCouple[2] * devB);
    float cG = (1.0f + p->subSat[1]) * devG - (p->dyeCouple[3] * devR + p->dyeCouple[5] * devB);
    float cB = (1.0f + p->subSat[2]) * devB - (p->dyeCouple[6] * devR + p->dyeCouple[7] * devG);
    float DpR = softCapKnee(Dbar + cR, p->subSatKnee[0]);
    float DpG = softCapKnee(Dbar + cG, p->subSatKnee[1]);
    float DpB = softCapKnee(Dbar + cB, p->subSatKnee[2]);
    *oR = pow10f(-DpR); *oG = pow10f(-DpG); *oB = pow10f(-DpB);
}
inline bool dyeActive(const SpeakProfile* p)
{
    return p->subSat[0] != 0.0f || p->subSat[1] != 0.0f || p->subSat[2] != 0.0f ||
           p->dyeCouple[1] != 0.0f || p->dyeCouple[2] != 0.0f || p->dyeCouple[3] != 0.0f ||
           p->dyeCouple[5] != 0.0f || p->dyeCouple[6] != 0.0f || p->dyeCouple[7] != 0.0f;
}

inline float smooth01(float t) { t = clampf(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }
inline void splitWeights(float Dbar, const SpeakProfile* p, float* wShadow, float* wHigh)
{
    float grayD  = 0.744727f;
    float pivotD = grayD - p->splitPivot * kLog10_2;
    float halfW  = 0.25f + 1.5f * clampf(p->splitBalance, 0.0f, 1.0f);
    float x = (Dbar - pivotD) / halfW;
    *wShadow = smooth01(x);
    *wHigh   = smooth01(-x);
}
inline void splitTone(float r, float g, float b, const SpeakProfile* p,
                      float* oR, float* oG, float* oB)
{
    float DR = density10(r), DG = density10(g), DB = density10(b);
    float Dbar = (DR + DG + DB) * (1.0f / 3.0f);
    float wS, wH;
    splitWeights(Dbar, p, &wS, &wH);
    *oR = pow10f(-(DR + wS * p->splitShadow[0] + wH * p->splitHigh[0]));
    *oG = pow10f(-(DG + wS * p->splitShadow[1] + wH * p->splitHigh[1]));
    *oB = pow10f(-(DB + wS * p->splitShadow[2] + wH * p->splitHigh[2]));
}
inline bool splitActive(const SpeakProfile* p)
{
    return p->splitShadow[0] != 0.0f || p->splitShadow[1] != 0.0f || p->splitShadow[2] != 0.0f ||
           p->splitHigh[0] != 0.0f || p->splitHigh[1] != 0.0f || p->splitHigh[2] != 0.0f;
}

// ---------------------------------------------------------------------------
// SCATTER PYRAMID — the Softening blur's machinery. Port of speak_core.h's
// pyramid block. Atomics-free by construction (box decimation is
// order-independent), which also keeps it clear of Apple's OpenCL
// global-int32-atomics miscompile.
// ---------------------------------------------------------------------------
#define SPEAK_HAL_MAXLEV     14
#define SPEAK_HAL_MINDIM     8
#define SPEAK_HAL_SIGMA_MIN  0.05f

// ---- pyramid geometry (identical arithmetic in all four backends) ----
inline int halLevelCount(int W, int H)
{
    int n = 1, w = W, h = H;
    while (n < SPEAK_HAL_MAXLEV && w > SPEAK_HAL_MINDIM && h > SPEAK_HAL_MINDIM) {
        w = (w + 1) / 2; h = (h + 1) / 2; n++;
    }
    return n;
}
inline void halLevelInfo(int W, int H, int L, int* lw, int* lh, int* off)
{
    int w = W, h = H, o = 0;
    for (int i = 0; i < L; ++i) { o += w * h; w = (w + 1) / 2; h = (h + 1) / 2; }
    *lw = w; *lh = h; *off = o;
}

#define kHalSigmaC   0.645497f
// Fall rates are ARGUMENTS, passed from the host (kHostHalCoreFall etc.):
// halation and bloom share the pyramid machinery with different profiles
// (speak_core.h). No in-kernel fall constants exist on purpose — a constant
// here that nothing reads would be a knob that cannot fire.
inline float halLevelWeight(int L, float sigmaTarget, float coreFall, float skirtFall)
{
    float s = sigmaTarget < SPEAK_HAL_SIGMA_MIN ? SPEAK_HAL_SIGMA_MIN : sigmaTarget;
    float Lt = log2(s / kHalSigmaC);
    float d = (float)L - Lt;
    return (d <= 0.0f) ? exp2(coreFall * d) : exp2(-skirtFall * d);
}

// ---- pyramid taps (per-pixel, so the GPU kernels are textual ports) ----
inline float halFetch(__global const float* arena, int off, int lw, int lh, int x, int y, int c)
{
    int xx = x < 0 ? 0 : (x >= lw ? lw - 1 : x);
    int yy = y < 0 ? 0 : (y >= lh ? lh - 1 : y);
    return arena[((size_t)off + (size_t)yy * lw + xx) * 3 + c];
}

__constant float kHalDec[4] = { 0.125f, 0.375f, 0.375f, 0.125f };
inline void halDecimatePixel(__global const float* arena, int sOff, int sW, int sH,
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
inline void halBSpline(float t, float* w)
{
    float t2 = t * t, t3 = t2 * t;
    w[0] = (1.0f - 3.0f * t + 3.0f * t2 - t3) * (1.0f / 6.0f);
    w[1] = (4.0f - 6.0f * t2 + 3.0f * t3) * (1.0f / 6.0f);
    w[2] = (1.0f + 3.0f * t + 3.0f * t2 - 3.0f * t3) * (1.0f / 6.0f);
    w[3] = t3 * (1.0f / 6.0f);
}
inline float halSampleLevel(__global const float* arena, int off, int lw, int lh,
                            int W, int H, int x, int y, int c)
{
    float fx = ((float)x + 0.5f) * (float)lw / (float)W - 0.5f;
    float fy = ((float)y + 0.5f) * (float)lh / (float)H - 0.5f;
    int x0 = (int)floor(fx), y0 = (int)floor(fy);
    float wx[4], wy[4];
    halBSpline(fx - (float)x0, wx);
    halBSpline(fy - (float)y0, wy);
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
inline float halWeightSum(int nLev, float sigmaTarget, float coreFall, float skirtFall)
{
    float wsum = 0.0f;
    for (int L = 0; L < nLev; ++L) wsum += halLevelWeight(L, sigmaTarget, coreFall, skirtFall);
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
// resolution) because none of them measured isotropy. Going one octave at a time
// fixes it because each step interpolates only between ADJACENT samples and is
// then re-filtered by every step below it. It is also strictly CHEAPER: the
// total work is sum_L (level L's pixels) = 4/3 N, against nLev*N.
//
// IN-PLACE IS SAFE: a thread reads its OWN (x,y) at level L and a neighbourhood
// at level L+1 (a disjoint arena region), and writes only its own (x,y) at
// level L. Ordering BETWEEN levels is the only requirement (see the host's
// per-level barriers).
//
// The level geometry arrives as ARGUMENTS rather than being derived here from L,
// for the same reason SpeakDecimateKernel takes it — see that kernel's header:
// Apple's OpenCL optimizer miscompiles in-kernel halLevelInfo feeding halFetch's
// clamped tap addressing. The host computes it with its own textual mirror of
// halLevelInfo, so the body below stays a line-for-line port of the core's.
inline void halAccumPixel(__global float* arena, int L, int nLev, float sigmaTarget,
                          float coreFall, float skirtFall,
                          int lw, int lh, int off, int cw, int ch, int coff,
                          int x, int y, float* out)
{
    float wl = halLevelWeight(L, sigmaTarget, coreFall, skirtFall);
    if (L >= nLev - 1) {                       // the coarsest level: nothing above it
        for (int c = 0; c < 3; ++c) out[c] = wl * halFetch(arena, off, lw, lh, x, y, c);
        return;
    }
    for (int c = 0; c < 3; ++c)
        out[c] = wl * halFetch(arena, off, lw, lh, x, y, c)
               + halSampleLevel(arena, coff, cw, ch, lw, lh, x, y, c);
}

inline void lookLinear(float r, float g, float b,
                       const SpeakParams* pr, __global const float* stockLut,
                       float* oR, float* oG, float* oB)
{
    int cs = pr->inputColorSpace;
    float lr, lg, lb;
    sceneLinear(cs, r, g, b, pr, &lr, &lg, &lb);
    float mr = lr, mg = lg, mb = lb;
    if (stockActive(pr)) {
        /* Stock LUT mode replaces the spine (see speak_core.h). */
        float s = clampf(pr->strength, 0.0f, 1.0f);
        float tr, tg, tb;
        stockLook(stockLut, pr, lr, lg, lb, &tr, &tg, &tb);
        mr = lerpf(lr, tr, s);
        mg = lerpf(lg, tg, s);
        mb = lerpf(lb, tb, s);
    } else if ((pr->enableTone != 0) && (pr->strength > 0.0f)) {
        float s = clampf(pr->strength, 0.0f, 1.0f);
        mr = lerpf(lr, toneChannel(lr, 0, &pr->profile), s);
        mg = lerpf(lg, toneChannel(lg, 1, &pr->profile), s);
        mb = lerpf(lb, toneChannel(lb, 2, &pr->profile), s);
    }
    if ((pr->enableDye != 0) && dyeActive(&pr->profile)) subtractiveColor(mr, mg, mb, &pr->profile, &mr, &mg, &mb);
    if ((pr->enableSplit != 0) && splitActive(&pr->profile)) splitTone(mr, mg, mb, &pr->profile, &mr, &mg, &mb);
    *oR = mr; *oG = mg; *oB = mb;
}

inline float bloomFinite(float v)
{
    /* see speak_core.h: contain EXR holes / upstream divides to one pixel */
    return (v == v && v <= 3.402823e38f && v >= -3.402823e38f) ? v : 0.0f;
}

// ---- SOFTENING (M3) — a small mean-preserving blur of the look; see speak_core.h ----
#define kSoftRadiusPct 0.0773f
#define kSoftSkirtFall 3.0f
#define kSoftMix       0.6f
inline float softAmountOf(const SpeakParams* pr)
{
    return (pr->enableDiffusion != 0) ? pr->soften : 0.0f;
}
inline bool softActive(const SpeakParams* pr)
{
    return (pr->strength > 0.0f) && (softAmountOf(pr) > 0.0f);
}
inline float softSigmaPx(int H)
{
    float s = kSoftRadiusPct * 0.01f * (float)H;
    return s < SPEAK_HAL_SIGMA_MIN ? SPEAK_HAL_SIGMA_MIN : s;
}
inline void softApplyPixel(float* r, float* g, float* b,
                           float sR, float sG, float sB,
                           const SpeakParams* pr)
{
    if (!softActive(pr)) return;
    float a = kSoftMix * softAmountOf(pr) * clampf(pr->strength, 0.0f, 1.0f);
    *r = lerpf(*r, sR, a);
    *g = lerpf(*g, sG, a);
    *b = lerpf(*b, sB, a);
}

inline float scopeYStops(float inStops, int ch, const SpeakParams* pr, __global const float* stockLut)
{
    float lin = k18Gray * exp2(inStops);
    float outLin = lin;
    if (stockActive(pr)) {
        float s = clampf(pr->strength, 0.0f, 1.0f);
        float o[3];
        stockLook(stockLut, pr, lin, lin, lin, &o[0], &o[1], &o[2]);
        outLin = lerpf(lin, o[ch], s);
    } else if ((pr->enableTone != 0) && (pr->strength > 0.0f)) {
        float s = clampf(pr->strength, 0.0f, 1.0f);
        outLin = lerpf(lin, toneChannel(lin, ch, &pr->profile), s);
    }
    return log2((outLin < kLinTiny ? kLinTiny : outLin) / k18Gray);
}

inline bool hdScopePixel(int x, int y, int W, int H, const SpeakParams* pr, __global const float* stockLut,
                         __global const uint* stats,
                         float* outR, float* outG, float* outB)
{
    if (pr->scopeHD == 0) return false;
    int sc = (H / 540) > 1 ? (H / 540) : 1;
    int panelW = 220 * sc, panelH = 150 * sc;
    int margin = 12 * sc;
    int px0 = margin, py0 = margin;
    int yd = H - 1 - y;
    int lx = x - px0, ly = yd - py0;
    if (lx < 0 || ly < 0 || lx >= panelW || ly >= panelH) return false;

    int pad = 6 * sc;
    int plotW = panelW - 2 * pad, plotH = panelH - 2 * pad;
    int gx = lx - pad, gy = ly - pad;

    *outR = 0.06f; *outG = 0.06f; *outB = 0.06f;
    if (lx < sc || ly < sc || lx >= panelW - sc || ly >= panelH - sc) {
        *outR = 0.30f; *outG = 0.30f; *outB = 0.30f; return true;
    }
    if (gx < 0 || gy < 0 || gx >= plotW || gy >= plotH) return true;

    float rowStops = 6.0f - 12.0f * ((float)gy / (plotH - 1));
    int gcol0 = (int)((0.0f + 6.0f) / 12.0f * (plotW - 1) + 0.5f);
    int grow0 = (int)((6.0f - 0.0f) / 12.0f * (plotH - 1) + 0.5f);
    if (gx == gcol0 || gy == grow0) { *outR = 0.24f; *outG = 0.24f; *outB = 0.24f; return true; }
    if ((gx % (plotW / 6)) == 0 || (gy % (plotH / 6)) == 0) { *outR = 0.13f; *outG = 0.13f; *outB = 0.13f; }

    uint hmax = stats[SPEAK_STATS_HIST_MAX];
    if (hmax > 0u) {
        int hb = expBinOf(-6.0f + 12.0f * ((float)gx / (plotW - 1)));
        float f = (float)(stats[SPEAK_STATS_HIST_EXP + hb]) / (float)hmax;
        int barH = (int)(sqrt(f) * (plotH * 0.45f) + 0.5f);
        if (gy >= plotH - barH) { *outR = 0.16f; *outG = 0.19f; *outB = 0.24f; }
    }

    int chR[3]; chR[0]=1; chR[1]=0; chR[2]=0;
    int chG[3]; chG[0]=0; chG[1]=1; chG[2]=0;
    int chB[3]; chB[0]=0; chB[1]=0; chB[2]=1;
    for (int ch = 0; ch < 3; ++ch) {
        float inS  = -6.0f + 12.0f * ((float)gx       / (plotW - 1));
        float inS2 = -6.0f + 12.0f * ((float)(gx + 1) / (plotW - 1));
        float y0 = scopeYStops(inS,  ch, pr, stockLut);
        float y1 = scopeYStops(inS2, ch, pr, stockLut);
        if (y0 > y1) { float tt = y0; y0 = y1; y1 = tt; }
        float lo = y1 < y0 ? y1 : y0, hi = y1 > y0 ? y1 : y0;
        if (rowStops <= hi + 0.09f && rowStops >= lo - 0.09f) {
            *outR = 0.10f + 0.85f * chR[ch];
            *outG = 0.10f + 0.85f * chG[ch];
            *outB = 0.10f + 0.85f * chB[ch];
            return true;
        }
    }
    if (gy >= plotH - 5 * sc && gy < plotH - 1 * sc) {
        int sw = gx / (6 * sc);
        if (gx % (6 * sc) < 4 * sc) {
            if (sw == 0) { *outR = 0.95f; *outG = 0.10f; *outB = 0.10f; return true; }
            if (sw == 1) { *outR = 0.10f; *outG = 0.95f; *outB = 0.10f; return true; }
            if (sw == 2) { *outR = 0.10f; *outG = 0.10f; *outB = 0.95f; return true; }
        }
    }
    return true;
}

inline bool densityScopePixel(int x, int y, int W, int H, const SpeakParams* pr,
                              __global const uint* stats,
                              float* outR, float* outG, float* outB)
{
    if (pr->scopeDensity == 0) return false;

    int sc = (H / 540) > 1 ? (H / 540) : 1;
    int panelW = 220 * sc, panelH = 150 * sc;
    int margin = 12 * sc;
    int px0 = W - margin - panelW, py0 = margin;
    int yd = H - 1 - y;
    int lx = x - px0, ly = yd - py0;
    if (lx < 0 || ly < 0 || lx >= panelW || ly >= panelH) return false;

    int pad = 6 * sc;
    int plotW = panelW - 2 * pad, plotH = panelH - 2 * pad;
    int gx = lx - pad, gy = ly - pad;

    *outR = 0.06f; *outG = 0.06f; *outB = 0.06f;
    if (lx < sc || ly < sc || lx >= panelW - sc || ly >= panelH - sc) {
        *outR = 0.30f; *outG = 0.30f; *outB = 0.30f; return true;
    }
    if (gx < 0 || gy < 0 || gx >= plotW || gy >= plotH) return true;

    int rowGray = (int)(0.744727f / SPEAK_WF_DMAX * (plotH - 1) + 0.5f);
    if (gy == 0) { *outR = 0.35f; *outG = 0.35f; *outB = 0.35f; return true; }
    if (gy == rowGray) { *outR = 0.30f; *outG = 0.26f; *outB = 0.12f; return true; }

    int chW = plotW / 3;
    int ch = gx / (chW > 0 ? chW : 1);
    if (ch > 2) ch = 2;
    if (gx - ch * chW == 0 && ch > 0) { *outR = 0.16f; *outG = 0.16f; *outB = 0.16f; return true; }

    uint wmax = stats[SPEAK_STATS_WF_MAX];
    if (wmax > 0u) {
        int within = gx - ch * chW;
        int wcol = within * SPEAK_WF_COLS / (chW > 0 ? chW : 1);
        int wrow = gy * SPEAK_WF_ROWS / plotH;
        uint c = stats[wfIdx(ch, wcol < SPEAK_WF_COLS ? wcol : SPEAK_WF_COLS - 1,
                             wrow < SPEAK_WF_ROWS ? wrow : SPEAK_WF_ROWS - 1)];
        if (c > 0u) {
            float inten = sqrt((float)c / (float)wmax);
            float v = 0.12f + 0.88f * (inten > 1.0f ? 1.0f : inten);
            *outR = (ch == 0) ? v : 0.05f;
            *outG = (ch == 1) ? v : 0.05f;
            *outB = (ch == 2) ? v : 0.05f;
        }
    }
    return true;
}

inline void deliverInput(const SpeakParams* pr, float r, float g, float b,
                         float* oR, float* oG, float* oB)
{
    if (pr->outputMode == 1) {
        int cs = pr->inputColorSpace;
        float lr = decodeToLinear(cs, r);
        float lg = decodeToLinear(cs, g);
        float lb = decodeToLinear(cs, b);
        float rr, rg, rb;
        gamutToRec709Lin(cs, lr, lg, lb, &rr, &rg, &rb);
        rr = rr < 0.0f ? 0.0f : rr;
        rg = rg < 0.0f ? 0.0f : rg;
        rb = rb < 0.0f ? 0.0f : rb;
        *oR = encodeFromLinear(1, rr);
        *oG = encodeFromLinear(1, rg);
        *oB = encodeFromLinear(1, rb);
    } else {
        *oR = r; *oG = g; *oB = b;
    }
}

// ---------------------------------------------------------------------------
// ON-IMAGE TEXT (v1.0, SPEC-1.0 S2) — the status strip.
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
__constant ulong kSpeakFontBits[SPEAK_FONT_GLYPHS] = {
    0x000000000ul, 0x100421084ul, 0x00000294aul, 0x295f57d4aul,
    0x11f0707c4ul, 0x632222263ul, 0x593511526ul, 0x000001084ul,
    0x208210888ul, 0x088842082ul, 0x009575480ul, 0x0084f9080ul,
    0x088c00000ul, 0x0000f8000ul, 0x318000000ul, 0x002222200ul,
    0x3a33ae62eul, 0x3884210c4ul, 0x7c444422eul, 0x3a304111ful,
    0x211f4a988ul, 0x3a3083c3ful, 0x3a317844cul, 0x08422221ful,
    0x3a317462eul, 0x1910f462eul, 0x018c03180ul, 0x088c03180ul,
    0x208208888ul, 0x001f07c00ul, 0x088882082ul, 0x10044422eul,
    0x3ab5b422eul, 0x4631fc62eul, 0x3e317c62ful, 0x3a210862eul,
    0x1d318c527ul, 0x7c217843ful, 0x04217843ful, 0x7a31e862eul,
    0x4631fc631ul, 0x38842108eul, 0x19284211cul, 0x452519531ul,
    0x7c2108421ul, 0x4631ad771ul, 0x4631cd671ul, 0x3a318c62eul,
    0x04217c62ful, 0x59358c62eul, 0x45257c62ful, 0x3e107043eul,
    0x10842109ful, 0x3a318c631ul, 0x11518c631ul, 0x4775ac631ul,
    0x462a22a31ul, 0x108422a31ul, 0x7c222221ful, 0x38421084eul,
    0x020820820ul, 0x39084210eul, 0x000004544ul, 0x7c0000000ul,
    0x000000082ul, 0x7a3e83800ul, 0x3e318bc21ul, 0x3a210b800ul,
    0x7a318fa10ul, 0x383f8b800ul, 0x084238a4cul, 0x3a1e8c7c0ul,
    0x46318bc21ul, 0x388421804ul, 0x192843008ul, 0x24a32a421ul,
    0x388421086ul, 0x56b5aac00ul, 0x46318bc00ul, 0x3a318b800ul,
    0x042f8c5e0ul, 0x421e8c7c0ul, 0x04219b400ul, 0x3e0e0f800ul,
    0x324211c42ul, 0x5b318c400ul, 0x11518c400ul, 0x2ab58c400ul,
    0x454454400ul, 0x3a1e8c400ul, 0x7c4447c00ul, 0x608411098ul,
    0x108421084ul, 0x0c8441083ul, 0x0008a8800ul, 0x10c944200ul,
    0x000c60000ul, 0x0000f8000ul, 0x0088fa080ul, 0x0000f8000ul,
    0x108421084ul, 0x1084e0000ul, 0x108438000ul, 0x1084f8000ul,
    0x0000f9084ul, 0x0000e1084ul, 0x000039084ul,
};

inline int fontIndexOf(int c)
{
    if (c >= 32 && c < 127) return c - 32;
    if (c >= 1 && c <= 8)   return 94 + c;   /* check middot emdash arrow hline vline TL TR */
    if (c == 11 || c == 12) return 92 + c;   /* teeDown teeUp */
    if (c == 14 || c == 15) return 91 + c;   /* BL BR */
    return 0;                                /* anything else draws as space */
}

/* One glyph-cell sample: is (cellRow 0..8, cellCol 0..5) of char c lit? */
inline bool fontBit(int c, int cellRow, int cellCol)
{
    const int gi = fontIndexOf(c);
    int r = cellRow, cc = cellCol;
    if (gi >= 99) {                          /* line-drawing: bridge the gaps */
        if (cc == 5) cc = 4;
        if (r >= 7) r = 6;
    }
    if (r > 6 || cc > 4 || r < 0 || cc < 0) return false;
    return ((kSpeakFontBits[gi] >> (r * 5 + cc)) & 1) != 0;
}

inline int statusCharAt(const SpeakParams* pr, int k)
{
    return (pr->statusText[k >> 2] >> ((k & 3) * 8)) & 0xFF;
}
inline int statusLen(const SpeakParams* pr)
{
    for (int k = 0; k < 112; ++k) if (statusCharAt(pr, k) == 0) return k;
    return 112;
}

/* The one-line status strip (SPEC-1.0 §2): bottom-left, panel chrome like
   the scopes — same scale rule, same palette. Returns true when (x,y)
   belongs to the strip. */
inline bool statusStripPixel(int x, int y, int W, int H, const SpeakParams* pr,
                             float* outR, float* outG, float* outB)
{
    if (pr->statusStrip == 0) return false;
    const int n = statusLen(pr);
    if (n <= 0) return false;
    const int sc = (H / 540) > 1 ? (H / 540) : 1;
    const int pad = 4 * sc, margin = 12 * sc;
    const int stripH = 7 * sc + 2 * pad;
    int stripW = n * 6 * sc + 2 * pad;
    if (stripW > W - 2 * margin) stripW = W - 2 * margin;   /* clip, never wrap */
    const int yd = H - 1 - y;                               /* display row */
    const int lx = x - margin, ly = yd - (H - margin - stripH);
    if (lx < 0 || ly < 0 || lx >= stripW || ly >= stripH) return false;
    *outR = *outG = *outB = 0.06f;
    if (lx < sc || ly < sc || lx >= stripW - sc || ly >= stripH - sc) {
        *outR = *outG = *outB = 0.30f; return true;
    }
    const int tx = lx - pad, ty = ly - pad;
    if (tx < 0 || ty < 0) return true;
    const int k = tx / (6 * sc);
    if (k >= n) return true;
    const int c = statusCharAt(pr, k);
    if (fontBit(c, ty / sc, (tx - k * 6 * sc) / sc)) {
        if (c == 1) { *outR = 0.25f; *outG = 0.90f; *outB = 0.40f; }  /* the check earns green */
        else        { *outR = *outG = *outB = 0.82f; }
    }
    return true;
}

inline void processPixel(float r, float g, float b,
                         float softR, float softG, float softB,
                         int x, int y, int W, int H,
                         const SpeakParams* pr, __global const uint* stats,
                         __global const float* stockLut,
                         float* outR, float* outG, float* outB)
{
    int cs = pr->inputColorSpace;
    bool toneOn = (pr->enableTone != 0) && (pr->strength > 0.0f);
    bool stockOn = stockActive(pr);
    bool dyeOn = (pr->enableDye != 0) && dyeActive(&pr->profile);
    bool splitOn = (pr->enableSplit != 0) && splitActive(&pr->profile);
    bool expOn = exposureActive(pr);
    bool softOn = softActive(pr);
    bool bake = (pr->outputMode == 1);
    if (!toneOn && !stockOn && !dyeOn && !splitOn && !expOn && !softOn && !bake) {
        *outR = r; *outG = g; *outB = b;
    } else {
        float mr, mg, mb;
        lookLinear(r, g, b, pr, stockLut, &mr, &mg, &mb);
        softApplyPixel(&mr, &mg, &mb, softR, softG, softB, pr);
        if (bake) {
            float rr, rg, rb;
            gamutToRec709Lin(cs, mr, mg, mb, &rr, &rg, &rb);
            rr = rr < 0.0f ? 0.0f : rr;
            rg = rg < 0.0f ? 0.0f : rg;
            rb = rb < 0.0f ? 0.0f : rb;
            *outR = encodeFromLinear(1, rr);
            *outG = encodeFromLinear(1, rg);
            *outB = encodeFromLinear(1, rb);
        } else {
            *outR = encodeFromLinear(cs, mr);
            *outG = encodeFromLinear(cs, mg);
            *outB = encodeFromLinear(cs, mb);
        }
    }
    if (pr->viewMode == 2 || (pr->viewMode == 1 && x < W / 2))
        deliverInput(pr, r, g, b, outR, outG, outB);

    {
        float sr, sg, sb;
        if (hdScopePixel(x, y, W, H, pr, stockLut, stats, &sr, &sg, &sb)) { *outR = sr; *outG = sg; *outB = sb; }
        if (densityScopePixel(x, y, W, H, pr, stats, &sr, &sg, &sb)) { *outR = sr; *outG = sg; *outB = sb; }
        if (statusStripPixel(x, y, W, H, pr, &sr, &sg, &sb)) { *outR = sr; *outG = sg; *outB = sb; }
    }
}

// ---------------------------------------------------------------------------
// The softening pyramid, mirroring buildSoftScatter in speak_core.h:
//   look (full res, level 0) -> decimate (once per level, fine to coarse) ->
//   accum (once per level, COARSE TO FINE, in place) -> normalize (full res).
// The host skips them all when softening is inactive, and the readers below
// gate on the SAME condition, so nothing ever touches the placeholder binding
// that stands in for the buffers in that case.
// ---------------------------------------------------------------------------

// One dispatch per level L = 1..nLev-1: build level L from level L-1. Reads and
// writes disjoint regions of the same arena, so the only ordering requirement is
// between dispatches (see the host's barriers).
//
// The level geometry arrives as ARGUMENTS rather than being derived here from L.
// This is NOT a style choice. Apple's OpenCL optimizer MISCOMPILES the in-kernel
// form: with `halLevelInfo(W,H,L-1,&sw,&sh,&so)` feeding halFetch's clamped tap
// addressing, levels >= 3 come out as ~0.5 * source[x + dw] instead of the 4x4
// binomial mean. Passing the SOURCE geometry as args fixes it. The arithmetic
// is unchanged — it just happens on the host now.
__kernel void SpeakDecimateKernel(int sw, int sh, int so, int dw, int dh, int doff,
                                  __global float* arena)
{
    int x = get_global_id(0);
    int y = get_global_id(1);
    if (x >= dw || y >= dh) return;
    float v[3];
    halDecimatePixel(arena, so, sw, sh, x, y, v);
    size_t o = ((size_t)doff + (size_t)y * dw + x) * 3;
    arena[o + 0] = v[0]; arena[o + 1] = v[1]; arena[o + 2] = v[2];
}

// One dispatch per level L = nLev-1 down to 0, COARSE TO FINE, with the grid set
// to LEVEL L's dims: acc_L = w_L * level_L + upsample_2x(acc_{L+1}), written IN
// PLACE. Level L reads level L+1, which the PREVIOUS dispatch wrote, so the
// host's barrier between levels is required. `cw/ch/coff` are level L+1's and
// are unread at L == nLev-1.
__kernel void SpeakAccumKernel(int H, int L, int nLev,
                               float coreFall, float skirtFall,
                               int lw, int lh, int off, int cw, int ch, int coff,
                               __global float* arena)
{
    int x = get_global_id(0);
    int y = get_global_id(1);
    if (x >= lw || y >= lh) return;
    float v[3];
    halAccumPixel(arena, L, nLev, softSigmaPx(H), coreFall, skirtFall,
                  lw, lh, off, cw, ch, coff, x, y, v);
    size_t o = ((size_t)off + (size_t)y * lw + x) * 3;
    arena[o + 0] = v[0]; arena[o + 1] = v[1]; arena[o + 2] = v[2];
}

// Normalize level 0 into the softening field: sum(w) = 1 => mean preserved.
// `inv` is recomputed here rather than passed in from the host so it uses the
// very same in-kernel halLevelWeight the accumulate used.
__kernel void SpeakNormalizeKernel(int W, int H, float coreFall, float skirtFall,
                                   __global const float* arena, __global float* scat)
{
    int x = get_global_id(0);
    int y = get_global_id(1);
    if (x >= W || y >= H) return;
    int nLev = halLevelCount(W, H);
    float inv = 1.0f / halWeightSum(nLev, softSigmaPx(H), coreFall, skirtFall);
    size_t k = ((size_t)y * W + x) * 3;
    scat[k + 0] = arena[k + 0] * inv;
    scat[k + 1] = arena[k + 1] * inv;
    scat[k + 2] = arena[k + 2] * inv;
}

// Scope measurement pass: bin the frame on a stride-2 grid. Integer atomics are
// order-independent, so the counts are identical on every backend. The density
// parade must measure the SOFTENED result; sscat is only dereferenced when the
// host built it.
__kernel void SpeakStatsKernel(SpeakParams p, int W, int H,
                               __global const float* src,
                               volatile __global uint* stats,
                               __global const float* stockLut,
                               __global const float* sscat)
{
    int x = get_global_id(0) * 2, y = get_global_id(1) * 2;
    if (x >= W || y >= H) return;
    int i = (y * W + x) * 4;
    int j = (y * W + x) * 3;
    if (p.scopeHD != 0) {
        int bin = expBinOf(pixelStops(&p, src[i + 0], src[i + 1], src[i + 2]));
        atomic_inc(&stats[SPEAK_STATS_HIST_EXP + bin]);
    }
    if (p.scopeDensity != 0) {
        float mr, mg, mb;
        lookLinear(src[i + 0], src[i + 1], src[i + 2], &p, stockLut, &mr, &mg, &mb);
        if (softActive(&p))
            softApplyPixel(&mr, &mg, &mb, sscat[j + 0], sscat[j + 1], sscat[j + 2], &p);
        int col = wfColOf(x, W);
        atomic_inc(&stats[wfIdx(0, col, wfRowOf(density10(mr)))]);
        atomic_inc(&stats[wfIdx(1, col, wfRowOf(density10(mg)))]);
        atomic_inc(&stats[wfIdx(2, col, wfRowOf(density10(mb)))]);
    }
}

__kernel void SpeakStatsMaxKernel(__global uint* stats)
{
    uint mx = 0u;
    for (int b = 0; b < SPEAK_EXP_BINS; ++b)
        if (stats[SPEAK_STATS_HIST_EXP + b] > mx) mx = stats[SPEAK_STATS_HIST_EXP + b];
    stats[SPEAK_STATS_HIST_MAX] = mx;
    uint wmx = 0u;
    for (int k = 0; k < SPEAK_WF_COLS * SPEAK_WF_ROWS * 3; ++k)
        if (stats[SPEAK_STATS_WF + k] > wmx) wmx = stats[SPEAK_STATS_WF + k];
    stats[SPEAK_STATS_WF_MAX] = wmx;
}

__kernel void SpeakKernel(SpeakParams p, int W, int H,
                          __global const float* src,
                          __global float* dst, __global const uint* stats,
                          __global const float* stockLut,
                          __global const float* sscat)
{
    int x = get_global_id(0);
    int y = get_global_id(1);
    if (x >= W || y >= H) return;
    int i = (y * W + x) * 4;
    int j = (y * W + x) * 3;
    // Mirrors speakFrame's `ss ? ss[j] : 0.0f` — same gate as the host's, so
    // the placeholder binding used when softening is off is never dereferenced.
    float fR = 0.0f, fG = 0.0f, fB = 0.0f;
    if (softActive(&p)) { fR = sscat[j + 0]; fG = sscat[j + 1]; fB = sscat[j + 2]; }
    float oR, oG, oB;
    processPixel(src[i + 0], src[i + 1], src[i + 2],
                 fR, fG, fB, x, y, W, H, &p, stats, stockLut, &oR, &oG, &oB);
    dst[i + 0] = oR; dst[i + 1] = oG; dst[i + 2] = oB; dst[i + 3] = src[i + 3];
}

// The look into arena level 0 — the field Softening blurs (M3), finite-guarded
// (speak_core.h bloomFinite). Mirrors speakFrame's lookBuf pass; the main
// kernel RECOMPUTES the same values per pixel, so they cannot disagree.
__kernel void SpeakLookKernel(SpeakParams p, int W, int H,
                              __global const float* src,
                              __global float* arena, __global const float* stockLut)
{
    int x = get_global_id(0);
    int y = get_global_id(1);
    if (x >= W || y >= H) return;
    size_t i = ((size_t)y * W + x) * 4;
    size_t j = ((size_t)y * W + x) * 3;
    float lr, lg, lb;
    lookLinear(src[i + 0], src[i + 1], src[i + 2], &p, stockLut, &lr, &lg, &lb);
    arena[j + 0] = bloomFinite(lr); arena[j + 1] = bloomFinite(lg); arena[j + 2] = bloomFinite(lb);
}
)CLC";

// ---------------------------------------------------------------------------
// Host side
// ---------------------------------------------------------------------------
namespace {

void SpeakCheck(cl_int e, const char* m) { if (e != CL_SUCCESS) fprintf(stderr, "Speak: %s [%d]\n", m, e); }

class SpeakLocker
{
public:
#ifdef _WIN64
    SpeakLocker() { InitializeCriticalSection(&m); }
    ~SpeakLocker() { DeleteCriticalSection(&m); }
    void Lock() { EnterCriticalSection(&m); }
    void Unlock() { LeaveCriticalSection(&m); }
    CRITICAL_SECTION m;
#else
    SpeakLocker() { pthread_mutex_init(&m, NULL); }
    ~SpeakLocker() { pthread_mutex_destroy(&m); }
    void Lock() { pthread_mutex_lock(&m); }
    void Unlock() { pthread_mutex_unlock(&m); }
    pthread_mutex_t m;
#endif
};

// Host-side mirrors of speak_core.h's pyramid geometry — the dispatch sizes and
// the buffer sizes MUST be the same arithmetic the kernels use, so these are
// textual ports of halLevelCount/halLevelInfo/halArenaPixels, exactly like the
// CLC copies above.
int halLevelCount(int W, int H)
{
    int n = 1, w = W, h = H;
    while (n < SPEAK_HAL_MAXLEV && w > SPEAK_HAL_MINDIM && h > SPEAK_HAL_MINDIM) {
        w = (w + 1) / 2; h = (h + 1) / 2; n++;
    }
    return n;
}
void halLevelInfo(int W, int H, int L, int& lw, int& lh, int& off)
{
    int w = W, h = H, o = 0;
    for (int i = 0; i < L; ++i) { o += w * h; w = (w + 1) / 2; h = (h + 1) / 2; }
    lw = w; lh = h; off = o;
}
int halArenaPixels(int W, int H)
{
    int lw, lh, off;
    const int n = halLevelCount(W, H);
    halLevelInfo(W, H, n, lw, lh, off);   // offset just past the last level
    return off;
}

// The fall rates ride to the kernels as ARGUMENTS — the in-string constants
// were deleted on purpose (a constant nothing reads is a knob that cannot fire).
static const float kHostHalCoreFall    = 3.0f;   // == kHalCoreFall in the core
static const float kHostSoftSkirtFall  = 3.0f;   // == kSoftSkirtFall in the core (M3)

bool softActive(const SpeakParams& pr)
{
    return (pr.strength > 0.0f) && (((pr.enableDiffusion != 0) ? pr.soften : 0.0f) > 0.0f);
}

struct SpeakRes {
    cl_kernel k = NULL;         // main
    cl_kernel kStats = NULL;    // scope measurement pass
    cl_kernel kMax = NULL;      // bin-max finalize
    cl_kernel kDecimate = NULL; // softening pyramid: level L from level L-1
    cl_kernel kAccum = NULL;    // softening pyramid: coarse-to-fine accumulate, in place
    cl_kernel kNorm = NULL;     // softening pyramid: normalize level 0 into the plane
    cl_kernel kLook = NULL;     // softening: the look field into arena level 0
    cl_mem stats = NULL;
    // A small always-allocated placeholder, bound where no stock is active.
    cl_mem placeholder = NULL;
    // Unlike `stats` (fixed size, allocated once), these are SIZE-DEPENDENT:
    // the OFX host hands us any image size and it changes between renders (proxy
    // vs full res, different clips). Cache the allocated size and grow when it is
    // no longer enough — otherwise the first proxy->full-res switch overruns.
    // Growth-only: an oversized buffer is harmless (every offset is recomputed
    // from W,H on both sides), and it avoids reallocating on every size wobble.
    cl_mem arena = NULL; size_t arenaBytes = 0;
    cl_mem sscat = NULL; size_t sscatBytes = 0;  // M3 softening: the normalized small blur
    // Stock LUT mode: one device copy per loaded stock (SpeakStockTables.id),
    // uploaded the first time that stock renders on this queue — never per frame.
    std::map<int, cl_mem> stockBufs;
};

} // namespace

void RunOpenCLSpeak(void* p_CmdQ, int p_Width, int p_Height,
                    const SpeakParams& p_Params, const float* p_Src, float* p_Dst,
                    const SpeakStockTables* p_Stock)
{
    cl_int error;
    cl_command_queue cmdQ = static_cast<cl_command_queue>(p_CmdQ);

    static std::map<void*, SpeakRes> s_res;
    static SpeakLocker s_lock;

    cl_context clContext = NULL;
    error = clGetCommandQueueInfo(cmdQ, CL_QUEUE_CONTEXT, sizeof(cl_context), &clContext, NULL);
    SpeakCheck(error, "get context");

    SpeakParams params = p_Params;
    int W = p_Width, H = p_Height;

    // Mirror speak_core.h's speakFrame gate. When softening is inactive the
    // whole pyramid chain is skipped and the buffers stay at their minimum
    // placeholder size — the identity path stays bit-exact AND free. The
    // kernels gate their reads on this same condition, so the placeholder
    // binding is never dereferenced (a NULL binding would crash, so we always
    // bind something valid).
    const bool wantSoft = softActive(params);
    const size_t arenaNeed = wantSoft
        ? static_cast<size_t>(halArenaPixels(W, H)) * 3 * sizeof(cl_float) : sizeof(cl_float);
    const size_t sscatNeed = wantSoft
        ? static_cast<size_t>(W) * H * 3 * sizeof(cl_float) : sizeof(cl_float);

    SpeakRes res;
    s_lock.Lock();
    {
        SpeakRes& r = s_res[p_CmdQ];
        if (!r.k) {
            cl_program program = clCreateProgramWithSource(clContext, 1, &kSpeakKernelSource, NULL, &error);
            SpeakCheck(error, "create program");
            error = clBuildProgram(program, 0, NULL, NULL, NULL, NULL);
            if (error != CL_SUCCESS) {
                cl_device_id dev = NULL;
                clGetCommandQueueInfo(cmdQ, CL_QUEUE_DEVICE, sizeof(cl_device_id), &dev, NULL);
                char log[16384] = { 0 };
                clGetProgramBuildInfo(program, dev, CL_PROGRAM_BUILD_LOG, sizeof(log) - 1, log, NULL);
                fprintf(stderr, "Speak OpenCL build log:\n%s\n", log);
                s_lock.Unlock();
                return;
            }
            r.k = clCreateKernel(program, "SpeakKernel", &error);
            SpeakCheck(error, "create kernel");
            r.kStats = clCreateKernel(program, "SpeakStatsKernel", &error);
            SpeakCheck(error, "create stats kernel");
            r.kMax = clCreateKernel(program, "SpeakStatsMaxKernel", &error);
            SpeakCheck(error, "create stats-max kernel");
            r.kDecimate = clCreateKernel(program, "SpeakDecimateKernel", &error);
            SpeakCheck(error, "create decimate kernel");
            r.kAccum = clCreateKernel(program, "SpeakAccumKernel", &error);
            SpeakCheck(error, "create accum kernel");
            r.kNorm = clCreateKernel(program, "SpeakNormalizeKernel", &error);
            SpeakCheck(error, "create normalize kernel");
            r.kLook = clCreateKernel(program, "SpeakLookKernel", &error);
            SpeakCheck(error, "create look kernel");
        }
        if (!r.stats)
            r.stats = clCreateBuffer(clContext, CL_MEM_READ_WRITE,
                                     SPEAK_STATS_UINTS * sizeof(cl_uint), NULL, &error);
        if (!r.placeholder) {
            r.placeholder = clCreateBuffer(clContext, CL_MEM_READ_WRITE,
                                           4 * sizeof(cl_float), NULL, &error);
            SpeakCheck(error, "create placeholder buffer");
        }
        if (!r.arena || r.arenaBytes < arenaNeed) {
            if (r.arena) clReleaseMemObject(r.arena);
            r.arena = clCreateBuffer(clContext, CL_MEM_READ_WRITE, arenaNeed, NULL, &error);
            SpeakCheck(error, "create arena buffer");
            r.arenaBytes = (error == CL_SUCCESS) ? arenaNeed : 0;
        }
        if (!r.sscat || r.sscatBytes < sscatNeed) {
            if (r.sscat) clReleaseMemObject(r.sscat);
            r.sscat = clCreateBuffer(clContext, CL_MEM_READ_WRITE, sscatNeed, NULL, &error);
            SpeakCheck(error, "create softening buffer");
            r.sscatBytes = (error == CL_SUCCESS) ? sscatNeed : 0;
        }
        if (params.stockMode != 0 && !r.stockBufs[p_Stock->id]) {
            r.stockBufs[p_Stock->id] = clCreateBuffer(clContext, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR,
                                                      static_cast<size_t>(p_Stock->floats) * sizeof(cl_float),
                                                      const_cast<float*>(p_Stock->data), &error);
            SpeakCheck(error, "create stock table buffer");
        }
        res = r;
    }
    s_lock.Unlock();
    // Unread placeholder when no stock is active.
    cl_mem stockBind = (params.stockMode != 0) ? res.stockBufs[p_Stock->id] : res.placeholder;

    cl_mem src = reinterpret_cast<cl_mem>(const_cast<float*>(p_Src));
    cl_mem dst = reinterpret_cast<cl_mem>(p_Dst);

    const size_t local[2] = { 16, 16 };
    const size_t globalF[2] = { static_cast<size_t>((W + 15) / 16) * 16,
                                static_cast<size_t>((H + 15) / 16) * 16 };

    // ---- softening chain (M3): look -> pyramid on the arena -> normalize.
    // Before the stats pass (the parade measures the softened result). Every
    // pass depends on the previous one, and the queue is NOT ours (Resolve
    // hands it in), so we cannot assume it was created in-order. A barrier
    // costs nothing on an in-order queue and is what makes an out-of-order one
    // correct.
    if (wantSoft) {
        const int nLev = halLevelCount(W, H);
        int c = 0;
        error  = clSetKernelArg(res.kLook, c++, sizeof(SpeakParams), &params);
        error |= clSetKernelArg(res.kLook, c++, sizeof(int), &W);
        error |= clSetKernelArg(res.kLook, c++, sizeof(int), &H);
        error |= clSetKernelArg(res.kLook, c++, sizeof(cl_mem), &src);
        error |= clSetKernelArg(res.kLook, c++, sizeof(cl_mem), &res.arena);
        error |= clSetKernelArg(res.kLook, c++, sizeof(cl_mem), &stockBind);
        SpeakCheck(error, "set look args (softening)");
        error = clEnqueueNDRangeKernel(cmdQ, res.kLook, 2, NULL, globalF, local, 0, NULL, NULL);
        SpeakCheck(error, "enqueue look (softening)");
        clEnqueueBarrierWithWaitList(cmdQ, 0, NULL, NULL);

        for (int L = 1; L < nLev; ++L) {
            int sw, sh, so, dw, dh, doff;
            halLevelInfo(W, H, L - 1, sw, sh, so);
            halLevelInfo(W, H, L,     dw, dh, doff);
            int c2 = 0;
            error  = clSetKernelArg(res.kDecimate, c2++, sizeof(int), &sw);
            error |= clSetKernelArg(res.kDecimate, c2++, sizeof(int), &sh);
            error |= clSetKernelArg(res.kDecimate, c2++, sizeof(int), &so);
            error |= clSetKernelArg(res.kDecimate, c2++, sizeof(int), &dw);
            error |= clSetKernelArg(res.kDecimate, c2++, sizeof(int), &dh);
            error |= clSetKernelArg(res.kDecimate, c2++, sizeof(int), &doff);
            error |= clSetKernelArg(res.kDecimate, c2++, sizeof(cl_mem), &res.arena);
            SpeakCheck(error, "set decimate args (softening)");
            const size_t globalL[2] = { static_cast<size_t>((dw + 15) / 16) * 16,
                                        static_cast<size_t>((dh + 15) / 16) * 16 };
            error = clEnqueueNDRangeKernel(cmdQ, res.kDecimate, 2, NULL, globalL, local, 0, NULL, NULL);
            SpeakCheck(error, "enqueue decimate (softening)");
            clEnqueueBarrierWithWaitList(cmdQ, 0, NULL, NULL);
        }

        // Coarse-to-fine accumulate, in place, one octave at a time. The
        // barrier after each level is REQUIRED, not defensive: level L reads
        // level L+1, which the previous dispatch wrote.
        for (int L = nLev - 1; L >= 0; --L) {
            int lw, lh, off, cw, ch, coff;
            halLevelInfo(W, H, L,     lw, lh, off);
            halLevelInfo(W, H, L + 1, cw, ch, coff);
            int c2 = 0;
            error  = clSetKernelArg(res.kAccum, c2++, sizeof(int), &H);
            error |= clSetKernelArg(res.kAccum, c2++, sizeof(int), &L);
            error |= clSetKernelArg(res.kAccum, c2++, sizeof(int), &nLev);
            error |= clSetKernelArg(res.kAccum, c2++, sizeof(float), &kHostHalCoreFall);
            error |= clSetKernelArg(res.kAccum, c2++, sizeof(float), &kHostSoftSkirtFall);
            error |= clSetKernelArg(res.kAccum, c2++, sizeof(int), &lw);
            error |= clSetKernelArg(res.kAccum, c2++, sizeof(int), &lh);
            error |= clSetKernelArg(res.kAccum, c2++, sizeof(int), &off);
            error |= clSetKernelArg(res.kAccum, c2++, sizeof(int), &cw);
            error |= clSetKernelArg(res.kAccum, c2++, sizeof(int), &ch);
            error |= clSetKernelArg(res.kAccum, c2++, sizeof(int), &coff);
            error |= clSetKernelArg(res.kAccum, c2++, sizeof(cl_mem), &res.arena);
            SpeakCheck(error, "set accum args (softening)");
            const size_t globalL[2] = { static_cast<size_t>((lw + 15) / 16) * 16,
                                        static_cast<size_t>((lh + 15) / 16) * 16 };
            error = clEnqueueNDRangeKernel(cmdQ, res.kAccum, 2, NULL, globalL, local, 0, NULL, NULL);
            SpeakCheck(error, "enqueue accum (softening)");
            clEnqueueBarrierWithWaitList(cmdQ, 0, NULL, NULL);
        }

        c = 0;
        error  = clSetKernelArg(res.kNorm, c++, sizeof(int), &W);
        error |= clSetKernelArg(res.kNorm, c++, sizeof(int), &H);
        error |= clSetKernelArg(res.kNorm, c++, sizeof(float), &kHostHalCoreFall);
        error |= clSetKernelArg(res.kNorm, c++, sizeof(float), &kHostSoftSkirtFall);
        error |= clSetKernelArg(res.kNorm, c++, sizeof(cl_mem), &res.arena);
        error |= clSetKernelArg(res.kNorm, c++, sizeof(cl_mem), &res.sscat);
        SpeakCheck(error, "set normalize args (softening)");
        error = clEnqueueNDRangeKernel(cmdQ, res.kNorm, 2, NULL, globalF, local, 0, NULL, NULL);
        SpeakCheck(error, "enqueue normalize (softening)");
        clEnqueueBarrierWithWaitList(cmdQ, 0, NULL, NULL);
    }

    // Zero the stats, then measure the frame only when a scope is showing it.
    // This runs AFTER the softening pass because the density parade measures it.
    const cl_uint zero = 0;
    clEnqueueFillBuffer(cmdQ, res.stats, &zero, sizeof(cl_uint), 0,
                        SPEAK_STATS_UINTS * sizeof(cl_uint), 0, NULL, NULL);
    clEnqueueBarrierWithWaitList(cmdQ, 0, NULL, NULL);
    if (params.scopeHD != 0 || params.scopeDensity != 0) {
        int c = 0;
        error  = clSetKernelArg(res.kStats, c++, sizeof(SpeakParams), &params);
        error |= clSetKernelArg(res.kStats, c++, sizeof(int), &W);
        error |= clSetKernelArg(res.kStats, c++, sizeof(int), &H);
        error |= clSetKernelArg(res.kStats, c++, sizeof(cl_mem), &src);
        error |= clSetKernelArg(res.kStats, c++, sizeof(cl_mem), &res.stats);
        error |= clSetKernelArg(res.kStats, c++, sizeof(cl_mem), &stockBind);
        error |= clSetKernelArg(res.kStats, c++, sizeof(cl_mem), &res.sscat);
        SpeakCheck(error, "set stats args");
        const size_t localH[2]  = { 16, 16 };
        // ceil(W/2) sample threads, not floor(W/2): the kernel indexes x = gid*2
        // and the CPU reference loops x = 0,2,..<W, so an odd W needs (W+1)/2
        // columns. With floor(W/2) this fell exactly one sample column short
        // whenever W = 1 (mod 32), which includes 1921 and 3841.
        const size_t globalH[2] = { static_cast<size_t>(((p_Width  + 1) / 2 + 15) / 16) * 16,
                                    static_cast<size_t>(((p_Height + 1) / 2 + 15) / 16) * 16 };
        error = clEnqueueNDRangeKernel(cmdQ, res.kStats, 2, NULL, globalH, localH, 0, NULL, NULL);
        SpeakCheck(error, "enqueue stats");
        clEnqueueBarrierWithWaitList(cmdQ, 0, NULL, NULL);

        error = clSetKernelArg(res.kMax, 0, sizeof(cl_mem), &res.stats);
        const size_t one[2] = { 1, 1 };
        error |= clEnqueueNDRangeKernel(cmdQ, res.kMax, 2, NULL, one, NULL, 0, NULL, NULL);
        SpeakCheck(error, "enqueue stats-max");
        clEnqueueBarrierWithWaitList(cmdQ, 0, NULL, NULL);
    }

    int c = 0;
    error  = clSetKernelArg(res.k, c++, sizeof(SpeakParams), &params);
    error |= clSetKernelArg(res.k, c++, sizeof(int), &W);
    error |= clSetKernelArg(res.k, c++, sizeof(int), &H);
    error |= clSetKernelArg(res.k, c++, sizeof(cl_mem), &src);
    error |= clSetKernelArg(res.k, c++, sizeof(cl_mem), &dst);
    error |= clSetKernelArg(res.k, c++, sizeof(cl_mem), &res.stats);
    error |= clSetKernelArg(res.k, c++, sizeof(cl_mem), &stockBind);
    error |= clSetKernelArg(res.k, c++, sizeof(cl_mem), &res.sscat);
    SpeakCheck(error, "set args");

    const size_t global[2] = { static_cast<size_t>((p_Width + 15) / 16) * 16,
                               static_cast<size_t>((p_Height + 15) / 16) * 16 };
    error = clEnqueueNDRangeKernel(cmdQ, res.k, 2, NULL, global, local, 0, NULL, NULL);
    SpeakCheck(error, "enqueue");
}
