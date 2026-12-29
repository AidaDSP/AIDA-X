/*
 * AIDA-X DPF plugin
 * Copyright (C) 2022-2023 Massimo Pennazio <maxipenna@libero.it>
 * Copyright (C) 2023 Filipe Coelho <falktx@falktx.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "DistrhoPlugin.hpp"

#include "Biquad.h"
#include "Files.hpp"

#include "model_variant.hpp"
#include "extra/ScopedDenormalDisable.hpp"
#include "extra/Mutex.hpp"
#include "extra/Sleep.hpp"
#ifndef DISTRHO_OS_WASM
# include "extra/Thread.hpp"
#endif
#include "extra/ValueSmoother.hpp"

#include <algorithm>
#include <atomic>
#include <optional>
#include <strstream>

#include "dr_flac.h"
#include "dr_wav.h"
// -Wunused-variable
#include "CDSPResampler.h"
#include "SpatialIRGrid.hpp"

// must be last
#include "TwoStageThreadedConvolver.hpp"

START_NAMESPACE_DISTRHO

// --------------------------------------------------------------------------------------------------------------------

/* Define a constexpr for converting a gain in dB to a coefficient */
static constexpr float DB_CO(const float g) { return g > -90.f ? std::pow(10.f, g * 0.05f) : 0.f; }

/* Define a macro to re-maps a number from one range to another  */
static constexpr float MAP(const float x, const float in_min, const float in_max, const float out_min, const float out_max)
{
    return ((x - in_min) * (out_max - out_min) / (in_max - in_min)) + out_min;
}

/* Defines for tone controls */
static constexpr const float COMMON_Q = 0.707f;
static constexpr const float DEPTH_FREQ = 75.f;
static constexpr const float PRESENCE_FREQ = 900.f;

/* Defines for antialiasing filter */
static constexpr const float INLPF_MAX_CO = 0.99f * 0.5f; /* coeff * ((samplerate / 2) / samplerate) */
static constexpr const float INLPF_MIN_CO = 0.25f * 0.5f; /* coeff * ((samplerate / 2) / samplerate) */

/* Gain compensation for cabinet IR (-12dB) */
static constexpr const float kCabinetMaxGain = 0.251f;

// --------------------------------------------------------------------------------------------------------------------

struct AidaToneControl {
    Biquad dc_blocker { bq_type_highpass, 0.5f, COMMON_Q, 0.0f };
    Biquad in_lpf { bq_type_lowpass, 0.5f, COMMON_Q, 0.0f };
    Biquad bass { bq_type_lowshelf, 0.5f, COMMON_Q, 0.0f };
    Biquad mid { bq_type_peak, 0.5f, COMMON_Q, 0.0f };
    Biquad treble { bq_type_highshelf, 0.5f, COMMON_Q, 0.0f };
    Biquad depth { bq_type_peak, 0.5f, COMMON_Q, 0.0f };
    Biquad presence { bq_type_highshelf, 0.5f, COMMON_Q, 0.0f };
    ExponentialValueSmoother inlevel;
    ExponentialValueSmoother outlevel;
    bool net_bypass = false;
    bool eq_bypass = false;
    EqPos eq_pos = kEqPost;
    MidEqType mid_type = kMidEqPeak;

    AidaToneControl()
    {
        inlevel.setTimeConstant(1);
        outlevel.setTimeConstant(1);
    }

    void setSampleRate(const float parameters[kNumParameters], const double sampleRate)
    {
        dc_blocker.setFc(35.0f / sampleRate);

        in_lpf.setFc(MAP(parameters[kParameterINLPF], 0.0f, 100.0f, INLPF_MAX_CO, INLPF_MIN_CO));

        bass.setBiquad(bq_type_lowshelf,
                       parameters[kParameterBASSFREQ] / sampleRate, COMMON_Q, parameters[kParameterBASSGAIN]);

        mid.setBiquad(mid_type == kMidEqBandpass ? bq_type_bandpass : bq_type_peak,
                      parameters[kParameterMIDFREQ] / sampleRate,
                      parameters[kParameterMIDQ],
                      parameters[kParameterMIDGAIN]);

        treble.setBiquad(bq_type_highshelf,
                         parameters[kParameterTREBLEFREQ] / sampleRate, COMMON_Q, parameters[kParameterTREBLEGAIN]);

        depth.setBiquad(bq_type_peak,
                        DEPTH_FREQ / sampleRate, COMMON_Q, parameters[kParameterDEPTH]);

        presence.setBiquad(bq_type_highshelf,
                           PRESENCE_FREQ / sampleRate, COMMON_Q, parameters[kParameterPRESENCE]);

        inlevel.setSampleRate(sampleRate);
        inlevel.setTargetValue(DB_CO(parameters[kParameterINLEVEL]));

        outlevel.setSampleRate(sampleRate);
        outlevel.setTargetValue(DB_CO(parameters[kParameterOUTLEVEL]));
    }
};

#if AIDAX_WITH_AUDIOFILE
struct AudioFile {
    float* buffer;
    drwav_uint64 currentFrame;
    drwav_uint64 numFrames;
    bool resampled;

    AudioFile(float* const buffer_, const drwav_uint64 numFrames_, const bool resampled_) noexcept
        : buffer(buffer_),
          currentFrame(0),
          numFrames(numFrames_),
          resampled(resampled_) {}

    ~AudioFile() noexcept
    {
        if (resampled)
            delete[] buffer;
        else
            drwav_free(buffer, nullptr);
    }
};
#endif

struct DynamicModel {
    ModelVariantType variant;
    bool input_skip; /* Means the model has been trained with first input element skipped to the output */
    float input_gain;
    float output_gain;
    int warmup_samples; /* Samples of silence to run after reset(), see model_warmup_samples() */
    double model_samplerate = 0.0; /* Native sample rate from the model file, 0 if it does not state one */
};

// --------------------------------------------------------------------------------------------------------------------
// Apply a gain ramp to a buffer

static void applyGainRamp(ExponentialValueSmoother& smoother, float* const out, const uint32_t numSamples)
{
    for (uint32_t i=0; i<numSamples; ++i)
        out[i] *= smoother.next();
}

// --------------------------------------------------------------------------------------------------------------------
// Apply filter

static void applyBiquadFilter(Biquad& filter, float* const out, const float* const in, const uint32_t numSamples)
{
    for (uint32_t i=0; i<numSamples; ++i)
        out[i] = filter.process(in[i]);
}

