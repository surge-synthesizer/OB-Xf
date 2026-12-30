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

#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <map>
#include <thread>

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

    auto patch = std::make_shared<Utils::PatchTreeNode>();
    patch->file =
        juce::File(OBXF_FACTORY_PATCH_DIR).findChildFiles(juce::File::findFiles, true, "*.fxp")[0];
    processor.getUtils().patchesAsLinearList = {patch};

    const auto edited = editAllParams(processor, 4);

    processor.mutateSections.reset();
    processor.mutateSections.set(0);
    processor.mutatePatch();

    const auto mutated = paramValues(processor);
    REQUIRE(mutated != edited);

    for (const auto &info : ParameterList)
    {
        if (!info.meta.hasFeature(mutateSectionList[0]))
        {
            INFO(info.ID);
            REQUIRE(mutated.at(info.ID) == Approx(edited.at(info.ID)).margin(tolerance));
        }
    }

    processor.getParamCoordinator().getParameterUpdateHandler().undo();
    requireSame(paramValues(processor), edited);
}

TEST_CASE("Loading while the audio thread applies older edits gives the loaded values", "[state]")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ObxfAudioProcessor source, processor;

    const auto saved = editAllParams(source, 5);
    juce::MemoryBlock data;
    source.getStateInformation(data);

    const Program initPatch;
    auto &updateHandler = processor.getParamCoordinator().getParameterUpdateHandler();
    std::atomic<bool> running{true};
    std::thread audio([&] {
        while (running)
        {
            updateHandler.updateParameters();
            std::this_thread::yield();
        }
    });

    int wrongLoads{0}, wrongInits{0};

    for (int i = 0; i < 300; ++i)
    {
        editAllParams(processor, 100 + i);
        processor.setStateInformation(data.getData(), static_cast<int>(data.getSize()));

        for (const auto &[id, value] : paramValues(processor))
        {
            if (std::abs(value - saved.at(id)) > tolerance)
            {
                ++wrongLoads;
                break;
            }
        }

        editAllParams(processor, 1000 + i);
        processor.getUtils().initializePatch();

        for (const auto &[id, value] : paramValues(processor))
        {
            if (std::abs(value - initPatch.getValueById(id)) > tolerance)
            {
                ++wrongInits;
                break;
            }
        }
    }

    running = false;
    audio.join();
    updateHandler.updateParameters();

    REQUIRE(wrongLoads == 0);
    REQUIRE(wrongInits == 0);

    for (const auto &[id, value] : paramValues(processor))
    {
        INFO(id);
        REQUIRE(processor.getActiveProgram().getValueById(id) == Approx(value).margin(tolerance));
    }
}

TEST_CASE("MPE matrix edits and loads before audio runs are kept", "[state]")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ObxfAudioProcessor source, processor;

    auto savedDepth = [](ObxfAudioProcessor &from) {
        juce::MemoryBlock data;
        from.getStateInformation(data);
        const auto xml = juce::AudioProcessor::getXmlFromBinary(data.getData(),
                                                                static_cast<int>(data.getSize()));
        const auto *row = xml->getChildByName("program")
                              ->getChildByName("VoiceMatrix")
                              ->getChildByAttribute("idx", "3");
        return row ? row->getDoubleAttribute("depth") : 0.0;
    };

    const MatrixRow row{MatrixSource::Lift, MatrixTarget::FilterCutoff, -0.75f};
    source.pushMatrixRowUpdate(3, row);
    REQUIRE(savedDepth(source) == Approx(-0.75));

    juce::MemoryBlock data;
    source.getStateInformation(data);

    // more edits than any queue would hold
    for (int i = 0; i < 2000; ++i)
        processor.pushMatrixRowUpdate(3, {MatrixSource::Lift, MatrixTarget::Osc1Vol, 0.5f});

    processor.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
    REQUIRE(savedDepth(processor) == Approx(-0.75));

    juce::AudioBuffer<float> buffer(2, 64);
    juce::MidiBuffer midi;
    processor.prepareToPlay(48000.0, 64);
    processor.processBlock(buffer, midi);

    const auto &engineRow = processor.getSynth().getMotherboard()->voiceMatrix.rows[3];
    REQUIRE(engineRow.source == row.source);
    REQUIRE(engineRow.target == row.target);
    REQUIRE(engineRow.depth == row.depth);
    REQUIRE(savedDepth(processor) == Approx(-0.75));
}

TEST_CASE("Init Patch clears the MPE matrix", "[state]")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ObxfAudioProcessor processor;

    juce::AudioBuffer<float> buffer(2, 64);
    juce::MidiBuffer midi;
    processor.prepareToPlay(48000.0, 64);

    const auto &engineRow = processor.getSynth().getMotherboard()->voiceMatrix.rows[3];

    processor.pushMatrixRowUpdate(3, {MatrixSource::Lift, MatrixTarget::FilterCutoff, 0.5f});
    processor.processBlock(buffer, midi);
    REQUIRE(engineRow.isActive());

    processor.getUtils().initializePatch();
    REQUIRE_FALSE(processor.matrixRows.get(3).isActive());

    processor.processBlock(buffer, midi);
    REQUIRE_FALSE(engineRow.isActive());
}

