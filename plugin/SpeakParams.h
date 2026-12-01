// Speak — shared parameter block passed from the OFX plugin to the GPU kernels.
//
// KeeKee Resolver Film Look (based on Speak) — the film colour look, the LAST
// node in a grade. speak_core.h is the single source of truth, and the two GPU
// kernels (SpeakMetalKernel.mm, SpeakOpenCLKernel.cpp) are line-by-line ports
// verified by a parity test (~2e-5 mean).
//
// EVERY member of BOTH structs below is 4 bytes, so the layout is identical in
// C++, Metal and OpenCL with no padding on any of them. SpeakProfile is
// the engine's POD "look" struct — built-in stock families and user-calibrated
// profiles emit the SAME struct and hit exactly ONE kernel path. A field added
// here MUST also be added to the struct declarations inside SpeakMetalKernel.mm
// and SpeakOpenCLKernel.cpp kernel sources, and the layout parity check in test/test_speak.cpp must be updated.
//
// MIT License.

#ifndef OPENNR_SPEAKPARAMS_H
#define OPENNR_SPEAKPARAMS_H

// ---------------------------------------------------------------------------
// SpeakProfile — the film "look", one versioned POD of 4-byte fields.
//
// The density spine is a cascaded two-stage tone scale:
//   scene logE  →  Negative H&D  →  Printer Lights  →  Print H&D  →  positive
// so there are TWO sets of per-channel Hurter-Driffield characteristic-curve
// handles (negative and print), with the printer lights injected as per-channel
// log-exposure offsets in the density gap between them (real lab points, where
// 1 point = 0.025 logE). Every handle is published-sensitometry-shaped; nothing
// clones a commercial profile.
//
// Curve handle semantics (per channel, both stages), all in log10 optical
// density on a log10-exposure axis (the physical sensitometric convention;
// the canonical cross-module datum is log2 stops and is converted internally):
//   Dmin      base/fog density (density at zero exposure)
//   Dmax      maximum density (the emulsion/paper ceiling)
//   gamma     straight-line contrast index dD/d(log10 E)
//   toe       toe knee sharpness  (larger = sharper toe,  ~0.1..40)
//   shoulder  shoulder knee sharpness (larger = sharper shoulder, ~0.1..40)
//   speed     speed point: log10-exposure (rel. 18% gray) where the
//             extrapolated straight line meets Dmin
// ---------------------------------------------------------------------------
typedef struct SpeakProfile
{
    // ---- Negative characteristic curves (R,G,B) ----
    float negDmin[3];
    float negDmax[3];
    float negGamma[3];
    float negToe[3];
    float negShoulder[3];
    float negSpeed[3];

    // ---- Printer lights: R/G/B color timing + master, in printer points ----
    // (1 point = 0.025 log10-exposure), injected in the negative→print gap.
    float printerLights[3];
    float printerMaster;

    // ---- Print characteristic curves (R,G,B) ----
    float prnDmin[3];
    float prnDmax[3];
    float prnGamma[3];
    float prnToe[3];
    float prnShoulder[3];
    float prnSpeed[3];

    // ---- Subtractive CMY dye coupling (Phase 2) ----
    float dyeCouple[9];   // inter-image coupler c_kj (row-major 3x3)
    float subSat[3];      // per-dye subtractive-saturation crosstalk strength
    float subSatKnee[3];  // per-dye Dmax knee in log-density

    // ---- Split toning / chromogenic crossover anchors (Phase 3) ----
    float splitShadow[3]; // CMY density offsets applied in the shadows
    float splitHigh[3];   // CMY density offsets applied in the highlights
    float splitPivot;     // tonal pivot (stops, rel. 18% gray) for the split
    float splitBalance;   // shadow/highlight weighting knob

    // ---- meta ----
    float systemGamma;    // target overall system gamma (~1.6), for the scope
    int   residualLUT;    // 0 = separable model only, 1 = 3D residual cube on
    int   profileVersion; // struct version for save/load compatibility
    int   _pad0;          // reserved (keeps the field count explicit)
} SpeakProfile;

