// Checks Siphon's BPM + key labelling on synthetic loops (kick on every beat + a held minor chord).
#include "../Source/Analysis.h"
#include <cstdio>

static bool runCase (double bpm, double rootHz, const char* expectKey)
{
    const double sr = 48000.0, secs = 16.0;
    const size_t n = (size_t) (sr * secs);
    std::vector<float> L (n), R (n);
    const double beat = 60.0 / bpm, two_pi = 2.0 * juce::MathConstants<double>::pi;
    const double chord[] = { rootHz / 2, rootHz, rootHz * std::pow (2.0, 3 / 12.0), rootHz * std::pow (2.0, 7 / 12.0) };
    for (size_t i = 0; i < n; ++i)
    {
        const double t = i / sr, tb = std::fmod (t, beat);
        double s = 0.8 * std::exp (-tb * 30.0) * std::sin (two_pi * (55.0 + 120.0 * std::exp (-tb * 40.0)) * tb);   // kick
        for (double f : chord) s += 0.08 * std::sin (two_pi * f * t);
        L[i] = R[i] = (float) s;
    }
    auto info = siphon::analyse (L, R, 0, n, sr);
    const bool ok = info.bpm == bpm && info.key == expectKey;
    std::printf ("%-4s want %.0f BPM %-6s got %.1f BPM %s\n", ok ? "PASS" : "FAIL", bpm, expectKey, info.bpm, info.key.toRawUTF8());
    return ok;
}

int main()
{
    bool ok = true;
    ok &= runCase (124.0, 220.00, "A min");
    ok &= runCase (128.0, 293.66, "D min");
    ok &= runCase (130.0, 185.00, "F# min");
    ok &= runCase (122.0, 261.63, "C min");
    ok &= runCase (140.0, 164.81, "E min");
    std::puts (ok ? "ALL PASSED" : "FAILED");
    return ok ? 0 : 1;
}
