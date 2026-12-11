#pragma once
// MixAura DSP building blocks. Everything is allocated in prepare(); the per-sample functions never allocate.
#include <cmath>
#include <vector>
#include <algorithm>

namespace mixaura
{
constexpr double kPi = 3.14159265358979323846;

inline float dbToLin (float db) noexcept { return std::pow (10.0f, db / 20.0f); }
inline float linToDb (float v) noexcept { return 20.0f * std::log10 (std::max (v, 1.0e-9f)); }
inline float safe (float v, float lo, float hi, float fallback) noexcept
{
    return std::isfinite (v) ? std::clamp (v, lo, hi) : fallback;
}

enum class FilterType { Peak, LowShelf, HighShelf, HighPass, LowPass };

/** Stereo RBJ biquad (transposed direct form II, double precision state). */
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double targetB0 = 1, targetB1 = 0, targetB2 = 0, targetA1 = 0, targetA2 = 0;
    double coefficientSmoothing = 1.0;
    bool smoothing = false;
    double z1[2] {}, z2[2] {};

    void reset() noexcept { z1[0] = z1[1] = z2[0] = z2[1] = 0; }

    void design (FilterType type, double fs, double freq, double q, double gainDb, bool smooth = false) noexcept
    {
        freq = std::clamp (freq, 10.0, fs * 0.45);
        q = std::max (q, 0.05);
        const double A = std::pow (10.0, gainDb / 40.0);
        const double w0 = 2.0 * kPi * freq / fs;
        const double cw = std::cos (w0), sw = std::sin (w0);
        const double alpha = sw / (2.0 * q);
        double nb0 = 1, nb1 = 0, nb2 = 0, na0 = 1, na1 = 0, na2 = 0;

        switch (type)
        {
            case FilterType::Peak:
                nb0 = 1 + alpha * A; nb1 = -2 * cw; nb2 = 1 - alpha * A;
                na0 = 1 + alpha / A; na1 = -2 * cw; na2 = 1 - alpha / A;
                break;
            case FilterType::LowShelf:
            {
                const double s = 2 * std::sqrt (A) * alpha;
                nb0 = A * ((A + 1) - (A - 1) * cw + s);
                nb1 = 2 * A * ((A - 1) - (A + 1) * cw);
                nb2 = A * ((A + 1) - (A - 1) * cw - s);
                na0 = (A + 1) + (A - 1) * cw + s;
                na1 = -2 * ((A - 1) + (A + 1) * cw);
                na2 = (A + 1) + (A - 1) * cw - s;
                break;
            }
            case FilterType::HighShelf:
            {
                const double s = 2 * std::sqrt (A) * alpha;
                nb0 = A * ((A + 1) + (A - 1) * cw + s);
                nb1 = -2 * A * ((A - 1) + (A + 1) * cw);
                nb2 = A * ((A + 1) + (A - 1) * cw - s);
                na0 = (A + 1) - (A - 1) * cw + s;
                na1 = 2 * ((A - 1) - (A + 1) * cw);
                na2 = (A + 1) - (A - 1) * cw - s;
                break;
            }
            case FilterType::HighPass:
                nb0 = (1 + cw) / 2; nb1 = -(1 + cw); nb2 = (1 + cw) / 2;
                na0 = 1 + alpha; na1 = -2 * cw; na2 = 1 - alpha;
                break;
            case FilterType::LowPass:
                nb0 = (1 - cw) / 2; nb1 = 1 - cw; nb2 = (1 - cw) / 2;
                na0 = 1 + alpha; na1 = -2 * cw; na2 = 1 - alpha;
                break;
        }
        const double nextB0 = nb0 / na0, nextB1 = nb1 / na0, nextB2 = nb2 / na0;
        const double nextA1 = na1 / na0, nextA2 = na2 / na0;
        if (smooth)
        {
            targetB0 = nextB0; targetB1 = nextB1; targetB2 = nextB2;
            targetA1 = nextA1; targetA2 = nextA2;
            coefficientSmoothing = 1.0 - std::exp (-1.0 / (0.02 * fs)); // 20 ms coefficient glide
            smoothing = true;
        }
        else
        {
            b0 = targetB0 = nextB0; b1 = targetB1 = nextB1; b2 = targetB2 = nextB2;
            a1 = targetA1 = nextA1; a2 = targetA2 = nextA2;
            smoothing = false;
        }
    }

    inline float process (float x, int ch) noexcept
    {
        if (smoothing)
        {
            b0 += (targetB0 - b0) * coefficientSmoothing;
            b1 += (targetB1 - b1) * coefficientSmoothing;
            b2 += (targetB2 - b2) * coefficientSmoothing;
            a1 += (targetA1 - a1) * coefficientSmoothing;
            a2 += (targetA2 - a2) * coefficientSmoothing;
            if (std::abs (targetB0 - b0) < 1.0e-10 && std::abs (targetB1 - b1) < 1.0e-10
                && std::abs (targetB2 - b2) < 1.0e-10 && std::abs (targetA1 - a1) < 1.0e-10
                && std::abs (targetA2 - a2) < 1.0e-10)
            {
                b0 = targetB0; b1 = targetB1; b2 = targetB2; a1 = targetA1; a2 = targetA2;
                smoothing = false;
            }
        }
        const double y = b0 * x + z1[ch];
        z1[ch] = b1 * x - a1 * y + z2[ch];
        z2[ch] = b2 * x - a2 * y;
        return (float) y;
    }
};

/** Feed-forward, stereo-linked peak compressor with soft knee. */
struct Compressor
{
    float threshold = -18, ratio = 4, knee = 6, makeupDb = 0;
    float smoothThreshold = -18, smoothRatio = 4, smoothKnee = 6, smoothMakeupDb = 0;
    float attCoef = 0, relCoef = 0, smoothAttCoef = 0, smoothRelCoef = 0, env = 0, lastGrDb = 0, parameterSmoothing = 1.0f;
    bool timeCoefficientsInitialised = false;

