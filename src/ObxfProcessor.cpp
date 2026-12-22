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

#include "ObxfEditor.h"
#include "ObxfProcessor.h"
#include "Constants.h"
#include "sst/plugininfra/version_information.h"

#if OBLOG_TO_FILE
std::ofstream logHack;
#endif

ObxfAudioProcessor::ObxfAudioProcessor()
#ifndef JucePlugin_PreferredChannelConfigurations
    : AudioProcessor(BusesProperties()
#if !JucePlugin_IsMidiEffect
#if !JucePlugin_IsSynth
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
#endif
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)
#endif
                         ),
      utils(std::make_unique<Utils>()),
      paramCoordinator(std::make_unique<ParameterCoordinator>(*this, *this, *this, synth)),
      paramAlgos(std::make_unique<ParameterAlgos>(*paramCoordinator, *utils)),
      midiHandler(synth, bindings, *paramCoordinator, *this),
      state(std::make_unique<StateManager>(this))
{
    OBLOG(general, "OB-Xf startup, version "
                       << sst::plugininfra::VersionInformation::project_version_and_hash);

    isHostAutomatedChange = true;

    mutateSections.set();

    initializeCallbacks();

    juce::PropertiesFile::Options options;
    options.applicationName = JucePlugin_Name;
    options.storageFormat = juce::PropertiesFile::storeAsXML;
    options.millisecondsBeforeSaving = 2500;

    // load default patch
    auto defaultPatchIdx = resetLastLoadedProgramByName(utils->getDefaultPatch().toStdString());

    if (defaultPatchIdx > -1)
    {
        utils->loadPatch(utils->patchesAsLinearList[defaultPatchIdx]);
    }
}
#endif

ObxfAudioProcessor::~ObxfAudioProcessor() = default;

void ObxfAudioProcessor::prepareToPlay(const double sampleRate, const int /*samplesPerBlock*/)
{
    midiHandler.prepareToPlay();

    auto &ph = paramCoordinator->getParameterUpdateHandler();

    ph.setSuppressGestureToUndo(true);
    ph.updateParameters(true);
    ph.setSuppressGestureToUndo(false);

    synth.setSampleRate(static_cast<float>(sampleRate));
    midiHandler.setSampleRate(sampleRate);
}

