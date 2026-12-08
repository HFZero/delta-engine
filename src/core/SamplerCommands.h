// sampler.sound.load / .set / .remove / .list (see docs/SAMPLER.md).
#pragma once
#include "Controller.h"

namespace delta
{
/** Handles a `sampler.*` command; failures throw protocol::ProtocolError. */
juce::var handleSamplerCommand(Controller& controller, const juce::String& cmd, const juce::var& params);
}