static void applyBiquadFilter(Biquad& filter, float* const out, const uint32_t numSamples)
{
    for (uint32_t i=0; i<numSamples; ++i)
        out[i] = filter.process(out[i]);
}

// --------------------------------------------------------------------------------------------------------------------
// Apply biquad cascade filters

static void applyToneControls(AidaToneControl& aida, float* const out, uint32_t numSamples)
{
    if (aida.mid_type == kMidEqBandpass)
    {
        applyBiquadFilter(aida.mid, out, numSamples);
    }
    else
    {
        applyBiquadFilter(aida.depth, out, numSamples);
        applyBiquadFilter(aida.bass, out, numSamples);
        applyBiquadFilter(aida.mid, out, numSamples);
        applyBiquadFilter(aida.treble, out, numSamples);
        applyBiquadFilter(aida.presence, out, numSamples);
    }
}

// --------------------------------------------------------------------------------------------------------------------
// This function carries model calculations

void applyModel(DynamicModel* model, float* const out, uint32_t numSamples,
                LinearValueSmoother& param1, LinearValueSmoother& param2)
{
    const bool input_skip = model->input_skip;
    const float input_gain = model->input_gain;
    const float output_gain = model->output_gain;

    std::visit(
        [&out, numSamples, input_skip, input_gain, output_gain, &param1, &param2] (auto&& custom_model)
        {
            using ModelType = std::decay_t<decltype (custom_model)>;

            if (d_isNotEqual(input_gain, 1.f))
            {
                for (uint32_t i=0; i<numSamples; ++i)
                    out[i] *= input_gain;
            }

            if constexpr (ModelType::input_size == 1)
            {
                if (input_skip)
                {
                    for (uint32_t i=0; i<numSamples; ++i)
                        out[i] += custom_model.forward(out + i);
                }
                else
                {
                    for (uint32_t i=0; i<numSamples; ++i)
                        out[i] = custom_model.forward(out + i) * output_gain;
                }
            }
            else if constexpr (ModelType::input_size == 2)
            {
                float inArray1 alignas(RTNEURAL_DEFAULT_ALIGNMENT)[2];

                if (input_skip)
                {
                    for (uint32_t i=0; i<numSamples; ++i)
                    {
                        inArray1[0] = out[i];
                        inArray1[1] = param1.next();
                        out[i] += custom_model.forward(inArray1);
                    }
                }
                else
                {
                    for (uint32_t i=0; i<numSamples; ++i)
                    {
                        inArray1[0] = out[i];
                        inArray1[1] = param1.next();
                        out[i] = custom_model.forward(inArray1) * output_gain;
                    }
                }
            }
            else if constexpr (ModelType::input_size == 3)
            {
                float inArray2 alignas(RTNEURAL_DEFAULT_ALIGNMENT)[3];

                if (input_skip)
                {
                    for (uint32_t i=0; i<numSamples; ++i)
                    {
                        inArray2[0] = out[i];
                        inArray2[1] = param1.next();
                        inArray2[2] = param2.next();
                        out[i] += custom_model.forward(inArray2);
                    }
                }
                else
                {
                    for (uint32_t i=0; i<numSamples; ++i)
                    {
                        inArray2[0] = out[i];
                        inArray2[1] = param1.next();
                        inArray2[2] = param2.next();
                        out[i] = custom_model.forward(inArray2) * output_gain;
                    }
                }
            }

            if (input_skip && d_isNotEqual(output_gain, 1.f))
            {
                for (uint32_t i=0; i<numSamples; ++i)
                    out[i] *= output_gain;
            }
        },
        model->variant
    );
}

// --------------------------------------------------------------------------------------------------------------------
// Run silence through a freshly reset model, with the current knob values, so it starts from its settled state
// instead of producing a start-up transient ("clicks"). The length depends on the model, see model_warmup_samples().

static void prebufferModel(DynamicModel* model, const LinearValueSmoother& param1, const LinearValueSmoother& param2)
{
    LinearValueSmoother p1(param1);
    LinearValueSmoother p2(param2);
    p1.clearToTargetValue();
    p2.clearToTargetValue();
    float out[2048];

    for (int remaining = model->warmup_samples; remaining > 0; remaining -= (int)ARRAY_SIZE(out))
    {
        std::fill(std::begin(out), std::end(out), 0.f);
        applyModel(model, out, std::min(remaining, (int)ARRAY_SIZE(out)), p1, p2);
    }
}

// --------------------------------------------------------------------------------------------------------------------

class AidaDSPLoaderPlugin : public Plugin
{
    AidaToneControl aida;
    DynamicModel* model = nullptr;
    TwoStageThreadedConvolver* cabsim = nullptr;
    std::atomic<TwoStageThreadedConvolver*> cabsimNext { nullptr };
    std::atomic<TwoStageThreadedConvolver*> cabsimOld { nullptr };
    LinearValueSmoother cabsimFadeSmoother;
    bool cabsimFading = false;
    std::atomic<bool> activeModel { false };
    std::atomic<bool> activeConvolver { false };
    std::atomic<bool> pluginActive { false };
    String cabsimFilename;
    ExponentialValueSmoother cabsimGain;
    float* cabsimInplaceBuffer = nullptr;
    float* cabsimFadeBuffer = nullptr;
    ExponentialValueSmoother bypassGain;
    float* bypassInplaceBuffer = nullptr;
    float parameters[kNumParameters];
    LinearValueSmoother param1;
    LinearValueSmoother param2;
    LinearValueSmoother dcBlockerFcSmoother;
    float lastDcBlockerFc = 35.0f;
    bool enabledLPF = true;
    bool enabledDC = true;
    bool isStereoAU = false;
    bool paramFirstRun = true;
    std::atomic<bool> resetMeters { true };
    float tmpMeterIn, tmpMeterOut;
    uint32_t tmpMeterFrames, meterMaxFrameCount;
   #if AIDAX_WITH_AUDIOFILE
    AudioFile* audiofile = nullptr;
    std::atomic<bool> activeAudiofile { false };
   #endif

    SpatialIRGrid spatialIrGrid1;
    SpatialIRGrid spatialIrGrid2;
    std::vector<std::string> spatialAvailableMics;
    std::string spatialLoadedFile;
    // DPF primitives instead of std::thread/std::mutex: MinGW's win32 thread model lacks the latter
    Mutex spatialMutex;

   #ifndef DISTRHO_OS_WASM
    class SpatialWorker : public Thread
    {
        AidaDSPLoaderPlugin& self;

