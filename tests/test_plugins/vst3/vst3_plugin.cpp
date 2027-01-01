// SPDX-License-Identifier: AGPL-3.0-or-later

// The VST3 build of a test plugin (TEST-5). One source file, compiled once per
// plugin with EVENFLOW_TEST_PLUGIN_KIND set to a Kind. It records what it
// receives with the recorder log (common/recorder_log.hpp), including every point
// of every parameter change queue with its sample offset. Written against the
// VST3 SDK (AudioEffect and EditController), not JUCE.
//
// VST3 has no modulation event, so a VST3 plugin records no param_mod lines. Its
// audio follows notes and parameters at the start of the block they arrive in;
// the log keeps the exact offsets.

#include "common/plugin_core.hpp"
#include "common/test_editor.hpp"

#include <base/source/fstreamer.h>
#include <pluginterfaces/base/ibstream.h>
#include <pluginterfaces/gui/iplugview.h>
#include <pluginterfaces/vst/ivstaudioprocessor.h>
#include <pluginterfaces/vst/ivstevents.h>
#include <pluginterfaces/vst/ivstmidicontrollers.h>
#include <pluginterfaces/vst/ivstnoteexpression.h>
#include <pluginterfaces/vst/ivstphysicalui.h>
#include <pluginterfaces/vst/ivstparameterchanges.h>
#include <pluginterfaces/vst/vsttypes.h>
#include <public.sdk/source/main/pluginfactory.h>
#include <public.sdk/source/vst/vstaudioeffect.h>
#include <public.sdk/source/vst/vsteditcontroller.h>
#include <public.sdk/source/vst/vstparameters.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <span>
#include <utility>

#ifdef __linux__
#include <unistd.h>
#endif

#ifndef EVENFLOW_TEST_PLUGIN_KIND
#error "EVENFLOW_TEST_PLUGIN_KIND must be a Kind enumerator, e.g. Kind::crash"
#endif

namespace evenflow::test_plugins {
namespace {

namespace vst = Steinberg::Vst;
using Steinberg::int32;
using Steinberg::tresult;

constexpr Kind plugin_kind = EVENFLOW_TEST_PLUGIN_KIND;
constexpr PluginSpec plugin_spec = spec_for(plugin_kind);

Steinberg::FUID uid_from(const std::array<std::uint32_t, 4>& words)
{
    return Steinberg::FUID(words[0], words[1], words[2], words[3]);
}

// ASCII to the SDK's UTF-16 strings.
std::array<vst::TChar, 64> to_tchars(std::string_view text)
{
    std::array<vst::TChar, 64> result{};
    for (std::size_t i = 0; i < text.size() && i + 1 < result.size(); ++i) {
        result[i] = static_cast<vst::TChar>(text[i]);
    }
    return result;
}

// Parameter state, saved as one double per slot, plain values.
bool read_values(Steinberg::IBStream* stream, std::array<double, param_slots>& values)
{
    if (stream == nullptr) {
        return false;
    }
    Steinberg::IBStreamer reader(stream, kLittleEndian);
    for (double& value : values) {
        if (!reader.readDouble(value)) {
            return false;
        }
    }
    return true;
}

class Processor : public vst::AudioEffect
{
public:
    Processor() : core_(plugin_kind, "vst3")
    {
        setControllerClass(uid_from(plugin_spec.vst3_controller_id));
    }

    static Steinberg::FUnknown* create(void*)
    {
        return static_cast<vst::IAudioProcessor*>(new Processor);
    }

    tresult PLUGIN_API initialize(Steinberg::FUnknown* context) SMTG_OVERRIDE
    {
        const tresult result = AudioEffect::initialize(context);
        if (result != Steinberg::kResultOk) {
            return result;
        }
        if (plugin_spec.takes_audio_input) {
            addAudioInput(STR16("Stereo In"), vst::SpeakerArr::kStereo);
        }
        if (plugin_spec.takes_sidechain) {
            addAudioInput(STR16("Sidechain"), vst::SpeakerArr::kStereo, vst::kAux, 0);
        }
        addAudioOutput(STR16("Stereo Out"), vst::SpeakerArr::kStereo);
        for (const OutputSpec& output : plugin_spec.further_outputs) {
            const std::u16string name(output.name.begin(), output.name.end());
            addAudioOutput(name.c_str(),
                           output.channels == 1 ? vst::SpeakerArr::kMono : vst::SpeakerArr::kStereo,
                           vst::kAux);
        }
        addEventInput(STR16("Notes In"), 1);
        return Steinberg::kResultOk;
    }