void ObxfAudioProcessor::processBlock(juce::AudioBuffer<float> &buffer,
                                      juce::MidiBuffer &midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    paramCoordinator->getParameterUpdateHandler().updateParameters();

    {
        auto *mb = synth.getMotherboard();
        auto &vm = mb->voiceMatrix;
        bool rowsChanged{false};

        while (matrixFifo.hasElement()) [[unlikely]]
        {
            auto update = matrixFifo.pop();

            if (update.index >= 0 && update.index < NUM_MATRIX_ROWS)
            {
                vm.rows[update.index] = update.row;
                rowsChanged = true;
            }
        }

        // matrix results are cached per voice, so an edited row has to be re-evaluated
        if (rowsChanged) [[unlikely]]
        {
            mb->recalculateAllMatrices();
        }
    }

    int samplePos = 0;
    const int numSamples = buffer.getNumSamples();
    float *channelData1 = buffer.getWritePointer(0);
    float *channelData2 = (buffer.getNumChannels() > 1) ? buffer.getWritePointer(1) : channelData1;

    bool gotTransportInfo{false};
    if (const auto *playHead = getPlayHead())
    {
        if (auto position = playHead->getPosition())
        {
            if (position->getBpm() && position->getPpqPosition())
            {
                gotTransportInfo = true;
                auto p = *(position->getPpqPosition());
                auto b = *(position->getBpm());
                bool resetPosition = false;

                if ((!wasPlayingLastFrame && position->getIsPlaying()) || (p < lastPPQPosition))
                {
                    resetPosition = true;
                }

                wasPlayingLastFrame = position->getIsPlaying();
                lastPPQPosition = p;
                synth.setPlayHead(b, p, resetPosition);
            }
        }
    }

    if (!gotTransportInfo)
    {
        bool resetPosition = false;
        if (!wasPlayingLastFrame || syntheticPPQPosition < 0)
        {
            wasPlayingLastFrame = true;
            resetPosition = true;
        }
        auto b = 120.0;
        if (syntheticPPQPosition < 0)
        {
            syntheticPPQPosition = 0;
        }
        else
        {
            syntheticPPQPosition += buffer.getNumSamples() * b / (60 * getSampleRate());
        }
        synth.setPlayHead(b, syntheticPPQPosition, resetPosition);
    }

    auto it = midiMessages.begin();
    bool hasMidiMessage = (it != midiMessages.end());

    synth.getMotherboard()->tuning.updateMTSESPStatus(midiHandler.mpeEnabled.load(),
                                                      dynamicMTSESP.load());

    while (samplePos < numSamples)
    {
        if (hasMidiMessage)
        {
            midiHandler.processMidiPerSample(&it, midiMessages, samplePos);
            hasMidiMessage = (it != midiMessages.end());
        }

        midiHandler.processLags();

        int blockEnd = numSamples;

        if (hasMidiMessage)
        {
            blockEnd = std::clamp((*it).samplePosition, samplePos + 1, numSamples);
        }

        if (midiHandler.hasActiveLags())
        {
            blockEnd = std::min(blockEnd, samplePos + midiHandler.samplesUntilLagStep());
        }

        const auto blockSize = blockEnd - samplePos;

        midiHandler.skipLags(blockSize - 1);
        synth.processBlock(channelData1 + samplePos, channelData2 + samplePos, blockSize);

        samplePos = blockEnd;
    }

    assert(!hasMidiMessage);

    // Consume any events timestamped at or beyond the block end.
    // This should never happen in a well-behaving host!
    while (hasMidiMessage)
    {
        midiHandler.processMidiPerSample(&it, midiMessages, samplePos);
        hasMidiMessage = (it != midiMessages.end());
    }

    if (uiState.editorAttached)
    {
        uiState.lastUpdate += numSamples;
        if (uiState.lastUpdate >= uiState.updateInterval)
        {
            uiState.lastUpdate = 0;
            updateUIState();
        }
    }
}

#ifndef JucePlugin_PreferredChannelConfigurations
bool ObxfAudioProcessor::isBusesLayoutSupported(const BusesLayout &layouts) const
{
#if JucePlugin_IsMidiEffect
    juce::ignoreUnused(layouts);
    return true;
#else
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::mono() &&
        layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;
#if !JucePlugin_IsSynth
    if (layouts.getMainOutputChannelSet() != layouts.getMainInputChannelSet())
        return false;
#endif

    return true;
#endif
}
#endif

//==============================================================================
void ObxfAudioProcessor::releaseResources() {}

const juce::String ObxfAudioProcessor::getName() const { return JucePlugin_Name; }

bool ObxfAudioProcessor::acceptsMidi() const
{
#if JucePlugin_WantsMidiInput
    return true;
#else
    return false;
#endif
}

bool ObxfAudioProcessor::producesMidi() const
{
#if JucePlugin_ProducesMidiOutput
    return true;
#else
    return false;
#endif
}

bool ObxfAudioProcessor::isMidiEffect() const { return false; }
double ObxfAudioProcessor::getTailLengthSeconds() const { return 0.0; }

int ObxfAudioProcessor::getNumPrograms()
{
    // Every other format delivers program change as plain MIDI, but VST3 sends it as a
    // parameter, which JUCE only creates when we claim more than one program
    return wrapperType == wrapperType_VST3 ? numMidiProgramSlots + 1 : 1;
}

// Deliberately tracks received program changes rather than the loaded patch, since JUCE answers
// every host display update by comparing this against the program parameter and pushing a gesture
// when they differ - following the patch would write automation on every browser click
int ObxfAudioProcessor::getCurrentProgram() { return midiProgram; }

