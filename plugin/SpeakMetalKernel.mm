// Speak — Metal implementation of the film-reconstruction pipeline (macOS).
// Line-by-line port of plugin/speak_core.h; keep the two in sync. Verified by
// test/test_speak_metal.mm against the CPU reference (parity ~2e-5 mean).

#import <Metal/Metal.h>

#include <unordered_map>
#include <mutex>
#include <cstdio>

#include "SpeakParams.h"

static const char* kSpeakKernelSource = R"MSL(

#include <metal_stdlib>
using namespace metal;

// ---- struct layout: IDENTICAL to SpeakParams.h (all 4-byte fields) ----
typedef struct SpeakProfile
{
    float negDmin[3];   float negDmax[3];   float negGamma[3];
    float negToe[3];    float negShoulder[3]; float negSpeed[3];
    float printerLights[3]; float printerMaster;
    float prnDmin[3];   float prnDmax[3];   float prnGamma[3];
    float prnToe[3];    float prnShoulder[3]; float prnSpeed[3];
    float dyeCouple[9]; float subSat[3];    float subSatKnee[3];
    float splitShadow[3]; float splitHigh[3]; float splitPivot; float splitBalance;
    float halAmount;    float halRadius;   float halThresh;
    float grainAmount;  float grainSize;   float grainRough; float grainSoft;
    float grainColor;
    float bloomAmount;  float bloomRadius; float bloomVeil;
    float vignAmount;   float vignField;
    float weaveAmount;  float weaveSpeed;
    float systemGamma;  int residualLUT;    int profileVersion; int _pad0;
} SpeakProfile;

typedef struct SpeakParams
{
    int inputColorSpace; int outputMode; int grainRef; float strength;
    int frameIndex; int viewMode;
    int enableTone; int enableDye; int enableSplit; int enableOptics;
    int scopeHD; int scopeDensity; int scopeVector;
    int enableGrain; int matteSource; float grainMatteFloor;
    int matteKeyMissing;
    int statusStrip; int statusText[28];
    SpeakProfile profile;
    int maskExternal;
    int stockMode; int stockLutSize; int stockPrintSize; float stockPush;
    float stockNegBias; float stockPrintLo; float stockPrintInv;
    float exposure; float sceneWhite; float flickerAmount; float flickerSpeed;
    float soften; float chromaAb;
    int enableHalation; int enableDiffusion; int enableTemporal;
} SpeakParams;

constant float kLog10_2 = 0.301029996f;
constant float k18Gray  = 0.18f;
constant float kPrinterPt = 0.025f;
constant float kLinTiny = 1e-8f;
constant float kKneeMin = 0.05f;
constant float kDI_A = 0.0075f;
constant float kDI_B = 7.0f;
constant float kDI_C = 0.07329248f;
constant float kDI_M = 10.44426855f;
constant float kDI_LIN_CUT = 0.00262409f;
constant float kDI_LOG_CUT = 0.02740668f;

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
// ---- CAMERA LOG INPUTS (M4) — see speak_core.h "CAMERA LOG INPUTS" ----
constant float kLC3_CUT = 0.010591f;
constant float kLC3_A = 5.555556f;
constant float kLC3_B = 0.052272f;
constant float kLC3_C = 0.247190f;
constant float kLC3_D = 0.385537f;
constant float kLC3_E = 5.367655f;
constant float kLC3_F = 0.092809f;
constant float kLC4_A = 2231.82630907f;
constant float kLC4_B = 0.90713587f;
constant float kLC4_C = 0.09286413f;
constant float kLC4_S = 0.11359721f;
constant float kLC4_T = -0.01805700f;
constant float kSL3_CUT = 0.01125f;
constant float kSL3_CODE_CUT = 0.16736099f;
constant float kAPL_R0 = -0.05641088f;
constant float kAPL_RT = 0.01f;
constant float kAPL_SIGMA = 47.28711236f;
constant float kAPL_BETA = 0.00964052f;
constant float kAPL_GAMMA = 0.08550479f;
constant float kAPL_DELTA = 0.69336945f;
constant float kAPL_PT = 0.20855532f;
constant float kBMD_A = 0.08692876f;
constant float kBMD_B = 0.00549407f;
constant float kBMD_C = 0.53001334f;
constant float kBMD_D = 8.28360593f;
constant float kBMD_E = 0.09246575f;
constant float kBMD_LIN_CUT = 0.005f;
constant float kBMD_LOG_CUT = 0.13388378f;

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