    tresult PLUGIN_API canProcessSampleSize(int32 symbolicSampleSize) SMTG_OVERRIDE
    {
        return symbolicSampleSize == vst::kSample32 ? Steinberg::kResultTrue
                                                    : Steinberg::kResultFalse;
    }

    tresult PLUGIN_API setupProcessing(vst::ProcessSetup& setup) SMTG_OVERRIDE
    {
        sample_rate_ = setup.sampleRate;
        max_frames_ = static_cast<std::uint32_t>(std::max(setup.maxSamplesPerBlock, 0));
        if (setup.processMode == vst::kOffline) {
            core_.log().event("offline", {});
        }
        return AudioEffect::setupProcessing(setup);
    }

    tresult PLUGIN_API setActive(Steinberg::TBool state) SMTG_OVERRIDE
    {
        if (state != 0) {
            core_.activate(sample_rate_, max_frames_);
            if (plugin_spec.takes_sidechain) {
                core_.log().event("sidechain", {{"on", std::int64_t{listens() ? 1 : 0}}});
            }
        } else if (active_) {
            core_.deactivate();
        }
        active_ = state != 0;
        stopped_ = false;
        return AudioEffect::setActive(state);
    }

    tresult PLUGIN_API setProcessing(Steinberg::TBool state) SMTG_OVERRIDE
    {
        if (state != 0 && stopped_) {
            core_.reset();
        }
        stopped_ = state == 0;
        return Steinberg::kResultOk;
    }

    Steinberg::uint32 PLUGIN_API getLatencySamples() SMTG_OVERRIDE { return core_.latency(); }

    tresult PLUGIN_API process(vst::ProcessData& data) SMTG_OVERRIDE
    {
        core_.log().begin_block(static_cast<std::uint32_t>(std::max(data.numSamples, 0)));
        if (data.processContext != nullptr) {
            record(*data.processContext);
        }
        handle_parameters(data.inputParameterChanges);
        handle_events(data.inputEvents);
        render(data);
        core_.log().end_block();
        return Steinberg::kResultOk;
    }

    tresult PLUGIN_API setState(Steinberg::IBStream* state) SMTG_OVERRIDE
    {
        std::array<double, param_slots> values{};
        if (!read_values(state, values)) {
            return Steinberg::kResultFalse;
        }
        core_.set_values(values);
        return Steinberg::kResultOk;
    }

    tresult PLUGIN_API getState(Steinberg::IBStream* state) SMTG_OVERRIDE
    {
        Steinberg::IBStreamer writer(state, kLittleEndian);
        for (const double value : core_.values()) {
            if (!writer.writeDouble(value)) {
                return Steinberg::kResultFalse;
            }
        }
        return Steinberg::kResultOk;
    }

private:
    void record(const vst::ProcessContext& told)
    {
        if (!core_.log().wants_transport()) {
            return;
        }
        const auto is = [&](std::uint32_t flag) {
            return static_cast<std::int64_t>((told.state & flag) != 0 ? 1 : 0);
        };
        core_.log().event("transport",
                          {{"offset", std::int64_t{0}},
                           {"playing", is(vst::ProcessContext::kPlaying)},
                           {"tempo", told.tempo},
                           {"beats", told.projectTimeMusic},
                           {"seconds", static_cast<double>(told.projectTimeSamples)
                                           / told.sampleRate},
                           {"bar_start", told.barPositionMusic},
                           {"numerator", static_cast<std::int64_t>(told.timeSigNumerator)},
                           {"denominator", static_cast<std::int64_t>(told.timeSigDenominator)},
                           {"loops", is(vst::ProcessContext::kCycleActive)},
                           {"loop_start", told.cycleStartMusic},
                           {"loop_end", told.cycleEndMusic}});
    }