void ObxfAudioProcessor::setCurrentProgram(const int index)
{
    if (wrapperType != wrapperType_VST3)
    {
        return;
    }

    auto until = suppressProgramChangeUntil.load();

    if (until != 0)
    {
        suppressProgramChangeUntil.store(0);

        if (juce::Time::currentTimeMillis() < until)
        {
            return;
        }
    }

    if (index < 0 || index > initPatchSlot)
    {
        return;
    }

    midiProgram = index;

    if (index == initPatchSlot)
    {
        utils->initializePatch();
        processActiveProgramChanged();

        return;
    }

    handleMIDIProgramChange(index + midiHandler.getBankSelectOffset());
}

const juce::String ObxfAudioProcessor::getProgramName(const int index)
{
    if (wrapperType != wrapperType_VST3)
    {
        return index == 0 ? juce::String(INIT_PATCH_NAME) : juce::String();
    }

    if (index < 0 || index > initPatchSlot)
    {
        return {};
    }

    if (index == initPatchSlot)
    {
        return INIT_PATCH_NAME;
    }

    return "Program " + juce::String(index);
}

void ObxfAudioProcessor::applyActiveProgramValuesToJUCEParameters()
{
    juce::ScopedValueSetter<bool> svs(isHostAutomatedChange, false);

    auto &ph = paramCoordinator->getParameterUpdateHandler();

    ph.setSuppressGestureToUndo(true);

    const Program &prog = activeProgram;

    for (auto *param : ObxfParams(*this))
    {
        if (param)
        {
            const auto &paramId = param->paramID;
            auto it = prog.values.find(paramId);
            const float value =
                (it != prog.values.end()) ? it->second.load() : param->meta.defaultVal;

            auto v = param->convertTo0to1(param->get());

            if (v != value)
            {
                param->setValueNotifyingHost(value);
            }
        }
    }

    updateHostDisplay(juce::AudioProcessor::ChangeDetails().withNonParameterStateChanged(true));

    ph.setSuppressGestureToUndo(false);
}

void ObxfAudioProcessor::processActiveProgramChanged()
{
    applyActiveProgramValuesToJUCEParameters();
    sendChangeMessageWithUndoSuppressed();
}

void ObxfAudioProcessor::sendChangeMessageWithUndoSuppressed()
{
    auto &ph = paramCoordinator->getParameterUpdateHandler();

    if (juce::MessageManager::existsAndIsCurrentThread())
    {
        // we can trigger the listeners synchronously
        ph.setSuppressGestureToUndo(true);
        sendSynchronousChangeMessage();
        ph.setSuppressGestureToUndo(false);
    }
    else
    {
        // We know the message queue is ordered so this should toggle
        // around the send change message.
        juce::MessageManager::callAsync([&ph]() { ph.setSuppressGestureToUndo(true); });
        sendChangeMessage();
        juce::MessageManager::callAsync([&ph]() { ph.setSuppressGestureToUndo(false); });
    }
}

#ifndef OBXF_HEADLESS
bool ObxfAudioProcessor::hasEditor() const { return true; }

juce::AudioProcessorEditor *ObxfAudioProcessor::createEditor()
{
    return new ObxfAudioProcessorEditor(*this);
}
#endif

void ObxfAudioProcessor::setEngineParameterValue(const juce::String &paramId, float newValue,
                                                 bool notifyToHost)
{
    paramCoordinator->setEngineParameterValue(synth, paramId, newValue, notifyToHost);
}

void ObxfAudioProcessor::handleMIDIProgramChange(const int programNumber)
{
    if (utils->firstMidiProgram > -1 && programNumber > -1 &&
        programNumber < utils->numMidiPrograms)
    {
        utils->loadPatch(utils->patchesAsLinearList[utils->firstMidiProgram + programNumber]);
        processActiveProgramChanged();
    }
}

void ObxfAudioProcessor::getStateInformation(juce::MemoryBlock &destData)
{
    midiHandler.snapLags();
    state->collectDAWExtraStateFromInstance();
    state->getPluginStateInformation(destData);
}

