#include "PluginProcessor.h"
#include "BinaryData.h"
#include "PluginEditor.h"
#include "Presets.h"
#include <cstring>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <wincrypt.h>
 #pragma comment(lib, "Crypt32.lib")
#endif

using namespace mixaura;

namespace
{
const char* kKnobIds[15] = { "clean", "clarity", "warmth", "air", "presence", "comp", "deess", "width",
                             "delay", "time", "reverb", "size", "bright", "intensity", "output" };
const float kAdaptFreqs[6] = { 80, 250, 800, 2500, 5000, 11000 };
const float kMagicCurve[6] = { -0.5f, -1.5f, -0.5f, 1.5f, 2.0f, 2.0f };
const float kEqRanges[6][2] = { { 60, 150 }, { 150, 500 }, { 400, 1600 }, { 1200, 4000 }, { 3000, 8000 }, { 7000, 12000 } };
const float kDivisionBeats[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
const char* kEqFIds[6] = { "eq1f", "eq2f", "eq3f", "eq4f", "eq5f", "eq6f" };
const char* kEqGIds[6] = { "eq1g", "eq2g", "eq3g", "eq4g", "eq5g", "eq6g" };
const char* kEqQIds[6] = { "eq1q", "eq2q", "eq3q", "eq4q", "eq5q", "eq6q" };

void publishPeak (std::atomic<float>& target, float peak) noexcept
{
    float previous = target.load (std::memory_order_relaxed);
    while (previous < peak && ! target.compare_exchange_weak (previous, peak, std::memory_order_release, std::memory_order_relaxed)) {}
}

juce::File storedLicenseFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("MixAura").getChildFile ("VocalPremium").getChildFile ("license.dat");
}

bool writeProtectedLicense (const juce::String& email, const juce::String& token)
{
    const auto file = storedLicenseFile();
    if (! file.getParentDirectory().createDirectory()) return false;
    const auto plain = (email.trim().toLowerCase() + "\n" + token.trim()).toUTF8();
#if JUCE_WINDOWS
    DATA_BLOB input { (DWORD) std::strlen (plain.getAddress()), (BYTE*) plain.getAddress() };
    DATA_BLOB output {};
    if (! CryptProtectData (&input, L"MixAura Vocal Premium", nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &output)) return false;
    const bool ok = file.replaceWithData (output.pbData, output.cbData);
    LocalFree (output.pbData);
    return ok;
#else
    return file.replaceWithData (plain.getAddress(), (size_t) std::strlen (plain.getAddress()));
#endif
}

bool readProtectedLicense (juce::String& email, juce::String& token)
{
    const auto file = storedLicenseFile();
    if (! file.existsAsFile() || file.getSize() <= 0 || file.getSize() > 16384) return false;
    juce::MemoryBlock bytes;
    if (! file.loadFileAsData (bytes)) return false;
    juce::String plain;
#if JUCE_WINDOWS
    DATA_BLOB input { (DWORD) bytes.getSize(), (BYTE*) bytes.getData() };
    DATA_BLOB output {};
    if (! CryptUnprotectData (&input, nullptr, nullptr, nullptr, nullptr,
                              CRYPTPROTECT_UI_FORBIDDEN, &output)) return false;
    plain = juce::String::fromUTF8 ((const char*) output.pbData, (int) output.cbData);
    LocalFree (output.pbData);
#else
    plain = juce::String::fromUTF8 ((const char*) bytes.getData(), (int) bytes.getSize());
#endif
    const int separator = plain.indexOfChar ('\n');
    if (separator <= 0 || separator >= plain.length() - 1) return false;
    email = plain.substring (0, separator).trim().toLowerCase();
    token = plain.substring (separator + 1).trim();
    return juce::URL::isProbablyAnEmailAddress (email) && token.length() >= 32;
}

juce::String hzText (float v, int) { return v >= 1000 ? juce::String (v / 1000.0f, 1) + " kHz" : juce::String ((int) std::round (v)) + " Hz"; }
juce::String dbText (float v, int) { return (v > 0 ? "+" : "") + juce::String (v, 1) + " dB"; }
juce::String pctText (float v, int) { return juce::String ((int) std::round (v)) + "%"; }
juce::String msText (float v, int) { return juce::String (v, 1) + " ms"; }

using Attr = juce::AudioParameterFloatAttributes;

std::unique_ptr<juce::AudioParameterFloat> fparam (const juce::String& id, const juce::String& name, float lo, float hi, float step,
                                                   float def, std::function<juce::String (float, int)> fmt, float skewCentre = 0)
{
    juce::NormalisableRange<float> range (lo, hi, step);
    if (skewCentre > 0) range.setSkewForCentre (skewCentre);
    return std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, range, def, Attr().withStringFromValueFunction (std::move (fmt)));
}
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout MixAuraProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    l.add (fparam ("clean", "Clean (HPF)", 20, 200, 1, 80, hzText));
    l.add (fparam ("clarity", "Clarity", -6, 6, 0.1f, 1.5f, dbText));
    l.add (fparam ("warmth", "Warmth", -6, 6, 0.1f, 1.0f, dbText));
    l.add (fparam ("air", "Air", -6, 8, 0.1f, 2.0f, dbText));
    l.add (fparam ("presence", "Presence", -6, 6, 0.1f, 1.5f, dbText));
    l.add (fparam ("comp", "Comp Threshold", -50, 0, 0.5f, -18, dbText));
    l.add (fparam ("deess", "De-Ess", 0, 100, 1, 40, pctText));
    l.add (fparam ("width", "Width", 0, 200, 1, 110, pctText));
    l.add (fparam ("delay", "Delay", 0, 100, 1, 15, pctText));
    l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "time", 1 }, "Delay Time", juce::StringArray { "1/16", "1/8", "1/8 D", "1/4" }, 2));
    l.add (fparam ("reverb", "Reverb", 0, 100, 1, 18, pctText));
    l.add (fparam ("size", "Size", 0, 100, 1, 45, pctText));
    l.add (fparam ("bright", "Bright", 1000, 16000, 10, 7000, hzText, 5000));
    l.add (fparam ("intensity", "Intensity", 0, 100, 1, 40, pctText));
    l.add (fparam ("output", "Output", -24, 24, 0.1f, -4.0f, dbText));

    const float defF[6] = { 90, 280, 800, 2500, 5000, 11000 }, defG[6] = { -2, -1.5f, 0, 1, 1, 1.5f }, defQ[6] = { 0.8f, 1.2f, 1, 1.1f, 1, 0.8f };
    for (int i = 0; i < 6; ++i)
    {
        const auto n = juce::String (i + 1);
        l.add (fparam ("eq" + n + "f", "EQ " + n + " Freq", kEqRanges[i][0], kEqRanges[i][1], 1, defF[i], hzText, std::sqrt (kEqRanges[i][0] * kEqRanges[i][1])));
        l.add (fparam ("eq" + n + "g", "EQ " + n + " Gain", -9, 9, 0.1f, defG[i], dbText));
        l.add (fparam ("eq" + n + "q", "EQ " + n + " Q", 0.3f, 8, 0.01f, defQ[i], [] (float v, int) { return juce::String (v, 2); }, 1.5f));
    }
    // Retain legacy EQ7 host parameter IDs for old FL Studio projects; EQ7 is intentionally not active or displayed.
    l.add (fparam ("eq7f", "Legacy EQ 7 Freq", 10000, 18000, 1, 15000, hzText, 14000));
    l.add (fparam ("eq7g", "Legacy EQ 7 Gain", -9, 9, 0.1f, 0, dbText));
    l.add (fparam ("eq7q", "Legacy EQ 7 Q", 0.3f, 8, 0.01f, 1.2f, [] (float v, int) { return juce::String (v, 2); }, 1.5f));

    l.add (fparam ("ratio", "Comp Ratio", 1, 20, 0.1f, 4, [] (float v, int) { return juce::String (v, 1) + ":1"; }, 4));
    l.add (fparam ("attack", "Comp Attack", 0.5f, 100, 0.1f, 8, msText, 10));
    l.add (fparam ("release", "Comp Release", 20, 1000, 1, 120, msText, 150));
    l.add (fparam ("knee", "Comp Knee", 0, 30, 0.1f, 6, dbText));
    l.add (fparam ("makeup", "Comp Makeup", 0, 18, 0.1f, 4, dbText));
    l.add (fparam ("wetdry", "FX Wet/Dry", 0, 100, 1, 50, pctText));
    l.add (fparam ("bpm", "Manual BPM", 60, 200, 1, 140, [] (float v, int) { return juce::String ((int) std::round (v)) + " BPM"; }));
    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "sync", 1 }, "Sync to Host BPM", true));
    l.add (fparam ("magic", "Magic", 0, 100, 1, 87, pctText));
    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "magicOn", 1 }, "Magic A/B", true));
    l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "quality", 1 }, "Quality", juce::StringArray { "Eco", "Normal", "Alta" }, 1));
    // Dragon roar one-shots (real recordings loaded from disk, see RoarPlayer). Independent of the vocal chain.
    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "roarOn", 1 }, "Roar On", true));
    l.add (fparam ("roarVol", "Roar Volume", -40, 0, 0.1f, -12, dbText));
    l.add (fparam ("ceiling", "Output Ceiling", -36, -0.1f, 0.1f, -1.0f, [] (float v, int) { return juce::String (v, 1) + " dBFS"; }));
    return l;
}