constant float kCamToDWG[45] = {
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
constant float kDWGtoCam[45] = {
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
constant float kCamTo709[45] = {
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
constant float kCamLumaY[15] = {
    0.291954f, 0.823841f, -0.115795f,
    0.254524176f, 0.781477733f, -0.0360019091f,
    0.21507582f, 0.885068502f, -0.100144322f,
    0.262700212f, 0.677998072f, 0.0593017165f,
    0.267989407f, 0.832730879f, -0.100720286f };
inline float decodeToLinear(int cs, float v)
{
    if (cs == 0) return diDecode(v);           // DWG/DI
    if (cs == 1) return v <= 0.0f ? 0.0f : pow(v, 2.4f); // Rec.709 g2.4
    if (cs == 3) return acesCctDecode(v);      // ACEScct
    if (cs == 5) return logC3Decode(v);        // ARRI LogC3 (EI 800)
    if (cs == 6) return logC4Decode(v);        // ARRI LogC4
    if (cs == 7) return sLog3Decode(v);        // Sony S-Log3
    if (cs == 8) return appleLogDecode(v);     // Apple Log
    if (cs == 9) return bmdGen5Decode(v);      // Blackmagic Film Gen 5
    return v;                                   // DWG-linear / linear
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

// Integer hash noise in [-1,1] (grain, and the weave/flicker value noise).
// Defined here, ahead of its first user (the exposure stage's flicker).
inline float grainHash(uint ix, uint iy, uint f, uint ch)
{
    uint h = ix * 374761393u + iy * 668265263u + f * 2246822519u + ch * 3266489917u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float(h & 0xFFFFFFu) / 16777215.0f) * 2.0f - 1.0f;
}
// 1-D value noise on the frame-index axis (speak_core.h weaveSmooth1D).
inline float weaveSmooth1D(float t, uint salt)
{
    float tf = floor(t);
    int i0 = int(tf);
    float fr = t - tf;
    float s = fr * fr * (3.0f - 2.0f * fr);
    float n0 = grainHash(uint(i0),     0x5EA7u, 0u, salt);
    float n1 = grainHash(uint(i0 + 1), 0x5EA7u, 0u, salt);
    return n0 + (n1 - n0) * s;
}

// ---- EXPOSURE STAGE (M3) — Highlight Rebuild, Exposure, Flicker; see speak_core.h ----
constant float kRebuildKnee = 0.18f;
constant int   kFlickerOctaves = 3;
inline bool flickerActive(constant SpeakParams& pr)
{
    return (pr.enableTemporal != 0) && (pr.flickerAmount > 0.0f);
}
inline float flickerStops(constant SpeakParams& pr)
{
    if (!flickerActive(pr)) return 0.0f;
    float t = float(pr.frameIndex) * pr.flickerSpeed;
    float s = 0.0f, norm = 0.0f;
    for (int o = 0; o < kFlickerOctaves; ++o) {
        float period = float(1 << (o + 1));
        s += period * weaveSmooth1D(t / period, uint(64 + o));
        norm += period;
    }
    return pr.flickerAmount * s / norm;
}
inline bool exposureActive(constant SpeakParams& pr)
{
    return (pr.strength > 0.0f)
        && ((pr.exposure != 0.0f) || (pr.sceneWhite > 0.0f) || flickerActive(pr));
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
        constant float* yw = kCamLumaY + 3 * (cs - 5);
        Y = yw[0] * r + yw[1] * g + yw[2] * b;
    }
    else              Y = 0.27411851f * r + 0.87363190f * g - 0.14775041f * b;
    float mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    mn = mn < 0.0f ? 0.0f : mn;
    Y = Y < 0.0f ? 0.0f : Y;
    return sqrt(mn * Y);
}
inline void sceneLinear(int cs, float r, float g, float b, float vgain, constant SpeakParams& pr,
                        thread float& lr, thread float& lg, thread float& lb)
{
    lr = decodeToLinear(cs, r);
    lg = decodeToLinear(cs, g);
    lb = decodeToLinear(cs, b);
    if (exposureActive(pr)) {
        float s = clampf(pr.strength, 0.0f, 1.0f);
        if (pr.sceneWhite > 0.0f) {
            float d = rebuildLevel(cs, lr, lg, lb);
            float k = rebuildGain(d, exp2(pr.sceneWhite * s));
            lr *= k; lg *= k; lb *= k;
        }
        float e = exp2((pr.exposure + flickerStops(pr)) * s);
        lr *= e; lg *= e; lb *= e;
    }
    lr = vgain * lr;
    lg = vgain * lg;
    lb = vgain * lb;
}

constant float kDWG_to_XYZ[9] = {
    0.70062239f, 0.14877482f, 0.10105872f,
    0.27411851f, 0.87363190f,-0.14775041f,
   -0.09896291f,-0.13789533f, 1.32591599f };
constant float kXYZ_to_Rec709[9] = {
    3.24045420f,-1.53713850f,-0.49853140f,
   -0.96926600f, 1.87601080f, 0.04155600f,
    0.05564340f,-0.20402590f, 1.05722520f };
inline void mul3(constant float* m, float r, float g, float b,
                 thread float& oR, thread float& oG, thread float& oB)
{
    oR = m[0] * r + m[1] * g + m[2] * b;
    oG = m[3] * r + m[4] * g + m[5] * b;
    oB = m[6] * r + m[7] * g + m[8] * b;
}
inline void gamutToRec709Lin(int cs, float r, float g, float b,
                             thread float& oR, thread float& oG, thread float& oB)
{
    if (cs == 0 || cs == 2) {
        float X, Y, Z;
        mul3(kDWG_to_XYZ, r, g, b, X, Y, Z);
        mul3(kXYZ_to_Rec709, X, Y, Z, oR, oG, oB);
    } else if (cs >= 5) {
        mul3(kCamTo709 + 9 * (cs - 5), r, g, b, oR, oG, oB);
    } else {
        oR = r; oG = g; oB = b;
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
inline float chainDensity(float stops, int ch, constant SpeakProfile& p)
{
    float logH = stops * kLog10_2;
    float Dneg = hdCurve(logH, p.negDmin[ch], p.negDmax[ch], p.negGamma[ch],
                         p.negToe[ch], p.negShoulder[ch], p.negSpeed[ch]);
    float printerOff = (p.printerMaster + p.printerLights[ch]) * kPrinterPt;
    float logHprn = -Dneg + printerOff;
    return hdCurve(logHprn, p.prnDmin[ch], p.prnDmax[ch], p.prnGamma[ch],
                   p.prnToe[ch], p.prnShoulder[ch], p.prnSpeed[ch]);
}
inline float toneChannel(float lin, int ch, constant SpeakProfile& p)
{
    float stops = log2((lin < kLinTiny ? kLinTiny : lin) / k18Gray);
    float Dprn = chainDensity(stops, ch, p);
    float Dref = chainDensity(0.0f, ch, p);
    return k18Gray * pow10f(-(Dprn - Dref));
}

// ---- Stock LUT mode (M2) — see speak_core.h "STOCK LUT MODE" ----
constant float kStock709toDWG[9] = {
    0.56276746f, 0.32351659f, 0.11371596f,
    0.07775464f, 0.74957735f, 0.17266802f,
    0.06466920f, 0.19199869f, 0.74333211f };
constant float kStockDWGto709[9] = {
    1.89861490f,-0.79217618f,-0.10643872f,
   -0.16894879f, 1.48897575f,-0.32002697f,
   -0.12153916f,-0.31567585f, 1.43721501f };
constant float kStockAP1toDWG[9] = {
    0.91467753f, 0.00447906f, 0.08084341f,
    0.03079375f, 0.78450535f, 0.18470090f,
    0.06741276f, 0.08295544f, 0.84963181f };
constant float kStockDWGtoAP1[9] = {
    1.10091538f, 0.00490402f,-0.10581940f,
   -0.02318102f, 1.30457632f,-0.28139529f,
   -0.08508715f,-0.12776392f, 1.21285107f };

inline bool stockActive(constant SpeakParams& pr)
{
    return (pr.stockMode != 0) && (pr.strength > 0.0f);
}
inline void stockToDWG(int cs, float r, float g, float b, thread float& oR, thread float& oG, thread float& oB)
{
    if (cs == 1)      mul3(kStock709toDWG, r, g, b, oR, oG, oB);
    else if (cs == 3) mul3(kStockAP1toDWG, r, g, b, oR, oG, oB);
    else if (cs >= 5) mul3(kCamToDWG + 9 * (cs - 5), r, g, b, oR, oG, oB);
    else { oR = r; oG = g; oB = b; }
}
inline void stockFromDWG(int cs, float r, float g, float b, thread float& oR, thread float& oG, thread float& oB)
{
    if (cs == 1)      mul3(kStockDWGto709, r, g, b, oR, oG, oB);
    else if (cs == 3) mul3(kStockDWGtoAP1, r, g, b, oR, oG, oB);
    else if (cs >= 5) mul3(kDWGtoCam + 9 * (cs - 5), r, g, b, oR, oG, oB);
    else { oR = r; oG = g; oB = b; }
}
inline void stockSlotWeights(float push, thread float* w)
{
    float a = push < 0.0f ? -push : push;
    float t = (a < 2.0f ? a : 2.0f) * 0.5f;
    float s = t * t * (3.0f - 2.0f * t);
    w[0] = push < 0.0f ? s : 0.0f;
    w[1] = 1.0f - s;
    w[2] = push >= 0.0f ? s : 0.0f;
}
inline void stockTetra(device const float* t, int n, float cr, float cg, float cb, thread float* out)
{
    float co[3] = { cr, cg, cb };
    int c[3];
    float f[3];
    for (int k = 0; k < 3; ++k) {
        float v = co[k] > 0.0f ? (co[k] < 1.0f ? co[k] : 1.0f) : 0.0f;
        float p = v * float(n - 1);
        int i = int(p);
        if (i > n - 2) i = n - 2;
        c[k] = i;
        f[k] = p - float(i);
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
inline void stockEval(device const float* lut, constant SpeakParams& pr,
                      float r, float g, float b, thread float& oR, thread float& oG, thread float& oB)
{
    int n = pr.stockLutSize;
    int tab = n * n * n * 3;
    float w[3];
    stockSlotWeights(pr.stockPush, w);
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
        q[c] = (acc[c] + pr.stockNegBias + (pr.profile.printerMaster + pr.profile.printerLights[c]) * kPrinterPt
                - pr.stockPrintLo) * pr.stockPrintInv;
    float d[3];
    stockTetra(lut + 3 * tab, pr.stockPrintSize, q[0], q[1], q[2], d);
    oR = diDecode(d[0]); oG = diDecode(d[1]); oB = diDecode(d[2]);
}
inline void stockLook(device const float* lut, constant SpeakParams& pr,
                      float r, float g, float b, thread float& oR, thread float& oG, thread float& oB)
{
    int cs = pr.inputColorSpace;
    float dr, dg, db, fr, fg, fb;
    stockToDWG(cs, r, g, b, dr, dg, db);
    stockEval(lut, pr, dr, dg, db, fr, fg, fb);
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
#define SPEAK_HAL_MAXLEV     14
#define SPEAK_HAL_MINDIM     8
#define SPEAK_HAL_SIGMA_MIN  0.05f

inline int wfColOf(int x, int W)
{
    int c = x * SPEAK_WF_COLS / (W > 0 ? W : 1);
    return c < 0 ? 0 : (c >= SPEAK_WF_COLS ? SPEAK_WF_COLS - 1 : c);
}
inline int wfRowOf(float D)
{
    int r = int(D / SPEAK_WF_DMAX * SPEAK_WF_ROWS);
    return r < 0 ? 0 : (r >= SPEAK_WF_ROWS ? SPEAK_WF_ROWS - 1 : r);
}
inline int wfIdx(int ch, int col, int row)
{
    return SPEAK_STATS_WF + ch * (SPEAK_WF_COLS * SPEAK_WF_ROWS) + col * SPEAK_WF_ROWS + row;
}

inline int expBinOf(float stops)
{
    int b = int((stops + 6.0f) / 12.0f * SPEAK_EXP_BINS);
    return b < 0 ? 0 : (b >= SPEAK_EXP_BINS ? SPEAK_EXP_BINS - 1 : b);
}
inline float pixelStops(constant SpeakParams& pr, float r, float g, float b)
{
    float lr, lg, lb;
    sceneLinear(pr.inputColorSpace, r, g, b, 1.0f, pr, lr, lg, lb);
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
inline void subtractiveColor(float r, float g, float b, constant SpeakProfile& p,
                             thread float& oR, thread float& oG, thread float& oB)
{
    float DR = density10(r), DG = density10(g), DB = density10(b);
    float Dbar = (DR + DG + DB) * (1.0f / 3.0f);
    float devR = DR - Dbar, devG = DG - Dbar, devB = DB - Dbar;
    float cR = (1.0f + p.subSat[0]) * devR - (p.dyeCouple[1] * devG + p.dyeCouple[2] * devB);
    float cG = (1.0f + p.subSat[1]) * devG - (p.dyeCouple[3] * devR + p.dyeCouple[5] * devB);
    float cB = (1.0f + p.subSat[2]) * devB - (p.dyeCouple[6] * devR + p.dyeCouple[7] * devG);
    float DpR = softCapKnee(Dbar + cR, p.subSatKnee[0]);
    float DpG = softCapKnee(Dbar + cG, p.subSatKnee[1]);
    float DpB = softCapKnee(Dbar + cB, p.subSatKnee[2]);
    oR = pow10f(-DpR); oG = pow10f(-DpG); oB = pow10f(-DpB);
}
inline bool dyeActive(constant SpeakProfile& p)
{
    return p.subSat[0] != 0.0f || p.subSat[1] != 0.0f || p.subSat[2] != 0.0f ||
           p.dyeCouple[1] != 0.0f || p.dyeCouple[2] != 0.0f || p.dyeCouple[3] != 0.0f ||
           p.dyeCouple[5] != 0.0f || p.dyeCouple[6] != 0.0f || p.dyeCouple[7] != 0.0f;
}

inline float smooth01(float t) { t = clampf(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }
inline void splitWeights(float Dbar, constant SpeakProfile& p, thread float& wShadow, thread float& wHigh)
{
    float grayD  = 0.744727f;
    float pivotD = grayD - p.splitPivot * kLog10_2;
    float halfW  = 0.25f + 1.5f * clampf(p.splitBalance, 0.0f, 1.0f);
    float x = (Dbar - pivotD) / halfW;
    wShadow = smooth01(x);
    wHigh   = smooth01(-x);
}
inline void splitTone(float r, float g, float b, constant SpeakProfile& p,
                      thread float& oR, thread float& oG, thread float& oB)
{
    float DR = density10(r), DG = density10(g), DB = density10(b);
    float Dbar = (DR + DG + DB) * (1.0f / 3.0f);
    float wS, wH;
    splitWeights(Dbar, p, wS, wH);
    oR = pow10f(-(DR + wS * p.splitShadow[0] + wH * p.splitHigh[0]));
    oG = pow10f(-(DG + wS * p.splitShadow[1] + wH * p.splitHigh[1]));
    oB = pow10f(-(DB + wS * p.splitShadow[2] + wH * p.splitHigh[2]));
}
inline bool splitActive(constant SpeakProfile& p)
{
    return p.splitShadow[0] != 0.0f || p.splitShadow[1] != 0.0f || p.splitShadow[2] != 0.0f ||
           p.splitHigh[0] != 0.0f || p.splitHigh[1] != 0.0f || p.splitHigh[2] != 0.0f;
}

// ---- HALATION (Phase 4) — see speak_core.h for the physics and the gates ----
constant float kHalWeight[3] = { 1.0f, 0.30f, 0.10f };

inline float halExcess(float lin, float thresh)
{
    float l = lin < 0.0f ? 0.0f : lin;
    return l > thresh ? (l - thresh) : 0.0f;
}
inline float halAmountOf(constant SpeakParams& pr)
{
    return (pr.enableHalation != 0) ? pr.profile.halAmount : 0.0f;
}
inline float halSigmaPx(int H, constant SpeakParams& pr)
{
    float s = pr.profile.halRadius * 0.01f * float(H);
    return s < SPEAK_HAL_SIGMA_MIN ? SPEAK_HAL_SIGMA_MIN : s;
}
inline bool halActive(constant SpeakParams& pr)
{
    return ((pr.enableTone != 0) || (pr.stockMode != 0)) && (pr.strength > 0.0f) && (halAmountOf(pr) > 0.0f);
}

// ---- pyramid geometry (identical arithmetic in all four backends) ----
inline int halLevelCount(int W, int H)
{
    int n = 1, w = W, h = H;
    while (n < SPEAK_HAL_MAXLEV && w > SPEAK_HAL_MINDIM && h > SPEAK_HAL_MINDIM) {
        w = (w + 1) / 2; h = (h + 1) / 2; n++;
    }
    return n;
}
inline void halLevelInfo(int W, int H, int L, thread int& lw, thread int& lh, thread int& off)
{
    int w = W, h = H, o = 0;
    for (int i = 0; i < L; ++i) { o += w * h; w = (w + 1) / 2; h = (h + 1) / 2; }
    lw = w; lh = h; off = o;
}

constant float kHalSigmaC   = 0.645497f;
// Fall rates are ARGUMENTS, passed from the host (kHostHalCoreFall etc.):
// halation and bloom share the pyramid machinery with different profiles
// (speak_core.h). No in-kernel fall constants exist on purpose — a constant
// here that nothing reads would be a knob that cannot fire.
inline float halLevelWeight(int L, float sigmaTarget, float coreFall, float skirtFall)
{
    float s = sigmaTarget < SPEAK_HAL_SIGMA_MIN ? SPEAK_HAL_SIGMA_MIN : sigmaTarget;
    float Lt = log2(s / kHalSigmaC);
    float d = float(L) - Lt;
    return (d <= 0.0f) ? exp2(coreFall * d) : exp2(-skirtFall * d);
}

inline float halFetch(device const float* arena, int off, int lw, int lh, int x, int y, int c)
{
    int xx = x < 0 ? 0 : (x >= lw ? lw - 1 : x);
    int yy = y < 0 ? 0 : (y >= lh ? lh - 1 : y);
    return arena[(off + yy * lw + xx) * 3 + c];
}

constant float kHalDec[4] = { 0.125f, 0.375f, 0.375f, 0.125f };
inline void halDecimatePixel(device const float* arena, int sOff, int sW, int sH,
                             int dx, int dy, thread float* out)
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

// Cubic B-spline read of one level onto a (W,H) grid. B-spline, NOT bilinear and
// NOT Catmull-Rom: it is C2 (bilinear is only C0, and its derivative
// discontinuity at every texel boundary is what made the skirt read as hard
// rectangular BLOCKS), and its weights are non-negative and sum to 1 (so no
// undershoot below zero, and energy is preserved).
inline void halBSpline(float t, thread float* w)
{
    float t2 = t * t, t3 = t2 * t;
    w[0] = (1.0f - 3.0f * t + 3.0f * t2 - t3) * (1.0f / 6.0f);
    w[1] = (4.0f - 6.0f * t2 + 3.0f * t3) * (1.0f / 6.0f);
    w[2] = (1.0f + 3.0f * t + 3.0f * t2 - 3.0f * t3) * (1.0f / 6.0f);
    w[3] = t3 * (1.0f / 6.0f);
}
inline float halSampleLevel(device const float* arena, int off, int lw, int lh,
                            int W, int H, int x, int y, int c)
{
    float fx = (float(x) + 0.5f) * float(lw) / float(W) - 0.5f;
    float fy = (float(y) + 0.5f) * float(lh) / float(H) - 0.5f;
    int x0 = int(floor(fx)), y0 = int(floor(fy));
    float wx[4], wy[4];
    halBSpline(fx - float(x0), wx);
    halBSpline(fy - float(y0), wy);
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
// energy-preserving. Same loop as speak_core.h on every backend.
inline float halWeightSum(int nLev, float sigmaTarget, float coreFall, float skirtFall)
{
    float wsum = 0.0f;
    for (int L = 0; L < nLev; ++L) wsum += halLevelWeight(L, sigmaTarget, coreFall, skirtFall);
    return wsum;
}

// COARSE-TO-FINE ACCUMULATE — one pixel of level L (halAccumPixel in
// speak_core.h):  acc_L = w_L * level_L + upsample_2x(acc_{L+1}), running
// L = nLev-1 down to 0, in place in the arena. acc_0 is then the whole
// (unnormalized) mixture at full resolution.
//
// Going one octave at a time is what fixes the blocky skirt: each step
// interpolates only between ADJACENT samples and is then re-filtered by every
// step below it. It is also strictly CHEAPER — total work sum_L (level L's
// pixels) = 4/3 N, against nLev*N for the old full-res reads.
//
// IN-PLACE SAFETY: a thread reads its OWN (x,y) at level L plus a neighbourhood
// at level L+1 — a DISJOINT arena region, finished by the previous dispatch —
// and writes only its own (x,y) at level L. No thread reads another thread's
// level-L pixel, so in place is safe and no atomics are involved.
//
// The level geometry (both levels' dims + offsets, L and nLev) is passed IN from
// the host rather than recomputed from L in-kernel, exactly as SpeakDecimateKernel
// does and for the same reason: this kernel binds `arena` WRITABLE, and the
// back-to-back halLevelInfo calls were observed to misbehave under that binding.
// The host computes them with the same halLevelInfo, so the two agree by
// construction. `sigmaTarget` stays in-kernel so it cannot drift from the
// normalize pass.
struct HalAccum { int lw, lh, off, cw, ch, coff, L, nLev;
                  float coreFall, skirtFall; int isBloom, _pad; };
inline void halAccumPixel(device const float* arena, constant HalAccum& lv,
                          float sigmaTarget, int x, int y, thread float* out)
{
    float wl = halLevelWeight(lv.L, sigmaTarget, lv.coreFall, lv.skirtFall);
    if (lv.L >= lv.nLev - 1) {                 // the coarsest level: nothing above it
        for (int c = 0; c < 3; ++c) out[c] = wl * halFetch(arena, lv.off, lv.lw, lv.lh, x, y, c);
        return;
    }
    // the coarser level is B-spline-upsampled ONTO LEVEL L's grid: the dst dims
    // handed to halSampleLevel are (lw, lh), NOT (W, H).
    for (int c = 0; c < 3; ++c)
        out[c] = wl * halFetch(arena, lv.off, lv.lw, lv.lh, x, y, c)
               + halSampleLevel(arena, lv.coff, lv.cw, lv.ch, lv.lw, lv.lh, x, y, c);
}

inline void lookLinear(float r, float g, float b,
                       float scatR, float scatG, float scatB,
                       float vgain,
                       constant SpeakParams& pr, device const float* stockLut,
                       thread float& oR, thread float& oG, thread float& oB)
{
    int cs = pr.inputColorSpace;
    // M3: the exposure stage sits between decode and the vignette.
    float lr, lg, lb;
    sceneLinear(cs, r, g, b, vgain, pr, lr, lg, lb);
    float mr = lr, mg = lg, mb = lb;
    if (stockActive(pr)) {
        // Stock LUT mode replaces the spine; re-exposure enters the negative.
        float s = clampf(pr.strength, 0.0f, 1.0f);
        float a = halAmountOf(pr);
        float er = lr, eg = lg, eb = lb;
        if (a > 0.0f) {
            er = lr + a * kHalWeight[0] * scatR;
            eg = lg + a * kHalWeight[1] * scatG;
            eb = lb + a * kHalWeight[2] * scatB;
        }
        float tr, tg, tb;
        stockLook(stockLut, pr, er, eg, eb, tr, tg, tb);
        mr = lerpf(lr, tr, s);
        mg = lerpf(lg, tg, s);
        mb = lerpf(lb, tb, s);
    } else if ((pr.enableTone != 0) && (pr.strength > 0.0f)) {
        float s = clampf(pr.strength, 0.0f, 1.0f);
        float a = halAmountOf(pr);
        // RE-EXPOSURE: the scattered light goes in the CURVE'S ARGUMENT. The dry
        // side of the mix stays lr, not the re-exposed value — see speak_core.h.
        float er = lr, eg = lg, eb = lb;
        if (a > 0.0f) {
            er = lr + a * kHalWeight[0] * scatR;
            eg = lg + a * kHalWeight[1] * scatG;
            eb = lb + a * kHalWeight[2] * scatB;
        }
        mr = lerpf(lr, toneChannel(er, 0, pr.profile), s);
        mg = lerpf(lg, toneChannel(eg, 1, pr.profile), s);
        mb = lerpf(lb, toneChannel(eb, 2, pr.profile), s);
    }
    if ((pr.enableDye != 0) && dyeActive(pr.profile)) subtractiveColor(mr, mg, mb, pr.profile, mr, mg, mb);
    if ((pr.enableSplit != 0) && splitActive(pr.profile)) splitTone(mr, mg, mb, pr.profile, mr, mg, mb);
    oR = mr; oG = mg; oB = mb;
}

// ---- Grain (Phase 4) — see speak_core.h for the physics and the gates ----
constant float kGrainScale = 0.0513f;
constant float kGrainDCap  = 4.0f;

// (grainHash is defined with the exposure stage, its first user.)
// Variance-normalized bilinear value noise (constant variance everywhere —
// plain bilinear has a 4:1 variance ripple that reads as a lattice grid).
inline float grainLattice(float x, float y, float size, uint f, uint ch)
{
    float gx = x / size, gy = y / size;
    int ix = int(floor(gx)), iy = int(floor(gy));
    float tx = gx - float(ix), ty = gy - float(iy);
    float w00 = (1.0f - tx) * (1.0f - ty), w10 = tx * (1.0f - ty);
    float w01 = (1.0f - tx) * ty,          w11 = tx * ty;
    float n = w00 * grainHash(uint(ix),     uint(iy),     f, ch)
            + w10 * grainHash(uint(ix + 1), uint(iy),     f, ch)
            + w01 * grainHash(uint(ix),     uint(iy + 1), f, ch)
            + w11 * grainHash(uint(ix + 1), uint(iy + 1), f, ch);
    float ww = w00 * w00 + w10 * w10 + w01 * w01 + w11 * w11;
    return n / sqrt(ww);
}
// Octave-difference bandpass: kills DC/low-freq blotch; "grain has a size".
inline float grainBand(float x, float y, float sizePx, uint f, uint ch)
{
    return (grainLattice(x, y, sizePx, f, ch) -
            grainLattice(x, y, sizePx * 2.0f, f, ch + 8u)) * 0.70710678f;
}
// Grain shape (M1): equal-power mix of the band with per-pixel noise
// (Roughness, spectrum up) and the band one octave lower (Softness,
// spectrum down). 0/0 returns grainBand bit for bit.
inline float grainField(float x, float y, float sizePx, uint f, uint ch,
                        float rough, float soft)
{
    float nb = grainBand(x, y, sizePx, f, ch);
    if (rough <= 0.0f && soft <= 0.0f) return nb;
    float wr = 0.5f * rough, ws = 0.5f * soft;
    float nr = grainHash(uint(x), uint(y), f, ch + 16u);
    float ns = (grainLattice(x, y, sizePx * 2.0f, f, ch + 24u) -
                grainLattice(x, y, sizePx * 4.0f, f, ch + 32u)) * 0.70710678f;
    return sqrt(1.0f - wr - ws) * nb + sqrt(wr) * nr + sqrt(ws) * ns;
}
inline float grainSizePx(int H, constant SpeakParams& pr)
{
    float s = pr.profile.grainSize * 0.01f * float(H);
    return s < 1.0f ? 1.0f : s;
}
inline bool grainActive(constant SpeakParams& pr)
{
    return (pr.enableGrain != 0) && (pr.profile.grainAmount > 0.0f);
}
// Density-domain grain on the look's working-linear output. `conf` = the
// pixel's INPUT ALPHA (only read when a matte source is active; clamped
// here; a selected-but-unwired key forces it to 0 — the Floor).
inline void applyGrain(thread float& r, thread float& g, thread float& b, float conf,
                       int x, int y, int H, constant SpeakParams& pr)
{
    if (!grainActive(pr)) return;
    float sz = grainSizePx(H, pr);
    float confK = (pr.matteKeyMissing != 0) ? 0.0f : conf;
    float m = (pr.matteSource != 0)
            ? lerpf(clampf(pr.grainMatteFloor, 0.0f, 1.0f), 1.0f, clampf(confK, 0.0f, 1.0f))
            : 1.0f;
    float a = pr.profile.grainAmount * m * kGrainScale;
    if (a <= 0.0f) return;
    uint fr = uint(pr.frameIndex);
    float fx = float(x), fy = float(y);
    // Colour (M1): shared field (salt 48) mixed equal-power into each layer;
    // c = 1 skips the mix (per-channel grain bit for bit).
    float col = pr.profile.grainColor;
    float nm = (col < 1.0f)
             ? grainField(fx, fy, sz, fr, 48u, pr.profile.grainRough, pr.profile.grainSoft)
             : 0.0f;
    for (int c = 0; c < 3; ++c) {
        thread float* ch = (c == 0) ? &r : ((c == 1) ? &g : &b);
        float D = density10(*ch);
        float Dc = D < 0.0f ? 0.0f : (D > kGrainDCap ? kGrainDCap : D);
        float sigmaD = a * sqrt(Dc);
        float n = grainField(fx, fy, sz, fr, uint(c),
                             pr.profile.grainRough, pr.profile.grainSoft);
        if (col < 1.0f) n = sqrt(1.0f - col) * nm + sqrt(col) * n;
        *ch = pow10f(-(D + sigmaD * n));
    }
}

// ---- VIGNETTE (Phase 4) — cos^4, pre-curve; see speak_core.h ----
inline bool vignActive(constant SpeakParams& pr)
{
    return (pr.enableOptics != 0) && (pr.strength > 0.0f)
        && (pr.profile.vignAmount > 0.0f);
}
inline float vignGain(int x, int y, int W, int H, constant SpeakParams& pr)
{
    if (!vignActive(pr)) return 1.0f;
    float a = clampf(pr.profile.vignAmount, 0.0f, 1.0f)
            * clampf(pr.strength, 0.0f, 1.0f);
    float cx = 0.5f * float(W - 1);
    float cy = 0.5f * float(H - 1);
    float dx = float(x) - cx, dy = float(y) - cy;
    float rhd2 = cx * cx + cy * cy;
    float r2 = (dx * dx + dy * dy) / (rhd2 > 0.0f ? rhd2 : 1.0f);
    float tanm = tan(pr.profile.vignField * 0.017453293f);
    float c2 = 1.0f / (1.0f + r2 * tanm * tanm);
    return lerpf(1.0f, c2 * c2, a);
}

// ---- BLOOM (Phase 4) — energy-conserving glare; see speak_core.h ----
inline float bloomAmountOf(constant SpeakParams& pr)
{
    return (pr.enableDiffusion != 0) ? clampf(pr.profile.bloomAmount, 0.0f, 1.0f) : 0.0f;
}
inline bool bloomActive(constant SpeakParams& pr)
{
    return (pr.strength > 0.0f) && (bloomAmountOf(pr) > 0.0f);
}
inline float bloomSigmaPx(int H, constant SpeakParams& pr)
{
    float s = pr.profile.bloomRadius * 0.01f * float(H);
    return s < SPEAK_HAL_SIGMA_MIN ? SPEAK_HAL_SIGMA_MIN : s;
}
inline float bloomFinite(float v)
{
    // see speak_core.h: contain EXR holes / upstream divides to one pixel
    return (v == v && v <= 3.402823e38f && v >= -3.402823e38f) ? v : 0.0f;
}
inline void bloomApplyPixel(thread float& r, thread float& g, thread float& b,
                            float sR, float sG, float sB,
                            constant SpeakParams& pr)
{
    if (!bloomActive(pr)) return;
    float a = bloomAmountOf(pr) * clampf(pr.strength, 0.0f, 1.0f);
    r = lerpf(r, sR, a);
    g = lerpf(g, sG, a);
    b = lerpf(b, sB, a);
}

// ---- SOFTENING (M3) — a small mean-preserving blur of the PRE-GRAIN look; see speak_core.h ----
constant float kSoftRadiusPct = 0.0773f;
constant float kSoftSkirtFall = 3.0f;
constant float kSoftMix       = 0.6f;
inline float softAmountOf(constant SpeakParams& pr)
{
    return (pr.enableDiffusion != 0) ? pr.soften : 0.0f;
}
inline bool softActive(constant SpeakParams& pr)
{
    return (pr.strength > 0.0f) && (softAmountOf(pr) > 0.0f);
}
inline float softSigmaPx(int H)
{
    float s = kSoftRadiusPct * 0.01f * float(H);
    return s < SPEAK_HAL_SIGMA_MIN ? SPEAK_HAL_SIGMA_MIN : s;
}
inline void softApplyPixel(thread float& r, thread float& g, thread float& b,
                           float sR, float sG, float sB,
                           constant SpeakParams& pr)
{
    if (!softActive(pr)) return;
    float a = kSoftMix * softAmountOf(pr) * clampf(pr.strength, 0.0f, 1.0f);
    r = lerpf(r, sR, a);
    g = lerpf(g, sG, a);
    b = lerpf(b, sB, a);
}

// ---- GATE WEAVE sampling (Phase 4) — Catmull-Rom, see speak_core.h.
// (The frame's displacement is computed HOST-side by the same speak_core
// closed form and passed in — it is frame-uniform.)
inline void weaveCRw(float t, thread float* w)
{
    float t2 = t * t, t3 = t2 * t;
    w[0] = -0.5f * t3 + t2 - 0.5f * t;
    w[1] =  1.5f * t3 - 2.5f * t2 + 1.0f;
    w[2] = -1.5f * t3 + 2.0f * t2 + 0.5f * t;
    w[3] =  0.5f * t3 - 0.5f * t2;
}
inline void weaveSamplePixel(device const float* img, int W, int H,
                             float sx, float sy, thread float* out4)
{
    float fx = floor(sx), fy = floor(sy);
    int x0 = int(fx), y0 = int(fy);
    float wx[4], wy[4];
    weaveCRw(sx - fx, wx);
    weaveCRw(sy - fy, wy);
    for (int c = 0; c < 4; ++c) out4[c] = 0.0f;
    for (int j = 0; j < 4; ++j) {
        int yy = y0 - 1 + j;
        int yc = yy < 0 ? 0 : (yy >= H ? H - 1 : yy);
        for (int i = 0; i < 4; ++i) {
            int xx = x0 - 1 + i;
            int xc = xx < 0 ? 0 : (xx >= W ? W - 1 : xx);
            float w = wx[i] * wy[j];
            int o = (yc * W + xc) * 4;
            out4[0] += w * img[o + 0];
            out4[1] += w * img[o + 1];
            out4[2] += w * img[o + 2];
            out4[3] += w * img[o + 3];
        }
    }
    // Alpha is the matte: clamp CR's invented out-of-[0,1] values (RGB keeps
    // the overshoot — that is the sharpness). See speak_core.h.
    out4[3] = out4[3] < 0.0f ? 0.0f : (out4[3] > 1.0f ? 1.0f : out4[3]);
}
// Weave + chromatic aberration (M3): G and alpha at the weave point, R read
// nearer the centre (scaled out), B further out (scaled in). k == 0 is the
// weave-only path. (k is frame-uniform: computed host-side by speak_core's
// closed form, like the weave displacement.)
inline void opticsSamplePixel(device const float* img, int W, int H, int x, int y,
                              float wdx, float wdy, float k, thread float* out4)
{
    float sx = float(x) - wdx, sy = float(y) - wdy;
    weaveSamplePixel(img, W, H, sx, sy, out4);
    if (k == 0.0f) return;
    float dx = float(x) - 0.5f * float(W - 1);
    float dy = float(y) - 0.5f * float(H - 1);
    float o[4];
    weaveSamplePixel(img, W, H, sx - k * dx, sy - k * dy, o);
    out4[0] = o[0];
    weaveSamplePixel(img, W, H, sx + k * dx, sy + k * dy, o);
    out4[2] = o[2];
}

inline float scopeYStops(float inStops, int ch, constant SpeakParams& pr, device const float* stockLut)
{
    float lin = k18Gray * exp2(inStops);
    float outLin = lin;
    if (stockActive(pr)) {
        float s = clampf(pr.strength, 0.0f, 1.0f);
        float o[3];
        stockLook(stockLut, pr, lin, lin, lin, o[0], o[1], o[2]);
        outLin = lerpf(lin, o[ch], s);
    } else if ((pr.enableTone != 0) && (pr.strength > 0.0f)) {
        float s = clampf(pr.strength, 0.0f, 1.0f);
        outLin = lerpf(lin, toneChannel(lin, ch, pr.profile), s);
    }
    return log2((outLin < kLinTiny ? kLinTiny : outLin) / k18Gray);
}

inline bool hdScopePixel(int x, int y, int W, int H, constant SpeakParams& pr, device const float* stockLut,
                         device const uint* stats,
                         thread float& outR, thread float& outG, thread float& outB)
{
    if (pr.scopeHD == 0) return false;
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

    outR = 0.06f; outG = 0.06f; outB = 0.06f;
    if (lx < sc || ly < sc || lx >= panelW - sc || ly >= panelH - sc) {
        outR = 0.30f; outG = 0.30f; outB = 0.30f; return true;
    }
    if (gx < 0 || gy < 0 || gx >= plotW || gy >= plotH) return true;

    float rowStops = 6.0f - 12.0f * (float(gy) / (plotH - 1));
    int gcol0 = int((0.0f + 6.0f) / 12.0f * (plotW - 1) + 0.5f);
    int grow0 = int((6.0f - 0.0f) / 12.0f * (plotH - 1) + 0.5f);
    if (gx == gcol0 || gy == grow0) { outR = 0.24f; outG = 0.24f; outB = 0.24f; return true; }
    if ((gx % (plotW / 6)) == 0 || (gy % (plotH / 6)) == 0) { outR = 0.13f; outG = 0.13f; outB = 0.13f; }

    uint hmax = stats[SPEAK_STATS_HIST_MAX];
    if (hmax > 0u) {
        int hb = expBinOf(-6.0f + 12.0f * (float(gx) / (plotW - 1)));
        float f = float(stats[SPEAK_STATS_HIST_EXP + hb]) / float(hmax);
        int barH = int(sqrt(f) * (plotH * 0.45f) + 0.5f);
        if (gy >= plotH - barH) { outR = 0.16f; outG = 0.19f; outB = 0.24f; }
    }

    int chR[3]; chR[0]=1; chR[1]=0; chR[2]=0;
    int chG[3]; chG[0]=0; chG[1]=1; chG[2]=0;
    int chB[3]; chB[0]=0; chB[1]=0; chB[2]=1;
    for (int ch = 0; ch < 3; ++ch) {
        float inS  = -6.0f + 12.0f * (float(gx)     / (plotW - 1));
        float inS2 = -6.0f + 12.0f * (float(gx + 1) / (plotW - 1));
        float y0 = scopeYStops(inS,  ch, pr, stockLut);
        float y1 = scopeYStops(inS2, ch, pr, stockLut);
        if (y0 > y1) { float tt = y0; y0 = y1; y1 = tt; }
        float lo = y1 < y0 ? y1 : y0, hi = y1 > y0 ? y1 : y0;
        if (rowStops <= hi + 0.09f && rowStops >= lo - 0.09f) {
            outR = 0.10f + 0.85f * chR[ch];
            outG = 0.10f + 0.85f * chG[ch];
            outB = 0.10f + 0.85f * chB[ch];
            return true;
        }
    }
    if (gy >= plotH - 5 * sc && gy < plotH - 1 * sc) {
        int sw = gx / (6 * sc);
        if (gx % (6 * sc) < 4 * sc) {
            if (sw == 0) { outR = 0.95f; outG = 0.10f; outB = 0.10f; return true; }
            if (sw == 1) { outR = 0.10f; outG = 0.95f; outB = 0.10f; return true; }
            if (sw == 2) { outR = 0.10f; outG = 0.10f; outB = 0.95f; return true; }
        }
    }
    return true;
}

inline bool densityScopePixel(int x, int y, int W, int H, constant SpeakParams& pr,
                              device const uint* stats,
                              thread float& outR, thread float& outG, thread float& outB)
{
    if (pr.scopeDensity == 0) return false;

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

    outR = 0.06f; outG = 0.06f; outB = 0.06f;
    if (lx < sc || ly < sc || lx >= panelW - sc || ly >= panelH - sc) {
        outR = 0.30f; outG = 0.30f; outB = 0.30f; return true;
    }
    if (gx < 0 || gy < 0 || gx >= plotW || gy >= plotH) return true;

    int rowGray = int(0.744727f / SPEAK_WF_DMAX * (plotH - 1) + 0.5f);
    if (gy == 0) { outR = 0.35f; outG = 0.35f; outB = 0.35f; return true; }
    if (gy == rowGray) { outR = 0.30f; outG = 0.26f; outB = 0.12f; return true; }

    int chW = plotW / 3;
    int ch = gx / (chW > 0 ? chW : 1);
    if (ch > 2) ch = 2;
    if (gx - ch * chW == 0 && ch > 0) { outR = 0.16f; outG = 0.16f; outB = 0.16f; return true; }

    uint wmax = stats[SPEAK_STATS_WF_MAX];
    if (wmax > 0u) {
        int within = gx - ch * chW;
        int wcol = within * SPEAK_WF_COLS / (chW > 0 ? chW : 1);
        int wrow = gy * SPEAK_WF_ROWS / plotH;
        uint c = stats[wfIdx(ch, wcol < SPEAK_WF_COLS ? wcol : SPEAK_WF_COLS - 1,
                             wrow < SPEAK_WF_ROWS ? wrow : SPEAK_WF_ROWS - 1)];
        if (c > 0u) {
            float inten = sqrt(float(c) / float(wmax));
            float v = 0.12f + 0.88f * (inten > 1.0f ? 1.0f : inten);
            outR = (ch == 0) ? v : 0.05f;
            outG = (ch == 1) ? v : 0.05f;
            outB = (ch == 2) ? v : 0.05f;
        }
    }
    return true;
}

inline void deliverInput(constant SpeakParams& pr, float r, float g, float b,
                         thread float& oR, thread float& oG, thread float& oB)
{
    if (pr.outputMode == 1) {
        int cs = pr.inputColorSpace;
        float lr = decodeToLinear(cs, r);
        float lg = decodeToLinear(cs, g);
        float lb = decodeToLinear(cs, b);
        float rr, rg, rb;
        gamutToRec709Lin(cs, lr, lg, lb, rr, rg, rb);
        rr = rr < 0.0f ? 0.0f : rr;
        rg = rg < 0.0f ? 0.0f : rg;
        rb = rb < 0.0f ? 0.0f : rb;
        oR = encodeFromLinear(1, rr);
        oG = encodeFromLinear(1, rg);
        oB = encodeFromLinear(1, rb);
    } else {
        oR = r; oG = g; oB = b;
    }
}

// ---------------------------------------------------------------------------
// ON-IMAGE TEXT (v1.0, SPEC-1.0 §2) — the status strip and the Setup Guide.
//
// The kernels RASTERIZE, they never compose: the strip's text is written by
// the plugin into SpeakParams.statusText (packed 4 chars/int), so message
// logic lives exactly once, in C++. The guide card is fixed documentation —
// a character grid burned into each backend at build time, so the recipe
// ships inside the plugin and cannot drift from it.
//
// 5x7 glyphs on a 6x9 cell, bit = row*5+col (row 0 top, col 0 left). ASCII
// 32..126 at [0..94]; specials at [95..106] for text codes 1..8, 11, 12, 14,
// 15 = check, middot, emdash, arrow, hline, vline, TL, TR, teeDown, teeUp,
// BL, BR. Line-drawing glyphs (index >= 99) replicate their edge row/col
// into the cell's spacing gap so wires CONNECT; text keeps its kerning.
// Tables generated by the scratch gen_font.py/gen_guide.py masters.
// ---------------------------------------------------------------------------
#define SPEAK_FONT_GLYPHS 107
#define SPEAK_GUIDE_ROWS 27
#define SPEAK_GUIDE_COLS 66
constant ulong kSpeakFontBits[SPEAK_FONT_GLYPHS] = {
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
// Per-row style of the guide card: 0 body, 1 title, 2 dim, 3 the blue
// wire, 4 numbered step.
constant int kSpeakGuideStyle[SPEAK_GUIDE_ROWS] = { 1, 0, 0, 0, 4, 0, 4, 4, 0, 0, 0, 2, 2, 2, 3, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 2, 2 };
constant uchar kSpeakGuideText[SPEAK_GUIDE_ROWS * SPEAK_GUIDE_COLS] = {
    83,80,69,65,75,32,2,32,83,69,84,85,80,32,71,85,73,68,69,32,3,32,
    116,104,101,32,72,117,115,104,4,83,112,101,97,107,32,104,97,110,100,111,102,102,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    72,117,115,104,32,113,117,105,101,116,115,32,116,104,101,32,110,111,105,115,101,32,
    97,116,32,116,104,101,32,70,73,82,83,84,32,110,111,100,101,59,32,83,112,101,
    97,107,32,103,105,118,101,115,32,116,104,101,32,105,109,97,103,101,32,32,32,32,
    105,116,115,32,118,111,105,99,101,32,97,116,32,116,104,101,32,76,65,83,84,46,
    32,67,108,101,97,110,32,101,97,114,108,121,44,32,114,101,99,111,110,115,116,114,
    117,99,116,32,108,97,116,101,46,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    49,32,2,32,79,110,32,72,117,115,104,58,32,116,117,114,110,32,79,78,32,34,
    69,120,112,111,114,116,32,67,108,101,97,110,32,77,97,116,116,101,32,116,111,32,
    65,108,112,104,97,34,44,32,116,104,101,110,32,32,32,32,32,32,32,32,32,32,
    32,32,32,32,114,105,103,104,116,45,99,108,105,99,107,32,116,104,101,32,72,117,
    115,104,32,110,111,100,101,32,4,32,79,70,88,32,65,108,112,104,97,32,4,32,
    69,110,97,98,108,101,46,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    50,32,2,32,68,114,97,103,32,116,104,101,32,66,76,85,69,32,107,101,121,32,
    119,105,114,101,32,102,114,111,109,32,72,117,115,104,32,105,110,116,111,32,83,112,
    101,97,107,39,115,32,107,101,121,32,105,110,112,117,116,46,32,32,32,32,32,32,
    51,32,2,32,79,110,32,83,112,101,97,107,58,32,77,97,116,116,101,32,83,111,
    117,114,99,101,32,4,32,34,75,101,121,32,105,110,112,117,116,34,44,32,69,110,
    97,98,108,101,32,71,114,97,105,110,32,79,78,46,32,32,32,32,32,32,32,32,
    32,32,32,32,70,117,108,108,32,103,114,97,105,110,32,119,104,101,114,101,32,72,
    117,115,104,32,99,108,101,97,110,101,100,32,100,101,101,112,32,40,116,101,120,116,
    117,114,101,32,119,97,115,32,102,108,97,116,116,101,110,101,100,41,59,32,32,32,
    32,32,32,32,77,97,116,116,101,32,70,108,111,111,114,32,119,104,101,114,101,32,
    109,111,116,105,111,110,32,119,97,115,32,112,114,111,116,101,99,116,101,100,32,40,
    114,101,97,108,32,110,111,105,115,101,32,115,117,114,118,105,118,101,100,41,46,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    7,5,5,5,5,5,5,8,32,32,32,32,32,32,32,32,32,32,7,5,5,5,
    5,5,5,5,5,5,5,5,5,8,32,32,32,32,32,32,32,32,32,32,7,5,
    5,5,5,5,5,5,8,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    6,32,72,117,115,104,32,6,5,5,5,5,5,5,5,5,5,5,6,32,121,111,
    117,114,32,103,114,97,100,101,32,6,5,5,5,5,5,5,5,5,5,5,6,32,
    83,112,101,97,107,32,6,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    14,5,5,11,5,5,5,15,32,32,32,32,32,32,32,32,32,32,14,5,5,5,
    5,5,5,5,5,5,5,5,5,15,32,32,32,32,32,32,32,32,32,32,14,5,
    5,11,5,5,5,5,15,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,32,14,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,32,75,69,
    89,32,40,98,108,117,101,32,119,105,114,101,41,32,5,5,5,5,5,5,5,5,
    5,15,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    84,104,101,32,116,104,114,101,101,32,115,101,116,117,112,115,58,32,32,32,32,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,103,114,97,105,110,32,115,104,97,112,101,100,32,98,121,32,116,104,101,32,
    109,97,116,116,101,32,32,32,32,77,97,116,116,101,32,83,111,117,114,99,101,58,
    32,75,101,121,32,105,110,112,117,116,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,117,110,105,102,111,114,109,32,103,114,97,105,110,44,32,110,111,32,119,105,
    114,101,115,32,32,32,32,32,32,77,97,116,116,101,32,83,111,117,114,99,101,58,
    32,79,102,102,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,110,111,32,103,114,97,105,110,44,32,105,109,97,103,101,32,117,110,116,111,
    117,99,104,101,100,32,32,32,32,69,110,97,98,108,101,32,71,114,97,105,110,32,
    111,102,102,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    84,104,101,32,111,110,101,32,114,117,108,101,58,32,108,101,97,118,101,32,72,117,
    115,104,39,115,32,101,120,112,111,114,116,32,79,70,70,32,117,110,108,101,115,115,
    32,83,112,101,97,107,32,99,111,110,115,117,109,101,115,32,105,116,46,32,32,32,
    65,110,121,32,97,99,116,105,118,101,32,109,97,116,116,101,32,115,111,117,114,99,
    101,32,105,115,32,67,79,78,83,85,77,69,68,32,104,101,114,101,58,32,83,112,
    101,97,107,39,115,32,111,117,116,112,117,116,32,97,108,112,104,97,32,32,32,32,
    103,111,101,115,32,111,112,97,113,117,101,44,32,115,111,32,116,104,101,32,109,97,
    116,116,101,32,110,101,118,101,114,32,114,105,100,101,115,32,112,97,115,116,32,116,
    104,105,115,32,110,111,100,101,46,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,32,
    84,104,105,115,32,99,97,114,100,32,105,115,32,100,114,97,119,110,32,98,121,32,
    116,104,101,32,114,101,110,100,101,114,32,107,101,114,110,101,108,32,105,116,115,101,
    108,102,44,32,115,111,32,105,116,32,99,97,110,110,111,116,32,32,32,32,32,32,
    100,114,105,102,116,32,102,114,111,109,32,116,104,101,32,112,108,117,103,105,110,32,
    105,116,32,115,104,105,112,115,32,119,105,116,104,46,32,86,105,101,119,32,4,32,
    82,101,115,117,108,116,32,116,111,32,103,114,97,100,101,46,32,32,32,32,32,32,
};

inline int fontIndexOf(int c)
{
    if (c >= 32 && c < 127) return c - 32;
    if (c >= 1 && c <= 8)   return 94 + c;   // check middot emdash arrow hline vline TL TR
    if (c == 11 || c == 12) return 92 + c;   // teeDown teeUp
    if (c == 14 || c == 15) return 91 + c;   // BL BR
    return 0;                                // anything else draws as space
}

// One glyph-cell sample: is (cellRow 0..8, cellCol 0..5) of char c lit?
inline bool fontBit(int c, int cellRow, int cellCol)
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

inline int statusCharAt(constant SpeakParams& pr, int k)
{
    return (pr.statusText[k >> 2] >> ((k & 3) * 8)) & 0xFF;
}
inline int statusLen(constant SpeakParams& pr)
{
    for (int k = 0; k < 112; ++k) if (statusCharAt(pr, k) == 0) return k;
    return 112;
}

// The one-line status strip (SPEC-1.0 §2): bottom-left, panel chrome like
// the scopes — same scale rule, same palette, pinned through the weave by
// the same overlay pass. Returns true when (x,y) belongs to the strip.
inline bool statusStripPixel(int x, int y, int W, int H, constant SpeakParams& pr,
                             thread float& outR, thread float& outG, thread float& outB)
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

// The Setup Guide view (SPEC-1.0 §2): the Hush->Speak recipe rendered by the
// render kernel itself. Pure function of (x,y,W,H) — trivially parity-safe.
inline void guidePixel(int x, int y, int W, int H,
                     thread float& outR, thread float& outG, thread float& outB)
{
    const int yd = H - 1 - y;
    const int gw = SPEAK_GUIDE_COLS * 6, gh = SPEAK_GUIDE_ROWS * 9;
    int gsc = (W * 92 / 100) / gw;                 // integer scale, ~92% fit
    const int vs = (H * 92 / 100) / gh;
    if (vs < gsc) gsc = vs;
    if (gsc < 1) gsc = 1;
    const int x0 = (W - gw * gsc) / 2, y0 = (H - gh * gsc) / 2;
    outR = outG = outB = 0.045f;                   // the card
    const int lx = x - x0, ly = yd - y0;
    if (lx < 0 || ly < 0 || lx >= gw * gsc || ly >= gh * gsc) return;
    const int col = lx / (6 * gsc), row = ly / (9 * gsc);
    if (col >= SPEAK_GUIDE_COLS || row >= SPEAK_GUIDE_ROWS) return;
    const int c = (int)kSpeakGuideText[row * SPEAK_GUIDE_COLS + col];
    if (!fontBit(c, (ly - row * 9 * gsc) / gsc, (lx - col * 6 * gsc) / gsc)) return;
    const int st = kSpeakGuideStyle[row];
    if      (st == 1) { outR = outG = outB = 0.95f; }                 // title
    else if (st == 2) { outR = outG = outB = 0.55f; }                 // dim
    else if (st == 3) { outR = 0.30f; outG = 0.55f; outB = 0.98f; }   // the blue wire
    else if (st == 4) { outR = 0.95f; outG = 0.82f; outB = 0.55f; }   // steps
    else              { outR = outG = outB = 0.78f; }                 // body
}

inline void processPixel(float r, float g, float b, float srcA,
                         float scatR, float scatG, float scatB,
                         float softR, float softG, float softB,
                         float bloomR, float bloomG, float bloomB,
                         int x, int y, int W, int H,
                         constant SpeakParams& pr, device const uint* stats,
                         device const float* stockLut,
                         int drawScopes,
                         thread float& outR, thread float& outG, thread float& outB)
{
    int cs = pr.inputColorSpace;
    bool toneOn = (pr.enableTone != 0) && (pr.strength > 0.0f);
    bool stockOn = stockActive(pr);
    bool dyeOn = (pr.enableDye != 0) && dyeActive(pr.profile);
    bool splitOn = (pr.enableSplit != 0) && splitActive(pr.profile);
    bool grainOn = grainActive(pr);
    bool bloomOn = bloomActive(pr);
    bool vignOn = vignActive(pr);
    bool expOn = exposureActive(pr);
    bool softOn = softActive(pr);
    bool bake = (pr.outputMode == 1);
    if (!toneOn && !stockOn && !dyeOn && !splitOn && !grainOn && !bloomOn && !vignOn &&
        !expOn && !softOn && !bake) {
        outR = r; outG = g; outB = b;
    } else {
        float mr, mg, mb;
        lookLinear(r, g, b, scatR, scatG, scatB, vignGain(x, y, W, H, pr),
                   pr, stockLut, mr, mg, mb);
        softApplyPixel(mr, mg, mb, softR, softG, softB, pr);
        applyGrain(mr, mg, mb, srcA, x, y, H, pr);
        bloomApplyPixel(mr, mg, mb, bloomR, bloomG, bloomB, pr);
        if (bake) {
            float rr, rg, rb;
            gamutToRec709Lin(cs, mr, mg, mb, rr, rg, rb);
            rr = rr < 0.0f ? 0.0f : rr;
            rg = rg < 0.0f ? 0.0f : rg;
            rb = rb < 0.0f ? 0.0f : rb;
            outR = encodeFromLinear(1, rr);
            outG = encodeFromLinear(1, rg);
            outB = encodeFromLinear(1, rb);
        } else {
            outR = encodeFromLinear(cs, mr);
            outG = encodeFromLinear(cs, mg);
            outB = encodeFromLinear(cs, mb);
        }
    }
    if (pr.viewMode == 2 || (pr.viewMode == 1 && x < W / 2))
        deliverInput(pr, r, g, b, outR, outG, outB);

    // Isolated-scatter view: the ACTUAL injected re-exposure a * w_c * S_c,
    // delivered through the SAME output transform as the picture. Deliberately
    // NOT auto-normalized — see speak_core.h.
    if (pr.viewMode == 3) {
        float a = halAmountOf(pr);
        float on = (toneOn || stockOn) ? 1.0f : 0.0f;
        float sr = on * a * kHalWeight[0] * scatR;
        float sg = on * a * kHalWeight[1] * scatG;
        float sb = on * a * kHalWeight[2] * scatB;
        if (bake) {
            float rr, rg, rb;
            gamutToRec709Lin(cs, sr, sg, sb, rr, rg, rb);
            sr = rr < 0.0f ? 0.0f : rr;
            sg = rg < 0.0f ? 0.0f : rg;
            sb = rb < 0.0f ? 0.0f : rb;
            outR = encodeFromLinear(1, sr);
            outG = encodeFromLinear(1, sg);
            outB = encodeFromLinear(1, sb);
        } else {
            outR = encodeFromLinear(cs, sr);
            outG = encodeFromLinear(cs, sg);
            outB = encodeFromLinear(cs, sb);
        }
    }

    // Isolated-grain view: 18% gray + the EXACT grain increment this pixel
    // received, through the same output transform. Never auto-gained.
    if (pr.viewMode == 4) {
        float pr0, pg0, pb0, pr1, pg1, pb1;
        lookLinear(r, g, b, scatR, scatG, scatB, vignGain(x, y, W, H, pr),
                   pr, stockLut, pr0, pg0, pb0);
        softApplyPixel(pr0, pg0, pb0, softR, softG, softB, pr);
        pr1 = pr0; pg1 = pg0; pb1 = pb0;
        applyGrain(pr1, pg1, pb1, srcA, x, y, H, pr);
        float gr = k18Gray + (pr1 - pr0);
        float gg = k18Gray + (pg1 - pg0);
        float gb = k18Gray + (pb1 - pb0);
        if (bake) {
            float rr, rg, rb;
            gamutToRec709Lin(cs, gr, gg, gb, rr, rg, rb);
            gr = rr < 0.0f ? 0.0f : rr;
            gg = rg < 0.0f ? 0.0f : rg;
            gb = rb < 0.0f ? 0.0f : rb;
            outR = encodeFromLinear(1, gr);
            outG = encodeFromLinear(1, gg);
            outB = encodeFromLinear(1, gb);
        } else {
            gr = gr < 0.0f ? 0.0f : gr;
            gg = gg < 0.0f ? 0.0f : gg;
            gb = gb < 0.0f ? 0.0f : gb;
            outR = encodeFromLinear(cs, gr);
            outG = encodeFromLinear(cs, gg);
            outB = encodeFromLinear(cs, gb);
        }
    }

    // Isolated-bloom view: gray + the SIGNED delta (out - look); the borrow
    // at sources is negative, the halo positive — see speak_core.h.
    if (pr.viewMode == 5) {
        float lr0, lg0, lb0, lr1, lg1, lb1;
        lookLinear(r, g, b, scatR, scatG, scatB, vignGain(x, y, W, H, pr),
                   pr, stockLut, lr0, lg0, lb0);
        softApplyPixel(lr0, lg0, lb0, softR, softG, softB, pr);
        applyGrain(lr0, lg0, lb0, srcA, x, y, H, pr);
        lr1 = lr0; lg1 = lg0; lb1 = lb0;
        bloomApplyPixel(lr1, lg1, lb1, bloomR, bloomG, bloomB, pr);
        float gr = k18Gray + (lr1 - lr0);
        float gg = k18Gray + (lg1 - lg0);
        float gb = k18Gray + (lb1 - lb0);
        if (bake) {
            float rr, rg, rb;
            gamutToRec709Lin(cs, gr, gg, gb, rr, rg, rb);
            gr = rr < 0.0f ? 0.0f : rr;
            gg = rg < 0.0f ? 0.0f : rg;
            gb = rb < 0.0f ? 0.0f : rb;
            outR = encodeFromLinear(1, gr);
            outG = encodeFromLinear(1, gg);
            outB = encodeFromLinear(1, gb);
        } else {
            gr = gr < 0.0f ? 0.0f : gr;
            gg = gg < 0.0f ? 0.0f : gg;
            gb = gb < 0.0f ? 0.0f : gb;
            outR = encodeFromLinear(cs, gr);
            outG = encodeFromLinear(cs, gg);
            outB = encodeFromLinear(cs, gb);
        }
    }

    // The Setup Guide view (v1.0, SPEC-1.0 S2): the recipe card, drawn by
    // the kernel itself; the strip and scopes overlay it below (chrome).
    if (pr.viewMode == 6)
        guidePixel(x, y, W, H, outR, outG, outB);

    if (drawScopes != 0) {
        float sr, sg, sb;
        if (hdScopePixel(x, y, W, H, pr, stockLut, stats, sr, sg, sb)) { outR = sr; outG = sg; outB = sb; }
        if (densityScopePixel(x, y, W, H, pr, stats, sr, sg, sb)) { outR = sr; outG = sg; outB = sb; }
        if (statusStripPixel(x, y, W, H, pr, sr, sg, sb)) { outR = sr; outG = sg; outB = sb; }
    }
}

// The scatter pyramid, mirroring buildHalScatter in speak_core.h. Four passes:
//   excess (full res, level 0)
//   -> decimate  (one dispatch per level, L = 1..nLev-1, fine to coarse)
//   -> accum     (one dispatch per level, L = nLev-1..0, coarse to fine, in place)
//   -> normalize (full res)
// Atomics-free by construction: the decimation is order-independent and the
// accumulate is per-pixel with a disjoint read of the level above.

// Level 0 of the arena: the per-channel scene-linear highlight excess.
// THRESHOLD BEFORE DECIMATION — mean(max(0, l-t)) != max(0, mean(l)-t).
kernel void SpeakExcessKernel(constant SpeakParams& p [[buffer(0)]],
                              constant int& W [[buffer(1)]],
                              constant int& H [[buffer(2)]],
                              device const float* src [[buffer(3)]],
                              device float* arena [[buffer(4)]],
                              uint2 gid [[thread_position_in_grid]])
{
    if ((int)gid.x >= W || (int)gid.y >= H) return;
    int x = int(gid.x), y = int(gid.y);
    int cs = p.inputColorSpace;
    float th = p.profile.halThresh;
    int i = (y * W + x) * 4;
    int o = (y * W + x) * 3;
    // vignette first: light the lens never delivered cannot halate; the
    // exposure stage before it (M3)
    float vg = vignGain(x, y, W, H, p);
    float lr, lg, lb;
    sceneLinear(cs, src[i + 0], src[i + 1], src[i + 2], vg, p, lr, lg, lb);
    arena[o + 0] = halExcess(lr, th);
    arena[o + 1] = halExcess(lg, th);
    arena[o + 2] = halExcess(lb, th);
}

// One octave: level L-1 -> level L. Dispatched once per level, on level L's grid.
//
// The source/dest geometry is passed IN rather than recomputed from L in-kernel.
// That mirrors buildHalScatter, which likewise hoists halLevelInfo out of the
// pixel loop, and it keeps the only writable-arena kernel free of the two
// back-to-back halLevelInfo calls whose results a writable `arena` binding was
// observed to disturb (levels above the threadgroup size came out reading the
// wrong octave; the read-only debug twin of this kernel computed them
// correctly). Host and kernel therefore agree by construction.
struct HalLevel { int sw, sh, so, dw, dh, doff; };
kernel void SpeakDecimateKernel(constant HalLevel& lv [[buffer(0)]],
                                device float* arena [[buffer(1)]],
                                uint2 gid [[thread_position_in_grid]])
{
    if ((int)gid.x >= lv.dw || (int)gid.y >= lv.dh) return;
    int x = int(gid.x), y = int(gid.y);
    float v[3];
    halDecimatePixel(arena, lv.so, lv.sw, lv.sh, x, y, v);
    int o = (lv.doff + y * lv.dw + x) * 3;
    arena[o + 0] = v[0]; arena[o + 1] = v[1]; arena[o + 2] = v[2];
}

// One octave of the coarse-to-fine accumulate, IN PLACE in the arena.
// Dispatched once per level, from nLev-1 down to 0, on THAT LEVEL's grid, with a
// barrier between levels: level L reads level L+1, written by the previous
// dispatch. Mirrors buildHalScatter's accumulate loop.
kernel void SpeakAccumKernel(constant SpeakParams& p [[buffer(0)]],
                             constant int& H [[buffer(1)]],
                             constant HalAccum& lv [[buffer(2)]],
                             device float* arena [[buffer(3)]],
                             uint2 gid [[thread_position_in_grid]])
{
    if ((int)gid.x >= lv.lw || (int)gid.y >= lv.lh) return;
    int x = int(gid.x), y = int(gid.y);
    // isBloom selects the pyramid: 0 halation, 1 bloom, 2 softening (M3)
    float sig = (lv.isBloom == 1) ? bloomSigmaPx(H, p)
              : ((lv.isBloom == 2) ? softSigmaPx(H) : halSigmaPx(H, p));
    float v[3];
    halAccumPixel(arena, lv, sig, x, y, v);
    int o = (lv.off + y * lv.lw + x) * 3;
    arena[o + 0] = v[0]; arena[o + 1] = v[1]; arena[o + 2] = v[2];
}

// Normalize level 0 of the accumulated arena into the scatter plane:
// sum(w) = 1 => energy preserved. `inv` is recomputed here rather than passed in
// from the host so it uses the very same in-kernel halLevelWeight the accumulate
// used — a host-side sum through a different exp2/log2 would drift the whole
// scatter field by a scale parity would then charge to the pyramid.
// `norm.isBloom` selects the profile; the veil share and its weight are
// computed IN-KERNEL from the same halWeightSum the accumulate used, so no
// host-side exp2 can drift the scale (the same reason inv lives here).
struct HalNorm { float coreFall, skirtFall; int isBloom, _pad; };
kernel void SpeakNormalizeKernel(constant SpeakParams& p [[buffer(0)]],
                                 constant int& W [[buffer(1)]],
                                 constant int& H [[buffer(2)]],
                                 constant HalNorm& norm [[buffer(3)]],
                                 device const float* arena [[buffer(4)]],
                                 device float* scat [[buffer(5)]],
                                 device const float* meanC [[buffer(6)]],
                                 uint2 gid [[thread_position_in_grid]])
{
    if ((int)gid.x >= W || (int)gid.y >= H) return;
    int x = int(gid.x), y = int(gid.y);
    int nLev = halLevelCount(W, H);
    // isBloom: 0 halation, 1 bloom (the only one with a veil), 2 softening (M3)
    float sig = (norm.isBloom == 1) ? bloomSigmaPx(H, p)
              : ((norm.isBloom == 2) ? softSigmaPx(H) : halSigmaPx(H, p));
    float base = halWeightSum(nLev, sig, norm.coreFall, norm.skirtFall);
    float veil = 0.0f;
    if (norm.isBloom == 1) {
        float v = clampf(p.profile.bloomVeil, 0.0f, 0.9f);
        if (v > 0.0f) veil = v / (1.0f - v) * base;
    }
    float inv = 1.0f / (base + veil);
    int o = (y * W + x) * 3;
    // meanC is only READ for bloom: halation and softening bind a placeholder
    // whose contents are undefined, and 0 * NaN is NaN — the guard is the
    // fix, not the zero veil.
    float a0 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    if (norm.isBloom == 1) { a0 = veil * meanC[0]; a1 = veil * meanC[1]; a2 = veil * meanC[2]; }
    scat[o + 0] = (arena[o + 0] + a0) * inv;
    scat[o + 1] = (arena[o + 1] + a1) * inv;
    scat[o + 2] = (arena[o + 2] + a2) * inv;
}

// Scope measurement pass: bin the frame on a stride-2 grid. Integer atomics are
// order-independent, so the counts are identical on every backend.
//
// `scat` is only DEREFERENCED when the host actually built it (same condition as
// speakFrame's `hal`); when halation is skipped a small placeholder buffer is
// bound, so the guard is load-bearing, not just a mirror of the core's null test.
kernel void SpeakStatsKernel(constant SpeakParams& p [[buffer(0)]],
                             constant int& W [[buffer(1)]],
                             constant int& H [[buffer(2)]],
                             device const float* src [[buffer(3)]],
                             device atomic_uint* stats [[buffer(4)]],
                             device const float* scat [[buffer(5)]],
                             device const float* bscat [[buffer(6)]],
                             device const float* stockLut [[buffer(7)]],
                             device const float* sscat [[buffer(8)]],
                             uint2 gid [[thread_position_in_grid]])
{
    int x = int(gid.x) * 2, y = int(gid.y) * 2;
    if (x >= W || y >= H) return;
    int i = (y * W + x) * 4;
    int j = (y * W + x) * 3;
    if (p.scopeHD != 0) {
        int bin = expBinOf(pixelStops(p, src[i + 0], src[i + 1], src[i + 2]));
        atomic_fetch_add_explicit(&stats[SPEAK_STATS_HIST_EXP + bin], 1u, memory_order_relaxed);
    }
    if (p.scopeDensity != 0) {
        bool hal = halActive(p) || (p.viewMode == 3);
        float sR = 0.0f, sG = 0.0f, sB = 0.0f;
        if (hal) { sR = scat[j + 0]; sG = scat[j + 1]; sB = scat[j + 2]; }
        float mr, mg, mb;
        lookLinear(src[i + 0], src[i + 1], src[i + 2], sR, sG, sB,
                   vignGain(x, y, W, H, p), p, stockLut, mr, mg, mb);
        // Softening, grain and bloom are part of the result, so the parade
        // measures them (G17's rule; sscat / bscat are only dereferenced when
        // the host built them).
        if (softActive(p))
            softApplyPixel(mr, mg, mb, sscat[j + 0], sscat[j + 1], sscat[j + 2], p);
        applyGrain(mr, mg, mb, src[i + 3], x, y, H, p);
        if (bloomActive(p))
            bloomApplyPixel(mr, mg, mb, bscat[j + 0], bscat[j + 1], bscat[j + 2], p);
        int col = wfColOf(x, W);
        atomic_fetch_add_explicit(&stats[wfIdx(0, col, wfRowOf(density10(mr)))], 1u, memory_order_relaxed);
        atomic_fetch_add_explicit(&stats[wfIdx(1, col, wfRowOf(density10(mg)))], 1u, memory_order_relaxed);
        atomic_fetch_add_explicit(&stats[wfIdx(2, col, wfRowOf(density10(mb)))], 1u, memory_order_relaxed);
    }
}

kernel void SpeakStatsMaxKernel(device uint* stats [[buffer(0)]])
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

kernel void SpeakKernel(constant SpeakParams& p [[buffer(0)]],
                        constant int& W [[buffer(1)]],
                        constant int& H [[buffer(2)]],
                        device const float* src [[buffer(3)]],
                        device float* dst [[buffer(4)]],
                        device const uint* stats [[buffer(5)]],
                        device const float* scat [[buffer(6)]],
                        device const float* bscat [[buffer(7)]],
                        constant int& drawScopes [[buffer(8)]],
                        device const float* stockLut [[buffer(9)]],
                        device const float* sscat [[buffer(10)]],
                        uint2 gid [[thread_position_in_grid]])
{
    if ((int)gid.x >= W || (int)gid.y >= H) return;
    int x = int(gid.x), y = int(gid.y);
    int i = (y * W + x) * 4;
    int j = (y * W + x) * 3;
    bool hal = halActive(p) || (p.viewMode == 3);
    float sR = 0.0f, sG = 0.0f, sB = 0.0f;
    if (hal) { sR = scat[j + 0]; sG = scat[j + 1]; sB = scat[j + 2]; }
    float fR = 0.0f, fG = 0.0f, fB = 0.0f;
    if (softActive(p)) { fR = sscat[j + 0]; fG = sscat[j + 1]; fB = sscat[j + 2]; }
    bool blm = bloomActive(p) || (p.viewMode == 5);
    float bR = 0.0f, bG = 0.0f, bB = 0.0f;
    if (blm && bloomActive(p)) { bR = bscat[j + 0]; bG = bscat[j + 1]; bB = bscat[j + 2]; }
    float oR, oG, oB;
    processPixel(src[i + 0], src[i + 1], src[i + 2], src[i + 3], sR, sG, sB,
                 fR, fG, fB, bR, bG, bB, x, y, W, H, p, stats, stockLut, drawScopes, oR, oG, oB);
    dst[i + 0] = oR; dst[i + 1] = oG; dst[i + 2] = oB; dst[i + 3] = p.maskExternal ? 1.0f : src[i + 3];
}

// A LOOK field into arena level 0. stage 0: the look WITHOUT grain — the
// field Softening blurs (M3). stage 1: the look's working-linear output
// (softening and grain included) — the field bloom scatters. Mirrors
// speakFrame's two lookBuf passes; the main kernel RECOMPUTES the same values
// per pixel, so they cannot disagree.
kernel void SpeakLookKernel(constant SpeakParams& p [[buffer(0)]],
                            constant int& W [[buffer(1)]],
                            constant int& H [[buffer(2)]],
                            device const float* src [[buffer(3)]],
                            device const float* scat [[buffer(4)]],
                            device float* arena [[buffer(5)]],
                            device const float* stockLut [[buffer(6)]],
                            constant int& stage [[buffer(7)]],
                            device const float* sscat [[buffer(8)]],
                            uint2 gid [[thread_position_in_grid]])
{
    if ((int)gid.x >= W || (int)gid.y >= H) return;
    int x = int(gid.x), y = int(gid.y);
    int i = (y * W + x) * 4;
    int j = (y * W + x) * 3;
    bool hal = halActive(p) || (p.viewMode == 3);
    float sR = 0.0f, sG = 0.0f, sB = 0.0f;
    if (hal) { sR = scat[j + 0]; sG = scat[j + 1]; sB = scat[j + 2]; }
    float lr, lg, lb;
    lookLinear(src[i + 0], src[i + 1], src[i + 2], sR, sG, sB,
               vignGain(x, y, W, H, p), p, stockLut, lr, lg, lb);
    if (stage == 0) {   // the softening source: no grain; finite-guarded like bloom's (speak_core.h)
        arena[j + 0] = bloomFinite(lr); arena[j + 1] = bloomFinite(lg); arena[j + 2] = bloomFinite(lb);
        return;
    }
    if (softActive(p))
        softApplyPixel(lr, lg, lb, sscat[j + 0], sscat[j + 1], sscat[j + 2], p);
    applyGrain(lr, lg, lb, src[i + 3], x, y, H, p);
    // One non-finite pixel must stay ONE pixel: unguarded, the pyramid mean
    // and the veil term spread it to the whole frame (speak_core.h
    // bloomFinite has the measurement).
    arena[j + 0] = bloomFinite(lr); arena[j + 1] = bloomFinite(lg); arena[j + 2] = bloomFinite(lb);
}

// The veil's source: the frame mean, computed by ONE thread over the coarsest
// level (geometry passed in, like the other level kernels). ~96 reads;
// atomics-free by construction.
struct BloomMean { int cw, ch, coff, _pad; };
kernel void SpeakBloomMeanKernel(constant BloomMean& bm [[buffer(0)]],
                                 device const float* arena [[buffer(1)]],
                                 device float* meanC [[buffer(2)]],
                                 uint2 gid [[thread_position_in_grid]])
{
    if (gid.x != 0 || gid.y != 0) return;
    float m0 = 0.0f, m1 = 0.0f, m2 = 0.0f;
    for (int y = 0; y < bm.ch; ++y)
        for (int x = 0; x < bm.cw; ++x) {
            int o = (bm.coff + y * bm.cw + x) * 3;
            m0 += arena[o + 0]; m1 += arena[o + 1]; m2 += arena[o + 2];
        }
    float invN = 1.0f / (float(bm.cw) * float(bm.ch));
    meanC[0] = m0 * invN; meanC[1] = m1 * invN; meanC[2] = m2 * invN;
}

// The gate displaces the finished picture as one rigid sub-pixel move (all
// four channels: the matte rides with the pixels it describes), R and B
// additionally scaled about the centre by the chromatic aberration (M3).
struct WeaveDispC { float dx, dy, caK, _pad; };
kernel void SpeakWeaveKernel(constant int& W [[buffer(0)]],
                             constant int& H [[buffer(1)]],
                             constant WeaveDispC& d [[buffer(2)]],
                             device const float* pre [[buffer(3)]],
                             device float* dst [[buffer(4)]],
                             uint2 gid [[thread_position_in_grid]])
{
    if ((int)gid.x >= W || (int)gid.y >= H) return;
    int x = int(gid.x), y = int(gid.y);
    float out4[4];
    opticsSamplePixel(pre, W, H, x, y, d.dx, d.dy, d.caK, out4);
    int i = (y * W + x) * 4;
    dst[i + 0] = out4[0]; dst[i + 1] = out4[1]; dst[i + 2] = out4[2]; dst[i + 3] = out4[3];
}

// Scopes on top of the displaced picture — panel chrome does not weave.
kernel void SpeakScopeOverlayKernel(constant SpeakParams& p [[buffer(0)]],
                                    constant int& W [[buffer(1)]],
                                    constant int& H [[buffer(2)]],
                                    device const uint* stats [[buffer(3)]],
                                    device float* dst [[buffer(4)]],
                                    device const float* stockLut [[buffer(5)]],
                                    uint2 gid [[thread_position_in_grid]])
{
    if ((int)gid.x >= W || (int)gid.y >= H) return;
    int x = int(gid.x), y = int(gid.y);
    float sr, sg, sb;
    int i = (y * W + x) * 4;
    if (hdScopePixel(x, y, W, H, p, stockLut, stats, sr, sg, sb)) {
        dst[i + 0] = sr; dst[i + 1] = sg; dst[i + 2] = sb;
    }
    if (densityScopePixel(x, y, W, H, p, stats, sr, sg, sb)) {
        dst[i + 0] = sr; dst[i + 1] = sg; dst[i + 2] = sb;
    }
    if (statusStripPixel(x, y, W, H, p, sr, sg, sb)) {
        dst[i + 0] = sr; dst[i + 1] = sg; dst[i + 2] = sb;
    }
}
)MSL";

// ---------------------------------------------------------------------------
// Host side
// ---------------------------------------------------------------------------

// ---- halation host mirrors of speak_core.h (kept textually parallel) ----
// Per-level geometry handed to SpeakDecimateKernel / SpeakAccumKernel (layout
// must match the HalLevel / HalAccum structs declared in the MSL source above;
// all fields 4 bytes).
struct HalLevel { int sw, sh, so, dw, dh, doff; };
struct HalAccum { int lw, lh, off, cw, ch, coff, L, nLev;
                  float coreFall, skirtFall; int isBloom, _pad; };
struct HalNorm  { float coreFall, skirtFall; int isBloom, _pad; };
struct BloomMean { int cw, ch, coff, _pad; };
struct WeaveDispC { float dx, dy, caK, _pad; };
static const float kHostHalCoreFall   = 3.0f;   // == kHalCoreFall in-kernel
static const float kHostHalSkirtFall  = 1.0f;
static const float kHostBloomSkirtFall = 0.5f;
static const float kHostSoftSkirtFall  = 3.0f;  // == kSoftSkirtFall in-kernel (M3)
static const float kHostCACornerPct    = 0.3f;  // == speak_core.h kCACornerPct (M3)

static int halLevelCount(int W, int H)
{
    int n = 1, w = W, h = H;
    while (n < SPEAK_HAL_MAXLEV && w > SPEAK_HAL_MINDIM && h > SPEAK_HAL_MINDIM) {
        w = (w + 1) / 2; h = (h + 1) / 2; n++;
    }
    return n;
}
static void halLevelInfo(int W, int H, int L, int& lw, int& lh, int& off)
{
    int w = W, h = H, o = 0;
    for (int i = 0; i < L; ++i) { o += w * h; w = (w + 1) / 2; h = (h + 1) / 2; }
    lw = w; lh = h; off = o;
}
static int halArenaPixels(int W, int H)
{
    int lw, lh, off;
    const int n = halLevelCount(W, H);
    halLevelInfo(W, H, n, lw, lh, off);   // offset just past the last level
    return off;
}
static float halAmountOf(const SpeakParams& pr)
{
    return (pr.enableHalation != 0) ? pr.profile.halAmount : 0.0f;
}
static bool halActive(const SpeakParams& pr)
{
    return ((pr.enableTone != 0) || (pr.stockMode != 0)) && (pr.strength > 0.0f) && (halAmountOf(pr) > 0.0f);
}
static float hostClampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float bloomAmountOf(const SpeakParams& pr)
{
    return (pr.enableDiffusion != 0) ? hostClampf(pr.profile.bloomAmount, 0.0f, 1.0f) : 0.0f;
}
static bool bloomActive(const SpeakParams& pr)
{
    return (pr.strength > 0.0f) && (bloomAmountOf(pr) > 0.0f);
}
// ---- gate weave, host side: the displacement is frame-uniform, so it is
// computed here with speak_core.h's exact closed form and passed to the
// kernel (textually parallel copies below).
static bool weaveActive(const SpeakParams& pr)
{
    return (pr.enableTemporal != 0) && (pr.strength > 0.0f)
        && (pr.profile.weaveAmount > 0.0f)
        && (pr.viewMode == SPEAK_VIEW_RESULT);
}
static float hostGrainHash(uint32_t ix, uint32_t iy, uint32_t f, uint32_t ch)
{
    uint32_t h = ix * 374761393u + iy * 668265263u + f * 2246822519u + ch * 3266489917u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (static_cast<float>(h & 0xFFFFFFu) / 16777215.0f) * 2.0f - 1.0f;
}
static float hostWeaveSmooth1D(float t, uint32_t salt)
{
    const float tf = std::floor(t);
    const int i0 = static_cast<int>(tf);
    const float fr = t - tf;
    const float sm = fr * fr * (3.0f - 2.0f * fr);
    const float n0 = hostGrainHash(static_cast<uint32_t>(i0),     0x5EA7u, 0u, salt);
    const float n1 = hostGrainHash(static_cast<uint32_t>(i0 + 1), 0x5EA7u, 0u, salt);
    return n0 + (n1 - n0) * sm;
}
static void hostWeaveDisp(const SpeakParams& pr, int H, float& dx, float& dy)
{
    dx = 0.0f; dy = 0.0f;
    if (!weaveActive(pr)) return;
    const float amp = pr.profile.weaveAmount * 0.01f * static_cast<float>(H)
                    * hostClampf(pr.strength, 0.0f, 1.0f);
    const float speed = pr.profile.weaveSpeed > 0.0f ? pr.profile.weaveSpeed : 1.0f;
    const float t = static_cast<float>(pr.frameIndex) * speed;
    float sx = 0.0f, sy = 0.0f, norm = 0.0f;
    for (int o = 0; o < 6; ++o) {                       // kWeaveOctaves
        const float period = static_cast<float>(1 << (o + 1));
        const float a = period;
        sx += a * hostWeaveSmooth1D(t / period, static_cast<uint32_t>(2 * o));
        sy += a * hostWeaveSmooth1D(t / period, static_cast<uint32_t>(2 * o + 1));
        norm += a;
    }
    dx = amp * sx / norm;
    dy = amp * 1.4f * sy / norm;
}
// ---- M3 host mirrors: softening's enable, and the chromatic aberration's
// frame-uniform radial scale (speak_core.h caActive / caScale, textually).
static bool softActive(const SpeakParams& pr)
{
    return (pr.strength > 0.0f) && (((pr.enableDiffusion != 0) ? pr.soften : 0.0f) > 0.0f);
}
static bool caActive(const SpeakParams& pr)
{
    return (pr.enableOptics != 0) && (pr.strength > 0.0f)
        && (pr.chromaAb > 0.0f)
        && (pr.viewMode == SPEAK_VIEW_RESULT);
}
static float hostCAScale(int W, int H, const SpeakParams& pr)
{
    if (!caActive(pr)) return 0.0f;
    const float cx = 0.5f * static_cast<float>(W - 1);
    const float cy = 0.5f * static_cast<float>(H - 1);
    const float rhd = std::sqrt(cx * cx + cy * cy);
    return kHostCACornerPct * 0.01f * static_cast<float>(H) * pr.chromaAb
         * hostClampf(pr.strength, 0.0f, 1.0f) / rhd;
}

struct SpeakRes {
    id<MTLComputePipelineState> main = nil;
    id<MTLComputePipelineState> stats = nil;
    id<MTLComputePipelineState> statsMax = nil;
    id<MTLComputePipelineState> excess = nil;
    id<MTLComputePipelineState> decimate = nil;
    id<MTLComputePipelineState> accum = nil;
    id<MTLComputePipelineState> normalize = nil;
    id<MTLComputePipelineState> look = nil;
    id<MTLComputePipelineState> bloomMean = nil;
    id<MTLComputePipelineState> weave = nil;
    id<MTLComputePipelineState> scopeOverlay = nil;
    id<MTLBuffer> statsBuf = nil;
    // The scatter buffers are SIZE-DEPENDENT (unlike statsBuf, whose layout is
    // fixed): the host hands us proxy and full-res frames through the SAME queue,
    // so the allocated length must be tracked and grown or the first
    // proxy->full-res switch is a buffer overrun.
    id<MTLBuffer> arenaBuf = nil;
    size_t arenaFloats = 0;
    id<MTLBuffer> scatBuf = nil;
    size_t scatFloats = 0;
    id<MTLBuffer> bloomScatBuf = nil;
    size_t bloomScatFloats = 0;
    id<MTLBuffer> bloomMeanBuf = nil;
    id<MTLBuffer> softScatBuf = nil;    // M3 softening: the normalized small blur
    size_t softScatFloats = 0;
    id<MTLBuffer> preBuf = nil;         // weave / CA: the pre-displacement picture
    size_t preFloats = 0;
    // Bound wherever a real buffer is skipped (scat, bloom scat, the veil
    // mean), so every kernel gets a VALID binding (a null binding crashes).
    // Every read of it is behind the same condition the host used to skip —
    // including the normalize kernel's meanC, which is guarded on isBloom
    // precisely because 0 * undefined-contents could be NaN.
    id<MTLBuffer> nullBuf = nil;
    // Stock LUT mode: one device copy per loaded stock (SpeakStockTables.id),
    // uploaded the first time that stock renders on this queue — never per frame.
    std::unordered_map<int, id<MTLBuffer> > stockBufs;
};
static std::mutex s_speakMutex;
static std::unordered_map<void*, SpeakRes> s_speakPipe;

void RunMetalSpeak(void* p_CmdQ, int p_Width, int p_Height,
                   const SpeakParams& p_Params, const float* p_Src, float* p_Dst,
                   const SpeakStockTables* p_Stock)
{
    id<MTLCommandQueue> queue = static_cast<id<MTLCommandQueue> >(p_CmdQ);
    id<MTLDevice> device = queue.device;

    SpeakRes res;
    {
        std::lock_guard<std::mutex> lock(s_speakMutex);
        SpeakRes& r = s_speakPipe[p_CmdQ];
        if (r.main == nil) {
            NSError* err = nil;
            MTLCompileOptions* options = [MTLCompileOptions new];
#if defined(MAC_OS_VERSION_15_0) && MAC_OS_X_VERSION_MAX_ALLOWED >= MAC_OS_VERSION_15_0
            if (@available(macOS 15.0, *)) { options.mathMode = MTLMathModeFast; } else
#endif
            {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
                options.fastMathEnabled = YES;
#pragma clang diagnostic pop
            }
            id<MTLLibrary> lib = [device newLibraryWithSource:@(kSpeakKernelSource) options:options error:&err];
            if (!lib) {
                fprintf(stderr, "Speak: Metal compile failed: %s\n", err.localizedDescription.UTF8String);
                return;
            }
            id<MTLFunction> fn = [lib newFunctionWithName:@"SpeakKernel"];
            r.main = [device newComputePipelineStateWithFunction:fn error:&err];
            id<MTLFunction> fs = [lib newFunctionWithName:@"SpeakStatsKernel"];
            r.stats = [device newComputePipelineStateWithFunction:fs error:&err];
            id<MTLFunction> fm = [lib newFunctionWithName:@"SpeakStatsMaxKernel"];
            r.statsMax = [device newComputePipelineStateWithFunction:fm error:&err];
            id<MTLFunction> fe = [lib newFunctionWithName:@"SpeakExcessKernel"];
            r.excess = [device newComputePipelineStateWithFunction:fe error:&err];
            id<MTLFunction> fd = [lib newFunctionWithName:@"SpeakDecimateKernel"];
            r.decimate = [device newComputePipelineStateWithFunction:fd error:&err];
            id<MTLFunction> fa = [lib newFunctionWithName:@"SpeakAccumKernel"];
            r.accum = [device newComputePipelineStateWithFunction:fa error:&err];
            id<MTLFunction> fnm = [lib newFunctionWithName:@"SpeakNormalizeKernel"];
            r.normalize = [device newComputePipelineStateWithFunction:fnm error:&err];
            id<MTLFunction> fl = [lib newFunctionWithName:@"SpeakLookKernel"];
            r.look = [device newComputePipelineStateWithFunction:fl error:&err];
            id<MTLFunction> fbm = [lib newFunctionWithName:@"SpeakBloomMeanKernel"];
            r.bloomMean = [device newComputePipelineStateWithFunction:fbm error:&err];
            id<MTLFunction> fw = [lib newFunctionWithName:@"SpeakWeaveKernel"];
            r.weave = [device newComputePipelineStateWithFunction:fw error:&err];
            id<MTLFunction> fso = [lib newFunctionWithName:@"SpeakScopeOverlayKernel"];
            r.scopeOverlay = [device newComputePipelineStateWithFunction:fso error:&err];
            if (!r.main || !r.stats || !r.statsMax ||
                !r.excess || !r.decimate || !r.accum || !r.normalize ||
                !r.look || !r.bloomMean || !r.weave || !r.scopeOverlay) {
                fprintf(stderr, "Speak: pipeline failed\n"); return;
            }
        }
        if (r.statsBuf == nil)
            r.statsBuf = [device newBufferWithLength:(SPEAK_STATS_UINTS * sizeof(uint32_t))
                                             options:MTLResourceStorageModePrivate];
        if (r.nullBuf == nil)
            r.nullBuf = [device newBufferWithLength:(4 * sizeof(float))
                                            options:MTLResourceStorageModePrivate];
        // Skip the whole scatter chain when halation is inactive (mirrors
        // speakFrame's `hal`): the identity path stays bit-exact AND free.
        const bool wantHalAlloc = halActive(p_Params) || (p_Params.viewMode == SPEAK_VIEW_SCATTER);
        const bool wantBloomAlloc = bloomActive(p_Params);
        const bool wantSoftAlloc = softActive(p_Params);
        if (wantHalAlloc || wantBloomAlloc || wantSoftAlloc) {
            // softening and bloom reuse the ARENA sequentially (each pyramid's
            // content is dead after its normalize), so one arena serves all three.
            const size_t needArena = static_cast<size_t>(halArenaPixels(p_Width, p_Height)) * 3;
            if (r.arenaBuf == nil || r.arenaFloats < needArena) {
                if (r.arenaBuf) [r.arenaBuf release];   // non-ARC file: grow paths must release
                r.arenaBuf = [device newBufferWithLength:(needArena * sizeof(float))
                                                 options:MTLResourceStorageModePrivate];
                r.arenaFloats = needArena;
            }
            if (!r.arenaBuf) { fprintf(stderr, "Speak: arena alloc failed\n"); return; }
        }
        if (wantHalAlloc) {
            const size_t needScat = static_cast<size_t>(p_Width) * p_Height * 3;
            if (r.scatBuf == nil || r.scatFloats < needScat) {
                if (r.scatBuf) [r.scatBuf release];
                r.scatBuf = [device newBufferWithLength:(needScat * sizeof(float))
                                                options:MTLResourceStorageModePrivate];
                r.scatFloats = needScat;
            }
            if (!r.scatBuf) { fprintf(stderr, "Speak: scatter alloc failed\n"); return; }
        }
        if (wantBloomAlloc) {
            const size_t needScat = static_cast<size_t>(p_Width) * p_Height * 3;
            if (r.bloomScatBuf == nil || r.bloomScatFloats < needScat) {
                if (r.bloomScatBuf) [r.bloomScatBuf release];
                r.bloomScatBuf = [device newBufferWithLength:(needScat * sizeof(float))
                                                     options:MTLResourceStorageModePrivate];
                r.bloomScatFloats = needScat;
            }
            if (r.bloomMeanBuf == nil)
                r.bloomMeanBuf = [device newBufferWithLength:(4 * sizeof(float))
                                                     options:MTLResourceStorageModePrivate];
            if (!r.bloomScatBuf || !r.bloomMeanBuf) { fprintf(stderr, "Speak: bloom alloc failed\n"); return; }
        }
        if (wantSoftAlloc) {
            const size_t needScat = static_cast<size_t>(p_Width) * p_Height * 3;
            if (r.softScatBuf == nil || r.softScatFloats < needScat) {
                if (r.softScatBuf) [r.softScatBuf release];
                r.softScatBuf = [device newBufferWithLength:(needScat * sizeof(float))
                                                    options:MTLResourceStorageModePrivate];
                r.softScatFloats = needScat;
            }
            if (!r.softScatBuf) { fprintf(stderr, "Speak: softening alloc failed\n"); return; }
        }
        if (weaveActive(p_Params) || caActive(p_Params)) {
            const size_t needPre = static_cast<size_t>(p_Width) * p_Height * 4;
            if (r.preBuf == nil || r.preFloats < needPre) {
                if (r.preBuf) [r.preBuf release];
                r.preBuf = [device newBufferWithLength:(needPre * sizeof(float))
                                               options:MTLResourceStorageModePrivate];
                r.preFloats = needPre;
            }
            if (!r.preBuf) { fprintf(stderr, "Speak: weave alloc failed\n"); return; }
        }
        if (p_Params.stockMode != 0) {
            id<MTLBuffer>& sb = r.stockBufs[p_Stock->id];
            if (sb == nil)
                sb = [device newBufferWithBytes:p_Stock->data
                                         length:(static_cast<size_t>(p_Stock->floats) * sizeof(float))
                                        options:MTLResourceStorageModeShared];
            if (sb == nil) { fprintf(stderr, "Speak: stock table upload failed\n"); return; }
        }
        res = r;
    }
    id<MTLBuffer> stockBind = (p_Params.stockMode != 0) ? res.stockBufs[p_Stock->id] : res.nullBuf;

    SpeakParams params = p_Params;
    int W = p_Width, H = p_Height;
    id<MTLBuffer> src = reinterpret_cast<id<MTLBuffer> >(const_cast<float*>(p_Src));
    id<MTLBuffer> dst = reinterpret_cast<id<MTLBuffer> >(p_Dst);

    id<MTLCommandBuffer> cmdBuf = [queue commandBuffer];
    cmdBuf.label = @"Speak";

    // Measure the frame only when a scope is actually showing it.
    const bool wantStats = (params.scopeHD != 0) || (params.scopeDensity != 0);
    {
        id<MTLBlitCommandEncoder> blit = [cmdBuf blitCommandEncoder];
        [blit fillBuffer:res.statsBuf range:NSMakeRange(0, SPEAK_STATS_UINTS * sizeof(uint32_t)) value:0];
        [blit endEncoding];
    }

    id<MTLComputeCommandEncoder> enc = [cmdBuf computeCommandEncoder];
    const MTLSize tg = MTLSizeMake(16, 16, 1);

    // The scatter pyramid must exist BEFORE the stats pass — the density parade
    // measures the HALATED result (a scatter-blind scope is a bug parity cannot
    // catch, because all four backends would agree on the same wrong parade).
    const bool wantHal = halActive(params) || (params.viewMode == SPEAK_VIEW_SCATTER);
    id<MTLBuffer> scatBind = wantHal ? res.scatBuf : res.nullBuf;
    if (wantHal) {
        const MTLSize full = MTLSizeMake((p_Width + 15) / 16, (p_Height + 15) / 16, 1);
        [enc setComputePipelineState:res.excess];
        [enc setBytes:&params length:sizeof(SpeakParams) atIndex:0];
        [enc setBytes:&W length:sizeof(int) atIndex:1];
        [enc setBytes:&H length:sizeof(int) atIndex:2];
        [enc setBuffer:src offset:0 atIndex:3];
        [enc setBuffer:res.arenaBuf offset:0 atIndex:4];
        [enc dispatchThreadgroups:full threadsPerThreadgroup:tg];
        [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];

        const int nLev = halLevelCount(W, H);
        for (int L = 1; L < nLev; ++L) {
            HalLevel lv;
            halLevelInfo(W, H, L - 1, lv.sw, lv.sh, lv.so);
            halLevelInfo(W, H, L,     lv.dw, lv.dh, lv.doff);
            [enc setComputePipelineState:res.decimate];
            [enc setBytes:&lv length:sizeof(HalLevel) atIndex:0];
            [enc setBuffer:res.arenaBuf offset:0 atIndex:1];
            // the grid is THIS level's dims
            [enc dispatchThreadgroups:MTLSizeMake((lv.dw + 15) / 16, (lv.dh + 15) / 16, 1)
                threadsPerThreadgroup:tg];
            [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];   // level L-1 -> L
        }

        // Coarse-to-fine accumulate, in place, one octave at a time — one
        // dispatch per level on THAT LEVEL's grid. The barrier between levels is
        // REQUIRED: level L reads the neighbourhood of level L+1 that the
        // previous dispatch just wrote.
        for (int L = nLev - 1; L >= 0; --L) {
            HalAccum lv;
            halLevelInfo(W, H, L, lv.lw, lv.lh, lv.off);
            if (L < nLev - 1) halLevelInfo(W, H, L + 1, lv.cw, lv.ch, lv.coff);
            else              { lv.cw = 0; lv.ch = 0; lv.coff = 0; }   // unread: no level above
            lv.L = L; lv.nLev = nLev;
            lv.coreFall = kHostHalCoreFall; lv.skirtFall = kHostHalSkirtFall;
            lv.isBloom = 0; lv._pad = 0;
            [enc setComputePipelineState:res.accum];
            [enc setBytes:&params length:sizeof(SpeakParams) atIndex:0];
            [enc setBytes:&H length:sizeof(int) atIndex:1];
            [enc setBytes:&lv length:sizeof(HalAccum) atIndex:2];
            [enc setBuffer:res.arenaBuf offset:0 atIndex:3];
            [enc dispatchThreadgroups:MTLSizeMake((lv.lw + 15) / 16, (lv.lh + 15) / 16, 1)
                threadsPerThreadgroup:tg];
            [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];   // level L+1 -> L
        }

        HalNorm hn; hn.coreFall = kHostHalCoreFall; hn.skirtFall = kHostHalSkirtFall;
        hn.isBloom = 0; hn._pad = 0;
        [enc setComputePipelineState:res.normalize];
        [enc setBytes:&params length:sizeof(SpeakParams) atIndex:0];
        [enc setBytes:&W length:sizeof(int) atIndex:1];
        [enc setBytes:&H length:sizeof(int) atIndex:2];
        [enc setBytes:&hn length:sizeof(HalNorm) atIndex:3];
        [enc setBuffer:res.arenaBuf offset:0 atIndex:4];
        [enc setBuffer:res.scatBuf offset:0 atIndex:5];
        [enc setBuffer:res.nullBuf offset:0 atIndex:6];   // no veil for halation
        [enc dispatchThreadgroups:full threadsPerThreadgroup:tg];
        [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];
    }

    // ---- softening chain (M3): pre-grain look -> pyramid on the arena ->
    // normalize. Before bloom (bloom's field is the softened look) and before
    // the stats pass (the parade measures the softened result).
    const bool wantSoft = softActive(params);
    id<MTLBuffer> sscatBind = wantSoft ? res.softScatBuf : res.nullBuf;
    if (wantSoft) {
        const MTLSize full = MTLSizeMake((p_Width + 15) / 16, (p_Height + 15) / 16, 1);
        const int stage0 = 0;
        [enc setComputePipelineState:res.look];
        [enc setBytes:&params length:sizeof(SpeakParams) atIndex:0];
        [enc setBytes:&W length:sizeof(int) atIndex:1];
        [enc setBytes:&H length:sizeof(int) atIndex:2];
        [enc setBuffer:src offset:0 atIndex:3];
        [enc setBuffer:scatBind offset:0 atIndex:4];
        [enc setBuffer:res.arenaBuf offset:0 atIndex:5];
        [enc setBuffer:stockBind offset:0 atIndex:6];
        [enc setBytes:&stage0 length:sizeof(int) atIndex:7];
        [enc setBuffer:res.nullBuf offset:0 atIndex:8];   // unread at stage 0
        [enc dispatchThreadgroups:full threadsPerThreadgroup:tg];
        [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];

        const int nLev = halLevelCount(W, H);
        for (int L = 1; L < nLev; ++L) {
            HalLevel lv;
            halLevelInfo(W, H, L - 1, lv.sw, lv.sh, lv.so);
            halLevelInfo(W, H, L,     lv.dw, lv.dh, lv.doff);
            [enc setComputePipelineState:res.decimate];
            [enc setBytes:&lv length:sizeof(HalLevel) atIndex:0];
            [enc setBuffer:res.arenaBuf offset:0 atIndex:1];
            [enc dispatchThreadgroups:MTLSizeMake((lv.dw + 15) / 16, (lv.dh + 15) / 16, 1)
                threadsPerThreadgroup:tg];
            [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];
        }
        for (int L = nLev - 1; L >= 0; --L) {
            HalAccum lv;
            halLevelInfo(W, H, L, lv.lw, lv.lh, lv.off);
            if (L < nLev - 1) halLevelInfo(W, H, L + 1, lv.cw, lv.ch, lv.coff);
            else              { lv.cw = 0; lv.ch = 0; lv.coff = 0; }
            lv.L = L; lv.nLev = nLev;
            lv.coreFall = kHostHalCoreFall; lv.skirtFall = kHostSoftSkirtFall;
            lv.isBloom = 2; lv._pad = 0;
            [enc setComputePipelineState:res.accum];
            [enc setBytes:&params length:sizeof(SpeakParams) atIndex:0];
            [enc setBytes:&H length:sizeof(int) atIndex:1];
            [enc setBytes:&lv length:sizeof(HalAccum) atIndex:2];
            [enc setBuffer:res.arenaBuf offset:0 atIndex:3];
            [enc dispatchThreadgroups:MTLSizeMake((lv.lw + 15) / 16, (lv.lh + 15) / 16, 1)
                threadsPerThreadgroup:tg];
            [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];
        }
        HalNorm sn; sn.coreFall = kHostHalCoreFall; sn.skirtFall = kHostSoftSkirtFall;
        sn.isBloom = 2; sn._pad = 0;
        [enc setComputePipelineState:res.normalize];
        [enc setBytes:&params length:sizeof(SpeakParams) atIndex:0];
        [enc setBytes:&W length:sizeof(int) atIndex:1];
        [enc setBytes:&H length:sizeof(int) atIndex:2];
        [enc setBytes:&sn length:sizeof(HalNorm) atIndex:3];
        [enc setBuffer:res.arenaBuf offset:0 atIndex:4];
        [enc setBuffer:res.softScatBuf offset:0 atIndex:5];
        [enc setBuffer:res.nullBuf offset:0 atIndex:6];   // no veil for softening
        [enc dispatchThreadgroups:full threadsPerThreadgroup:tg];
        [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];
    }

    // ---- bloom chain: look field -> pyramid on the arena -> mean -> normalize.
    // The parade measures bloom, so this must complete BEFORE the stats pass
    // (the same ordering rule the halation chain established).
    const bool wantBloom = bloomActive(params);
    id<MTLBuffer> bscatBind = wantBloom ? res.bloomScatBuf : res.nullBuf;
    if (wantBloom) {
        const MTLSize full = MTLSizeMake((p_Width + 15) / 16, (p_Height + 15) / 16, 1);
        const int stage1 = 1;
        [enc setComputePipelineState:res.look];
        [enc setBytes:&params length:sizeof(SpeakParams) atIndex:0];
        [enc setBytes:&W length:sizeof(int) atIndex:1];
        [enc setBytes:&H length:sizeof(int) atIndex:2];
        [enc setBuffer:src offset:0 atIndex:3];
        [enc setBuffer:scatBind offset:0 atIndex:4];
        [enc setBuffer:res.arenaBuf offset:0 atIndex:5];
        [enc setBuffer:stockBind offset:0 atIndex:6];
        [enc setBytes:&stage1 length:sizeof(int) atIndex:7];
        [enc setBuffer:sscatBind offset:0 atIndex:8];
        [enc dispatchThreadgroups:full threadsPerThreadgroup:tg];
        [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];

        const int nLev = halLevelCount(W, H);
        for (int L = 1; L < nLev; ++L) {
            HalLevel lv;
            halLevelInfo(W, H, L - 1, lv.sw, lv.sh, lv.so);
            halLevelInfo(W, H, L,     lv.dw, lv.dh, lv.doff);
            [enc setComputePipelineState:res.decimate];
            [enc setBytes:&lv length:sizeof(HalLevel) atIndex:0];
            [enc setBuffer:res.arenaBuf offset:0 atIndex:1];
            [enc dispatchThreadgroups:MTLSizeMake((lv.dw + 15) / 16, (lv.dh + 15) / 16, 1)
                threadsPerThreadgroup:tg];
            [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];
        }

        // the frame mean BEFORE the in-place accumulate overwrites the levels
        BloomMean bm; halLevelInfo(W, H, nLev - 1, bm.cw, bm.ch, bm.coff); bm._pad = 0;
        [enc setComputePipelineState:res.bloomMean];
        [enc setBytes:&bm length:sizeof(BloomMean) atIndex:0];
        [enc setBuffer:res.arenaBuf offset:0 atIndex:1];
        [enc setBuffer:res.bloomMeanBuf offset:0 atIndex:2];
        [enc dispatchThreadgroups:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
        [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];

        for (int L = nLev - 1; L >= 0; --L) {
            HalAccum lv;
            halLevelInfo(W, H, L, lv.lw, lv.lh, lv.off);
            if (L < nLev - 1) halLevelInfo(W, H, L + 1, lv.cw, lv.ch, lv.coff);
            else              { lv.cw = 0; lv.ch = 0; lv.coff = 0; }
            lv.L = L; lv.nLev = nLev;
            lv.coreFall = kHostHalCoreFall; lv.skirtFall = kHostBloomSkirtFall;
            lv.isBloom = 1; lv._pad = 0;
            [enc setComputePipelineState:res.accum];
            [enc setBytes:&params length:sizeof(SpeakParams) atIndex:0];
            [enc setBytes:&H length:sizeof(int) atIndex:1];
            [enc setBytes:&lv length:sizeof(HalAccum) atIndex:2];
            [enc setBuffer:res.arenaBuf offset:0 atIndex:3];
            [enc dispatchThreadgroups:MTLSizeMake((lv.lw + 15) / 16, (lv.lh + 15) / 16, 1)
                threadsPerThreadgroup:tg];
            [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];
        }

        HalNorm bn; bn.coreFall = kHostHalCoreFall; bn.skirtFall = kHostBloomSkirtFall;
        bn.isBloom = 1; bn._pad = 0;
        [enc setComputePipelineState:res.normalize];
        [enc setBytes:&params length:sizeof(SpeakParams) atIndex:0];
        [enc setBytes:&W length:sizeof(int) atIndex:1];
        [enc setBytes:&H length:sizeof(int) atIndex:2];
        [enc setBytes:&bn length:sizeof(HalNorm) atIndex:3];
        [enc setBuffer:res.arenaBuf offset:0 atIndex:4];
        [enc setBuffer:res.bloomScatBuf offset:0 atIndex:5];
        [enc setBuffer:res.bloomMeanBuf offset:0 atIndex:6];
        [enc dispatchThreadgroups:full threadsPerThreadgroup:tg];
        [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];
    }

    if (wantStats) {
        [enc setComputePipelineState:res.stats];
        [enc setBytes:&params length:sizeof(SpeakParams) atIndex:0];
        [enc setBytes:&W length:sizeof(int) atIndex:1];
        [enc setBytes:&H length:sizeof(int) atIndex:2];
        [enc setBuffer:src offset:0 atIndex:3];
        [enc setBuffer:res.statsBuf offset:0 atIndex:4];
        [enc setBuffer:scatBind offset:0 atIndex:5];
        [enc setBuffer:bscatBind offset:0 atIndex:6];
        [enc setBuffer:stockBind offset:0 atIndex:7];
        [enc setBuffer:sscatBind offset:0 atIndex:8];
        // ceil(W/2) sample threads (the kernel indexes x = gid*2). This form
        // already over-covered and was never short, but state the intent the
        // same way the other two backends now do — they WERE short by one column
        // at W = 1 (mod 32).
        const MTLSize gh = MTLSizeMake(((p_Width + 1) / 2 + 15) / 16,
                                       ((p_Height + 1) / 2 + 15) / 16, 1);
        [enc dispatchThreadgroups:gh threadsPerThreadgroup:tg];
        [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];

        [enc setComputePipelineState:res.statsMax];
        [enc setBuffer:res.statsBuf offset:0 atIndex:0];
        [enc dispatchThreadgroups:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
        [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];
    }

    const bool weave = weaveActive(params) || caActive(params);   // the last spatial pass (weave and/or CA)
    int drawScopes = weave ? 0 : 1;
    [enc setComputePipelineState:res.main];
    [enc setBytes:&params length:sizeof(SpeakParams) atIndex:0];
    [enc setBytes:&W length:sizeof(int) atIndex:1];
    [enc setBytes:&H length:sizeof(int) atIndex:2];
    [enc setBuffer:src offset:0 atIndex:3];
    [enc setBuffer:dst offset:0 atIndex:4];
    [enc setBuffer:res.statsBuf offset:0 atIndex:5];
    [enc setBuffer:scatBind offset:0 atIndex:6];
    [enc setBuffer:bscatBind offset:0 atIndex:7];
    [enc setBytes:&drawScopes length:sizeof(int) atIndex:8];
    [enc setBuffer:stockBind offset:0 atIndex:9];
    [enc setBuffer:sscatBind offset:0 atIndex:10];
    const MTLSize grid = MTLSizeMake((p_Width + 15) / 16, (p_Height + 15) / 16, 1);
    [enc dispatchThreadgroups:grid threadsPerThreadgroup:tg];

    if (weave) {
        // The gate displaces the finished picture; scopes are overlaid after,
        // pinned (mirrors speakFrame's weave pass).
        [enc endEncoding];
        id<MTLBlitCommandEncoder> blit = [cmdBuf blitCommandEncoder];
        [blit copyFromBuffer:dst sourceOffset:0 toBuffer:res.preBuf destinationOffset:0
                        size:(static_cast<size_t>(W) * H * 4 * sizeof(float))];
        [blit endEncoding];
        enc = [cmdBuf computeCommandEncoder];
        WeaveDispC wd;
        hostWeaveDisp(params, H, wd.dx, wd.dy);
        wd.caK = hostCAScale(W, H, params); wd._pad = 0.0f;
        [enc setComputePipelineState:res.weave];
        [enc setBytes:&W length:sizeof(int) atIndex:0];
        [enc setBytes:&H length:sizeof(int) atIndex:1];
        [enc setBytes:&wd length:sizeof(WeaveDispC) atIndex:2];
        [enc setBuffer:res.preBuf offset:0 atIndex:3];
        [enc setBuffer:dst offset:0 atIndex:4];
        [enc dispatchThreadgroups:grid threadsPerThreadgroup:tg];
        if (params.scopeHD != 0 || params.scopeDensity != 0 || params.statusStrip != 0) {
            [enc memoryBarrierWithScope:MTLBarrierScopeBuffers];
            [enc setComputePipelineState:res.scopeOverlay];
            [enc setBytes:&params length:sizeof(SpeakParams) atIndex:0];
            [enc setBytes:&W length:sizeof(int) atIndex:1];
            [enc setBytes:&H length:sizeof(int) atIndex:2];
            [enc setBuffer:res.statsBuf offset:0 atIndex:3];
            [enc setBuffer:dst offset:0 atIndex:4];
            [enc setBuffer:stockBind offset:0 atIndex:5];
            [enc dispatchThreadgroups:grid threadsPerThreadgroup:tg];
        }
    }
    [enc endEncoding];
    [cmdBuf commit];
}