    void setTimes (double fs, float attackMs, float releaseMs) noexcept
    {
        attCoef = (float) std::exp (-1.0 / (std::max (0.05f, attackMs) * 0.001 * fs));
        relCoef = (float) std::exp (-1.0 / (std::max (1.0f, releaseMs) * 0.001 * fs));
        parameterSmoothing = (float) (1.0 - std::exp (-1.0 / (0.02 * fs)));
        if (! timeCoefficientsInitialised)
        {
            smoothAttCoef = attCoef;
            smoothRelCoef = relCoef;
            timeCoefficientsInitialised = true;
        }
    }

    void reset() noexcept
    {
        env = 0; lastGrDb = 0;
        smoothThreshold = threshold; smoothRatio = ratio; smoothKnee = knee; smoothMakeupDb = makeupDb;
        smoothAttCoef = attCoef; smoothRelCoef = relCoef;
    }

    inline float gainDb (float inDb, float thresholdValue, float ratioValue, float kneeValue) const noexcept
    {
        const float over = inDb - thresholdValue;
        float outDb;
        if (kneeValue > 0 && 2 * std::abs (over) <= kneeValue)
            outDb = inDb + (1 / ratioValue - 1) * (over + kneeValue / 2) * (over + kneeValue / 2) / (2 * kneeValue);
        else if (over > 0)
            outDb = thresholdValue + over / ratioValue;
        else
            outDb = inDb;
        return outDb - inDb;
    }

    /** Returns the linear gain to apply for this stereo sample pair. */
    inline float process (float detector) noexcept
    {
        smoothThreshold += (threshold - smoothThreshold) * parameterSmoothing;
        smoothRatio += (ratio - smoothRatio) * parameterSmoothing;
        smoothKnee += (knee - smoothKnee) * parameterSmoothing;
        smoothMakeupDb += (makeupDb - smoothMakeupDb) * parameterSmoothing;
        const float level = std::abs (detector);
        smoothAttCoef += (attCoef - smoothAttCoef) * parameterSmoothing;
        smoothRelCoef += (relCoef - smoothRelCoef) * parameterSmoothing;
        const float c = level > env ? smoothAttCoef : smoothRelCoef;
        env = c * env + (1 - c) * level;
        lastGrDb = gainDb (linToDb (env), smoothThreshold, smoothRatio, smoothKnee);
        return dbToLin (lastGrDb + smoothMakeupDb);
    }
};

/** Fractional delay line with linear interpolation. */
struct DelayLine
{
    std::vector<float> buf;
    int write = 0;

    void prepare (int maxSamples) { buf.assign ((size_t) std::max (4, maxSamples + 2), 0.0f); write = 0; }
    void reset() noexcept { std::fill (buf.begin(), buf.end(), 0.0f); write = 0; }

    inline void push (float x) noexcept
    {
        buf[(size_t) write] = x;
        if (++write >= (int) buf.size()) write = 0;
    }

    inline float read (float delaySamples) const noexcept
    {
        const int size = (int) buf.size();
        delaySamples = std::clamp (delaySamples, 1.0f, (float) (size - 2));
        float pos = (float) write - delaySamples;
        while (pos < 0) pos += (float) size;
        const int i0 = (int) pos;
        const int i1 = (i0 + 1) % size;
        const float frac = pos - (float) i0;
        return buf[(size_t) i0] + frac * (buf[(size_t) i1] - buf[(size_t) i0]);
    }
};

/** Brickwall look-ahead peak limiter (stereo-linked). */
struct LookaheadLimiter
{
    std::vector<float> delayL, delayR, req;
    int pos = 0, length = 1;
    float gain = 1, relCoef = 0.999f, ceiling = 0.06f, lastGrDb = 0;

    void prepare (double fs)
    {
        length = std::max (1, (int) std::round (fs * 0.0015));
        delayL.assign ((size_t) length, 0.0f);
        delayR.assign ((size_t) length, 0.0f);
        req.assign ((size_t) length, 1.0f);
        relCoef = (float) std::exp (-1.0 / (0.08 * fs));
        pos = 0; gain = 1;
    }

    void reset() noexcept
    {
        std::fill (delayL.begin(), delayL.end(), 0.0f);
        std::fill (delayR.begin(), delayR.end(), 0.0f);
        std::fill (req.begin(), req.end(), 1.0f);
        gain = 1; pos = 0;
    }

    inline void process (float& l, float& r) noexcept
    {
        const float peak = std::max (std::abs (l), std::abs (r));
        req[(size_t) pos] = peak > ceiling ? ceiling / peak : 1.0f;
        float target = 1.0f;
        for (int i = 0; i < length; ++i) target = std::min (target, req[(size_t) i]);
        gain = target < gain ? target : target + relCoef * (gain - target);
        const float dl = delayL[(size_t) pos], dr = delayR[(size_t) pos];
        delayL[(size_t) pos] = l; delayR[(size_t) pos] = r;
        if (++pos >= length) pos = 0;
        l = dl * gain; r = dr * gain;
        lastGrDb = linToDb (gain);
    }
};

/** Soft clipper that never exceeds +-ceiling (used inside the oversampled true-peak stage). */
inline float softClip (float x, float ceiling) noexcept
{
    const float t = ceiling * 0.85f, a = std::abs (x);
    if (a <= t) return x;
    const float y = t + (ceiling - t) * std::tanh ((a - t) / (ceiling - t));
    return std::copysign (std::min (y, ceiling), x);
}
} // namespace mixaura
