#pragma once
#include <map>
#include <set>
#include "ViewState.h"
#include "Widgets.h"

// The Mix Map: where every track sits in the mix, live. Each track of the project is one orb with its name, in its own
// colour (or its folder's, as the track list shows it). Left / right is where it's panned, up / down where its sound
// is (low to high), front / back how far away it sounds (reverb, delay, sends, how quiet it is), and its size is how
// loud it is: it grows and pumps with the level while it plays. It opens from the Stereo Out strip (or Ctrl+Shift+M)
// in a window of its own.
//
//  - 2D (the main view): pan x frequency, with a live stereo strip on top, the level in each octave down the right,
//    depth as haze, and the selected track's own frequency shape drawn around it.
//  - 3D: the same tracks in a room you can turn (drag) and zoom (wheel); angled, or from above (pan x depth).
//  - The list on the left is the project's tracks and folders, in the track list's order and colours. Folders open and
//    close there; S shows only the soloed folders and tracks on the map, the eye hides one from the map (neither
//    changes what you hear). Clicking an orb or a row selects that track in the project too.
//
// The sound is measured where the track's hidden headroom stage sits (MixProbe.h), and the level comes from the same
// meter as the mixer's. Nothing is measured while the window is closed.
namespace MixMap
{
    constexpr int numBands = 10;                                   // octaves, 31.5 Hz to 16 kHz
    inline const float bandHz[numBands] = { 31.5f, 63.0f, 125.0f, 250.0f, 500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f };

    // what one stretch of sound is like
    struct Frame
    {
        float band[numBands] {};      // power in each octave (linear, relative: only the shape matters)
        float energyDb = -100.0f;     // its level (RMS of left + right, dB)
        float width = 0.0f;           // 0 = mono (or one side only), 1 = fully wide
        float balance = 0.0f;         // -1 all on the left .. +1 all on the right
    };

    // Works a Frame out of recent samples (message thread; the test uses it too)
    class Analyser
    {
    public:
        static constexpr int order = 12, length = 1 << order;     // 4096 samples: ~85 ms at 48 kHz
        Analyser();
        Frame analyse (const float* l, const float* r, double sampleRate);   // `length` samples each
    private:
        juce::dsp::FFT fft { order };
        std::vector<float> window, work;
    };

    // One track as the map shows it
    struct Track
    {
        te::AudioTrack::Ptr track;
        te::Plugin::Ptr headroom;                 // its probe
        LevelWatcher meter;                       // the same post-fader meter as its mixer strip
        juce::uint64 seen = 0;
        te::EditItemID id, group;                 // group: its folder, or itself when it's in none
        juce::String name;
        juce::Colour colour;                      // its own, else its folder's, else grey (as the track list shows it)
        int number = 0;                           // its number in the track list (folders count, as there)
        bool muted = false;                       // muted in the project (itself, its folder, or another track's solo)
        float pan = 0.0f, faderDb = 0.0f, wet = 0.0f;   // from the project

        // live
        float levelDb = -100.0f, amp = 0.0f;      // the meter (dB), and as 0..1 for drawing
        float ring = 1.0f;                        // a hit's ring: 0 just hit .. 1 gone
        float fast[numBands];                     // the newest octave levels (dB): fast up, slow down
        float slow[numBands];                     // its usual octave power (long-term, linear)
        float width = 0.0f, balance = 0.0f;
        float loud = -100.0f;                     // its usual level while playing (dB)
        float loudPre = -100.0f;                  // the same, before its fader (dB)
        float showDb = -100.0f;                   // the level as drawn: the meter's, smoothed every frame (dB)
        float probeDb = -100.0f;                  // the last measured stretch's level, before the fader (dB)
        bool heard = false;                       // it has played since the map opened
        bool analysed = false;                    // its sound has been measured (so its place up / down is known)
        int frames = 0;                           // how many stretches of it were measured

        // where it goes (worked out from the above) and where it's drawn (easing towards it)
        float x = 0.0f, fc = 0.5f, spread = 0.1f, depth = 0.3f, base = 18.0f, spreadX = 0.0f;
        float sx = 0.0f, sfc = 0.5f, sdepth = 0.3f;
        int lo = 0, hi = 0;                       // the octaves it mostly plays in
        bool placed = false;

        Track();
    };

    struct Group
    {
        te::EditItemID id;
        juce::String name;
        juce::Colour colour;
        int number = 0;                           // a folder's number in the track list
        bool folder = false;
        std::vector<Track*> tracks;
    };

    struct Clash { Track* a; Track* b; float score; int lo, hi; };