// ---------------------------------------------------------------------------
// SpeakParams — the full per-render block: color-management + runtime state +
// the embedded look profile. Passed by value to the kernels exactly like
// Hush's NRParams. SpeakProfile is embedded LAST so its offsets stay stable as
// runtime fields are added ahead of it.
// ---------------------------------------------------------------------------

// inputColorSpace values
#define SPEAK_CS_DWG_INTERMEDIATE 0   // DaVinci Wide Gamut / Intermediate
#define SPEAK_CS_REC709_G24       1   // Rec.709, gamma 2.4 (plugin default)
#define SPEAK_CS_DWG_LINEAR       2   // DaVinci Wide Gamut, linear
#define SPEAK_CS_ACESCCT          3   // ACEScct
#define SPEAK_CS_LINEAR           4   // scene-linear passthrough (identity gamut)
// M4: camera log inputs (speak_core.h "CAMERA LOG INPUTS"). Appended so the
// values above never move; every one carries its own gamut.
#define SPEAK_CS_ARRI_LOGC3       5   // ARRI LogC3 (EI 800) / ARRI Wide Gamut 3
#define SPEAK_CS_ARRI_LOGC4       6   // ARRI LogC4 / ARRI Wide Gamut 4
#define SPEAK_CS_SONY_SLOG3       7   // Sony S-Log3 / S-Gamut3.Cine
#define SPEAK_CS_APPLE_LOG        8   // Apple Log / Rec.2020
#define SPEAK_CS_BMD_FILM_GEN5    9   // Blackmagic Film Gen 5 / Blackmagic Wide Gamut Gen 5
#define SPEAK_CS_CAMERA_FIRST     5   // first camera space: the camera gamut tables' row 0
#define SPEAK_CS_COUNT            10

// outputMode values
#define SPEAK_OUT_WORKING         0   // return DWG/DI, let RCM deliver (default)
#define SPEAK_OUT_BAKE_REC709     1   // apply DWG/DI -> Rec.709 as the last node

// viewMode values
#define SPEAK_VIEW_RESULT         0
#define SPEAK_VIEW_SPLIT          1   // input | result
#define SPEAK_VIEW_INPUT          2

typedef struct SpeakParams
{
    int   inputColorSpace; // SPEAK_CS_*
    int   outputMode;      // SPEAK_OUT_*
    float strength;        // 0..1 global look mix; 0 = bit-exact identity
    int   viewMode;        // SPEAK_VIEW_*

    // ---- module enables (each stage's contribution is toggleable) ----
    int   enableTone;      // the density spine (negative -> printer -> print)
    int   enableDye;       // subtractive color (Phase 2)
    int   enableSplit;     // split toning (Phase 3)

    // ---- scopes (read-only, rendered INTO the image like Hush's) ----
    int   scopeHD;         // live H&D characteristic-curve scope
    int   scopeDensity;    // Status-M density waveform scope
    int   scopeVector;     // subtractive-sat vector field (Phase 2)

    // ---- on-image guidance (v1.0, SPEC-1.0 §2) ----
    // The one-line status strip is drawn by the kernels from TEXT COMPOSED BY
    // THE PLUGIN — message logic lives once in C++; the kernels only share a
    // rasterizer (and its font table, re-declared per backend like everything
    // else). Packed 4 chars per int, little-endian byte order, NUL-terminated.
    // Codes 1..15 are the font's specials (check, middot, emdash, arrow, and
    // the box-drawing set); see kSpeakFontBits in speak_core.h.
    int   statusStrip;     // 1 = draw the strip (bottom-left, panel chrome)
    int   statusText[28];  // up to 111 chars + NUL, packed 4-per-int

    SpeakProfile profile;
    // ---- Stock LUT mode (M2): Fixer's two-stage film model, baked by
    // tools/bake into 33^3 tables (speak_core.h "STOCK LUT MODE"). The tables
    // themselves travel in a separate float buffer (SpeakStockTables below);
    // these fields only describe them. stockMode 0 leaves every pixel exactly
    // as the Parametric spine renders it.
    int   stockMode;       // SPEAK_STOCKMODE_*
    int   stockLutSize;    // node count per axis of the three negative slot tables
    int   stockPrintSize;  // node count per axis of the print (or reversal view) table
    float stockPush;       // push (+) / pull (-) development in stops, Fixer's [-2, 2]
    float stockNegBias;    // added back to the stored negative values (= Fixer's print x0)
    float stockPrintLo;    // print table domain start, log10 exposure (Fixer's print_lo)
    float stockPrintInv;   // 1 / (print_hi - print_lo) (Fixer's print_inv)

    // ---- M3: exposure stage and softening (speak_core.h "EXPOSURE STAGE",
    // "SOFTENING"). Every one is a bit-exact no-op at 0 and rides the global
    // Strength.
    float exposure;        // stops; scene-linear gain 2^exposure right after decode
    float sceneWhite;      // Highlight Rebuild, stops: display white (1.0) -> 2^sceneWhite
    float soften;          // 0..1 diffusion mix toward a small blur (Diffusion group)
    int   enableDiffusion; // Diffusion group: softening
} SpeakParams;

