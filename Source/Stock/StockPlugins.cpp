#include "StockPlugins.h"
#include "Plugins/Plugins.h"
#include <random>

namespace StockPlugins
{
namespace
{
    struct Entry { const Stock::Info* info; std::unique_ptr<Stock::Processor> (*make)(); };
    const std::vector<Entry>& entries()
    {
        static const std::vector<Entry> e {
            { &Stock::eqInfo, Stock::makeEq }, { &Stock::compInfo, Stock::makeCompressor }, { &Stock::limiterInfo, Stock::makeLimiter },
            { &Stock::gateInfo, Stock::makeGate }, { &Stock::reverbInfo, Stock::makeReverb }, { &Stock::delayInfo, Stock::makeDelay },
            { &Stock::chorusInfo, Stock::makeChorus }, { &Stock::flangerInfo, Stock::makeFlanger }, { &Stock::phaserInfo, Stock::makePhaser },
            { &Stock::tremoloInfo, Stock::makeTremolo }, { &Stock::saturationInfo, Stock::makeSaturation }, { &Stock::filterInfo, Stock::makeFilter },
            { &Stock::utilityInfo, Stock::makeUtility }, { &Stock::tunerInfo, Stock::makeTuner } };
        return e;
    }
    const Entry* find (const juce::String& fileOrId)
    {
        const auto id = fileOrId.fromFirstOccurrenceOf ("obsidian:", false, true);
        for (auto& e : entries()) if (id == e.info->id) return &e;
        return nullptr;
    }