    void handle_parameters(vst::IParameterChanges* changes)
    {
        if (changes == nullptr) {
            return;
        }
        for (int32 q = 0; q < changes->getParameterCount(); ++q) {
            vst::IParamValueQueue* queue = changes->getParameterData(q);
            if (queue == nullptr) {
                continue;
            }
            const vst::ParamID id = queue->getParameterId();
            for (int32 p = 0; p < queue->getPointCount(); ++p) {
                int32 offset = 0;
                vst::ParamValue value = 0.0;
                if (queue->getPoint(p, offset, value) != Steinberg::kResultTrue) {
                    continue;
                }
                core_.log().event("param_value", {{"offset", std::int64_t{offset}},
                                                  {"param", std::int64_t{id}},
                                                  {"port", std::int64_t{-1}},
                                                  {"channel", std::int64_t{-1}},
                                                  {"key", std::int64_t{-1}},
                                                  {"note_id", std::int64_t{-1}},
                                                  {"value", value}});
                if (id < param_slots) {
                    core_.set_value(id, plain_from_normalized(param_spec(id), value));
                    core_.crash_if_commanded_by_param(id);
                }
            }
        }
    }

    void handle_events(vst::IEventList* events)
    {
        if (events == nullptr) {
            return;
        }
        RecorderLog& log = core_.log();
        for (int32 i = 0; i < events->getEventCount(); ++i) {
            vst::Event event{};
            if (events->getEvent(i, event) != Steinberg::kResultOk) {
                continue;
            }
            const std::int64_t offset = event.sampleOffset;
            const std::int64_t port = event.busIndex;
            switch (event.type) {
            case vst::Event::kNoteOnEvent: {
                const auto& note = event.noteOn;
                log.event("note_on", {{"offset", offset},
                                      {"note_id", std::int64_t{note.noteId}},
                                      {"port", port},
                                      {"channel", std::int64_t{note.channel}},
                                      {"key", std::int64_t{note.pitch}},
                                      {"velocity", static_cast<double>(note.velocity)}});
                if (note.tuning != 0.0f) {
                    log.event("note_tuning", {{"offset", offset},
                                              {"note_id", std::int64_t{note.noteId}},
                                              {"cents", static_cast<double>(note.tuning)}});
                }
                core_.note_on(note.pitch, static_cast<double>(note.velocity));
                core_.crash_if_commanded_by_note(note.pitch);
                break;
            }
            case vst::Event::kNoteOffEvent: {
                const auto& note = event.noteOff;
                log.event("note_off", {{"offset", offset},
                                       {"note_id", std::int64_t{note.noteId}},
                                       {"port", port},
                                       {"channel", std::int64_t{note.channel}},
                                       {"key", std::int64_t{note.pitch}},
                                       {"velocity", static_cast<double>(note.velocity)}});
                core_.note_off(note.pitch);
                break;
            }
            case vst::Event::kNoteExpressionValueEvent: {
                const auto& expression = event.noteExpressionValue;
                log.event("note_expr", {{"offset", offset},
                                        {"note_id", std::int64_t{expression.noteId}},
                                        {"port", port},
                                        {"channel", std::int64_t{-1}},
                                        {"key", std::int64_t{-1}},
                                        {"expr", std::int64_t{expression.typeId}},
                                        {"value", expression.value}});
                break;
            }
            case vst::Event::kPolyPressureEvent: {
                const auto& pressure = event.polyPressure;
                log.event("poly_pressure", {{"offset", offset},
                                            {"note_id", std::int64_t{pressure.noteId}},
                                            {"port", port},
                                            {"channel", std::int64_t{pressure.channel}},
                                            {"key", std::int64_t{pressure.pitch}},
                                            {"value", static_cast<double>(pressure.pressure)}});
                break;
            }
            default:
                break;
            }
        }
    }

