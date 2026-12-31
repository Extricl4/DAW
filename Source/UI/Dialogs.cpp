#include "Dialogs.h"
#include "../Core/Updater.h"
#include <thread>
#include "Widgets.h"
#include "Waveform.h"
#include "Core/AudioSetup.h"
#include "PluginWindows.h"

namespace
{
    //==========================================================================
    // .shade + .dlg: the window darkened, the dialog in the middle. A click on the dark part or Escape closes it.
    class Modal : public juce::Component
    {
    public:
        static inline juce::Component::SafePointer<Modal> current;

        static Modal* show (std::unique_ptr<juce::Component> dialog)
        {
            if (current != nullptr) current->close();
            if (Pop::host == nullptr) return nullptr;
            Pop::close();
            auto* m = new Modal (std::move (dialog));
            Pop::host->addAndMakeVisible (m);
            m->setBounds (Pop::host->getLocalBounds());
            m->setWantsKeyboardFocus (true);
            m->grabKeyboardFocus();
            current = m;
            return m;
        }

        void close()
        {
            if (closing) return;
            closing = true;
            setVisible (false);
            if (onClose) onClose();
            juce::MessageManager::callAsync ([self = juce::Component::SafePointer<Modal> (this)] { delete self.getComponent(); });
        }

        std::function<void()> onClose;
        juce::Component* dialog() const       { return body.get(); }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (juce::Colours::black.withAlpha (0.5f));
            shadow.draw (g, body->getBounds(), 12.0f, juce::Colours::black.withAlpha (0.6f), 64, { 0, 24 });
        }
        void resized() override
        {
            // the dialog's own size, no bigger than the window less 16 px each side
            auto w = juce::jmin (body->getWidth(), getWidth() - 32), h = juce::jmin (body->getHeight(), getHeight() - 32);
            body->setBounds (getLocalBounds().withSizeKeepingCentre (w, h));
        }
        void parentSizeChanged() override     { if (getParentComponent() != nullptr) setBounds (getParentComponent()->getLocalBounds()); }
        void mouseDown (const juce::MouseEvent& e) override { if (! body->getBounds().contains (e.getPosition())) close(); }
        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey) { close(); return true; }
            return false;
        }

    private:
        explicit Modal (std::unique_ptr<juce::Component> d) : body (std::move (d))
        {
            addAndMakeVisible (*body);
            preferred = body->getBounds();
        }
        std::unique_ptr<juce::Component> body;
        juce::Rectangle<int> preferred;
        bool closing = false;
        CachedShadow shadow;
    };

    // the dialog box itself: rounded, a 46 px head with the title and a close button
    class DialogBox : public juce::Component
    {
    public:
        DButton closeBtn { DButton::Kind::ib, {}, Theme::Icons::x };
        juce::String title;
        DialogBox()
        {
            setOpaque (false);
            closeBtn.iconSize = 16.0f;
            closeBtn.setTooltip ("Close (Esc)");
            closeBtn.onClick = [this] { if (auto* m = findParentComponentOfClass<Modal>()) m->close(); };
            addAndMakeVisible (closeBtn);
        }
        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            g.setColour (juce::Colour (0xff252628));
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (juce::Colour (0xff333538));
            g.fillRect (0, 45, getWidth(), 1);
            g.setColour (Theme::text);
            g.setFont (Theme::font (15.0f, 600));
            g.drawText (title, 18, 0, getWidth() - 70, 45, juce::Justification::centredLeft, true);
        }
        void paintOverChildren (juce::Graphics& g) override
        {
            g.setColour (juce::Colour (0xff3e4044));
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 12.0f, 1.0f);
        }
        void resized() override
        {
            closeBtn.setBounds (getWidth() - 8 - 30, 8, 30, 30);
            layoutBody (getLocalBounds().withTrimmedTop (46));
        }
        virtual void layoutBody (juce::Rectangle<int>) {}
        void close() { if (auto* m = findParentComponentOfClass<Modal>()) m->close(); }
    };

    //==========================================================================
    // small pieces of the design
    void slbl (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& t)
    {
        g.setColour (Theme::faint);
        g.setFont (Theme::font (10.5f, 700).withExtraKerningFactor (0.08f));
        g.drawText (t, r, juce::Justification::centredLeft, false);
    }
    void hr (juce::Graphics& g, int x, int y, int w)
    {
        g.setColour (juce::Colour (0xff333538));
        g.fillRect (x, y, w, 1);
    }
    void flbl (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& t)
    {
        g.setColour (Theme::soft);
        g.setFont (Theme::font (12.0f));
        g.drawText (t, r, juce::Justification::centredLeft, false);
    }
    void hint (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& t, juce::Justification j = juce::Justification::centredLeft)
    {
        g.setColour (Theme::dim);
        g.setFont (Theme::font (11.5f));
        g.drawFittedText (t, r, j, 2);
    }
    int textW (const juce::String& t, juce::Font f)   { return juce::GlyphArrangement::getStringWidthInt (f, t); }

    // .ckbox: a dark box with a column of check rows
    class CheckBox : public juce::Component
    {
    public:
        juce::OwnedArray<CheckRow> rows;
        int minHeight = 120;
        CheckRow* add (const juce::String& name, bool on, std::function<void (bool)> fn)
        {
            auto* r = rows.add (new CheckRow (name, on));
            r->onToggle = std::move (fn);
            addAndMakeVisible (r);
            return r;
        }
        void clear()                    { rows.clear(); }
        int idealHeight() const         { return juce::jmax (minHeight, 8 + rows.size() * 28); }
        void paint (juce::Graphics& g) override
        {
            g.setColour (Theme::field);
            g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
            g.setColour (juce::Colour (0xff2a2c2f));
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 8.0f, 1.0f);
            if (rows.isEmpty())
            {
                g.setColour (Theme::mute);
                g.setFont (Theme::font (12.0f));
                g.drawText (emptyText, getLocalBounds().reduced (10, 8), juce::Justification::topLeft, true);
            }
        }
        void resized() override
        {
            int y = 4;
            for (auto* r : rows) { r->setBounds (4, y, getWidth() - 8, 28); y += 28; }
        }
        juce::String emptyText { "None" };
    };

    juce::ComboBox* ssel (juce::Component& parent, juce::OwnedArray<juce::ComboBox>& owner)
    {
        auto* c = owner.add (new juce::ComboBox());
        Theme::setKind (*c, "ssel");
        parent.addAndMakeVisible (c);
        return c;
    }

    //==========================================================================
    // Settings > Audio
    class AudioPage : public juce::Component, private juce::ChangeListener, private juce::Timer
    {
    public:
        explicit AudioPage (Session& s) : session (s), adm (s.engine.getDeviceManager().deviceManager)
        {
            for (auto* c : std::initializer_list<juce::Component*> { &driver, &device, &rate, &buffer, &test, &ins, &outs, &panel, &reset })
                addAndMakeVisible (c);
            for (auto* c : { &driver, &device, &rate, &buffer }) Theme::setKind (*c, "ssel");
            test.setTooltip ("Play a short test sound");
            test.onClick = [this]
            {
                adm.playTestSound();
                testing = true;
                test.text = juce::String::fromUTF8 ("PLAYING\xe2\x80\xa6");
                test.repaint();
                juce::Timer::callAfterDelay (1400, [safe = juce::Component::SafePointer<AudioPage> (this)]
                {
                    if (safe == nullptr) return;
                    safe->testing = false;
                    safe->test.text = "TEST";
                    safe->test.repaint();
                });
            };
            driver.onChange = [this]
            {
                auto name = driver.getText();
                if (name.isEmpty() || name == adm.getCurrentAudioDeviceType()) return;
                adm.setCurrentAudioDeviceType (name, true);
                remember();
                refresh();
            };
            device.onChange = [this]
            {
                auto name = device.getText();
                auto setup = adm.getAudioDeviceSetup();
                if (name.isEmpty() || name == setup.outputDeviceName) return;
                setup.outputDeviceName = name;
                if (auto* type = adm.getCurrentDeviceTypeObject())
                {
                    auto inputs = type->getDeviceNames (true);
                    setup.inputDeviceName = inputs.contains (name) ? name : (type->hasSeparateInputsAndOutputs() ? setup.inputDeviceName : name);
                }
                apply (setup);
            };
            rate.onChange = [this]
            {
                auto setup = adm.getAudioDeviceSetup();
                auto v = rate.getText().getDoubleValue();
                if (v > 0 && std::abs (v - setup.sampleRate) > 0.5) { setup.sampleRate = v; apply (setup); }
            };
            buffer.onChange = [this]
            {
                auto setup = adm.getAudioDeviceSetup();
                auto v = buffer.getText().getIntValue();
                if (v > 0 && v != setup.bufferSize) { setup.bufferSize = v; apply (setup); }
            };
            panel.onClick = [this]
            {
                if (session.audio == nullptr) return;
                session.transport().stop (false, false);
                session.audio->showControlPanel();
                refresh();
            };
            reset.setTooltip ("Restart the audio interface");
            reset.onClick = [this]
            {
                session.transport().stop (false, false);
                if (session.audio != nullptr)
                {
                    auto err = session.audio->retry();
                    if (err.isNotEmpty()) Theme::notify ("Audio interface", err, this);
                }
                else
                {
                    adm.closeAudioDevice();
                    adm.restartLastAudioDevice();
                }
                refresh();
            };
            ins.emptyText = "No inputs";
            outs.emptyText = "No outputs";
            adm.addChangeListener (this);
            meter = adm.getInputLevelGetter();
            refresh();
            startTimerHz (20);
        }
        ~AudioPage() override { adm.removeChangeListener (this); }

        int idealHeight() const
        {
            return 18 + 13 + 10 + 54 + 16 + 1 + 16 + 13 + 10 + 22 + juce::jmax (ins.idealHeight(), outs.idealHeight()) + 16 + 1 + 16 + 13 + 10 + 54 + 10 + 30 + 18;
        }

        void paint (juce::Graphics& g) override
        {
            auto& L = lay;
            slbl (g, L.devLbl, "DEVICE");
            flbl (g, L.drvLbl, "Driver type");
            flbl (g, L.ifLbl, "Audio interface");
            // .dots: the input level, 8 small bars
            for (int i = 0; i < 8; ++i)
            {
                auto d = juce::Rectangle<float> ((float) L.dots.getX() + i * 9.0f, (float) L.dots.getCentreY() - 1.5f, 7.0f, 3.0f);
                const bool on = i < litDots;
                g.setColour (! on ? Theme::line2 : i < 5 ? Theme::text : i == 5 ? Theme::mon : Theme::rec);
                g.fillRoundedRectangle (d, 1.0f);
            }
            hr (g, L.hr1.getX(), L.hr1.getY(), L.hr1.getWidth());
            slbl (g, L.chLbl, "CHANNELS");
            flbl (g, L.inLbl, "Inputs");
            flbl (g, L.outLbl, "Outputs");
            hr (g, L.hr2.getX(), L.hr2.getY(), L.hr2.getWidth());
            slbl (g, L.spLbl, "SPEED");
            flbl (g, L.rateLbl, "Sample rate");
            flbl (g, L.bufLbl, "Buffer size");
            hint (g, L.delay, delayText);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (22, 18);
            const int colW = (r.getWidth() - 16) / 2;
            auto two = [&] (int h, juce::Rectangle<int>& a, juce::Rectangle<int>& b)
            {
                auto row = r.removeFromTop (h);
                a = row.removeFromLeft (colW);
                b = row.removeFromRight (colW);
            };
            lay.devLbl = r.removeFromTop (13); r.removeFromTop (10);
            juce::Rectangle<int> a, b;
            two (54, a, b);
            lay.drvLbl = a.removeFromTop (16); lay.dots = lay.drvLbl.removeFromRight (8 * 9);
            a.removeFromTop (6); driver.setBounds (a);
            lay.ifLbl = b.removeFromTop (16);
            test.setBounds (lay.ifLbl.removeFromRight (textW ("PLAYING...", Theme::font (10.5f, 700)) + 10));
            b.removeFromTop (6); device.setBounds (b);
            r.removeFromTop (16); lay.hr1 = r.removeFromTop (1); r.removeFromTop (16);
            lay.chLbl = r.removeFromTop (13); r.removeFromTop (10);
            const int boxH = juce::jmax (ins.idealHeight(), outs.idealHeight());
            two (16 + 6 + boxH, a, b);
            lay.inLbl = a.removeFromTop (16); a.removeFromTop (6); ins.setBounds (a);
            lay.outLbl = b.removeFromTop (16); b.removeFromTop (6); outs.setBounds (b);
            r.removeFromTop (16); lay.hr2 = r.removeFromTop (1); r.removeFromTop (16);
            lay.spLbl = r.removeFromTop (13); r.removeFromTop (10);
            two (54, a, b);
            lay.rateLbl = a.removeFromTop (16); a.removeFromTop (6); rate.setBounds (a);
            lay.bufLbl = b.removeFromTop (16); b.removeFromTop (6); buffer.setBounds (b);
            r.removeFromTop (10);
            auto foot = r.removeFromTop (30);
            const int w2 = textW ("Reset device", Theme::font (12.0f, 600)) + 30;
            reset.setBounds (foot.removeFromRight (w2));
            foot.removeFromRight (8);
            const int w1 = textW (panel.text, Theme::font (12.0f, 600)) + 30;
            panel.setBounds (foot.removeFromRight (w1));
            foot.removeFromRight (8);
            lay.delay = foot;
        }

    private:
        Session& session;
        juce::AudioDeviceManager& adm;
        juce::ComboBox driver, device, rate, buffer;
        DButton test { DButton::Kind::lnk, "TEST" }, panel { DButton::Kind::sbtn, juce::String::fromUTF8 ("Driver settings\xe2\x80\xa6") },
                reset { DButton::Kind::sbtn, "Reset device" };
        CheckBox ins, outs;
        juce::AudioDeviceManager::LevelMeter::Ptr meter;
        juce::String delayText;
        bool testing = false;
        int litDots = 0;
        struct { juce::Rectangle<int> devLbl, drvLbl, dots, ifLbl, hr1, chLbl, inLbl, outLbl, hr2, spLbl, rateLbl, bufLbl, delay; } lay;

        void remember()
        {
            if (session.audio != nullptr && adm.getCurrentAudioDevice() != nullptr)
                session.audio->rememberCurrent();
        }
        void apply (juce::AudioDeviceManager::AudioDeviceSetup setup)
        {
            session.transport().stop (false, false);
            auto err = adm.setAudioDeviceSetup (setup, true);
            if (err.isNotEmpty())
                Theme::notify ("Audio interface", err, this);
            remember();
            refresh();
        }
        void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }
        void timerCallback() override
        {
            const auto lv = meter != nullptr ? (float) meter->getCurrentLevel() : 0.0f;
            const auto db = juce::Decibels::gainToDecibels (lv, -100.0f);
            const int n = db <= -60.0f ? 0 : juce::jlimit (0, 8, (int) std::ceil ((db + 60.0f) / 60.0f * 8.0f));
            if (n != litDots) { litDots = n; repaint (lay.dots); }
        }

        void refresh()
        {
            driver.clear (juce::dontSendNotification);
            auto& types = adm.getAvailableDeviceTypes();
            for (int i = 0; i < types.size(); ++i)
                driver.addItem (types[i]->getTypeName(), i + 1);
            driver.setText (adm.getCurrentAudioDeviceType(), juce::dontSendNotification);

            device.clear (juce::dontSendNotification);
            auto setup = adm.getAudioDeviceSetup();
            if (auto* type = adm.getCurrentDeviceTypeObject())
            {
                type->scanForDevices();
                auto names = type->getDeviceNames (false);
                for (int i = 0; i < names.size(); ++i) device.addItem (names[i], i + 1);
            }
            device.setText (setup.outputDeviceName, juce::dontSendNotification);

            rate.clear (juce::dontSendNotification);
            buffer.clear (juce::dontSendNotification);
            ins.clear();
            outs.clear();
            auto* dev = adm.getCurrentAudioDevice();
            panel.setEnabled (session.audio != nullptr && session.audio->hasControlPanel());
            if (dev != nullptr)
            {
                int id = 1;
                for (auto sr : dev->getAvailableSampleRates()) rate.addItem (juce::String ((int) sr) + " Hz", id++);
                rate.setText (juce::String ((int) dev->getCurrentSampleRate()) + " Hz", juce::dontSendNotification);
                id = 1;
                for (auto bs : dev->getAvailableBufferSizes()) buffer.addItem (juce::String (bs) + " samples", id++);
                buffer.setText (juce::String (dev->getCurrentBufferSizeSamples()) + " samples", juce::dontSendNotification);

                auto inNames = dev->getInputChannelNames(), outNames = dev->getOutputChannelNames();
                auto activeIn = dev->getActiveInputChannels(), activeOut = dev->getActiveOutputChannels();
                for (int i = 0; i < inNames.size(); ++i)
                    ins.add (inNames[i], activeIn[i], [this, i] (bool on)
                    {
                        auto s = adm.getAudioDeviceSetup();
                        s.useDefaultInputChannels = false;
                        s.inputChannels.setBit (i, on);
                        apply (s);
                    });
                for (int i = 0; i < outNames.size(); ++i)
                    outs.add (outNames[i], activeOut[i], [this, i] (bool on)
                    {
                        auto s = adm.getAudioDeviceSetup();
                        s.useDefaultOutputChannels = false;
                        s.outputChannels.setBit (i, on);
                        apply (s);
                    });

                const double sr = juce::jmax (1.0, dev->getCurrentSampleRate());
                const int lat = dev->getInputLatencyInSamples() + dev->getOutputLatencyInSamples();
                const double ms = lat > 0 ? lat / sr * 1000.0 : dev->getCurrentBufferSizeSamples() * 2 / sr * 1000.0 + 1.5;
                delayText = "About " + juce::String (ms, 1) + " ms of delay. Go higher if you hear crackles.";
            }
            else
                delayText = session.audio != nullptr && session.audio->problem.isNotEmpty() ? session.audio->problem : juce::String ("No audio interface is open.");
            resized();
            repaint();
        }
    };

    //==========================================================================
    // Settings > MIDI
    class MidiPage : public juce::Component, private juce::ChangeListener
    {
    public:
        MidiPage (Session& s, juce::PropertiesFile& p) : session (s), props (p)
        {
            addAndMakeVisible (box);
            addAndMakeVisible (thru);
            box.minHeight = 0;
            box.emptyText = "No MIDI keyboards or controllers found";
            thru.setOn (props.getBoolValue ("midiThru", true));
            thru.onChange = [this]
            {
                props.setValue ("midiThru", thru.on);
                session.refreshLiveMidi();
            };
            session.engine.getDeviceManager().addChangeListener (this);
            build();
        }
        ~MidiPage() override { session.engine.getDeviceManager().removeChangeListener (this); }
        int idealHeight() const { return 18 + 13 + 10 + juce::jmax (36, box.idealHeight()) + 10 + 16 + 16 + 1 + 16 + 34 + 18; }
        void paint (juce::Graphics& g) override
        {
            slbl (g, lay.lbl, "KEYBOARDS AND CONTROLLERS");
            hint (g, lay.hint, "Tick the ones you play with.");
            hr (g, lay.hr.getX(), lay.hr.getY(), lay.hr.getWidth());
            g.setColour (Theme::text);
            g.setFont (Theme::font (12.5f));
            g.drawText ("Play the selected track", lay.row, juce::Justification::centredLeft, true);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (22, 18);
            lay.lbl = r.removeFromTop (13); r.removeFromTop (10);
            box.setBounds (r.removeFromTop (juce::jmax (36, box.idealHeight())));
            r.removeFromTop (10);
            lay.hint = r.removeFromTop (16);
            r.removeFromTop (16); lay.hr = r.removeFromTop (1); r.removeFromTop (16);
            lay.row = r.removeFromTop (34);
            thru.setBounds (lay.row.removeFromRight (32));
        }
    private:
        Session& session;
        juce::PropertiesFile& props;
        CheckBox box;
        DSwitch thru;
        struct { juce::Rectangle<int> lbl, hint, hr, row; } lay;
        void changeListenerCallback (juce::ChangeBroadcaster*) override { build(); }
        void build()
        {
            box.clear();
            auto& dm = session.engine.getDeviceManager();
            for (int i = 0; i < dm.getNumMidiInDevices(); ++i)
                if (auto dev = dm.getMidiInDevice (i))
                {
                    if (dev->getDeviceType() != te::InputDevice::physicalMidiDevice) continue;
                    box.add (dev->getName(), dev->isEnabled(), [dev] (bool on) { dev->setEnabled (on); });
                }
            resized();
            repaint();
        }
    };

    //==========================================================================
    // The pages that are a list of rows (.rows / .setr): a label (and help), and a select, a switch, a value, a button or keys
    class RowsPage : public juce::Component
    {
    public:
        struct Row
        {
            juce::String label, help;
            std::unique_ptr<juce::Component> control;
            int controlW = 0;
            juce::StringArray keys;
            juce::String value;         // isText
            bool isText = false;
        };
        std::vector<Row> rows;

        juce::ComboBox* select (const juce::String& label, const juce::StringArray& options, const juce::String& value, std::function<void (const juce::String&)> fn, const juce::String& help = {})
        {
            auto c = std::make_unique<juce::ComboBox>();
            Theme::setKind (*c, "ssel");
            c->getProperties().set ("small", true);
            c->addItemList (options, 1);
            c->setText (value, juce::dontSendNotification);
            auto* raw = c.get();
            c->onChange = [raw, fn] { fn (raw->getText()); };
            addAndMakeVisible (*c);
            rows.push_back ({ label, help, std::move (c), 190 });
            return raw;
        }
        DSwitch* toggle (const juce::String& label, bool on, std::function<void (bool)> fn, const juce::String& help = {})
        {
            auto c = std::make_unique<DSwitch>();
            c->setOn (on);
            auto* raw = c.get();
            c->onChange = [raw, fn] { fn (raw->on); };
            addAndMakeVisible (*c);
            rows.push_back ({ label, help, std::move (c), 32 });
            return raw;
        }
        void text (const juce::String& label, const juce::String& value, const juce::String& help = {})
        {
            Row r { label, help, nullptr, 0 };
            r.isText = true;
            r.value = value;
            rows.push_back (std::move (r));
        }
        DButton* button (const juce::String& label, const juce::String& caption, std::function<void()> fn, const juce::String& help = {}, bool primary = false)
        {
            auto c = std::make_unique<DButton> (DButton::Kind::sbtn, caption);
            c->primary = primary;
            c->onClick = std::move (fn);
            auto* raw = c.get();
            addAndMakeVisible (*c);
            const int w = textW (caption, Theme::font (12.0f, 600)) + 30;
            rows.push_back ({ label, help, std::move (c), w });
            return raw;
        }
        void keys (const juce::String& label, juce::StringArray k)
        {
            Row r { label, {}, nullptr, 0 };
            r.keys = std::move (k);
            rows.push_back (std::move (r));
        }
        Row& last()                                     { return rows.back(); }

        int rowHeight (const Row& r) const
        {
            if (! r.keys.isEmpty()) return 38;
            return r.help.isNotEmpty() ? 52 : 48;
        }
        int idealHeight() const
        {
            int h = 4 + 12;
            for (auto& r : rows) h += rowHeight (r);
            return h;
        }
        void resized() override
        {
            int y = 4;
            for (auto& r : rows)
            {
                const int h = rowHeight (r);
                if (r.control != nullptr)
                {
                    auto area = juce::Rectangle<int> (20, y, getWidth() - 40, h);
                    const int ch = dynamic_cast<DSwitch*> (r.control.get()) != nullptr ? 18 : 30;
                    r.control->setBounds (area.removeFromRight (r.controlW).withSizeKeepingCentre (r.controlW, ch));
                }
                y += h;
            }
        }
        void paint (juce::Graphics& g) override
        {
            int y = 4;
            for (int i = 0; i < (int) rows.size(); ++i)
            {
                auto& r = rows[(size_t) i];
                const int h = rowHeight (r);
                auto area = juce::Rectangle<int> (20, y, getWidth() - 40, h);
                if (i > 0) { g.setColour (Theme::line); g.fillRect (area.getX(), y, area.getWidth(), 1); }
                auto right = r.controlW;
                if (r.isText)
                {
                    right = juce::jmin (220, textW (r.value, Theme::font (12.0f)) + 2);
                    g.setColour (juce::Colour (0xffb9bcc2));
                    g.setFont (Theme::font (12.0f));
                    g.drawText (r.value, area.withTrimmedLeft (area.getWidth() - right), juce::Justification::centredRight, true);
                }
                if (! r.keys.isEmpty())
                {
                    // .kbd: each key in a little box with a thicker bottom edge
                    int x = area.getRight();
                    g.setFont (Theme::mono (11.0f));
                    for (int k = r.keys.size(); --k >= 0;)
                    {
                        const int w = juce::jmax (24, textW (r.keys[k], Theme::mono (11.0f)) + 12);
                        x -= w;
                        auto key = juce::Rectangle<float> ((float) x, (float) area.getCentreY() - 11.0f, (float) w, 22.0f);
                        g.setColour (Theme::field);
                        g.fillRoundedRectangle (key, 5.0f);
                        g.setColour (Theme::line2);
                        g.drawRoundedRectangle (key.reduced (0.5f), 5.0f, 1.0f);
                        g.fillRect (key.getX() + 3.0f, key.getBottom() - 2.0f, key.getWidth() - 6.0f, 1.5f);
                        g.setColour (Theme::text);
                        g.drawText (r.keys[k], key.toNearestInt(), juce::Justification::centred, false);
                        x -= 4;
                    }
                    right = area.getRight() - x;
                }
                auto lab = area.withTrimmedRight (right + 12);
                g.setColour (Theme::text);
                g.setFont (Theme::font (12.5f));
                if (r.help.isEmpty())
                    g.drawText (r.label, lab, juce::Justification::centredLeft, true);
                else
                {
                    auto t = lab.withSizeKeepingCentre (lab.getWidth(), 34);
                    g.drawText (r.label, t.removeFromTop (17), juce::Justification::centredLeft, true);
                    g.setColour (Theme::mute);
                    g.setFont (Theme::font (11.0f));
                    g.drawText (r.help, t.withTrimmedTop (2), juce::Justification::centredLeft, true);
                }
                y += h;
            }
        }
    };

    //==========================================================================
    // Settings > Plugins: the VST3 folders and "Scan now" (each plugin is opened in a separate process, so one
    // that crashes can't take the app down while scanning)
    class PluginScan : private juce::Thread
    {
    public:
        PluginScan (te::Engine& e, juce::PropertiesFile& p) : juce::Thread ("Plugin scan"), engine (e), props (p) {}
        ~PluginScan() override { stopThread (60000); }
        std::function<void (int done, int total, const juce::String& now)> onProgress;
        std::function<void (int found)> onDone;
        bool running() const     { return isThreadRunning(); }
        void start()             { startThread(); }

        static juce::FileSearchPath folders (juce::PropertiesFile& props)
        {
            juce::FileSearchPath path;
           #if JUCE_WINDOWS
            path.add (juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory).getChildFile ("Common Files").getChildFile ("VST3"));
           #elif JUCE_MAC
            path.add (juce::File ("/Library/Audio/Plug-Ins/VST3"));
            path.add (juce::File ("~/Library/Audio/Plug-Ins/VST3"));
           #else
            path.add (juce::File ("~/.vst3"));
            path.add (juce::File ("/usr/lib/vst3"));
            path.add (juce::File ("/usr/local/lib/vst3"));
           #endif
            for (auto& f : juce::StringArray::fromLines (props.getValue ("pluginFolders")))
                if (f.trim().isNotEmpty()) path.addIfNotAlreadyThere (juce::File (f.trim()));
            return path;
        }

    private:
        te::Engine& engine;
        juce::PropertiesFile& props;
        JUCE_DECLARE_WEAK_REFERENCEABLE (PluginScan)

        // One plugin file, looked at in this app (when the background helper can't run). The file is noted first,
        // so if it takes the app down, the next scan skips it.
        void scanHere (juce::AudioPluginFormat& format, const juce::String& file, const juce::File& pedal)
        {
            auto& list = engine.getPluginManager().knownPluginList;
            if (list.getTypeForFile (file) != nullptr)
                return;
            auto crashed = juce::StringArray::fromLines (pedal.loadFileAsString());
            if (crashed.contains (file))
                return;
            crashed.add (file);
            pedal.replaceWithText (crashed.joinIntoString ("\n"), true, true);
            juce::OwnedArray<juce::PluginDescription> found;
            format.findAllTypesForFile (found, file);
            for (auto* d : found)
                list.addType (*d);
            crashed.removeString (file);
            pedal.replaceWithText (crashed.joinIntoString ("\n"), true, true);
        }

        void run() override
        {
            auto& pm = engine.getPluginManager();
            juce::AudioPluginFormat* vst3 = nullptr;
            for (int i = 0; i < pm.pluginFormatManager.getNumFormats(); ++i)
                if (auto* f = pm.pluginFormatManager.getFormat (i); f->getName() == "VST3") vst3 = f;
            int found = 0;
            if (vst3 != nullptr)
            {
                auto& list = pm.knownPluginList;
                auto before = list.getNumTypes();
                // A plugin that failed once is skipped by every later scan: start each scan with a clean slate.
                list.clearBlacklistedFiles();
                auto pedal = props.getFile().getSiblingFile ("PluginScanCrashes.txt");
                pedal.deleteFile();
                juce::PluginDirectoryScanner scanner (list, *vst3, folders (props), true, pedal, false);
                juce::String name;
                int failedInHelper = 0, okInHelper = 0;     // plugins the helper couldn't / could look at
                bool inProcess = false;
                for (;;)
                {
                    if (threadShouldExit()) break;
                    auto next = scanner.getNextPluginFileThatWillBeScanned();
                    const int pct = juce::roundToInt (scanner.getProgress() * 100.0f);
                    juce::MessageManager::callAsync ([safe = juce::WeakReference<PluginScan> (this), pct, next]
                    {
                        if (safe != nullptr && safe->onProgress) safe->onProgress (pct, 100, juce::File::createFileWithoutCheckingPath (next).getFileNameWithoutExtension());
                    });
                    if (next.isEmpty()) break;

                    if (inProcess)
                    {
                        // the background helper doesn't work on this computer: look inside the plugin here instead
                        scanHere (*vst3, next, pedal);
                        if (! scanner.skipNextFile()) break;
                        continue;
                    }

                    const auto started = juce::Time::getMillisecondCounter();
                    const bool more = scanner.scanNextFile (true, name);
                    const bool failed = list.getBlacklistedFiles().contains (next);
                    if (failed) ++failedInHelper; else ++okInHelper;
                    if (failed && okInHelper == 0 && juce::Time::getMillisecondCounter() - started > 7000)
                    {
                        // The helper never answered (a plugin that crashes it fails at once; this waited for the helper's
                        // time-out): it isn't starting on this computer (security software?). Give that plugin another
                        // go here, and scan the rest the same way.
                        inProcess = true;
                        for (auto& f : list.getBlacklistedFiles())
                        {
                            list.removeFromBlacklist (f);
                            scanHere (*vst3, f, pedal);
                        }
                    }
                    if (! more) break;
                }
                found = juce::jmax (0, list.getNumTypes() - before);
            }
            juce::MessageManager::callAsync ([safe = juce::WeakReference<PluginScan> (this), found] { if (safe != nullptr && safe->onDone) safe->onDone (found); });
        }
    };

    //==========================================================================
    // One scan at a time for the whole app (Settings > Plugins and the browser both start it), in the background.
    std::unique_ptr<PluginScan> theScan;
    Dialogs::PluginScanStatus scanStatus;
    juce::ChangeBroadcaster& scanEvents()
    {
        static juce::ChangeBroadcaster b;
        return b;
    }

    // a ChangeListener that calls a function (for the settings page's scan row)
    struct OnChange : juce::ChangeListener
    {
        OnChange (juce::ChangeBroadcaster& b, std::function<void()> f) : source (b), fn (std::move (f)) { source.addChangeListener (this); }
        ~OnChange() override { source.removeChangeListener (this); }
        void changeListenerCallback (juce::ChangeBroadcaster*) override { if (fn) fn(); }
        juce::ChangeBroadcaster& source;
        std::function<void()> fn;
    };

    //==========================================================================
    // The settings window: sections down the left (.snav), the page on the right
    class SettingsDialog : public DialogBox
    {
    public:
        SettingsDialog (Session& s, juce::PropertiesFile& p, int startTab) : session (s), props (p)
        {
            setSize (720, 530);
            const char* names[] = { "Audio", "MIDI", "Plugins", "Recording", "General", "Shortcuts", "Updates" };
            const char* icons[] = { Theme::Icons::setAudio, Theme::Icons::kb, Theme::Icons::setPlugins, Theme::Icons::setRecording,
                                    Theme::Icons::setGeneral, Theme::Icons::setKeys, Theme::Icons::setUpdates };
            for (int i = 0; i < 7; ++i)
            {
                auto* b = nav.add (new DButton (DButton::Kind::navi, names[i], icons[i]));
                b->onClick = [this, i] { showPage (i); };
                addAndMakeVisible (b);
            }
            addAndMakeVisible (scroller);
            scroller.setScrollBarsShown (true, false);
            scroller.setScrollBarThickness (8);
            showPage (juce::jlimit (0, 6, startTab));
        }
        ~SettingsDialog() override
        {
            scroller.setViewedComponent (nullptr, false);
            scanWatch.reset();
            updateWatch.reset();
        }

        void paint (juce::Graphics& g) override
        {
            DialogBox::paint (g);
            // .snav
            auto nb = juce::Rectangle<int> (0, 46, 156, getHeight() - 46);
            juce::Path p;
            p.addRoundedRectangle ((float) nb.getX(), (float) nb.getY(), (float) nb.getWidth(), (float) nb.getHeight(), 12.0f, 12.0f, false, false, true, false);
            g.setColour (juce::Colour (0xff1f2022));
            g.fillPath (p);
            g.setColour (juce::Colour (0xff333538));
            g.fillRect (nb.getRight() - 1, nb.getY(), 1, nb.getHeight());
            g.setColour (juce::Colour (0xff6f7276));
            g.setFont (Theme::font (11.0f));
            g.drawText ("Version " + juce::JUCEApplication::getInstance()->getApplicationVersion(),
                        juce::Rectangle<int> (8 + 10, getHeight() - 10 - 4 - 14, 130, 14), juce::Justification::centredLeft, false);
        }

        void layoutBody (juce::Rectangle<int> r) override
        {
            auto navArea = r.removeFromLeft (156).reduced (8, 10);
            for (auto* b : nav) { b->setBounds (navArea.removeFromTop (34)); navArea.removeFromTop (2); }
            r.removeFromLeft (1);
            scroller.setBounds (r);
            if (page != nullptr)
                page->setSize (r.getWidth() - (pageHeight() > r.getHeight() ? 8 : 0), juce::jmax (r.getHeight(), pageHeight()));
        }

    private:
        Session& session;
        juce::PropertiesFile& props;
        juce::OwnedArray<DButton> nav;
        juce::Viewport scroller;
        std::unique_ptr<juce::Component> page;
        std::unique_ptr<OnChange> scanWatch, updateWatch;
        int current = 0;

        int pageHeight() const
        {
            if (auto* a = dynamic_cast<AudioPage*> (page.get())) return a->idealHeight();
            if (auto* m = dynamic_cast<MidiPage*> (page.get())) return m->idealHeight();
            if (auto* rp = dynamic_cast<RowsPage*> (page.get())) return rp->idealHeight();
            return 0;
        }

        void showPage (int i)
        {
            current = i;
            for (int k = 0; k < nav.size(); ++k) nav[k]->setPressed (k == i);
            const char* titles[] = { "Audio settings", "MIDI settings", "Plugin settings", "Recording settings", "General settings", "Keyboard shortcuts", "Updates" };
            title = titles[i];
            scroller.setViewedComponent (nullptr, false);
            switch (i)
            {
                case 0:  page = std::make_unique<AudioPage> (session); break;
                case 1:  page = std::make_unique<MidiPage> (session, props); break;
                case 2:  page = pluginsPage(); break;
                case 3:  page = recordingPage(); break;
                case 4:  page = generalPage(); break;
                case 5:  page = shortcutsPage(); break;
                default: page = updatesPage(); break;
            }
            scroller.setViewedComponent (page.get(), false);
            resized();
            repaint();
        }

        std::unique_ptr<juce::Component> pluginsPage()
        {
            auto p = std::make_unique<RowsPage>();
            auto path = PluginScan::folders (props);
            p->text ("Plugin folder", path.getNumPaths() > 0 ? path[0].getFullPathName() : juce::String());
            auto extra = juce::StringArray::fromLines (props.getValue ("pluginFolders"));
            extra.removeEmptyStrings();
            p->button ("More folders", juce::String::fromUTF8 ("Add folder\xe2\x80\xa6"), [this]
            {
                auto chooser = std::make_shared<juce::FileChooser> ("Another folder with VST3 plugins", juce::File());
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                      [this, chooser, safe = juce::Component::SafePointer<SettingsDialog> (this)] (const juce::FileChooser& fc)
                {
                    if (safe == nullptr || ! fc.getResult().isDirectory()) return;
                    auto list = juce::StringArray::fromLines (props.getValue ("pluginFolders"));
                    list.removeEmptyStrings();
                    list.addIfNotAlreadyThere (fc.getResult().getFullPathName());
                    props.setValue ("pluginFolders", list.joinIntoString ("\n"));
                    showPage (2);
                });
            }, extra.joinIntoString (", "));
            auto* scanBtn = p->button ("New plugins", "Scan now", {}, "Finds plugins you installed since last time");
            auto* page = p.get();
            auto rowIndex = (int) p->rows.size() - 1;
            auto show = [this, b = juce::Component::SafePointer<DButton> (scanBtn), pg = juce::Component::SafePointer<RowsPage> (page), rowIndex]
            {
                if (b == nullptr || pg == nullptr) return;
                auto st = Dialogs::pluginScanStatus();
                b->setEnabled (! st.running);
                b->text = st.running ? juce::String::fromUTF8 ("Scanning\xe2\x80\xa6 ") + juce::String (st.percent) + "%" : juce::String ("Scan now");
                if (st.running)
                    pg->rows[(size_t) rowIndex].help = st.now;
                else if (st.lastFound >= 0)
                {
                    int total = 0;
                    for (auto& d : session.engine.getPluginManager().knownPluginList.getTypes())
                        if (d.pluginFormatName == "VST3") ++total;
                    pg->rows[(size_t) rowIndex].help = (st.lastFound == 0 ? juce::String ("No new plugins found")
                                                                          : juce::String (st.lastFound) + (st.lastFound == 1 ? " new plugin found" : " new plugins found"))
                                                       + " (" + juce::String (total) + " in all)";
                }
                b->repaint();
                pg->resized();
                pg->repaint();
            };
            scanWatch = std::make_unique<OnChange> (scanEvents(), show);
            scanBtn->onClick = [this] { Dialogs::scanPlugins (session.engine, props); };
            show();
            p->toggle ("Keep the project safe if a plugin crashes", props.getBoolValue ("safeStart", true),
                       [this] (bool on) { props.setValue ("safeStart", on); },
                       "If the app closes while opening a project, it offers to open it with plugins off next time");
            return p;
        }

        std::unique_ptr<juce::Component> recordingPage()
        {
            auto p = std::make_unique<RowsPage>();
            p->select ("File type", { "WAV", "AIFF", "FLAC" }, props.getValue ("recordFormat", "WAV"), [this] (const juce::String& v)
            {
                props.setValue ("recordFormat", v);
                Dialogs::applyEngineSettings (session.engine, props);
            });
            const int bits = props.getIntValue ("recordBits", 24);
            p->select ("Quality", { "24-bit", "32-bit float", "16-bit" }, bits == 32 ? "32-bit float" : bits == 16 ? "16-bit" : "24-bit", [this] (const juce::String& v)
            {
                props.setValue ("recordBits", v.startsWith ("32") ? 32 : v.startsWith ("16") ? 16 : 24);
                Dialogs::applyEngineSettings (session.engine, props);
            });
            const int ci = props.getIntValue ("countIn", 1);
            p->select ("Count-in", { "1 bar", "2 bars", "Off" }, ci == 2 ? "2 bars" : ci == 0 ? "Off" : "1 bar", [this] (const juce::String& v)
            {
                const int m = v == "2 bars" ? 2 : v == "Off" ? 0 : 1;
                props.setValue ("countIn", m);
                session.edit().setCountInMode ((te::Edit::CountIn) m);
            });
            p->toggle ("Keep every take when recording in a loop", props.getBoolValue ("keepTakes", true), [this] (bool on) { props.setValue ("keepTakes", on); });
            auto f = session.getFile();
            p->text ("Saved to", f != juce::File() ? f.getParentDirectory().getFullPathName() : juce::String ("Next to the project"));
            return p;
        }

        std::unique_ptr<juce::Component> generalPage()
        {
            auto p = std::make_unique<RowsPage>();
            const int mins = props.getIntValue ("autosaveMinutes", 5);
            p->select ("Autosave", { "Every 5 minutes", "Every minute", "Every 10 minutes", "Off" },
                       mins == 1 ? "Every minute" : mins == 10 ? "Every 10 minutes" : mins == 0 ? "Off" : "Every 5 minutes",
                       [this] (const juce::String& v) { props.setValue ("autosaveMinutes", v == "Every minute" ? 1 : v == "Every 10 minutes" ? 10 : v == "Off" ? 0 : 5); });
            p->select ("Interface size", { "100%", "90%", "110%", "125%" }, juce::String (props.getIntValue ("uiScale", 100)) + "%", [this] (const juce::String& v)
            {
                props.setValue ("uiScale", v.getIntValue());
                Dialogs::applyInterfaceSize (props);
            });
            p->select ("Language", { "English", "Norsk" }, "English", [this] (const juce::String& v)
            {
                if (v == "Norsk")
                    Theme::notify ("Language", "Norwegian isn't translated yet. The app stays in English for now.", this);
            });
            p->select ("Waveforms", { "Fuller", "True level" }, props.getBoolValue ("fullerWaves", true) ? "Fuller" : "True level", [this] (const juce::String& v)
            {
                props.setValue ("fullerWaves", v == "Fuller");
                Waveform::fullerWaves = v == "Fuller";
                if (session.onLookChanged) session.onLookChanged();
            });
            p->toggle ("Open the last project when the app starts", props.getBoolValue ("openLast", false),
                       [this] (bool on) { props.setValue ("openLast", on); }, "Off: every start is a new, empty project");
            p->toggle ("Show tips when I hover over buttons", props.getBoolValue ("tips", true), [this] (bool on)
            {
                props.setValue ("tips", on);
                if (session.onLookChanged) session.onLookChanged();
            });
            return p;
        }

        std::unique_ptr<juce::Component> shortcutsPage()
        {
            auto p = std::make_unique<RowsPage>();
            auto k = [&p] (const char* label, juce::StringArray keys) { p->keys (juce::String::fromUTF8 (label), keys); };
            const auto up = juce::String::fromUTF8 ("\xe2\x86\x91"), down = juce::String::fromUTF8 ("\xe2\x86\x93"), minus = juce::String::fromUTF8 ("\xe2\x88\x92");
            k ("Play / stop", { "Space" });
            k ("Record", { "R" });
            k ("Loop on / off", { "L" });
            k ("Metronome on / off", { "C" });
            k ("Back to where playback started", { "Num 0" });
            k ("Back to bar 1", { "Num 0", "Num 0" });
            k ("Back to the start", { "Home" });
            k ("Add a marker at the playhead", { "Ctrl", "M" });
            k ("Go to marker 1 to 9", { "Num 1-9" });
            k ("Previous / next marker", { "Ctrl", juce::String::fromUTF8 ("\xe2\x86\x90 / \xe2\x86\x92") });
            k ("Selected notes a half step up / down", { "Home", "End" });
            k ("Undo", { "Ctrl", "Z" });
            k ("Redo", { "Ctrl", "Y" });
            k ("Copy / cut", { "Ctrl", "C / X" });
            k ("Paste at the playhead", { "Ctrl", "V" });
            k ("Duplicate right after", { "Ctrl", "D" });
            k ("Copy by dragging", { "Alt", "Drag" });
            k ("Select several parts", { "Drag", "empty space" });
            k ("Remove an automation point", { "Right-click" });
            k ("Open a clip in the editor", { "Double-click" });
            k ("Select all", { "Ctrl", "A" });
            k ("Mute selected track", { "M" });
            k ("Solo selected track", { "S" });
            k ("Select track above / below", { up, down });
            k ("Select, Pencil, Eraser, Split (timeline)", { "1", "2", "3", "4" });
            k ("Cursor, Pencil, Eraser (piano roll, when clicked last)", { "1", "2", "3" });
            k ("Zoom in / out", { "+", minus });
            k ("Zoom in / out with the mouse", { "Ctrl", "Wheel" });
            k ("Taller / shorter tracks", { "Shift", "Wheel" });
            k ("Quantize notes", { "Q" });
            k ("Delete selected part or notes", { "Delete" });
            k ("Select more notes", { "Shift", "Click" });
            k ("Settings", { "Ctrl", "," });
            k ("Export", { "Ctrl", "E" });
            k ("Close pop-ups", { "Esc" });
            return p;
        }

        std::unique_ptr<juce::Component> updatesPage()
        {
            auto p = std::make_unique<RowsPage>();
            const int mine = Updater::thisBuild();
            p->text ("This version", juce::JUCEApplication::getInstance()->getApplicationVersion() + (mine > 0 ? " (build " + juce::String (mine) + ")" : juce::String (" (built by hand)")));
            auto* btn = p->button ("New version", "Update now", {}, "New versions download and install by themselves");
            auto* page = p.get();
            const int row = (int) p->rows.size() - 1;
            auto show = [b = juce::Component::SafePointer<DButton> (btn), pg = juce::Component::SafePointer<RowsPage> (page), row, mine]
            {
                if (b == nullptr || pg == nullptr) return;
                auto st = Updater::status();
                juce::String text = "Update now", help = mine > 0 ? "New versions download and install by themselves" : "Builds made by hand don't update themselves";
                bool enabled = mine > 0, primary = false;
                switch (st.state)
                {
                    case Updater::State::checking:    text = juce::String::fromUTF8 ("Checking\xe2\x80\xa6"); enabled = false; help = "Looking for a new version"; break;
                    case Updater::State::downloading: text = juce::String::fromUTF8 ("Downloading\xe2\x80\xa6 ") + juce::String (st.percent) + "%"; enabled = false;
                                                      help = "Build " + juce::String (st.build) + " is on its way"; break;
                    case Updater::State::installed:   text = "Restart now"; primary = true; help = "Build " + juce::String (st.build) + " is installed: it starts with the next restart"; break;
                    case Updater::State::upToDate:    text = "Check again"; help = "You have the newest version"; break;
                    case Updater::State::cantInstall: text = "Download build " + juce::String (st.build); primary = true; help = st.message; break;
                    case Updater::State::failed:      text = "Try again"; help = st.message; break;
                    case Updater::State::idle:        break;
                }
                b->text = text;
                b->primary = primary;
                b->setEnabled (enabled);
                pg->rows[(size_t) row].help = help;
                pg->resized();
                pg->repaint();
            };
            btn->onClick = [this]
            {
                auto st = Updater::status();
                if (st.state == Updater::State::installed)        { if (Updater::onRestartRequested) Updater::onRestartRequested(); return; }
                if (st.state == Updater::State::cantInstall)      { juce::URL (st.pageUrl.isNotEmpty() ? st.pageUrl : "https://github.com/Extricl4/DAW/releases/latest").launchInDefaultBrowser(); return; }
                Updater::start (true);
            };
            updateWatch = std::make_unique<OnChange> (Updater::events(), show);
            show();
            p->toggle ("Update automatically", props.getBoolValue ("autoUpdate", true), [this] (bool on)
            {
                props.setValue ("autoUpdate", on);
                if (on) Updater::start (true);
            }, "Looks for a new version each time the app starts, then downloads and installs it");
            return p;
        }
    };

    //==========================================================================
    // File > Export (.edlg): what, file, extras, a summary; then progress, then done
    class ExportDialog : public DialogBox, private juce::Timer
    {
    public:
        explicit ExportDialog (Session& s) : session (s)
        {
            title = "Export";
            auto& props = session.settings;
            for (auto* c : std::initializer_list<juce::Component*> { &song, &loop, &stems, &name, &format, &depth, &rate, &norm, &tail, &cancel, &go, &reveal, &done })
                addAndMakeVisible (c);
            for (auto* c : { &format, &depth, &rate, &tail }) Theme::setKind (*c, "ssel");
            Theme::setKind (name, "einp");
            name.setFont (Theme::font (12.5f, 500));
            name.setIndents (10, 7);
            name.setText (session.getTitle(), false);
            format.addItemList ({ "WAV", "FLAC", "OGG" }, 1);
            depth.addItemList ({ "16-bit", "24-bit", "32-bit float" }, 1);
            rate.addItemList ({ "44.1 kHz", "48 kHz", "96 kHz" }, 1);
            tail.addItemList ({ "Off", "1 s", "2 s", "4 s" }, 1);
            format.setSelectedItemIndex (juce::jlimit (0, 2, props.getIntValue ("exportFormat2", 0)), juce::dontSendNotification);
            depth.setSelectedItemIndex (juce::jlimit (0, 2, props.getIntValue ("exportDepth2", 1)), juce::dontSendNotification);
            rate.setSelectedItemIndex (juce::jlimit (0, 2, props.getIntValue ("exportRate2", 1)), juce::dontSendNotification);
            tail.setSelectedItemIndex (juce::jlimit (0, 3, props.getIntValue ("exportTail2", 2)), juce::dontSendNotification);
            norm.setOn (props.getBoolValue ("exportNormalise", false));
            song.setPressed (true);
            song.onClick = [this] { song.setPressed (true); loop.setPressed (false); update(); };
            loop.onClick = [this] { song.setPressed (false); loop.setPressed (true); update(); };
            stems.onChange = [this] { update(); };
            norm.onChange = [this] { update(); };
            for (auto* c : { &format, &depth, &rate, &tail }) c->onChange = [this] { update(); };
            name.onTextChange = [this] { update(); };
            cancel.onClick = [this] { close(); };
            go.primary = true;
            go.onClick = [this] { run(); };
            reveal.onClick = [this] { if (! written.isEmpty()) juce::File (written[0]).revealToUser(); close(); };
            done.primary = true;
            done.onClick = [this] { close(); };
            folder = session.getFile() != juce::File() ? session.getFile().getParentDirectory().getChildFile ("Exports")
                                                       : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (APP_NAME).getChildFile ("Exports");
            setSize (540, 46 + 16 + 13 + 10 + 30 + 14 + 1 + 14 + 13 + 10 + 54 + 8 + 54 + 14 + 1 + 14 + 13 + 10 + 30 + 10 + 30 + 14 + 50 + 6 + 12 + 30 + 16);
            update();
        }

        void layoutBody (juce::Rectangle<int> r) override
        {
            const bool setup = phase == 0;
            for (auto* c : std::initializer_list<juce::Component*> { &song, &loop, &stems, &name, &format, &depth, &rate, &norm, &tail, &cancel, &go })
                c->setVisible (setup);
            reveal.setVisible (phase == 2);
            done.setVisible (phase == 2);
            auto foot = r.removeFromBottom (30 + 12 + 16).withTrimmedTop (12).withTrimmedBottom (16).reduced (20, 0);
            if (setup)
            {
                go.setBounds (foot.removeFromRight (textW ("Export", Theme::font (12.0f, 600)) + 30));
                foot.removeFromRight (8);
                cancel.setBounds (foot.removeFromRight (textW ("Cancel", Theme::font (12.0f, 600)) + 30));
            }
            else
            {
                done.setBounds (foot.removeFromRight (textW ("Done", Theme::font (12.0f, 600)) + 30));
                foot.removeFromRight (8);
                reveal.setBounds (foot.removeFromRight (textW ("Show in folder", Theme::font (12.0f, 600)) + 30));
            }
            auto b = r.withTrimmedTop (16).reduced (20, 0);
            L.what = b.removeFromTop (13); b.removeFromTop (10);
            auto row = b.removeFromTop (30);
            const int sw = textW ("Whole song", Theme::font (12.0f, 500)) + 28, lw = textW ("Loop area", Theme::font (12.0f, 500)) + 28;
            L.seg = row.removeFromLeft (sw + lw + 1).withSizeKeepingCentre (sw + lw + 1, 30);
            song.setBounds (L.seg.withWidth (sw));
            loop.setBounds (L.seg.withTrimmedLeft (sw + 1));
            stems.setBounds (row.removeFromRight (32).withSizeKeepingCentre (32, 18));
            row.removeFromRight (10);
            L.stemsLbl = row;
            b.removeFromTop (14); L.hr1 = b.removeFromTop (1); b.removeFromTop (14);
            L.file = b.removeFromTop (13); b.removeFromTop (10);
            L.nameLbl = b.removeFromTop (16); b.removeFromTop (6);
            name.setBounds (b.removeFromTop (30));
            b.removeFromTop (8);
            auto three = b.removeFromTop (54);
            const int cw = (three.getWidth() - 20) / 3;
            juce::ComboBox* cols[] = { &format, &depth, &rate };
            for (int i = 0; i < 3; ++i)
            {
                auto c = three.removeFromLeft (cw);
                three.removeFromLeft (10);
                L.colLbl[i] = c.removeFromTop (16);
                c.removeFromTop (6);
                cols[i]->setBounds (c);
            }
            b.removeFromTop (14); L.hr2 = b.removeFromTop (1); b.removeFromTop (14);
            L.extras = b.removeFromTop (13); b.removeFromTop (10);
            auto e1 = b.removeFromTop (30);
            norm.setBounds (e1.removeFromRight (32).withSizeKeepingCentre (32, 18));
            L.normLbl = e1;
            b.removeFromTop (10);
            auto e2 = b.removeFromTop (30);
            tail.setBounds (e2.removeFromRight (110));
            L.tailLbl = e2;
            b.removeFromTop (14);
            L.sum = b.removeFromTop (50);
            L.state = r;
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            DialogBox::paintOverChildren (g);
            if (phase != 0) return;
            // .eseg: round the two buttons' outer corners and draw the outline
            juce::Path outside;
            outside.addRectangle (L.seg.toFloat());
            juce::Path inside;
            inside.addRoundedRectangle (L.seg.toFloat(), 6.0f);
            outside.setUsingNonZeroWinding (false);
            outside.addPath (inside);
            g.setColour (juce::Colour (0xff252628));
            g.fillPath (outside);
            g.setColour (Theme::cline);
            g.drawRoundedRectangle (L.seg.toFloat().reduced (0.5f), 6.0f, 1.0f);
            g.fillRect (song.getRight(), L.seg.getY(), 1, L.seg.getHeight());
        }

        void paint (juce::Graphics& g) override
        {
            DialogBox::paint (g);
            if (phase == 0)
            {
                slbl (g, L.what, "WHAT");
                g.setColour (Theme::soft);
                g.setFont (Theme::font (12.0f));
                g.drawText ("One file per track", L.stemsLbl, juce::Justification::centredRight, false);
                hr (g, L.hr1.getX(), L.hr1.getY(), L.hr1.getWidth());
                slbl (g, L.file, "FILE");
                flbl (g, L.nameLbl, "Name");
                const char* cols[] = { "Format", "Quality", "Sample rate" };
                for (int i = 0; i < 3; ++i) flbl (g, L.colLbl[i], cols[i]);
                hr (g, L.hr2.getX(), L.hr2.getY(), L.hr2.getWidth());
                slbl (g, L.extras, "EXTRAS");
                g.setColour (Theme::soft);
                g.setFont (Theme::font (12.0f));
                g.drawText ("Normalize", L.normLbl, juce::Justification::centredLeft, true);
                g.drawText ("Include effect tails", L.tailLbl, juce::Justification::centredLeft, true);
                // .esum
                g.setColour (Theme::field);
                g.fillRoundedRectangle (L.sum.toFloat(), 7.0f);
                g.setColour (Theme::line);
                g.drawRoundedRectangle (L.sum.toFloat().reduced (0.5f), 7.0f, 1.0f);
                auto t = L.sum.reduced (12, 10);
                g.setColour (Theme::text);
                g.setFont (Theme::font (12.0f, 600));
                g.drawText (summary, t.removeFromTop (15), juce::Justification::centredLeft, true);
                t.removeFromTop (3);
                g.setColour (Theme::mute);
                g.setFont (Theme::mono (11.0f, 500));
                g.drawText (folder.getChildFile (fileName()).getFullPathName(), t.removeFromTop (14), juce::Justification::centredLeft, true);
                return;
            }
            // .estate: running (a progress bar), then done (a check)
            auto s = L.state.withTrimmedTop (44).reduced (24, 0);
            if (phase == 1)
            {
                g.setColour (Theme::soft);
                g.setFont (Theme::font (12.0f));
                g.drawText (juce::String::fromUTF8 ("Exporting ") + fileName() + juce::String::fromUTF8 ("\xe2\x80\xa6"), s.removeFromTop (18), juce::Justification::centred, true);
                s.removeFromTop (10);
                auto bar = s.removeFromTop (8).toFloat();
                g.setColour (juce::Colour (0xff0d0e0f));
                g.fillRoundedRectangle (bar, 4.0f);
                g.setColour (Theme::blue);
                g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * (float) progress), 4.0f);
                s.removeFromTop (10);
                hint (g, s.removeFromTop (16), juce::String (juce::roundToInt (progress * 100)) + "%", juce::Justification::centred);
            }
            else
            {
                const bool ok = ! written.isEmpty();
                Theme::icon (g, ok ? Theme::Icons::check : Theme::Icons::x, s.removeFromTop (26).withSizeKeepingCentre (26, 26).toFloat(), ok ? Theme::blue : Theme::sOn, 2.4f);
                s.removeFromTop (10);
                g.setColour (Theme::soft);
                g.setFont (Theme::font (12.0f, 600));
                // (some of the files missing: said, so a track left out isn't found out later)
                g.drawText (ok ? "Saved " + (expected > written.size() ? juce::String (written.size()) + " of " + juce::String (expected) + " files"
                                             : written.size() == 1 ? juce::File (written[0]).getFileName() : juce::String (written.size()) + " files")
                               : juce::String ("Nothing was exported: is there audio in that range?"), s.removeFromTop (18), juce::Justification::centred, true);
                s.removeFromTop (10);
                hint (g, s.removeFromTop (16), folder.getFullPathName(), juce::Justification::centred);
            }
        }

    private:
        Session& session;
        DButton song { DButton::Kind::eseg, "Whole song" }, loop { DButton::Kind::eseg, "Loop area" },
                cancel { DButton::Kind::sbtn, "Cancel" }, go { DButton::Kind::sbtn, "Export" },
                reveal { DButton::Kind::sbtn, "Show in folder" }, done { DButton::Kind::sbtn, "Done" };
        DSwitch stems, norm;
        juce::TextEditor name;
        juce::ComboBox format, depth, rate, tail;
        juce::File folder;
        juce::String summary;
        juce::StringArray written;
        int expected = 0;                 // how many files the export was meant to write
        int phase = 0;
        double progress = 0;
        std::atomic<float> renderProgress { 0.0f };
        struct { juce::Rectangle<int> what, seg, stemsLbl, hr1, file, nameLbl, colLbl[3], hr2, extras, normLbl, tailLbl, sum, state; } L;

        juce::String fileName() const
        {
            auto n = juce::File::createLegalFileName (name.getText().trim().isEmpty() ? session.getTitle() : name.getText().trim());
            const char* ext[] = { "wav", "flac", "ogg" };
            return n + (stems.on ? juce::String::fromUTF8 (" \xe2\x80\x93 <track>.") : juce::String (".")) + ext[juce::jmax (0, format.getSelectedItemIndex())];
        }

        Session::ExportOptions options() const
        {
            Session::ExportOptions o;
            auto n = juce::File::createLegalFileName (name.getText().trim().isEmpty() ? session.getTitle() : name.getText().trim());
            o.file = folder.getChildFile (n);
            o.format = format.getText();
            const int bits[] = { 16, 24, 32 };
            const double rates[] = { 44100, 48000, 96000 };
            const double tails[] = { 0, 1, 2, 4 };
            o.bitDepth = bits[juce::jmax (0, depth.getSelectedItemIndex())];
            o.sampleRate = rates[juce::jmax (0, rate.getSelectedItemIndex())];
            o.tailSeconds = tails[juce::jmax (0, tail.getSelectedItemIndex())];
            o.loopOnly = loop.isPressed();
            o.perTrack = stems.on;
            o.normalise = norm.on;
            return o;
        }

        void update()
        {
            depth.setEnabled (format.getSelectedItemIndex() != 2);
            auto& e = session.edit();
            auto o = options();
            auto range = o.loopOnly ? session.transport().getLoopRange() : te::TimeRange (te::TimePosition(), e.getLength());
            auto secs = range.getLength().inSeconds() + o.tailSeconds;
            const int bytesPer[] = { 2, 3, 4 };
            auto bytes = secs * o.sampleRate * 2 * bytesPer[juce::jmax (0, depth.getSelectedItemIndex())];
            if (format.getSelectedItemIndex() == 1) bytes *= 0.6;
            if (format.getSelectedItemIndex() == 2) bytes = secs * 40000;
            int n = 1;
            if (o.perTrack)
            {
                n = juce::jmax (1, session.exportTargets (o).size());
            }
            auto& ts = e.tempoSequence;
            const int b0 = ts.toBarsAndBeats (range.getStart()).bars + 1, b1 = ts.toBarsAndBeats (range.getEnd() - te::TimeDuration::fromSeconds (0.001)).bars + 1;
            const int mm = (int) secs / 60, ss = (int) secs % 60;
            const double mb = bytes * n / 1048576.0;
            summary = "Bars " + juce::String (b0) + juce::String::fromUTF8 ("\xe2\x80\x93") + juce::String (b1) + juce::String::fromUTF8 (" \xc2\xb7 ")
                      + juce::String (mm) + ":" + (ss < 10 ? "0" : "") + juce::String (ss) + juce::String::fromUTF8 (" long \xc2\xb7 ")
                      + (n > 1 ? juce::String (n) + " files, " : juce::String()) + "about " + (mb < 10 ? juce::String (mb, 1) : juce::String (juce::roundToInt (mb))) + " MB";
            repaint();
        }

        void timerCallback() override
        {
            progress = juce::jmax (progress, (double) renderProgress.load());
            repaint();
        }

        void run()
        {
            auto& props = session.settings;
            props.setValue ("exportFormat2", format.getSelectedItemIndex());
            props.setValue ("exportDepth2", depth.getSelectedItemIndex());
            props.setValue ("exportRate2", rate.getSelectedItemIndex());
            props.setValue ("exportTail2", tail.getSelectedItemIndex());
            props.setValue ("exportNormalise", norm.on);
            auto o = options();

            // files of the same name: ask first, then export
            int existing = 0;
            for (auto& f : session.exportTargets (o)) if (f.existsAsFile()) ++existing;
            if (existing > 0 && ! replaceAgreed)
            {
                auto opts = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon).withTitle ("Replace?")
                                .withMessage (existing == 1 ? juce::String ("A file with that name is already there. Replace it?")
                                                            : juce::String (existing) + " files with those names are already there. Replace them?")
                                .withButton ("Replace").withButton ("Cancel").withAssociatedComponent (this);
                juce::AlertWindow::showAsync (opts, [safe = juce::Component::SafePointer<ExportDialog> (this)] (int r)
                {
                    if (safe == nullptr || r != 1) return;
                    safe->replaceAgreed = true;
                    safe->run();
                });
                return;
            }
            replaceAgreed = false;
            folder.createDirectory();
            phase = 1;
            progress = 0;
            resized();
            repaint();
            // let the progress state show, then render (the engine renders on this thread; the bar moves between files)
            juce::Timer::callAfterDelay (60, [safe = juce::Component::SafePointer<ExportDialog> (this), o]
            {
                if (safe == nullptr) return;
                // the engine reports each render's progress: shown in the dialog's own bar
                const int files = o.perTrack ? juce::jmax (1, safe->session.exportTargets (o).size()) : 1;
                int fileNo = 0;
                double last = 0;
                AppUIBehaviour::progressSink = [safe, files, &fileNo, &last] (double p)
                {
                    if (p < last - 0.5) ++fileNo;      // the next file's render started
                    last = p;
                    if (safe != nullptr) { safe->progress = juce::jlimit (0.0, 1.0, (fileNo + p) / files); safe->repaint(); }
                };
                const int wanted = safe->session.exportTargets (o).size();
                auto result = safe->session.exportAudio (o);
                AppUIBehaviour::progressSink = nullptr;
                if (safe == nullptr) return;
                safe->written = result;
                safe->expected = wanted;
                safe->progress = 1.0;
                safe->phase = 2;
                safe->resized();
                safe->repaint();
            });
        }
        bool replaceAgreed = false;
    };

    //==========================================================================
    // The tempo pop-up (.pop, 240 wide): Tempo, Time signature, Starts at bar; Remove and Done
    class TempoPop : public juce::Component
    {
    public:
        TempoPop (Session& s, double b, std::function<void()> done) : session (s), beat (b), onDone (std::move (done))
        {
            for (auto* e : { &bpm, &sig, &bar })
            {
                addAndMakeVisible (e);
                Theme::setKind (*e, "num");
                e->setJustification (juce::Justification::centred);
                e->setFont (Theme::mono (13.0f));
                e->setSelectAllWhenFocused (true);
                e->onReturnKey = [this, e] { commit (*e); };
                e->onFocusLost = [this, e] { commit (*e); };
            }
            addAndMakeVisible (remove);
            addAndMakeVisible (ok);
            ok.primary = true;
            ok.onClick = [this] { commit (bpm); commit (sig); commit (bar); Pop::close(); };
            remove.onClick = [this]
            {
                session.mark ("Remove tempo change");
                session.removeTempoMark (beat);
                if (onDone) onDone();
                Pop::close();
            };
            load();
            setSize (240 - 12, 3 * 26 + 2 * 6 + 4 + 8 + 1 + 6 + 30 + 2);
        }
        juce::String titleText() const
        {
            const int barNo = session.edit().tempoSequence.toBarsAndBeats (session.edit().tempoSequence.toTime (te::BeatPosition::fromBeats (beat))).bars + 1;
            return first ? juce::String ("Song start (bar 1)") : "Change at bar " + juce::String (barNo);
        }
        void paint (juce::Graphics& g) override
        {
            g.setColour (Theme::soft);
            g.setFont (Theme::font (12.0f));
            const char* labels[] = { "Tempo", "Time signature", "Starts at bar" };
            for (int i = 0; i < 3; ++i)
                g.drawText (labels[i], 6, 4 + i * 32, 100, 26, juce::Justification::centredLeft, false);
            g.setColour (Theme::mute);
            g.setFont (Theme::font (10.5f));
            g.drawText ("BPM", bpm.getRight() + 6, 4, 28, 26, juce::Justification::centredLeft, false);
            g.setColour (Theme::line);
            g.fillRect (0, 4 + 3 * 26 + 2 * 6 + 8, getWidth(), 1);
        }
        void resized() override
        {
            const int x = getWidth() - 6 - 28 - 6 - 64;
            bpm.setBounds (x, 4, 64, 26);
            sig.setBounds (x, 4 + 32, 64, 26);
            bar.setBounds (x, 4 + 64, 64, 26);
            auto foot = juce::Rectangle<int> (6, 4 + 3 * 26 + 2 * 6 + 8 + 1 + 6, getWidth() - 12, 30);
            ok.setBounds (foot.removeFromRight (textW ("Done", Theme::font (12.0f, 600)) + 30));
            remove.setBounds (foot.removeFromLeft (textW ("Remove", Theme::font (12.0f, 600)) + 30));
        }
    private:
        Session& session;
        double beat;
        bool first = false;
        std::function<void()> onDone;
        juce::TextEditor bpm, sig, bar;
        DButton remove { DButton::Kind::sbtn, "Remove" }, ok { DButton::Kind::sbtn, "Done" };

        void load()
        {
            auto& ts = session.edit().tempoSequence;
            for (auto& m : session.tempoMarks()) if (std::abs (m.beat - beat) < 1e-6) first = m.first;
            const double b = ts.getTempoAt (te::BeatPosition::fromBeats (beat)).getBpm();
            auto& s = ts.getTimeSigAt (te::BeatPosition::fromBeats (beat));
            bpm.setText (juce::String (b, b == std::floor (b) ? 0 : 2), false);
            sig.setText (juce::String (s.numerator.get()) + "/" + juce::String (s.denominator.get()), false);
            bar.setText (juce::String (ts.toBarsAndBeats (ts.toTime (te::BeatPosition::fromBeats (beat))).bars + 1), false);
            bar.setEnabled (! first);
            bar.setAlpha (first ? 0.45f : 1.0f);
            remove.setVisible (! first);
        }

        void commit (juce::TextEditor& e)
        {
            auto& ts = session.edit().tempoSequence;
            const double b = ts.getTempoAt (te::BeatPosition::fromBeats (beat)).getBpm();
            auto& s = ts.getTimeSigAt (te::BeatPosition::fromBeats (beat));
            int n = s.numerator.get(), d = s.denominator.get();
            double newBpm = b;
            if (&e == &bpm)
            {
                auto v = bpm.getText().getDoubleValue();
                if (v >= 20 && v <= 300) newBpm = v;
            }
            if (&e == &sig)
            {
                auto t = sig.getText().removeCharacters (" ");
                auto nn = t.upToFirstOccurrenceOf ("/", false, false).getIntValue(), dd = t.fromFirstOccurrenceOf ("/", false, false).getIntValue();
                if (nn >= 1 && nn <= 32 && (dd == 1 || dd == 2 || dd == 4 || dd == 8 || dd == 16 || dd == 32)) { n = nn; d = dd; }
            }
            if (&e == &bar && ! first)
            {
                // move the change to the start of another bar
                const int want = bar.getText().getIntValue();
                const int now = ts.toBarsAndBeats (ts.toTime (te::BeatPosition::fromBeats (beat))).bars + 1;
                if (want >= 2 && want <= Session::maxBars && want != now)
                {
                    session.mark ("Move tempo change");
                    beat = session.moveTempoMark (beat, want);
                    if (onDone) onDone();
                }
                load();
                return;
            }
            if (std::abs (newBpm - b) > 1e-6 || n != s.numerator.get() || d != s.denominator.get())
            {
                session.mark ("Tempo change");
                session.setTempoMark (beat, newBpm, n, d);
                if (onDone) onDone();
            }
            load();
        }
    };
}

