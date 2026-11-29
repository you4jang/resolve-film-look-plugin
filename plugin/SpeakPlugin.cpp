// Speak — free film-reconstruction OpenFX plugin for DaVinci Resolve.
//
// The film counterpart to Hush: the LAST node in a grade (Hush is the first).
// Originally registered as a second plugin (org.opennr.Speak) in Hush's .ofx
// bundle. This fork ships it alone as com.keekee.ResolverFilmLook with three
// backends (CPU, Metal, OpenCL) under the same parity discipline.
//
// Phase 1 ships the density spine (color-managed Log-Exposure Spine + closed-
// form negative->printer->print H&D tone scale) and the live H&D curve scope.
// speak_core.h is the single source of truth; the GPU kernels are ports of it.
//
// MIT License.

#include "SpeakPlugin.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "ofxsImageEffect.h"
#include "ofxsProcessing.h"
#include "ofxsLog.h"

#include "SpeakParams.h"
#include "speak_core.h"
#include "speak_stock.h"
#include "speak_looks.h"

#define kSpeakName "KeeKee Resolver Film Look"
#define kSpeakGrouping "KeeKee"
#define kSpeakDescription \
    "KeeKee Resolver Film Look — a free film-look node for DaVinci Resolve. Put it " \
    "on the LAST node of a grade and set Input Color Space to the node's working " \
    "space (default Rec.709 Gamma 2.4; DaVinci Wide Gamut / Intermediate on a " \
    "managed timeline, where Output can stay on \"Working space\" and Resolve " \
    "Color Management delivers; or the camera's own log: ARRI LogC3 / LogC4, Sony " \
    "S-Log3, Apple Log, Blackmagic Film Gen 5). Pick a Look preset to start, then " \
    "trim.\n\n" \
    "It models the photochemical chain: a Hurter-Driffield negative and print " \
    "tone scale with printer-light timing (Stock Family presets), subtractive dye " \
    "colour and split toning, optical halation / bloom / veil / vignette, " \
    "density-domain grain with Roughness / Softness shaping (Film Gauge presets " \
    "set grain amount, grain size and halation radius together), " \
    "a deterministic gate weave, Exposure, Highlight Rebuild for Rec.709 sources, " \
    "Softening, Chromatic Aberration and Flicker. Film Stock switches the tone stage to baked "\
    "two-stage tables for 12 reference stocks (negative with push/pull, printer "\
    "lights, print), from AllastorV/Fixer's datasheet-based spectral model "\
    "(Apache 2.0); these are approximate emulations, not supplied or endorsed by "\
    "Kodak, Fujifilm or Ilford. Every claim is shown on screen — the H&D and " \
    "density scopes, the isolated Grain / Halation / Bloom views, and an optional " \
    "status strip that says what the grain matte is doing right now.\n\n" \
    "For the Hush handoff: set Matte Source to Key input and wire Hush's blue key " \
    "output into this node's key input — grain lands exactly where Hush cleaned. " \
    "See View -> Setup Guide.\n\n" \
    "Based on Speak (MIT) by OpenNR contributors. Not affiliated with any film " \
    "manufacturer. MIT-licensed, free."
#define kSpeakIdentifier "com.keekee.ResolverFilmLook"
#define kSpeakVersionMajor 0
#define kSpeakVersionMinor 1

#define kSupportsTiles false
#define kSupportsMultiResolution false
#define kSupportsMultipleClipPARs false

////////////////////////////////////////////////////////////////////////////////
// GPU entry points (line-by-line ports of speak_core.h::speakFrame)
////////////////////////////////////////////////////////////////////////////////

#ifdef __APPLE__
extern void RunMetalSpeak(void* p_CmdQ, int p_Width, int p_Height,
                          const SpeakParams& p_Params, const float* p_Src, float* p_Dst,
                          const SpeakStockTables* p_Stock);
#endif
extern void RunOpenCLSpeak(void* p_CmdQ, int p_Width, int p_Height,
                           const SpeakParams& p_Params, const float* p_Src, float* p_Dst,
                           const SpeakStockTables* p_Stock);

////////////////////////////////////////////////////////////////////////////////
// Stock tables (M2). The bundle directory comes from the host at describe time
// (kOfxPluginPropFilePath); each stock is read from Contents/Resources once per
// process, on first use, and kept — so a render never re-reads a file, and the
// GPU backends key their device copies on the stable table id. A stock that
// cannot be read fails the render with a message; nothing is substituted.
////////////////////////////////////////////////////////////////////////////////

static std::string s_bundlePath;
static std::mutex s_stockMutex;
static std::map<int, std::unique_ptr<speakstock::Tables> > s_stockTables;

static const speakstock::Tables* acquireStock(int index, std::string& err)
{
    std::lock_guard<std::mutex> lock(s_stockMutex);
    std::unique_ptr<speakstock::Tables>& slot = s_stockTables[index];
    if (slot) return slot.get();
    if (s_bundlePath.empty()) {
        err = "the host did not report the plugin bundle path (kOfxPluginPropFilePath)";
        return nullptr;
    }
    std::unique_ptr<speakstock::Tables> t(new speakstock::Tables());
    if (!speakstock::loadStock(s_bundlePath + "/Contents/Resources", index, *t, err)) return nullptr;
    slot = std::move(t);
    return slot.get();
}

////////////////////////////////////////////////////////////////////////////////
// Processor
////////////////////////////////////////////////////////////////////////////////

class SpeakProcessor : public OFX::ImageProcessor
{
public:
    explicit SpeakProcessor(OFX::ImageEffect& p_Instance) : OFX::ImageProcessor(p_Instance) {}

    void setSrcImg(OFX::Image* p_Img) { _srcImg = p_Img; }
    // v0.3: when the external matte is wired, the kernels read this contiguous
    // copy (src RGB with the mask value packed into alpha) instead of the raw
    // source buffer — so the matte reaches the SAME src[3] path the kernels
    // already key grain on, with no kernel change.
    void setSrcOverride(const float* p_Buf) { _srcOverride = p_Buf; }
    const float* srcData() const {
        return _srcOverride ? _srcOverride : static_cast<const float*>(_srcImg->getPixelData());
    }
    void setParams(const SpeakParams& p) { _params = p; }
    void setStock(const SpeakStockTables& t) { _stock = t; }

    virtual void processImagesMetal()
    {
#ifdef __APPLE__
        const OfxRectI& b = _srcImg->getBounds();
        RunMetalSpeak(_pMetalCmdQ, b.x2 - b.x1, b.y2 - b.y1, _params,
                      srcData(),
                      static_cast<float*>(_dstImg->getPixelData()), &_stock);
#endif
    }

    virtual void processImagesOpenCL()
    {
        const OfxRectI& b = _srcImg->getBounds();
        RunOpenCLSpeak(_pOpenCLCmdQ, b.x2 - b.x1, b.y2 - b.y1, _params,
                       srcData(),
                       static_cast<float*>(_dstImg->getPixelData()), &_stock);
    }

    virtual void multiThreadProcessImages(OfxRectI) {}   // CPU handled whole-frame

private:
    OFX::Image* _srcImg = nullptr;
    const float* _srcOverride = nullptr;
    SpeakParams _params = {};
    SpeakStockTables _stock = { nullptr, 0, -1 };
};

////////////////////////////////////////////////////////////////////////////////
// Plugin instance
////////////////////////////////////////////////////////////////////////////////

class SpeakPlugin : public OFX::ImageEffect
{
public:
    explicit SpeakPlugin(OfxImageEffectHandle p_Handle) : ImageEffect(p_Handle)
    {
        m_DstClip = fetchClip(kOfxImageEffectOutputClipName);
        m_SrcClip = fetchClip(kOfxImageEffectSimpleSourceClipName);
        m_MaskClip = fetchClip("Matte");   // v0.3: the blue KEY input, optional

        m_InputCS       = fetchChoiceParam("inputColorSpace");
        m_OutputMode    = fetchChoiceParam("outputMode");
        m_Exposure      = fetchDoubleParam("exposure");
        m_HighlightRebuild = fetchDoubleParam("highlightRebuild");
        m_StockPreset   = fetchChoiceParam("stockPreset");
        m_FilmStock     = fetchChoiceParam("filmStock");
        m_PushPull      = fetchDoubleParam("pushPull");
        m_FormatPreset  = fetchChoiceParam("formatPreset");
        m_EnableTone    = fetchBooleanParam("enableTone");
        m_Strength      = fetchDoubleParam("strength");
        m_Contrast      = fetchDoubleParam("contrast");
        m_PrintShoulder = fetchDoubleParam("printShoulder");
        m_Toe           = fetchDoubleParam("toe");
        m_PrinterR      = fetchDoubleParam("printerR");
        m_PrinterG      = fetchDoubleParam("printerG");
        m_PrinterB      = fetchDoubleParam("printerB");
        m_PrinterMaster = fetchDoubleParam("printerMaster");
        m_EnableDye     = fetchBooleanParam("enableDye");
        m_SubSat        = fetchDoubleParam("subSat");
        m_DyeCoupler    = fetchDoubleParam("dyeCoupler");
        m_DyeKnee       = fetchDoubleParam("dyeKnee");
        m_EnableSplit   = fetchBooleanParam("enableSplit");
        m_SplitShadowR  = fetchDoubleParam("splitShadowR");
        m_SplitShadowG  = fetchDoubleParam("splitShadowG");
        m_SplitShadowB  = fetchDoubleParam("splitShadowB");
        m_SplitHighR    = fetchDoubleParam("splitHighR");
        m_SplitHighG    = fetchDoubleParam("splitHighG");
        m_SplitHighB    = fetchDoubleParam("splitHighB");
        m_SplitPivot    = fetchDoubleParam("splitPivot");
        m_SplitBalance  = fetchDoubleParam("splitBalance");
        m_EnableOptics  = fetchBooleanParam("enableOptics");
        m_HalAmount     = fetchDoubleParam("halAmount");
        m_HalRadius     = fetchDoubleParam("halRadius");
        m_HalThresh     = fetchDoubleParam("halThresh");
        m_BloomAmount   = fetchDoubleParam("bloomAmount");
        m_BloomRadius   = fetchDoubleParam("bloomRadius");
        m_BloomVeil     = fetchDoubleParam("bloomVeil");
        m_Soften        = fetchDoubleParam("soften");
        m_VignAmount    = fetchDoubleParam("vignAmount");
        m_VignField     = fetchDoubleParam("vignField");
        m_ChromaAb      = fetchDoubleParam("chromaAb");
        m_WeaveAmount   = fetchDoubleParam("weaveAmount");
        m_WeaveSpeed    = fetchDoubleParam("weaveSpeed");
        m_FlickerAmount = fetchDoubleParam("flickerAmount");
        m_FlickerSpeed  = fetchDoubleParam("flickerSpeed");
        m_EnableGrain   = fetchBooleanParam("enableGrain");
        m_GrainAmount   = fetchDoubleParam("grainAmount");
        m_GrainSize     = fetchDoubleParam("grainSize");
        m_GrainRough    = fetchDoubleParam("grainRough");
        m_GrainSoft     = fetchDoubleParam("grainSoft");
        m_GrainColor    = fetchDoubleParam("grainColor");
        m_MatteSource   = fetchChoiceParam("matteSource");
        m_GrainMatte    = fetchBooleanParam("grainMatte");   // v0.3 legacy, secret
        m_GrainMatteFloor = fetchDoubleParam("grainMatteFloor");
        m_ViewMode      = fetchChoiceParam("viewMode");
        m_ScopeHD       = fetchBooleanParam("scopeHD");
        m_ScopeDensity  = fetchBooleanParam("scopeDensity");
        m_StatusStrip   = fetchBooleanParam("statusStrip");
        // M4: the Look preset and the per-group enables
        m_LookPreset      = fetchChoiceParam("lookPreset");
        m_EnableHalation  = fetchBooleanParam("enableHalation");
        m_EnableDiffusion = fetchBooleanParam("enableDiffusion");
        m_EnableTemporal  = fetchBooleanParam("enableTemporal");
        // Every look control, in speaklook::kFields order: read through it
        // (gatherParams) and written through it (the Look applier).
        for (int i = 0; i < speaklook::kFieldCount; ++i) {
            const speaklook::Field& f = speaklook::kFields[i];
            OFX::Param* prm = nullptr;
            if (f.type == speaklook::kDouble)    prm = fetchDoubleParam(f.id);
            else if (f.type == speaklook::kBool) prm = fetchBooleanParam(f.id);
            else                                 prm = fetchChoiceParam(f.id);
            m_Look.push_back(prm);
        }
        updateEnabledness();
    }

