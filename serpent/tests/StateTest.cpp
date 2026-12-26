// Simulates a DAW reopening a session: tweak a sound, save state, restore it in a fresh
// instance, then have the "host" call setCurrentProgram like Ableton/Logic/FL do.
#include "../Source/PluginProcessor.h"

static float get (SerpentProcessor& p, const char* id) { return p.apvts.getRawParameterValue (id)->load(); }

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    int fails = 0;
    auto check = [&] (bool ok, const char* what) { std::printf ("%s  %s\n", ok ? "PASS" : "FAIL", what); if (! ok) ++fails; };

    juce::MemoryBlock saved;
    {
        SerpentProcessor a;
        a.loadFactoryPreset (42);
        auto* cut = a.apvts.getParameter ("cutoff");
        cut->setValueNotifyingHost (0.123f);              // the user's tweak
        a.getStateInformation (saved);
    }
    const float want = [] { SerpentProcessor t; auto* c = t.apvts.getParameter ("cutoff"); return c->convertFrom0to1 (0.123f); }();

    for (int hostProgram : { 0, 42 })
    {
        SerpentProcessor b;                                // fresh instance = session reload
        b.setStateInformation (saved.getData(), (int) saved.getSize());
        b.setCurrentProgram (hostProgram);                 // what the host does right after
        check (std::abs (get (b, "cutoff") - want) < 1e-3f, hostProgram == 0 ? "host sends program 0 after load: tweak kept"
                                                                            : "host re-sends saved program after load: tweak kept");
        check (b.getCurrentProgram() == 42, "preset number kept");
        b.loadFactoryPreset (7);                           // user clicks a preset in the browser right away
        check (b.getCurrentProgram() == 7, "browser click right after load still works");
    }
    std::printf (fails ? "\n%d FAILED\n" : "\nALL PASSED\n", fails);
    return fails;
}