    public:
        explicit SpatialWorker(AidaDSPLoaderPlugin& s) noexcept
            : Thread("AIDA-X SpatialIRGrid"),
              self(s) {}

    protected:
        void run() override
        {
            while (!shouldThreadExit())
            {
                if (!self.spatialDirty.exchange(false))
                {
                    d_msleep(20);
                    continue;
                }

                const MutexLocker cml(self.spatialMutex);
                self.renderAndSwapSpatialLocked();
            }
        }
    } spatialWorker { *this };
   #endif
    std::atomic<bool> spatialActive { false };
    std::atomic<bool> spatialDirty { false };
    std::atomic<float> spatial1Dist { 0.5f };
    std::atomic<float> spatial1Pos { 0.5f };
    std::atomic<float> spatial1Angle { 0.5f };
    std::atomic<float> spatial2Dist { 0.5f };
    std::atomic<float> spatial2Pos { 0.5f };
    std::atomic<float> spatial2Angle { 0.5f };
    std::atomic<float> spatialBlend { 0.f };

    static float micNameToEnum(const std::string& name)
    {
        if (name.empty()) return 0.f;
        if (name.find("57") != std::string::npos) return 1.f;
        if (name.find("121") != std::string::npos) return 2.f;
        if (name.find("414") != std::string::npos) return 3.f;
        return 4.f;
    }

    void renderAndSwapSpatialLocked()
    {
        if (!spatialIrGrid1.isLoaded())
            return;

        std::vector<float> ir1, ir2;
        spatialIrGrid1.interpolate(spatial1Dist.load(), spatial1Pos.load(), spatial1Angle.load(), ir1);
        if (ir1.empty())
            return;

        const float blend = std::max(0.f, std::min(1.f, spatialBlend.load()));
        if (blend > 0.f && spatialIrGrid2.isLoaded())
        {
            spatialIrGrid2.interpolate(spatial2Dist.load(), spatial2Pos.load(), spatial2Angle.load(), ir2);
            const size_t n = std::min(ir1.size(), ir2.size());
            const float w1 = 1.f - blend;
            for (size_t i = 0; i < n; ++i)
                ir1[i] = w1 * ir1[i] + blend * ir2[i];
        }

        float* copy = new float[ir1.size()];
        std::memcpy(copy, ir1.data(), ir1.size() * sizeof(float));
        loadCabinet(1, spatialIrGrid1.getSampleRate(), ir1.size(), copy, false);
    }

public:
    AidaDSPLoaderPlugin()
        : Plugin(kNumParameters, 0, kStateCount) // parameters, programs, states
    {
        // Initialize parameters to their defaults
        for (uint i=0; i<kNumParameters; ++i)
            parameters[i] = kParameters[i].ranges.def;

        bypassGain.setTimeConstant(0.25f);
        bypassGain.setTargetValue(1.f);

        cabsimGain.setTimeConstant(0.1f);
        cabsimGain.setTargetValue(kCabinetMaxGain);

        cabsimFadeSmoother.setTimeConstant(0.015f);

        param1.setTimeConstant(0.15f);
        param1.setTargetValue(parameters[kParameterPARAM1]);

        param2.setTimeConstant(0.15f);
        param2.setTargetValue(parameters[kParameterPARAM2]);

        dcBlockerFcSmoother.setTimeConstant(0.15f);
        dcBlockerFcSmoother.setTargetValue(35.0f);
        dcBlockerFcSmoother.clearToTargetValue();

        // initialize
        bufferSizeChanged(getBufferSize());
        sampleRateChanged(getSampleRate());

        // load default model
        loadDefaultModel();

       #ifndef DISTRHO_OS_WASM
        spatialWorker.startThread();
       #endif
    }

    ~AidaDSPLoaderPlugin()
    {
       #ifndef DISTRHO_OS_WASM
        spatialWorker.stopThread(-1);
       #endif

        delete model;
        delete cabsim;
        delete cabsimNext.load();
        delete cabsimOld.load();
       #if AIDAX_WITH_AUDIOFILE
        delete audiofile;
       #endif
        delete[] bypassInplaceBuffer;
        delete[] cabsimInplaceBuffer;
        delete[] cabsimFadeBuffer;
    }

protected:
   /* -----------------------------------------------------------------------------------------------------------------
    * Information */

   /**
      Get the plugin label.
      A plugin label follows the same rules as Parameter::symbol, with the exception that it can start with numbers.
    */
    const char* getLabel() const override
    {
        return "AIDA_X";
    }

   /**
      Get an extensive comment/description about the plugin.
    */
    const char* getDescription() const override
    {
        return "Simple loader for neural models using RTNeural inference engine.";
    }

   /**
      Get the plugin author/maker.
    */
    const char* getMaker() const override
    {
        return DISTRHO_PLUGIN_BRAND;
    }

   /**
      Get the plugin homepage.
    */
    const char* getHomePage() const override
    {
        return "https://aidadsp.github.io/";
    }

   /**
      Get the plugin license name (a single line of text).
      For commercial plugins this should return some short copyright information.
    */
    const char* getLicense() const override
    {
        return "GPL-3.0-or-later";
    }

   /**
      Get the plugin version, in hexadecimal.
    */
    uint32_t getVersion() const override
    {
        return kVersionNumber;
    }

   /* -----------------------------------------------------------------------------------------------------------------
    * Init */

   /**
      Initialize the audio port @a index.@n
      This function will be called once, shortly after the plugin is created.
    */
    void initAudioPort(const bool input, const uint32_t index, AudioPort& port) override
    {
        // treat meter audio ports as mono
        port.groupId = kPortGroupMono;

        // everything else is as default
        Plugin::initAudioPort(input, index, port);
    }

   /**
      Initialize the parameter @a index.
      This function will be called once, shortly after the plugin is created.
    */
    void initParameter(const uint32_t index, Parameter& parameter) override
    {
        parameter = kParameters[index];

        switch (index)
        {
        case kParameterINLPF:
            {
                static ParameterEnumerationValue values[1] = {
                    { 0.f, "Off" }
                };
                parameter.enumValues.values = values;
                parameter.enumValues.deleteLater = false;
            }
            break;
        case kParameterGLOBALBYPASS:
            parameter.designation = kParameterDesignationBypass;
            {
                static ParameterEnumerationValue values[2] = {
                    { 0, "PROCESSING" },
                    { 1, "BYPASSED" }
                };
                parameter.enumValues.values = values;
                parameter.enumValues.deleteLater = false;
            }
            break;
        }
    }