    virtual void render(const OFX::RenderArguments& p_Args)
    {
        if ((m_DstClip->getPixelDepth() == OFX::eBitDepthFloat) &&
            (m_DstClip->getPixelComponents() == OFX::ePixelComponentRGBA))
            setupAndProcess(p_Args);
        else
            OFX::throwSuiteStatusException(kOfxStatErrUnsupported);
    }

    virtual bool isIdentity(const OFX::IsIdentityArguments& p_Args, OFX::Clip*& p_IdentityClip, double& p_IdentityTime)
    {
        const double t = p_Args.time;
        int vm = 0, om = 0;
        m_ViewMode->getValueAtTime(t, vm);
        m_OutputMode->getValueAtTime(t, om);
        if (vm != 0) return false;
        if (om != SPEAK_OUT_WORKING) return false;        // bake always transforms
        if (m_ScopeHD->getValueAtTime(t) || m_ScopeDensity->getValueAtTime(t)) return false;  // scopes must still draw
        // Consume-on-use is a render effect: an active matte source forces the
        // OUTPUT alpha opaque, so the host must not skip the render (v0.3 let
        // it — the matte kept riding whenever every stage happened to be off).
        // The status strip rides these same triggers rather than adding one:
        // when the node is bit-exact identity there is nothing to report, and
        // "identity at default" stays a true claim.
        if (effectiveMatteSource(t) != SPEAK_MATTE_OFF) return false;
        // Every stage's own activity test (speak_core.h), on the SAME params
        // the render would get — so the host skips the render exactly when
        // every stage is a no-op. Halation rides the tone / stock stage (it
        // re-exposes the negative), so the tone test covers it.
        if (lookActive(gatherParams(t))) return false;
        p_IdentityClip = m_SrcClip; p_IdentityTime = t; return true;
    }

    virtual void changedParam(const OFX::InstanceChangedArgs& /*p_Args*/, const std::string& p_ParamName)
    {
        // Migration completes the moment the user answers the question the
        // choice asks: an explicit Matte Source retires the v0.3 bool, so the
        // legacy auto-resolution can never fight an explicit setting.
        if (p_ParamName == "matteSource" && m_GrainMatte->getValue())
            m_GrainMatte->setValue(false);
        // Look preset (M4): an applier like Film Gauge — it writes every look
        // control from speak_looks.h (WYSIWYG: the sliders show what it did and
        // stay yours to trim). Highlight Rebuild follows the node's Input Color
        // Space (2.5 for Rec.709, 0 for scene-referred inputs); Reset (neutral)
        // writes every default, which is identity.
        if (p_ParamName == "lookPreset") {
            int lp = 0; m_LookPreset->getValue(lp);
            if (lp != SPEAK_LOOK_LEAVE) {
                int cs = 0; m_InputCS->getValue(cs);
                beginEditBlock("Look preset");
                writeLook(speaklook::presetValues(lp, cs));
                endEditBlock();
            }
        }
        // Stock preset: swap the tone spine's BASE and write the macro
        // handles to the preset's own values — the user SEES what the preset
        // did and trims from there. Contrast is a trim on the preset's print
        // gamma, so it resets to 1.
        if (p_ParamName == "stockPreset") {
            int ps = 0; m_StockPreset->getValue(ps);
            float ct, sh, toe;
            speakcore::stockHandleDefaults(ps, ct, sh, toe);
            m_Contrast->setValue(ct);
            m_PrintShoulder->setValue(sh);
            m_Toe->setValue(toe);
        }
        // Film Gauge preset: six frames — writes Grain, Grain Size, Grain
        // Roughness (and Softness 0) and Halation Radius together (M1,
        // extending SPEC-1.0 §3). An applier, not a state: it sets the
        // sliders and leaves them yours. It never touches Enable Grain /
        // Enable Halation, nor Grain Colour (a look choice, not a gauge one).
        if (p_ParamName == "formatPreset") {
            int fp = 0; m_FormatPreset->getValue(fp);
            if (fp != SPEAK_FMT_LEAVE) {
                float gs = 0.0f, hr = 0.0f, ga = 0.0f, gr = 0.0f;
                speakcore::formatDefaults(fp, gs, hr, ga, gr);
                m_GrainSize->setValue(gs);
                m_HalRadius->setValue(hr);
                m_GrainAmount->setValue(ga);
                m_GrainRough->setValue(gr);
                m_GrainSoft->setValue(0.0);
            }
        }
        if (p_ParamName == "enableTone" || p_ParamName == "enableDye" ||
            p_ParamName == "enableSplit" || p_ParamName == "enableHalation" ||
            p_ParamName == "enableDiffusion" || p_ParamName == "enableOptics" ||
            p_ParamName == "enableTemporal" || p_ParamName == "enableGrain" ||
            p_ParamName == "matteSource" || p_ParamName == "filmStock" ||
            p_ParamName == "lookPreset") updateEnabledness();
    }

private:
    // The EFFECTIVE matte source (SPEC-1.0 §1). New projects: the explicit
    // choice, verbatim. Old projects (v0.3's grainMatte bool still set,
    // choice untouched at Off): resolve exactly as v0.3 rendered — key wired
    // means the key drives, otherwise the incoming alpha does — so loading a
    // v0.3 project cannot change a single pixel. The status strip says the
    // resolution out loud; the first explicit choice retires the bool.
    int effectiveMatteSource(double t)
    {
        int ms = 0;
        m_MatteSource->getValueAtTime(t, ms);
        if (ms != SPEAK_MATTE_OFF) return ms;
        if (m_GrainMatte->getValueAtTime(t))
            return (m_MaskClip && m_MaskClip->isConnected()) ? SPEAK_MATTE_KEY
                                                             : SPEAK_MATTE_ALPHA;
        return SPEAK_MATTE_OFF;
    }
    void updateEnabledness()
    {
        // Film Stock (M2): Parametric keeps every M1 rule below; a stock
        // replaces the spine, so the spine's own controls grey out, Push/Pull
        // wakes up, and the printer lights follow the stock's print stage
        // (reversal: none; black and white: Master only — Fixer's B&W print
        // reads one channel, so R/G/B would just be a second Master).
        int fs = 0; m_FilmStock->getValue(fs);
        const bool lut = fs != 0;
        const int kind = lut ? speakstock::kStocks[fs - 1].kind : speakstock::kKindNegative;
        const bool on = lut || m_EnableTone->getValue();
        const bool spine = !lut && m_EnableTone->getValue();
        // Strength is the global look mix and the NEW optics (bloom, vignette,
        // weave) ride it even with Film Tone off — greying it under tone-off
        // would strand controls that genuinely respond to it (review finding).
        // M3: Exposure and Highlight Rebuild ride Strength too and work with
        // every stage off, so Strength always has something to mix.
        m_Strength->setEnabled(true);
        m_EnableTone->setEnabled(!lut);
        m_StockPreset->setEnabled(spine);
        m_Contrast->setEnabled(spine);
        m_PrintShoulder->setEnabled(spine);
        m_Toe->setEnabled(spine);
        m_PushPull->setEnabled(lut);
        const bool rgb = lut ? (kind == speakstock::kKindNegative) : on;
        const bool master = lut ? (kind != speakstock::kKindReversal) : on;
        m_PrinterR->setEnabled(rgb);
        m_PrinterG->setEnabled(rgb);
        m_PrinterB->setEnabled(rgb);
        m_PrinterMaster->setEnabled(master);
        const bool dye = m_EnableDye->getValue();
        m_SubSat->setEnabled(dye);
        m_DyeCoupler->setEnabled(dye);
        m_DyeKnee->setEnabled(dye);
        const bool sp = m_EnableSplit->getValue();
        m_SplitShadowR->setEnabled(sp); m_SplitShadowG->setEnabled(sp); m_SplitShadowB->setEnabled(sp);
        m_SplitHighR->setEnabled(sp); m_SplitHighG->setEnabled(sp); m_SplitHighB->setEnabled(sp);
        m_SplitPivot->setEnabled(sp); m_SplitBalance->setEnabled(sp);
        // Halation needs BOTH its own group and a negative: it re-exposes the
        // NEGATIVE, so with Film Tone off and no Film Stock there is none and
        // the controls would do literally nothing (worse — injecting scatter
        // into linear with no curve downstream is exactly the end-chain overlay
        // the control arm rejected). Greyed rather than silently inert; the
        // group hint says why. Gated on the ENABLE toggles only, never on
        // Strength's value, like every other group.
        // M4: one enable per group. Diffusion (bloom, softening), Optics
        // (vignette, chromatic aberration) and Temporal (gate weave, flicker)
        // act on any look, so they follow their own enable alone.
        const bool hal = m_EnableHalation->getValue() && on;
        m_HalAmount->setEnabled(hal); m_HalRadius->setEnabled(hal); m_HalThresh->setEnabled(hal);
        const bool dif = m_EnableDiffusion->getValue();
        m_BloomAmount->setEnabled(dif); m_BloomRadius->setEnabled(dif);
        m_BloomVeil->setEnabled(dif); m_Soften->setEnabled(dif);
        const bool opt = m_EnableOptics->getValue();
        m_VignAmount->setEnabled(opt); m_VignField->setEnabled(opt); m_ChromaAb->setEnabled(opt);
        const bool tmp = m_EnableTemporal->getValue();
        m_WeaveAmount->setEnabled(tmp); m_WeaveSpeed->setEnabled(tmp);
        m_FlickerAmount->setEnabled(tmp); m_FlickerSpeed->setEnabled(tmp);
        // Grain is standalone (no spine required): gated on its own enable only,
        // and the matte floor additionally on a matte source being active
        // (explicit or v0.3-legacy — the floor is live either way).
        const bool gr = m_EnableGrain->getValue();
        int ms = 0; m_MatteSource->getValue(ms);
        m_GrainAmount->setEnabled(gr); m_GrainSize->setEnabled(gr);
        m_GrainRough->setEnabled(gr); m_GrainSoft->setEnabled(gr);
        m_GrainColor->setEnabled(gr);
        m_MatteSource->setEnabled(gr);
        m_GrainMatteFloor->setEnabled(gr && (ms != SPEAK_MATTE_OFF || m_GrainMatte->getValue()));
    }

