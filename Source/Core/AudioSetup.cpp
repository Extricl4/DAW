#include "AudioSetup.h"
#include "CrashReport.h"

namespace
{
    juce::AudioIODeviceType* findType (juce::AudioDeviceManager& adm, const juce::String& name)
    {
        for (auto* t : adm.getAvailableDeviceTypes())
            if (t != nullptr && t->getTypeName() == name)
                return t;
        return nullptr;
    }

    // Drivers that aren't an audio interface's own. They're never picked for you (you can still choose them).
    bool isGenericDriver (const juce::String& name)
    {
        auto n = name.toLowerCase();
        for (auto* g : { "generic low latency", "asio4all", "flexasio", "wasapi", "voicemeeter", "realtek", "obs", "asio link" })
            if (n.contains (g))
                return true;
        return false;
    }

    juce::String rateText (double r)
    {
        if (r < 1000.0) return juce::String ((int) r) + " Hz";
        auto k = r / 1000.0;
        return juce::String (k, std::abs (k - std::round (k)) < 0.01 ? 0 : 1) + " kHz";
    }

    juce::String shortType (const juce::String& type)
    {
        if (type.startsWith ("Windows Audio")) return "WASAPI";
        return type;
    }
}

AudioSetup::AudioSetup (te::Engine& e, juce::PropertiesFile& p)
    : engine (e), props (p), adm (e.getDeviceManager().deviceManager)
{
    engine.getDeviceManager().addChangeListener (this);
}

AudioSetup::~AudioSetup()
{
    engine.getDeviceManager().removeChangeListener (this);
}

void AudioSetup::applyInputPrefs (te::Engine& engine, juce::PropertiesFile& props)
{
    auto& dm = engine.getDeviceManager();

    // Inputs start as single channels (Input 1 your guitar, Input 2 your mic); a track's channel button
    // pairs two of them, and the engine remembers the pairs for each driver.
    // Settings > Recording: the file type and quality new takes are written in
    auto& afm = engine.getAudioFileFormatManager();
    auto type = props.getValue ("recordFormat", "WAV");
    auto* format = type == "AIFF" ? afm.getAiffFormat() : type == "FLAC" ? afm.getFlacFormat() : afm.getWavFormat();
    const int wanted = props.getIntValue ("recordBits", 24);
    for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
        if (auto* w = dm.getWaveInDevice (i))
        {
            if (format != nullptr && w->getOutputFormat() != format->getFormatName())
                w->setOutputFormat (format->getFormatName());
            // FLAC has no 32-bit float: the nearest it can do
            auto depths = w->getAvailableBitDepths();
            int bits = depths.contains (wanted) ? wanted : depths.contains (24) ? 24 : depths.getLast();
            if (bits > 0 && w->getBitDepth() != bits)
                w->setBitDepth (bits);
        }
}

void AudioSetup::changeListenerCallback (juce::ChangeBroadcaster*)
{
    applyInputPrefs (engine, props);       // a new device brings new inputs: set them up the same way
}