    void render(vst::ProcessData& data)
    {
        if (data.numOutputs < 1 || data.outputs[0].numChannels < 2 || data.numSamples <= 0) {
            return;
        }
        float** out = data.outputs[0].channelBuffers32;
        const auto frames = static_cast<std::uint32_t>(data.numSamples);
        if (plugin_spec.takes_audio_input) {
            if (data.numInputs < 1 || data.inputs[0].numChannels < 2) {
                return;
            }
            float** in = data.inputs[0].channelBuffers32;
            // As plugins do, it listens only to a bus that the host switched on.
            float** side =
                listens() && data.numInputs > 1 ? data.inputs[1].channelBuffers32 : nullptr;
            for (std::size_t channel = 0; channel < 2; ++channel) {
                core_.render_effect(channel, in[channel], out[channel], frames,
                                    side != nullptr ? side[channel] : nullptr);
            }
        } else {
            std::fill_n(out[0], frames, 0.0f);
            std::fill_n(out[1], frames, 0.0f);
            core_.render_instrument(out[0], out[1], frames);
            for (std::size_t n = 1; n < static_cast<std::size_t>(data.numOutputs); ++n) {
                core_.render_further(n - 1, out[0], out[1], data.outputs[n].channelBuffers32, 0,
                                     frames);
            }
        }
    }

    [[nodiscard]] bool listens()
    {
        return plugin_spec.takes_sidechain && audioInputs.size() > 1 && audioInputs[1]->isActive();
    }

    PluginCore core_;
    double sample_rate_ = 44100.0;
    std::uint32_t max_frames_ = 0;
    bool active_ = false;
    bool stopped_ = false; // it processed since it was activated, and does not now
};

#ifdef __linux__
// The SDK's interfaces have no virtual destructor: they are released, not deleted.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
// What a host's run loop calls for its editor. It lives as long as the editor does.
class LoopHandler final : public Steinberg::Linux::ITimerHandler,
                          public Steinberg::Linux::IEventHandler
{
public:
    LoopHandler(std::function<void()> on_timer, std::function<void(int)> on_file)
        : on_timer_(std::move(on_timer)), on_file_(std::move(on_file))
    {
    }
    ~LoopHandler() = default;

    void PLUGIN_API onTimer() override { on_timer_(); }
    void PLUGIN_API onFDIsSet(Steinberg::Linux::FileDescriptor file) override { on_file_(file); }

    tresult PLUGIN_API queryInterface(const Steinberg::TUID iid, void** object) override
    {
        QUERY_INTERFACE(iid, object, Steinberg::FUnknown::iid, Steinberg::Linux::ITimerHandler)
        QUERY_INTERFACE(iid, object, Steinberg::Linux::ITimerHandler::iid,
                        Steinberg::Linux::ITimerHandler)
        QUERY_INTERFACE(iid, object, Steinberg::Linux::IEventHandler::iid,
                        Steinberg::Linux::IEventHandler)
        *object = nullptr;
        return Steinberg::kNoInterface;
    }
    Steinberg::uint32 PLUGIN_API addRef() override { return 1; }
    Steinberg::uint32 PLUGIN_API release() override { return 1; }

private:
    std::function<void()> on_timer_;
    std::function<void(int)> on_file_;
};
#pragma GCC diagnostic pop
#endif

// Its editor (common/test_editor.hpp). On Linux its host runs its timer and watches a
// file for it; elsewhere a plugin has the system do that, and this one does all its
// user does as it opens.
class View final : public vst::EditorView
{
public:
    View(vst::EditController* owner, std::function<void()> edit)
        : EditorView(owner), edit_(std::move(edit))
    {
        rect = Steinberg::ViewRect(0, 0, static_cast<int32>(editor_size.width),
                                   static_cast<int32>(editor_size.height));
    }