   /**
      Initialize the state @a index.@n
      This function will be called once, shortly after the plugin is created.@n
    */
    void initState(const uint32_t index, State& state) override
    {
        switch (static_cast<States>(index))
        {
        case kStateModelFile:
            state.hints = kStateIsFilenamePath;
            state.key = "json";
            state.defaultValue = "default";
            state.label = "Neural Model";
            state.description = "";
           #ifdef __MOD_DEVICES__
            state.fileTypes = "aidadspmodel";
           #endif
            break;
        case kStateImpulseFile:
            state.hints = kStateIsFilenamePath;
            state.key = "cabinet";
            state.defaultValue = "default";
            state.label = "Cabinet Impulse Response";
            state.description = "";
           #ifdef __MOD_DEVICES__
            state.fileTypes = "cabsim";
           #endif
            break;
       #if AIDAX_WITH_AUDIOFILE
        case kStateAudioFile:
            state.hints = kStateIsFilenamePath;
            state.key = "audiofile";
            state.defaultValue = "";
            state.label = "Audio Loop File";
            state.description = "";
           #ifdef __MOD_DEVICES__
            state.fileTypes = "audioloop";
           #endif
            break;
       #endif
        case kStateCount:
            break;
        }
    }

   /* -----------------------------------------------------------------------------------------------------------------
    * Internal data */

   /**
      Get the current value of a parameter.
    */
    float getParameterValue(const uint32_t index) const override
    {
        return parameters[index];
    }

   /**
      Change a parameter value.
    */
    void setParameterValue(const uint32_t index, const float value) override
    {
        parameters[index] = value;

        const double sampleRate = getSampleRate();

        switch (static_cast<Parameters>(index))
        {
        case kParameterINLPF:
            aida.in_lpf.setFc(MAP(value, 0.0f, 100.0f, INLPF_MAX_CO, INLPF_MIN_CO));
            enabledLPF = d_isNotZero(value);
            break;
        case kParameterINLEVEL:
            aida.inlevel.setTargetValue(DB_CO(value));
            break;
        case kParameterNETBYPASS:
            aida.net_bypass = value > 0.5f;
            break;
        case kParameterEQBYPASS:
            aida.eq_bypass = value > 0.5f;
            break;
        case kParameterEQPOS:
            aida.eq_pos = value > 0.5f ? kEqPre : kEqPost;
            break;
        case kParameterBASSGAIN:
            aida.bass.setPeakGain(value);
            break;
        case kParameterBASSFREQ:
            aida.bass.setFc(value / sampleRate);
            break;
        case kParameterMIDGAIN:
            aida.mid.setPeakGain(value);
            break;
        case kParameterMIDFREQ:
            aida.mid.setFc(value / sampleRate);
            break;
        case kParameterMIDQ:
            aida.mid.setQ(value);
            break;
        case kParameterMTYPE:
            aida.mid_type = value > 0.5f ? kMidEqBandpass : kMidEqPeak;
            break;
        case kParameterTREBLEGAIN:
            aida.treble.setPeakGain(value);
            break;
        case kParameterTREBLEFREQ:
            aida.treble.setFc(value / sampleRate);
            break;
        case kParameterDEPTH:
            aida.depth.setPeakGain(value);
            break;
        case kParameterPRESENCE:
            aida.presence.setPeakGain(value);
            break;
        case kParameterOUTLEVEL:
            aida.outlevel.setTargetValue(DB_CO(value));
            break;
        case kParameterCABSIMBYPASS:
            cabsimGain.setTargetValue(value > 0.5f ? 0.f : kCabinetMaxGain);
            break;
        case kParameterGLOBALBYPASS:
            bypassGain.setTargetValue(value > 0.5f ? 0.f : 1.f);
            break;
        case kParameterPARAM1:
            param1.setTargetValue(value);
            break;
        case kParameterPARAM2:
            param2.setTargetValue(value);
            break;
        case kParameterDCBLOCKER:
            enabledDC = value > 0.5f;
            break;
        case kParameterIR1Dist:
            spatial1Dist.store(value);
            if (spatialActive.load()) spatialDirty.store(true);
            break;
        case kParameterIR1Pos:
            spatial1Pos.store(value);
            if (spatialActive.load()) spatialDirty.store(true);
            break;
        case kParameterIR1Angle:
            spatial1Angle.store(value);
            if (spatialActive.load()) spatialDirty.store(true);
            break;
        case kParameterIR2Dist:
            spatial2Dist.store(value);
            if (spatialActive.load()) spatialDirty.store(true);
            break;
        case kParameterIR2Pos:
            spatial2Pos.store(value);
            if (spatialActive.load()) spatialDirty.store(true);
            break;
        case kParameterIR2Angle:
            spatial2Angle.store(value);
            if (spatialActive.load()) spatialDirty.store(true);
            break;
        case kParameterIRMicBlend:
            spatialBlend.store(value);
            if (spatialActive.load()) spatialDirty.store(true);
            break;
        case kParameterModelInputSize:
        case kParameterMeterIn:
        case kParameterMeterOut:
        case kParameterCount:
            break;
        }
    }

    void setState(const char* const key, const char* const value) override
    {
        if (std::strcmp(key, "reset-meters") == 0)
        {
            resetMeters.store(true);
            return;
        }

        const bool isDefault = value == nullptr || value[0] == '\0' || std::strcmp(value, "default") == 0;

        if (std::strcmp(key, "json") == 0)
            return isDefault ? loadDefaultModel() : loadModelFromFile(value);
        if (std::strcmp(key, "cabinet") == 0)
            return isDefault ? loadDefaultCabinet() : loadCabinetFromFile(value);
       #if AIDAX_WITH_AUDIOFILE
        if (std::strcmp(key, "audiofile") == 0)
            return loadAudioFile(value);
       #endif
    }

   /* -----------------------------------------------------------------------------------------------------------------
    * Model loader */

    void loadDefaultModel()
    {
        using namespace Files;

        try {
            std::istrstream jsonStream(static_cast<const char*>(static_cast<const void*>(tw40_california_clean_deerinkstudiosData)),
                                       tw40_california_clean_deerinkstudiosDataSize);
            loadModelFromStream(jsonStream);
        }
        catch (const std::exception& e) {
            d_stderr2("Unable to load json, error: %s", e.what());
        };
    }

