#pragma once
#include <JuceHeader.h>
#include <array>
#include <atomic>

namespace mixaura
{
/** One-shot dragon roars played from REAL licensed recordings on disk.
    Nothing is synthesised: when no file is installed the player stays silent.

    Files (WAV / AIFF / FLAC, max 20 s) are looked up once, when the plugin is created, in
    Documents/MixAura/Roars:
      preset_01.wav ... preset_37.wav   one roar per factory preset (optional)
      roar.wav                           shared roar for every preset without its own file

    Thread safety: buffers are filled in loadFrom() before playback and are read-only afterwards.
    trigger() may be called from any thread (atomic); process() runs on the audio thread and never
    allocates. Only one roar plays at a time: a new trigger fades the current one out (20 ms) first. */
class RoarPlayer
{
public:
    static constexpr int kPresetSlots = 40, kSharedSlot = 40, kEmbeddedSlot = 41, kNumEmbedded = 2, kSlots = 43;

    static juce::File defaultFolder()
    {
        return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("MixAura").getChildFile ("Roars");
    }

    static juce::String slotName (int slot)
    {
        return slot == kSharedSlot ? juce::String ("roar") : "preset_" + juce::String (slot + 1).paddedLeft ('0', 2);
    }

    int loadFrom (const juce::File& dir)
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        int count = 0;
        for (int slot = 0; slot <= kSharedSlot; ++slot)
        {
            buffers[(size_t) slot].setSize (2, 0);
            rates[(size_t) slot] = 44100.0;
            for (auto* ext : { ".wav", ".aif", ".aiff", ".flac" })
            {
                const auto f = dir.getChildFile (slotName (slot) + ext);
                if (! f.existsAsFile()) continue;
                std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
                if (r == nullptr || r->lengthInSamples <= 1 || r->sampleRate <= 0 || r->lengthInSamples > (juce::int64) (r->sampleRate * 20)) continue;
                const int len = (int) r->lengthInSamples;
                auto& b = buffers[(size_t) slot];
                b.setSize (2, len);
                r->read (&b, 0, len, 0, true, true);
                if (r->numChannels == 1) b.copyFrom (1, 0, b, 0, 0, len);
                rates[(size_t) slot] = r->sampleRate;
                ++count;
                break;
            }
        }
        loaded = count;
        return count;
    }

    bool loadEmbedded (int which, const void* data, int size)
    {
        if (which < 0 || which >= kNumEmbedded || data == nullptr || size <= 0) return false;
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (new juce::MemoryInputStream (data, (size_t) size, false), true));
        if (r == nullptr || r->lengthInSamples <= 1) return false;
        const int len = (int) r->lengthInSamples;
        auto& b = buffers[(size_t) (kEmbeddedSlot + which)];
        b.setSize (2, len);
        r->read (&b, 0, len, 0, true, true);
        if (r->numChannels == 1) b.copyFrom (1, 0, b, 0, 0, len);
        rates[(size_t) (kEmbeddedSlot + which)] = r->sampleRate;
        ++embedded;
        return true;
    }
    int numEmbedded() const noexcept { return embedded; }

    int slotFor (int preset) const noexcept
    {
        if (preset >= 0 && preset < kPresetSlots && buffers[(size_t) preset].getNumSamples() > 0) return preset;
        if (buffers[(size_t) kSharedSlot].getNumSamples() > 0) return kSharedSlot;
        const int e = kEmbeddedSlot + (preset & 1);
        if (buffers[(size_t) e].getNumSamples() > 0) return e;
        return buffers[(size_t) kEmbeddedSlot].getNumSamples() > 0 ? kEmbeddedSlot : -1;
    }

    int numLoaded() const noexcept { return loaded; }
    bool hasSoundFor (int preset) const noexcept { return slotFor (preset) >= 0; }

    void prepare (double fs) noexcept
    {
        sampleRate = fs > 0 ? fs : 44100.0;
        fadeInLen = std::max (1, (int) (sampleRate * 0.005));
        fadeOutLen = std::max (1, (int) (sampleRate * 0.02));
        gainCoef = 1.0f - std::exp (-1.0f / (float) (0.02 * sampleRate));
        active = queued = -1;
        fadingOut = false;
        playing.store (false);
    }

    void trigger (int preset) noexcept
    {
        if (preset >= 0 && preset < kPresetSlots) pending.store (preset);
    }

    void process (float* const* ch, int numCh, int n, bool on, float gain) noexcept
    {
        const int req = pending.exchange (-1);
        if (req >= 0 && on)
        {
            const int slot = slotFor (req);
            if (slot >= 0)
            {
                if (active >= 0) { queued = slot; fadingOut = true; }
                else start (slot);
            }
        }
        if (! on && active >= 0) { fadingOut = true; queued = -1; }

        for (int i = 0; i < n && active >= 0; ++i)
        {
            const auto& b = buffers[(size_t) active];
            const int len = b.getNumSamples();
            const int idx = (int) pos;
            if (idx + 1 >= len) { finish(); continue; }
            const float frac = (float) (pos - idx);
            const float* s0 = b.getReadPointer (0);
            const float* s1 = b.getReadPointer (1);
            const float l = s0[idx] + (s0[idx + 1] - s0[idx]) * frac;
            const float r = s1[idx] + (s1[idx + 1] - s1[idx]) * frac;

            float env = std::min (1.0f, (float) played / (float) fadeInLen);
            env = std::min (env, (float) (((double) len - pos) / step) / (float) fadeInLen);
            if (fadingOut)
            {
                outEnv -= 1.0f / (float) fadeOutLen;
                if (outEnv <= 0.0f) { finish(); continue; }
            }
            curGain += (gain - curGain) * gainCoef;
            const float v = std::max (0.0f, env) * outEnv * curGain;
            if (numCh > 1) { ch[0][i] += l * v; ch[1][i] += r * v; }
            else ch[0][i] += 0.5f * (l + r) * v;
            pos += step;
            ++played;
        }
        playing.store (active >= 0);
    }

    std::atomic<bool> playing { false };
    std::atomic<int> starts { 0 };

private:
    void start (int slot) noexcept
    {
        active = slot; pos = 0; played = 0; outEnv = 1.0f; fadingOut = false;
        step = rates[(size_t) slot] / sampleRate;
        starts.fetch_add (1);
    }
    void finish() noexcept
    {
        active = -1; fadingOut = false;
        if (queued >= 0) { const int q = queued; queued = -1; start (q); }
    }

    std::array<juce::AudioBuffer<float>, kSlots> buffers;
    std::array<double, kSlots> rates {};
    std::atomic<int> pending { -1 };
    int loaded = 0, embedded = 0, active = -1, queued = -1, fadeInLen = 220, fadeOutLen = 880;
    double sampleRate = 44100, pos = 0, step = 1;
    juce::int64 played = 0;
    float outEnv = 1, curGain = 0, gainCoef = 0.001f;
    bool fadingOut = false;
};
} // namespace mixaura
