#pragma once
#include "../StockUI.h"

// The Obsidian stock plugins. Their ids and unique ids never change (saved projects use them).
namespace Stock
{
inline const Info eqInfo         { "eq",         "EQ",         "Fx|EQ",         0x4f624551 };
inline const Info compInfo       { "compressor", "Compressor", "Fx|Dynamics",   0x4f62436d };
inline const Info limiterInfo    { "limiter",    "Limiter",    "Fx|Dynamics",   0x4f624c6d };
inline const Info gateInfo       { "gate",       "Gate",       "Fx|Dynamics",   0x4f624774 };
inline const Info reverbInfo     { "reverb",     "Reverb",     "Fx|Reverb",     0x4f625276 };
inline const Info delayInfo      { "delay",      "Delay",      "Fx|Delay",      0x4f62446c };
inline const Info chorusInfo     { "chorus",     "Chorus",     "Fx|Modulation", 0x4f624368 };
inline const Info flangerInfo    { "flanger",    "Flanger",    "Fx|Modulation", 0x4f62466c };
inline const Info phaserInfo     { "phaser",     "Phaser",     "Fx|Modulation", 0x4f625068 };
inline const Info tremoloInfo    { "tremolo",    "Tremolo",    "Fx|Modulation", 0x4f625472 };
inline const Info saturationInfo { "saturation", "Saturation", "Fx|Distortion", 0x4f625374 };
inline const Info filterInfo     { "filter",     "Filter",     "Fx|Filter",     0x4f624674 };
inline const Info utilityInfo    { "utility",    "Utility",    "Fx|Tools",      0x4f625574 };
inline const Info tunerInfo      { "tuner",      "Tuner",      "Fx|Tools",      0x4f62546e };

std::unique_ptr<Processor> makeEq();
std::unique_ptr<Processor> makeCompressor();
std::unique_ptr<Processor> makeLimiter();
std::unique_ptr<Processor> makeGate();
std::unique_ptr<Processor> makeReverb();
std::unique_ptr<Processor> makeDelay();
std::unique_ptr<Processor> makeChorus();
std::unique_ptr<Processor> makeFlanger();
std::unique_ptr<Processor> makePhaser();
std::unique_ptr<Processor> makeTremolo();
std::unique_ptr<Processor> makeSaturation();
std::unique_ptr<Processor> makeFilter();
std::unique_ptr<Processor> makeUtility();
std::unique_ptr<Processor> makeTuner();
}