juce::String AudioSetup::open (const juce::String& type, const juce::String& out, const juce::String& in, double rate, int buffer)
{
    auto* t = findType (adm, type);
    if (t == nullptr)
        return type + " isn't available in this build";

    t->scanForDevices();
    if (out.isNotEmpty() && ! t->getDeviceNames (false).contains (out))
        return "it isn't connected";

    auto oldType = adm.getCurrentAudioDeviceType();
    auto oldSetup = adm.getAudioDeviceSetup();

    CrashReport::Doing doing ("Opening " + type + (out.isNotEmpty() ? " (" + out + ")" : juce::String()));
    if (oldType != type && adm.getCurrentAudioDevice() != nullptr)
    {
        // stop it first, then close it, then give the driver time to really let go of the hardware: some ASIO
        // drivers (Focusrite's among them) keep a thread of their own running for a moment after they're told to stop
        if (auto* dev = adm.getCurrentAudioDevice())
            dev->stop();
        juce::Thread::sleep (oldType == "ASIO" ? 200 : 50);
        adm.closeAudioDevice();
        juce::Thread::sleep (oldType == "ASIO" ? 600 : 250);
    }

    adm.setCurrentAudioDeviceType (type, true);
    auto setup = adm.getAudioDeviceSetup();
    setup.outputDeviceName = out;
    setup.inputDeviceName = in;
    setup.sampleRate = rate > 0 ? rate : 0.0;          // 0: whatever the device is set to
    setup.bufferSize = buffer > 0 ? buffer : 0;        // 0: the buffer size from the driver's own control panel
    setup.useDefaultInputChannels = true;              // every input and output
    setup.useDefaultOutputChannels = true;

    auto err = adm.setAudioDeviceSetup (setup, true);
    if (err.isEmpty() && adm.getCurrentAudioDevice() == nullptr)
        err = "it didn't start";

    if (err.isNotEmpty())
    {
        // go back to what worked before (after the same pause: straight back into a driver that was just let go
        // of is what makes some of them stumble)
        adm.closeAudioDevice();
        juce::Thread::sleep (type == "ASIO" || oldType == "ASIO" ? 600 : 250);
        if (adm.getCurrentAudioDeviceType() != oldType)
            adm.setCurrentAudioDeviceType (oldType, true);
        adm.setAudioDeviceSetup (oldSetup, true);
        if (adm.getCurrentAudioDevice() == nullptr)
            adm.restartLastAudioDevice();
    }
    return err;
}

bool AudioSetup::isOnPreferred() const
{
    return adm.getCurrentAudioDevice() != nullptr
        && adm.getCurrentAudioDeviceType() == props.getValue ("audioType")
        && adm.getAudioDeviceSetup().outputDeviceName == props.getValue ("audioOut");
}

void AudioSetup::rememberCurrent()
{
    auto* dev = adm.getCurrentAudioDevice();
    if (dev == nullptr)
        return;
    auto s = adm.getAudioDeviceSetup();
    props.setValue ("audioType", adm.getCurrentAudioDeviceType());
    props.setValue ("audioOut", s.outputDeviceName);
    props.setValue ("audioIn", s.inputDeviceName);
    props.setValue ("audioRate", dev->getCurrentSampleRate());
    props.setValue ("audioBuffer", dev->getCurrentBufferSizeSamples());
    props.saveIfNeeded();
    problem = {};
}

void AudioSetup::openPreferred()
{
    problem = {};
    auto type = props.getValue ("audioType");

    if (type.isEmpty())
    {
        // First run: use the audio interface's own ASIO driver if there is one.
        if (auto* asio = findType (adm, "ASIO"); asio != nullptr && ! props.getBoolValue ("asioChecked"))
        {
            asio->scanForDevices();
            for (auto& name : asio->getDeviceNames (false))
            {
                if (isGenericDriver (name))
                    continue;

                if (auto err = open ("ASIO", name, name, 0, 0); err.isEmpty())
                {
                    rememberCurrent();
                    props.setValue ("asioChecked", true);
                }
                else
                {
                    // keep it as the wish, so "try again" and the next start go for it
                    props.setValue ("audioType", "ASIO");
                    props.setValue ("audioOut", name);
                    props.setValue ("audioIn", name);
                    problem = name + " couldn't be opened (" + err + ").";
                }
                return;
            }
            props.setValue ("asioChecked", true);        // no interface driver: stay on Windows audio
        }
        return;
    }

    if (isOnPreferred())
        return;

    auto out = props.getValue ("audioOut");
    if (auto err = open (type, out, props.getValue ("audioIn"), props.getDoubleValue ("audioRate"), props.getIntValue ("audioBuffer")); err.isNotEmpty())
        problem = (out.isNotEmpty() ? out : type) + " couldn't be opened (" + err + ").";
    else
        props.setValue ("asioChecked", true);
}

juce::String AudioSetup::retry()
{
    auto type = props.getValue ("audioType");
    if (type.isEmpty())
    {
        openPreferred();
        return problem;
    }
    auto out = props.getValue ("audioOut");
    auto err = open (type, out, props.getValue ("audioIn"), props.getDoubleValue ("audioRate"), props.getIntValue ("audioBuffer"));
    if (err.isEmpty())
        rememberCurrent();
    else
        problem = (out.isNotEmpty() ? out : type) + " couldn't be opened (" + err + ").";
    return err;
}