void ObxfAudioProcessor::setStateInformation(const void *data, const int sizeInBytes)
{
    suppressProgramChangeUntil.store(juce::Time::currentTimeMillis() + programChangeSuppressionMs);

    auto &ph = paramCoordinator->getParameterUpdateHandler();

    ph.setSuppressGestureToUndo(true);
    state->setPluginStateInformation(data, sizeInBytes);
    state->applyDAWExtraStateToInstance();
    ph.setSuppressGestureToUndo(false);

    auto pn = activeProgram.getName();

    if (pn.isEmpty())
    {
        pn = INIT_PATCH_NAME;
    }

    resetLastLoadedProgramByName(pn.toStdString());
}

int ObxfAudioProcessor::resetLastLoadedProgramByName(const std::string &nm,
                                                     const bool searchOnlyUser)
{
    OBLOG(patches, "Traversing patch list to find '" << nm << "'");

    for (auto i = 0U; i < utils->patchesAsLinearList.size(); ++i)
    {
        if (utils->patchesAsLinearList[i]->displayName.toStdString() == nm &&
            (!searchOnlyUser || (searchOnlyUser && utils->patchesAsLinearList[i]->locationType ==
                                                       Utils::LocationType::USER)))
        {
            resetLastLoadedProgramTo(i);
            return i;
        }
    }

    // the old index may now point past the end of a rescanned list
    resetLastLoadedProgramTo(-1);
    return -1;
}

void ObxfAudioProcessor::resetLastLoadedProgramTo(int idx)
{
    lastLoadedProgram = idx;
    if (idx >= 0 && idx < (int)utils->patchesAsLinearList.size())
        lastLoadedPatchNode = utils->patchesAsLinearList[idx];
    else
        lastLoadedPatchNode.reset();
}

#if HAS_CLAP_JUCE_EXTENSIONS
bool ObxfAudioProcessor::presetLoadFromLocation(uint32_t location_kind, const char *location,
                                                const char *load_key) noexcept
{
    if (location_kind != CLAP_PRESET_DISCOVERY_LOCATION_FILE || !location)
    {
        reportPresetLoadError(location_kind, location, load_key, 0,
                              "only file locations are supported");
        return false;
    }

    const auto file = juce::File(juce::String::fromUTF8(location));

    for (const auto &node : utils->patchesAsLinearList)
    {
        if (node->file == file)
        {
            if (utils->loadPatch(node))
                return true;

            reportPresetLoadError(location_kind, location, load_key, 0, "unable to load patch");
            return false;
        }
    }

    // not in the patch tree, say a file the host found elsewhere
    if (!utils->loadPatch(file))
    {
        reportPresetLoadError(location_kind, location, load_key, 0, "unable to load patch");
        return false;
    }

    resetLastLoadedProgramByName(activeProgram.getName().toStdString());
    return true;
}