    // The look controls at time t, through the speaklook::kFields table.
    speaklook::LookValues readLook(double t)
    {
        speaklook::LookValues v = speaklook::neutral();
        for (int i = 0; i < speaklook::kFieldCount; ++i) {
            const speaklook::Field& f = speaklook::kFields[i];
            if (f.type == speaklook::kDouble) {
                speaklook::dbl(v, f) = static_cast<OFX::DoubleParam*>(m_Look[i])->getValueAtTime(t);
            } else if (f.type == speaklook::kBool) {
                speaklook::itg(v, f) = static_cast<OFX::BooleanParam*>(m_Look[i])->getValueAtTime(t) ? 1 : 0;
            } else {
                int c = 0;
                static_cast<OFX::ChoiceParam*>(m_Look[i])->getValueAtTime(t, c);
                speaklook::itg(v, f) = c;
            }
        }
        return v;
    }

    // The Look applier's write, in kFields order (Stock Family before the
    // handles it rewrites; Film Gauge set to "leave as set" so its own
    // applier does not overwrite the preset's grain).
    void writeLook(const speaklook::LookValues& v)
    {
        for (int i = 0; i < speaklook::kFieldCount; ++i) {
            const speaklook::Field& f = speaklook::kFields[i];
            speaklook::LookValues& m = const_cast<speaklook::LookValues&>(v);
            if (f.type == speaklook::kDouble)
                static_cast<OFX::DoubleParam*>(m_Look[i])->setValue(speaklook::dbl(m, f));
            else if (f.type == speaklook::kBool)
                static_cast<OFX::BooleanParam*>(m_Look[i])->setValue(speaklook::itg(m, f) != 0);
            else
                static_cast<OFX::ChoiceParam*>(m_Look[i])->setValue(speaklook::itg(m, f));
        }
    }

    // Is any stage live? The kernels' own activity tests (processPixel and
    // the sampling pass), so isIdentity can never disagree with a render.
    static bool lookActive(const SpeakParams& p)
    {
        const SpeakProfile& pf = p.profile;
        const bool toneOn = ((p.enableTone != 0) && (p.strength > 0.0f)) || speakcore::stockActive(p);
        return toneOn
            || ((p.enableDye != 0) && speakcore::dyeActive(pf))
            || ((p.enableSplit != 0) && speakcore::splitActive(pf))
            || speakcore::grainActive(p) || speakcore::bloomActive(p) || speakcore::softActive(p)
            || speakcore::vignActive(p) || speakcore::weaveActive(p) || speakcore::caActive(p)
            || speakcore::exposureActive(p);
    }

    SpeakParams gatherParams(double t)
    {
        SpeakParams p = {};
        int cs = 0, om = 0, vm = 0;
        m_InputCS->getValueAtTime(t, cs);
        m_OutputMode->getValueAtTime(t, om);
        m_ViewMode->getValueAtTime(t, vm);
        p.inputColorSpace = cs;
        p.outputMode      = om;
        p.grainRef        = 0;
        p.frameIndex      = static_cast<int>(std::floor(t + 0.5));
        p.viewMode        = vm;
        // The look itself: one mapping (speak_looks.h toParams), shared with
        // the preset gate so a preset renders here as it does in test_looks.
        speaklook::toParams(readLook(t), p);
        p.scopeHD         = m_ScopeHD->getValueAtTime(t) ? 1 : 0;
        p.scopeDensity    = m_ScopeDensity->getValueAtTime(t) ? 1 : 0;
        p.scopeVector     = 0;
        // matteSource / matteKeyMissing / the status strip are resolved in
        // setupAndProcess — they need the clip connection state and the frame.
        p.matteSource     = SPEAK_MATTE_OFF;
        p.matteKeyMissing = 0;
        p.statusStrip     = m_StatusStrip->getValueAtTime(t) ? 1 : 0;
        p.grainMatteFloor = static_cast<float>(m_GrainMatteFloor->getValueAtTime(t));
        return p;
    }

    void setupAndProcess(const OFX::RenderArguments& p_Args)
    {
        const double t = p_Args.time;
        std::unique_ptr<OFX::Image> dst(m_DstClip->fetchImage(t));
        std::unique_ptr<OFX::Image> src(m_SrcClip->fetchImage(t));
        if (!dst || !src) OFX::throwSuiteStatusException(kOfxStatFailed);
        if ((src->getPixelDepth() != dst->getPixelDepth()) ||
            (src->getPixelComponents() != dst->getPixelComponents()))
            OFX::throwSuiteStatusException(kOfxStatErrValue);

        SpeakParams params = gatherParams(t);

        // Stock tables: loaded once per process, failure is a render failure
        // with the reason on screen — never a silent Parametric render.
        SpeakStockTables stock = { nullptr, 0, -1 };
        if (params.stockMode != 0) {
            int fs = 0;
            m_FilmStock->getValueAtTime(t, fs);
            std::string err;
            const speakstock::Tables* tab = acquireStock(fs - 1, err);
            if (!tab) {
                setPersistentMessage(OFX::Message::eMessageError, "",
                                     std::string("Film Stock \"") + speakstock::kStocks[fs - 1].label +
                                     "\" could not be loaded: " + err);
                m_StockMessage = true;
                OFX::throwSuiteStatusException(kOfxStatFailed);
            }
            tab->applyTo(params);
            stock.data = tab->data.data();
            stock.floats = static_cast<long long>(tab->data.size());
            stock.id = fs - 1;
        }
        if (m_StockMessage) { clearPersistentMessage(); m_StockMessage = false; }

        // The matte source, resolved (SPEC-1.0 §1). KEY packs the mask clip
        // into a contiguous src copy's ALPHA — the exact channel the kernels
        // key grain on — so the grain code has ONE path. A selected-but-
        // unwired key sets matteKeyMissing: the matte reads as 0 (absence
        // means absence, grain at the Floor) instead of v0.3's silent slide
        // onto the incoming alpha, which on the color page is opaque and blew
        // grain to full strength everywhere.
        const int eff = effectiveMatteSource(t);
        const bool keyConnected = m_MaskClip && m_MaskClip->isConnected();
        params.matteSource     = eff;
        params.matteKeyMissing = (eff == SPEAK_MATTE_KEY && !keyConnected) ? 1 : 0;
        std::unique_ptr<OFX::Image> mask;
        std::vector<float> srcCopy;
        if (eff == SPEAK_MATTE_KEY && keyConnected) {
            mask.reset(m_MaskClip->fetchImage(t));
            if (mask) srcCopy = packSrcWithMask(src.get(), mask.get(), p_Args.renderWindow);
        }
        const bool injected = !srcCopy.empty();
        if (eff == SPEAK_MATTE_KEY && keyConnected && !injected)
            params.matteKeyMissing = 1;   // key clip yielded no image: absence
        // consume-on-use: whenever a matte source is active — key wire OR
        // incoming alpha — Speak is the matte's consumer, and its output
        // alpha goes opaque. A matte that keeps riding after its consumer is
        // what host alpha math (unpremults, mixes) feeds on.
        params.maskExternal = (eff != SPEAK_MATTE_OFF) ? 1 : 0;

        // The status strip's text (SPEC-1.0 §2), composed HERE — the kernels
        // rasterize, they never decide. The matte mean is measured on a
        // stride-8 grid: cheap, and plenty for a two-decimal readout.
        if (params.statusStrip) {
            const float mean =
                (eff == SPEAK_MATTE_KEY && injected) ? meanAlphaStride(srcCopy.data(), p_Args.renderWindow)
              : (eff == SPEAK_MATTE_ALPHA)           ? meanSrcAlphaStride(src.get())
              : 0.0f;
            const bool legacy = m_GrainMatte->getValueAtTime(t);
            speakcore::packStatusText(params,
                composeStatus(params, eff, keyConnected, legacy, mean).c_str());
        }

        const bool gpu = p_Args.isEnabledMetalRender || p_Args.isEnabledOpenCLRender;
        if (gpu) {
            SpeakProcessor proc(*this);
            proc.setDstImg(dst.get());
            proc.setSrcImg(src.get());
            if (injected) proc.setSrcOverride(srcCopy.data());
            proc.setGPURenderArgs(p_Args);
            proc.setRenderWindow(p_Args.renderWindow);
            proc.setParams(params);
            proc.setStock(stock);
            proc.process();
        } else {
            renderCPU(src.get(), dst.get(), params, stock.data, injected ? srcCopy.data() : nullptr);
        }
    }