namespace
{
constexpr std::array outOfRange{-1.0,
                                -0.05,
                                2.0,
                                5.0,
                                20.0,
                                1e30,
                                -1e30,
                                std::numeric_limits<double>::infinity(),
                                std::numeric_limits<double>::quiet_NaN()};

std::unique_ptr<juce::XmlElement> stateOf(ObxfAudioProcessor &processor)
{
    juce::MemoryBlock data;
    processor.getStateInformation(data);
    return juce::AudioProcessor::getXmlFromBinary(data.getData(), static_cast<int>(data.getSize()));
}

void loadState(ObxfAudioProcessor &processor, const juce::XmlElement &xml)
{
    juce::MemoryBlock data;
    juce::AudioProcessor::copyXmlToBinary(xml, data);
    processor.setStateInformation(data.getData(), static_cast<int>(data.getSize()));
}

bool playsFiniteAudio(ObxfAudioProcessor &processor)
{
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 0.8f), 0);
    midi.addEvent(juce::MidiMessage::pitchWheel(1, 16383), 32);
    midi.addEvent(juce::MidiMessage::noteOff(1, 60, 0.5f), 200);
    processor.processBlock(buffer, midi);

    for (int c = 0; c < buffer.getNumChannels(); ++c)
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (!std::isfinite(buffer.getSample(c, i)))
                return false;

    return true;
}

void requireNormalized(ObxfAudioProcessor &processor)
{
    for (const auto &[id, value] : processor.getActiveProgram().values)
    {
        INFO(id << " = " << value.load());
        REQUIRE((value.load() >= 0.f && value.load() <= 1.f));
    }
}
} // namespace

TEST_CASE("Out-of-range parameter values in a saved state are clamped", "[state]")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ObxfAudioProcessor processor;
    processor.prepareToPlay(48000.0, 256);

    const auto good = stateOf(processor);
    good->getChildByName("program")->setAttribute(juce::String(SynthParam::ID::Filter4PoleMode),
                                                  1.0);
    good->getChildByName("program")->setAttribute(juce::String(SynthParam::ID::Filter4PoleXpander),
                                                  1.0);

    for (const auto &info : ParameterList)
    {
        for (const auto value : outOfRange)
        {
            INFO(info.ID << " = " << value);

            auto bad = *good;
            bad.getChildByName("program")->setAttribute(info.ID, value);
            loadState(processor, bad);

            requireNormalized(processor);
            REQUIRE(processor.getActiveProgram().getValueById(info.ID) == (value > 0 ? 1.f : 0.f));
            REQUIRE(playsFiniteAudio(processor));
        }
    }
}

TEST_CASE("Out-of-range parameter values from the host are clamped", "[state]")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ObxfAudioProcessor processor;
    processor.prepareToPlay(48000.0, 256);

    for (auto *param : ObxfAudioProcessor::ObxfParams(processor))
    {
        const auto before = param->convertTo0to1(param->get());

        for (const auto value : outOfRange)
        {
            INFO(param->paramID << " = " << value);
            param->setValueNotifyingHost(static_cast<float>(value));
            REQUIRE(playsFiniteAudio(processor));

            float sent{-1.f};
            auto &handler = processor.getParamCoordinator().getParameterUpdateHandler();
            handler.addParameterCallback(param->paramID, "test",
                                         [&sent](float v, bool) { sent = v; });
            handler.updateParameters(true);
            handler.removeParameterCallback(param->paramID, "test");
            REQUIRE((sent >= 0.f && sent <= 1.f));

            requireNormalized(processor);
        }

        param->setValueNotifyingHost(before);
    }
}

TEST_CASE("Out-of-range MPE matrix depths in a saved state are clamped", "[state]")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ObxfAudioProcessor processor;
    processor.prepareToPlay(48000.0, 256);
    processor.pushMatrixRowUpdate(3, {MatrixSource::Strike, MatrixTarget::OscPitch, 0.5f});

    const auto good = stateOf(processor);

    for (const auto value : outOfRange)
    {
        INFO(value);

        auto bad = *good;
        bad.getChildByName("program")
            ->getChildByName("VoiceMatrix")
            ->getChildByAttribute("idx", "3")
            ->setAttribute("depth", value);
        loadState(processor, bad);

        REQUIRE(std::abs(processor.matrixRows.get(3).depth) <= 1.f);
        REQUIRE(playsFiniteAudio(processor));
    }
}

TEST_CASE("Out-of-range pitch bend ranges in a saved state are clamped", "[state]")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    ObxfAudioProcessor processor;

    const auto good = stateOf(processor);
    const auto value = GENERATE(-1000000, 1000000);

    auto bad = *good;
    auto *extra = bad.getChildByName("dawExtraState")->getFirstChildElement();
    extra->setAttribute("lockPitchBend", true);

    for (const auto *name :
         {"mpePitchBendRange", "lockedPitchBendDownRange", "lockedPitchBendUpRange"})
        extra->setAttribute(name, value);

    loadState(processor, bad);

    const auto mpeRange = processor.getMidiHandler().mpePitchBendRange.load();
    REQUIRE(mpeRange == (value < 0 ? 0 : MAX_MPE_BEND_RANGE));
    REQUIRE(processor.lockedPBDownRange == (value < 0 ? 0 : MAX_BEND_RANGE));
    REQUIRE(processor.lockedPBUpRange == (value < 0 ? 0 : MAX_BEND_RANGE));
}