bool AudioSetup::running() const
{
    auto* dev = adm.getCurrentAudioDevice();
    if (dev == nullptr || ! dev->isOpen() || ! dev->isPlaying())
        return false;
    const auto now = juce::Time::getMillisecondCounter();
    const double st = engine.getDeviceManager().getCurrentStreamTime();
    if (st != lastStream)
    {
        lastStream = st;
        lastMove = now;
        return true;
    }
    return now - lastMove < 1500;
}

juce::String AudioSetup::deviceName() const
{
    auto* dev = adm.getCurrentAudioDevice();
    return dev != nullptr ? dev->getName() : juce::String();
}

int AudioSetup::dropouts() const
{
    auto* d = adm.getCurrentAudioDevice();
    if (d == nullptr) return -1;
    auto n = d->getXRunCount();
    if (n < 0) return -1;
    if (d != countedDevice) { countedDevice = d; dropoutBase = n; }     // a new device: count from now
    return juce::jmax (0, n - dropoutBase);
}

void AudioSetup::resetDropouts()
{
    if (auto* d = adm.getCurrentAudioDevice(); d != nullptr && d->getXRunCount() >= 0)
    {
        countedDevice = d;
        dropoutBase = d->getXRunCount();
    }
}

bool AudioSetup::hasControlPanel() const
{
    auto* d = adm.getCurrentAudioDevice();
    return d != nullptr && d->hasControlPanel();
}

void AudioSetup::showControlPanel()
{
    if (auto* d = adm.getCurrentAudioDevice(); d != nullptr && d->hasControlPanel())
        if (d->showControlPanel())          // the driver may have changed its buffer size: reopen it
        {
            adm.closeAudioDevice();
            adm.restartLastAudioDevice();
        }
}

AudioSetup::Status AudioSetup::status() const
{
    Status st;
    auto* dev = adm.getCurrentAudioDevice();
    if (dev == nullptr || ! dev->isOpen())
    {
        st.level = Status::none;
        st.text = "No audio device";
        st.detail = (problem.isNotEmpty() ? problem + "\n" : juce::String()) + "Click to choose one.";
        return st;
    }

    auto rate = dev->getCurrentSampleRate();
    auto buf = dev->getCurrentBufferSizeSamples();
    auto ms = rate > 0 ? buf * 1000.0 / rate : 0.0;
    auto type = adm.getCurrentAudioDeviceType();

    st.text = shortType (type) + "  " + rateText (rate) + "  " + juce::String (buf) + " (" + juce::String (ms, 1) + " ms)";
    st.detail = type + ": " + dev->getName() + "\n" + juce::String (rate, 0) + " Hz, buffer " + juce::String (buf)
              + " samples (" + juce::String (ms, 1) + " ms)";
    auto lat = dev->getInputLatencyInSamples() + dev->getOutputLatencyInSamples();
    if (lat > 0 && rate > 0)
        st.detail << "\nIn + out latency about " << juce::String (lat * 1000.0 / rate, 1) << " ms";
    st.detail << "\nInputs " << dev->getActiveInputChannels().countNumberOfSetBits()
              << ", outputs " << dev->getActiveOutputChannels().countNumberOfSetBits();

    if (auto n = dropouts(); n > 0)
    {
        st.text << "  " << n << (n == 1 ? " dropout" : " dropouts");
        st.dropouts = n;
        st.detail << "\n\n" << n << (n == 1 ? " dropout" : " dropouts") << " so far: short gaps in the sound when the computer couldn't keep up."
                  << "\nA larger buffer size (the driver's control panel) prevents them.";
    }

    if (problem.isNotEmpty())
    {
        st.level = Status::fallback;
        st.detail = problem + "\nIf another program (like Cubase) is using it, close that and click here to try again.\n\nFor now: " + st.detail;
    }
    else
    {
        st.level = Status::good;
        st.detail << "\nClick for options";
    }
    return st;
}