MixAuraProcessor::MixAuraProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "MixAuraState", createLayout())
{
#if defined(MIXAURA_TEST_LICENSE_BYPASS)
    // The headless DSP suite exercises audio independently of the online licensing service.
    setLicenseAccess (true);
#endif
    // Embedded real lion recordings (public domain, see Resources/roars/LICENCA-ROARS.txt): play out of the box.
    roars.loadEmbedded (0, BinaryData::roar_a_wav, BinaryData::roar_a_wavSize);
    roars.loadEmbedded (1, BinaryData::roar_b_wav, BinaryData::roar_b_wavSize);
    // Optional user recordings in Documents/MixAura/Roars take priority.
    roars.loadFrom (mixaura::RoarPlayer::defaultFolder());
    loadStoredLicense();
}

void MixAuraProcessor::setOwnerLicense (const juce::String& email, const juce::String& token)
{
    ownerLicenseEmail = email.trim().toLowerCase();
    ownerLicenseToken = token.trim();
    if (! ownerLicenseEmail.isEmpty() && ownerLicenseToken.length() >= 32)
        writeProtectedLicense (ownerLicenseEmail, ownerLicenseToken);
}

void MixAuraProcessor::loadStoredLicense()
{
    juce::String email, token;
    if (readProtectedLicense (email, token))
    {
        ownerLicenseEmail = email;
        ownerLicenseToken = token;
    }
}

