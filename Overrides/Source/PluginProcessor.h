#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <chrono>
#include <array>
#include "DSP.h"
#include "RoarPlayer.h"

class MixAuraProcessor : public juce::AudioProcessor
{
public:
    MixAuraProcessor();
    ~MixAuraProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "MixAura Vocal Premium"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 5.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    static constexpr float outputStagingDb = 0.0f; // OUTPUT at 0 dB is unity gain.
    juce::AudioProcessorValueTreeState apvts;

    // A server-issued token is stored with the DAW project, never embedded in the binary.
    bool hasOwnerLicense() const noexcept { return ownerLicenseToken.isNotEmpty(); }
    juce::String getOwnerLicenseEmail() const { return ownerLicenseEmail; }
    juce::String getOwnerLicenseToken() const { return ownerLicenseToken; }
    void setOwnerLicense (const juce::String& email, const juce::String& token)
    {
        ownerLicenseEmail = email.trim().toLowerCase();
        ownerLicenseToken = token.trim();
    }
    void setLicenseAccess (bool allowed) noexcept
    {
        trialLicense.store (false, std::memory_order_release);
        licenseAccessGranted.store (allowed, std::memory_order_release);
    }
    void setTrialLicenseAccess (int64_t remainingMs) noexcept
    {
        const auto nowNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        trialDeadlineNs.store (nowNs + std::max<int64_t> (0, remainingMs) * 1000000,
                               std::memory_order_release);
        trialLicense.store (true, std::memory_order_release);
        licenseAccessGranted.store (remainingMs > 0, std::memory_order_release);
    }
    bool isTrialLicense() const noexcept { return trialLicense.load (std::memory_order_acquire); }
    bool hasValidLicense() noexcept
    {
        if (! licenseAccessGranted.load (std::memory_order_acquire)) return false;
        if (trialLicense.load (std::memory_order_acquire))
        {
            const auto nowNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            if (nowNs >= trialDeadlineNs.load (std::memory_order_acquire))
            {
                licenseAccessGranted.store (false, std::memory_order_release);
                return false;
            }
        }
        return true;
    }

    // Meter values written by the audio thread, read by the editor.
    std::atomic<float> inPeak { 0 }, outPeak { 0 }, outTruePeak { 0 }, grComp { 0 }, grDeess { 0 }, grMagic { 0 }, grLimiter { 0 };
    std::atomic<float> currentBpm { 140 };
    std::atomic<bool> bpmFromHost { false }, inputClipped { false };

    /** Real-recording roar one-shots (loaded once at construction, read-only afterwards). */
    mixaura::RoarPlayer roars;


private:
    float get (const char* id) const;
    void updateFilters (double fs);
    void updateLatency (int quality);

    double fs = 44100;
    int maxBlock = 512, currentProgram = 0, lastQuality = -1;
    juce::String ownerLicenseEmail, ownerLicenseToken;
    std::atomic<bool> licenseAccessGranted { false }, trialLicense { false };
    std::atomic<int64_t> trialDeadlineNs { 0 };

    // Tone
    mixaura::Biquad hpf[2], mud, eq[6], warmth, clarity, presence, air, magicEq[6];
    // De-esser (Linkwitz-Riley 4th order crossover at 5.5 kHz)
    mixaura::Biquad lp1, lp2, hp1, hp2;
    mixaura::Compressor deess, comp, magicComp;
    // Width / Haas
    mixaura::Biquad haasHp;
    mixaura::DelayLine haas;
    // Delay
    mixaura::DelayLine dL, dR;
    mixaura::Biquad dHp, dLp;
    juce::SmoothedValue<float> delaySamples;
    // Reverb
    juce::Reverb reverb;
    juce::SmoothedValue<float> reverbRoomSize, reverbDamping, sFeedback;
    mixaura::Biquad revLp;
    std::vector<float> revL, revR;
    // Output
    mixaura::LookaheadLimiter limiter;
    std::unique_ptr<juce::dsp::Oversampling<float>> os2, os4;

    juce::SmoothedValue<float> sOut, sDry, sDelay, sRev, sSatWet, sWidth, sHaas;
    float satK = 1;


    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixAuraProcessor)
};
