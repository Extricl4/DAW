#include "WavePeaks.h"

static int16_t toShort (float v)    { return (int16_t) juce::jlimit (-32767, 32767, juce::roundToInt (v * 32767.0f)); }

void WavePeaks::Peaks::makeCoarse()
{
    constexpr int group = coarseBin / fineBin;
    const int nf = bins (false), nc = (nf + group - 1) / group;
    coarse.assign ((size_t) (nc * channels * 3), 0);
    for (int b = 0; b < nc; ++b)
        for (int c = 0; c < channels; ++c)
        {
            int lo = 32767, hi = -32767;
            double sumSq = 0.0;
            int n = 0;
            for (int f = b * group; f < std::min (nf, (b + 1) * group); ++f, ++n)
            {
                auto* s = &fine[(size_t) ((f * channels + c) * 3)];
                lo = std::min (lo, (int) s[0]);
                hi = std::max (hi, (int) s[1]);
                sumSq += (double) s[2] * s[2];
            }
            auto* d = &coarse[(size_t) ((b * channels + c) * 3)];
            d[0] = (int16_t) (n > 0 ? lo : 0);
            d[1] = (int16_t) (n > 0 ? hi : 0);
            d[2] = (int16_t) (n > 0 ? std::sqrt (sumSq / n) : 0.0);
        }
}

WavePeaks::Peaks WavePeaks::compute (juce::AudioFormatReader& reader, const std::function<bool()>& shouldStop)
{
    Peaks p;
    p.sampleRate = reader.sampleRate > 0 ? reader.sampleRate : 44100.0;
    p.length = std::max ((juce::int64) 0, reader.lengthInSamples);
    p.channels = juce::jlimit (1, Peaks::maxChannels, (int) reader.numChannels);
    const auto nb = (int) ((p.length + Peaks::fineBin - 1) / Peaks::fineBin);
    p.fine.assign ((size_t) nb * (size_t) p.channels * 3, 0);

    constexpr int binsPerBlock = 1024;
    juce::AudioBuffer<float> buf (p.channels, Peaks::fineBin * binsPerBlock);
    for (int first = 0; first < nb; first += binsPerBlock)
    {
        if (shouldStop && shouldStop()) return {};
        const auto pos = (juce::int64) first * Peaks::fineBin;
        const int n = (int) std::min ((juce::int64) buf.getNumSamples(), p.length - pos);
        buf.clear();
        if (! reader.read (&buf, 0, n, pos, true, p.channels > 1))
            break;
        for (int b = first; b < std::min (nb, first + binsPerBlock); ++b)
        {
            const int s0 = (b - first) * Peaks::fineBin, s1 = std::min (n, s0 + Peaks::fineBin);
            for (int c = 0; c < p.channels; ++c)
            {
                auto* x = buf.getReadPointer (c);
                float lo = 0.0f, hi = 0.0f;
                double sumSq = 0.0;
                if (s1 > s0) { lo = hi = x[s0]; }
                for (int s = s0; s < s1; ++s)
                {
                    lo = std::min (lo, x[s]);
                    hi = std::max (hi, x[s]);
                    sumSq += (double) x[s] * x[s];
                }
                auto* d = &p.fine[(size_t) ((b * p.channels + c) * 3)];
                d[0] = toShort (lo);
                d[1] = toShort (hi);
                d[2] = toShort (s1 > s0 ? (float) std::sqrt (sumSq / (s1 - s0)) : 0.0f);
            }
        }
    }
    p.makeCoarse();
    return p;
}

//==============================================================================
// The cache file: a short header (which file and version of it this is), then the fine level as it is in memory.
static constexpr int cacheMagic = 0x5044574d;      // "MWDP"
static constexpr int cacheVersion = 1;