void MixAuraProcessor::clearStoredLicense()
{
    ownerLicenseEmail.clear();
    ownerLicenseToken.clear();
    storedLicenseFile().deleteFile();
}

float MixAuraProcessor::get (const char* id) const
{
    if (auto* p = apvts.getRawParameterValue (id))
        return p->load();
    jassertfalse;
    return 0.0f;
}

bool MixAuraProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo()) return false;
    return layouts.getMainInputChannelSet() == out;
}

void MixAuraProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    fs = sampleRate > 0 ? sampleRate : 44100.0;
    maxBlock = std::max (1, samplesPerBlock);

    haas.prepare ((int) (fs * 0.05));
    dL.prepare ((int) (fs * 3.2));
    dR.prepare ((int) (fs * 3.2));
    revL.assign ((size_t) maxBlock, 0.0f);
    revR.assign ((size_t) maxBlock, 0.0f);
    limiter.prepare (fs);

    os2 = std::make_unique<juce::dsp::Oversampling<float>> (2, 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true);
    os4 = std::make_unique<juce::dsp::Oversampling<float>> (2, 2, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true);
    os2->initProcessing ((size_t) maxBlock);
    os4->initProcessing ((size_t) maxBlock);

    reverb.setSampleRate (fs);
    reverb.reset();
    const float initialIntensity = safe (get ("intensity"), 0, 100, 40) / 100.0f;
    reverbRoomSize.reset (fs, 0.08);
    reverbDamping.reset (fs, 0.08);
    sFeedback.reset (fs, 0.05);
    reverbRoomSize.setCurrentAndTargetValue (0.3f + safe (get ("size"), 0, 100, 45) / 100.0f * 0.68f);
    reverbDamping.setCurrentAndTargetValue (0.7f - initialIntensity * 0.5f);
    sFeedback.setCurrentAndTargetValue (initialIntensity * 0.7f);

    for (auto* b : { &hpf[0], &hpf[1], &mud, &warmth, &clarity, &presence, &air, &lp1, &lp2, &hp1, &hp2, &haasHp, &dHp, &dLp, &revLp })
        b->reset();
    for (int i = 0; i < 6; ++i) { eq[i].reset(); magicEq[i].reset(); }
    deess.reset(); comp.reset(); magicComp.reset(); limiter.reset();

    for (auto* s : { &sOut, &sDry, &sDelay, &sRev, &sSatWet, &sWidth, &sHaas })
        s->reset (fs, 0.03);
    delaySamples.reset (fs, 0.08);
    delaySamples.setCurrentAndTargetValue ((float) (fs * 0.3));

    lastQuality = -1;
    roars.prepare (fs);
    updateFilters (fs);
}