    tresult PLUGIN_API isPlatformTypeSupported(Steinberg::FIDString type) SMTG_OVERRIDE
    {
#if defined(_WIN32)
        const char* const wanted = Steinberg::kPlatformTypeHWND;
#elif defined(__APPLE__)
        const char* const wanted = Steinberg::kPlatformTypeNSView;
#else
        const char* const wanted = Steinberg::kPlatformTypeX11EmbedWindowID;
#endif
        return std::strcmp(type, wanted) == 0 ? Steinberg::kResultTrue : Steinberg::kResultFalse;
    }
    tresult PLUGIN_API canResize() SMTG_OVERRIDE
    {
        return TestEditor::can("resizable") ? Steinberg::kResultTrue : Steinberg::kResultFalse;
    }
    tresult PLUGIN_API checkSizeConstraint(Steinberg::ViewRect* size) SMTG_OVERRIDE
    {
        const EditorSize fits = TestEditor::fit({static_cast<std::uint32_t>(size->getWidth()),
                                                 static_cast<std::uint32_t>(size->getHeight())});
        size->right = size->left + static_cast<int32>(fits.width);
        size->bottom = size->top + static_cast<int32>(fits.height);
        return Steinberg::kResultTrue;
    }
    tresult PLUGIN_API onSize(Steinberg::ViewRect* size) SMTG_OVERRIDE
    {
        editor_.set_size({static_cast<std::uint32_t>(size->getWidth()),
                          static_cast<std::uint32_t>(size->getHeight())});
        return EditorView::onSize(size);
    }

    void attachedToParent() SMTG_OVERRIDE
    {
        EditorView::attachedToParent();
        editor_.record("open", static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(systemWindow)));
#ifdef __linux__
        const Steinberg::FUnknownPtr<Steinberg::Linux::IRunLoop> loop(plugFrame);
        if (loop == nullptr) {
            return;
        }
        (void)loop->registerTimer(&handler_, editor_timer_ms);
        if (::pipe(pipe_) == 0) {
            (void)loop->registerEventHandler(&handler_, pipe_[0]);
            const char byte = 'x';
            (void)!::write(pipe_[1], &byte, 1);
        }
#else
        for (int n = 0; n < 10; ++n) {
            step();
        }
#endif
    }
    void removedFromParent() SMTG_OVERRIDE
    {
#ifdef __linux__
        if (const Steinberg::FUnknownPtr<Steinberg::Linux::IRunLoop> loop(plugFrame); loop != nullptr) {
            (void)loop->unregisterTimer(&handler_);
            (void)loop->unregisterEventHandler(&handler_);
        }
        ::close(pipe_[0]);
        ::close(pipe_[1]);
#endif
        editor_.record("close");
        EditorView::removedFromParent();
    }

private:
    void step()
    {
        switch (editor_.next_step()) {
        case TestEditor::Step::edits:
            edit_();
            break;
        case TestEditor::Step::grow: {
            Steinberg::ViewRect size(0, 0, static_cast<int32>(grown_editor_size.width),
                                     static_cast<int32>(grown_editor_size.height));
            (void)plugFrame->resizeView(this, &size);
            break;
        }
        case TestEditor::Step::close: // VST3 has no way to ask for it
        case TestEditor::Step::none:
            break;
        }
    }