bool WavePeaks::save (const Peaks& p, const juce::String& key, const juce::File& f)
{
    f.getParentDirectory().createDirectory();
    auto temp = f.getSiblingFile (f.getFileName() + ".part");
    {
        juce::FileOutputStream out (temp);
        if (! out.openedOk()) return false;
        out.setPosition (0);
        out.truncate();
        out.writeInt (cacheMagic);
        out.writeInt (cacheVersion);
        out.writeString (key);
        out.writeDouble (p.sampleRate);
        out.writeInt64 (p.length);
        out.writeInt (p.channels);
        out.writeInt (p.bins (false));
        out.write (p.fine.data(), p.fine.size() * sizeof (int16_t));
        out.flush();
        if (out.getStatus().failed()) { temp.deleteFile(); return false; }
    }
    return temp.moveFileTo (f);           // whole or not at all
}

bool WavePeaks::load (Peaks& p, const juce::String& key, const juce::File& f)
{
    juce::FileInputStream in (f);
    if (! in.openedOk() || in.readInt() != cacheMagic || in.readInt() != cacheVersion || in.readString() != key)
        return false;
    p.sampleRate = in.readDouble();
    p.length = in.readInt64();
    p.channels = in.readInt();
    const int nb = in.readInt();
    if (p.sampleRate <= 0 || p.length < 0 || p.channels < 1 || p.channels > Peaks::maxChannels || nb < 0
        || (juce::int64) nb != (p.length + Peaks::fineBin - 1) / Peaks::fineBin)
        return false;
    // (the size is checked before any memory is asked for: a damaged file can't ask for the impossible)
    const auto bytes = (size_t) nb * (size_t) p.channels * 3 * sizeof (int16_t);
    if (in.getTotalLength() - in.getPosition() != (juce::int64) bytes || bytes > (size_t) std::numeric_limits<int>::max())
        return false;
    p.fine.assign (bytes / sizeof (int16_t), 0);
    if ((size_t) in.read (p.fine.data(), (int) bytes) != bytes)
        return false;
    p.makeCoarse();
    return true;
}

//==============================================================================
struct WavePeaks::Job : public juce::ThreadPoolJob
{
    Job (WavePeaks& o, juce::File f, juce::String k, juce::File c)
        : juce::ThreadPoolJob ("waveform"), owner (o), file (std::move (f)), key (std::move (k)), cache (std::move (c)) {}

    JobStatus runJob() override
    {
        auto peaks = std::make_shared<Peaks>();
        try
        {
            if (load (*peaks, key, cache))
            {
                cache.setLastModificationTime (juce::Time::getCurrentTime());   // still in use: keep it
            }
            else
            {
                juce::AudioFormatManager formats;
                formats.registerBasicFormats();
                if (std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file)); reader != nullptr)
                {
                    *peaks = compute (*reader, [this] { return shouldExit(); });
                    if (! shouldExit() && peaks->length > 0)
                        save (*peaks, key, cache);
                }
            }
        }
        catch (const std::exception&)          // a file that claims an impossible length: it's drawn empty, nothing stops
        {
            *peaks = {};
        }
        if (! shouldExit())
            owner.finished (key, std::move (peaks));
        return jobHasFinished;
    }

    WavePeaks& owner;
    juce::File file;
    juce::String key;
    juce::File cache;
};

WavePeaks::WavePeaks (juce::File cacheFolder) : folder (std::move (cacheFolder))
{
    formats.registerBasicFormats();

    // forget waveforms of files that haven't been looked at for a long time
    pool.addJob ([dir = folder]
    {
        const auto old = juce::Time::getCurrentTime() - juce::RelativeTime::days (120);
        for (const auto& entry : juce::RangedDirectoryIterator (dir, false, "*.peaks;*.part", juce::File::findFiles))
            if (entry.getModificationTime() < old || entry.getFile().hasFileExtension ("part"))
                entry.getFile().deleteFile();
    });
}

WavePeaks::~WavePeaks()
{
    stopTimer();
    pool.removeAllJobs (true, 4000);
    cancelPendingUpdate();                     // (after the jobs: one may have finished while it was being stopped)
}

juce::String WavePeaks::keyFor (const juce::File& f)
{
    return f.getFullPathName() + "|" + juce::String (f.getSize()) + "|" + juce::String (f.getLastModificationTime().toMilliseconds());
}

