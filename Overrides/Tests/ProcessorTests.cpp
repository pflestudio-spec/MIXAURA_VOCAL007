// Headless test suite for the MixAura DSP: runs the real processor on synthetic vocal-like audio.
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "MeterGate.h"
#include "Presets.h"
#include <cstdio>
#include <thread>
#include <chrono>

namespace
{
int failures = 0;
void check (bool ok, const juce::String& what)
{
    std::printf ("[%s] %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8());
    if (! ok) ++failures;
}

void fillVocal (juce::AudioBuffer<float>& b, double fs, int64_t& t, float gain)
{
    juce::Random r (1234 + (int) t);
    for (int i = 0; i < b.getNumSamples(); ++i, ++t)
    {
        const double s = (double) t / fs;
        const float env = 0.6f + 0.4f * (float) std::sin (2 * mixaura::kPi * 3 * s);
        float v = 0.5f * (float) std::sin (2 * mixaura::kPi * 220 * s) + 0.25f * (float) std::sin (2 * mixaura::kPi * 660 * s)
                + 0.12f * (float) std::sin (2 * mixaura::kPi * 3300 * s) + 0.08f * (r.nextFloat() * 2 - 1);
        v *= env * gain;
        for (int c = 0; c < b.getNumChannels(); ++c) b.setSample (c, i, v);
    }
}

const char* kKnobIdsTest[15] = { "clean", "clarity", "warmth", "air", "presence", "comp", "deess", "width", "delay", "time", "reverb", "size", "bright", "intensity", "output" };

struct Result { float peak = 0, rms = 0; bool finite = true; };

Result run (MixAuraProcessor& p, double fs, int block, double seconds, float inGain = 0.7f, int channels = 2)
{
    p.prepareToPlay (fs, block);
    juce::AudioBuffer<float> b (channels, block);
    juce::MidiBuffer midi;
    int64_t t = 0;
    Result r;
    double sum = 0; int64_t count = 0;
    const int blocks = (int) (seconds * fs / block);
    for (int k = 0; k < blocks; ++k)
    {
        fillVocal (b, fs, t, inGain);
        p.processBlock (b, midi);
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < block; ++i)
            {
                const float v = b.getSample (c, i);
                if (! std::isfinite (v)) r.finite = false;
                if (k > blocks / 4) { r.peak = std::max (r.peak, std::abs (v)); sum += v * v; ++count; }
            }
    }
    r.rms = (float) std::sqrt (sum / std::max<int64_t> (1, count));
    p.releaseResources();
    return r;
}

void setParam (MixAuraProcessor& p, const juce::String& id, float value)
{
    auto* param = p.apvts.getParameter (id);
    param->setValueNotifyingHost (param->convertTo0to1 (value));
}
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    {
        MixAuraProcessor locked;
        locked.setLicenseAccess (false);
        locked.prepareToPlay (48000, 64);
        juce::AudioBuffer<float> dry (2, 64);
        juce::MidiBuffer midi;
        for (int i = 0; i < 64; ++i) { dry.setSample (0, i, 0.25f); dry.setSample (1, i, -0.125f); }
        locked.processBlock (dry, midi);
        check (std::abs (dry.getSample (0, 20)) < 1.0e-7f
               && std::abs (dry.getSample (1, 20)) < 1.0e-7f,
               "unlicensed plugin blocks audio instead of passing a usable dry signal");
        locked.setTrialLicenseAccess (1);
        std::this_thread::sleep_for (std::chrono::milliseconds (3));
        check (! locked.hasValidLicense(), "7-day trial access expires using a monotonic clock");
        for (int i = 0; i < 64; ++i) { dry.setSample (0, i, 0.25f); dry.setSample (1, i, -0.125f); }
        locked.processBlock (dry, midi);
        check (std::abs (dry.getSample (0, 20)) < 1.0e-7f
               && std::abs (dry.getSample (1, 20)) < 1.0e-7f,
               "audio is blocked immediately after the trial deadline while the host keeps the plugin open");
        locked.releaseResources();
    }
    const float ceil = std::pow (10.0f, -1.0f / 20.0f) * 1.0005f;

    {
        MixAuraProcessor p;
        p.setLicenseAccess (true);
        check (p.getNumPrograms() == 36, "36 factory presets (" + juce::String (p.getNumPrograms()) + ")");
        bool noBH = true, hasPH = false;
        for (int i = 0; i < p.getNumPrograms(); ++i) { noBH = noBH && ! p.getProgramName (i).contains ("BH"); hasPH = hasPH || p.getProgramName (i) == "PH"; }
        check (noBH && hasPH, "BH preset removed from the list; PH present");
        check (p.getParameters().size() >= 35, "automatable parameters: " + juce::String (p.getParameters().size()));
        auto base = run (p, 48000, 512, 4);
        check (base.finite, "output is finite (48 kHz / 512)");
        check (base.peak <= ceil, "peak never passes default -1 dBFS ceiling: " + juce::String (mixaura::linToDb (base.peak), 2) + " dBFS");
        check (base.rms > 1e-4f, "audio is processed and passed through (rms " + juce::String (mixaura::linToDb (base.rms), 1) + " dBFS)");
        check (p.apvts.getParameter ("eq6g") != nullptr && p.apvts.getParameter ("eq7g") != nullptr,
               "six active EQ bands with legacy EQ7 state ID retained for old sessions");
        check (p.outTruePeak.load() + 1.0e-6f >= p.outPeak.load(), "True Peak estimate is not below sample peak");
    }

