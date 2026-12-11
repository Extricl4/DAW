#pragma once
#include <JuceHeader.h>
#include <atomic>

// What the Mix Map listens to: a track's sound just before its fader (after its effects), kept in a small ring of
// recent samples. It sits in each track's hidden headroom stage (Headroom.h), so nothing is added to the project.
// While no Mix Map is open it costs one atomic read per block; while one is open, a copy of the block.
//
// One writer (the audio thread, or an export's render thread) and one reader (the message thread). The reader takes
// the newest samples without consuming them; a block written while it reads can tear the oldest part of what it
// reads, which only ever smudges one analysis frame of a picture.
class MixProbe
{
public:
    static inline std::atomic<int> listeners { 0 };      // open Mix Maps (and the Mix Map test)
    static constexpr int size = 8192;                    // a power of two; ~170 ms at 48 kHz

    struct Listen                                        // while one exists, every probe records
    {
        Listen()  { ++listeners; }
        ~Listen() { --listeners; }
        JUCE_DECLARE_NON_COPYABLE (Listen)
    };

    // audio thread: the block as it is (one channel or two)
    void write (const juce::AudioBuffer<float>& b, int start, int n) noexcept
    {
        if (listeners.load (std::memory_order_relaxed) == 0 || n <= 0 || b.getNumChannels() == 0)
            return;
        const float* l = b.getReadPointer (0, start);
        const float* r = b.getNumChannels() > 1 ? b.getReadPointer (1, start) : l;
        if (n > size) { l += n - size; r += n - size; n = size; }
        auto w = written.load (std::memory_order_relaxed);
        int at = (int) (w & (size - 1));
        for (int done = 0; done < n;)
        {
            const int run = juce::jmin (n - done, size - at);
            std::memcpy (bufL + at, l + done, (size_t) run * sizeof (float));
            std::memcpy (bufR + at, r + done, (size_t) run * sizeof (float));
            done += run;
            at = (at + run) & (size - 1);
        }
        written.store (w + (juce::uint64) n, std::memory_order_release);
    }

    // message thread: the newest `n` samples (n <= size) into l and r. Returns how many samples arrived since
    // `seen` (which it moves on); 0 = nothing new, and then l and r are left alone.
    int readNewest (float* l, float* r, int n, juce::uint64& seen) const noexcept
    {
        const auto w = written.load (std::memory_order_acquire);
        if (w == seen) return 0;
        const auto fresh = (int) juce::jmin ((juce::uint64) size, w - seen);
        seen = w;
        n = juce::jmin (n, size);
        if (w < (juce::uint64) n)
        {
            // not that much written yet: silence in front
            const int have = (int) w;
            juce::FloatVectorOperations::clear (l, n - have);
            juce::FloatVectorOperations::clear (r, n - have);
            std::memcpy (l + n - have, bufL, (size_t) have * sizeof (float));
            std::memcpy (r + n - have, bufR, (size_t) have * sizeof (float));
            return fresh;
        }
        int at = (int) ((w - (juce::uint64) n) & (size - 1));
        for (int done = 0; done < n;)
        {
            const int run = juce::jmin (n - done, size - at);
            std::memcpy (l + done, bufL + at, (size_t) run * sizeof (float));
            std::memcpy (r + done, bufR + at, (size_t) run * sizeof (float));
            done += run;
            at = (at + run) & (size - 1);
        }
        return fresh;
    }

    juce::uint64 totalWritten() const noexcept      { return written.load (std::memory_order_acquire); }
    std::atomic<double> sampleRate { 48000.0 };

private:
    float bufL[size] {}, bufR[size] {};
    std::atomic<juce::uint64> written { 0 };
};