juce::File WavePeaks::cacheFileFor (const juce::String& key) const
{
    return folder.getChildFile (juce::String::toHexString (key.hashCode64()) + ".peaks");
}

std::shared_ptr<const WavePeaks::Peaks> WavePeaks::peaksFor (const juce::File& f)
{
    const auto now = juce::Time::getMillisecondCounter();
    auto& c = checked[f.getFullPathName()];
    if (c.at == 0 || now - c.at > 1000)
    {
        c.at = now;
        c.exists = f.existsAsFile();
        c.key = c.exists ? keyFor (f) : juce::String();
        c.settling = c.exists && juce::Time::getCurrentTime() - f.getLastModificationTime() < juce::RelativeTime::seconds (0.5);
        if (c.exists) c.missingSince = 0;
        else if (c.missingSince == 0) c.missingSince = now;
    }
    if (! c.exists)
    {
        // not there (yet): a reversed clip's file is still being made, for example. Look again for a minute.
        if (now - c.missingSince < 60000 && ! isTimerRunning()) startTimer (600);
        return {};
    }
    {
        const std::scoped_lock sl (lock);
        if (auto it = found.find (c.key); it != found.end())
        {
            lastUsed[c.key] = now;
            return it->second;
        }
        if (pending.count (f.getFullPathName()) > 0)
            return {};
        // still being written: look again in a moment (a file that keeps changing would otherwise be read again and again)
        if (c.settling)
        {
            c.at = 0;
            if (! isTimerRunning()) startTimer (600);
            return {};
        }
        pending.insert (f.getFullPathName());
    }
    pool.addJob (new Job (*this, f, c.key, cacheFileFor (c.key)), true);
    return {};
}

void WavePeaks::finished (const juce::String& key, std::shared_ptr<const Peaks> peaks)
{
    {
        const std::scoped_lock sl (lock);
        auto path = key.upToFirstOccurrenceOf ("|", false, false);
        pending.erase (path);
        for (auto it = found.begin(); it != found.end();)          // an older version of the same file: forget it
        {
            if (it->first.startsWith (path + "|"))
            {
                foundBytes -= it->second != nullptr ? sizeOf (*it->second) : 0;
                lastUsed.erase (it->first);
                it = found.erase (it);
            }
            else
                ++it;
        }
        foundBytes += peaks != nullptr ? sizeOf (*peaks) : 0;
        lastUsed[key] = juce::Time::getMillisecondCounter();
        found[key] = std::move (peaks);
        trimToBudget();
    }
    triggerAsyncUpdate();
}

void WavePeaks::trimToBudget()
{
    // the least recently drawn go first; whatever a clip on screen holds stays alive with it (shared)
    while (foundBytes > budgetBytes && found.size() > 1)
    {
        auto oldest = found.end();
        juce::uint32 oldestAt = 0;
        const auto now = juce::Time::getMillisecondCounter();
        for (auto it = found.begin(); it != found.end(); ++it)
        {
            const auto age = now - lastUsed[it->first];
            if (oldest == found.end() || age > oldestAt) { oldest = it; oldestAt = age; }
        }
        if (oldest == found.end() || oldestAt < 2000) break;   // all drawn just now: keep them
        foundBytes -= oldest->second != nullptr ? sizeOf (*oldest->second) : 0;
        lastUsed.erase (oldest->first);
        found.erase (oldest);
    }
}

bool WavePeaks::busy()
{
    const std::scoped_lock sl (lock);
    return ! pending.empty() || isTimerRunning();
}

bool WavePeaks::readSamples (const juce::File& f, juce::int64 start, int num, juce::AudioBuffer<float>& dest)
{
    // opened just for this: an open file can't be moved or deleted on Windows
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));
    if (reader == nullptr || num <= 0)
        return false;
    const int ch = juce::jlimit (1, Peaks::maxChannels, (int) reader->numChannels);
    dest.setSize (ch, num, false, false, true);
    dest.clear();
    return reader->read (&dest, 0, num, start, true, ch > 1);
}