    // Stride-8 mean of the packed buffer's alpha (the active matte). A status
    // readout, not a measurement pass: two decimals is its whole job.
    static float meanAlphaStride(const float* buf, const OfxRectI& win)
    {
        const int W = win.x2 - win.x1, H = win.y2 - win.y1;
        double sum = 0.0; long n = 0;
        for (int y = 0; y < H; y += 8)
            for (int x = 0; x < W; x += 8) {
                sum += buf[(static_cast<size_t>(y) * W + x) * 4 + 3]; ++n;
            }
        return n > 0 ? static_cast<float>(sum / n) : 0.0f;
    }

    static float meanSrcAlphaStride(OFX::Image* src)
    {
        const OfxRectI b = src->getBounds();
        double sum = 0.0; long n = 0;
        for (int y = b.y1; y < b.y2; y += 8)
            for (int x = b.x1; x < b.x2; x += 8) {
                const float* s = static_cast<float*>(src->getPixelAddress(x, y));
                if (s) { sum += s[3]; ++n; }
            }
        return n > 0 ? static_cast<float>(sum / n) : 0.0f;
    }

    // The status line: active stages + matte source + its LIVE state. This
    // strip is as much the §0 fix as the choice param is — the silent state
    // (what drives grain, right now) becomes a stated one. Codes: \x01 check,
    // \x02 middot, \x03 emdash, \x04 arrow (see the font in speak_core.h).
    static std::string composeStatus(const SpeakParams& p, int eff,
                                     bool keyConnected, bool legacy, float mean)
    {
        const SpeakProfile& pf = p.profile;
        const bool toneOn  = p.enableTone != 0 && p.strength > 0.0f && p.stockMode == 0;
        const bool stockOn = speakcore::stockActive(p);
        const bool dyeOn   = p.enableDye != 0 && speakcore::dyeActive(pf);
        const bool splitOn = p.enableSplit != 0 && speakcore::splitActive(pf);
        const bool grainOn = speakcore::grainActive(p);
        const bool sOn     = p.strength > 0.0f;
        const bool halOn   = p.enableHalation != 0 && (toneOn || stockOn) && pf.halAmount > 0.0f;
        const bool difOn   = p.enableDiffusion != 0 && sOn && (pf.bloomAmount > 0.0f || p.soften > 0.0f);
        const bool optOn   = p.enableOptics != 0 && sOn && (pf.vignAmount > 0.0f || p.chromaAb > 0.0f);
        const bool tmpOn   = p.enableTemporal != 0 && sOn && (pf.weaveAmount > 0.0f || p.flickerAmount > 0.0f);
        const bool expOn   = sOn && (p.exposure != 0.0f || p.sceneWhite > 0.0f);
        // The numbers are the inspector groups (M4 layout); kept short so the
        // whole line fits the strip's 111 characters.
        std::string s;
        if (expOn)   s += "3\x02" "exp ";
        if (toneOn)  s += "3\x02tone ";
        if (stockOn) s += "3\x02stock ";
        if (dyeOn)   s += "4\x02" "dye ";
        if (splitOn) s += "4\x02split ";
        if (halOn)   s += "5\x02halation ";
        if (grainOn) s += "6\x02grain ";
        if (difOn)   s += "7\x02" "diffuse ";
        if (optOn)   s += "8\x02optics ";
        if (tmpOn)   s += "9\x02temporal ";
        if (s.empty()) s = "no active stages ";
        s += "| matte: ";
        char buf[48];
        if (eff == SPEAK_MATTE_OFF) {
            s += grainOn ? "off \x03 grain uniform" : "off";
        } else {
            if (legacy) s += "v0.3 auto\x04";
            if (eff == SPEAK_MATTE_KEY) {
                if (!keyConnected) {
                    s += "key not connected \x03 grain at floor";
                } else {
                    snprintf(buf, sizeof(buf), "key \x01 mean %.2f", mean);
                    s += buf;
                }
            } else {
                if (mean > 0.999f) {
                    s += "incoming alpha is opaque \x03 is Hush's export on?";
                } else {
                    snprintf(buf, sizeof(buf), "incoming alpha, mean %.2f", mean);
                    s += buf;
                }
            }
            if (!grainOn) s += " (grain off)";
        }
        return s;
    }

    // Pack src RGB + the mask's matte (max of luma and alpha, robust to whether
    // Resolve delivers the key in RGB or in alpha) into a contiguous RGBA buffer
    // laid out exactly like renderCPU's, indexed from the render window origin.
    std::vector<float> packSrcWithMask(OFX::Image* src, OFX::Image* mask,
                                       const OfxRectI& win)
    {
        const int W = win.x2 - win.x1, H = win.y2 - win.y1;
        std::vector<float> buf(static_cast<size_t>(W) * H * 4, 0.0f);
        const bool maskRGBA = mask->getPixelComponents() == OFX::ePixelComponentRGBA;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const float* s = static_cast<float*>(src->getPixelAddress(win.x1 + x, win.y1 + y));
                float* d = &buf[(static_cast<size_t>(y) * W + x) * 4];
                if (s) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; }
                float m = 0.0f;
                const float* mp = static_cast<float*>(mask->getPixelAddress(win.x1 + x, win.y1 + y));
                if (mp) {
                    if (maskRGBA) {
                        const float luma = 0.2126f * mp[0] + 0.7152f * mp[1] + 0.0722f * mp[2];
                        m = std::max(luma, mp[3]);
                    } else {
                        m = mp[0];
                    }
                }
                d[3] = m < 0.0f ? 0.0f : (m > 1.0f ? 1.0f : m);
            }
        return buf;
    }


    // CPU reference path — packs to a contiguous frame (fetchImage buffers may
    // have padded rowBytes) and runs the SAME whole-frame entry point the tests
    // and the GPU ports are verified against, so the scope's measurement pass
    // is never duplicated. The GPU paths take Resolve's contiguous buffers.
    void renderCPU(OFX::Image* src, OFX::Image* dst, const SpeakParams& params,
                   const float* stockLut, const float* srcOverride = nullptr)
    {
        const OfxRectI b = src->getBounds();
        const int W = b.x2 - b.x1, H = b.y2 - b.y1;
        if (W <= 0 || H <= 0) return;
        std::vector<float> in(static_cast<size_t>(W) * H * 4, 0.0f), out(static_cast<size_t>(W) * H * 4, 0.0f);
        if (srcOverride) {
            // the packed src (RGB + mask matte in alpha) is already contiguous
            std::memcpy(in.data(), srcOverride, in.size() * sizeof(float));
        } else {
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const float* s = static_cast<float*>(src->getPixelAddress(b.x1 + x, b.y1 + y));
                    if (!s) continue;
                    float* d = &in[(static_cast<size_t>(y) * W + x) * 4];
                    d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3];
                }
        }
        speakcore::speakFrame(in.data(), W, H, params, out.data(), stockLut);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                float* dp = static_cast<float*>(dst->getPixelAddress(b.x1 + x, b.y1 + y));
                if (!dp) continue;
                const float* o = &out[(static_cast<size_t>(y) * W + x) * 4];
                dp[0] = o[0]; dp[1] = o[1]; dp[2] = o[2]; dp[3] = o[3];
            }
    }

    OFX::Clip* m_DstClip;
    OFX::Clip* m_SrcClip;
    OFX::Clip* m_MaskClip = nullptr;
    OFX::ChoiceParam*  m_InputCS;
    OFX::ChoiceParam*  m_OutputMode;
    OFX::ChoiceParam*  m_StockPreset;
    OFX::ChoiceParam*  m_FilmStock;
    OFX::DoubleParam*  m_PushPull;
    bool               m_StockMessage = false;   // a load-failure message is showing
    OFX::ChoiceParam*  m_FormatPreset;
    OFX::BooleanParam* m_EnableTone;
    OFX::DoubleParam*  m_Strength;
    OFX::DoubleParam*  m_Contrast;
    OFX::DoubleParam*  m_PrintShoulder;
    OFX::DoubleParam*  m_Toe;
    OFX::DoubleParam*  m_PrinterR;
    OFX::DoubleParam*  m_PrinterG;
    OFX::DoubleParam*  m_PrinterB;
    OFX::DoubleParam*  m_PrinterMaster;
    OFX::BooleanParam* m_EnableDye;
    OFX::DoubleParam*  m_SubSat;
    OFX::DoubleParam*  m_DyeCoupler;
    OFX::DoubleParam*  m_DyeKnee;
    OFX::BooleanParam* m_EnableSplit;
    OFX::DoubleParam*  m_SplitShadowR;
    OFX::DoubleParam*  m_SplitShadowG;
    OFX::DoubleParam*  m_SplitShadowB;
    OFX::DoubleParam*  m_SplitHighR;
    OFX::DoubleParam*  m_SplitHighG;
    OFX::DoubleParam*  m_SplitHighB;
    OFX::DoubleParam*  m_SplitPivot;
    OFX::DoubleParam*  m_SplitBalance;
    OFX::BooleanParam* m_EnableOptics;
    OFX::DoubleParam*  m_HalAmount;
    OFX::DoubleParam*  m_HalRadius;
    OFX::DoubleParam*  m_HalThresh;
    OFX::DoubleParam*  m_BloomAmount;
    OFX::DoubleParam*  m_BloomRadius;
    OFX::DoubleParam*  m_BloomVeil;
    OFX::DoubleParam*  m_VignAmount;
    OFX::DoubleParam*  m_VignField;
    OFX::DoubleParam*  m_WeaveAmount;
    OFX::DoubleParam*  m_WeaveSpeed;
    OFX::DoubleParam*  m_Exposure;          // M3
    OFX::DoubleParam*  m_HighlightRebuild;  // M3 (SpeakParams.sceneWhite)
    OFX::DoubleParam*  m_FlickerAmount;     // M3
    OFX::DoubleParam*  m_FlickerSpeed;      // M3
    OFX::DoubleParam*  m_Soften;            // M3
    OFX::DoubleParam*  m_ChromaAb;          // M3
    OFX::BooleanParam* m_EnableGrain;
    OFX::DoubleParam*  m_GrainAmount;
    OFX::DoubleParam*  m_GrainSize;
    OFX::DoubleParam*  m_GrainRough;
    OFX::DoubleParam*  m_GrainSoft;
    OFX::DoubleParam*  m_GrainColor;
    OFX::ChoiceParam*  m_MatteSource;
    OFX::BooleanParam* m_GrainMatte;      // v0.3 legacy carrier, secret
    OFX::DoubleParam*  m_GrainMatteFloor;
    OFX::ChoiceParam*  m_ViewMode;
    OFX::BooleanParam* m_ScopeHD;
    OFX::BooleanParam* m_ScopeDensity;
    OFX::BooleanParam* m_StatusStrip;
    OFX::ChoiceParam*  m_LookPreset;        // M4
    OFX::BooleanParam* m_EnableHalation;    // M4
    OFX::BooleanParam* m_EnableDiffusion;   // M4
    OFX::BooleanParam* m_EnableTemporal;    // M4
    std::vector<OFX::Param*> m_Look;        // M4: speaklook::kFields order
};