namespace
{
struct RemoteControlsPage
{
    uint32_t id;
    const char *section;
    const char *name;
    // empty ids leave the slot blank
    std::array<std::string, CLAP_REMOTE_CONTROLS_COUNT> params;
};

// ids are stored by hosts, so keep them stable when adding pages
// clang-format off
const std::vector<RemoteControlsPage> remoteControlsPages{
    {1,
     "Main",
     "Performance",
     {ID::FilterCutoff, ID::FilterResonance, ID::FilterEnvAmount,     ID::Volume,
      ID::AmpEnvAttack,   ID::AmpEnvRelease,         ID::Osc2Vol, ID::Osc2Detune}},
    {2,
     "Oscillators",
     "Pitch",
     {ID::Osc1Pitch,   ID::Osc2Pitch,       ID::Osc2Detune, ID::Osc2Keytrack,
        ID::OscSync, ID::OscCrossmod, ID::EnvToPitchAmount,   ID::Portamento}},
    {3,
     "Oscillators",
     "Shape",
     {ID::Osc1SawWave, ID::Osc1PulseWave,        ID::OscPW, ID::EnvToPWAmount,
      ID::Osc2SawWave, ID::Osc2PulseWave, ID::Osc2PWOffset, ID::OscBrightness}},
    {4,
     "Oscillators",
     "Shape Mod",
     {ID::EnvToPitchAmount, ID::EnvToPitchBothOscs, ID::EnvToPitchInvert, "",
         ID::EnvToPWAmount,    ID::EnvToPWBothOscs,    ID::EnvToPWInvert, ""}},
    {5,
     "Mixer",
     "Mixer",
     {ID::Osc1Vol, ID::Osc2Vol, ID::RingModVol,   ID::NoiseVol,
               "",          "",             "", ID::NoiseColor}},
    {6,
     "Filter",
     "Filter",
     {   ID::FilterCutoff, ID::FilterResonance,  ID::FilterEnvAmount,   ID::FilterKeyTrack,
      ID::FilterEnvAttack,  ID::FilterEnvDecay, ID::FilterEnvSustain, ID::FilterEnvRelease,}},
    {7,
     "Filter",
     "Modes",
     {     ID::FilterMode, ID::Filter2PoleBPBlend,   ID::Filter2PolePush, "",
      ID::Filter4PoleMode, ID::Filter4PoleXpander, ID::FilterXpanderMode, ""}},
    {8,
     "Envelopes",
     "Filter Env",
     {     ID::FilterEnvAttack, ID::FilterEnvDecay, ID::FilterEnvSustain, ID::FilterEnvRelease,
      ID::FilterEnvAttackCurve, ID::VelToFilterEnv,  ID::FilterEnvInvert,                   ""}},
    {9,
     "Envelopes",
     "Amp Env",
     {     ID::AmpEnvAttack, ID::AmpEnvDecay, ID::AmpEnvSustain, ID::AmpEnvRelease,
      ID::AmpEnvAttackCurve, ID::VelToAmpEnv,                "",                ""}},
    {10,
     "Modulation",
     "LFO 1",
     { ID::LFO1Rate, ID::LFO1TempoSync, ID::LFO1ModAmount1, ID::LFO1ModAmount2,
      ID::LFO1Wave1,     ID::LFO1Wave2,      ID::LFO1Wave3,         ID::LFO1PW}},
    {11,
     "Modulation",
     "Targets 1",
     {ID::LFO1ModAmount1, ID::LFO1ToOsc1Pitch, ID::LFO1ToOsc2Pitch, ID::LFO1ToFilterCutoff,
      ID::LFO1ModAmount2,    ID::LFO1ToOsc1PW,    ID::LFO1ToOsc2PW,       ID::LFO1ToVolume}},
    {12,
     "Modulation",
     "LFO 2",
     { ID::LFO2Rate, ID::LFO2TempoSync, ID::LFO2ModAmount1, ID::LFO2ModAmount2,
      ID::LFO2Wave1,     ID::LFO2Wave2,      ID::LFO2Wave3,         ID::LFO2PW}},
    {13,
     "Modulation",
     "Targets 2",
     {ID::LFO2ModAmount1, ID::LFO2ToOsc1Pitch, ID::LFO2ToOsc2Pitch, ID::LFO2ToFilterCutoff,
      ID::LFO2ModAmount2,    ID::LFO2ToOsc1PW,    ID::LFO2ToOsc2PW,       ID::LFO2ToVolume}},
    {14,
     "Voice",
     "Variation",
     {ID::PortamentoSlop,  ID::FilterSlop, ID::EnvelopeSlop, ID::LevelSlop,
        ID::UnisonVoices, ID::VibratoRate,  ID::VibratoWave,            ""}},
    {15,
     "Voices",
     "Pans",
     {ID::PanVoice1, ID::PanVoice2, ID::PanVoice3, ID::PanVoice4,
      ID::PanVoice5, ID::PanVoice6, ID::PanVoice7, ID::PanVoice8}},
    {16,
     "Main",
     "Global",
     { ID::Polyphony,       ID::Unison,  ID::UnisonDetune,  ID::UnisonVoices,
      ID::Portamento, ID::NotePriority, ID::EnvLegatoMode, ID::VoiceReassign}},
    {17,
     "Main",
     "Master / Control",
     {     ID::Volume,     ID::Transpose,         ID::Tune, ID::HQMode,
      ID::BendUpRange, ID::BendDownRange, ID::BendOsc2Only,         ""}},
};
// clang-format on
} // namespace

