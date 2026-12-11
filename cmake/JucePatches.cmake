# Obsidian DAW: two small changes to JUCE's VST3 hosting, applied to the fetched JUCE before it's built.
# Each is done once (the file is checked first) and the build stops if JUCE's code no longer matches.
#  - a plug-in asked for its parameters straight after it's created is given the message loop until it answers
#    (see Vst3Settle.h: Neural DSP's Archetypes wait forever otherwise)

set(_obs_vst3 "${JUCE_DIR}/modules/juce_audio_processors/format_types/juce_VST3PluginFormat.cpp")
file(READ "${_obs_vst3}" _obs_src)
if (NOT _obs_src MATCHES "obsidian_vst3::settle")
    set(_obs_call_from [==[        configureParameters();
        setupIO();]==])
    set(_obs_call_to [==[        obsidian_vst3::settle (*editController);    // (Obsidian DAW)
        configureParameters();
        setupIO();]==])
    set(_obs_class_from "class VST3PluginInstance final  : public AudioPluginInstance")
    string(FIND "${_obs_src}" "${_obs_call_from}" _obs_a)
    string(FIND "${_obs_src}" "${_obs_class_from}" _obs_b)
    if (_obs_a EQUAL -1 OR _obs_b EQUAL -1)
        message(FATAL_ERROR "JucePatches: juce_VST3PluginFormat.cpp has changed; the patch needs updating")
    endif()
    string(REPLACE "${_obs_call_from}" "${_obs_call_to}" _obs_src "${_obs_src}")
    string(REPLACE "${_obs_class_from}" "#include \"${CMAKE_CURRENT_LIST_DIR}/Vst3Settle.h\"    // (Obsidian DAW)\n\n${_obs_class_from}" _obs_src "${_obs_src}")
    file(WRITE "${_obs_vst3}" "${_obs_src}")
    message(STATUS "JucePatches: VST3 plug-ins settle before their parameters are read")
endif()
