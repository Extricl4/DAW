// Obsidian DAW: included into JUCE's juce_VST3PluginFormat.cpp (inside namespace juce) by cmake/JucePatches.cmake.
//
// Some plug-ins only finish starting up while the host's message loop runs (Neural DSP's Archetypes, for one:
// asked for their parameters straight after being created, they wait forever for work of their own that needs the
// message thread). Cubase asks later, after the message loop has run; JUCE asks at once.
// So the first question is asked from a helper thread: a normal plug-in answers at once and nothing else happens;
// one that is still starting up gets the message loop running (with clicks and keys held back) until it answers.

#include <thread>
#include <atomic>

namespace obsidian_vst3
{
    struct HoldInput final : public Component
    {
        HoldInput()                              { setInterceptsMouseClicks (false, false); }
        void inputAttemptWhenModal() override    {}            // (no beep while it waits)
    };

    inline void settle (Steinberg::Vst::IEditController& controller)
    {
        auto* mm = MessageManager::getInstanceWithoutCreating();
        if (mm == nullptr || ! mm->isThisTheMessageThread())
            return;

        auto done = std::make_shared<std::atomic<bool>> (false);
        auto keep = VSTComSmartPtr<Steinberg::Vst::IEditController>::addOwner (&controller);
        std::thread asker ([keep, done] { keep->getParameterCount(); done->store (true); });

        // a normal plug-in: answered within a moment, without the message loop
        for (int i = 0; i < 40 && ! done->load(); ++i)
            Thread::sleep (5);

       #if JUCE_MODAL_LOOPS_PERMITTED
        if (! done->load())
        {
            HoldInput hold;
            hold.enterModalState (false);
            MouseCursor::showWaitCursor();
            const auto giveUp = Time::getMillisecondCounter() + 90000;
            while (! done->load() && Time::getMillisecondCounter() < giveUp)
                mm->runDispatchLoopUntil (10);
            MouseCursor::hideWaitCursor();
            hold.exitModalState (0);
        }
       #endif

        asker.join();                            // (after 90 s: waits here, as before)
    }
}