    class Format : public juce::AudioPluginFormat
    {
    public:
        juce::String getName() const override                         { return formatName; }
        void findAllTypesForFile (juce::OwnedArray<juce::PluginDescription>& out, const juce::String& id) override
        {
            if (auto* e = find (id))
            {
                auto p = e->make();
                auto* d = out.add (new juce::PluginDescription());
                p->fillInPluginDescription (*d);
            }
        }
        bool fileMightContainThisPluginType (const juce::String& id) override { return id.startsWith ("obsidian:"); }
        juce::String getNameOfPluginFromIdentifier (const juce::String& id) override { if (auto* e = find (id)) return e->info->name; return {}; }
        bool pluginNeedsRescanning (const juce::PluginDescription&) override { return false; }
        bool doesPluginStillExist (const juce::PluginDescription& d) override { return find (d.fileOrIdentifier) != nullptr; }
        bool canScanForPlugins() const override                          { return false; }
        bool isTrivialToScan() const override                            { return true; }
        juce::StringArray searchPathsForPlugins (const juce::FileSearchPath&, bool, bool) override
        {
            juce::StringArray s;
            for (auto& e : entries()) s.add (juce::String ("obsidian:") + e.info->id);
            return s;
        }
        juce::FileSearchPath getDefaultLocationsToSearch() override      { return {}; }
        bool requiresUnblockedMessageThreadDuringCreation (const juce::PluginDescription&) const override { return false; }
        void createPluginInstance (const juce::PluginDescription& d, double rate, int block, PluginCreationCallback cb) override
        {
            if (auto p = create (d.fileOrIdentifier))
            {
                p->setRateAndBufferSizeDetails (rate, block);
                cb (std::move (p), {});
            }
            else cb (nullptr, "This Obsidian plugin isn't in this version of the app");
        }
    };
}

std::unique_ptr<juce::AudioPluginInstance> create (const juce::String& id)
{
    if (auto* e = find (id)) return e->make();
    return {};
}

juce::Array<juce::PluginDescription> descriptions()
{
    juce::Array<juce::PluginDescription> out;
    for (auto& e : entries())
    {
        juce::PluginDescription d;
        e.make()->fillInPluginDescription (d);
        out.add (d);
    }
    return out;
}

bool isStock (const juce::PluginDescription& d) { return d.pluginFormatName == formatName; }

void listIn (juce::KnownPluginList& list)
{
    for (auto& d : descriptions())
    {
        auto existing = list.getTypeForIdentifierString (d.createIdentifierString());
        if (existing == nullptr || existing->category != d.category || existing->name != d.name)
            list.addType (d);
    }
}

void install (juce::AudioPluginFormatManager& fm, juce::KnownPluginList& list)
{
    bool have = false;
    for (auto* f : fm.getFormats()) if (f->getName() == formatName) have = true;
    if (! have) fm.addFormat (new Format());
    listIn (list);
}

//==============================================================================
int runTests (juce::String& report)
{
    int fails = 0;
    auto check = [&] (bool ok, const juce::String& what) { if (! ok) ++fails; report << (ok ? "PASS  " : "FAIL  ") << what << "\n"; };
    std::mt19937 rng (11);
    std::normal_distribution<float> noise (0.0f, 0.25f);
    juce::AudioPluginFormatManager fm;
    juce::KnownPluginList list;
    install (fm, list);
    check (list.getNumTypes() == 14, "14 stock plugins are listed (" + juce::String (list.getNumTypes()) + ")");

    for (auto& d : descriptions())
    {
        juce::String err;
        auto inst = fm.createPluginInstance (d, 48000.0, 512, err);
        if (inst == nullptr) { check (false, d.name + " loads: " + err); continue; }
        for (int channels : { 2, 1 })
        {
            auto layout = channels == 2 ? juce::AudioChannelSet::stereo() : juce::AudioChannelSet::mono();
            juce::AudioProcessor::BusesLayout bl;
            bl.inputBuses.add (layout); bl.outputBuses.add (layout);
            const bool layoutOk = inst->setBusesLayout (bl);
            inst->setPlayConfigDetails (channels, channels, 48000.0, 512);
            inst->prepareToPlay (48000.0, 512);
            juce::AudioBuffer<float> b (channels, 512);
            juce::MidiBuffer midi;
            bool finite = true;
            float peak = 0;
            // every parameter swept to both ends while noise plays through
            auto params = inst->getParameters();
            for (int block = 0; block < 400; ++block)
            {
                for (int c = 0; c < channels; ++c)
                    for (int i = 0; i < 512; ++i) b.setSample (c, i, block < 300 ? noise (rng) : 0.0f);
                if (block % 20 == 0 && ! params.isEmpty())
                {
                    auto* p = params[(block / 20) % params.size()];
                    p->setValueNotifyingHost ((block / 20) % 2 == 0 ? 1.0f : 0.0f);
                }
                inst->processBlock (b, midi);
                for (int c = 0; c < channels; ++c)
                {
                    for (int i = 0; i < 512; ++i) if (! std::isfinite (b.getSample (c, i))) finite = false;
                    peak = juce::jmax (peak, b.getMagnitude (c, 0, 512));
                }
            }
            check (layoutOk && finite && peak < 64.0f, d.name + (channels == 2 ? " (stereo)" : " (mono)") + ": clean with every setting at both ends (peak " + juce::String (juce::Decibels::gainToDecibels (peak), 1) + " dB)");
            inst->releaseResources();
        }
        // defaults back, save, reload into a fresh copy: the same settings
        for (auto* p : inst->getParameters()) p->setValueNotifyingHost (p->getDefaultValue());
        if (auto* first = inst->getParameters()[1 % juce::jmax (1, inst->getParameters().size())]) first->setValueNotifyingHost (0.37f);
        juce::MemoryBlock mb;
        inst->getStateInformation (mb);
        auto copy = fm.createPluginInstance (d, 48000.0, 512, err);
        copy->setStateInformation (mb.getData(), (int) mb.getSize());
        bool same = true;
        for (int i = 0; i < inst->getParameters().size(); ++i)
            if (std::abs (inst->getParameters()[i]->getValue() - copy->getParameters()[i]->getValue()) > 1e-4f) same = false;
        check (same, d.name + ": settings saved and reloaded");
        // a broken input (NaN) doesn't leave it silent; bigger blocks than announced are fine; reset forgets what rang
        {
            auto p = fm.createPluginInstance (d, 48000.0, 64, err);
            p->setPlayConfigDetails (2, 2, 48000.0, 64);
            p->prepareToPlay (48000.0, 64);
            for (auto* q : p->getParameters())
                if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (q); r != nullptr && r->getParameterID() == "mute") r->setValueNotifyingHost (0.0f);
            juce::AudioBuffer<float> big (2, 4096);
            juce::MidiBuffer midi;
            float after = 0;
            bool finite = true;
            for (int block = 0; block < 24; ++block)
            {
                for (int c = 0; c < 2; ++c) for (int i = 0; i < 4096; ++i) big.setSample (c, i, 0.3f * std::sin (0.031f * (float) (block * 4096 + i)));
                if (block == 4) big.setSample (0, 100, std::numeric_limits<float>::quiet_NaN());
                p->processBlock (big, midi);
                for (int i = 0; i < 4096; ++i) finite = finite && std::isfinite (big.getSample (0, i));
                if (block >= 20) after = juce::jmax (after, big.getMagnitude (0, 0, 4096));
            }
            check (finite && after > 0.01f, d.name + ": blocks 64x bigger than announced and a NaN in the input: keeps working (" + juce::String (juce::Decibels::gainToDecibels (after), 1) + " dB)");
            p->reset();
            big.clear();
            p->processBlock (big, midi);
            check (big.getMagnitude (0, 2400, 4096 - 2400) < 1.0e-4f, d.name + ": reset forgets what was still ringing");
        }
        // a panel can be made
        std::unique_ptr<juce::AudioProcessorEditor> ed (inst->createEditorIfNeeded());
        check (ed != nullptr && ed->getWidth() > 300, d.name + ": opens its panel (" + juce::String (ed ? ed->getWidth() : 0) + " x " + juce::String (ed ? ed->getHeight() : 0) + ")");
        ed.reset();
    }
    report << (fails == 0 ? "ALL STOCK PLUGIN CHECKS PASSED\n" : juce::String (fails) + " STOCK PLUGIN CHECKS FAILED\n");
    return fails;
}
} // namespace StockPlugins