uint32_t ObxfAudioProcessor::remoteControlsPageCount() noexcept
{
    return static_cast<uint32_t>(remoteControlsPages.size());
}

bool ObxfAudioProcessor::remoteControlsPageFill(
    uint32_t pageIndex, juce::String &sectionName, uint32_t &pageID, juce::String &pageName,
    std::array<juce::AudioProcessorParameter *, CLAP_REMOTE_CONTROLS_COUNT> &params) noexcept
{
    if (pageIndex >= remoteControlsPages.size())
        return false;

    const auto &page = remoteControlsPages[pageIndex];
    const auto &ph = paramCoordinator->getParameterUpdateHandler();

    sectionName = page.section;
    pageID = page.id;
    pageName = page.name;

    for (size_t i = 0; i < CLAP_REMOTE_CONTROLS_COUNT; ++i)
        params[i] = page.params[i].empty() ? nullptr : ph.getParameter(page.params[i]);

    return true;
}
#endif

void ObxfAudioProcessor::initializeLockCallbacks()
{
    auto &ph = paramCoordinator->getParameterUpdateHandler();

    ph.addParameterCallback(ID::HQMode, "LOCK", [this](float value, bool) {
        if (lockHighQuality.load())
        {
            lockedHQ = (value >= 0.5f);
        }
    });

    ph.addParameterCallback(ID::BendUpRange, "LOCK", [this, &ph](float value, bool) {
        if (lockPitchBend.load())
        {
            auto *param = ph.getParameter(ID::BendUpRange);
            if (param)
                lockedPBUpRange = static_cast<int>(param->convertFrom0to1(value));
        }
    });

    ph.addParameterCallback(ID::BendDownRange, "LOCK", [this, &ph](float value, bool) {
        if (lockPitchBend.load())
        {
            auto *param = ph.getParameter(ID::BendDownRange);
            if (param)
                lockedPBDownRange = static_cast<int>(param->convertFrom0to1(value));
        }
    });
}

void ObxfAudioProcessor::initializeMidiCallbacks()
{
    midiHandler.handleMIDIProgramChangeCallback = [this](const int programNumber) {
        handleMIDIProgramChange(programNumber);
    };
    midiHandler.onMidiMessageCallback = [](const juce::MidiMessage &) {

    };
}

void ObxfAudioProcessor::initializeUtilsCallbacks()
{
    utils->hostUpdateCallback = [this](int idx) {
        resetLastLoadedProgramTo(idx);
        if (idx < (int)utils->lastFactoryPatch)
        {
            currentDawProgram = idx + 1;
            OBLOG(patches, "set currentDawProgram to " << currentDawProgram);
            updateHostDisplay(
                juce::AudioProcessor::ChangeDetails().withNonParameterStateChanged(true));
        }
    };

    utils->loadMemoryBlockCallback = [this](juce::MemoryBlock &mb) {
        return state->loadFromMemoryBlock(mb);
    };

    utils->loadMemoryBlockOntoProgramCallback = [this](juce::MemoryBlock &mb, Program &program) {
        return state->loadFromMemoryBlockOntoProgram(mb, program);
    };

    utils->getProgramStateInformation = [this](juce::MemoryBlock &mb) {
        midiHandler.snapLags();
        state->getProgramStateInformation(mb);
    };

    utils->copyTruncatedProgramNameToFXPBuffer = [this](char *buffer, const int maxSize) {
        activeProgram.getName().copyToUTF8(buffer, maxSize);
    };

    utils->resetPatchToDefault = [this]() {
        activeProgram.setToDefaultPatch();
        // we send here since with other patch loads we send
        // inside setStateInformation
        sendChangeMessage();
    };
}

