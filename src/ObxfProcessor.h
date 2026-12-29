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

#ifndef OBXF_SRC_PLUGINPROCESSOR_H
#define OBXF_SRC_PLUGINPROCESSOR_H

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include <random>

#include "engine/SynthEngine.h"
#include "engine/MidiMap.h"
#include "Constants.h"
#include "ParameterCoordinator.h"
#include "ParameterAlgos.h"
#include "MidiHandler.h"
#include "Utils.h"
#include "StateManager.h"

#include "configuration.h"

#if HAS_CLAP_JUCE_EXTENSIONS
#include "clap-juce-extensions/clap-juce-extensions.h"
#endif

class ObxfAudioProcessor final
    : public juce::AudioProcessor,
#if HAS_CLAP_JUCE_EXTENSIONS
      public clap_juce_extensions::clap_juce_audio_processor_capabilities,
#endif
      public IParameterState,
      public IProgramState
{
  public:
    ObxfAudioProcessor();

    ~ObxfAudioProcessor() override;

    //==============================================================================
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;

    void releaseResources() override;

    void processBlock(juce::AudioBuffer<float> &, juce::MidiBuffer &) override;

    juce::AudioProcessorEditor *createEditor() override;

    bool hasEditor() const override;

    const juce::String getName() const override;

    bool acceptsMidi() const override;

    bool producesMidi() const override;

    bool isMidiEffect() const override;

    bool supportsMPE() const override { return true; }

    double getTailLengthSeconds() const override;

    // This is the DAW program API
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String &newName) override {};
    int currentDawProgram{0}; // doesn't change for non-factory
    int lastLoadedProgram{0}; // always the index of last utils fxp loaded
    Utils::PatchTreeNode::weakptr_t lastLoadedPatchNode;

    static constexpr int numMidiProgramSlots{128};
    // JUCE drops any program change whose index equals getCurrentProgram(), so "nothing received
    // yet" has to be an index no program change can ever carry, which means one past the 128 a
    // MIDI program change can address. Loading the Init patch gives that slot something to do
    static constexpr int initPatchSlot{numMidiProgramSlots};
    int midiProgram{initPatchSlot};

    // Cubendo calls setCurrentProgram() after setStateInformation(), which clobbers the restored
    // state, so we ignore program changes within this time window after setStateInformation()
    static constexpr int64_t programChangeSuppressionMs{200};
    std::atomic<int64_t> suppressProgramChangeUntil{0};

    void resetLastLoadedProgramTo(int idx);
    int resetLastLoadedProgramByName(const std::string &nm, const bool searchOnlyUser = false);

#if HAS_CLAP_JUCE_EXTENSIONS
    bool supportsPresetLoad() const noexcept override { return true; }
    bool presetLoadFromLocation(uint32_t location_kind, const char *location,
                                const char *load_key) noexcept override;

    bool supportsRemoteControls() const noexcept override { return true; }
    uint32_t remoteControlsPageCount() noexcept override;
    bool remoteControlsPageFill(uint32_t pageIndex, juce::String &sectionName, uint32_t &pageID,
                                juce::String &pageName,
                                std::array<juce::AudioProcessorParameter *,
                                           CLAP_REMOTE_CONTROLS_COUNT> &params) noexcept override;
#endif

    //==============================================================================

#ifndef JucePlugin_PreferredChannelConfigurations
    bool isBusesLayoutSupported(const BusesLayout &layouts) const override;
