// Performer: several resident instrument parts that play as one musician (docs/PERFORMER.md).
//
// A performer is a named group of loaded instruments ("parts") plus, per part, a subset of a DELTA library profile
// (delta.library_profile/v1): which technique tokens the part can play and how it selects them (keyswitch / controller /
// always), how the composer-facing controllers map onto the part's real controls (dynamics CC11 -> `dynamics.translate`,
// vibrato CC1, shared mic scheme CC109-113) and nothing else. The engine owns no musical truth: it executes the profile.
//
//   * `performer.events.schedule` takes notes with a technique (token path) and routes each note to the part that holds
//     that technique. Every part stays loaded and sounding-ready, so switching technique is only a different target (plus
//     a keyswitch note); no load, no wait.
//   * Composer CCs (dynamics, vibrato, mics) go to every part, translated per profile, so every part is always in step.
//   * All parts are summed into the leader's output (Engine::setMixInto) before acoustics: one performer = one source.
//
// Everything here runs on the socket thread (non real-time); events reach the audio thread through the normal FIFO.
#pragma once
#include "Controller.h"
#include "StateStore.h"
#include <map>
#include <mutex>
#include <optional>
#include <vector>

namespace delta
{

/** One technique a part can play (from the profile's `techniques[]`). */
struct PerformerTechnique
{
    juce::String id;
    juce::StringArray tokens;   // registry tokens of the path (`Molto_SP_Trem` -> Molto, SP, Trem)
    juce::String support;       // native | approximated | unsupported
    juce::String method;        // always | keyswitch | controller | other (unsupported by the engine: reported)
    int ksNote = -1;            // keyswitch: MIDI note
    int ksVelocity = 127;
    int ksBefore = -1;          // keyswitch: optional note pressed (on/off) right before ksNote, e.g. a "reset" keyswitch of latching scripts
    int ctlNumber = -1;         // controller: CC number
    int ctlValue = -1;          // controller: value sent when the technique is selected (-1 = not set in the profile)
    int ctlReset = 0;           // controller: value sent when another technique of this part is selected
    int noteLow = 0, noteHigh = 127; // optional profile `range` {low, high}: the MIDI notes the technique sounds on (outside it the sample set is silent)
    juce::String overlap;       // per_note | global_state | separate_part
    juce::String note;
};

struct PerformerPart
{
    juce::String token;
    bool sampler = false;              // audio layer: a built-in sampler (`kind:"sampler"`); plays `sound` events, no techniques, no controllers
    // expression
    int dynFrom = 11, dynTo = 11;
    bool dynForwardOriginal = false;   // also send the original CC11 (only meaningful when dynTo != dynFrom)
    bool timbreComposerOnly = false;   // profile expression.timbre.owner == "composer": CC90-93 are dropped from every source but the timbre writer
    int vibTo = 1;                     // composer CC1 -> this CC; -1 = this part has no vibrato control (CC1 dropped)
    std::map<int, int> mic;            // composer CC (109..113) -> native CC; absent / -1 = dropped
    std::vector<PerformerTechnique> techniques;
    juce::String profileId;
    // run state (guarded by the service mutex)
    int currentKs = -1;
    std::map<int, int> ctlState;       // technique controllers: last value sent
    int transpose = 0; // part definition `transpose`: semitones added to every note sent to this part (keyswitches are not moved)
    std::map<juce::String, double> trimDb; // part definition `level_trim_db`: technique id -> level trim in dB (<= 0), sent as the part gain CC11 (parts whose dynamics CC is not CC11)
    int gainState = -1;                // last part-gain CC11 value sent for the trim
    // Output stage of the part (profile `mix` / `level_offset_db`, or the same fields on the part definition), applied by
    // performer.init: instrument.trim.set, instrument.output.set and instrument.params.set (docs/PERFORMER.md, "Output stage").
    std::optional<double> levelOffsetDb;   // engine output trim, -24..24 dB
    int outputPair = 1;                    // 1 = main output, 2.. = auxiliary pair (Tree of Liikkuva = 2)
    std::optional<double> width;           // side x width of the selected output
    std::vector<std::pair<juce::String, double>> pluginParams; // plugin parameter id -> normalised value (Spitfire mic faders)
    std::vector<std::pair<int, int>> initCc; // part definition `init_cc` [{controller,value}]: raw CCs sent to this part only by performer.init
    int dynLo = 0, dynHi = 127;            // composer CC11 0..127 is mapped linearly onto this range of the dynamics CC
    std::vector<std::pair<int, int>> velocityCurve; // part definition `velocity_curve` [[in,out],...]: note-on velocity map (linear, keyswitches untouched)
    int held = 0;                      // notes on this part that have not been released
    int slot = -1;                     // engine slot (refreshed on every call)
};

struct Performer
{
    juce::String name;
    juce::String leader;               // token whose output carries the sum; acoustics source = the leader's placement
    int channel = 1;                   // MIDI channel used when an event has none
    juce::StringArray defaultTechnique;
    std::vector<PerformerPart> parts;
    juce::StringArray currentTechnique; // set by {"type":"technique"} events (receive order)
    juce::var definition;              // as received (persisted)
    juce::var init;                    // composer CC events sent after define / performer.init
    juce::StringArray extensions;      // definition `extensions`: performers (texture libraries) that extend this one's techniques
    std::map<int, std::vector<juce::String>> route; // (channel << 8 | note) -> where each unreleased note went, receive order ("" = this performer)
    std::map<int, std::vector<std::uint32_t>> active; // (channel << 8 | note) -> stack of part masks, receive order
};

class PerformerService
{
public:
    PerformerService(Engine& e, Controller& c, StateStore& s) : engine(e), controller(c), store(s) {}

