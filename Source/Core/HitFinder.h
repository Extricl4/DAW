#pragma once
#include <JuceHeader.h>

namespace te = tracktion;

// Finds the hits (attacks) in audio files: each pick or strum in a guitar take, each drum hit.
// Each file is analysed once, on a background thread, and remembered (by name, size and date).
class HitFinder : private juce::AsyncUpdater, private juce::Timer
{
public:
    explicit HitFinder (te::Engine&);
    ~HitFinder() override;

    using Hits = std::vector<double>;                 // seconds into the file, in order

    // The hits if they're known. Otherwise starts finding them, returns nullptr, and calls onFound later.
    std::shared_ptr<const Hits> hitsFor (const juce::File&);

    std::function<void()> onFound;                    // called on the message thread when new hits are ready
    void deliverNow()                                 { handleUpdateNowIfNeeded(); }   // (for tests) call onFound now if it's due
    bool hasNews() const                              { return isUpdatePending(); }    // (for tests) found something since

    // The analysis itself (also used by the self-test).
    static Hits findHits (juce::AudioFormatReader&, const std::function<bool()>& shouldStop = {});

private:
    struct Job;
    te::Engine& engine;
    juce::ThreadPool pool { juce::ThreadPoolOptions().withThreadName ("Hit finder").withNumberOfThreads (1)
                                                     .withDesiredThreadPriority (juce::Thread::Priority::low) };
    std::mutex lock;
    std::map<juce::String, std::shared_ptr<const Hits>> found;   // key: path + size + date
    std::set<juce::String> pending;
    struct Checked { juce::String key; juce::uint32 at = 0; };
    std::map<juce::String, Checked> checked;                     // (message thread only) path -> its key, asked once a second

    static juce::String keyFor (const juce::File&);
    void finished (const juce::String& key, std::shared_ptr<const Hits>);
    void handleAsyncUpdate() override                 { if (onFound) onFound(); }
    void timerCallback() override                     { stopTimer(); if (onFound) onFound(); }   // ask again for files that were still being written
};