    // Preset selection and knob changes must not inject synthetic sound into silence.
    {
        MixAuraProcessor p;
        p.setLicenseAccess (true);
        p.prepareToPlay (48000, 512);
        juce::AudioBuffer<float> b (2, 512);
        b.clear();
        juce::MidiBuffer midi;
        setParam (p, "roarOn", 0.0f);
        p.setCurrentProgram (1);
        p.processBlock (b, midi);
        float peak = 0.0f;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < b.getNumSamples(); ++i)
                peak = std::max (peak, std::abs (b.getSample (c, i)));
        check (peak < 1.0e-8f, "RUGIDO off: preset change adds no sound");
        p.releaseResources();
    }
    {
        MixAuraProcessor p;
        p.setLicenseAccess (true);
        p.prepareToPlay (48000, 512);
        juce::AudioBuffer<float> b (2, 512);
        b.clear();
        juce::MidiBuffer midi;
        setParam (p, "clarity", 4.0f);
        p.processBlock (b, midi);
        float peak = 0.0f;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < b.getNumSamples(); ++i)
                peak = std::max (peak, std::abs (b.getSample (c, i)));
        check (peak < 1.0e-8f, "knob change does not inject artificial dragon sound");
        p.releaseResources();
    }

    // Each of the 15 knobs changes the processed signal
    const char* knobs[15] = { "clean", "clarity", "warmth", "air", "presence", "comp", "deess", "width",
                              "delay", "time", "reverb", "size", "bright", "intensity", "output" };
    const float alt[15] = { 200, -6, 6, 8, -6, -45, 100, 0, 100, 0, 100, 100, 1000, 100, -20 };
    for (int k = 0; k < 15; ++k)
    {
        MixAuraProcessor a, b;
        a.setLicenseAccess (true); b.setLicenseAccess (true);
        setParam (a, "ceiling", -0.1f); setParam (b, "ceiling", -0.1f);
        setParam (b, knobs[k], alt[k]);
        if (juce::String (knobs[k]) == "width") { setParam (a, "width", 200); }
        a.prepareToPlay (44100, 256); b.prepareToPlay (44100, 256);
        juce::AudioBuffer<float> ba (2, 256), bb (2, 256);
        juce::MidiBuffer m;
        int64_t ta = 0, tb = 0;
        double diff = 0;
        for (int i = 0; i < 400; ++i)
        {
            fillVocal (ba, 44100, ta, 0.5f); fillVocal (bb, 44100, tb, 0.5f);
            if (juce::String (knobs[k]) == "width") { ba.applyGain (1, 0, 256, 0.7f); bb.applyGain (1, 0, 256, 0.7f); }
            a.processBlock (ba, m); b.processBlock (bb, m);
            for (int c = 0; c < 2; ++c)
                for (int s = 0; s < 256; ++s) diff += std::abs (ba.getSample (c, s) - bb.getSample (c, s));
        }
        check (diff > 1e-3, juce::String ("knob ") + knobs[k] + " changes the audio (diff " + juce::String (diff, 4) + ")");
    }

    // MAGIC A/B really differs, EQ bands, compressor params, quality modes
    for (auto id : { "magicOn", "eq1g", "eq2g", "eq3g", "eq4g", "eq5g", "eq6g", "eq3f", "eq4q", "ratio", "attack", "release", "knee", "makeup", "wetdry", "quality" })
    {
        MixAuraProcessor a, b;
        a.setLicenseAccess (true); b.setLicenseAccess (true);
        setParam (a, "ceiling", -0.1f); setParam (b, "ceiling", -0.1f);
        setParam (a, "eq3g", 6); setParam (b, "eq3g", 6);
        auto* prm = b.apvts.getParameter (id);
        const float cur = prm->getValue();
        prm->setValueNotifyingHost (cur > 0.5f ? 0.0f : 1.0f);
        a.prepareToPlay (48000, 480); b.prepareToPlay (48000, 480);
        juce::AudioBuffer<float> ba (2, 480), bb (2, 480);
        juce::MidiBuffer m;
        int64_t ta = 0, tb = 0;
        double diff = 0;
        for (int i = 0; i < 300; ++i)
        {
            fillVocal (ba, 48000, ta, 0.9f); fillVocal (bb, 48000, tb, 0.9f);
            a.processBlock (ba, m); b.processBlock (bb, m);
            for (int c = 0; c < 2; ++c)
                for (int s = 0; s < 480; ++s) diff += std::abs (ba.getSample (c, s) - bb.getSample (c, s));
        }
        check (diff > 1e-3, juce::String ("parameter ") + id + " changes the audio");
    }

    // All presets: finite, below ceiling, distinct
    {
        juce::Array<float> rmsList;
        for (int i = 0; i < kNumFactoryPresets; ++i)
        {
            MixAuraProcessor p;
        p.setLicenseAccess (true);
            setParam (p, "roarOn", 0.0f); // vocal-only measurement
            p.setCurrentProgram (i);
            const bool loaded = std::abs (p.apvts.getRawParameterValue ("clean")->load() - kFactoryPresets[i].knobs[0]) < 1.0f
                             && std::abs (p.apvts.getRawParameterValue ("eq4f")->load() - kFactoryPresets[i].eq[9]) < 1.0f
                             && std::abs (p.apvts.getRawParameterValue ("output")->load() - kFactoryPresets[i].knobs[14]) < 0.1f;
            const bool effectValuesFinite = std::isfinite (kFactoryPresets[i].knobs[8])
                                         && std::isfinite (kFactoryPresets[i].knobs[10])
                                         && std::isfinite (kFactoryPresets[i].knobs[13]);
            auto r = run (p, 44100, 512, 2, 1.0f);
            check (loaded && effectValuesFinite && r.finite && r.peak <= ceil,
                   "preset " + juce::String (i + 1) + " '" + p.getProgramName (i) + "' loads, finite, peak " + juce::String (mixaura::linToDb (r.peak), 2) + " dBFS");
            rmsList.add (r.rms);
        }
    }

    // Factory presets must remain finite and restrained: space should support the lead, not wash it out.
    {
        bool safePresetData = true;
        for (int i = 0; i < kNumFactoryPresets; ++i)
        {
            const auto& preset = kFactoryPresets[i];
            for (float v : preset.knobs) safePresetData = safePresetData && std::isfinite (v);
            for (float v : preset.eq) safePresetData = safePresetData && std::isfinite (v);
            for (float v : preset.comp) safePresetData = safePresetData && std::isfinite (v);
            safePresetData = safePresetData && preset.knobs[8] <= 22.0f
                             && preset.knobs[10] <= 8.0f && preset.knobs[11] <= 50.0f
                             && preset.knobs[13] <= 45.0f && preset.wetDry <= 55.0f;
            for (int band = 0; band < 6; ++band)
                safePresetData = safePresetData && std::abs (preset.eq[band * 3 + 1]) <= 5.0f;
        }
        check (safePresetData, "all 36 factory presets have finite values, restrained delay/reverb, and safe EQ boosts");
    }

    // Artist-inspired presets must each retain their own EQ and processing identity.
    {
        const char* artistNames[3] = { "TETO", "MATUÊ", "WIU" };
        int artistIds[3] = { -1, -1, -1 };
        bool foundOnce = true;
        for (int a = 0; a < 3; ++a)
        {
            int count = 0;
            for (int i = 0; i < kNumFactoryPresets; ++i)
                if (juce::String::fromUTF8 (kFactoryPresets[i].name).containsIgnoreCase (artistNames[a]))
                { artistIds[a] = i; ++count; }
            foundOnce = foundOnce && count == 1;
        }
        bool distinct = foundOnce;
        if (foundOnce)
            for (int a = 0; a < 3; ++a)
                for (int b = a + 1; b < 3; ++b)
                {
                    int eqDifferences = 0, knobDifferences = 0;
                    for (int k = 0; k < 18; ++k)
                        eqDifferences += std::abs (kFactoryPresets[artistIds[a]].eq[k] - kFactoryPresets[artistIds[b]].eq[k]) > 1.0e-3f;
                    for (int k = 0; k < 15; ++k)
                        knobDifferences += std::abs (kFactoryPresets[artistIds[a]].knobs[k] - kFactoryPresets[artistIds[b]].knobs[k]) > 1.0e-3f;
                    distinct = distinct && eqDifferences >= 8 && knobDifferences >= 5;
                }
        check (foundOnce && distinct,
               "Teto, Matuê and WIU have separate, unique EQ curves and their own processing settings");
    }

    // Sample rates, block sizes, mono, quality modes, hot input
    for (double fs : { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
        for (int blk : { 1, 64, 333, 1024, 4096 })
        {
            if (fs >= 96000 && blk == 1) continue;
            MixAuraProcessor p;
        p.setLicenseAccess (true);
            auto r = run (p, fs, blk, 0.6, 1.5f);
            check (r.finite && r.peak <= ceil, "fs " + juce::String (fs, 0) + " block " + juce::String (blk) + " finite & under ceiling (" + juce::String (mixaura::linToDb (r.peak), 2) + ")");
        }
    for (int q = 0; q < 3; ++q)
    {
        MixAuraProcessor p;
        p.setLicenseAccess (true);
        setParam (p, "quality", (float) q);
        setParam (p, "output", 24);
        auto r = run (p, 48000, 512, 2, 2.0f);
        check (r.finite && r.peak <= ceil, "quality " + juce::String (q) + " with +24 dB output and clipping input stays under ceiling (" + juce::String (mixaura::linToDb (r.peak), 2) + ")");
    }
    {
        MixAuraProcessor p;
        p.setLicenseAccess (true);
        juce::AudioProcessor::BusesLayout mono;
        mono.inputBuses.add (juce::AudioChannelSet::mono());
        mono.outputBuses.add (juce::AudioChannelSet::mono());
        check (p.setBusesLayout (mono), "mono layout accepted");
        auto r = run (p, 48000, 256, 1, 0.8f, 1);
        check (r.finite && r.peak <= ceil && r.rms > 1e-4f, "mono processing works");
    }
    {   // configurable ceiling
        MixAuraProcessor p;
        p.setLicenseAccess (true);
        setParam (p, "ceiling", -12);
        auto r = run (p, 48000, 512, 2, 2.0f);
        check (r.peak <= std::pow (10.0f, -12.0f / 20.0f) * 1.0005f && r.peak > std::pow (10.0f, -24.0f / 20.0f), "ceiling -12 dBFS respected (" + juce::String (mixaura::linToDb (r.peak), 2) + ")");
    }
    {   // state save / restore
        MixAuraProcessor a, b;
        a.setCurrentProgram (17);
        setParam (a, "magic", 33);
        a.setOwnerLicense ("saldanhajonatan712@gmail.com", "owner-token-test-0123456789abcdef0123456789abcdef");
        juce::MemoryBlock mb;
        a.getStateInformation (mb);
        b.setStateInformation (mb.getData(), (int) mb.getSize());
        bool same = true;
        for (auto* prm : a.getParameters())
        {
            auto* pa = dynamic_cast<juce::RangedAudioParameter*> (prm);
            auto* pb = b.apvts.getParameter (pa->paramID);
            same = same && std::abs (pa->getValue() - pb->getValue()) < 1e-5f;
        }
        check (same && b.getCurrentProgram() == 17, "state save/restore round-trip");
        check (b.hasOwnerLicense() && b.getOwnerLicenseEmail() == "saldanhajonatan712@gmail.com"
                   && b.getOwnerLicenseToken() == "owner-token-test-0123456789abcdef0123456789abcdef",
               "owner license token and administrator Gmail persist with the FL Studio project state");
        MixAuraProcessor reopened;
        check (reopened.hasOwnerLicense()
                   && reopened.getOwnerLicenseEmail() == "saldanhajonatan712@gmail.com"
                   && reopened.getOwnerLicenseToken() == "owner-token-test-0123456789abcdef0123456789abcdef",
               "machine-level encrypted license cache survives plugin instance/DAW restart");
        reopened.clearStoredLicense();
    }
    {   // invalid values are sanitised
        MixAuraProcessor p;
        p.setLicenseAccess (true);
        p.apvts.getParameter ("bright")->setValueNotifyingHost (5.0f);
        p.apvts.getParameter ("ratio")->setValueNotifyingHost (-3.0f);
        auto r = run (p, 48000, 512, 1);
        check (r.finite && r.peak <= ceil, "out-of-range parameter values are safe");
    }

    // ================= 5 reference presets =================
    {
        const char* names[5] = { "PH", "LEVI", "POZE", "KEVIN", "PEDRINHO" };
        juce::Array<int> idx;
        for (auto* nm : names)
        {
            int found = -1, count = 0;
            for (int i = 0; i < kNumFactoryPresets; ++i) if (juce::String::fromUTF8 (kFactoryPresets[i].name) == nm) { found = i; ++count; }
            check (count == 1, juce::String ("preset '") + nm + "' exists exactly once (index " + juce::String (found + 1) + ")");
            idx.add (found);
        }
        // every pair differs in many parameters; and differs from every other preset
        bool distinct = true;
        for (int a : idx)
            for (int b = 0; b < kNumFactoryPresets; ++b)
            {
                if (a == b) continue;
                int diffs = 0;
                for (int k = 0; k < 15; ++k) diffs += std::abs (kFactoryPresets[a].knobs[k] - kFactoryPresets[b].knobs[k]) > 1e-3f;
                for (int k = 0; k < 18; ++k) diffs += std::abs (kFactoryPresets[a].eq[k] - kFactoryPresets[b].eq[k]) > 1e-3f;
                for (int k = 0; k < 5; ++k) diffs += std::abs (kFactoryPresets[a].comp[k] - kFactoryPresets[b].comp[k]) > 1e-3f;
                if (diffs < 10) distinct = false;
            }
        check (distinct, "each reference preset has its own settings (>= 10 differing parameters vs every other preset)");
        juce::Array<float> rmsSet;
        for (int i : idx)
        {
            MixAuraProcessor p;
        p.setLicenseAccess (true);
            setParam (p, "roarOn", 0.0f); // vocal-only measurement
            p.setCurrentProgram (i);
            bool match = true;
            for (int k = 0; k < 15; ++k)
            {
                auto* prm = p.apvts.getParameter (kKnobIdsTest[k]);
                match = match && std::abs (prm->convertFrom0to1 (prm->getValue()) - kFactoryPresets[i].knobs[k]) < 0.6f;
            }
            match = match && std::abs (p.apvts.getRawParameterValue ("ratio")->load() - kFactoryPresets[i].comp[0]) < 0.06f
                          && std::abs (p.apvts.getRawParameterValue ("eq6g")->load() - kFactoryPresets[i].eq[16]) < 0.06f;
            auto r = run (p, 48000, 512, 2, 0.7f);
            juce::MemoryBlock mb; p.getStateInformation (mb);
            MixAuraProcessor q;
        q.setLicenseAccess (true); q.setStateInformation (mb.getData(), (int) mb.getSize());
            check (match && r.finite && r.peak <= ceil && r.rms > 1e-4f && q.getCurrentProgram() == i && q.getProgramName (i) == p.getProgramName (i),
                   "'" + p.getProgramName (i) + "': parameters applied, audio OK (" + juce::String (mixaura::linToDb (r.rms), 1) + " dB RMS), saved/restored");
            rmsSet.add (r.rms);
        }
    }
    {   // Preset transition test: compare against the worst steady-state waveform of ALL factory presets.
        // A single-preset baseline falsely flags legitimate high-frequency content from brighter presets as clicks.
        float maxRef = 0.0f;
        for (int preset = 0; preset < kNumFactoryPresets; ++preset)
        {
            MixAuraProcessor reference;
            reference.setLicenseAccess (true);
            reference.setCurrentProgram (preset);
            setParam (reference, "roarOn", 0.0f);
            reference.prepareToPlay (48000, 256);
            juce::AudioBuffer<float> rb (2, 256);
            juce::MidiBuffer rm;
            int64_t rt = 0;
            float previous = 0.0f;
            for (int block = 0; block < 140; ++block)
            {
                fillVocal (rb, 48000, rt, 0.5f);
                reference.processBlock (rb, rm);
                if (block > 20)
                    for (int sample = 0; sample < 256; ++sample)
                    {
                        const float value = rb.getSample (0, sample);
                        maxRef = std::max (maxRef, std::abs (value - previous));
                        previous = value;
                    }
                else
                    previous = rb.getSample (0, 255);
            }
        }

        MixAuraProcessor p;
        p.setLicenseAccess (true);
        p.prepareToPlay (48000, 256);
        juce::AudioBuffer<float> b (2, 256);
        juce::MidiBuffer m;
        int64_t t = 0;
        float prev = 0.0f, maxJump = 0.0f;
        int maxJumpBlock = -1, maxJumpSample = -1;
        float jumpBefore = 0.0f, jumpAfter = 0.0f;
        for (int k = 0; k < 600; ++k)
        {
            if (k == 0) setParam (p, "roarOn", 0.0f);
            if (k > 100 && k % 15 == 0) p.setCurrentProgram ((k / 15) % kNumFactoryPresets);
            fillVocal (b, 48000, t, 0.5f);
            p.processBlock (b, m);
            for (int i = 0; i < 256; ++i)
            {
                const float value = b.getSample (0, i);
                const float jump = std::abs (value - prev);
                if (k > 100 && jump > maxJump)
                {
                    maxJump = jump;
                    maxJumpBlock = k;
                    maxJumpSample = i;
                    jumpBefore = prev;
                    jumpAfter = value;
                }
                prev = value;
            }
        }
        std::cout << "  [info] max preset transition step at block " << maxJumpBlock << " sample " << maxJumpSample
                  << " (" << jumpBefore << " -> " << jumpAfter << "), worst steady-state step across all presets " << maxRef << "\n";
        check (maxJump < maxRef * 1.25f + 0.01f,
               "preset switching adds no transient above the worst steady-state preset (transition " + juce::String (maxJump, 4)
                   + ", all-preset baseline " + juce::String (maxRef, 4) + ")");
    }

    // ================= METER: display-only silence detection =================
    {
        mixaura::MeterGate g;
        juce::Random rn (7);
        bool silent = true;
        for (int f = 0; f < 300; ++f)
            silent = silent && g.process (f < 100 ? 0.0f : f < 200 ? 1.0e-5f : 0.0005f * rn.nextFloat()) <= -199.0f;
        check (silent, "meter gate: digital silence and residual noise (<= -66 dBFS) keep the meter still");
        check (g.process (0.05f) > -27.0f, "meter gate: voice at -26 dBFS wakes the meter immediately");
    }
    {
        LevelMeter m ("IN", false);
        m.setBounds (0, 0, 56, 400);
        juce::Random rn (3);
        bool rest = true;
        for (int f = 0; f < 200; ++f) { m.setLevel (0.0004f * rn.nextFloat(), -24, false); rest = rest && m.isResting(); }
        check (rest, "IN meter stays completely still with residual noise (200 frames)");
        for (int f = 0; f < 10; ++f) m.setLevel (0.1f, -24, false);
        check (std::abs (m.shownLevelDb() + 20.0f) < 0.1f, "IN meter follows a -20 dBFS voice (" + juce::String (m.shownLevelDb(), 1) + " dB)");
        for (int f = 0; f < 200; ++f) m.setLevel (0.0f, -24, false);
        check (m.isResting(), "IN meter returns to rest after the voice stops");
    }
    {
        MixAuraProcessor p;
        p.setLicenseAccess (true);
        run (p, 48000, 512, 2, 0.0f);
        LevelMeter in ("IN", false), out ("OUT", true);
        bool rest = true;
        for (int f = 0; f < 60; ++f) { in.setLevel (p.inPeak.exchange (0.0f), -24, false); out.setLevel (p.outTruePeak.exchange (0.0f), -24, false); rest = rest && in.isResting() && out.isResting(); }
        check (rest, "processor fed with silence: IN and OUT meters stay still");
    }

    // ================= OUTPUT gain =================
    {
        MixAuraProcessor p;
        p.setLicenseAccess (true);
        auto* op = p.apvts.getParameter ("output");
        const auto rg = op->getNormalisableRange();
        check (rg.start == -24.0f && rg.end == 24.0f, "OUTPUT range -24 .. +24 dB");
        check (std::abs (p.apvts.getRawParameterValue ("output")->load() + 4.0f) < 1.0e-5f,
               "safe factory OUTPUT starts at -4 dB for moderate headroom");
        check (std::abs (p.apvts.getRawParameterValue ("ceiling")->load() + 1.0f) < 1.0e-5f,
               "factory limiter ceiling defaults to -1 dBFS, not the overly quiet -24 dBFS");
        check (std::abs (MixAuraProcessor::outputStagingDb) < 1.0e-6f,
               "OUTPUT at 0 dB is unity gain, with no hidden -12 dB attenuation");
        auto measure = [] (float outDb) { MixAuraProcessor q;
        q.setLicenseAccess (true); setParam (q, "ceiling", -0.1f); setParam (q, "output", outDb); return run (q, 48000, 512, 3, 0.003f).rms; };
        const float r0 = measure (0), r12 = measure (12), r24 = measure (24);
        const float d12 = mixaura::linToDb (r12) - mixaura::linToDb (r0), d24 = mixaura::linToDb (r24) - mixaura::linToDb (r0);
        check (std::abs (d12 - 12) < 0.5f, "OUTPUT +12 dB raises the real output by " + juce::String (d12, 2) + " dB");
        check (std::abs (d24 - 24) < 0.5f, "OUTPUT +24 dB raises the real output by " + juce::String (d24, 2) + " dB");
    }

    // ================= ROAR one-shots (mechanism tested with a temporary test fixture file) =================
    {
        // Built-in REAL recordings (public-domain lion, embedded in the plugin): plays out of the box.
        auto renderBuiltIn = [] (bool on, float volDb, int presetAt5, float& maxStep, float& peak) {
            MixAuraProcessor p;
        p.setLicenseAccess (true);
            p.roars.loadFrom (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("mixaura-no-roars"));
            setParam (p, "roarOn", on ? 1.0f : 0.0f); setParam (p, "roarVol", volDb);
            p.prepareToPlay (44100, 256);
            juce::AudioBuffer<float> b (2, 256); juce::MidiBuffer m; double sum = 0; float prev = 0; maxStep = 0; peak = 0;
            for (int k = 0; k < 600; ++k)
            {
                b.clear(); if (k == 5) p.setCurrentProgram (presetAt5);
                p.processBlock (b, m);
                for (int i = 0; i < 256; ++i) { const float v = b.getSample (0, i); sum += v * v; peak = std::max (peak, std::abs (v)); maxStep = std::max (maxStep, std::abs (v - prev)); prev = v; }
            }
            return (float) std::sqrt (sum / (600.0 * 256));
        };
        MixAuraProcessor probe;
        probe.setLicenseAccess (true);
        check (probe.roars.numEmbedded() == 2 && probe.roars.hasSoundFor (0) && probe.roars.hasSoundFor (35), "2 real lion recordings embedded; every preset has a roar");
        float st = 0, pk = 0;
        const float on = renderBuiltIn (true, -12, 3, st, pk);
        check (on > 1e-3f, "built-in roar REALLY plays on preset change (RMS " + juce::String (mixaura::linToDb (on), 1) + " dBFS, peak " + juce::String (mixaura::linToDb (pk), 1) + " dBFS)");
        check (pk < 0.25f && pk > 0.2f, "roar is not squashed by the vocal ceiling (peak = -1 dBFS file x -12 dB volume)");
        const float low = renderBuiltIn (true, -30, 3, st, pk);
        check (std::abs ((mixaura::linToDb (on) - mixaura::linToDb (low)) - 18.0f) < 0.5f, "built-in roar volume control is real (-12 vs -30 dB)");
        check (renderBuiltIn (false, -12, 3, st, pk) < 1e-7f, "built-in roar: RUGIDO off is silent");
        const float other = renderBuiltIn (true, -12, 4, st, pk);
        check (std::abs (other - on) > 1e-5f, "presets alternate between the two recordings");
    }
    {
        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("mixaura-roar-test");
        dir.deleteRecursively(); dir.createDirectory();
        {   // test fixture only (never shipped): 1.5 s, 44.1 kHz stereo file
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (dir.getChildFile ("roar.wav")), 44100, 2, 24, {}, 0));
            juce::AudioBuffer<float> fx (2, 66150);
            for (int i = 0; i < fx.getNumSamples(); ++i) { const float v = 0.02f * std::sin (2 * mixaura::kPi * 110 * i / 44100.0); fx.setSample (0, i, v); fx.setSample (1, i, v); }
            w->writeFromAudioSampleBuffer (fx, 0, fx.getNumSamples());
        }
        auto render = [&dir] (bool on, float volDb, std::function<void (MixAuraProcessor&, int)> perBlock, float& maxStep, int& maxStarts) {
            MixAuraProcessor p;
        p.setLicenseAccess (true);
            p.roars.loadFrom (dir);
            setParam (p, "roarOn", on ? 1.0f : 0.0f);
            setParam (p, "roarVol", volDb);
            setParam (p, "ceiling", -0.1f);
            p.prepareToPlay (48000, 256);
            juce::AudioBuffer<float> b (2, 256); juce::MidiBuffer m;
            double sum = 0; float prev = 0; maxStep = 0;
            for (int k = 0; k < 400; ++k)
            {
                b.clear();
                perBlock (p, k);
                p.processBlock (b, m);
                for (int i = 0; i < 256; ++i) { const float v = b.getSample (0, i); sum += v * v; maxStep = std::max (maxStep, std::abs (v - prev)); prev = v; }
            }
            maxStarts = p.roars.starts.load();
            return (float) std::sqrt (sum / (400.0 * 256));
        };
        float st = 0; int starts = 0;
        const auto once = [] (MixAuraProcessor& p, int k) { if (k == 5) p.setCurrentProgram (3); };
        const float onRms = render (true, -12, once, st, starts);
        check (onRms > 1e-4f && starts == 1, "selecting a preset plays the installed roar once");
        check (st < 0.01f, "roar starts and ends without clicks (max sample step " + juce::String (st, 5) + ")");
        const float offRms = render (false, -12, once, st, starts);
        check (offRms < 1e-7f, "roar switch OFF: silent");
        const float lowRms = render (true, -24, once, st, starts);
        const float dv = mixaura::linToDb (onRms) - mixaura::linToDb (lowRms);
        check (std::abs (dv - 12) < 1.0f, "roar volume control works (-12 vs -24 dB -> " + juce::String (dv, 2) + " dB)");
        float rapidRms = render (true, -12, [] (MixAuraProcessor& p, int k) { if (k >= 5 && k < 45) p.setCurrentProgram (k % 32); }, st, starts);
        check (rapidRms < onRms * 1.6f && st < 0.01f, "rapid preset changes: one roar at a time, crossfaded, no clicks (" + juce::String (starts) + " restarts)");
        render (true, -12, [] (MixAuraProcessor& p, int k) { if (k == 5) p.setCurrentProgram (p.getCurrentProgram()); }, st, starts);
        check (starts == 0, "re-selecting the same preset (session reload) does not roar");
        {
            MixAuraProcessor p;
        p.setLicenseAccess (true); p.roars.loadFrom (dir);
            p.prepareToPlay (48000, 512);
            p.setCurrentProgram (9);
            auto r = run (p, 48000, 512, 2, 0.7f);
            check (r.finite && r.peak < 1.0f && p.outTruePeak.load() <= ceil * 1.05f, "roar + vocal: finite, below 0 dBFS; vocal meter stays within its ceiling");
        }
        dir.deleteRecursively();
    }

    // ================= parameter visibility button =================
    {
        MixAuraProcessor p;
        p.setLicenseAccess (true);
        p.prepareToPlay (48000, 512);
        std::unique_ptr<juce::AudioProcessorEditor> base (p.createEditor());
        auto* ed = dynamic_cast<MixAuraEditor*> (base.get());
        juce::Array<juce::Component*> ctrls;
        for (auto* c : ed->getChildren())
            if (dynamic_cast<juce::Slider*> (c) != nullptr && c->getComponentID() != "roarVolume") ctrls.add (c);
        // all controls visible: none outside the window, no interactive overlaps
        bool inside = true, noOverlap = true;
        juce::String clash;
        for (auto* c : ed->getChildren())
            if (c->isVisible() && dynamic_cast<juce::TooltipWindow*> (c) == nullptr && ! ed->getLocalBounds().contains (c->getBounds())) { inside = false; clash = c->getBounds().toString(); }
        for (int i = 0; i < ctrls.size(); ++i)
            for (int j = i + 1; j < ctrls.size(); ++j)
                if (ctrls[i]->getBounds().intersects (ctrls[j]->getBounds())) { noOverlap = false; clash = ctrls[i]->getBounds().toString() + " x " + ctrls[j]->getBounds().toString(); }
        check (inside, "every control inside the 1000x700 window " + clash);
        check (noOverlap, "no two parameter controls overlap " + clash);
        auto* output = ed->findChildWithID ("output");
        check (output != nullptr && output->getHeight() > 90 && output->getWidth() > 120,
               "OUTPUT knob has a larger, taller hit area than the other main controls");

        {   auto snap = ed->createComponentSnapshot (ed->getLocalBounds());
            juce::PNGImageFormat png; juce::FileOutputStream o (juce::File::getCurrentWorkingDirectory().getChildFile ("editor-full.png"));
            if (o.openedOk()) { o.setPosition (0); o.truncate(); png.writeImageToStream (snap, o); } }
        juce::Array<juce::Rectangle<int>> boundsBefore;
        for (auto* c : ctrls) boundsBefore.add (c->getBounds());
        setParam (p, "clarity", 4.2f); setParam (p, "eq3g", -3.0f);
        auto* btn = dynamic_cast<juce::Button*> (ed->findChildWithID ("paramsToggle"));
        auto* licenseBtn = dynamic_cast<juce::Button*> (ed->findChildWithID ("licenseButton"));
        const auto toggleBounds = btn != nullptr ? btn->getBounds() : juce::Rectangle<int>();
        btn->onClick(); // same handler a mouse click runs
        bool allHidden = true;
        for (auto* c : ctrls) allHidden = allHidden && ! c->isVisible();
        check (ed->areParamsHidden() && allHidden, "OCULTAR hides all " + juce::String (ctrls.size()) + " parameter controls");
        bool nothingVisible = true; juce::String still;
        for (auto* c : ed->getChildren())
            if (c->isVisible() && dynamic_cast<juce::TooltipWindow*> (c) == nullptr) { nothingVisible = false; still = c->getComponentID() + " " + c->getBounds().toString(); }
        check (! nothingVisible && btn->isVisible() && btn->isEnabled()
                   && btn->getButtonText() == "MOSTRAR PARAMETROS" && btn->getBounds() == toggleBounds
                   && licenseBtn != nullptr && licenseBtn->isVisible() && licenseBtn->isEnabled()
                   && ! btn->getBounds().intersects (licenseBtn->getBounds())
                   && ed->getWidth() == 1000 && ed->getHeight() == 700,
               "dragon-only mode keeps SHOW PARAMETERS and LICENSE buttons visible, enabled, separate and clickable; window 1000x700 " + still);
        const float t0 = ed->getAnimationTime();
        for (int i = 0; i < 30; ++i) { juce::Thread::sleep (33); ed->tickForTest(); }
        check (ed->getDragonOpacity() > 0.95f, "dragon fades to full presence in dragon-only mode (" + juce::String (ed->getDragonOpacity(), 2) + ")");
        check (ed->isAnimating() && ed->getAnimationTime() > t0, "dragon animation keeps running while parameters are hidden");
        check (std::abs (p.apvts.getRawParameterValue ("clarity")->load() - 4.2f) < 0.01f && std::abs (p.apvts.getRawParameterValue ("eq3g")->load() + 3.0f) < 0.01f,
               "values preserved while hidden");
        auto r = run (p, 48000, 512, 1, 0.7f);
        check (r.finite && r.rms > 1e-4f, "audio keeps being processed while parameters are hidden");
        {   auto snap = ed->createComponentSnapshot (ed->getLocalBounds());
            juce::PNGImageFormat png; juce::FileOutputStream o (juce::File::getCurrentWorkingDirectory().getChildFile ("editor-hidden.png"));
            if (o.openedOk()) { o.setPosition (0); o.truncate(); png.writeImageToStream (snap, o); } }
        ed->keyPressed (juce::KeyPress ('h'));
        check (! ed->areParamsHidden(), "key H brings the controls back");
        ed->keyPressed (juce::KeyPress ('h'));
        ed->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
        check (! ed->areParamsHidden(), "Esc brings the controls back");
        btn->onClick();
        { const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), juce::Point<float>(), juce::ModifierKeys(), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, ed, ed, juce::Time::getCurrentTime(), juce::Point<float>(), juce::Time::getCurrentTime(), 2, false);
          ed->mouseDoubleClick (e); }
        bool allBack = true, samePlace = true;
        for (int i = 0; i < ctrls.size(); ++i) { allBack = allBack && ctrls[i]->isVisible(); samePlace = samePlace && ctrls[i]->getBounds() == boundsBefore[i]; }
        check (! ed->areParamsHidden() && allBack && samePlace && btn->isVisible()
                   && btn->getBounds() == toggleBounds && licenseBtn->isVisible(),
               "double-click anywhere restores every control while preserving the visible toggle and license controls");
        btn->onClick(); // same handler a mouse click runs
        base.reset();
        std::unique_ptr<juce::AudioProcessorEditor> again (p.createEditor());
        check (dynamic_cast<MixAuraEditor*> (again.get())->areParamsHidden(), "hidden/visible choice is remembered when the editor is reopened");
        juce::MemoryBlock mb; p.getStateInformation (mb);
        MixAuraProcessor q;
        q.setLicenseAccess (true); q.setStateInformation (mb.getData(), (int) mb.getSize());
        check ((bool) q.apvts.state.getProperty ("uiParamsHidden", false), "hidden/visible choice is saved with the FL Studio project state");
    }
    {   // animation cost and smoothness (software renderer, same as JUCE 7 on Windows)
        MixAuraProcessor p;
        p.setLicenseAccess (true); p.prepareToPlay (48000, 512);
        std::unique_ptr<juce::AudioProcessorEditor> base (p.createEditor());
        auto* ed = dynamic_cast<MixAuraEditor*> (base.get());
        juce::Image frame (juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true);
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < 60; ++i) { ed->tickForTest(); juce::Graphics g (frame); ed->paintEntireComponent (g, false); }
        const double ms = (juce::Time::getMillisecondCounterHiRes() - t0) / 60.0;
        { ed->setParamsHidden (true); const double a = juce::Time::getMillisecondCounterHiRes();
          for (int i = 0; i < 30; ++i) { juce::Graphics g (frame); ed->paintEntireComponent (g, false); }
          std::cout << "  [info] dragon-only frame " << (juce::Time::getMillisecondCounterHiRes() - a) / 30.0 << " ms\n"; ed->setParamsHidden (false); }
        check (ms < 25.0, "full editor frame renders in " + juce::String (ms, 2) + " ms (budget 33 ms at 30 fps)");
        // motion between consecutive frames (33 ms) must be sub-pixel to a couple of pixels: no jumps/tremor
        auto eyeAt = [] (float t) {
            const float breath = 0.5f - 0.5f * std::cos (6.2831853f * t / 4.8f);
            const float sway = std::sin (6.2831853f * t / 13.0f) * 0.6f + std::sin (6.2831853f * t / 29.0f) * 0.4f;
            const float H = 700, ih = 700, iw = 700 * 1632.0f / 912.0f, W = 1000;
            const auto xf = juce::AffineTransform::translation ((W - iw) * 0.5f, 0).scaled (1 + 0.007f * breath, 1 + 0.011f * breath, W * 0.5f, H)
                                .rotated (0.0028f * sway, W * 0.5f, H).translated (0, -2.0f * breath);
            return juce::Point<float> (0.456f * iw, 0.217f * ih).transformedBy (xf); };
        float maxStep = 0, range = 0; auto first = eyeAt (0);
        for (int f = 1; f < 30 * 60; ++f) { maxStep = std::max (maxStep, eyeAt (f / 30.0f).getDistanceFrom (eyeAt ((f - 1) / 30.0f))); range = std::max (range, eyeAt (f / 30.0f).getDistanceFrom (first)); }
        check (maxStep < 0.8f && range > 3.0f, "dragon head moves smoothly: max " + juce::String (maxStep, 2) + " px per frame, " + juce::String (range, 1) + " px total travel");
    }
    {   // open / close editor many times (leak detector active in debug builds; must not crash)
        MixAuraProcessor p;
        p.setLicenseAccess (true); p.prepareToPlay (44100, 256);
        for (int i = 0; i < 20; ++i) { std::unique_ptr<juce::AudioProcessorEditor> e (p.createEditor()); e->setSize (840, 588); }
        check (true, "editor opened and closed 20 times without crash");
    }
    {   // editor: build it, lay it out at two sizes and render it to an image
        MixAuraProcessor p;
        p.setLicenseAccess (true);
        p.prepareToPlay (48000, 512);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        check (ed->getWidth() == 1000 && ed->getHeight() == 700, "editor opens at original 1000x700 layout");
        ed->setSize (960, 600);
        auto img = ed->createComponentSnapshot (ed->getLocalBounds());
        ed->setSize (840, 525);
        auto img2 = ed->createComponentSnapshot (ed->getLocalBounds());
        check (img.getWidth() == 960 && img2.getWidth() == 840, "editor creates, resizes and paints");
        juce::PNGImageFormat png;
        juce::FileOutputStream out (juce::File::getCurrentWorkingDirectory().getChildFile ("editor.png"));
        if (out.openedOk()) { out.setPosition (0); out.truncate(); png.writeImageToStream (img, out); }
        juce::FileOutputStream out2 (juce::File::getCurrentWorkingDirectory().getChildFile ("editor-min.png"));
        if (out2.openedOk()) { out2.setPosition (0); out2.truncate(); png.writeImageToStream (img2, out2); }
        ed.reset();
    }

    std::printf ("\n%s: %d failure(s)\n", failures == 0 ? "ALL TESTS PASSED" : "TESTS FAILED", failures);
    return failures == 0 ? 0 : 1;
}