////////////////////////////////////////////////////////////////////////////////
// Factory
////////////////////////////////////////////////////////////////////////////////

SpeakPluginFactory::SpeakPluginFactory()
    : OFX::PluginFactoryHelper<SpeakPluginFactory>(kSpeakIdentifier, kSpeakVersionMajor, kSpeakVersionMinor)
{
}

void SpeakPluginFactory::describe(OFX::ImageEffectDescriptor& p_Desc)
{
    p_Desc.setLabels(kSpeakName, kSpeakName, kSpeakName);
    p_Desc.setPluginGrouping(kSpeakGrouping);
    p_Desc.setPluginDescription(kSpeakDescription);

    p_Desc.addSupportedContext(OFX::eContextFilter);
    p_Desc.addSupportedContext(OFX::eContextGeneral);
    p_Desc.addSupportedBitDepth(OFX::eBitDepthFloat);

    p_Desc.setSingleInstance(false);
    p_Desc.setHostFrameThreading(false);
    p_Desc.setSupportsMultiResolution(kSupportsMultiResolution);
    p_Desc.setSupportsTiles(kSupportsTiles);
    p_Desc.setTemporalClipAccess(false);   // single-frame effect
    p_Desc.setRenderTwiceAlways(false);
    p_Desc.setSupportsMultipleClipPARs(kSupportsMultipleClipPARs);

    p_Desc.setSupportsOpenCLRender(true);
    // The bundle directory, where the stock tables live (Contents/Resources).
    s_bundlePath = p_Desc.getPropertySet().propGetString(kOfxPluginPropFilePath, false);
#ifdef __APPLE__
    p_Desc.setSupportsMetalRender(true);
#endif
}

static OFX::DoubleParamDescriptor* sDefDouble(OFX::ImageEffectDescriptor& d, OFX::PageParamDescriptor* pg,
                                              const char* name, const char* label, const char* hint,
                                              double def, double mn, double mx, double inc,
                                              OFX::GroupParamDescriptor* parent)
{
    OFX::DoubleParamDescriptor* p = d.defineDoubleParam(name);
    p->setLabels(label, label, label);
    p->setScriptName(name);
    p->setHint(hint);
    p->setDefault(def);
    p->setRange(mn, mx);
    p->setIncrement(inc);
    p->setDisplayRange(mn, mx);
    if (parent) p->setParent(*parent);
    if (pg) pg->addChild(*p);
    return p;
}

static OFX::BooleanParamDescriptor* sDefBool(OFX::ImageEffectDescriptor& d, OFX::PageParamDescriptor* pg,
                                             const char* name, const char* label, const char* hint,
                                             bool def, OFX::GroupParamDescriptor* parent)
{
    OFX::BooleanParamDescriptor* p = d.defineBooleanParam(name);
    p->setLabels(label, label, label);
    p->setScriptName(name);
    p->setHint(hint);
    p->setDefault(def);
    if (parent) p->setParent(*parent);
    if (pg) pg->addChild(*p);
    return p;
}

// M4: a look control, its default and range from speak_looks.h (one table for
// the parameters, the Look presets and the preset gate).
static OFX::DoubleParamDescriptor* sDefLook(OFX::ImageEffectDescriptor& d, OFX::PageParamDescriptor* pg,
                                            const char* name, const char* label, const char* hint,
                                            double inc, OFX::GroupParamDescriptor* parent)
{
    const speaklook::Field* f = speaklook::field(name);
    return sDefDouble(d, pg, name, label, hint, f->def, f->mn, f->mx, inc, parent);
}
static OFX::BooleanParamDescriptor* sDefLookBool(OFX::ImageEffectDescriptor& d, OFX::PageParamDescriptor* pg,
                                                 const char* name, const char* label, const char* hint,
                                                 OFX::GroupParamDescriptor* parent)
{
    const speaklook::Field* f = speaklook::field(name);
    return sDefBool(d, pg, name, label, hint, f->def != 0.0, parent);
}
static OFX::GroupParamDescriptor* sGroup(OFX::ImageEffectDescriptor& d, const char* name, const char* label,
                                         bool open, const char* hint)
{
    OFX::GroupParamDescriptor* g = d.defineGroupParam(name);
    g->setLabels(label, label, label);
    g->setOpen(open);
    g->setHint(hint);
    return g;
}