    std::function<void()> edit_;
    TestEditor editor_{plugin_spec.clap_id};
#ifdef __linux__
    int pipe_[2] = {-1, -1};
    LoopHandler handler_{[this] { step(); }, [this](int file) {
                             char byte = 0;
                             if (::read(file, &byte, 1) == 1) {
                                 editor_.record("file");
                             }
                         }};
#endif
};

#ifdef __GNUC__
// The SDK's interfaces have no virtual destructor: they are released, not deleted.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
#endif
class Controller : public vst::EditController, public vst::IMidiMapping,
                   public vst::INoteExpressionController,
                   public vst::INoteExpressionPhysicalUIMapping
{
public:
    static Steinberg::FUnknown* create(void*)
    {
        return static_cast<vst::IEditController*>(new Controller);
    }

    tresult PLUGIN_API initialize(Steinberg::FUnknown* context) SMTG_OVERRIDE
    {
        const tresult result = EditController::initialize(context);
        if (result != Steinberg::kResultOk) {
            return result;
        }
        for (const std::uint32_t id : plugin_spec.param_ids) {
            const ParamSpec& spec = param_spec(id);
            const auto title = to_tchars(spec.name);
            const auto unit = to_tchars(spec.unit);
            parameters.addParameter(new vst::RangeParameter(
                title.data(), id, unit.data(), spec.min, spec.max, spec.default_value, spec.steps,
                vst::ParameterInfo::kCanAutomate
                    | (id == param_mode ? vst::ParameterInfo::kIsProgramChange : 0)
                    | (spec.hidden ? vst::ParameterInfo::kIsHidden : 0)
                    | (spec.read_only ? vst::ParameterInfo::kIsReadOnly : 0)));
        }
        return Steinberg::kResultOk;
    }

    tresult PLUGIN_API setComponentState(Steinberg::IBStream* state) SMTG_OVERRIDE
    {
        std::array<double, param_slots> values{};
        if (!read_values(state, values)) {
            return Steinberg::kResultFalse;
        }
        for (const std::uint32_t id : plugin_spec.param_ids) {
            setParamNormalized(id, normalized_from_plain(param_spec(id), values[id]));
        }
        return Steinberg::kResultOk;
    }

    // The processor takes a new latency when the host activates it again,
    // which only the controller can ask for.
    tresult PLUGIN_API setParamNormalized(vst::ParamID id, vst::ParamValue value) SMTG_OVERRIDE
    {
        const bool new_latency = id == param_latency && getParamNormalized(id) != value;
        const bool new_mode = id == param_mode && getParamNormalized(id) != value
                              && !environment(edits_env).empty();
        const tresult result = EditController::setParamNormalized(id, value);
        if (TestEditor::offered()) {
            editor_log_.event("editor_value", {{"param", id}, {"value", value}});
            editor_log_.flush();
        }
        if (new_latency && componentHandler != nullptr) {
            componentHandler->restartComponent(vst::kLatencyChanged);
        }
        if (new_mode && componentHandler != nullptr) {
            edit(scripted_edits(plain_from_normalized(param_spec(param_mode), value)));
        }
        return result;
    }

    // On channel 1 the modulation wheel moves the tone, and pitch bend the gain. Pressure does
    // nothing, nor does any other channel. A program change picks the mode.
    tresult PLUGIN_API getMidiControllerAssignment(int32 bus, Steinberg::int16 channel,
                                                   vst::CtrlNumber controller,
                                                   vst::ParamID& id) SMTG_OVERRIDE
    {
        if (bus != 0 || channel != 0
            || (controller != vst::kCtrlModWheel && controller != vst::kPitchBend)) {
            return Steinberg::kResultFalse;
        }
        id = controller == vst::kPitchBend ? param_gain : param_tone;
        return Steinberg::kResultTrue;
    }

    // What the instrument takes of single notes; the others have no note expression, and it
    // has none with EVENFLOW_TEST_PLUGIN_NOTES set to "plain".
    static constexpr std::array<vst::NoteExpressionTypeID, 5> expressions{
        vst::kTuningTypeID, vst::kVolumeTypeID, vst::kPanTypeID, pressure_expression,
        slide_expression};
    int32 PLUGIN_API getNoteExpressionCount(int32, Steinberg::int16) SMTG_OVERRIDE
    {
        return std::string_view(plugin_spec.slug) == "recorder-instrument"
                       && environment("EVENFLOW_TEST_PLUGIN_NOTES") != "plain"
                   ? static_cast<int32>(expressions.size())
                   : 0;
    }
    tresult PLUGIN_API getNoteExpressionInfo(int32 bus, Steinberg::int16 channel, int32 index,
                                             vst::NoteExpressionTypeInfo& info) SMTG_OVERRIDE
    {
        if (bus != 0 || index < 0 || index >= getNoteExpressionCount(bus, channel)) {
            return Steinberg::kResultFalse;
        }
        info = {};
        info.typeId = expressions[static_cast<std::size_t>(index)];
        info.valueDesc.defaultValue = 0.5;
        info.valueDesc.maximum = 1.0;
        info.flags = vst::NoteExpressionTypeInfo::kIsBipolar;
        return Steinberg::kResultTrue;
    }
    tresult PLUGIN_API getNoteExpressionStringByValue(int32, Steinberg::int16,
                                                      vst::NoteExpressionTypeID,
                                                      vst::NoteExpressionValue,
                                                      vst::String128) SMTG_OVERRIDE
    {
        return Steinberg::kResultFalse;
    }
    tresult PLUGIN_API getNoteExpressionValueByString(int32, Steinberg::int16,
                                                      vst::NoteExpressionTypeID,
                                                      const vst::TChar*,
                                                      vst::NoteExpressionValue&) SMTG_OVERRIDE
    {
        return Steinberg::kResultFalse;
    }

    tresult PLUGIN_API getPhysicalUIMapping(int32 bus, Steinberg::int16 channel,
                                            vst::PhysicalUIMapList& list) SMTG_OVERRIDE
    {
        if (bus != 0 || getNoteExpressionCount(bus, channel) == 0) {
            return Steinberg::kResultFalse;
        }
        for (Steinberg::uint32 n = 0; n < list.count; ++n) {
            vst::PhysicalUIMap& map = list.map[n];
            map.noteExpressionTypeID =
                map.physicalUITypeID == vst::kPUIPressure    ? pressure_expression
                : map.physicalUITypeID == vst::kPUIYMovement ? slide_expression
                                                             : vst::kInvalidTypeID;
        }
        return Steinberg::kResultTrue;
    }

    OBJ_METHODS(Controller, vst::EditController)
    DEFINE_INTERFACES
        DEF_INTERFACE(vst::IMidiMapping)
        DEF_INTERFACE(vst::INoteExpressionController)
        DEF_INTERFACE(vst::INoteExpressionPhysicalUIMapping)
    END_DEFINE_INTERFACES(vst::EditController)
    REFCOUNT_METHODS(vst::EditController)

    Steinberg::IPlugView* PLUGIN_API createView(Steinberg::FIDString name) SMTG_OVERRIDE
    {
        if (!TestEditor::offered() || std::strcmp(name, vst::ViewType::kEditor) != 0) {
            return nullptr;
        }
        return new View(this, [this] { edit(drag_edits); });
    }

private:
    void edit(std::span<const ScriptedEdit> edits)
    {
        bool silent = false;
        for (const ScriptedEdit& each : edits) {
            const double normalized = normalized_from_plain(param_spec(each.param), each.value);
            switch (each.kind) {
            case ScriptedEdit::Kind::begin:
                beginEdit(each.param);
                break;
            case ScriptedEdit::Kind::value:
                setParamNormalized(each.param, normalized);
                performEdit(each.param, normalized);
                break;
            case ScriptedEdit::Kind::end:
                endEdit(each.param);
                break;
            case ScriptedEdit::Kind::silent:
                setParamNormalized(each.param, normalized);
                silent = true;
                break;
            }
        }
        if (silent) {
            componentHandler->restartComponent(vst::kParamValuesChanged);
        }
    }

    RecorderLog editor_log_{plugin_spec.clap_id};
};
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif

}  // namespace
}  // namespace evenflow::test_plugins