#endif

    //==============================================================================
    void getStateInformation(juce::MemoryBlock &destData) override;

    void setStateInformation(const void *data, int sizeInBytes) override;

    void loadProgram(const Program &program);
    void handleMIDIProgramChange(int programNumber);

    MidiMap &getMidiMap() { return bindings; }

    bool getMidiLearnParameterSelected() const override
    {
        return midiHandler.getMidiControlledParamSet();
    }
    void setLastUsedParameter(const juce::String &paramId) override
    {
        midiHandler.setLastUsedParameter(paramId);
    }

    int getLastUsedParameter() const override { return midiHandler.getLastUsedParameter(); }

    bool getIsHostAutomatedChange() const override { return isHostAutomatedChange; }

    void updateProgramValue(const juce::String &paramId, float value) override
    {
        OBLOG(paramSet,
              "Call to updateProgramValue with " << OBD(paramId) << OBD(value) << " - why?");
        activeProgram.values[paramId] = value;
    }

    juce::String getCurrentMidiPath() const { return midiHandler.getCurrentMidiPath(); }

    void setEngineParameterValue(const juce::String &paramId, float newValue,
                                 bool notifyToHost = false);

    Utils &getUtils() const { return *utils; }

    ParameterCoordinator &getParamCoordinator() const { return *paramCoordinator; }

    int getCurrentPatchGroup() { return 0; }

    void mutatePatch();
    void randomizePatch();
    void panSetter(PanAlgos alg);

    MutateMask mutateSections;

    float lastImpliedScaleFactor{1.f};

    uint8_t selectedLFOIndex{0};
    uint8_t selectedMPEDimension{0};
    bool selectedMPEPanel{false};
    bool selectedMTSESPPanel{false};

    std::atomic<bool> dynamicMTSESP{false};

    std::atomic<bool> lockPitchBend{false};
    std::atomic<bool> lockHighQuality{false};

    int lockedPBUpRange{2};
    int lockedPBDownRange{2};

    bool lockedHQ{false};

    // Leaves the active program's name and other metadata alone
    void applyProgramValues(const Program &program);

    struct ObxfParams
    {
        const juce::Array<juce::AudioProcessorParameter *> &par;

        ObxfParams(const juce::Array<juce::AudioProcessorParameter *> &p) : par(p) {}
        ObxfParams(const ObxfAudioProcessor &other) : par(other.getParameters()) {}

        struct iterator
        {
            ObxfParams &op;
            int pos{0};
            bool end{false};

            iterator(ObxfParams &p, size_t pp) : op(p), pos(pp) {}
            iterator(ObxfParams &p) : op(p), end(true) {}

            bool operator==(const iterator &other) const
            {
                if (end && end == other.end)
                    return true;
                if (!end && !other.end && pos == other.pos)
                    return true;
                return false;
            }

            bool operator!=(const iterator &other) const { return !(*this == other); }

            void operator++()
            {
                pos++;
                if (pos >= op.par.size())
                    end = true;
            }

            ObxfParameterFloat *operator*()
            {
                if (end || pos >= op.par.size())
                    return nullptr;
                return static_cast<ObxfParameterFloat *>(op.par[pos]);
            }
        };

        iterator begin() { return iterator(*this, 0); }
        iterator end() { return iterator(*this); }
    };

    struct SharedUIState
    {
        // Editor write Audio read
        std::atomic<bool> editorAttached;

        // Audio write editor read
        std::array<std::atomic<float>, MAX_VOICES> voiceStatusValue;

        // AUdio only
        int32_t lastUpdate{0};

        // 48k at 60hz is 800 samples
        static constexpr int32_t updateInterval{500};
    } uiState;

    void updateUIState();

    MidiHandler &getMidiHandler() { return midiHandler; }

    SynthEngine &getSynth() { return synth; }
    const SynthEngine &getSynth() const { return synth; }

    void setMpeEnabled(bool enabled);
    void setMpePitchBendRange(int range);

    void setGlobalPitchBendRange(int range);

    void pushMatrixRowUpdate(int idx, const MatrixRow &row);

    // For whoever runs the engine, usually processBlock
    void applyMatrixChanges();

    SharedMatrixRows matrixRows;

    std::unique_ptr<Utils> utils;

    const Program &getActiveProgram() const { return activeProgram; }
    Program &getActiveProgram() { return activeProgram; }

    StateManager &getStateManager() { return *state; };

  private:
    void sendChangeMessageWithUndoSuppressed();

    bool isHostAutomatedChange{true};
    SynthEngine synth;
    MidiMap bindings;

    Program activeProgram;

    std::unique_ptr<ParameterCoordinator> paramCoordinator;
    std::unique_ptr<ParameterAlgos> paramAlgos;
    MidiHandler midiHandler;

    std::unique_ptr<StateManager> state;

    bool wasPlayingLastFrame{false};
    double lastPPQPosition{-1};
    double syntheticPPQPosition{-1};

    void initializeCallbacks();

    void initializeLockCallbacks();
    void initializeMidiCallbacks();
    void initializeUtilsCallbacks();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ObxfAudioProcessor)
};

#endif // OBXF_SRC_PLUGINPROCESSOR_H