    void loadModelFromFile(const char* const filename)
    {
        try {
            std::ifstream jsonStream(filename, std::ifstream::binary);
            loadModelFromStream(jsonStream);
        }
        catch (const std::exception& e) {
            d_stderr2("Unable to load json file: %s\nError: %s", filename, e.what());
        };
    }

    void loadModelFromStream(std::istream& jsonStream)
    {
        int input_size;
        int input_skip;
        float input_gain;
        float output_gain;
        nlohmann::json model_json;

        try {
            jsonStream >> model_json;

            /* Understand which model type to load */
            input_size = model_json["in_shape"].back().get<int>();
            if (input_size > MAX_INPUT_SIZE) {
                throw std::invalid_argument("Value for input_size not supported");
            }

            if (model_json["in_skip"].is_number()) {
                input_skip = model_json["in_skip"].get<int>();
                if (input_skip > 1)
                    throw std::invalid_argument("Values for in_skip > 1 are not supported");
            }
            else {
                input_skip = 0;
            }

            float input_gain_db = 0.0f;
            float output_gain_db = 0.0f;

            if (model_json["in_gain"].is_number()) {
                input_gain_db += model_json["in_gain"].get<float>();
            }

            if (model_json["out_gain"].is_number()) {
                output_gain_db += model_json["out_gain"].get<float>();
            }

            // Standard nominal reference instrument level is +12.0 dBu (MOD Dwarf / standard interface Hi-Z)
            static constexpr float kStandardRefDbu = 12.0f;

            std::optional<float> input_level_dbu;
            std::optional<float> output_level_dbu;

            if (model_json.contains("metadata") && model_json["metadata"].is_object()) {
                const auto& meta = model_json["metadata"];
                if (meta.contains("input_level_dbu") && meta["input_level_dbu"].is_number())
                    input_level_dbu = meta["input_level_dbu"].get<float>();
                if (meta.contains("output_level_dbu") && meta["output_level_dbu"].is_number())
                    output_level_dbu = meta["output_level_dbu"].get<float>();
            }
            if (!input_level_dbu.has_value() && model_json.contains("input_level_dbu") && model_json["input_level_dbu"].is_number()) {
                input_level_dbu = model_json["input_level_dbu"].get<float>();
            }
            if (!output_level_dbu.has_value() && model_json.contains("output_level_dbu") && model_json["output_level_dbu"].is_number()) {
                output_level_dbu = model_json["output_level_dbu"].get<float>();
            }

            if (input_level_dbu.has_value()) {
                input_gain_db += (kStandardRefDbu - input_level_dbu.value());
            }
            if (output_level_dbu.has_value()) {
                output_gain_db += (output_level_dbu.value() - kStandardRefDbu);
            }

            input_gain = DB_CO(input_gain_db);
            output_gain = DB_CO(output_gain_db);
        }
        catch (const std::exception& e) {
            d_stderr2("Unable to load json, error: %s", e.what());
            return;
        }

        std::unique_ptr<DynamicModel> newmodel = std::make_unique<DynamicModel>();
        if (model_json.contains("samplerate") && model_json["samplerate"].is_number())
            newmodel->model_samplerate = model_json["samplerate"].get<double>();
        else if (model_json.contains("sample_rate") && model_json["sample_rate"].is_number())
            newmodel->model_samplerate = model_json["sample_rate"].get<double>();
        else if (model_json.contains("metadata") && model_json["metadata"].is_object()
                 && model_json["metadata"].contains("samplerate") && model_json["metadata"]["samplerate"].is_number())
            newmodel->model_samplerate = model_json["metadata"]["samplerate"].get<double>();

        const double host_sr = getSampleRate();

        try {
            if (! custom_model_creator (model_json, newmodel->variant))
                throw std::runtime_error ("Unable to identify a known model architecture!");

            std::visit (
                [&model_json, &newmodel, host_sr] (auto&& custom_model)
                {
                    using ModelType = std::decay_t<decltype (custom_model)>;
                    if constexpr (! std::is_same_v<ModelType, NullModel>)
                    {
                        load_model (custom_model, model_json);
                        prepare_model_samplerate (custom_model, host_sr, newmodel->model_samplerate);
                        custom_model.reset();
                    }
                    newmodel->warmup_samples = model_warmup_samples<ModelType> (model_json);
                },
                newmodel->variant);
        }
        catch (const std::exception& e) {
            d_stderr2("Error loading model: %s", e.what());
            return;
        }

        param1.clearToTargetValue();
        param2.clearToTargetValue();
        paramFirstRun = true;

        // save extra info
        newmodel->input_skip = input_skip != 0;
        newmodel->input_gain = input_gain;
        newmodel->output_gain = output_gain;

        // Pre-buffer to avoid "clicks" during initialization
        prebufferModel(newmodel.get(), param1, param2);

        // swap active model
        DynamicModel* const oldmodel = model;
        model = newmodel.release();

        // if processing, wait for process cycle to complete
        while (oldmodel != nullptr && activeModel.load())
            d_msleep(1);

        // report model in dim
        parameters[kParameterModelInputSize] = input_size;

        delete oldmodel;
    }

   /* -----------------------------------------------------------------------------------------------------------------
    * Cabinet loader */

    void loadDefaultCabinet()
    {
        using namespace Files;

        uint channels;
        uint sampleRate;
        drwav_uint64 numFrames;
        float* const ir = drwav_open_memory_and_read_pcm_frames_f32(V30_P2_audix_i5_deerinkstudiosData,
                                                                    V30_P2_audix_i5_deerinkstudiosDataSize,
                                                                    &channels,
                                                                    &sampleRate,
                                                                    &numFrames,
                                                                    nullptr);
        DISTRHO_SAFE_ASSERT_RETURN(ir != nullptr,);
        DISTRHO_SAFE_ASSERT_RETURN(channels == 1,);

        loadCabinet(channels, sampleRate, numFrames, ir);
    }

