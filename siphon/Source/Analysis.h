#pragma once
#include <juce_dsp/juce_dsp.h>
#include <vector>
#include <cmath>

// Rough BPM and key of a captured clip, good enough to label the file.
namespace siphon
{
struct ClipInfo { double bpm = 0.0; juce::String key; };

inline std::vector<float> toMono11k (const std::vector<float>& L, const std::vector<float>& R, size_t start, size_t end, double sr, double& outSr)
{
    const int step = juce::jmax (1, (int) std::round (sr / 11025.0));
    outSr = sr / step;
    std::vector<float> m;
    m.reserve ((end - start) / (size_t) step + 1);
    for (size_t i = start; i + (size_t) step <= end; i += (size_t) step)
    {
        float s = 0;
        for (int k = 0; k < step; ++k) s += L[i + (size_t) k] + R[i + (size_t) k];
        m.push_back (s / (2.0f * step));
    }
    return m;
}

inline double estimateBpm (const std::vector<float>& m, double sr)
{
    const int hop = 128;
    const int frames = (int) (m.size() / hop);
    if (frames < 200) return 0.0;
    std::vector<float> env ((size_t) frames, 0.0f);
    float prev = 0;
    for (int f = 0; f < frames; ++f)
    {
        double e = 0;
        for (int i = 0; i < hop; ++i) { const float x = m[(size_t) (f * hop + i)]; e += x * x; }
        const float le = (float) std::log (1e-9 + e);
        env[(size_t) f] = juce::jmax (0.0f, le - prev);
        prev = le;
    }
    const double fps = sr / hop;

    // normalised autocorrelation of the onset curve (mean removed, divided by overlap)
    double mean = 0;
    for (auto v : env) mean += v;
    mean /= frames;
    for (auto& v : env) v -= (float) mean;
    const int maxLag = juce::jmin (frames / 2 + 2, (int) (60.0 / 80.0 * fps * 8) + 2);   // 8 beats at 80 BPM is the longest lag scored
    std::vector<double> ac ((size_t) maxLag, 0.0);
    for (int lag = 1; lag < maxLag; ++lag)
    {
        double s = 0;
        for (int f = lag; f < frames; ++f) s += (double) env[(size_t) f] * env[(size_t) (f - lag)];
        ac[(size_t) lag] = s / (frames - lag);
    }

    // score each tempo by its beat period and up to 8 multiples (sharper the longer the clip)
    double best = -1e300, bestBpm = 0;
    for (double bpm = 80.0; bpm <= 170.0; bpm += 0.05)
    {
        double s = 0;
        for (int k = 1; k <= 8; ++k)
        {
            const double lag = 60.0 / bpm * fps * k;
            const int L0 = (int) lag;
            if (L0 + 1 >= maxLag) break;
            const double fr = lag - L0;
            s += (1 - fr) * ac[(size_t) L0] + fr * ac[(size_t) L0 + 1];
        }
        // gentle prior towards club tempos so 3:2 / 2:1 confusions pick the danceable one
        const double d = std::log2 (bpm / 124.0);
        s *= std::exp (-0.5 * (d / 0.4) * (d / 0.4));
        if (s > best) { best = s; bestBpm = bpm; }
    }
    return std::round (bestBpm);
}

inline juce::String estimateKey (const std::vector<float>& m, double sr)
{
    constexpr int order = 13, n = 1 << order;
    if ((int) m.size() < n * 2) return {};
    juce::dsp::FFT fft (order);
    std::vector<float> buf ((size_t) n * 2), win ((size_t) n);
    for (int i = 0; i < n; ++i) win[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi * i / (n - 1));
    double chroma[12] = {};
    for (size_t start = 0; start + (size_t) n <= m.size(); start += (size_t) n / 2)
    {
        std::fill (buf.begin(), buf.end(), 0.0f);
        for (int i = 0; i < n; ++i) buf[(size_t) i] = m[start + (size_t) i] * win[(size_t) i];
        fft.performFrequencyOnlyForwardTransform (buf.data());
        for (int b = 1; b < n / 2; ++b)
        {
            const double f = b * sr / n;
            if (f < 60.0 || f > 1500.0) continue;
            const int pc = ((int) std::lround (12.0 * std::log2 (f / 440.0)) + 9 + 1200) % 12;   // 0 = C
            chroma[pc] += buf[(size_t) b];
        }
    }
    static const double maj[12] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
    static const double mi[12]  = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };
    static const char* names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    auto corr = [&] (const double* prof, int root)
    {
        double mx = 0, my = 0;
        for (int i = 0; i < 12; ++i) { mx += prof[(i - root + 12) % 12]; my += chroma[i]; }
        mx /= 12; my /= 12;
        double sxy = 0, sxx = 0, syy = 0;
        for (int i = 0; i < 12; ++i)
        {
            const double a = prof[(i - root + 12) % 12] - mx, b = chroma[i] - my;
            sxy += a * b; sxx += a * a; syy += b * b;
        }
        return sxy / std::sqrt (sxx * syy + 1e-12);
    };
    double best = -2; juce::String key;
    for (int r = 0; r < 12; ++r)
    {
        const double a = corr (maj, r), b = corr (mi, r);
        if (a > best) { best = a; key = juce::String (names[r]) + " maj"; }
        if (b > best) { best = b; key = juce::String (names[r]) + " min"; }
    }
    return key;
}

inline ClipInfo analyse (const std::vector<float>& L, const std::vector<float>& R, size_t start, size_t end, double sr)
{
    ClipInfo info;
    if (end <= start || end > L.size()) return info;
    double msr = 0;
    auto m = toMono11k (L, R, start, end, sr, msr);
    info.bpm = estimateBpm (m, msr);
    info.key = estimateKey (m, msr);
    return info;
}
}