namespace Dialogs
{
void showExport (Session& s, juce::Component*)
{
    Modal::show (std::make_unique<ExportDialog> (s));
}

void showSettings (Session& s, juce::PropertiesFile& props, int startTab)
{
    if (auto* m = Modal::current.getComponent())
        if (dynamic_cast<SettingsDialog*> (m->dialog()) != nullptr) { m->close(); }
    Modal::show (std::make_unique<SettingsDialog> (s, props, startTab));
}

bool isDialogOpen()
{
    return Modal::current != nullptr;
}

void showTempoEditor (Session& s, double beat, bool isNew, juce::Rectangle<int> screenArea, std::function<void()> onDone)
{
    if (isNew)
    {
        // the design: "Add tempo change" puts one there (the tempo and signature already playing), then opens it
        auto& ts = s.edit().tempoSequence;
        const double b = ts.getTempoAt (te::BeatPosition::fromBeats (beat)).getBpm();
        auto& sig = ts.getTimeSigAt (te::BeatPosition::fromBeats (beat));
        s.mark ("Tempo change");
        s.setTempoMark (beat, b, sig.numerator.get(), sig.denominator.get());
        if (onDone) onDone();
    }
    auto pop = std::make_unique<TempoPop> (s, beat, onDone);
    auto title = pop->titleText();
    Pop::show (std::move (pop), title, screenArea.getBottomLeft());
}

void scanPlugins (te::Engine& engine, juce::PropertiesFile& props)
{
    if (theScan != nullptr && theScan->running())
        return;
    theScan = std::make_unique<PluginScan> (engine, props);
    scanStatus = { true, 0, {}, scanStatus.lastFound };
    theScan->onProgress = [] (int done, int, const juce::String& now)
    {
        scanStatus.percent = done;
        scanStatus.now = now;
        scanEvents().sendChangeMessage();
    };
    theScan->onDone = [] (int found)
    {
        scanStatus.running = false;
        scanStatus.percent = 100;
        scanStatus.now = {};
        scanStatus.lastFound = found;
        scanEvents().sendChangeMessage();
    };
    theScan->start();
    scanEvents().sendChangeMessage();
}

PluginScanStatus pluginScanStatus()
{
    return scanStatus;
}

juce::ChangeBroadcaster& pluginScanEvents()
{
    return scanEvents();
}

void stopPluginScan (te::Engine& engine)
{
    if (theScan != nullptr && theScan->running())
        if (engine.getPluginManager().abortCurrentPluginScan)
            engine.getPluginManager().abortCurrentPluginScan();       // don't wait for the plugin being looked at
    theScan.reset();
    scanStatus.running = false;
}

void applyEngineSettings (te::Engine& engine, juce::PropertiesFile& props)
{
    AudioSetup::applyInputPrefs (engine, props);
}

void applyInterfaceSize (juce::PropertiesFile& props)
{
    juce::Desktop::getInstance().setGlobalScaleFactor (juce::jlimit (50, 200, props.getIntValue ("uiScale", 100)) / 100.0f);
}

}