BEGIN_FACTORY_DEF("Evenflow", "https://github.com/nickmarrone/evenflow", "")

DEF_CLASS2(INLINE_UID(evenflow::test_plugins::plugin_spec.vst3_processor_id[0],
                      evenflow::test_plugins::plugin_spec.vst3_processor_id[1],
                      evenflow::test_plugins::plugin_spec.vst3_processor_id[2],
                      evenflow::test_plugins::plugin_spec.vst3_processor_id[3]),
           PClassInfo::kManyInstances, kVstAudioEffectClass,
           evenflow::test_plugins::plugin_spec.name.data(), Vst::kDistributable,
           evenflow::test_plugins::plugin_spec.takes_audio_input ? Vst::PlugType::kFx
                                                                 : Vst::PlugType::kInstrumentSynth,
           "1.0.0", kVstVersionString, evenflow::test_plugins::Processor::create)

DEF_CLASS2(INLINE_UID(evenflow::test_plugins::plugin_spec.vst3_controller_id[0],
                      evenflow::test_plugins::plugin_spec.vst3_controller_id[1],
                      evenflow::test_plugins::plugin_spec.vst3_controller_id[2],
                      evenflow::test_plugins::plugin_spec.vst3_controller_id[3]),
           PClassInfo::kManyInstances, kVstComponentControllerClass, "Evenflow Test Controller", 0,
           "", "1.0.0", kVstVersionString, evenflow::test_plugins::Controller::create)

END_FACTORY
