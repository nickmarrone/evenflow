// SPDX-License-Identifier: AGPL-3.0-or-later

#include "host/vst3_host.hpp"

#include <base/source/fstring.h>
#include <pluginterfaces/base/funknown.h>
#include <pluginterfaces/vst/ivstmessage.h>
#include <pluginterfaces/vst/vstspeaker.h>
#include <public.sdk/source/common/memorystream.h>
#include <public.sdk/source/vst/hosting/eventlist.h>
#include <public.sdk/source/vst/hosting/hostclasses.h>
#include <public.sdk/source/vst/hosting/module.h>
#include <public.sdk/source/vst/hosting/parameterchanges.h>
#include <public.sdk/source/vst/hosting/processdata.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <stdexcept>

namespace evenflow::test_plugins {

namespace vst = Steinberg::Vst;
using Steinberg::IPtr;
using Steinberg::kResultOk;
using Steinberg::kResultTrue;

namespace {

std::string narrow(const vst::TChar* text)
{
    std::string result;
    for (; *text != 0; ++text) {
        result.push_back(static_cast<char>(*text));
    }
    return result;
}

void require(bool ok, const char* what)
{
    if (!ok) {
        throw std::runtime_error(what);
    }
}

Vst3Event base_event(std::int32_t offset, std::uint16_t type)
{
    Vst3Event event{};
    event.busIndex = 0;
    event.sampleOffset = offset;
    event.ppqPosition = 0.0;
    event.flags = Vst3Event::kIsLive;
    event.type = type;
    return event;
}

}  // namespace

Vst3Event vst3_note_on(std::int32_t offset, std::int32_t note_id, std::int16_t channel,
                       std::int16_t pitch, float velocity)
{
    Vst3Event event = base_event(offset, Vst3Event::kNoteOnEvent);
    event.noteOn.channel = channel;
    event.noteOn.pitch = pitch;
    event.noteOn.tuning = 0.0f;
    event.noteOn.velocity = velocity;
    event.noteOn.length = 0;
    event.noteOn.noteId = note_id;
    return event;
}

Vst3Event vst3_note_off(std::int32_t offset, std::int32_t note_id, std::int16_t channel,
                        std::int16_t pitch, float velocity)
{
    Vst3Event event = base_event(offset, Vst3Event::kNoteOffEvent);
    event.noteOff.channel = channel;
    event.noteOff.pitch = pitch;
    event.noteOff.velocity = velocity;
    event.noteOff.noteId = note_id;
    event.noteOff.tuning = 0.0f;
    return event;
}

Vst3Event vst3_note_expression(std::int32_t offset, std::int32_t note_id, std::uint32_t type_id,
                               double value)
{
    Vst3Event event = base_event(offset, Vst3Event::kNoteExpressionValueEvent);
    event.noteExpressionValue.noteId = note_id;
    event.noteExpressionValue.typeId = type_id;
    event.noteExpressionValue.value = value;
    return event;
}

Vst3Event vst3_poly_pressure(std::int32_t offset, std::int32_t note_id, std::int16_t channel,
                             std::int16_t pitch, float pressure)
{
    Vst3Event event = base_event(offset, Vst3Event::kPolyPressureEvent);
    event.polyPressure.channel = channel;
    event.polyPressure.pitch = pitch;
    event.polyPressure.pressure = pressure;
    event.polyPressure.noteId = note_id;
    return event;
}

struct Vst3Plugin::Impl
{
    VST3::Hosting::Module::Ptr module;
    // The SDK's host object ignores reference counting, so it lives on our side.
    vst::HostApplication host;
    IPtr<vst::IComponent> component;
    IPtr<vst::IAudioProcessor> processor;
    IPtr<vst::IEditController> controller;
    vst::HostProcessData data;
    vst::ProcessContext context{};
    bool prepared = false;
};

Vst3Plugin::Vst3Plugin(const std::filesystem::path& bundle) : impl_(std::make_unique<Impl>())
{
    std::string error;
    impl_->module = VST3::Hosting::Module::create(bundle.string(), error);
    if (!impl_->module) {
        throw std::runtime_error("cannot load " + bundle.string() + ": " + error);
    }
    const VST3::Hosting::PluginFactory& factory = impl_->module->getFactory();
    factory.setHostContext(&impl_->host);

    const VST3::Hosting::ClassInfo* audio_class = nullptr;
    const auto classes = factory.classInfos();
    for (const auto& info : classes) {
        if (info.category() == kVstAudioEffectClass) {
            audio_class = &info;
            break;
        }
    }
    require(audio_class != nullptr, "the module has no audio effect class");
    class_name_ = audio_class->name();
    sub_categories_ = audio_class->subCategoriesString();

    impl_->component = factory.createInstance<vst::IComponent>(audio_class->ID());
    require(impl_->component != nullptr, "cannot create the component");
    require(impl_->component->initialize(&impl_->host) == kResultOk,
            "component initialize failed");
    impl_->processor = Steinberg::FUnknownPtr<vst::IAudioProcessor>(impl_->component);
    require(impl_->processor != nullptr, "the component is not an audio processor");

    Steinberg::TUID controller_id{};
    require(impl_->component->getControllerClassId(controller_id) == kResultOk,
            "the component names no controller");
    impl_->controller = factory.createInstance<vst::IEditController>(
        VST3::UID::fromTUID(controller_id));
    require(impl_->controller != nullptr, "cannot create the controller");
    require(impl_->controller->initialize(&impl_->host) == kResultOk,
            "controller initialize failed");

    // Hand the controller the component's initial state, as a host does.
    Steinberg::MemoryStream state;
    if (impl_->component->getState(&state) == kResultOk) {
        state.seek(0, Steinberg::IBStream::kIBSeekSet, nullptr);
        impl_->controller->setComponentState(&state);
    }

    audio_inputs_ = impl_->component->getBusCount(vst::kAudio, vst::kInput);
    event_inputs_ = impl_->component->getBusCount(vst::kEvent, vst::kInput);
    for (const vst::MediaType type : {vst::kAudio, vst::kEvent}) {
        for (const vst::BusDirection direction : {vst::kInput, vst::kOutput}) {
            for (std::int32_t i = 0; i < impl_->component->getBusCount(type, direction); ++i) {
                impl_->component->activateBus(type, direction, i, true);
            }
        }
    }
}

Vst3Plugin::~Vst3Plugin()
{
    stop();
    if (impl_->controller) {
        impl_->controller->terminate();
    }
    if (impl_->component) {
        impl_->component->terminate();
    }
    impl_->data.unprepare();
    impl_->controller = nullptr;
    impl_->processor = nullptr;
    impl_->component = nullptr;
    impl_->module.reset();
}

std::vector<Vst3ParamInfo> Vst3Plugin::params() const
{
    std::vector<Vst3ParamInfo> result;
    for (std::int32_t i = 0; i < impl_->controller->getParameterCount(); ++i) {
        vst::ParameterInfo info{};
        if (impl_->controller->getParameterInfo(i, info) == kResultOk) {
            result.push_back({info.id, narrow(info.title), narrow(info.units), info.stepCount,
                              info.defaultNormalizedValue, info.flags});
        }
    }
    return result;
}

double Vst3Plugin::param_normalized(std::uint32_t id) const
{
    return impl_->controller->getParamNormalized(id);
}

double Vst3Plugin::to_plain(std::uint32_t id, double normalized) const
{
    return impl_->controller->normalizedParamToPlain(id, normalized);
}

void Vst3Plugin::start(double sample_rate, std::int32_t max_frames)
{
    for (auto& channel : input_) {
        channel.assign(static_cast<std::size_t>(max_frames), 0.0f);
    }
    for (auto& channel : output_) {
        channel.assign(static_cast<std::size_t>(max_frames), 0.0f);
    }

    vst::ProcessSetup setup{};
    setup.processMode = vst::kRealtime;
    setup.symbolicSampleSize = vst::kSample32;
    setup.maxSamplesPerBlock = max_frames;
    setup.sampleRate = sample_rate;
    require(impl_->processor->setupProcessing(setup) == kResultOk, "setupProcessing failed");
    require(impl_->component->setActive(true) == kResultOk, "setActive failed");
    require(impl_->processor->setProcessing(true) != Steinberg::kInternalError,
            "setProcessing failed");
    require(impl_->data.prepare(*impl_->component, max_frames, vst::kSample32),
            "cannot prepare the process buffers");
    impl_->context.sampleRate = sample_rate;
    started_ = true;
}

void Vst3Plugin::stop()
{
    if (started_) {
        impl_->processor->setProcessing(false);
        impl_->component->setActive(false);
        started_ = false;
    }
}

void Vst3Plugin::process(std::int32_t frames, const std::vector<Vst3Event>& events,
                         const std::vector<Vst3ParamPoint>& changes)
{
    require(started_ && frames >= 0 && static_cast<std::size_t>(frames) <= output_[0].size(),
            "process() needs start() and at most max_frames frames");
    const auto count = static_cast<std::size_t>(frames);

    auto event_list = Steinberg::owned(new vst::EventList(static_cast<std::int32_t>(events.size()) + 1));
    for (Vst3Event event : events) {
        event_list->addEvent(event);
    }
    auto parameter_changes = Steinberg::owned(
        new vst::ParameterChanges(static_cast<std::int32_t>(changes.size()) + 1));
    std::map<std::uint32_t, vst::IParamValueQueue*> queues;
    for (const Vst3ParamPoint& point : changes) {
        auto found = queues.find(point.param);
        if (found == queues.end()) {
            std::int32_t index = 0;
            vst::ParamID id = point.param;
            found = queues.emplace(point.param, parameter_changes->addParameterData(id, index))
                        .first;
        }
        std::int32_t index = 0;
        found->second->addPoint(point.offset, point.normalized, index);
    }

    vst::HostProcessData& data = impl_->data;
    if (data.numInputs > 0 && data.inputs[0].numChannels >= 2) {
        for (std::size_t channel = 0; channel < 2; ++channel) {
            std::copy_n(input_[channel].begin(), count, data.inputs[0].channelBuffers32[channel]);
        }
    }
    data.numSamples = frames;
    data.processContext = &impl_->context;
    data.inputEvents = event_list;
    data.inputParameterChanges = parameter_changes;
    data.outputEvents = nullptr;
    data.outputParameterChanges = nullptr;
    require(impl_->processor->process(data) == kResultOk, "process failed");
    data.inputEvents = nullptr;
    data.inputParameterChanges = nullptr;

    if (data.numOutputs > 0 && data.outputs[0].numChannels >= 2) {
        for (std::size_t channel = 0; channel < 2; ++channel) {
            std::copy_n(data.outputs[0].channelBuffers32[channel], count, output_[channel].begin());
        }
    }
}

std::vector<char> Vst3Plugin::get_state() const
{
    Steinberg::MemoryStream stream;
    require(impl_->component->getState(&stream) == kResultOk, "getState failed");
    const char* bytes = stream.getData();
    return std::vector<char>(bytes, bytes + stream.getSize());
}

void Vst3Plugin::set_state(const std::vector<char>& state)
{
    std::vector<char> copy = state;
    Steinberg::MemoryStream stream(copy.data(), static_cast<Steinberg::TSize>(copy.size()));
    require(impl_->component->setState(&stream) == kResultOk, "setState failed");
    stream.seek(0, Steinberg::IBStream::kIBSeekSet, nullptr);
    impl_->controller->setComponentState(&stream);
}

}  // namespace evenflow::test_plugins