    void loadCabinetFromFile(const char* const filename)
    {
        {
            const MutexLocker cml(spatialMutex);
            float initDist = 0.5f, initPos = 0.5f, initAngle = 0.5f;
            if (spatialIrGrid1.loadForMic(filename, "", initDist, initPos, initAngle))
            {
                spatialLoadedFile = filename;
                spatialAvailableMics = SpatialIRGrid::discoverMics(filename);

                spatialActive.store(true);
                spatial1Dist.store(initDist);
                spatial1Pos.store(initPos);
                spatial1Angle.store(initAngle);
                parameters[kParameterIR1Dist] = initDist;
                parameters[kParameterIR1Pos] = initPos;
                parameters[kParameterIR1Angle] = initAngle;
                parameters[kParameterIRMic1Type] = micNameToEnum(spatialIrGrid1.getMicName());
                parameters[kParameterIR1Axes] = spatialIrGrid1.getAxisMask();

                // Populate Mic 2 from the first companion mic found in the directory
                int mic2Idx = -1;
                for (size_t i = 0; i < spatialAvailableMics.size(); ++i)
                {
                    if (spatialAvailableMics[i] != spatialIrGrid1.getMicName())
                    {
                        mic2Idx = static_cast<int>(i);
                        break;
                    }
                }
                float d2 = 0.5f, p2 = 0.5f, a2 = 0.5f;
                if (mic2Idx >= 0 &&
                    spatialIrGrid2.loadForMic(filename, spatialAvailableMics[mic2Idx], d2, p2, a2))
                {
                    spatial2Dist.store(d2);
                    spatial2Pos.store(p2);
                    spatial2Angle.store(a2);
                    parameters[kParameterIR2Dist] = d2;
                    parameters[kParameterIR2Pos] = p2;
                    parameters[kParameterIR2Angle] = a2;
                    parameters[kParameterIRMic2Type] = micNameToEnum(spatialIrGrid2.getMicName());
                    parameters[kParameterIR2Axes] = spatialIrGrid2.getAxisMask();
                }
                else
                {
                    spatialIrGrid2.clear();
                    parameters[kParameterIRMic2Type] = 0.f;
                    parameters[kParameterIR2Axes] = 0.f;
                }

                renderAndSwapSpatialLocked();
                cabsimFilename = filename;
                return;
            }
            spatialActive.store(false);
            spatialIrGrid1.clear();
            spatialIrGrid2.clear();
            spatialAvailableMics.clear();
            parameters[kParameterIRMic1Type] = 0.f;
            parameters[kParameterIRMic2Type] = 0.f;
            parameters[kParameterIR1Axes] = 0.f;
            parameters[kParameterIR2Axes] = 0.f;
        }

        uint channels;
        uint sampleRate;
        drwav_uint64 numFrames;
        const size_t valuelen = std::strlen(filename);

        float* ir;
        if (::strncasecmp(filename + std::max(0, static_cast<int>(valuelen) - 5), ".flac", 5) == 0)
            ir = drflac_open_file_and_read_pcm_frames_f32(filename, &channels, &sampleRate, &numFrames, nullptr);
        else
            ir = drwav_open_file_and_read_pcm_frames_f32(filename, &channels, &sampleRate, &numFrames, nullptr);
        DISTRHO_SAFE_ASSERT_RETURN(ir != nullptr,);

        loadCabinet(channels, sampleRate, numFrames, ir, true);

        cabsimFilename = filename;
    }

    void loadCabinet(const uint channels, const uint sampleRate, drwav_uint64 numFrames, float* const ir, const bool isDrwavAlloc = true)
    {
        if (channels > 1)
        {
            for (drwav_uint64 i=0, j=0; j<numFrames; ++i, j+=channels)
                ir[i] = ir[j];
            numFrames /= channels;
        }

        d_stdout("Loading cabinet with %u channels, %u Hz sample rate and %lu frames",
                 channels, sampleRate, (ulong)numFrames);

        const double hostSampleRate = getSampleRate();
        float* irBuf = ir;

        if (sampleRate != hostSampleRate)
        {
            r8b::CDSPResampler16IR resampler(sampleRate, hostSampleRate, numFrames);
            const int numResampledFrames = resampler.getMaxOutLen(0);
            DISTRHO_SAFE_ASSERT_RETURN(numResampledFrames > 0,);

            d_stdout("Resampling to %f Hz sample rate and %d frames",
                     hostSampleRate, numResampledFrames);

            float* const irBufResampled = new float[numResampledFrames];
            resampler.oneshot(ir, numFrames, irBufResampled, numResampledFrames);
            irBuf = irBufResampled;

            numFrames = numResampledFrames;
        }

        TwoStageThreadedConvolver* const newConvolver = new TwoStageThreadedConvolver();
        newConvolver->init(irBuf, numFrames);

        if (irBuf != ir)
            delete[] irBuf;

        if (isDrwavAlloc)
            drwav_free(ir, nullptr);
        else
            delete[] ir;

        // Swap active cabsim directly when deactivated (e.g. during project load / sampleRateChanged)
        if (!pluginActive.load() || cabsim == nullptr)
        {
            delete cabsimNext.exchange(nullptr);
            delete cabsimOld.exchange(nullptr);
            TwoStageThreadedConvolver* const oldcabsim = cabsim;
            cabsim = newConvolver;
            while (oldcabsim != nullptr && activeConvolver.load())
                d_msleep(1);
            delete oldcabsim;
            cabsimFading = false;
            return;
        }

        // Otherwise crossfade over 15 ms on the audio thread to avoid zipper noise
        for (int ms = 0; ms < 30 && cabsimNext.load() != nullptr && pluginActive.load(); ++ms)
            d_msleep(1);

        if (!pluginActive.load() || cabsimNext.load() != nullptr)
        {
            delete cabsimNext.exchange(nullptr);
            delete cabsimOld.exchange(nullptr);
            TwoStageThreadedConvolver* const oldcabsim = cabsim;
            cabsim = newConvolver;
            while (oldcabsim != nullptr && activeConvolver.load())
                d_msleep(1);
            delete oldcabsim;
            cabsimFading = false;
            return;
        }

        delete cabsimOld.exchange(nullptr);
        cabsimNext.store(newConvolver);
    }

