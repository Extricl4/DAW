# Obsidian DAW: a small change to JUCE's VST3 hosting, applied to the fetched JUCE before it's built.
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