void ObxfAudioProcessor::initializeCallbacks()
{
    initializeLockCallbacks();
    initializeMidiCallbacks();
    initializeUtilsCallbacks();
}

void ObxfAudioProcessor::mutatePatch()
{
    // edits still queued for the audio thread aren't in the active program yet
    for (auto *param : ObxfParams(*this))
    {
        activeProgram.setValueById(param->paramID, param->convertTo0to1(param->get()));
    }

    std::vector<std::pair<juce::String, float>> before;
    before.reserve(activeProgram.values.size());

    for (auto &p : activeProgram.values)
    {
        before.emplace_back(p.first, p.second.load());
    }

    if (!paramAlgos->mutate(activeProgram, mutateSections))
        return;

    paramCoordinator->getParameterUpdateHandler().recordUndoableAction([this, before] {
        for (auto &[id, val] : before)
            activeProgram.setValueById(id, val);

        processActiveProgramChanged();
        sendChangeMessage();
    });

    processActiveProgramChanged();
    sendChangeMessage();
}

void ObxfAudioProcessor::randomizePatch()
{
    auto &ph = paramCoordinator->getParameterUpdateHandler();
    std::vector<juce::RangedAudioParameter *> params;
    params.reserve(ParameterList.size());

    for (const auto &info : ParameterList)
    {
        if (auto *p = ph.getParameter(info.ID))
            params.push_back(p);
    }

    ph.recordUndoableParameterValues(params);
    ph.setSuppressGestureToUndo(true);
    paramAlgos->randomize();
    ph.setSuppressGestureToUndo(false);

    sendChangeMessage();
}

void ObxfAudioProcessor::panSetter(PanAlgos alg)
{
    auto &ph = paramCoordinator->getParameterUpdateHandler();

    ph.recordUndoableParameterValues(paramAlgos->getPanParams());
    ph.setSuppressGestureToUndo(true);
    paramAlgos->voicePanSetter(alg);
    ph.setSuppressGestureToUndo(false);

    sendChangeMessage();
}

void ObxfAudioProcessor::updateUIState()
{
    for (int i = 0; i < MAX_VOICES; ++i)
    {
        uiState.voiceStatusValue[i] = synth.getVoiceAmpEnvStatus(i);
    }
}

void ObxfAudioProcessor::setMpeEnabled(bool enabled)
{
    midiHandler.mpeEnabled.store(enabled);
    synth.getMotherboard()->mpeEnabled = enabled;

    // reset MPE pitch and timbre when disabling MPE
    // else this would only reset on note release, which is uncool
    if (!enabled)
    {
        synth.processMPEPitch(-1, 0.f);
        synth.processMPETimbre(-1, 0.f);
    }

    sendChangeMessage();
}

void ObxfAudioProcessor::setMpePitchBendRange(int range)
{
    midiHandler.mpePitchBendRange.store(range);
    synth.getMotherboard()->mpePitchBendRange = range;

    sendChangeMessage();
}

void ObxfAudioProcessor::setGlobalPitchBendRange(int range)
{
    const float value = static_cast<float>(std::clamp(range, 0, MAX_BEND_RANGE)) / MAX_BEND_RANGE;
    auto &ph = paramCoordinator->getParameterUpdateHandler();

    // RPN comes from MIDI, so like learned CCs it shouldn't land on the undo stack.
    // The LOCK callbacks keep lockedPB*Range in step if the pitch bend lock is on.
    ph.setSuppressGestureToUndo(true);

    for (const auto &id : {ID::BendUpRange, ID::BendDownRange})
    {
        if (auto *param = ph.getParameter(id))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost(value);
            param->endChangeGesture();
        }
    }

    ph.setSuppressGestureToUndo(false);

    sendChangeMessage();
}

void ObxfAudioProcessor::pushMatrixRowUpdate(int idx, const MatrixRow &row)
{
    matrixFifo.push(idx, row);
}

//==============================================================================

juce::AudioProcessor *JUCE_CALLTYPE createPluginFilter() { return new ObxfAudioProcessor(); }