void MixAuraProcessor::releaseResources()
{
    os2.reset();
    os4.reset();
}

void MixAuraProcessor::updateLatency (int quality)
{
    if (quality == lastQuality) return;
    lastQuality = quality;
    int lat = limiter.length;
    if (quality == 1 && os2) lat += (int) std::round (os2->getLatencyInSamples());
    if (quality == 2 && os4) lat += (int) std::round (os4->getLatencyInSamples());
    setLatencySamples (lat);
}

void MixAuraProcessor::updateFilters (double rate)
{
    const float m = get ("magicOn") > 0.5f ? safe (get ("magic"), 0, 100, 87) / 100.0f : 0.0f;
    const float clean = safe (get ("clean"), 20, 200, 80);
    hpf[0].design (FilterType::HighPass, rate, clean, 0.7071, 0, true);
    hpf[1].design (FilterType::HighPass, rate, clean, 0.7071, 0, true);
    mud.design (FilterType::Peak, rate, 300, 1.2, -((clean - 20) / 180.0f) * 4.0f, true);

    for (int i = 0; i < 6; ++i)
    {
        // static ids: no String allocation on the audio thread
        const float f = safe (get (kEqFIds[i]), kEqRanges[i][0], kEqRanges[i][1], 1000);
        const float g = safe (get (kEqGIds[i]), -9, 9, 0);
        const float q = safe (get (kEqQIds[i]), 0.3f, 8, 1);
        eq[i].design (FilterType::Peak, rate, f, q, g, true);
        magicEq[i].design (FilterType::Peak, rate, kAdaptFreqs[i], 1.0, std::clamp (kMagicCurve[i] * m, -4.5f, 4.5f), true);
    }
    warmth.design (FilterType::LowShelf, rate, 220, 0.7071, safe (get ("warmth"), -6, 6, 0), true);
    clarity.design (FilterType::Peak, rate, 3200, 1.0, safe (get ("clarity"), -6, 6, 0), true);
    presence.design (FilterType::Peak, rate, 5000, 0.9, safe (get ("presence"), -6, 6, 0), true);
    air.design (FilterType::HighShelf, rate, 11000, 0.7071, safe (get ("air"), -6, 8, 0), true);

    lp1.design (FilterType::LowPass, rate, 5500, 0.7071, 0);
    lp2.design (FilterType::LowPass, rate, 5500, 0.7071, 0);
    hp1.design (FilterType::HighPass, rate, 5500, 0.7071, 0);
    hp2.design (FilterType::HighPass, rate, 5500, 0.7071, 0);
    haasHp.design (FilterType::HighPass, rate, 300, 0.7071, 0);
    dHp.design (FilterType::HighPass, rate, 250, 0.7071, 0);
    const float bright = safe (get ("bright"), 1000, 16000, 7000);
    dLp.design (FilterType::LowPass, rate, bright, 0.7071, 0, true);
    revLp.design (FilterType::LowPass, rate, bright, 0.7071, 0, true);
}

void MixAuraProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const int numCh = std::min (buffer.getNumChannels(), 2);
    if (n == 0 || numCh == 0) return;

    // Hosts may send a bigger block than announced: process in chunks so nothing ever reallocates.
    if (n > maxBlock)
    {
        for (int start = 0; start < n; start += maxBlock)
        {
            const int len = std::min (maxBlock, n - start);
            juce::AudioBuffer<float> sub (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), start, len);
            juce::MidiBuffer dummy;
            processBlock (sub, dummy);
        }
        return;
    }

    // A missing, revoked or expired license must not leave the effect usable as a dry pass-through.
    // Clear the host buffer immediately; the editor keeps the LICENÇA button available for activation.
    // Trial expiry is checked against a monotonic clock, so changing the computer clock cannot extend it.
    if (! hasValidLicense())
    {
        buffer.clear();
        return;
    }

    float* L = buffer.getWritePointer (0);
    float* R = numCh > 1 ? buffer.getWritePointer (1) : buffer.getWritePointer (0);

    // ---------- parameters (sanitised) ----------
    const float m = get ("magicOn") > 0.5f ? safe (get ("magic"), 0, 100, 87) / 100.0f : 0.0f;
    const float deessAmt = safe (get ("deess"), 0, 100, 40) / 100.0f;
    const float width = safe (get ("width"), 0, 200, 110) / 100.0f * (1 + 0.25f * m);
    const float wetDry = safe (get ("wetdry"), 0, 100, 50);
    const float wet = std::min (1.0f, wetDry / 50.0f), dryMul = std::min (1.0f, (100 - wetDry) / 50.0f);
    const float intensity = safe (get ("intensity"), 0, 100, 40) / 100.0f;
    const float sizeAmt = safe (get ("size"), 0, 100, 45) / 100.0f;
    const int quality = juce::jlimit (0, 2, (int) std::round (get ("quality")));
    const float ceilingDb = safe (get ("ceiling"), -36, -0.1f, -1.0f);
    const int division = juce::jlimit (0, 3, (int) std::round (get ("time")));

    // BPM: host tempo when available and sync is on, otherwise the manual value.
    float bpm = safe (get ("bpm"), 60, 200, 140);
    bool fromHost = false;
    if (get ("sync") > 0.5f)
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
                if (auto hostBpm = pos->getBpm())
                    if (*hostBpm > 20 && *hostBpm < 400) { bpm = (float) *hostBpm; fromHost = true; }
    currentBpm.store (bpm);
    bpmFromHost.store (fromHost);

    updateFilters (fs);
    updateLatency (quality);

    const float dT = -10 - deessAmt * 30 - m * 4;
    deess.threshold = dT; deess.ratio = 1 + deessAmt * 11 + m * 2; deess.knee = 3; deess.makeupDb = 0;
    deess.setTimes (fs, 1, 60);
    comp.threshold = safe (get ("comp"), -50, 0, -18);
    comp.ratio = safe (get ("ratio"), 1, 20, 4);
    comp.knee = safe (get ("knee"), 0, 30, 6);
    comp.makeupDb = safe (get ("makeup"), 0, 18, 4);
    comp.setTimes (fs, safe (get ("attack"), 0.5f, 100, 8), safe (get ("release"), 20, 1000, 120));
    magicComp.threshold = -10 - m * 14; magicComp.ratio = 1 + m * 3; magicComp.knee = 10; magicComp.makeupDb = m * 3;
    magicComp.setTimes (fs, 5, 150);
    satK = 1 + m * 6;

    sOut.setTargetValue (dbToLin (outputStagingDb + safe (get ("output"), -24, 24, 0)));
    sDry.setTargetValue (dryMul);
    sDelay.setTargetValue (safe (get ("delay"), 0, 100, 15) / 100.0f * 0.7f * wet);
    sRev.setTargetValue (std::min (1.0f, safe (get ("reverb"), 0, 100, 18) / 100.0f + 0.1f * m) * 0.8f * wet);
    sSatWet.setTargetValue (0.5f * m);
    sWidth.setTargetValue (width);
    sHaas.setTargetValue (std::max (0.0f, width - 1) * 0.35f);
    delaySamples.setTargetValue ((float) std::min (3.0 * fs, 60.0 / bpm * kDivisionBeats[division] * fs));
    sFeedback.setTargetValue (intensity * 0.7f);
    reverbRoomSize.setTargetValue (0.3f + sizeAmt * 0.68f);
    reverbDamping.setTargetValue (0.7f - intensity * 0.5f);
    reverbRoomSize.skip (n);
    reverbDamping.skip (n);

    juce::Reverb::Parameters rp;
    rp.roomSize = reverbRoomSize.getCurrentValue();
    rp.damping = reverbDamping.getCurrentValue();
    rp.wetLevel = 1.0f; rp.dryLevel = 0.0f; rp.width = 1.0f; rp.freezeMode = 0.0f;
    reverb.setParameters (rp);

    float inPk = 0, grC = 0, grD = 0, grM = 0;
    bool clipped = false;

    // ---------- stage 1: tone, de-ess, compression, MAGIC, saturation, width ----------
    for (int i = 0; i < n; ++i)
    {
        float x[2] = { L[i], numCh > 1 ? R[i] : L[i] };
        for (int c = 0; c < 2; ++c)
        {
            const float a = std::abs (x[c]);
            inPk = std::max (inPk, a);
            if (a >= 0.999f) clipped = true;
            if (! std::isfinite (x[c])) x[c] = 0;
        }

        float hi[2], lo[2];
        for (int c = 0; c < 2; ++c)
        {
            float v = hpf[1].process (hpf[0].process (x[c], c), c);
            v = mud.process (v, c);
            for (int b = 0; b < 6; ++b) v = eq[b].process (v, c);
            v = air.process (presence.process (clarity.process (warmth.process (v, c), c), c), c);
            for (int b = 0; b < 6; ++b) v = magicEq[b].process (v, c);
            lo[c] = lp2.process (lp1.process (v, c), c);
            hi[c] = hp2.process (hp1.process (v, c), c);
        }
        // De-esser: compress only the band above 5.5 kHz (dynamic EQ)
        const float dg = deess.process (std::max (std::abs (hi[0]), std::abs (hi[1])));
        float s[2] = { lo[0] + hi[0] * dg, lo[1] + hi[1] * dg };

        const float cg = comp.process (std::max (std::abs (s[0]), std::abs (s[1])));
        s[0] *= cg; s[1] *= cg;
        const float mg = magicComp.process (std::max (std::abs (s[0]), std::abs (s[1])));
        s[0] *= mg; s[1] *= mg;

        const float sw = sSatWet.getNextValue();
        for (int c = 0; c < 2; ++c)
            s[c] = s[c] * (1 - sw) + sw * std::tanh (satK * s[c]) / satK;

        // Mid/Side width + Haas decorrelation (gives width to mono vocals)
        const float mid = 0.5f * (s[0] + s[1]);
        float side = 0.5f * (s[0] - s[1]) * sWidth.getNextValue();
        haas.push (haasHp.process (mid, 0));
        side += haas.read ((float) (fs * 0.011)) * sHaas.getNextValue();
        if (numCh > 1) { L[i] = mid + side; R[i] = mid - side; }
        else L[i] = mid;

        grC = std::min (grC, comp.lastGrDb);
        grD = std::min (grD, deess.lastGrDb);
        grM = std::min (grM, magicComp.lastGrDb);
    }

    // ---------- stage 2: BPM-synced ping-pong delay + reverb + output + limiter ----------
    std::copy (L, L + n, revL.begin());
    std::copy (R, R + n, revR.begin());
    reverb.processStereo (revL.data(), revR.data(), n);

    for (int i = 0; i < n; ++i)
    {
        const float post[2] = { L[i], R[i] };
        const float ds = delaySamples.getNextValue();
        const float tapL = dL.read (ds), tapR = dR.read (ds);
        const float in = dHp.process (0.5f * (post[0] + post[1]), 0);
        dL.push (in + tapR * sFeedback.getNextValue());
        dR.push (dLp.process (tapL, 0));

        const float dGain = sDelay.getNextValue(), rGain = sRev.getNextValue(), dry = sDry.getNextValue(), out = sOut.getNextValue();
        const float rl = revLp.process (revL[(size_t) i], 0), rr = revLp.process (revR[(size_t) i], 1);
        float l = (post[0] * dry + tapL * dGain + rl * rGain) * out;
        float r = (post[1] * dry + tapR * dGain + rr * rGain) * out;
        if (! std::isfinite (l)) l = 0;
        if (! std::isfinite (r)) r = 0;
        L[i] = l; R[i] = r;
    }

    // Look-ahead limiter at the ceiling (0.3 dB margin), then oversampled true-peak clipper.
    const float ceilLin = dbToLin (ceilingDb - 0.3f);
    limiter.ceiling = ceilLin;
    for (int i = 0; i < n; ++i)
        limiter.process (L[i], R[i]);
    const float grL = limiter.lastGrDb;

    if (numCh > 1 && quality > 0)
    {
        auto& os = quality == 2 ? *os4 : *os2;
        juce::dsp::AudioBlock<float> block (buffer.getArrayOfWritePointers(), 2, (size_t) n);
        auto up = os.processSamplesUp (block);
        for (size_t c = 0; c < up.getNumChannels(); ++c)
        {
            auto* d = up.getChannelPointer (c);
            for (size_t i = 0; i < up.getNumSamples(); ++i) d[i] = softClip (d[i], ceilLin);
        }
        os.processSamplesDown (block);
    }

    // Final safety plus a 4-point cubic inter-sample estimate for the True Peak meter.
    float outPk = 0, truePk = 0;
    for (int c = 0; c < numCh; ++c)
    {
        auto* d = buffer.getWritePointer (c);
        for (int i = 0; i < n; ++i)
        {
            d[i] = softClip (d[i], ceilLin);
            outPk = std::max (outPk, std::abs (d[i]));
        }
        for (int i = 0; i < n; ++i)
        {
            const float a = d[juce::jmax (0, i - 1)];
            const float b = d[i];
            const float next = d[juce::jmin (n - 1, i + 1)];
            const float after = d[juce::jmin (n - 1, i + 2)];
            truePk = std::max (truePk, std::abs (b));
            for (int q = 1; q <= 3; ++q)
            {
                const float t = (float) q * 0.25f;
                const float t2 = t * t, t3 = t2 * t;
                const float interp = 0.5f * ((2.0f * b) + (-a + next) * t + (2.0f * a - 5.0f * b + 4.0f * next - after) * t2 + (-a + 3.0f * b - 3.0f * next + after) * t3);
                truePk = std::max (truePk, std::abs (interp));
            }
        }
    }
    // Dragon roar: independent one-shot of a real recording, added AFTER the vocal ceiling so the vocal
    // limiter never squashes it and the meters show the vocal only. Roar peak <= -1 dBFS x volume; the
    // vocal is <= its ceiling, so the sum stays below 0 dBFS (final hard guard below).
    roars.process (buffer.getArrayOfWritePointers(), numCh, n, get ("roarOn") > 0.5f, dbToLin (safe (get ("roarVol"), -40, 0, -12)));
    for (int c = 0; c < numCh; ++c)
    {
        auto* d = buffer.getWritePointer (c);
        for (int i = 0; i < n; ++i) d[i] = juce::jlimit (-0.999f, 0.999f, d[i]);
    }
    for (int c = numCh; c < buffer.getNumChannels(); ++c) buffer.clear (c, 0, n);

    publishPeak (inPeak, inPk);
    publishPeak (outPeak, outPk);
    publishPeak (outTruePeak, truePk);
    grComp.store (grC); grDeess.store (grD); grMagic.store (grM); grLimiter.store (grL);
    if (clipped) inputClipped.store (true);
}