    // what you chose in the map; kept while the app runs, so the window opens the way you left it
    struct State
    {
        std::set<te::EditItemID> open, hidden, solo;          // open: folders opened in the list
        std::set<te::EditItemID> seenFolders;                 // folders the list has met (a new one opens as the project has it)
        struct Heard                                          // what the map measured of a track: kept while the project is open,
        {                                                     // so closing and reopening the map doesn't forget it
            float fast[numBands] {}, slow[numBands] {};
            float width = 0.0f, balance = 0.0f, loudPre = -100.0f;
            int frames = 0;
            bool analysed = false, heard = false;
            juce::String name;                                // (a new track that happens to get a gone one's id isn't it)
        };
        std::map<te::EditItemID, Heard> heard;
        bool threeD = false, top = false;
    };

    class Model;
    class TreeList;
    class MapView;
    class InfoBar;

    // The window's content
    class Content : public juce::Component, private juce::ValueTree::Listener, private juce::AsyncUpdater, private juce::ChangeListener
    {
    public:
        Content (ViewState&, State&);
        ~Content() override;
        void resized() override;
        void paint (juce::Graphics&) override;
        void releaseEdit();                           // the project is about to close: let go of everything in it
        void editChanged();
        std::function<void()> onPlay;                 // the transport button (plays / stops the project)

        Model& getModel()                             { return *model; }
        MapView& getMap()                             { return *map; }
        void tick();                                  // one frame: measure, move, repaint
        void selectById (te::EditItemID);             // selects that track (or folder) in the project
        void setView (bool threeD, bool top);         // 2D / 3D, angled / from above
        void layoutTree();
        bool frozen = false;                          // the test: no measuring, what it put in stays

    private:
        friend class TreeList;
        friend class MapView;
        friend class InfoBar;
        friend int runTest (te::Engine&, juce::PropertiesFile&);
        ViewState& view;
        State& state;
        std::unique_ptr<Model> model;
        std::unique_ptr<TreeList> tree;
        std::unique_ptr<MapView> map;
        std::unique_ptr<InfoBar> info;
        juce::Viewport scroller;
        DButton allBtn { DButton::Kind::ib, {}, nullptr };
        juce::VBlankAttachment vblank;
        juce::ValueTree watched;
        double lastFrame = 0.0, lastFacts = 0.0, lastMeters = 0.0;
        bool idle = false, wasPlaying = false;
        juce::uint64 lastLook = 0;                 // what the map showed last time it drew (a fingerprint)
        juce::uint64 look() const;
        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
        // a track (or a plugin) added, removed or moved: the list follows; notes, clips and automation don't matter here
        static bool matters (const juce::ValueTree& parent, const juce::ValueTree& child)
        {
            return parent.hasType (te::IDs::EDIT) || child.hasType (te::IDs::TRACK) || child.hasType (te::IDs::PLUGIN);
        }
        void valueTreeChildAdded (juce::ValueTree& p, juce::ValueTree& c) override         { if (matters (p, c)) triggerAsyncUpdate(); }
        void valueTreeChildRemoved (juce::ValueTree& p, juce::ValueTree& c, int) override  { if (matters (p, c)) triggerAsyncUpdate(); }
        void valueTreeChildOrderChanged (juce::ValueTree& p, int, int) override            { if (p.hasType (te::IDs::EDIT)) triggerAsyncUpdate(); }
        void handleAsyncUpdate() override;
        void changeListenerCallback (juce::ChangeBroadcaster*) override;              // the selection changed
        void redraw();                                // the list, the map and the line under it
    };

    // The window: a real window (Windows' own title bar), so it can go on a second screen, be resized and maximised.
    class Window : public juce::DocumentWindow
    {
    public:
        Window (ViewState&, State&, juce::PropertiesFile&);
        ~Window() override;
        void closeButtonPressed() override            { if (onClose) juce::MessageManager::callAsync ([f = onClose] { f(); }); }
        bool keyPressed (const juce::KeyPress&) override;
        Content& content()                            { return inner; }
        std::function<void()> onClose;
        std::function<bool (const juce::KeyPress&)> onKey;      // the song's keys (Space, undo, save...) still work here
    private:
        MixProbe::Listen listening;                   // every track's probe records while this is open
        Content inner;
        juce::PropertiesFile& props;
        std::unique_ptr<juce::TooltipWindow> tips;
    };

    // the build machine's check: measuring, placing, the folder list and pictures of both views
    int runTest (te::Engine&, juce::PropertiesFile&);
}