    /** Validates and defines (or replaces) a performer; persists `<stateDir>/<name>.performer.json`. */
    juce::var define(const juce::var& request);
    /** Loads `<stateDir>/<name>.performer.json` (or `path`) and defines it. */
    juce::var load(const juce::String& name, const std::optional<juce::String>& path);
    juce::var remove(const juce::String& name);
    juce::var list();
    juce::var describe(const juce::String& name);
    /** Re-sends the performer's init controllers to every part (after the instruments were reloaded). */
    juce::var init(const juce::String& name);
    /** Routes and schedules events; see docs/PERFORMER.md. */
    juce::var scheduleEvents(const juce::String& name, const juce::var& events);
    /** The performer's own parts only (no extensions). */
    juce::var scheduleOwn(const juce::String& name, const juce::var& events);
    /** Re-applies the mix groups of every performer (instruments may have moved slot). Cheap; called by the commands. */
    void sync();

    /** Parts of every performer whose tokens are loaded (tests / status). */
    static juce::StringArray splitPath(const juce::String& path);

private:
    struct Parsed { Performer performer; juce::StringArray warnings; };
    Parsed parse(const juce::var& request) const;
    PerformerPart parsePart(const juce::var& part, const juce::File& baseDir, juce::StringArray& warnings) const;
    void syncLocked(Performer& p);
    /** Sends a part's output stage (trim, output pair / width, plugin parameters) to its instrument; warnings on failure. */
    void applyOutputLocked(const PerformerPart& part, juce::StringArray& warnings);
    juce::var partBody(const PerformerPart& part) const;
    juce::var describeLocked(const Performer& p) const;
    Performer& requireLocked(const juce::String& name);

    struct Choice
    {
        int part = -1;
        int technique = -1;
        bool exact = false;
        bool fallback = false;
        juce::StringArray dropped;
        juce::String unloaded; // the part that holds the technique better but is not loaded (empty = none)
        juce::String outOfRange; // the technique asked for, which does not sound on the note (empty = none); the choice is then the best technique that does
    };
    /** `loadedOnly`: parts whose token has no instrument loaded are skipped (scheduleEvents first asks for loaded parts only). */
    /** `note` >= 0: techniques whose `range` excludes the note are not candidates (-1 = ranges ignored). */
    Choice choose(const Performer& p, const juce::StringArray& wanted, bool loadedOnly, int note = -1) const;
    bool partLoaded(const PerformerPart& part) const;

    Engine& engine;
    Controller& controller;
    StateStore& store;
    std::mutex mutex;
    std::map<juce::String, Performer> performers;
};

} // namespace delta
