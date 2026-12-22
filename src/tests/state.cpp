/*
 * OB-Xd was originally written by Vadim Filatov, and then a version
 * was released under the GPL3 at https://github.com/reales/OB-Xd.
 * Subsequently, the product was continued by DiscoDSP and the copyright
 * holders as an excellent closed source product.
 *
 * This repository is a successor to OB-Xd version 2.11.
 * Copyright 2013-2025 by the authors as indicated in the original release,
 * and subsequent authors as per GitHub transaction log.
 *
 * OB-Xf is released under the GNU General Public Licence v3 or later
 * (GPL-3.0-or-later). The license is found in the file "LICENSE"
 * in the root of this repository or at:
 * https://www.gnu.org/licenses/gpl-3.0.en.html
 *
 * Source code is available at https://github.com/surge-synthesizer/OB-Xf
 */

#include "ObxfProcessor.h"

#include <catch2/catch2.hpp>

#include <map>

juce::AudioProcessorEditor *ObxfAudioProcessor::createEditor() { return nullptr; }
bool ObxfAudioProcessor::hasEditor() const { return false; }

namespace
{
using Values = std::map<juce::String, float>;

// params snap to steps of 1e-5
constexpr float tolerance{2e-5f};

Values paramValues(ObxfAudioProcessor &processor)
{
    Values result;

    for (auto *param : ObxfAudioProcessor::ObxfParams(processor))
        result[param->paramID] = param->convertTo0to1(param->get());

    return result;
}

Values editAllParams(ObxfAudioProcessor &processor, int seed)
{
    juce::Random random(seed);

    for (auto *param : ObxfAudioProcessor::ObxfParams(processor))
        param->setValueNotifyingHost(random.nextFloat());

    return paramValues(processor);
}

Values valuesIn(ObxfAudioProcessor &processor, const juce::XmlElement &program)
{
    Values result;

    for (auto *param : ObxfAudioProcessor::ObxfParams(processor))
        result[param->paramID] =
            static_cast<float>(program.getDoubleAttribute(param->paramID, -1.0));

    return result;
}

void requireSame(const Values &actual, const Values &expected)
{
    REQUIRE(actual.size() == expected.size());

    for (const auto &[id, value] : expected)
    {
        INFO(id);
        REQUIRE(actual.at(id) == Approx(value).margin(tolerance));
    }
}
} // namespace

TEST_CASE("Edits made before audio runs are saved", "[state]")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ObxfAudioProcessor processor;

    const auto edited = editAllParams(processor, 1);
    juce::MemoryBlock data;

    SECTION("In the DAW state")
    {
        processor.getStateInformation(data);
        const auto xml = juce::AudioProcessor::getXmlFromBinary(data.getData(),
                                                                static_cast<int>(data.getSize()));
        REQUIRE(xml);
        REQUIRE(xml->getChildByName("program"));
        requireSame(valuesIn(processor, *xml->getChildByName("program")), edited);
    }

    SECTION("In a patch")
    {
        processor.getUtils().getProgramStateInformation(data);
        const auto xml = juce::AudioProcessor::getXmlFromBinary(data.getData(),
                                                                static_cast<int>(data.getSize()));
        REQUIRE(xml);
        requireSame(valuesIn(processor, *xml), edited);
    }
}

TEST_CASE("A state restored before audio runs survives audio starting", "[state]")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ObxfAudioProcessor source, restored;

    const auto edited = editAllParams(source, 2);
    juce::MemoryBlock data;
    source.getStateInformation(data);

    editAllParams(restored, 3);
    restored.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
    requireSame(paramValues(restored), edited);

    restored.prepareToPlay(48000.0, 64);
    requireSame(paramValues(restored), edited);

    for (const auto &[id, value] : edited)
    {
        INFO(id);
        REQUIRE(restored.getActiveProgram().getValueById(id) == Approx(value).margin(tolerance));
    }
}

TEST_CASE("Mutating before audio runs keeps edits in the other sections", "[state]")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ObxfAudioProcessor processor;

    const auto edited = editAllParams(processor, 4);

    // with nothing to mutate this passes only if the edits reach the active program
    processor.mutateSections.reset();
    processor.mutatePatch();

    for (const auto &[id, value] : edited)
    {
        INFO(id);
        REQUIRE(processor.getActiveProgram().getValueById(id) == Approx(value).margin(tolerance));
    }
}