   #if AIDAX_WITH_AUDIOFILE
   /* -----------------------------------------------------------------------------------------------------------------
    * Audio file loader */

public:
    void loadAudioFile(const char* const filename)
    {
        d_stdout("Loading filename %s", filename);

        uint channels;
        uint sampleRate;
        drwav_uint64 numFrames;
        float* data;
        if (::strncasecmp(filename + std::max(0, static_cast<int>(std::strlen(filename)) - 5), ".flac", 5) == 0)
            data = drflac_open_file_and_read_pcm_frames_f32(filename, &channels, &sampleRate, &numFrames, nullptr);
        else
            data = drwav_open_file_and_read_pcm_frames_f32(filename, &channels, &sampleRate, &numFrames, nullptr);
        DISTRHO_SAFE_ASSERT_RETURN(data != nullptr,);

        // use left channel if not mono
        if (channels > 1)
        {
            for (drwav_uint64 i=0, j=0; j<numFrames; ++i, j+=channels)
                data[i] = data[j];
            numFrames /= channels;
        }

        const double hostSampleRate = getSampleRate();

        float* dataResampled;
        if (sampleRate != hostSampleRate)
        {
            r8b::CDSPResampler24 resampler(sampleRate, hostSampleRate, numFrames);
            const int numResampledFrames = resampler.getMaxOutLen(0);
            DISTRHO_SAFE_ASSERT_RETURN(numResampledFrames > 0,);

            dataResampled = new float[numResampledFrames];
            resampler.oneshot(data, numFrames, dataResampled, numResampledFrames);

            numFrames = numResampledFrames;
        }
        else
        {
            dataResampled = data;
        }

        if (dataResampled != data)
            drwav_free(data, nullptr);

        // swap active cabsim
        AudioFile* const newaudiofile = new AudioFile(dataResampled, numFrames, dataResampled != data);
        AudioFile* const oldaudiofile = audiofile;
        audiofile = newaudiofile;

        // if processing, wait for process cycle to complete
        while (oldaudiofile != nullptr && activeAudiofile.load())
            d_msleep(1);

        delete oldaudiofile;
    }

protected:
   #endif

   /* -----------------------------------------------------------------------------------------------------------------
    * Process */

   /**
      Activate this plugin.
    */
    void activate() override
    {
        pluginActive.store(true);
        aida.inlevel.clearToTargetValue();
        aida.outlevel.clearToTargetValue();
        bypassGain.clearToTargetValue();
        cabsimGain.clearToTargetValue();
        resetMeters.store(true);

        if (model != nullptr)
        {
            activeModel.store(true);

            std::visit (
                [] (auto&& custom_model)
                {
                    using ModelType = std::decay_t<decltype (custom_model)>;
                    if constexpr (! std::is_same_v<ModelType, NullModel>)
                    {
                        custom_model.reset();
                    }
                },
                model->variant);

            param1.clearToTargetValue();
            param2.clearToTargetValue();
            dcBlockerFcSmoother.setTargetValue(35.0f);
            dcBlockerFcSmoother.clearToTargetValue();
            lastDcBlockerFc = 35.0f;
            aida.dc_blocker.setFc(35.0f / getSampleRate());
            paramFirstRun = true;

            // Pre-buffer to avoid "clicks" during initialization
            prebufferModel(model, param1, param2);

            activeModel.store(false);
        }
    }

    void deactivate() override
    {
        pluginActive.store(false);
    }

   /**
      Run/process function for plugins without MIDI input.
    */
    void run(const float** inputs, float** outputs, uint32_t numSamples) override
    {
       #if DISTRHO_PLUGIN_NUM_INPUTS != 0
        const float* const in = inputs[0];
       #endif
        /* */ float* const out = outputs[0];

        // optimize for non-denormal usage
        const ScopedDenormalDisable sdd;
        for (uint32_t i = 0; i < numSamples; ++i)
        {
           #if DISTRHO_PLUGIN_NUM_INPUTS != 0
            if (!std::isfinite(in[i]))
                __builtin_unreachable();
           #endif
            if (!std::isfinite(out[i]))
                __builtin_unreachable();
        }

       #if AIDAX_WITH_AUDIOFILE
        if (audiofile != nullptr)
        {
            activeAudiofile.store(true);
            const uint32_t numPartialSamples = std::min((uint32_t)(audiofile->numFrames - audiofile->currentFrame), numSamples);
            std::memcpy(bypassInplaceBuffer, audiofile->buffer + audiofile->currentFrame, sizeof(float) * numPartialSamples);

            if (numSamples != numPartialSamples)
            {
                const uint32_t extraSamples = numSamples - numPartialSamples;
                std::memcpy(bypassInplaceBuffer, audiofile->buffer, sizeof(float) * extraSamples);
                audiofile->currentFrame = extraSamples;
            }
            else
            {
                audiofile->currentFrame += numSamples;
            }
            activeAudiofile.store(false);
        }
        else
       #endif
        {
           #if DISTRHO_PLUGIN_NUM_INPUTS != 0
            // Copy input for bypass buffer
            std::memcpy(bypassInplaceBuffer, in, sizeof(float)*numSamples);
           #else
            std::memset(bypassInplaceBuffer, 0, sizeof(float)*numSamples);
           #endif
        }

        // peak meters
        float meterIn, meterOut;

        if (resetMeters.exchange(false))
        {
            meterIn = meterOut = tmpMeterIn = tmpMeterOut = DB_CO(kMinimumMeterDb);
            tmpMeterFrames = 0;
        }
        else
        {
            meterIn = tmpMeterIn;
            meterOut = tmpMeterOut;
            tmpMeterFrames += numSamples;
        }

        for (uint32_t i = 0; i < numSamples; ++i)
            meterIn = std::max(meterIn, std::abs(bypassInplaceBuffer[i]));

       #ifdef MOD_BUILD
        // Special handling for MOD web version: stop further audio processing on bypass
        if (bypassGain.peek() < 0.001f)
        {
            bypassGain.clearToTargetValue();
            goto the_end;
        }
       #endif

        // High frequencies roll-off (lowpass)
        if (enabledLPF)
            applyBiquadFilter(aida.in_lpf, out, bypassInplaceBuffer, numSamples);
        else
            std::memcpy(out, bypassInplaceBuffer, sizeof(float)*numSamples);

        // Pre-gain
        applyGainRamp(aida.inlevel, out, numSamples);

        // Equalizer section
        if (!aida.eq_bypass && aida.eq_pos == kEqPre)
            applyToneControls(aida, out, numSamples);

        if (!aida.net_bypass && model != nullptr)
        {
            activeModel.store(true);

            if (paramFirstRun)
            {
                paramFirstRun = false;
                param1.clearToTargetValue();
                param2.clearToTargetValue();
            }

            applyModel(model, out, numSamples, param1, param2);
            activeModel.store(false);
        }

        // DC blocker filter (highpass): raise cutoff temporarily while PARAM1/PARAM2 move
        // to suppress low-frequency RNN fixed-point transients without ducking signal level
        if (enabledDC)
        {
            const bool paramsMoving =
                std::abs(param1.getCurrentValue() - param1.getTargetValue()) > 1e-4f ||
                std::abs(param2.getCurrentValue() - param2.getTargetValue()) > 1e-4f;
            dcBlockerFcSmoother.setTargetValue(paramsMoving ? 140.0f : 35.0f);

            float dcFc = dcBlockerFcSmoother.getCurrentValue();
            for (uint32_t i = 0; i < numSamples; ++i)
                dcFc = dcBlockerFcSmoother.next();

            if (d_isNotEqual(dcFc, lastDcBlockerFc))
            {
                lastDcBlockerFc = dcFc;
                aida.dc_blocker.setFc(dcFc / getSampleRate());
            }

            applyBiquadFilter(aida.dc_blocker, out, numSamples);
        }

        // Cabinet convolution
        if (cabsim != nullptr)
        {
            std::memcpy(cabsimInplaceBuffer, out, sizeof(float)*numSamples);

            activeConvolver.store(true);
            cabsim->process(cabsimInplaceBuffer, out, numSamples);

            TwoStageThreadedConvolver* const next = cabsimNext.load();
            if (next != nullptr && cabsimFadeBuffer != nullptr)
            {
                if (!cabsimFading)
                {
                    cabsimFadeSmoother.setTargetValue(0.f);
                    cabsimFadeSmoother.clearToTargetValue();
                    cabsimFadeSmoother.setTargetValue(1.f);
                    cabsimFading = true;
                }
                next->process(cabsimInplaceBuffer, cabsimFadeBuffer, numSamples);
                for (uint32_t i = 0; i < numSamples; ++i)
                {
                    const float t = cabsimFadeSmoother.next();
                    out[i] = out[i] * (1.f - t) + cabsimFadeBuffer[i] * t;
                }
                if (cabsimFadeSmoother.getCurrentValue() >= 1.f - 1e-5f)
                {
                    cabsimOld.store(cabsim);
                    cabsim = next;
                    cabsimNext.store(nullptr);
                    cabsimFading = false;
                }
            }
            activeConvolver.store(false);

            // cabsim smooth bypass and -12dB compensation
            for (uint32_t i = 0; i < numSamples; ++i)
            {
                const float b = cabsimGain.next();
                out[i] = out[i] * b + cabsimInplaceBuffer[i] * ((kCabinetMaxGain - b) / kCabinetMaxGain);
            }
        }

        // Equalizer section
        if (!aida.eq_bypass && aida.eq_pos == kEqPost)
            applyToneControls(aida, out, numSamples);

        // Output volume
        applyGainRamp(aida.outlevel, out, numSamples);

        // Bypass and output meter
        for (uint32_t i = 0; i < numSamples; ++i)
        {
           #ifndef MOD_BUILD
            const float b = bypassGain.next();
            out[i] = out[i] * b + bypassInplaceBuffer[i] * (1.f - b);
           #else
            out[i] *= bypassGain.next();
           #endif
            meterOut = std::max(meterOut, std::abs(out[i]));
        }

#ifdef MOD_BUILD
the_end:
#endif
        if (tmpMeterFrames >= meterMaxFrameCount)
        {
            parameters[kParameterMeterIn] = tmpMeterIn = meterIn;
            parameters[kParameterMeterOut] = tmpMeterOut = meterOut;
            tmpMeterFrames -= meterMaxFrameCount;
        }
        else
        {
            tmpMeterIn = meterIn;
            tmpMeterOut = meterOut;
        }

        if (isStereoAU || DISTRHO_PLUGIN_NUM_OUTPUTS == 2)
            std::memcpy(outputs[1], out, sizeof(float)*numSamples);
    }

