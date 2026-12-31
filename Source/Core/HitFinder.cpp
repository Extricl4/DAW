#include "HitFinder.h"

// How it hears a hit: the signal is split into ~5 ms steps and the loudness of each step is measured,
// with the highs lifted (a pick or a drum hit is mostly highs, a ringing low note mostly isn't).
// A hit is a sudden rise of 6 dB or more that stands out from the steps around it. Its exact spot is
// then found in a finer envelope: the first moment it climbs clearly above what was already ringing.
// Quiet noise (40 dB under the loudest part) and the slow swell of a note aren't hits.

namespace
{
    constexpr int fineStep = 32;          // samples per point of the fine envelope (~0.7 ms)
}

HitFinder::Hits HitFinder::findHits (juce::AudioFormatReader& r, const std::function<bool()>& shouldStop)
{
    Hits hits;
    const double sr = r.sampleRate;
    const juce::int64 total = r.lengthInSamples;
    if (sr <= 0.0 || total <= 0)
        return hits;

    const int hop = sr > 60000.0 ? 512 : 256;                     // ~5 ms
    const int fpp = hop / fineStep;                                // fine points per hop
    const int chans = juce::jlimit (1, 2, (int) r.numChannels);
    const int block = hop * 256;

    std::vector<float> level;                                      // dB per hop
    std::vector<float> fine;                                       // peak per fine step
    level.reserve ((size_t) (total / hop + 1));
    fine.reserve ((size_t) (total / fineStep + 1));

    juce::AudioBuffer<float> buf (chans, block);
    float prev = 0.0f;
    for (juce::int64 pos = 0; pos < total; pos += block)
    {
        if (shouldStop && shouldStop())
            return {};
        const int n = (int) std::min ((juce::int64) block, total - pos);
        buf.clear();
        if (! r.read (&buf, 0, n, pos, true, chans > 1))
            break;
        const float* a = buf.getReadPointer (0);
        const float* b = buf.getReadPointer (chans > 1 ? 1 : 0);

        for (int i = 0; i < n; i += hop)
        {
            const int m = std::min (hop, n - i);
            double e = 0.0;
            for (int j = 0; j < m; j += fineStep)
            {
                float peak = 0.0f;
                const int q = std::min (fineStep, m - j);
                for (int s = 0; s < q; ++s)
                {
                    const float x = 0.5f * (a[i + j + s] + b[i + j + s]);
                    const float y = x - 0.97f * prev;              // lift the highs: attacks stand out
                    prev = x;
                    e += (double) y * y;
                    peak = std::max (peak, std::abs (y));
                }
                fine.push_back (peak);
            }
            level.push_back ((float) (10.0 * std::log10 (e / std::max (1, m) + 1.0e-12)));
        }
    }

    const int frames = (int) level.size();
    if (frames < 4)
        return hits;

    const float loudest = *std::max_element (level.begin(), level.end());
    const float floorDb = loudest - 40.0f;                         // quieter than this is noise, not playing

    // how much each step rises above the steps just before it
    std::vector<float> rise ((size_t) frames, 0.0f);
    for (int k = 3; k < frames; ++k)
    {
        const float before = std::max ({ level[(size_t) k - 2], level[(size_t) k - 3] });
        rise[(size_t) k] = std::max (0.0f, level[(size_t) k] - before);
    }

    const int window = 8;                                          // +-40 ms for the local average
    const double minGapSec = 0.040;                                // two hits can't be closer than 40 ms
    double lastHit = -1.0;
    std::vector<float> near;
    near.reserve (2 * window + 1);

    for (int k = 3; k < frames - 1; ++k)
    {
        const float d = rise[(size_t) k];
        if (d < 6.0f || level[(size_t) k] < floorDb)
            continue;
        if (d < rise[(size_t) k - 1] || d <= rise[(size_t) k + 1])  // the top of the rise only
            continue;

        near.clear();
        for (int j = std::max (0, k - window); j <= std::min (frames - 1, k + window); ++j)
            near.push_back (rise[(size_t) j]);
        std::nth_element (near.begin(), near.begin() + (long) near.size() / 2, near.end());
        if (d < near[near.size() / 2] + 4.0f)                      // must stand out from what's around it
            continue;

        // the exact spot: the first fine point that climbs 30% of the way from what was already ringing
        // (the 10-15 ms before) to the attack's peak
        const int f0 = std::max (0, (k - 2) * fpp), f1 = std::min ((int) fine.size(), (k + 3) * fpp);
        float peak = 0.0f, base = 0.0f;
        for (int f = k * fpp; f < f1; ++f) peak = std::max (peak, fine[(size_t) f]);
        for (int f = std::max (0, (k - 5) * fpp); f < f0; ++f) base = std::max (base, fine[(size_t) f]);
        const float threshold = base + 0.3f * (peak - base);
        int at = k * fpp;
        for (int f = f0; f < f1; ++f)
            if (fine[(size_t) f] >= threshold) { at = f; break; }

        const double t = at * (double) fineStep / sr;
        if (lastHit >= 0.0 && t - lastHit < minGapSec)
            continue;
        hits.push_back (t);
        lastHit = t;
    }
    return hits;
}

