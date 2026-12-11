#pragma once
#include <JuceHeader.h>
#include <map>
#include <mutex>
#include <set>

// What audio files look like, for drawing waveforms: the lowest, highest and average (RMS) level of every
// 64 samples (and of every 2048, for zoomed-out views), worked out in the background once per file and kept
// in a cache folder so projects open with their waveforms straight away. Zoomed in further than that, the
// drawing reads the samples themselves (readSamples).
class WavePeaks : private juce::AsyncUpdater, private juce::Timer
{
public:
    explicit WavePeaks (juce::File cacheFolder);
    ~WavePeaks() override;

    struct Peaks
    {
        static constexpr int fineBin = 64, coarseBin = 2048, maxChannels = 2;
        double sampleRate = 44100.0;
        juce::int64 length = 0;                  // samples
        int channels = 1;                        // drawn ones (the first two of a file with more)
        // per bin and channel: min, max, rms, as 16-bit (32767 = full scale). Index: (bin * channels + channel) * 3
        std::vector<int16_t> fine, coarse;
        int bins (bool coarseLevel) const       { return (int) ((coarseLevel ? coarse : fine).size() / (size_t) (channels * 3)); }
        void makeCoarse();
    };

    // The peaks if they're known. Otherwise starts on them, returns nullptr, and calls onReady later.
    std::shared_ptr<const Peaks> peaksFor (const juce::File&);
    std::function<void()> onReady;               // called on the message thread when new peaks are ready

    // Samples straight from the file (message thread; for views zoomed in closer than 64 samples a pixel).
    bool readSamples (const juce::File&, juce::int64 start, int num, juce::AudioBuffer<float>& dest);

    static Peaks compute (juce::AudioFormatReader&, const std::function<bool()>& shouldStop = {});
    static bool save (const Peaks&, const juce::String& key, const juce::File&);
    static bool load (Peaks&, const juce::String& key, const juce::File&);

    bool busy();                                  // (for tests) still working on a file
    void deliverNow()                             { handleUpdateNowIfNeeded(); }   // (for tests) call onReady now if it's due
    bool hasNews() const                          { return isUpdatePending(); }

private:
    struct Job;
    juce::File folder;
    juce::ThreadPool pool { juce::ThreadPoolOptions().withThreadName ("Waveforms").withNumberOfThreads (1)
                                                     .withDesiredThreadPriority (juce::Thread::Priority::low) };
    std::mutex lock;
    std::map<juce::String, std::shared_ptr<const Peaks>> found;   // key: path + size + date
    // memory: the waveforms not drawn for the longest time are let go past a budget (their cache files stay,
    // so they come back quickly if needed again)
    std::map<juce::String, juce::uint32> lastUsed;                // key -> when it was last drawn
    size_t foundBytes = 0;
    static constexpr size_t budgetBytes = (size_t) 160 << 20;   // 160 MB: about five hours of stereo audio
    void trimToBudget();                                           // (with the lock held)
public:
    size_t memoryUsed()                           { const std::scoped_lock sl (lock); return foundBytes; }   // (for tests)
    static size_t sizeOf (const Peaks& p)         { return (p.fine.size() + p.coarse.size()) * sizeof (int16_t); }
private:
    std::set<juce::String> pending;                              // paths
    juce::AudioFormatManager formats;                             // message thread only

    // What the file system said about each file lately (message thread only): drawing many clips of the same
    // file asks again only once a second.
    struct Checked { juce::String key; bool exists = false, settling = false; juce::uint32 at = 0, missingSince = 0; };
    std::map<juce::String, Checked> checked;

    static juce::String keyFor (const juce::File&);
    juce::File cacheFileFor (const juce::String& key) const;
    void finished (const juce::String& key, std::shared_ptr<const Peaks>);
    void handleAsyncUpdate() override             { if (onReady) onReady(); }
    void timerCallback() override                 { stopTimer(); if (onReady) onReady(); }   // ask again for files that were still being written
};