    void bufferSizeChanged(const uint newBufferSize) override
    {
        delete[] bypassInplaceBuffer;
        delete[] cabsimInplaceBuffer;
        delete[] cabsimFadeBuffer;
        bypassInplaceBuffer = new float[newBufferSize];
        cabsimInplaceBuffer = new float[newBufferSize];
        cabsimFadeBuffer = new float[newBufferSize];
    }

   /**
      Optional callback to inform the plugin about a sample rate change.@n
      This function will only be called when the plugin is deactivated.
    */
    void sampleRateChanged(const double newSampleRate) override
    {
        aida.setSampleRate(parameters, newSampleRate);

        if (DynamicModel* const activeModel = model)
        {
            std::visit (
                [newSampleRate, sr = activeModel->model_samplerate] (auto&& custom_model)
                {
                    prepare_model_samplerate (custom_model, newSampleRate, sr);
                },
                activeModel->variant);
        }

        bypassGain.setSampleRate(newSampleRate);
        cabsimGain.setSampleRate(newSampleRate);
        cabsimFadeSmoother.setSampleRate(newSampleRate);
        param1.setSampleRate(newSampleRate);
        param2.setSampleRate(newSampleRate);
        dcBlockerFcSmoother.setSampleRate(newSampleRate);
        lastDcBlockerFc = dcBlockerFcSmoother.getCurrentValue();
        paramFirstRun = true;

        meterMaxFrameCount = newSampleRate * 0.016666; // max 60fps

        // reload cabsim file
        if (char* const filename = cabsimFilename.getAndReleaseBuffer())
        {
            setState("cabinet", filename);
            std::free(filename);
        }
        else
        {
            loadDefaultCabinet();
        }
    }

    void ioChanged(const uint16_t numInputs, const uint16_t numOutputs) override
    {
        isStereoAU = numInputs == 2 && numOutputs == 2;
    }

    // ----------------------------------------------------------------------------------------------------------------

   /**
      Set our plugin class as non-copyable and add a leak detector just in case.
    */
    DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AidaDSPLoaderPlugin)
};

/* --------------------------------------------------------------------------------------------------------------------
 * Global instance for wasm. */

#ifdef DISTRHO_OS_WASM
static AidaDSPLoaderPlugin* gPlugin = nullptr;
#endif

/* --------------------------------------------------------------------------------------------------------------------
 * Plugin entry point, called by DPF to create a new plugin instance. */

Plugin* createPlugin()
{
    AidaDSPLoaderPlugin* const plugin = new AidaDSPLoaderPlugin();
   #ifdef DISTRHO_OS_WASM
    gPlugin = plugin;
   #endif
    return plugin;
}

// --------------------------------------------------------------------------------------------------------------------

END_NAMESPACE_DISTRHO

// --------------------------------------------------------------------------------------------------------------------

#ifdef DISTRHO_OS_WASM
#include <emscripten.h>
extern "C" EMSCRIPTEN_KEEPALIVE
void load_file(const char* const filename)
{
    DISTRHO_SAFE_ASSERT_RETURN(gPlugin != nullptr,);
    gPlugin->loadAudioFile(filename);
}
#endif
