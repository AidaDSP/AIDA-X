/*
 * AIDA-X DPF plugin — Comp 3 "Acid-Lime Boutique Head" NanoVG UI
 * Copyright (C) 2023 Filipe Coelho <falktx@falktx.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "DistrhoUI.hpp"
#include "DistrhoPluginCommon.hpp"
#include "DistrhoPluginUtils.hpp"
#include "DistrhoStandaloneUtils.hpp"

#include "Fonts.hpp"
#include "Graphics.hpp"

#if AIDAX_WITH_STANDALONE_CONTROLS
# include "Blendish.hpp"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

START_NAMESPACE_DISTRHO

// --------------------------------------------------------------------------------------------------------------------
// Comp 3 design tokens (matches DESIGN.md)

namespace Comp3 {
static constexpr float kStageW = 1280.f;
static constexpr float kStageH = 720.f;
static constexpr float kPi     = 3.14159265358979323846f;
static constexpr float kMinAngle = -2.35619449f; // -135 deg
static constexpr float kMaxAngle =  2.35619449f; // +135 deg

static inline Color rgb(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return Color(r, g, b, a / 255.f);
}

static const Color kStageObsidian   = rgb(0x12, 0x12, 0x10);
static const Color kHeaderCharcoal  = rgb(0x22, 0x22, 0x20);
static const Color kFooterCharcoal  = rgb(0x17, 0x17, 0x16);
static const Color kBarBorder       = rgb(0x33, 0x32, 0x2E);
static const Color kSlotRecess      = rgb(0x18, 0x18, 0x16);
static const Color kSlotBorder      = rgb(0x3A, 0x39, 0x34);
static const Color kSlotBorderHover = rgb(0x57, 0x56, 0x4E);
static const Color kPillSurface     = rgb(0x1F, 0x20, 0x1D);
static const Color kPillBorder      = rgb(0x3E, 0x3F, 0x39);
static const Color kPillActiveOlive = rgb(0x2A, 0x39, 0x11);
static const Color kAcidLime        = rgb(0x9E, 0xF9, 0x02);
static const Color kSignalWireOlive = rgb(0x5E, 0x84, 0x14);
static const Color kBaffleInk       = rgb(0x16, 0x24, 0x06);
static const Color kBaffleSubInk    = rgb(0x24, 0x38, 0x07);
static const Color kMeterGreen      = rgb(0xA4, 0xF4, 0x4D);
static const Color kMeterYellow     = rgb(0xF4, 0xF1, 0x4D);
static const Color kMeterRed        = rgb(0xF4, 0x4D, 0x50);
static const Color kMeterUnlit      = rgb(0x25, 0x26, 0x21);
static const Color kMeterWell       = rgb(0x10, 0x10, 0x0E);
static const Color kIvory           = rgb(0xDB, 0xD8, 0xCE);
static const Color kBrass           = rgb(0xCF, 0xC7, 0xB2);
static const Color kDialTickMinor   = rgb(0x8F, 0x88, 0x75);
static const Color kMuted           = rgb(0xA6, 0xA5, 0x9C);
static const Color kLocked          = rgb(0x7E, 0x7A, 0x70);

struct Rect {
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
    float cx() const { return x + w * 0.5f; }
    float cy() const { return y + h * 0.5f; }
    float right() const { return x + w; }
    float bottom() const { return y + h; }
    bool contains(float px, float py) const {
        return px >= x && px <= x + w && py >= y && py <= y + h;
    }
    Rect sub(float lf, float tf, float wf, float hf) const {
        return { x + w * lf, y + h * tf, w * wf, h * hf };
    }
};

enum DialScale { kScaleZeroToTen, kScaleCenterZero, kScaleTicksOnly };

struct KnobSpec {
    Parameters param;
    const char* label;
    float xFrac;
    DialScale scale;
    uint8_t minInputDim; // 0 = always active, 2/3 = conditioning knob
};

static const KnobSpec kKnobs[9] = {
    { kParameterINLEVEL,    "INPUT",    0.2016f, kScaleZeroToTen,  0 },
    { kParameterPARAM1,     "PARAM 1",  0.2859f, kScaleTicksOnly,  2 },
    { kParameterPARAM2,     "PARAM 2",  0.3547f, kScaleTicksOnly,  3 },
    { kParameterBASSGAIN,   "BASS",     0.4844f, kScaleCenterZero, 0 },
    { kParameterMIDGAIN,    "MID",      0.5531f, kScaleCenterZero, 0 },
    { kParameterTREBLEGAIN, "TREBLE",   0.6219f, kScaleCenterZero, 0 },
    { kParameterDEPTH,      "DEPTH",    0.7047f, kScaleTicksOnly,  0 },
    { kParameterPRESENCE,   "PRESENCE", 0.7734f, kScaleTicksOnly,  0 },
    { kParameterOUTLEVEL,   "OUTPUT",   0.8578f, kScaleZeroToTen,  0 },
};

struct SwitchSpec {
    Parameters param;
    const char* topLabel;
    const char* botLabel;
    float xFrac;
    bool invertDisplay; // true for GLOBALBYPASS (0 = ON/UP, 1 = BYP/DOWN)
};

static const SwitchSpec kSwitches[3] = {
    { kParameterGLOBALBYPASS, "ON",   "BYP",  0.1391f, true  },
    { kParameterEQPOS,        "PRE",  "POST", 0.4125f, false },
    { kParameterMTYPE,        "PEAK", "BP",   0.9156f, false },
};

struct TrimSpec {
    Parameters param;
    const char* label;
};

static const TrimSpec kTrims[5] = {
    { kParameterBASSFREQ,   "BFREQ" },
    { kParameterMIDFREQ,    "MFREQ" },
    { kParameterMIDQ,       "MID Q" },
    { kParameterTREBLEFREQ, "TFREQ" },
    { kParameterINLPF,      "ALIAS" },
};

struct SectionHeader {
    const char* label;
    float xFrac;
};

static const SectionHeader kHeaders[5] = {
    { "POWER & INPUT", 0.1466f },
    { "NEURAL",        0.3422f },
    { "TONE STACK",    0.5526f },
    { "POWER AMP",     0.7393f },
    { "MASTER",        0.8818f },
};

static inline float clamp01(float v) {
    return std::max(0.f, std::min(1.f, v));
}

static inline float toNorm(Parameters p, float plain) {
    const auto& r = kParameters[p].ranges;
    if (r.max <= r.min)
        return 0.f;
    return clamp01((plain - r.min) / (r.max - r.min));
}

static inline float fromNorm(Parameters p, float norm) {
    const auto& r = kParameters[p].ranges;
    return r.min + clamp01(norm) * (r.max - r.min);
}

static String shortFileName(const String& path) {
    if (path.isEmpty())
        return String("default");
    const char* s = path.buffer();
    const char* slash = std::strrchr(s, '/');
    const char* bslash = std::strrchr(s, '\\');
    const char* sep = (slash > bslash) ? slash : bslash;
    return String(sep ? sep + 1 : s);
}

static void formatParamReadout(char* buf, size_t n, Parameters p, float val, bool locked) {
    if (locked) {
        std::snprintf(buf, n, "N/A");
        return;
    }
    switch (p) {
    case kParameterINLEVEL:
    case kParameterOUTLEVEL:
    case kParameterBASSGAIN:
    case kParameterMIDGAIN:
    case kParameterTREBLEGAIN:
    case kParameterDEPTH:
    case kParameterPRESENCE:
        std::snprintf(buf, n, "%+.1f dB", val);
        break;
    case kParameterBASSFREQ:
    case kParameterMIDFREQ:
    case kParameterTREBLEFREQ:
        if (val >= 1000.f)
            std::snprintf(buf, n, "%.2f kHz", val / 1000.f);
        else
            std::snprintf(buf, n, "%.0f Hz", val);
        break;
    case kParameterMIDQ:
        std::snprintf(buf, n, "%.2f", val);
        break;
    case kParameterINLPF:
        if (val < 1.f)
            std::snprintf(buf, n, "OFF");
        else
            std::snprintf(buf, n, "%.0f%%", val);
        break;
    case kParameterPARAM1:
    case kParameterPARAM2:
        std::snprintf(buf, n, "%.2f", val);
        break;
    default:
        std::snprintf(buf, n, "%.1f", val);
        break;
    }
}

static inline float meterNormFromDb(float db) {
    if (db <= kMinimumMeterDb)
        return 0.f;
    return clamp01((db - kMinimumMeterDb) / (0.f - kMinimumMeterDb));
}

} // namespace Comp3

// --------------------------------------------------------------------------------------------------------------------

enum ButtonIds {
    kButtonLoadModel = 1001,
    kButtonLoadCabinet,
   #if AIDAX_WITH_STANDALONE_CONTROLS
    kButtonEnableMicInput,
   #endif
};

class AidaDSPLoaderUI : public UI
#if AIDAX_WITH_STANDALONE_CONTROLS
                      , public BlendishComboBox::Callback
                      , public BlendishToolButton::Callback
#endif
{
    float parameters[kParameterCount];

    struct {
        NanoImage aida;
        NanoImage ax;
        NanoImage chassis;
        NanoImage baffle;
        NanoImage jewelOn;
        NanoImage jewelOff;
        NanoImage knob;
        NanoImage switchUp;
        NanoImage switchDown;
    } images;

    struct {
        FontId display = 0;
        FontId ui      = 0;
        FontId barlow  = 0;
        FontId barlowB = 0;
        FontId mono    = 0;
    } fonts;

    String modelName;
    String cabinetName;
    String lastDirModel;
    String lastDirCabinet;
   #ifndef MOD_BUILD
    String aboutLabel;
   #endif

    float meterInDb  = kMinimumMeterDb;
    float meterOutDb = kMinimumMeterDb;
    bool resetMetersOnNextIdle = false;

    enum { kFileLoaderNull, kFileLoaderModel, kFileLoaderImpulse } fileLoaderMode = kFileLoaderNull;

    // Interactive layout cache (updated in computeLayout)
    Comp3::Rect stageRect, topBar, chainStrip, ampUnit, baffleRect, jewelRect, bottomBar;
    Comp3::Rect modelSlotRect, cabSlotRect;
    Comp3::Rect chainNeuralRect, chainEqRect, chainCabRect;
    Comp3::Rect knobRects[9];
    Comp3::Rect switchRects[3];
    Comp3::Rect trimRects[5];
    Comp3::Rect trimEqToggleRect, trimDcToggleRect;
    float stageScale = 1.f;

    // Drag & hover state
    int dragKind = 0; // 0=none, 1=knob, 2=trim
    int dragIndex = -1;
    float dragStartY = 0.f;
    float dragStartX = 0.f;
    float dragStartNorm = 0.f;
    int hoverSlot = 0; // 0=none, 1=model, 2=cab
    bool shiftDown = false;
    uint32_t lastClickTimeMs = 0;
    int lastClickKnob = -1;

   #if AIDAX_WITH_STANDALONE_CONTROLS
    bool enableInputSupported = false;
    bool enableInputEnabled = false;
    ScopedPointer<BlendishSubWidgetSharedContext> blendishParent;
    ScopedPointer<BlendishToolButton> enableInputButton;
    ScopedPointer<BlendishComboBox> bufferSizeComboBox;
   #endif

public:
    AidaDSPLoaderUI()
        : UI(DISTRHO_UI_DEFAULT_WIDTH, DISTRHO_UI_DEFAULT_HEIGHT)
    {
        for (uint i = 0; i < kParameterCount; ++i)
            parameters[i] = kParameters[i].ranges.def;

        modelName = kDefaultModelName;
        cabinetName = kDefaultCabinetName;

        using namespace Graphics;
        images.aida       = createImageFromMemory(aidaData, aidaDataSize, IMAGE_GENERATE_MIPMAPS);
        images.ax         = createImageFromMemory(axData, axDataSize, IMAGE_GENERATE_MIPMAPS);
        images.chassis    = createImageFromMemory(amp_head_chassisData, amp_head_chassisDataSize, IMAGE_GENERATE_MIPMAPS);
        images.baffle     = createImageFromMemory(lime_triangle_baffleData, lime_triangle_baffleDataSize, IMAGE_GENERATE_MIPMAPS);
        images.jewelOn    = createImageFromMemory(pilot_jewel_lampData, pilot_jewel_lampDataSize, IMAGE_GENERATE_MIPMAPS);
        images.jewelOff   = createImageFromMemory(pilot_jewel_offData, pilot_jewel_offDataSize, IMAGE_GENERATE_MIPMAPS);
        images.knob       = createImageFromMemory(knob_creamData, knob_creamDataSize, IMAGE_GENERATE_MIPMAPS);
        images.switchUp   = createImageFromMemory(bat_switch_upData, bat_switch_upDataSize, IMAGE_GENERATE_MIPMAPS);
        images.switchDown = createImageFromMemory(bat_switch_downData, bat_switch_downDataSize, IMAGE_GENERATE_MIPMAPS);

        using namespace Fonts;
        fonts.display = createFontFromMemory("lexend", lexend_latinData, lexend_latinDataSize, false);
        fonts.ui      = createFontFromMemory("public_sans", public_sans_latinData, public_sans_latinDataSize, false);
        fonts.barlow  = createFontFromMemory("barlow700", barlow_condensed_700_latinData, barlow_condensed_700_latinDataSize, false);
        fonts.barlowB = createFontFromMemory("barlow800", barlow_condensed_800_latinData, barlow_condensed_800_latinDataSize, false);
        fonts.mono    = createFontFromMemory("jetbrains_mono", jetbrains_mono_500_latinData, jetbrains_mono_500_latinDataSize, false);

        loadSharedResources();

       #if AIDAX_WITH_STANDALONE_CONTROLS
        if (isUsingNativeAudio() && supportsAudioInput())
        {
            enableInputSupported = true;
            blendishParent = new BlendishSubWidgetSharedContext(this);
            blendishParent->setSize(DISTRHO_UI_DEFAULT_WIDTH, DISTRHO_UI_DEFAULT_HEIGHT);

            enableInputButton = new BlendishToolButton(blendishParent);
            enableInputButton->setCallback(this);
            enableInputButton->setId(kButtonEnableMicInput);
            enableInputButton->setLabel("Enable Audio Input");

            if (supportsBufferSizeChanges())
            {
                bufferSizeComboBox = new BlendishComboBox(blendishParent);
                bufferSizeComboBox->setCallback(this);
                bufferSizeComboBox->setDefaultLabel("Buffer Size: " + String(getBufferSize()));
                bufferSizeComboBox->addMenuItem("64");
                bufferSizeComboBox->addMenuItem("128");
                bufferSizeComboBox->addMenuItem("256");
                bufferSizeComboBox->addMenuItem("512");
                bufferSizeComboBox->addMenuItem("1024");
                bufferSizeComboBox->hide();
            }
        }
       #endif

        const double scaleFactor = getScaleFactor();
        setGeometryConstraints(DISTRHO_UI_DEFAULT_WIDTH * scaleFactor,
                               DISTRHO_UI_DEFAULT_HEIGHT * scaleFactor);
        if (scaleFactor != 1.0)
            setSize(DISTRHO_UI_DEFAULT_WIDTH * scaleFactor, DISTRHO_UI_DEFAULT_HEIGHT * scaleFactor);

        computeLayout();

       #ifndef MOD_BUILD
        aboutLabel = "v";
        aboutLabel += kVersionString;
       # ifdef NOSIMD
        aboutLabel += " (no simd)";
       # endif
       #endif
    }

protected:
   /* -----------------------------------------------------------------------------------------------------------------
    * DSP Callbacks */

    void parameterChanged(const uint32_t index, const float value) override
    {
        if (index >= kParameterCount)
            return;
        parameters[index] = value;

        if (index == kParameterMeterIn) {
            meterInDb = value;
            resetMetersOnNextIdle = true;
        } else if (index == kParameterMeterOut) {
            meterOutDb = value;
            resetMetersOnNextIdle = true;
        }
        repaint();
    }

    void stateChanged(const char* const key, const char* const value) override
    {
        const bool isDefault = value == nullptr || value[0] == '\0' || std::strcmp(value, "default") == 0;
        if (std::strcmp(key, "json") == 0) {
            modelName = isDefault ? kDefaultModelName : value;
            repaint();
        } else if (std::strcmp(key, "cabinet") == 0) {
            cabinetName = isDefault ? kDefaultCabinetName : value;
            repaint();
        }
    }

   /* -----------------------------------------------------------------------------------------------------------------
    * Layout */

    void computeLayout()
    {
        const float vw = static_cast<float>(getWidth());
        const float vh = static_cast<float>(getHeight());
        constexpr float kAspect = Comp3::kStageW / Comp3::kStageH;

        float sw, sh;
        if (vw / vh > kAspect) {
            sh = vh;
            sw = sh * kAspect;
        } else {
            sw = vw;
            sh = sw / kAspect;
        }
        stageRect = { (vw - sw) * 0.5f, (vh - sh) * 0.5f, sw, sh };
        stageScale = sw / Comp3::kStageW;

        topBar     = stageRect.sub(0.f, 0.f, 1.f, 0.06085f);
        chainStrip = stageRect.sub(0.214f, 0.0815f, 0.572f, 0.061f);
        ampUnit    = stageRect.sub(0.02381f, 0.16138f, 0.95238f, 0.75926f);
        baffleRect = ampUnit.sub(0.03203f, 0.12718f, 0.93594f, 0.50174f);
        jewelRect  = ampUnit.sub(0.06719f, 0.7108f, 0.04375f, 0.09756f);
        bottomBar  = stageRect.sub(0.f, 1.f - 0.0767f, 1.f, 0.0767f);

        const float pad = 12.f * stageScale;
        const float slotH = topBar.h - 12.f * stageScale;
        const float slotY = topBar.y + (topBar.h - slotH) * 0.5f;
        const float slotW = 240.f * stageScale;
        modelSlotRect = { topBar.x + 152.f * stageScale, slotY, slotW, slotH };
        cabSlotRect   = { modelSlotRect.right() + pad, slotY, slotW, slotH };

        // Signal chain interactive pills
        const float pillH = chainStrip.h - 8.f * stageScale;
        const float pillY = chainStrip.y + (chainStrip.h - pillH) * 0.5f;
        const float pillGap = 28.f * stageScale;
        const float smallW = 68.f * stageScale;
        const float stageW = 136.f * stageScale;
        const float totalW = smallW * 2.f + stageW * 3.f + pillGap * 4.f;
        float cx = chainStrip.cx() - totalW * 0.5f + smallW + pillGap;
        chainNeuralRect = { cx, pillY, stageW, pillH }; cx += stageW + pillGap;
        chainEqRect     = { cx, pillY, stageW, pillH }; cx += stageW + pillGap;
        chainCabRect    = { cx, pillY, stageW, pillH };

        // 9 Cream Fluted Knobs along faceplate lower row
        const float knobSize = 72.f * stageScale;
        const float knobCy = ampUnit.y + ampUnit.h * 0.775f;
        for (int i = 0; i < 9; ++i) {
            const float kcx = ampUnit.x + ampUnit.w * Comp3::kKnobs[i].xFrac;
            knobRects[i] = { kcx - knobSize * 0.5f, knobCy - knobSize * 0.5f, knobSize, knobSize };
        }

        // 3 Chrome Bat Switches
        const float swW = 54.f * stageScale;
        const float swH = 54.f * stageScale;
        const float swCy = ampUnit.y + ampUnit.h * 0.775f;
        for (int i = 0; i < 3; ++i) {
            const float scx = ampUnit.x + ampUnit.w * Comp3::kSwitches[i].xFrac;
            switchRects[i] = { scx - swW * 0.5f, swCy - swH * 0.5f, swW, swH };
        }

        // Bottom FINE-TUNE bar: 5 sliders + 2 toggles
        const float trimStart = bottomBar.x + 126.f * stageScale;
        const float trimY = bottomBar.y + 10.f * stageScale;
        const float trimH = bottomBar.h - 20.f * stageScale;
        const float trimW = 148.f * stageScale;
        const float trimGap = 18.f * stageScale;
        for (int i = 0; i < 5; ++i) {
            trimRects[i] = { trimStart + i * (trimW + trimGap), trimY, trimW, trimH };
        }
        const float togX = trimStart + 5 * (trimW + trimGap) + 12.f * stageScale;
        const float togW = 116.f * stageScale;
        trimEqToggleRect = { togX, trimY, togW, trimH };
        trimDcToggleRect = { togX + togW + 12.f * stageScale, trimY, togW, trimH };

       #if AIDAX_WITH_STANDALONE_CONTROLS
        if (blendishParent != nullptr) {
            blendishParent->setSize(getWidth(), getHeight());
            const float bx = topBar.right() - 405.f * stageScale;
            const float by = topBar.y + (topBar.h - enableInputButton->getHeight()) * 0.5f;
            enableInputButton->setAbsolutePos(bx, by);
            if (bufferSizeComboBox != nullptr)
                bufferSizeComboBox->setAbsolutePos(bx, topBar.y + (topBar.h - bufferSizeComboBox->getHeight()) * 0.5f);
        }
       #endif
    }

    void onResize(const ResizeEvent& event) override
    {
        UI::onResize(event);
        computeLayout();
    }

   /* -----------------------------------------------------------------------------------------------------------------
    * Drawing */

    void drawImageFit(const NanoImage& img, const Comp3::Rect& dst, float alpha = 1.f)
    {
        if (!img.isValid())
            return;
        save();
        beginPath();
        rect(dst.x, dst.y, dst.w, dst.h);
        fillPaint(imagePattern(dst.x, dst.y, dst.w, dst.h, 0.f, img, alpha));
        fill();
        restore();
    }

    void drawPill(const Comp3::Rect& r, const char* textStr, const char* subStr, bool active, bool clickable)
    {
        const float rad = r.h * 0.5f;
        beginPath();
        roundedRect(r.x, r.y, r.w, r.h, rad);
        fillColor(active ? Comp3::kPillActiveOlive : Comp3::kPillSurface);
        fill();
        strokeWidth(1.2f * stageScale);
        strokeColor(active ? Comp3::kAcidLime : (clickable ? Comp3::kPillBorder : Comp3::kBarBorder));
        stroke();

        // Indicator dot
        if (clickable) {
            beginPath();
            circle(r.x + 16.f * stageScale, r.cy(), 4.f * stageScale);
            fillColor(active ? Comp3::kAcidLime : Comp3::kLocked);
            fill();
        }

        fontFaceId(fonts.barlowB);
        fontSize(12.f * stageScale);
        fillColor(active ? Comp3::kIvory : Comp3::kMuted);
        textAlign(ALIGN_CENTER | ALIGN_MIDDLE);
        if (subStr && subStr[0]) {
            text(r.cx() + 4.f * stageScale, r.cy() - 5.f * stageScale, textStr, nullptr);
            fontFaceId(fonts.mono);
            fontSize(9.5f * stageScale);
            fillColor(active ? Comp3::kAcidLime : Comp3::kLocked);
            text(r.cx() + 4.f * stageScale, r.cy() + 7.f * stageScale, subStr, nullptr);
        } else {
            text(r.cx() + (clickable ? 4.f * stageScale : 0.f), r.cy(), textStr, nullptr);
        }
    }

    void drawFileSlot(const Comp3::Rect& r, const char* tag, const String& path, bool engaged, bool hovered)
    {
        const float rad = 5.f * stageScale;
        beginPath();
        roundedRect(r.x, r.y, r.w, r.h, rad);
        fillColor(Comp3::kSlotRecess);
        fill();
        strokeWidth(1.f * stageScale);
        strokeColor(hovered ? Comp3::kSlotBorderHover : Comp3::kSlotBorder);
        stroke();

        beginPath();
        circle(r.x + 12.f * stageScale, r.cy(), 3.8f * stageScale);
        fillColor(engaged ? Comp3::kAcidLime : Comp3::kLocked);
        fill();

        fontFaceId(fonts.barlowB);
        fontSize(10.f * stageScale);
        fillColor(Comp3::kBrass);
        textAlign(ALIGN_LEFT | ALIGN_MIDDLE);
        text(r.x + 22.f * stageScale, r.y + r.h * 0.32f, tag, nullptr);

        fontFaceId(fonts.mono);
        fontSize(11.f * stageScale);
        fillColor(Comp3::kIvory);
        String name = Comp3::shortFileName(path);
        if (name.length() > 26) {
            name.truncate(25);
            name += "…";
        }
        text(r.x + 22.f * stageScale, r.y + r.h * 0.70f, name, nullptr);
    }

    void drawSegmentedMeter(float x, float y, float w, float h, const char* label, float db)
    {
        constexpr int kSegs = 12;
        const float norm = Comp3::meterNormFromDb(db);
        const int lit = static_cast<int>(std::round(norm * kSegs));

        fontFaceId(fonts.barlowB);
        fontSize(10.f * stageScale);
        fillColor(Comp3::kBrass);
        textAlign(ALIGN_LEFT | ALIGN_MIDDLE);
        text(x, y + h * 0.5f, label, nullptr);

        const float wellX = x + 26.f * stageScale;
        const float wellW = w - 74.f * stageScale;
        beginPath();
        roundedRect(wellX, y + 4.f * stageScale, wellW, h - 8.f * stageScale, 3.f * stageScale);
        fillColor(Comp3::kMeterWell);
        fill();

        const float gap = 2.f * stageScale;
        const float segW = (wellW - gap * (kSegs + 1)) / kSegs;
        for (int i = 0; i < kSegs; ++i) {
            Color c = Comp3::kMeterUnlit;
            if (i < lit) {
                if (i >= kSegs - 2)      c = Comp3::kMeterRed;
                else if (i >= kSegs - 4) c = Comp3::kMeterYellow;
                else                     c = Comp3::kMeterGreen;
            }
            beginPath();
            rect(wellX + gap + i * (segW + gap), y + 6.5f * stageScale, segW, h - 13.f * stageScale);
            fillColor(c);
            fill();
        }

        char dbBuf[16];
        if (db <= kMinimumMeterDb + 0.5f)
            std::snprintf(dbBuf, sizeof(dbBuf), "-inf");
        else
            std::snprintf(dbBuf, sizeof(dbBuf), "%+.1f", db);
        fontFaceId(fonts.mono);
        fontSize(10.f * stageScale);
        fillColor(norm > 0.85f ? Comp3::kMeterRed : Comp3::kIvory);
        textAlign(ALIGN_RIGHT | ALIGN_MIDDLE);
        text(x + w, y + h * 0.5f, dbBuf, nullptr);
    }

    void drawKnob(int idx)
    {
        const auto& spec = Comp3::kKnobs[idx];
        const auto& r = knobRects[idx];
        const float val = parameters[spec.param];
        const float norm = Comp3::toNorm(spec.param, val);
        const float angle = Comp3::kMinAngle + norm * (Comp3::kMaxAngle - Comp3::kMinAngle);
        const uint8_t modelDim = static_cast<uint8_t>(std::round(parameters[kParameterModelInputSize]));
        const bool locked = spec.minInputDim > 0 && modelDim < spec.minInputDim;

        const float cx = r.cx();
        const float cy = r.cy();
        const float radius = r.w * 0.5f;

        // Radial tick arc
        constexpr int kTicks = 11;
        for (int t = 0; t < kTicks; ++t) {
            const float tf = static_cast<float>(t) / (kTicks - 1);
            const float a = Comp3::kMinAngle + tf * (Comp3::kMaxAngle - Comp3::kMinAngle) - Comp3::kPi * 0.5f;
            const float r0 = radius + 3.f * stageScale;
            const float r1 = radius + ((t == 0 || t == kTicks - 1 || t == kTicks / 2) ? 9.f : 6.f) * stageScale;
            const bool isLit = !locked && (
                spec.scale == Comp3::kScaleCenterZero
                    ? ((norm >= 0.5f && tf >= 0.5f && tf <= norm) || (norm < 0.5f && tf <= 0.5f && tf >= norm))
                    : (tf <= norm)
            );
            beginPath();
            moveTo(cx + std::cos(a) * r0, cy + std::sin(a) * r0);
            lineTo(cx + std::cos(a) * r1, cy + std::sin(a) * r1);
            strokeWidth((isLit ? 2.2f : 1.2f) * stageScale);
            strokeColor(isLit ? Comp3::kAcidLime : (locked ? Comp3::kLocked : Comp3::kDialTickMinor));
            stroke();
        }

        // Rotated cream fluted knob plate
        save();
        translate(cx, cy);
        rotate(angle);
        if (images.knob.isValid()) {
            beginPath();
            rect(-radius, -radius, r.w, r.h);
            fillPaint(imagePattern(-radius, -radius, r.w, r.h, 0.f, images.knob, locked ? 0.35f : 1.f));
            fill();
        } else {
            beginPath();
            circle(0, 0, radius * 0.85f);
            fillColor(locked ? Comp3::kLocked : Comp3::kIvory);
            fill();
        }
        // Crisp indicator notch
        beginPath();
        roundedRect(-2.f * stageScale, -radius * 0.78f, 4.f * stageScale, radius * 0.36f, 1.5f * stageScale);
        fillColor(locked ? Comp3::kSlotBorder : Comp3::kStageObsidian);
        fill();
        restore();

        // Silkscreen label & live mono readout
        fontFaceId(fonts.barlowB);
        fontSize(12.f * stageScale);
        fillColor(locked ? Comp3::kLocked : Comp3::kIvory);
        textAlign(ALIGN_CENTER | ALIGN_MIDDLE);
        text(cx, r.bottom() + 19.f * stageScale, spec.label, nullptr);

        char readBuf[24];
        Comp3::formatParamReadout(readBuf, sizeof(readBuf), spec.param, val, locked);
        fontFaceId(fonts.mono);
        fontSize(11.f * stageScale);
        fillColor(locked ? Comp3::kLocked : Comp3::kBrass);
        text(cx, r.bottom() + 34.f * stageScale, readBuf, nullptr);
    }

    void drawSwitch(int idx)
    {
        const auto& spec = Comp3::kSwitches[idx];
        const auto& r = switchRects[idx];
        const bool rawOn = parameters[spec.param] > 0.5f;
        const bool isUp = spec.invertDisplay ? !rawOn : rawOn;

        drawImageFit(isUp ? images.switchUp : images.switchDown, r);

        fontFaceId(fonts.barlowB);
        fontSize(11.f * stageScale);
        textAlign(ALIGN_CENTER | ALIGN_MIDDLE);
        fillColor(isUp ? Comp3::kAcidLime : Comp3::kMuted);
        text(r.cx(), r.y - 10.f * stageScale, spec.topLabel, nullptr);
        fillColor(!isUp ? Comp3::kAcidLime : Comp3::kMuted);
        text(r.cx(), r.bottom() + 11.f * stageScale, spec.botLabel, nullptr);
    }

    void drawTrimSlider(int idx)
    {
        const auto& spec = Comp3::kTrims[idx];
        const auto& r = trimRects[idx];
        const float val = parameters[spec.param];
        const float norm = Comp3::toNorm(spec.param, val);

        fontFaceId(fonts.barlowB);
        fontSize(10.5f * stageScale);
        fillColor(Comp3::kBrass);
        textAlign(ALIGN_LEFT | ALIGN_MIDDLE);
        text(r.x, r.y + r.h * 0.25f, spec.label, nullptr);

        char readBuf[24];
        Comp3::formatParamReadout(readBuf, sizeof(readBuf), spec.param, val, false);
        fontFaceId(fonts.mono);
        fontSize(10.5f * stageScale);
        fillColor(Comp3::kIvory);
        textAlign(ALIGN_RIGHT | ALIGN_MIDDLE);
        text(r.right(), r.y + r.h * 0.25f, readBuf, nullptr);

        // Track
        const float trackY = r.y + r.h * 0.72f;
        const float trackH = 5.f * stageScale;
        beginPath();
        roundedRect(r.x, trackY - trackH * 0.5f, r.w, trackH, trackH * 0.5f);
        fillColor(Comp3::kMeterWell);
        fill();
        beginPath();
        roundedRect(r.x, trackY - trackH * 0.5f, std::max(trackH, r.w * norm), trackH, trackH * 0.5f);
        fillColor(Comp3::kAcidLime);
        fill();
        // Handle
        beginPath();
        circle(r.x + r.w * norm, trackY, 6.f * stageScale);
        fillColor(Comp3::kIvory);
        fill();
    }

    void drawTrimToggle(const Comp3::Rect& r, const char* label, bool engaged)
    {
        beginPath();
        roundedRect(r.x, r.y + 4.f * stageScale, r.w, r.h - 8.f * stageScale, 4.f * stageScale);
        fillColor(engaged ? Comp3::kPillActiveOlive : Comp3::kPillSurface);
        fill();
        strokeWidth(1.f * stageScale);
        strokeColor(engaged ? Comp3::kAcidLime : Comp3::kPillBorder);
        stroke();

        beginPath();
        circle(r.x + 14.f * stageScale, r.cy(), 3.6f * stageScale);
        fillColor(engaged ? Comp3::kAcidLime : Comp3::kLocked);
        fill();

        fontFaceId(fonts.barlowB);
        fontSize(11.f * stageScale);
        fillColor(engaged ? Comp3::kIvory : Comp3::kMuted);
        textAlign(ALIGN_LEFT | ALIGN_MIDDLE);
        text(r.x + 24.f * stageScale, r.cy(), label, nullptr);
    }

    void onNanoDisplay() override
    {
        const float vw = static_cast<float>(getWidth());
        const float vh = static_cast<float>(getHeight());

        // Obsidian studio backdrop (no purple border)
        beginPath();
        rect(0, 0, vw, vh);
        fillColor(Comp3::kStageObsidian);
        fill();

        // Zone 1: Top Utility Header
        beginPath();
        rect(topBar.x, topBar.y, topBar.w, topBar.h);
        fillColor(Comp3::kHeaderCharcoal);
        fill();
        beginPath();
        moveTo(topBar.x, topBar.bottom());
        lineTo(topBar.right(), topBar.bottom());
        strokeWidth(1.f);
        strokeColor(Comp3::kBarBorder);
        stroke();

        // AIDA logo
        if (images.aida.isValid()) {
            const float lh = 22.f * stageScale;
            const float lw = lh * (485.f / 109.f);
            drawImageFit(images.aida, { topBar.x + 18.f * stageScale, topBar.cy() - lh * 0.5f, lw, lh });
        }

        const bool netActive = parameters[kParameterNETBYPASS] < 0.5f;
        const bool eqActive  = parameters[kParameterEQBYPASS] < 0.5f;
        const bool cabActive = parameters[kParameterCABSIMBYPASS] < 0.5f;
        const bool ampActive = parameters[kParameterGLOBALBYPASS] < 0.5f;
        const bool eqPre     = parameters[kParameterEQPOS] > 0.5f;
        const bool dcActive  = parameters[kParameterDCBLOCKER] > 0.5f;

        drawFileSlot(modelSlotRect, "MODEL (.JSON)", modelName, netActive, hoverSlot == 1);
        drawFileSlot(cabSlotRect,   "CABINET IR",    cabinetName, cabActive, hoverSlot == 2);

        // Input / Output segmented meters
        const float meterW = 148.f * stageScale;
        const float meterH = 22.f * stageScale;
        const float meterY = topBar.cy() - meterH * 0.5f;
        drawSegmentedMeter(topBar.right() - meterW * 2.f - 90.f * stageScale, meterY, meterW, meterH, "IN", meterInDb);
        drawSegmentedMeter(topBar.right() - meterW - 76.f * stageScale, meterY, meterW, meterH, "OUT", meterOutDb);

       #ifndef MOD_BUILD
        fontFaceId(fonts.mono);
        fontSize(11.f * stageScale);
        fillColor(Comp3::kMuted);
        textAlign(ALIGN_RIGHT | ALIGN_MIDDLE);
        text(topBar.right() - 16.f * stageScale, topBar.cy(), aboutLabel, nullptr);
       #endif

        // Zone 2: Signal-Chain Strip
        beginPath();
        moveTo(chainStrip.x + 40.f * stageScale, chainStrip.cy());
        lineTo(chainStrip.right() - 40.f * stageScale, chainStrip.cy());
        strokeWidth(2.f * stageScale);
        strokeColor(Comp3::kSignalWireOlive);
        stroke();

        const float pillH = chainNeuralRect.h;
        const float smallW = 68.f * stageScale;
        const float gap = 28.f * stageScale;
        drawPill({ chainNeuralRect.x - gap - smallW, chainNeuralRect.y, smallW, pillH }, "IN", nullptr, true, false);
        drawPill(chainNeuralRect, "NEURAL",  netActive ? "ACTIVE" : "BYPASS", netActive, true);
        drawPill(chainEqRect,     "TONE EQ", eqPre ? "PRE" : "POST",          eqActive,  true);
        drawPill(chainCabRect,    "CAB SIM", cabActive ? "ACTIVE" : "BYPASS", cabActive, true);
        drawPill({ chainCabRect.right() + gap, chainCabRect.y, smallW, pillH }, "OUT", nullptr, ampActive, false);

        // Zone 3: Physical Black-Tolex Amp-Head Cabinet
        drawImageFit(images.chassis, ampUnit);
        drawImageFit(images.baffle, baffleRect);

        // Centered AIDA-X logo + tagline on the lime mosaic baffle
        if (images.ax.isValid()) {
            const float ah = baffleRect.h * 0.56f;
            const float aw = ah * (1548.f / 727.f);
            drawImageFit(images.ax, { baffleRect.cx() - aw * 0.5f, baffleRect.cy() - ah * 0.56f, aw, ah });
        }
        fontFaceId(fonts.display);
        fontSize(22.f * stageScale);
        fillColor(Comp3::kBaffleInk);
        textAlign(ALIGN_CENTER | ALIGN_MIDDLE);
        text(baffleRect.cx(), baffleRect.bottom() - 26.f * stageScale, "AI CRAFTED TONE", nullptr);

        // Five silkscreened faceplate section headers
        fontFaceId(fonts.barlowB);
        fontSize(11.f * stageScale);
        fillColor(Comp3::kBaffleSubInk);
        for (int i = 0; i < 5; ++i) {
            fillColor(Comp3::kBrass);
            text(ampUnit.x + ampUnit.w * Comp3::kHeaders[i].xFrac, ampUnit.y + ampUnit.h * 0.6643f, Comp3::kHeaders[i].label, nullptr);
        }

        // Pilot Jewel Lamp
        drawImageFit(ampActive ? images.jewelOn : images.jewelOff, jewelRect);

        // Switches & Knobs
        for (int i = 0; i < 3; ++i)
            drawSwitch(i);
        for (int i = 0; i < 9; ++i)
            drawKnob(i);

        // Zone 4: Bottom FINE-TUNE bar
        beginPath();
        rect(bottomBar.x, bottomBar.y, bottomBar.w, bottomBar.h);
        fillColor(Comp3::kFooterCharcoal);
        fill();
        beginPath();
        moveTo(bottomBar.x, bottomBar.y);
        lineTo(bottomBar.right(), bottomBar.y);
        strokeWidth(1.f);
        strokeColor(Comp3::kBarBorder);
        stroke();

        fontFaceId(fonts.barlowB);
        fontSize(11.5f * stageScale);
        fillColor(Comp3::kIvory);
        textAlign(ALIGN_LEFT | ALIGN_MIDDLE);
        text(bottomBar.x + 22.f * stageScale, bottomBar.cy(), "FINE-TUNE", nullptr);

        for (int i = 0; i < 5; ++i)
            drawTrimSlider(i);
        drawTrimToggle(trimEqToggleRect, "EQ STAGE", eqActive);
        drawTrimToggle(trimDcToggleRect, "DC 35 HZ", dcActive);
    }

   /* -----------------------------------------------------------------------------------------------------------------
    * Input handling */

    void setParamWithEdit(Parameters p, float plain)
    {
        const auto& r = kParameters[p].ranges;
        const float clamped = std::max(r.min, std::min(r.max, plain));
        parameters[p] = clamped;
        editParameter(p, true);
        setParameterValue(p, clamped);
        editParameter(p, false);
        repaint();
    }

    void toggleBoolParam(Parameters p)
    {
        const float next = (parameters[p] > 0.5f) ? 0.f : 1.f;
        setParamWithEdit(p, next);
    }

    bool onKeyboard(const KeyboardEvent& ev) override
    {
       #ifdef MOD_BUILD
        (void)ev;
        return false;
       #else
        if (ev.key == kKeyShiftL || ev.key == kKeyShiftR) {
            shiftDown = ev.press;
            return true;
        }
        return false;
       #endif
    }

    bool onMouse(const MouseEvent& ev) override
    {
        if (ev.button != kMouseButtonLeft)
            return false;

        const float x = static_cast<float>(ev.pos.getX());
        const float y = static_cast<float>(ev.pos.getY());

        if (!ev.press) {
            if (dragKind == 1 && dragIndex >= 0)
                editParameter(Comp3::kKnobs[dragIndex].param, false);
            else if (dragKind == 2 && dragIndex >= 0)
                editParameter(Comp3::kTrims[dragIndex].param, false);
            dragKind = 0;
            dragIndex = -1;
            return true;
        }

        // File slots
        if (modelSlotRect.contains(x, y)) {
            fileLoaderMode = kFileLoaderModel;
            requestStateFile("json", lastDirModel, "Open AidaDSP model json");
            return true;
        }
        if (cabSlotRect.contains(x, y)) {
            fileLoaderMode = kFileLoaderImpulse;
            requestStateFile("cabinet", lastDirCabinet, "Open Cabinet Simulator IR");
            return true;
        }

        // Signal chain bypass toggles
        if (chainNeuralRect.contains(x, y)) { toggleBoolParam(kParameterNETBYPASS); return true; }
        if (chainEqRect.contains(x, y))     { toggleBoolParam(kParameterEQBYPASS); return true; }
        if (chainCabRect.contains(x, y))    { toggleBoolParam(kParameterCABSIMBYPASS); return true; }

        // Pilot jewel toggles global bypass
        if (jewelRect.contains(x, y)) { toggleBoolParam(kParameterGLOBALBYPASS); return true; }

        // Chrome bat switches
        for (int i = 0; i < 3; ++i) {
            if (switchRects[i].contains(x, y)) {
                toggleBoolParam(Comp3::kSwitches[i].param);
                return true;
            }
        }

        // Bottom trim toggles
        if (trimEqToggleRect.contains(x, y)) { toggleBoolParam(kParameterEQBYPASS); return true; }
        if (trimDcToggleRect.contains(x, y)) { toggleBoolParam(kParameterDCBLOCKER); return true; }

        // Knobs (drag + double-click reset)
        const uint8_t modelDim = static_cast<uint8_t>(std::round(parameters[kParameterModelInputSize]));
        for (int i = 0; i < 9; ++i) {
            if (knobRects[i].contains(x, y)) {
                const auto& spec = Comp3::kKnobs[i];
                if (spec.minInputDim > 0 && modelDim < spec.minInputDim)
                    return true;
                if (ev.time - lastClickTimeMs < 350 && lastClickKnob == i) {
                    setParamWithEdit(spec.param, kParameters[spec.param].ranges.def);
                    lastClickKnob = -1;
                    return true;
                }
                lastClickTimeMs = ev.time;
                lastClickKnob = i;
                dragKind = 1;
                dragIndex = i;
                dragStartY = y;
                dragStartNorm = Comp3::toNorm(spec.param, parameters[spec.param]);
                editParameter(spec.param, true);
                return true;
            }
        }

        // Bottom trim sliders
        for (int i = 0; i < 5; ++i) {
            if (trimRects[i].contains(x, y)) {
                const Parameters p = Comp3::kTrims[i].param;
                const float norm = Comp3::clamp01((x - trimRects[i].x) / trimRects[i].w);
                dragKind = 2;
                dragIndex = i;
                dragStartX = x;
                dragStartNorm = norm;
                parameters[p] = Comp3::fromNorm(p, norm);
                editParameter(p, true);
                setParameterValue(p, parameters[p]);
                repaint();
                return true;
            }
        }

        return false;
    }

    bool onMotion(const MotionEvent& ev) override
    {
        const float x = static_cast<float>(ev.pos.getX());
        const float y = static_cast<float>(ev.pos.getY());

        if (dragKind == 1 && dragIndex >= 0) {
            const Parameters p = Comp3::kKnobs[dragIndex].param;
            const float sens = (shiftDown ? 0.2f : 1.f) / (160.f * stageScale);
            const float norm = Comp3::clamp01(dragStartNorm + (dragStartY - y) * sens);
            const float val = Comp3::fromNorm(p, norm);
            parameters[p] = val;
            setParameterValue(p, val);
            repaint();
            return true;
        }
        if (dragKind == 2 && dragIndex >= 0) {
            const Parameters p = Comp3::kTrims[dragIndex].param;
            const auto& r = trimRects[dragIndex];
            const float norm = Comp3::clamp01((x - r.x) / r.w);
            const float val = Comp3::fromNorm(p, norm);
            parameters[p] = val;
            setParameterValue(p, val);
            repaint();
            return true;
        }

        const int nextHover = modelSlotRect.contains(x, y) ? 1 : (cabSlotRect.contains(x, y) ? 2 : 0);
        if (nextHover != hoverSlot) {
            hoverSlot = nextHover;
            repaint();
        }
        return false;
    }

    bool onScroll(const ScrollEvent& ev) override
    {
       #ifdef MOD_BUILD
        (void)ev;
        return false;
       #else
        const float x = static_cast<float>(ev.pos.getX());
        const float y = static_cast<float>(ev.pos.getY());
        const uint8_t modelDim = static_cast<uint8_t>(std::round(parameters[kParameterModelInputSize]));
        for (int i = 0; i < 9; ++i) {
            if (knobRects[i].contains(x, y)) {
                const auto& spec = Comp3::kKnobs[i];
                if (spec.minInputDim > 0 && modelDim < spec.minInputDim)
                    return true;
                const float step = (shiftDown ? 0.01f : 0.04f) * ev.delta.getY();
                const float norm = Comp3::clamp01(Comp3::toNorm(spec.param, parameters[spec.param]) + step);
                setParamWithEdit(spec.param, Comp3::fromNorm(spec.param, norm));
                return true;
            }
        }
        return false;
       #endif
    }

   /* -----------------------------------------------------------------------------------------------------------------
    * File browser & idle */

    void requestStateFile(const char* const stateKey, const String& lastDir, const char* const title)
    {
       #ifndef DISTRHO_OS_WASM
        if (UI::requestStateFile(stateKey))
            return;
       #endif
        DISTRHO_NAMESPACE::FileBrowserOptions opts;
        opts.title = title;
        if (lastDir.isNotEmpty())
            opts.startDir = lastDir;
        openFileBrowser(opts);
    }

    void uiFileBrowserSelected(const char* const filename) override
    {
        if (filename == nullptr)
            return;
        if (fileLoaderMode == kFileLoaderModel) {
            setState("json", filename);
            modelName = filename;
            if (const char* const sep = std::strrchr(filename, DISTRHO_OS_SEP)) {
                lastDirModel = filename;
                lastDirModel.truncate(sep - filename);
            }
        } else if (fileLoaderMode == kFileLoaderImpulse) {
            setState("cabinet", filename);
            cabinetName = filename;
            if (const char* const sep = std::strrchr(filename, DISTRHO_OS_SEP)) {
                lastDirCabinet = filename;
                lastDirCabinet.truncate(sep - filename);
            }
        }
        fileLoaderMode = kFileLoaderNull;
        repaint();
    }

   #if AIDAX_WITH_STANDALONE_CONTROLS
    void blendishComboBoxIndexChanged(BlendishComboBox* const comboBox, int) override
    {
        const String label(comboBox->getCurrentLabel());
        comboBox->setCurrentIndex(-1, false);
        if (requestBufferSizeChange(std::atoi(label)))
            bufferSizeComboBox->setDefaultLabel("Buffer Size: " + label);
        blendishParent->repaint();
    }

    void blendishToolButtonClicked(BlendishToolButton* const widget, int button) override
    {
        if (button == kMouseButtonLeft && widget->getId() == kButtonEnableMicInput) {
            if (supportsAudioInput() && !isAudioInputEnabled())
                requestAudioInput();
        }
    }
   #endif

    void uiIdle() override
    {
        if (resetMetersOnNextIdle) {
            resetMetersOnNextIdle = false;
            setState("reset-meters", "");
        }

       #if AIDAX_WITH_STANDALONE_CONTROLS
        if (enableInputSupported && enableInputButton != nullptr) {
            const bool nowEnabled = isAudioInputEnabled();
            if (nowEnabled != enableInputEnabled) {
                enableInputEnabled = nowEnabled;
                if (enableInputEnabled) {
                    enableInputButton->hide();
                    if (bufferSizeComboBox != nullptr)
                        bufferSizeComboBox->show();
                }
                repaint();
            }
        }
       #endif
    }

    DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AidaDSPLoaderUI)
};

UI* createUI()
{
    return new AidaDSPLoaderUI();
}

END_NAMESPACE_DISTRHO