// stockMode values
#define SPEAK_STOCKMODE_PARAMETRIC 0   // the H&D spine (Speak's tone scale), default
#define SPEAK_STOCKMODE_LUT        1   // the selected stock's baked two-stage tables

// ---------------------------------------------------------------------------
// SpeakStockTables — HOST-SIDE handle to a loaded stock's tables (never passed
// to a kernel by value; it is not part of the 4-byte-field layout above). The
// float buffer holds four tables back to back, each n^3 RGB triplets with R
// fastest: negative under, normal, over (stockLutSize^3 each), then the print
// (or reversal view) table (stockPrintSize^3). `id` is stable for the process
// lifetime of one loaded stock, so a GPU backend can keep one device buffer per
// id and upload only when a different stock is selected.
// ---------------------------------------------------------------------------
typedef struct SpeakStockTables
{
    const float* data;
    long long    floats;
    int          id;
} SpeakStockTables;

// ---------------------------------------------------------------------------
// Scope statistics buffer (uint32 slots). The scopes are measured FROM the
// frame by the same kernels that filter it, exactly like Hush's — so the panel
// can never disagree with the pixels. Populated only when a scope is on.
//
// The frame is sampled on a stride-2 grid (identically on CPU and GPU) and
// binned with integer atomics, which are order-independent — so every backend
// lands on bit-identical counts and the parity test stays meaningful.
//
// This table is re-declared inside the Metal and OpenCL kernel sources.
// Bump carefully.
// ---------------------------------------------------------------------------
#define SPEAK_EXP_BINS       128  // scene log2-exposure bins over [-6,+6] stops
#define SPEAK_STATS_HIST_EXP 0    // 128 bins: the frame's exposure distribution
#define SPEAK_STATS_HIST_MAX 128  // the largest bin count (bar normalisation)

// Status-M density waveform/parade. A FIXED grid (independent of the panel's
// scale, so this buffer's size never depends on the image height): per channel,
// 128 image-column buckets x 96 density buckets over [0, SPEAK_WF_DMAX] film
// density. Channel-major: ch*(COLS*ROWS) + col*ROWS + row.
#define SPEAK_WF_COLS        128
#define SPEAK_WF_ROWS        96
#define SPEAK_WF_DMAX        3.0f
#define SPEAK_STATS_WF       129                       // 128*96*3 = 36864 cells
#define SPEAK_STATS_WF_MAX   (129 + 36864)             // largest cell count
#define SPEAK_STATS_UINTS    (129 + 36864 + 1)

// ---------------------------------------------------------------------------
// The scatter pyramid the Softening blur reads. An energy-normalized pyramid
// read back at full resolution as a weighted mixture of octave levels, ~flat
// in cost against radius (a direct separable blur is O(radius)). Levels are
// 4x4-binomial-decimated ([1,3,3,1]/8 separable), mean-preserving and
// deterministic with no atomics. The level count must be governed by MINDIM,
// never by MAXLEV, so the blur stays resolution-independent; MAXLEV is only a
// runaway guard.
#define SPEAK_HAL_MAXLEV     14   // guard only — MINDIM must be what binds
#define SPEAK_HAL_MINDIM     8    // stop decimating below this level dimension
#define SPEAK_HAL_SIGMA_MIN  0.05f // sigma floor: a zero radius would divide by zero

#endif // OPENNR_SPEAKPARAMS_H
