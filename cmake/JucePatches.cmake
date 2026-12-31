# Obsidian DAW: small changes to JUCE and the engine, applied to the fetched code before it's built.
# It's done once (the file is checked first), and the build stops if JUCE's code no longer matches.
#  - while building a plug-in's parameter list, JUCE asked the plug-in for its parameter count again for every
#    parameter. In copy-protected plug-ins (Neural DSP's Archetypes) that question is slow, so with hundreds of
#    parameters loading took minutes and looked frozen. Now it's asked once, like other hosts do.

set(_obs_vst3 "${JUCE_DIR}/modules/juce_audio_processors/format_types/juce_VST3PluginFormat.cpp")
file(READ "${_obs_vst3}" _obs_src)
string(REPLACE "\r\n" "\n" _obs_src "${_obs_src}")     # (the same whichever line endings the checkout has)
set(_obs_changed FALSE)

# (an earlier version of this patch, in a JUCE that's still around from a previous build: taken out)
string(FIND "${_obs_src}" "obsidian_vst3::settle" _obs_old)
if (NOT _obs_old EQUAL -1)
    string(REGEX REPLACE "#include \"[^\"\n]*Vst3Settle\\.h\"[^\n]*\n\n" "" _obs_src "${_obs_src}")
    string(REGEX REPLACE "        obsidian_vst3::settle \\(\\*editController\\);[^\n]*\n" "" _obs_src "${_obs_src}")
    set(_obs_changed TRUE)
endif()

string(FIND "${_obs_src}" "(Obsidian DAW: asked once)" _obs_done)
if (_obs_done EQUAL -1)
    set(_obs_from [==[        for (int i = 0; i < editController->getParameterCount(); ++i)
        {
            auto* param = new VST3Parameter (*this, i);]==])
    set(_obs_to [==[        const auto numParams = editController->getParameterCount();    // (Obsidian DAW: asked once)

        for (int i = 0; i < numParams; ++i)
        {
            auto* param = new VST3Parameter (*this, i);]==])
    string(FIND "${_obs_src}" "${_obs_from}" _obs_at)
    if (_obs_at EQUAL -1)
        message(FATAL_ERROR "JucePatches: juce_VST3PluginFormat.cpp has changed; the patch needs updating")
    endif()
    string(REPLACE "${_obs_from}" "${_obs_to}" _obs_src "${_obs_src}")
    set(_obs_changed TRUE)
endif()

if (_obs_changed)
    file(WRITE "${_obs_vst3}" "${_obs_src}")
    message(STATUS "JucePatches: VST3 parameter count asked once")
endif()

# Obsidian DAW: a small change to the engine, the same way.
#  - the engine monitors per input, not per track: when one track on an input monitored, every track on that input
#    played the live sound through its own plug-ins (a guitar heard through two amp chains). Now a track whose
#    "liveOff" flag is set (Session::applyLiveFlags sets it on tracks that don't monitor) doesn't play it live.
set(_obs_in "${TE_DIR}/modules/tracktion_engine/playback/devices/tracktion_InputDevice.cpp")
file(READ "${_obs_in}" _obs_src)
string(REPLACE "\r\n" "\n" _obs_src "${_obs_src}")
string(FIND "${_obs_src}" "(Obsidian DAW: per track 2)" _obs_done)
if (_obs_done EQUAL -1)
    # (the first version of this patch, in an engine that's still around from a previous build: put back first)
    string(REPLACE [==[return ! (bool) t.state.getProperty ("liveOff", false);    // (Obsidian DAW: per track)]==] [==[return true;]==] _obs_src "${_obs_src}")
    set(_obs_from [==[            case InputDevice::MonitorMode::on:          return true;
            case InputDevice::MonitorMode::automatic:   return isRecordingEnabled (t.itemID);]==])
    set(_obs_to [==[            case InputDevice::MonitorMode::on:          return ! (bool) t.state.getProperty ("liveOff", false);    // (Obsidian DAW: per track 2)
            case InputDevice::MonitorMode::automatic:   return isRecordingEnabled (t.itemID) && ! (bool) t.state.getProperty ("liveOff", false);]==])
    string(FIND "${_obs_src}" "${_obs_from}" _obs_at)
    if (_obs_at EQUAL -1)
        message(FATAL_ERROR "JucePatches: tracktion_InputDevice.cpp has changed; the patch needs updating")
    endif()
    string(REPLACE "${_obs_from}" "${_obs_to}" _obs_src "${_obs_src}")
    file(WRITE "${_obs_in}" "${_obs_src}")
    message(STATUS "JucePatches: monitoring per track")
endif()