// ---------- presets ----------
int MixAuraProcessor::getNumPrograms() { return kNumFactoryPresets; }

const juce::String MixAuraProcessor::getProgramName (int index)
{
    if (index < 0 || index >= kNumFactoryPresets) return {};
    return juce::String::fromUTF8 (kFactoryPresets[index].name);
}

void MixAuraProcessor::setCurrentProgram (int index)
{
    if (index < 0 || index >= kNumFactoryPresets) return;
    if (index != currentProgram) roars.trigger (index); // only a real preset change roars (not a session reload)
    currentProgram = index;
    const auto& p = kFactoryPresets[index];
    auto set = [this] (const juce::String& id, float value) {
        if (auto* param = apvts.getParameter (id))
            param->setValueNotifyingHost (param->convertTo0to1 (value));
    };
    for (int k = 0; k < 15; ++k) set (kKnobIds[k], p.knobs[k]);
    for (int b = 0; b < 6; ++b)
    {
        const auto nb = juce::String (b + 1);
        set ("eq" + nb + "f", p.eq[b * 3]);
        set ("eq" + nb + "g", p.eq[b * 3 + 1]);
        set ("eq" + nb + "q", p.eq[b * 3 + 2]);
    }
    set ("ratio", p.comp[0]); set ("attack", p.comp[1]); set ("release", p.comp[2]);
    set ("knee", p.comp[3]); set ("makeup", p.comp[4]);
    set ("magic", p.magic); set ("wetdry", p.wetDry); set ("bpm", p.bpm);
    set ("magicOn", 1.0f);
}

// ---------- state ----------
void MixAuraProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("program", currentProgram, nullptr);
    state.setProperty ("ownerLicenseEmail", ownerLicenseEmail, nullptr);
    state.setProperty ("ownerLicenseToken", ownerLicenseToken, nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void MixAuraProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            currentProgram = juce::jlimit (0, kNumFactoryPresets - 1, (int) tree.getProperty ("program", 0));
            const auto projectEmail = tree.getProperty ("ownerLicenseEmail", {}).toString().trim().toLowerCase();
            const auto projectToken = tree.getProperty ("ownerLicenseToken", {}).toString().trim();
            // An older/empty FL Studio project must never erase the machine-level activation.
            if (projectEmail.isNotEmpty() && projectToken.length() >= 32)
                setOwnerLicense (projectEmail, projectToken);
            apvts.replaceState (tree);
        }
}

juce::AudioProcessorEditor* MixAuraProcessor::createEditor() { return new MixAuraEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new MixAuraProcessor(); }