void SpeakPluginFactory::describeInContext(OFX::ImageEffectDescriptor& p_Desc, OFX::ContextEnum /*p_Context*/)
{
    OFX::ClipDescriptor* srcClip = p_Desc.defineClip(kOfxImageEffectSimpleSourceClipName);
    srcClip->addSupportedComponent(OFX::ePixelComponentRGBA);
    srcClip->setSupportsTiles(kSupportsTiles);
    srcClip->setIsMask(false);

    OFX::ClipDescriptor* dstClip = p_Desc.defineClip(kOfxImageEffectOutputClipName);
    dstClip->addSupportedComponent(OFX::ePixelComponentRGBA);
    dstClip->setSupportsTiles(kSupportsTiles);

    // v0.3: the color-page-native handoff. A mask clip — Resolve feeds the
    // node's blue KEY input here — carries Hush's clean-confidence matte
    // WITHOUT it ever riding the RGB path's alpha, so nothing unpremultiplies
    // the picture. Optional: unconnected, Speak falls back to the incoming
    // alpha (the in-band path). Named "Matte" so the UI label reads right.
    OFX::ClipDescriptor* maskClip = p_Desc.defineClip("Matte");
    maskClip->addSupportedComponent(OFX::ePixelComponentRGBA);
    maskClip->addSupportedComponent(OFX::ePixelComponentAlpha);
    maskClip->setSupportsTiles(kSupportsTiles);
    maskClip->setIsMask(true);
    maskClip->setOptional(true);

    OFX::PageParamDescriptor* page = p_Desc.definePageParam("Controls");

    // M4 layout (docs/DESIGN.md §7): Look, Input / Output, Stock, Develop /
    // Finish, Halation, Grain, Diffusion, Optics, Temporal, Inspect. The
    // parameter ids are unchanged; every look control's default and range
    // come from speak_looks.h (sDefLook), the table the Look presets and the
    // preset gate read too.

    // ----------------------------------------------------------------- 1 · Look
    OFX::GroupParamDescriptor* grpLook = sGroup(p_Desc, "grpLook", "1 \xC2\xB7 Look", true,
        "Start here: a Look preset writes every control below to a restrained film look "
        "(stock, gauge, halation, grain, diffusion), and Strength mixes the whole look "
        "with the untouched input. Presets are modelled starting points, not "
        "measurements of any stock or camera.");
    {
        OFX::ChoiceParamDescriptor* c = p_Desc.defineChoiceParam("lookPreset");
        c->setLabels("Look", "Look", "Look");
        c->setHint("An applier, like Film Gauge: picking a look WRITES the controls below "
                   "(Film Stock, Exposure, Push / Pull, the group enables, Halation, Grain, "
                   "Diffusion, Optics, Temporal) and leaves them yours to trim. Grain is the "
                   "gauge's amount x the stock's grain coefficient (modelled, Kodak Vision3 "
                   "250D = 1). Highlight Rebuild is set for the current Input Color Space: "
                   "2.5 for Rec.709, 0 for scene-referred inputs (log, DWG, ACEScct, linear) "
                   "— set Input Color Space first. Exposure is set so 18% grey lands near "
                   "0.45 Rec.709.\n\n"
                   "35mm Tungsten Night — Vision3 500T, Super 35, visible halation.\n"
                   "35mm Daylight — Vision3 250D, Super 35.\n"
                   "16mm Documentary — Vision3 250D, 16mm grain, a little weave.\n"
                   "Super 8 Home Movie — Gold 200, Super 8 grain, weave, flicker, vignette, "
                   "light chromatic aberration.\n"
                   "Portrait Soft — Portra 400, softer contrast, softening and bloom.\n"
                   "Slide Vivid — Ektachrome E100, crisp, fine grain.\n"
                   "Mono Classic — Tri-X 400, monochrome grain.\n"
                   "Subtle Finish — Portra 160, 65mm, everything low: a finishing pass for AI "
                   "video.\n"
                   "Reset (neutral) — every look control back to its default (identity).\n\n"
                   "Stock names describe the emulated reference data only; not affiliated "
                   "with or endorsed by Kodak, Fujifilm or Ilford.");
        c->appendOption("\xE2\x80\x94 (leave as set)");
        for (int i = 0; i < speaklook::kPresetCount; ++i) c->appendOption(speaklook::kPresets[i].label);
        c->appendOption("Reset (neutral)");
        c->setDefault(SPEAK_LOOK_LEAVE);
        c->setParent(*grpLook);
        page->addChild(*c);
    }
    sDefLook(p_Desc, page, "strength", "Strength",
             "The global look mix. 0 = identity (untouched); 1 = the full look. Every stage "
             "rides it (Exposure and Highlight Rebuild included), so 0 is always the "
             "untouched image. Grain is the exception: it is set by its own Grain amount.",
             0.01, grpLook);

    // ------------------------------------------------------- 2 · Input / Output
    OFX::GroupParamDescriptor* grpIO = sGroup(p_Desc, "grpIO", "2 \xC2\xB7 Input / Output", true,
        "Tell the node what space it is in (OFX can't detect it) and how to hand the image "
        "back.");
    {
        OFX::ChoiceParamDescriptor* c = p_Desc.defineChoiceParam("inputColorSpace");
        c->setLabels("Input Color Space", "Input Color Space", "Input");
        c->setHint("The working space of this node. Default is Rec.709 (Gamma 2.4) — "
                   "Resolve's default DaVinci YRGB / Rec.709 project, and most AI video. On a "
                   "DaVinci Wide Gamut / Intermediate managed timeline pick that instead, or "
                   "match a manual-CST or ACES node if that's where this node sits.\n\n"
                   "Camera log: when the node sees the camera's own log (no CST ahead of "
                   "it), pick the camera's curve and gamut — ARRI LogC3 (EI 800) / AWG3, "
                   "ARRI LogC4 / AWG4, Sony S-Log3 / S-Gamut3.Cine, Apple Log / Rec.2020, "
                   "Blackmagic Film Gen 5 / Blackmagic Wide Gamut Gen 5. Each is the "
                   "manufacturer's published transfer function and primaries; a Film Stock "
                   "converts the gamut to DaVinci Wide Gamut and back, and Bake to Rec.709 "
                   "converts it to Rec.709. With Output on Working space the result is "
                   "returned in the same log.");
        c->appendOption("DaVinci Wide Gamut / Intermediate");
        c->appendOption("Rec.709 (Gamma 2.4)");
        c->appendOption("DaVinci Wide Gamut (Linear)");
        c->appendOption("ACEScct");
        c->appendOption("Linear");
        c->appendOption("ARRI LogC3 (EI 800) / AWG3");
        c->appendOption("ARRI LogC4 / AWG4");
        c->appendOption("Sony S-Log3 / S-Gamut3.Cine");
        c->appendOption("Apple Log / Rec.2020");
        c->appendOption("Blackmagic Film Gen 5 / BMD Wide Gamut Gen 5");
        c->setDefault(SPEAK_CS_REC709_G24);
        c->setParent(*grpIO);
        page->addChild(*c);
    }
    {
        OFX::ChoiceParamDescriptor* c = p_Desc.defineChoiceParam("outputMode");
        c->setLabels("Output", "Output", "Output");
        c->setHint("Working space returns the input space so Resolve Color Management "
                   "delivers Rec.709 / P3 / HDR from the same look (delivery-agnostic "
                   "default).\n\n"
                   "Bake to Rec.709 makes this the literal last node for NON-managed "
                   "projects: it converts to Rec.709 (Gamma 2.4) itself. DaVinci Wide Gamut "
                   "and the camera log inputs are converted to Rec.709 primaries; ACEScct and "
                   "Linear get the Rec.709 transfer without a gamut change.");
        c->appendOption("Working space (let RCM deliver)");
        c->appendOption("Bake to Rec.709");
        c->setDefault(SPEAK_OUT_WORKING);
        c->setParent(*grpIO);
        page->addChild(*c);
    }
    sDefLook(p_Desc, page, "highlightRebuild", "Highlight Rebuild (experimental)",
             "For display-referred (Rec.709) sources such as AI video: re-expands the top of "
             "the range so display white becomes a scene highlight this many stops brighter "
             "(1.0 -> 2^stops), before the film sees it. Without it a Rec.709 white is only "
             "~2.5 stops over 18% gray and a film print renders it as light grey, so the "
             "picture looks dim and flat. 18% gray and everything darker are untouched. One "
             "gain per pixel keeps hue and saturation ratios; it is read from the pixel's "
             "near-white content (its smallest channel with its luminance), so near-neutral "
             "highlights expand fully, pastels less and pure saturated colours not at all. "
             "This is an "
             "ESTIMATE: it widens clipped highlights into a range that does not exist in the "
             "source, so it invents highlight detail rather than recovering it, and results "
             "vary from clip to clip. Leave it at 0 for log and other scene-referred inputs. "
             "Rides Strength. 0 = off, bit-exact.",
             0.05, grpIO);

    // ---------------------------------------------------------------- 3 · Stock
    OFX::GroupParamDescriptor* grpStock = sGroup(p_Desc, "grpStock", "3 \xC2\xB7 Stock", true,
        "The tone stage: a baked film stock (Film Stock) or Speak's own parametric negative "
        "and print curves, and the scene exposure that feeds it. Tick Scope: H&D Curves to "
        "watch it.");
    {
        OFX::ChoiceParamDescriptor* c = p_Desc.defineChoiceParam("filmStock");
        c->setLabels("Film Stock", "Film Stock", "Stock");
        c->setHint("Parametric (curves) is Speak's own tone spine below (Stock Family, "
                   "Contrast, Shoulder, Toe) and renders exactly as before.\n\n"
                   "A named stock replaces that spine with baked two-stage tables from "
                   "AllastorV/Fixer's spectral model of the stock's published data sheet "
                   "(Apache 2.0): scene light -> the negative (three development slots, "
                   "mixed by Push / Pull) -> printer lights -> the print (Kodak 2383 for "
                   "cinema negatives, Kodak Endura for still negatives, Ilford Multigrade IV "
                   "RC for Tri-X; Ektachrome is a slide, viewed directly). The result is "
                   "the finished print as projected: do not add another tone mapping (DRT) "
                   "after this node. Halation re-exposes the negative in this mode too; "
                   "Strength mixes it with the input. Picking a stock here leaves Grain "
                   "alone (only a Look preset writes grain).\n\n"
                   "Reference emulations only, not affiliated with or endorsed by Kodak, "
                   "Fujifilm or Ilford; the data are approximate digitizations of their "
                   "published technical data.");
        c->appendOption("Parametric (curves)");
        for (int i = 0; i < speakstock::kStockCount; ++i) c->appendOption(speakstock::kStocks[i].label);
        c->setDefault(static_cast<int>(speaklook::field("filmStock")->def));
        c->setParent(*grpStock);
        page->addChild(*c);
    }
    sDefLook(p_Desc, page, "exposure", "Exposure (stops)",
             "Scene exposure in stops, applied to the decoded scene light ahead of everything "
             "else (vignette, halation, the film stock or tone curve), so +1 is exactly twice "
             "the light for every stage and the scopes. Rides Strength. 0 = off, bit-exact.",
             0.01, grpStock);
    sDefLookBool(p_Desc, page, "enableTone", "Enable Film Tone",
             "Toggle the parametric tone scale to compare against the untouched image. "
             "A named Film Stock is its own tone stage, so this toggle rests there.", grpStock);
    {
        OFX::ChoiceParamDescriptor* c = p_Desc.defineChoiceParam("stockPreset");
        c->setLabels("Stock Family", "Stock Family", "Family");
        c->setHint("A tone-spine starting point for Parametric mode. These are FAMILY SHAPES "
                   "from published sensitometry (data-sheet curve families), gray-balanced, "
                   "stated as modelled — no commercial stock is cloned or named. Selecting one "
                   "also moves Contrast / Shoulder / Toe to the family's own values so you can "
                   "see what it did and trim from there. The H&D scope shows the exact "
                   "curves in use, always.\n\n"
                   "Neutral — the gray-balanced reference spine (system gamma ~1.36).\n"
                   "Long latitude — modern camera negative through a standard print: soft "
                   "knee, generous highlight run, system gamma ~1.15 (the softest).\n"
                   "Punchy print — classic negative through a hard release print: fast "
                   "mid climb, firm toe, system gamma ~1.7.\n"
                   "Chrome — reversal-like: steep, deep blacks, abrupt shoulder, system "
                   "gamma ~1.8 (the steepest). Unforgiving on purpose.");
        c->appendOption("Neutral (reference)");
        c->appendOption("Long latitude (modern negative)");
        c->appendOption("Punchy print (classic)");
        c->appendOption("Chrome (reversal-like)");
        c->setDefault(static_cast<int>(speaklook::field("stockPreset")->def));
        c->setParent(*grpStock);
        page->addChild(*c);
    }
    sDefLook(p_Desc, page, "contrast", "Contrast (Print Gamma)",
             "Scales the print's contrast index. 1 keeps the stock's native ~1.4 system "
             "gamma; higher is punchier, lower is softer. Parametric only.", 0.01, grpStock);
    sDefLook(p_Desc, page, "printShoulder", "Print Shoulder",
             "Highlight roll-off sharpness of the print curve. Lower = longer, gentler "
             "shoulder (more highlight compression). Parametric only.", 0.05, grpStock);
    sDefLook(p_Desc, page, "toe", "Print Toe",
             "Shadow foot sharpness of the print curve. Lower = longer, gentler toe "
             "(more shadow lift). Parametric only.", 0.05, grpStock);

    // ------------------------------------------------------ 4 · Develop / Finish
    OFX::GroupParamDescriptor* grpDevelop = sGroup(p_Desc, "grpDevelop", "4 \xC2\xB7 Develop / Finish", false,
        "Develop: push / pull and printer lights, inside the film stage. Finish: subtractive "
        "colour and split toning on the finished print, in density like real dyes — they "
        "work on any grade, with or without a stock.");
    sDefLook(p_Desc, page, "pushPull", "Push / Pull (stops)",
             "Development of the selected film stock, in stops: + pushes (more contrast), "
             "- pulls (less). Mixes Fixer's three development slots (under / normal / over, "
             "negative contrast 0.85 / 1 / 1.15) with a smooth weight; +-2 is the full slot. "
             "Film Stock only.", 0.01, grpDevelop);
    sDefLook(p_Desc, page, "printerR", "Printer Light R",
             "Red color timing in printer points (1 pt = 0.025 logE), injected between "
             "the negative and print: + points print denser in that layer, so less red "
             "on screen. Applies to the parametric spine and to film-stock negatives; "
             "Tri-X uses Master only and Ektachrome (a slide, no print) uses none.",
             0.1, grpDevelop);
    sDefLook(p_Desc, page, "printerG", "Printer Light G",
             "Green color timing in printer points.", 0.1, grpDevelop);
    sDefLook(p_Desc, page, "printerB", "Printer Light B",
             "Blue color timing in printer points.", 0.1, grpDevelop);
    sDefLook(p_Desc, page, "printerMaster", "Printer Light Master",
             "Master printing exposure in points — an overall lighter/darker print.",
             0.1, grpDevelop);
    sDefLookBool(p_Desc, page, "enableDye", "Enable Subtractive Color",
             "Toggle the density-domain color stage to compare.", grpDevelop);
    sDefLook(p_Desc, page, "subSat", "Subtractive Saturation",
             "Saturation the film way: each dye's density deviation from neutral is "
             "amplified, so highlight chroma self-compresses toward base white instead of "
             "clipping the way a normal saturation does. Neutral tones are untouched by "
             "construction. 0 = off.", 0.01, grpDevelop);
    sDefLook(p_Desc, page, "dyeCoupler", "Color Coupler (Punch)",
             "Inter-image coupling — the dyes' unwanted absorptions. Adds film's colour "
             "separation and bends hues toward the dye axes; zero on the neutral axis by "
             "construction. 0 = off.", 0.01, grpDevelop);
    sDefLook(p_Desc, page, "dyeKnee", "Dye Dmax Knee",
             "Soft ceiling on dye density, so deep colours self-limit like a real emulsion "
             "instead of running away. Lower = tighter. 0 = no ceiling.", 0.05, grpDevelop);
    sDefLookBool(p_Desc, page, "enableSplit", "Enable Split Toning",
             "Toggle the density-domain split to compare. Split toning is the lift/gamma/gain "
             "replacement done in density: tints are per-channel DENSITY offsets weighted by "
             "tonal zones anchored to the working H&D curve, so mid-gray cannot drift.",
             grpDevelop);
    sDefLook(p_Desc, page, "splitShadowR", "Shadow Tint R (density)",
             "Red density added in the shadows. POSITIVE removes red (cooler); negative adds "
             "red (warmer). Density offsets are multiplicative in light, which is why hue holds.",
             0.005, grpDevelop);
    sDefLook(p_Desc, page, "splitShadowG", "Shadow Tint G (density)",
             "Green density added in the shadows.", 0.005, grpDevelop);
    sDefLook(p_Desc, page, "splitShadowB", "Shadow Tint B (density)",
             "Blue density added in the shadows.", 0.005, grpDevelop);
    sDefLook(p_Desc, page, "splitHighR", "Highlight Tint R (density)",
             "Red density added in the highlights.", 0.005, grpDevelop);
    sDefLook(p_Desc, page, "splitHighG", "Highlight Tint G (density)",
             "Green density added in the highlights.", 0.005, grpDevelop);
    sDefLook(p_Desc, page, "splitHighB", "Highlight Tint B (density)",
             "Blue density added in the highlights.", 0.005, grpDevelop);
    sDefLook(p_Desc, page, "splitPivot", "Split Pivot (stops)",
             "Moves the untouched mid zone up or down the tone scale, in stops from 18% gray. "
             "Whatever sits at the pivot is never tinted.", 0.05, grpDevelop);
    sDefLook(p_Desc, page, "splitBalance", "Zone Width",
             "How wide the untouched mid zone is. Narrow = shadows and highlights tint close to "
             "mid-gray; wide = only the extremes tint.", 0.01, grpDevelop);

    // ------------------------------------------------------------- 5 · Halation
    // Its controls are deliberately few: every exposed knob is an honesty
    // liability, and the AH weighting is a modelled default gated by
    // test/proto_halation.cpp rather than a knob.
    OFX::GroupParamDescriptor* grpHalation = sGroup(p_Desc, "grpHalation", "5 \xC2\xB7 Halation", true,
        "Light that bounced off the film base and re-exposed the negative from behind: the "
        "red glow around highlights. It needs a negative to re-expose, so it works with a "
        "Film Stock or with Enable Film Tone on, and is greyed otherwise. View -> Halation "
        "Scatter shows exactly what it adds.");
    sDefLookBool(p_Desc, page, "enableHalation", "Enable Halation",
             "Toggle halation to compare. Needs a Film Stock or Enable Film Tone (no negative, "
             "nothing to re-expose).", grpHalation);
    sDefLook(p_Desc, page, "halAmount", "Halation",
             "How much scattered light re-exposes the negative. 0 is off and is bit-exact "
             "identity — the whole scatter pass is skipped. Raise for the red bloom around "
             "highlights that reads as film.", 0.01, grpHalation);
    sDefLook(p_Desc, page, "halRadius", "Halation Radius",
             "How far the light spreads, as a percentage of frame HEIGHT — so it holds its "
             "scale on a proxy and at full res. Around 1% is the order of real 35mm "
             "base-reflection geometry; it is a starting point, not a measured stock.",
             0.01, grpHalation);
    sDefLook(p_Desc, page, "halThresh", "Halation Threshold",
             "Scene-linear level above which light scatters. This is a practical control for "
             "keeping the effect in the highlights, not a property of film — real emulsion "
             "scatters every photon.", 0.01, grpHalation);

    // ---------------------------------------------------------------- 6 · Grain
    // Standalone (no spine required): grain is the emulsion's own noise on
    // whatever image arrives. Density-domain, per dye layer, boils every frame.
    OFX::GroupParamDescriptor* grpGrain = sGroup(p_Desc, "grpGrain", "6 \xC2\xB7 Grain", true,
        "Film grain as DENSITY noise: the dye clouds are the image, so grain "
        "multiplies light instead of adding video noise on top - shadows are loud, "
        "paper white is grainless, and no value can go negative. Independent every "
        "frame (real grain boils). Set View to Grain to see exactly what is added.\n\n"
        "The grain is DISPLAY-REFERRED: it lands on the finished look's print "
        "density, after the tone scale — where the projector puts it. It is not "
        "scene noise and does not pretend to be.");
    sDefLookBool(p_Desc, page, "enableGrain", "Enable Grain",
             "Toggle the grain stage to compare.", grpGrain);
    {
        OFX::ChoiceParamDescriptor* c = p_Desc.defineChoiceParam("formatPreset");
        c->setLabels("Film Gauge", "Film Gauge", "Gauge");
        c->setHint("Sets Grain, Grain Size, Grain Roughness (Softness to 0) and Halation "
                   "Radius TOGETHER for a film gauge. A smaller frame is magnified more to "
                   "fill the screen, so its grain reads louder and coarser. With G = "
                   "(18.66 / frame height)^0.8 — aperture heights Super 8 4.01, 16mm 7.49, "
                   "Super 16 7.41, 35mm 2-perf 9.35, Super 35 18.66, 65mm 23.01 mm: Grain = G "
                   "(Super 8 ~3.4, 16mm ~2.1, Super 35 1.0, 65mm ~0.85), Grain Size = 0.148 x G "
                   "(Super 35 ~1.6 px at 1080p, Super 8 ~5.5 px), Roughness = 0.3 x (G - 1) up "
                   "to 0.8 (0 at Super 35 and 65mm). These grain values are MODELLED, not "
                   "measurements of any stock. Halation Radius stays physical: the ~0.23 mm "
                   "base-reflection ring divided by the frame height. An applier: it moves "
                   "the sliders and leaves them yours; it does not switch Enable Grain or "
                   "Enable Halation on, and leaves Grain Colour alone. A Look preset sets the "
                   "gauge's values itself (with the stock's grain coefficient) and returns "
                   "this to (leave as set).");
        c->appendOption("\xE2\x80\x94 (leave as set)");
        c->appendOption("Super 8");
        c->appendOption("16mm");
        c->appendOption("Super 16");
        c->appendOption("35mm 2-perf");
        c->appendOption("Super 35 (4-perf)");
        c->appendOption("65mm");
        c->setDefault(static_cast<int>(speaklook::field("formatPreset")->def));
        c->setParent(*grpGrain);
        page->addChild(*c);
    }
    sDefLook(p_Desc, page, "grainAmount", "Grain",
             "Granularity: the RMS density fluctuation, rising with density (sqrt(D), the "
             "published granularity-vs-density behaviour family). 1.0 is the Super 35 "
             "reference: at 1080p it moves an 18% gray Rec.709 frame by ~0.012 RMS (~3 of "
             "255) per channel — a MODELLED level, not a measured stock. Smaller gauges "
             "need more (Film Gauge writes up to ~3.4); 4 is the ceiling. 0 = off, "
             "bit-exact.", 0.01, grpGrain);
    sDefLook(p_Desc, page, "grainSize", "Grain Size",
             "Grain pitch as a percentage of frame HEIGHT, so the physical size holds from "
             "proxy to full res. 0.15 is the Super 35 gauge (~1.6 px at 1080p); the Super 8 "
             "gauge writes ~0.51. Bigger reads as a smaller gauge or a faster, chunkier stock.",
             0.01, grpGrain);
    sDefLook(p_Desc, page, "grainRough", "Grain Roughness",
             "Mixes pixel-scale noise into the grain: harder, grittier clumps. Moves the "
             "grain's spectrum toward finer detail while the overall RMS holds (within "
             "~10%). At 1, half the grain's power is pixel-scale. 0 = the plain grain, "
             "bit-exact.", 0.01, grpGrain);
    sDefLook(p_Desc, page, "grainSoft", "Grain Softness",
             "Mixes in the same grain one octave larger: rounder, mushier clumps. Moves "
             "the spectrum toward coarser detail while the overall RMS holds (within "
             "~10%). At 1, half the grain's power is the larger octave. 0 = the plain "
             "grain, bit-exact.", 0.01, grpGrain);
    sDefLook(p_Desc, page, "grainColor", "Grain Colour",
             "How independently the three dye layers' grain moves. 0 = monochrome grain "
             "(one shared pattern in R, G and B — grain shows as light/dark only); 1 = fully "
             "independent layers (strong colour speckle at heavy amounts). In between the "
             "channels are correlated by 1 - Colour. Each channel's grain strength is the "
             "same at every setting; lower values read as more luma grain because the "
             "channels move together. 0.3 is a modelled default, not a measured stock.",
             0.01, grpGrain);
    {
        // v1.0 (SPEC-1.0 §1): the matte source is a CHOICE, never a fallback.
        OFX::ChoiceParamDescriptor* c = p_Desc.defineChoiceParam("matteSource");
        c->setLabels("Matte Source", "Matte Source", "Matte");
        c->setHint("What keys the grain on Hush's clean-confidence matte: full grain where "
                   "the matte is 1, the Floor where it is 0.\n\n"
                   "Off — grain is uniform; alpha passes through untouched.\n\n"
                   "Key input — the BLUE key wire (the color-page recipe):\n"
                   "  1. Hush node: Export Clean Matte to Alpha ON, then right-click the "
                   "node -> OFX Alpha -> Enable.\n"
                   "  2. Drag the blue wire: Hush's key output -> THIS node's key input.\n"
                   "  3. Set this to Key input.\n"
                   "No key wired? Grain holds at the Matte Floor — absence means absence; "
                   "nothing silently substitutes. The status strip says so.\n\n"
                   "Incoming alpha — reads the alpha riding the RGB connection instead "
                   "(Fusion page / in-band workflows), by explicit choice only.\n\n"
                   "Any active source is CONSUMED here: Speak's output alpha is forced "
                   "opaque, so the matte never rides further downstream where host alpha "
                   "math could touch the picture. See View -> Setup Guide.");
        c->appendOption("Off");
        c->appendOption("Key input (blue wire)");
        c->appendOption("Incoming alpha (Fusion / in-band)");
        c->setDefault(SPEAK_MATTE_OFF);
        c->setParent(*grpGrain);
        page->addChild(*c);
    }
    {
        // The v0.3 bool, kept SECRET so old projects restore their value and
        // the live migration in effectiveMatteSource can preserve renders.
        // The first explicit Matte Source choice retires it (changedParam).
        OFX::BooleanParamDescriptor* b = p_Desc.defineBooleanParam("grainMatte");
        b->setLabels("Use Incoming Matte (v0.3)", "Use Incoming Matte (v0.3)",
                     "Use Incoming Matte (v0.3)");
        b->setScriptName("grainMatte");
        b->setHint("Legacy v0.3 toggle, migrated to Matte Source. Not shown.");
        b->setDefault(false);
        b->setIsSecret(true);
        b->setParent(*grpGrain);
        page->addChild(*b);
    }
    sDefDouble(p_Desc, page, "grainMatteFloor", "Matte Floor",
               "Grain amount where the matte is 0 (protected motion). The real noise is still "
               "there, so a little added grain usually blends better than none. Also the "
               "grain level everywhere when Key input is selected but no key is wired.",
               0.35, 0.0, 1.0, 0.01, grpGrain);

    // ------------------------------------------------------------ 7 · Diffusion
    OFX::GroupParamDescriptor* grpDiffusion = sGroup(p_Desc, "grpDiffusion", "7 \xC2\xB7 Diffusion", true,
        "Glare and diffusion in the viewing optics, after the print: bloom with its veiling "
        "floor (energy-conserving by construction) and softening, a fine diffusion that "
        "blurs the picture but not the grain. View -> Bloom shows the bloom's signed "
        "change.");
    sDefLookBool(p_Desc, page, "enableDiffusion", "Enable Diffusion",
             "Toggle bloom and softening to compare.", grpDiffusion);
    sDefLook(p_Desc, page, "bloomAmount", "Bloom",
             "Glare in the viewing optics, AFTER the print: an energy-conserving mix — the "
             "halo's light is borrowed from the highlight, never invented (total linear "
             "energy is preserved; that is a gate, not a wish). Spectrally neutral: a blue "
             "neon blooms blue, where halation glows red. 0 = off, bit-exact.",
             0.01, grpDiffusion);
    sDefLook(p_Desc, page, "bloomRadius", "Bloom Radius",
             "Scatter radius as a percentage of frame HEIGHT (holds its scale from proxy to "
             "full res). Wider than halation by nature — glare comes from the whole optical "
             "train. The default is a modelled clean-projection value, not a measured lens.",
             0.01, grpDiffusion);
    sDefLook(p_Desc, page, "bloomVeil", "Veiling Floor",
             "The far-field share of the scattered light: a uniform lift that scales with the "
             "frame's own luminance (the published veiling-glare behaviour of camera optics). "
             "Raising it trades halo for floor; the trade is energy-neutral away from the "
             "frame edges (border clamp leaks a little at the very edge, as with halation).",
             0.01, grpDiffusion);
    sDefLook(p_Desc, page, "soften", "Softening",
             "A weak diffusion against over-sharp sources (AI and heavily sharpened video): "
             "mixes the picture toward a small blur of itself (sigma ~1.2 px at 1080p, a "
             "fixed fraction of frame HEIGHT so it holds from proxy to full res). Mean-"
             "preserving: flat areas are untouched. Applied BEFORE the grain, so the grain "
             "stays as sharp as the Grain controls set it. The blur size and the strength at "
             "1 are modelled defaults. 0 = off, bit-exact.",
             0.01, grpDiffusion);

    // --------------------------------------------------------------- 8 · Optics
    OFX::GroupParamDescriptor* grpOptics = sGroup(p_Desc, "grpOptics", "8 \xC2\xB7 Optics", true,
        "The taking lens: the cos^4 vignette on the light ENTERING the negative, and lateral "
        "chromatic aberration.");
    sDefLookBool(p_Desc, page, "enableOptics", "Enable Optics",
             "Toggle the vignette and chromatic aberration to compare. (Until M4 this toggle, "
             "then \"Enable Light\", switched every optical module; halation, diffusion and "
             "the temporal modules now have their own.)", grpOptics);
    sDefLook(p_Desc, page, "vignAmount", "Vignette",
             "Natural cos^4 illumination falloff of the taking lens, applied to the light "
             "BEFORE the negative — corners ride down the film toe (contrast and color shift "
             "like film, not like a darkened overlay), and vignetted light no longer halates. "
             "Mixes toward the cos^4 floor only; mechanical (hood/filter) vignetting is not "
             "modelled. 0 = off, bit-exact.", 0.01, grpOptics);
    sDefLook(p_Desc, page, "vignField", "Vignette Field Angle",
             "Half-diagonal field of view in degrees — the lens this pretends to be. 27 is "
             "about a normal lens; wider angles fall off harder. A modelled default, not a "
             "measured lens.", 0.1, grpOptics);
    sDefLook(p_Desc, page, "chromaAb", "Chromatic Aberration",
             "Lateral colour of the lens: red scaled out of the frame centre, blue in, green "
             "untouched, growing toward the edges. At 1 the corners split by 0.3% of frame "
             "height each way (~3 px at 1080p) — a modelled ceiling kept low on purpose. It "
             "runs in the same final resample as the gate weave, so the grain splits with the "
             "picture at the edges, which a real lens would not do. Result view only. 0 = off, "
             "bit-exact.", 0.01, grpOptics);

    // ------------------------------------------------------------- 9 · Temporal
    OFX::GroupParamDescriptor* grpTemporal = sGroup(p_Desc, "grpTemporal", "9 \xC2\xB7 Temporal", false,
        "The transport: gate weave (sub-pixel picture wander) and flicker (exposure wander). "
        "Both are deterministic functions of the frame number, so scrubbing repeats exactly. "
        "Grouped here for the UI; flicker is applied with the exposure, ahead of the film "
        "stock, and the weave in the final resample.");
    sDefLookBool(p_Desc, page, "enableTemporal", "Enable Temporal",
             "Toggle gate weave and flicker to compare.", grpTemporal);
    sDefLook(p_Desc, page, "weaveAmount", "Gate Weave",
             "The transport's picture-position wander, as a percentage of frame height "
             "(0.05 is about half a pixel at 1080p). A deterministic function of the frame "
             "number — scrubbing repeats exactly, renders are identical everywhere. Result "
             "view only; diagnostic views hold still. 0 = off, bit-exact.", 0.005, grpTemporal);
    sDefLook(p_Desc, page, "weaveSpeed", "Weave Speed",
             "Time scale of the weave pattern. 1 = the modelled default transport; higher "
             "is a nervier gate, lower a lazier one.", 0.01, grpTemporal);
    sDefLook(p_Desc, page, "flickerAmount", "Flicker (stops)",
             "Frame-to-frame exposure wander of the shutter and lamp, in stops: the whole "
             "frame brightens and darkens together, never by more than this amount, before "
             "the film stock or tone curve. A deterministic function of the frame number "
             "(slow, smooth noise, centred on 0) — scrubbing repeats exactly. 0 = off, "
             "bit-exact.", 0.005, grpTemporal);
    sDefLook(p_Desc, page, "flickerSpeed", "Flicker Speed",
             "Time scale of the flicker pattern. 1 = the modelled default (wander over 2 to 8 "
             "frames); higher is faster, lower slower.", 0.01, grpTemporal);

    // ------------------------------------------------------------- 10 · Inspect
    OFX::GroupParamDescriptor* grpInspect = sGroup(p_Desc, "grpInspect", "10 \xC2\xB7 Inspect", true,
        "Views and the read-only scopes. Turn scopes off before rendering.");
    {
        OFX::ChoiceParamDescriptor* c = p_Desc.defineChoiceParam("viewMode");
        c->setLabels("View", "View", "View");
        c->setHint("Result / Split (input | result) / Input for comparing. Halation Scatter shows "
                   "the scattered light on its own, in the same units as the picture — it is not "
                   "brightened to look impressive, so a small halo correctly looks small. Bloom "
                   "shows that module's SIGNED change on gray: the darkening at a source is the "
                   "same light as the glow around it, and neither is ever auto-gained.");
        c->appendOption("Result");
        c->appendOption("Split (Input | Result)");
        c->appendOption("Input (Original)");
        c->appendOption("Halation Scatter (isolated)");
        c->appendOption("Grain (isolated, on gray)");
        c->appendOption("Bloom (isolated, signed, on gray)");
        c->appendOption("Setup Guide (the Hush handoff)");
        c->setDefault(SPEAK_VIEW_RESULT);
        c->setParent(*grpInspect);
        page->addChild(*c);
    }
    sDefBool(p_Desc, page, "statusStrip", "Status Strip",
             "One line at the bottom-left of the frame: the active stages (numbered by "
             "group), the matte source and its LIVE state (key wired or not, matte mean, "
             "opaque-alpha warning). Drawn by the render kernel itself, so it can never "
             "disagree with the pixels — and burned into the frame like the scopes, so TURN "
             "IT OFF BEFORE DELIVERING. Off by default so it never lands in a "
             "render; turn it on to check that a matte is really arriving. It "
             "draws nothing while the effect is bit-exact identity.",
             false, grpInspect);
    sDefBool(p_Desc, page, "scopeHD", "Scope: H&D Curves",
             "Draws the applied per-channel characteristic curves in the viewer (top-left) with "
             "this frame's exposure histogram on the logE axis — the exact curve the pixels use, "
             "sampled from the render kernel. Turn off before rendering.",
             false, grpInspect);
    sDefBool(p_Desc, page, "scopeDensity", "Scope: Density (Status-M)",
             "Draws an RGB parade of the RESULT's film density in the viewer (top-right), with "
             "markers at paper white and 18% gray. Measured from the frame by the same look the "
             "pixels get. Turn off before rendering.",
             false, grpInspect);
}

OFX::ImageEffect* SpeakPluginFactory::createInstance(OfxImageEffectHandle p_Handle, OFX::ContextEnum /*p_Context*/)
{
    return new SpeakPlugin(p_Handle);
}

namespace speakofx {
void registerSpeak(OFX::PluginFactoryArray& p_FactoryArray)
{
    static SpeakPluginFactory speakFactory;
    p_FactoryArray.push_back(&speakFactory);
}
}