//==============================================================================
struct HitFinder::Job : public juce::ThreadPoolJob
{
    Job (HitFinder& o, juce::File f, juce::String k) : juce::ThreadPoolJob ("hits"), owner (o), file (std::move (f)), key (std::move (k)) {}

    JobStatus runJob() override
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        auto hits = std::make_shared<Hits>();
        try
        {
            if (std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file)); reader != nullptr)
                *hits = findHits (*reader, [this] { return shouldExit(); });
        }
        catch (const std::exception&)          // a file that claims an impossible length: no hits, nothing stops
        {
            hits->clear();
        }
        if (! shouldExit())
            owner.finished (key, std::move (hits));
        return jobHasFinished;
    }

    HitFinder& owner;
    juce::File file;
    juce::String key;
};

HitFinder::HitFinder (te::Engine& e) : engine (e) {}

HitFinder::~HitFinder()
{
    stopTimer();
    pool.removeAllJobs (true, 4000);
    cancelPendingUpdate();                     // (after the jobs: one may have finished while it was being stopped)
}

juce::String HitFinder::keyFor (const juce::File& f)
{
    return f.getFullPathName() + "|" + juce::String (f.getSize()) + "|" + juce::String (f.getLastModificationTime().toMilliseconds());
}

std::shared_ptr<const HitFinder::Hits> HitFinder::hitsFor (const juce::File& f)
{
    // what the disk said about the file lately: drawing asks many times a second, the disk is asked once a second
    const auto now = juce::Time::getMillisecondCounter();
    auto& c = checked[f.getFullPathName()];
    if (c.at == 0 || now - c.at > 1000)
    {
        c.at = now;
        c.key = f.existsAsFile() ? keyFor (f) : juce::String();
    }
    if (c.key.isEmpty())
        return {};
    {
        const std::scoped_lock sl (lock);
        if (auto it = found.find (c.key); it != found.end())
            return it->second;
        if (pending.count (f.getFullPathName()) > 0)
            return {};
        // still being written (a recording in progress): look again once it's settled
        if (juce::Time::getCurrentTime() - f.getLastModificationTime() < juce::RelativeTime::seconds (2.0))
        {
            c.at = 0;
            if (! isTimerRunning()) startTimer (2500);
            return {};
        }
        pending.insert (f.getFullPathName());
    }
    pool.addJob (new Job (*this, f, c.key), true);
    return {};
}

void HitFinder::finished (const juce::String& key, std::shared_ptr<const Hits> hits)
{
    {
        const std::scoped_lock sl (lock);
        auto path = key.upToFirstOccurrenceOf ("|", false, false);
        pending.erase (path);
        for (auto it = found.begin(); it != found.end();)          // an older version of the same file: forget it
            it = it->first.startsWith (path + "|") ? found.erase (it) : std::next (it);
        found[key] = std::move (hits);
    }
    triggerAsyncUpdate();
}
