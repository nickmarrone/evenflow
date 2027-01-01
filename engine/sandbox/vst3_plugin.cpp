// SPDX-License-Identifier: AGPL-3.0-or-later

#include "vst3_plugin.hpp"

#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/path_text.hpp>

#include <pluginterfaces/base/funknown.h>
#include <pluginterfaces/base/ibstream.h>
#include <pluginterfaces/gui/iplugview.h>
#include <pluginterfaces/gui/iplugviewcontentscalesupport.h>
#include <pluginterfaces/vst/ivstaudioprocessor.h>
#include <pluginterfaces/vst/ivstcomponent.h>
#include <pluginterfaces/vst/ivsteditcontroller.h>
#include <pluginterfaces/vst/ivstevents.h>
#include <pluginterfaces/vst/ivstmessage.h>
#include <pluginterfaces/vst/ivstmidicontrollers.h>
#include <pluginterfaces/vst/ivstnoteexpression.h>
#include <pluginterfaces/vst/ivstphysicalui.h>
#include <pluginterfaces/vst/ivstparameterchanges.h>
#include <pluginterfaces/vst/ivstprocesscontext.h>
#include <pluginterfaces/vst/vstspeaker.h>
#include <public.sdk/source/common/memorystream.h>
#include <public.sdk/source/vst/hosting/eventlist.h>
#include <public.sdk/source/vst/hosting/hostclasses.h>
#include <public.sdk/source/vst/hosting/module.h>
#include <public.sdk/source/vst/utility/stringconvert.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <functional>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace evenflow::sandbox {

namespace fs = std::filesystem;
namespace protocol = engine::sandbox_protocol;
namespace vst = Steinberg::Vst;
using engine::ExpressionWay;
using engine::PluginEdit;
using engine::PluginEvent;
using engine::Sandbox;
using engine::utf8;
using Steinberg::int32;
using Steinberg::IPtr;
using Steinberg::kResultOk;
using Steinberg::kResultTrue;
using Steinberg::tresult;

namespace {

// ---- Parameter changes, with no allocation in a block --------------------------

// The SDK's interfaces have no virtual destructors: objects are released
// through them, never deleted. These are only ever owned by value.
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
#endif

// One parameter's changes in a block, in room set aside in a ParameterChanges.
// Owned by the host side: counting references is left out.
class ValueQueue final : public vst::IParamValueQueue {
public:
    ValueQueue() = default;
    ValueQueue(const ValueQueue&) = delete;
    ValueQueue& operator=(const ValueQueue&) = delete;
    ~ValueQueue() = default;

    struct Point {
        int32 offset;
        vst::ParamValue value;
    };

    void reset(vst::ParamID id, Point* points, int32 capacity) noexcept
    {
        id_ = id;
        points_ = points;
        capacity_ = capacity;
        count_ = 0;
    }

    vst::ParamID PLUGIN_API getParameterId() override { return id_; }
    int32 PLUGIN_API getPointCount() override { return count_; }

    tresult PLUGIN_API getPoint(int32 index, int32& offset, vst::ParamValue& value) override
    {
        if (index < 0 || index >= count_) {
            return Steinberg::kInvalidArgument;
        }
        offset = points_[index].offset;
        value = points_[index].value;
        return kResultTrue;
    }

    // In order of offset; a point at the last one's offset takes its place.
    tresult PLUGIN_API addPoint(int32 offset, vst::ParamValue value, int32& index) override
    {
        if (count_ > 0 && points_[count_ - 1].offset == offset) {
            points_[count_ - 1].value = value;
            index = count_ - 1;
            return kResultTrue;
        }
        if (count_ >= capacity_ || (count_ > 0 && points_[count_ - 1].offset > offset)) {
            return Steinberg::kResultFalse;
        }
        points_[count_] = {offset, value};
        index = count_++;
        return kResultTrue;
    }

    tresult PLUGIN_API queryInterface(const Steinberg::TUID wanted, void** obj) override
    {
        QUERY_INTERFACE(wanted, obj, Steinberg::FUnknown::iid, vst::IParamValueQueue)
        QUERY_INTERFACE(wanted, obj, vst::IParamValueQueue::iid, vst::IParamValueQueue)
        *obj = nullptr;
        return Steinberg::kNoInterface;
    }
    Steinberg::uint32 PLUGIN_API addRef() override { return 1; }
    Steinberg::uint32 PLUGIN_API release() override { return 1; }

private:
    vst::ParamID id_ = 0;
    Point* points_ = nullptr;
    int32 capacity_ = 0;
    int32 count_ = 0;
};

// The changes to the parameters in a block: up to `queues` parameters, with
// `points` points among them. The host fills it in two passes (count, lay
// out, add); a plugin writing to it gets `room` points per parameter.
class ParameterChanges final : public vst::IParameterChanges {
public:
    ParameterChanges(std::size_t queues, std::size_t points, int32 room)
        : queues_(queues), capacity_(queues, 0), points_(points), room_(room)
    {
    }
    ParameterChanges(const ParameterChanges&) = delete;
    ParameterChanges& operator=(const ParameterChanges&) = delete;
    ~ParameterChanges() = default;

    void clear() noexcept
    {
        count_ = 0;
        used_ = 0;
    }

    // First pass: one more point for parameter `id`. False if there is no room.
    bool count_point(vst::ParamID id) noexcept
    {
        for (int32 n = 0; n < count_; ++n) {
            if (queues_[static_cast<std::size_t>(n)].getParameterId() == id) {
                ++capacity_[static_cast<std::size_t>(n)];
                return true;
            }
        }
        if (static_cast<std::size_t>(count_) >= queues_.size()) {
            return false;
        }
        queues_[static_cast<std::size_t>(count_)].reset(id, nullptr, 0);
        capacity_[static_cast<std::size_t>(count_)] = 1;
        ++count_;
        return true;
    }

    // Gives each parameter counted its room.
    void lay_out() noexcept
    {
        used_ = 0;
        for (int32 n = 0; n < count_; ++n) {
            const auto index = static_cast<std::size_t>(n);
            const int32 room = std::min<int32>(
                capacity_[index], static_cast<int32>(points_.size() - used_));
            ValueQueue& queue = queues_[index];
            queue.reset(queue.getParameterId(), points_.data() + used_, room);
            used_ += static_cast<std::size_t>(room);
        }
    }

    // Second pass: the point, in order of offset.
    void add_point(vst::ParamID id, int32 offset, vst::ParamValue value) noexcept
    {
        for (int32 n = 0; n < count_; ++n) {
            ValueQueue& queue = queues_[static_cast<std::size_t>(n)];
            if (queue.getParameterId() == id) {
                int32 index = 0;
                (void)queue.addPoint(offset, value, index);
                return;
            }
        }
    }

    int32 PLUGIN_API getParameterCount() override { return count_; }

    vst::IParamValueQueue* PLUGIN_API getParameterData(int32 index) override
    {
        return index >= 0 && index < count_ ? &queues_[static_cast<std::size_t>(index)] : nullptr;
    }

    // For a plugin's own output.
    vst::IParamValueQueue* PLUGIN_API addParameterData(const vst::ParamID& id,
                                                       int32& index) override
    {
        for (int32 n = 0; n < count_; ++n) {
            if (queues_[static_cast<std::size_t>(n)].getParameterId() == id) {
                index = n;
                return &queues_[static_cast<std::size_t>(n)];
            }
        }
        const auto room = static_cast<std::size_t>(room_);
        if (static_cast<std::size_t>(count_) >= queues_.size() || used_ + room > points_.size()) {
            return nullptr;
        }
        ValueQueue& queue = queues_[static_cast<std::size_t>(count_)];
        queue.reset(id, points_.data() + used_, room_);
        used_ += room;
        index = count_++;
        return &queue;
    }

    tresult PLUGIN_API queryInterface(const Steinberg::TUID wanted, void** obj) override
    {
        QUERY_INTERFACE(wanted, obj, Steinberg::FUnknown::iid, vst::IParameterChanges)
        QUERY_INTERFACE(wanted, obj, vst::IParameterChanges::iid, vst::IParameterChanges)
        *obj = nullptr;
        return Steinberg::kNoInterface;
    }
    Steinberg::uint32 PLUGIN_API addRef() override { return 1; }
    Steinberg::uint32 PLUGIN_API release() override { return 1; }

private:
    std::vector<ValueQueue> queues_;
    std::vector<int32> capacity_;
    std::vector<ValueQueue::Point> points_;
    int32 room_;
    int32 count_ = 0;
    std::size_t used_ = 0;
};

// What a controller tells its host: what its user does to the parameters, a new
// latency, and that values changed by themselves.
class ComponentHandler final : public vst::IComponentHandler {
public:
    ComponentHandler(std::function<void(PluginEdit::Kind, vst::ParamID, double)> edited,
                     std::function<void()> latency_changed, std::function<void()> values_changed,
                     std::function<void()> controllers_changed)
        : edited_(std::move(edited)),
          latency_changed_(std::move(latency_changed)),
          values_changed_(std::move(values_changed)),
          controllers_changed_(std::move(controllers_changed))
    {
    }
    ComponentHandler(const ComponentHandler&) = delete;
    ComponentHandler& operator=(const ComponentHandler&) = delete;
    ~ComponentHandler() = default;

    tresult PLUGIN_API beginEdit(vst::ParamID id) override
    {
        edited_(PluginEdit::Kind::begin, id, 0.0);
        return kResultOk;
    }
    tresult PLUGIN_API performEdit(vst::ParamID id, vst::ParamValue value) override
    {
        edited_(PluginEdit::Kind::value, id, value);
        return kResultOk;
    }
    tresult PLUGIN_API endEdit(vst::ParamID id) override
    {
        edited_(PluginEdit::Kind::end, id, 0.0);
        return kResultOk;
    }
    tresult PLUGIN_API restartComponent(int32 flags) override
    {
        if ((flags
             & (vst::kLatencyChanged | vst::kParamValuesChanged | vst::kMidiCCAssignmentChanged))
            == 0) {
            return Steinberg::kNotImplemented;
        }
        if ((flags & vst::kLatencyChanged) != 0) {
            latency_changed_();
        }
        if ((flags & vst::kParamValuesChanged) != 0) {
            values_changed_();
        }
        if ((flags & vst::kMidiCCAssignmentChanged) != 0) {
            controllers_changed_();
        }
        return kResultOk;
    }

    tresult PLUGIN_API queryInterface(const Steinberg::TUID wanted, void** obj) override
    {
        QUERY_INTERFACE(wanted, obj, Steinberg::FUnknown::iid, vst::IComponentHandler)
        QUERY_INTERFACE(wanted, obj, vst::IComponentHandler::iid, vst::IComponentHandler)
        *obj = nullptr;
        return Steinberg::kNoInterface;
    }
    Steinberg::uint32 PLUGIN_API addRef() override { return 1; }
    Steinberg::uint32 PLUGIN_API release() override { return 1; }

private:
    std::function<void(PluginEdit::Kind, vst::ParamID, double)> edited_;
    std::function<void()> latency_changed_;
    std::function<void()> values_changed_;
    std::function<void()> controllers_changed_;
};

// What its editor's view is in: it may resize that, and on Linux has its timers and
// files looked after here.
class PlugFrame final : public Steinberg::IPlugFrame
#ifdef __linux__
    ,
                        public Steinberg::Linux::IRunLoop
#endif
{
public:
    explicit PlugFrame(MainLoopWork& work) : work_(work) {}
    PlugFrame(const PlugFrame&) = delete;
    PlugFrame& operator=(const PlugFrame&) = delete;
    ~PlugFrame() = default;

    // The window the view is in, or null.
    void set_window(EditorWindow* window) noexcept { window_ = window; }
    // With the view gone: whatever it left here.
    void clear()
    {
        window_ = nullptr;
#ifdef __linux__
        for (const auto& [handler, id] : files_) {
            (void)work_.remove_file(id);
        }
        for (const auto& [handler, id] : timers_) {
            (void)work_.remove_timer(id);
        }
        files_.clear();
        timers_.clear();
#endif
    }

    tresult PLUGIN_API resizeView(Steinberg::IPlugView* view, Steinberg::ViewRect* size) override
    {
        if (view == nullptr || size == nullptr || size->getWidth() <= 0 || size->getHeight() <= 0) {
            return Steinberg::kInvalidArgument;
        }
        // Some ask again from within onSize().
        if (resizing_) {
            return Steinberg::kResultFalse;
        }
        resizing_ = true;
        if (window_ != nullptr) {
            window_->resize({static_cast<std::uint32_t>(size->getWidth()),
                             static_cast<std::uint32_t>(size->getHeight())});
        }
        Steinberg::ViewRect now(0, 0, size->getWidth(), size->getHeight());
        (void)view->onSize(&now);
        resizing_ = false;
        return kResultTrue;
    }

#ifdef __linux__
    tresult PLUGIN_API registerEventHandler(Steinberg::Linux::IEventHandler* handler,
                                            Steinberg::Linux::FileDescriptor file) override
    {
        if (handler == nullptr || file < 0) {
            return Steinberg::kInvalidArgument;
        }
        files_.emplace_back(handler, work_.add_file(file, POLLIN, [handler = IPtr(handler), file](short) {
            handler->onFDIsSet(file);
        }));
        return kResultTrue;
    }
    tresult PLUGIN_API unregisterEventHandler(Steinberg::Linux::IEventHandler* handler) override
    {
        return std::erase_if(files_, [&](const auto& each) {
                   return each.first == handler && work_.remove_file(each.second);
               }) != 0
                   ? kResultTrue
                   : Steinberg::kInvalidArgument;
    }
    tresult PLUGIN_API registerTimer(Steinberg::Linux::ITimerHandler* handler,
                                     Steinberg::Linux::TimerInterval milliseconds) override
    {
        if (handler == nullptr || milliseconds == 0) {
            return Steinberg::kInvalidArgument;
        }
        timers_.emplace_back(handler, work_.add_timer(std::chrono::milliseconds(milliseconds),
                                                      [handler = IPtr(handler)] { handler->onTimer(); }));
        return kResultTrue;
    }
    tresult PLUGIN_API unregisterTimer(Steinberg::Linux::ITimerHandler* handler) override
    {
        return std::erase_if(timers_, [&](const auto& each) {
                   return each.first == handler && work_.remove_timer(each.second);
               }) != 0
                   ? kResultTrue
                   : Steinberg::kInvalidArgument;
    }
#endif

    tresult PLUGIN_API queryInterface(const Steinberg::TUID wanted, void** obj) override
    {
        QUERY_INTERFACE(wanted, obj, Steinberg::FUnknown::iid, Steinberg::IPlugFrame)
        QUERY_INTERFACE(wanted, obj, Steinberg::IPlugFrame::iid, Steinberg::IPlugFrame)
#ifdef __linux__
        QUERY_INTERFACE(wanted, obj, Steinberg::Linux::IRunLoop::iid, Steinberg::Linux::IRunLoop)
#endif
        *obj = nullptr;
        return Steinberg::kNoInterface;
    }
    Steinberg::uint32 PLUGIN_API addRef() override { return 1; }
    Steinberg::uint32 PLUGIN_API release() override { return 1; }

private:
    [[maybe_unused]] MainLoopWork& work_; // for the run loop, which only Linux has
    EditorWindow* window_ = nullptr;
    bool resizing_ = false;
#ifdef __linux__
    std::vector<std::pair<Steinberg::Linux::IEventHandler*, MainLoopWork::Id>> files_;
    std::vector<std::pair<Steinberg::Linux::ITimerHandler*, MainLoopWork::Id>> timers_;
#endif
};

#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif

// ---- The editor ----------------------------------------------------------------

#if defined(_WIN32)
const Steinberg::FIDString window_type = Steinberg::kPlatformTypeHWND;
#elif defined(__APPLE__)
const Steinberg::FIDString window_type = Steinberg::kPlatformTypeNSView;
#else
const Steinberg::FIDString window_type = Steinberg::kPlatformTypeX11EmbedWindowID;
#endif

class Vst3Editor final : public EditorView {
public:
    Vst3Editor(IPtr<Steinberg::IPlugView> view, PlugFrame& frame, WindowSystem& system)
        : view_(std::move(view)), frame_(frame)
    {
        if (view_->isPlatformTypeSupported(window_type) != kResultTrue) {
            throw std::runtime_error("the plugin's editor cannot open on this system");
        }
        [[maybe_unused]] const double scale = system.scale();
#ifndef __APPLE__
        if (const Steinberg::FUnknownPtr<Steinberg::IPlugViewContentScaleSupport> scaled(view_);
            scaled != nullptr) {
            (void)scaled->setContentScaleFactor(static_cast<float>(scale));
        }
#endif
    }
    ~Vst3Editor() override
    {
        if (attached_) {
            (void)view_->removed();
        }
        // After that: on Linux it gives back its timers through the frame.
        (void)view_->setFrame(nullptr);
        view_ = nullptr;
        frame_.clear();
    }

    WindowSize size() override
    {
        Steinberg::ViewRect size;
        if (view_->getSize(&size) != kResultTrue || size.getWidth() <= 0 || size.getHeight() <= 0) {
            return {640, 480}; // it may know once it is in a window
        }
        return size_of(size);
    }

    bool resizable() override { return view_->canResize() == kResultTrue; }

    void attach(EditorWindow& window) override
    {
        frame_.set_window(&window);
        const WindowSize before = size();
        (void)view_->setFrame(&frame_);
        if (view_->attached(reinterpret_cast<void*>(window.handle()), window_type) != kResultTrue) {
            throw std::runtime_error("the plugin's editor would not go into its window");
        }
        attached_ = true;
        if (const WindowSize after = size(); after != before) {
            window.resize(after);
        }
    }

    WindowSize fit(WindowSize wanted) override
    {
        Steinberg::ViewRect size = rect_of(wanted);
        return view_->checkSizeConstraint(&size) == kResultTrue && size.getWidth() > 0
                       && size.getHeight() > 0
                   ? size_of(size)
                   : wanted;
    }

    void resized(WindowSize size) override
    {
        Steinberg::ViewRect now = rect_of(size);
        (void)view_->onSize(&now);
    }

    // It is in the window, and that is all it knows of it.
    void shown(bool) override {}

private:
    static WindowSize size_of(const Steinberg::ViewRect& size)
    {
        return {static_cast<std::uint32_t>(size.getWidth()),
                static_cast<std::uint32_t>(size.getHeight())};
    }
    static Steinberg::ViewRect rect_of(WindowSize size)
    {
        return {0, 0, static_cast<int32>(size.width), static_cast<int32>(size.height)};
    }

    IPtr<Steinberg::IPlugView> view_;
    PlugFrame& frame_;
    bool attached_ = false;
};

// ---- The plugin ----------------------------------------------------------------

// One bus as the plugin has it, with room for every channel; the main buses'
// first two channels point into the shared memory instead, block by block.
struct Bus {
    std::string name;
    std::vector<std::vector<float>> storage;
    std::vector<float*> pointers;
};

// A parameter as the audio thread knows it: how to turn the engine's value
// into a normalised one, and the last value sent, for the controller.
struct ParameterSlot {
    vst::ParamID id = 0;
    int32 steps = 0;
};

class Vst3Plugin final : public PluginInstance {
public:
    Vst3Plugin(vst::HostApplication& host, const VST3::Hosting::PluginFactory& factory,
               const VST3::Hosting::ClassInfo& info)
        : host_(host),
          events_(Steinberg::owned(
              new vst::EventList(static_cast<int32>(4 * Sandbox::event_capacity)))),
          out_events_(Steinberg::owned(new vst::EventList(static_cast<int32>(Sandbox::event_capacity)))),
          changes_(Sandbox::event_capacity, Sandbox::event_capacity, 0),
          out_changes_(64, 64 * 16, 16),
          order_(Sandbox::event_capacity)
    {
        component_ = factory.createInstance<vst::IComponent>(info.ID());
        if (component_ == nullptr) {
            throw std::runtime_error("the module could not make the plugin " + info.name());
        }
        if (component_->initialize(&host_) != kResultOk) {
            component_ = nullptr;
            throw std::runtime_error("the plugin " + info.name() + " failed to initialise");
        }
        try {
            set_up(factory);
        } catch (...) {
            tear_down();
            throw;
        }
    }

    ~Vst3Plugin() override { tear_down(); }

    // ---- Main thread ----

    void run_offline() override { mode_ = vst::kOffline; }

    void activate(double sample_rate, std::uint32_t max_frames, bool sidechain) override
    {
        if (processor_->canProcessSampleSize(vst::kSample32) != kResultTrue) {
            throw std::runtime_error("the plugin does not process 32-bit samples");
        }
        vst::ProcessSetup setup{};
        setup.processMode = mode_;
        setup.symbolicSampleSize = vst::kSample32;
        setup.maxSamplesPerBlock = static_cast<int32>(max_frames);
        setup.sampleRate = sample_rate;
        if (processor_->setupProcessing(setup) != kResultOk) {
            throw std::runtime_error("the plugin refused to process at that rate and block size");
        }
        // Some plugins listen to the bus as soon as it is on, whether it has sound or not.
        if (sidechain_ >= 0) {
            (void)component_->activateBus(vst::kAudio, vst::kInput, sidechain_, sidechain);
        }
        make_room(inputs_, input_buffers_, max_frames);
        make_room(outputs_, output_buffers_, max_frames);
        context_ = {};
        context_.sampleRate = sample_rate;
        if (component_->setActive(true) != kResultOk) {
            throw std::runtime_error("the plugin refused to activate");
        }
        restarted();
    }

    void deactivate() noexcept override { (void)component_->setActive(false); }

    [[nodiscard]] bool takes_sidechain() const override { return sidechain_ >= 0; }
    [[nodiscard]] bool tunes_notes() const override { return tunes_notes_; }
    [[nodiscard]] ExpressionWay expression_way() const override
    {
        return tunes_notes_ || pressure_ || slide_ ? ExpressionWay::each_note
                                                   : ExpressionWay::most_recent;
    }

    std::uint32_t latency() override { return processor_->getLatencySamples(); }

    // The controller follows the plugin's parameters, for it draws the editor and
    // is the one that says when they change the latency.
    void run_callback() override
    {
        if (controller_ != nullptr) {
            tell_controller();
        }
        PluginInstance::run_callback();
    }

    std::unique_ptr<EditorView> make_editor(WindowSystem& system, std::uint64_t) override
    {
        if (controller_ == nullptr) {
            return nullptr;
        }
        IPtr<Steinberg::IPlugView> view =
            Steinberg::owned(controller_->createView(vst::ViewType::kEditor));
        if (view == nullptr) {
            return nullptr;
        }
        return std::make_unique<Vst3Editor>(std::move(view), frame_, system);
    }

    std::uint32_t list_parameters(std::uint32_t first, std::uint32_t& filled,
                                  protocol::ParameterRecord* records,
                                  std::size_t capacity) override
    {
        filled = 0;
        if (controller_ == nullptr) {
            return 0;
        }
        tell_controller();
        const auto total = static_cast<std::uint32_t>(std::max(controller_->getParameterCount(), 0));
        for (std::uint32_t index = first; index < total && filled < capacity; ++index) {
            vst::ParameterInfo info{};
            if (controller_->getParameterInfo(static_cast<int32>(index), info) != kResultOk) {
                throw std::runtime_error("the plugin did not describe its parameters");
            }
            protocol::ParameterRecord& record = records[filled++];
            record = {};
            record.id = info.id;
            const int32 steps = std::max(info.stepCount, 0);
            record.flags = (steps > 0 ? protocol::parameter_stepped : 0u) |
                           ((info.flags & vst::ParameterInfo::kIsHidden) != 0 ? protocol::parameter_hidden : 0u) |
                           ((info.flags & vst::ParameterInfo::kIsReadOnly) != 0 ? protocol::parameter_read_only : 0u);
            record.min = 0.0;
            record.max = steps > 0 ? static_cast<double>(steps) : 1.0;
            record.default_value = engine_value(info.defaultNormalizedValue, steps);
            record.value = engine_value(controller_->getParamNormalized(info.id), steps);
            copy_text(record.name, sizeof record.name, vst::StringConvert::convert(info.title));
        }
        // What single notes have here (MPE-6), as parameters of the whole plugin too.
        std::uint32_t index = total;
        for (std::size_t n = 0; n < of_notes_.size(); ++n) {
            if (!has_of_note(n)) {
                continue;
            }
            if (index++ >= first && filled < capacity) {
                const OfNote& its = of_notes_[n];
                protocol::ParameterRecord& record = records[filled++];
                record = {};
                record.id = first_of_notes + static_cast<std::uint32_t>(n);
                record.flags = protocol::parameter_per_note | protocol::parameter_ours;
                record.min = its.min;
                record.max = its.max;
                record.value = its.base.load(std::memory_order_relaxed);
                copy_text(record.name, sizeof record.name, its.name);
            }
        }
        return index;
    }

    bool save_state(std::vector<char>& bytes) override
    {
        Steinberg::MemoryStream stream;
        const tresult result = component_->getState(&stream);
        if (result == Steinberg::kNotImplemented) {
            return false;
        }
        if (result != kResultOk) {
            throw std::runtime_error("the plugin could not save its state");
        }
        const auto size = static_cast<std::size_t>(std::max<Steinberg::TSize>(stream.getSize(), 0));
        if (size > Sandbox::max_state_bytes) {
            throw std::runtime_error("the plugin's state is too large");
        }
        bytes.assign(stream.getData(), stream.getData() + size);
        return true;
    }

    void load_state(const std::vector<char>& bytes) override
    {
        std::vector<char> copy = bytes;
        Steinberg::MemoryStream stream(copy.data(), static_cast<Steinberg::TSize>(copy.size()));
        if (component_->setState(&stream) != kResultOk) {
            throw std::runtime_error("the plugin refused its state");
        }
        // Values sent before are gone; the controller learns the new ones.
        for (std::size_t n = 0; n < parameters_.size(); ++n) {
            sent_changed_[n].store(false, std::memory_order_relaxed);
            edited_changed_[n].store(false, std::memory_order_relaxed);
        }
        if (controller_ != nullptr) {
            stream.seek(0, Steinberg::IBStream::kIBSeekSet, nullptr);
            (void)controller_->setComponentState(&stream);
        }
    }

    // ---- Audio thread ----

    bool start_processing() noexcept override
    {
        // Most plugins have nothing to say here; only a failure refuses.
        return processor_->setProcessing(true) != Steinberg::kInternalError;
    }

    void stop_processing() noexcept override { (void)processor_->setProcessing(false); }

    // VST3 has no call for it: a plugin clears what it holds when processing stops.
    void reset() noexcept override
    {
        (void)processor_->setProcessing(false);
        (void)processor_->setProcessing(true);
    }

    void process(std::uint32_t frames, float* const in[2], float* const out[2],
                 const float* const* sidechain, const PluginEvent* events,
                 std::uint32_t event_count,
                 std::span<const engine::PluginTransport> transport) noexcept override
    {
        if (!transport.empty()) {
            // The format tells it once a block: what changes in it comes with the next one.
            tell(transport.front());
        }
        if (sidechain_ >= 0) {
            const std::vector<float*>& channels =
                inputs_[static_cast<std::size_t>(sidechain_)].pointers;
            fill_sidechain(channels.data(), channels.size(), sidechain, frames);
        }
        if (!input_buffers_.empty()) {
            point_at_shared(inputs_[0], input_buffers_[0], in);
        }
        point_at_shared(outputs_[0], output_buffers_[0], out);
        const std::uint32_t count = std::min(event_count, Sandbox::event_capacity);
        order_by_time(events, count, frames, order_.data());
        fill_events(frames, events, count);

        vst::ProcessData data{};
        data.processMode = mode_;
        data.symbolicSampleSize = vst::kSample32;
        data.numSamples = static_cast<int32>(frames);
        data.numInputs = static_cast<int32>(input_buffers_.size());
        data.numOutputs = static_cast<int32>(output_buffers_.size());
        data.inputs = input_buffers_.empty() ? nullptr : input_buffers_.data();
        data.outputs = output_buffers_.data();
        data.inputParameterChanges = &changes_;
        data.outputParameterChanges = &out_changes_;
        data.inputEvents = events_;
        data.outputEvents = out_events_;
        data.processContext = &context_;
        if (processor_->process(data) != kResultOk) {
            std::fill_n(out[0], frames, 0.0f);
            std::fill_n(out[1], frames, 0.0f);
            silence_further(frames);
            return;
        }
        hear_outputs();
        // A mono output plays on both sides (TRK-4).
        if (output_buffers_[0].numChannels == 1) {
            std::copy_n(out[0], frames, out[1]);
        }
    }

    [[nodiscard]] std::vector<std::string> further_outputs() const override
    {
        std::vector<std::string> names;
        for (std::size_t n = 1; n < outputs_.size(); ++n) {
            names.push_back(outputs_[n].name);
        }
        return names;
    }

    [[nodiscard]] Channels further_output(std::size_t n) noexcept override
    {
        if (n + 1 >= outputs_.size() || outputs_[n + 1].pointers.empty()) {
            return {};
        }
        const std::vector<float*>& channels = outputs_[n + 1].pointers;
        return {channels[0], channels[channels.size() > 1 ? 1 : 0]};
    }

private:
    // The engine's value for a normalised one.
    static double engine_value(double normalized, int32 steps)
    {
        return steps > 0 ? std::round(normalized * steps) : normalized;
    }

    void set_up(const VST3::Hosting::PluginFactory& factory)
    {
        processor_ = Steinberg::FUnknownPtr<vst::IAudioProcessor>(component_);
        if (processor_ == nullptr) {
            throw std::runtime_error("the plugin does not process audio");
        }

        // Its controller: a class of its own, connected to the component, or
        // the component itself.
        Steinberg::TUID controller_id{};
        if (component_->getControllerClassId(controller_id) == kResultTrue) {
            controller_ =
                factory.createInstance<vst::IEditController>(VST3::UID::fromTUID(controller_id));
            if (controller_ != nullptr) {
                if (controller_->initialize(&host_) != kResultOk) {
                    controller_ = nullptr;
                    throw std::runtime_error("the plugin's controller failed to initialise");
                }
                separate_controller_ = true;
            }
        }
        if (controller_ == nullptr) {
            controller_ = Steinberg::FUnknownPtr<vst::IEditController>(component_);
        }
        if (separate_controller_) {
            component_link_ = Steinberg::FUnknownPtr<vst::IConnectionPoint>(component_);
            controller_link_ = Steinberg::FUnknownPtr<vst::IConnectionPoint>(controller_);
            if (component_link_ != nullptr && controller_link_ != nullptr) {
                component_link_->connect(controller_link_);
                controller_link_->connect(component_link_);
            } else {
                component_link_ = nullptr;
                controller_link_ = nullptr;
            }
        }
        if (controller_ != nullptr) {
            (void)controller_->setComponentHandler(&handler_);
            Steinberg::MemoryStream state;
            if (component_->getState(&state) == kResultOk) {
                state.seek(0, Steinberg::IBStream::kIBSeekSet, nullptr);
                (void)controller_->setComponentState(&state);
            }
        }

        set_up_buses();
        list_parameter_slots();
        map_controllers();
        map_expressions();
    }

    // Main thread: which parameter each controller on each channel moves (MID-41), for the
    // format has no other way for them; and which one picks a program.
    void map_controllers()
    {
        const Steinberg::FUnknownPtr<vst::IMidiMapping> mapping(controller_);
        for (std::size_t n = 0; n < controlled_.size(); ++n) {
            vst::ParamID id = vst::kNoParamId;
            const bool mapped =
                mapping != nullptr
                && mapping->getMidiControllerAssignment(
                       0, static_cast<Steinberg::int16>(n / controllers),
                       static_cast<vst::CtrlNumber>(n % controllers), id)
                       == kResultTrue;
            controlled_[n].store(mapped ? id : vst::kNoParamId, std::memory_order_relaxed);
        }
    }

    struct Moved {
        const ParameterSlot* slot = nullptr;
        double normalized = 0.0;
    };
    // Audio thread: what such a message does, if anything.
    [[nodiscard]] Moved moved_by(const PluginEvent& event) const noexcept
    {
        const engine::MidiMessage message{event.midi[0], event.midi[1], event.midi[2]};
        if (event.kind != PluginEvent::Kind::midi || !message.is_controller()) {
            return {};
        }
        if (message.is_program_change()) {
            const ParameterSlot* const slot = parameter(program_parameter_);
            return {slot, slot != nullptr && slot->steps > 0
                              ? std::min(1.0, static_cast<double>(message.data1) / slot->steps)
                              : message.data1 / 127.0};
        }
        std::size_t controller = message.data1;
        double value = message.data2 / 127.0;
        if (message.is_channel_pressure()) {
            controller = vst::kAfterTouch;
            value = message.data1 / 127.0;
        } else if (message.is_pitch_bend()) {
            controller = vst::kPitchBend;
            value = 0.5 + 0.5 * message.bend();
        }
        const vst::ParamID id = controlled_[message.channel() * controllers + controller].load(
            std::memory_order_relaxed);
        return {id != vst::kNoParamId ? parameter(id) : nullptr, value};
    }

    // Stereo main buses where the plugin takes them. The other outputs are on too, as a
    // track may take them at any time (PLG-60); the other inputs stay off, but for that of the
    // sidechain while there is one (activate()).
    void set_up_buses()
    {
        const int32 audio_in = component_->getBusCount(vst::kAudio, vst::kInput);
        const int32 audio_out = component_->getBusCount(vst::kAudio, vst::kOutput);
        if (audio_out < 1) {
            throw std::runtime_error("the plugin has no audio output");
        }
        std::vector<vst::SpeakerArrangement> in_arrangements(static_cast<std::size_t>(audio_in));
        std::vector<vst::SpeakerArrangement> out_arrangements(static_cast<std::size_t>(audio_out));
        for (int32 n = 0; n < audio_in; ++n) {
            (void)processor_->getBusArrangement(vst::kInput, n,
                                                in_arrangements[static_cast<std::size_t>(n)]);
        }
        for (int32 n = 0; n < audio_out; ++n) {
            (void)processor_->getBusArrangement(vst::kOutput, n,
                                                out_arrangements[static_cast<std::size_t>(n)]);
        }
        if (audio_in > 0) {
            in_arrangements[0] = vst::SpeakerArr::kStereo;
        }
        out_arrangements[0] = vst::SpeakerArr::kStereo;
        // A plugin that cannot take stereo keeps what it has.
        (void)processor_->setBusArrangements(in_arrangements.empty() ? nullptr : in_arrangements.data(),
                                             audio_in, out_arrangements.data(), audio_out);

        const auto read_buses = [&](vst::BusDirection direction, int32 count, std::vector<Bus>& buses,
                                    std::vector<vst::AudioBusBuffers>& buffers) {
            buses.assign(static_cast<std::size_t>(count), Bus{});
            buffers.assign(static_cast<std::size_t>(count), vst::AudioBusBuffers{});
            for (int32 n = 0; n < count; ++n) {
                vst::SpeakerArrangement arrangement = 0;
                (void)processor_->getBusArrangement(direction, n, arrangement);
                const auto index = static_cast<std::size_t>(n);
                buffers[index].numChannels = vst::SpeakerArr::getChannelCount(arrangement);
                vst::BusInfo info{};
                if (component_->getBusInfo(vst::kAudio, direction, n, info) == kResultOk) {
                    buses[index].name = vst::StringConvert::convert(info.name);
                    // The first input marked as a further one takes the sidechain.
                    if (direction == vst::kInput && sidechain_ < 0 && n > 0
                        && info.busType == vst::kAux && buffers[index].numChannels > 0) {
                        sidechain_ = n;
                    }
                }
                (void)component_->activateBus(vst::kAudio, direction, n,
                                              n == 0 || direction == vst::kOutput);
            }
        };
        read_buses(vst::kInput, audio_in, inputs_, input_buffers_);
        read_buses(vst::kOutput, audio_out, outputs_, output_buffers_);
        for (int32 n = 0; n < component_->getBusCount(vst::kEvent, vst::kInput); ++n) {
            (void)component_->activateBus(vst::kEvent, vst::kInput, n, n == 0);
        }
    }

    void list_parameter_slots()
    {
        parameters_.clear();
        if (controller_ != nullptr) {
            for (int32 n = 0; n < controller_->getParameterCount(); ++n) {
                vst::ParameterInfo info{};
                if (controller_->getParameterInfo(n, info) == kResultOk) {
                    parameters_.push_back({info.id, std::max(info.stepCount, 0)});
                    if ((info.flags & vst::ParameterInfo::kIsProgramChange) != 0
                        && program_parameter_ == vst::kNoParamId) {
                        program_parameter_ = info.id;
                    }
                }
            }
        }
        std::ranges::sort(parameters_, {}, &ParameterSlot::id);
        sent_ = std::make_unique<std::atomic<double>[]>(parameters_.size());
        sent_changed_ = std::make_unique<std::atomic<bool>[]>(parameters_.size());
        edited_ = std::make_unique<std::atomic<double>[]>(parameters_.size());
        edited_changed_ = std::make_unique<std::atomic<bool>[]>(parameters_.size());
    }

    // Room for every channel of every bus.
    static void make_room(std::vector<Bus>& buses, std::vector<vst::AudioBusBuffers>& buffers,
                          std::uint32_t frames)
    {
        for (std::size_t n = 0; n < buses.size(); ++n) {
            const auto channels = static_cast<std::size_t>(std::max(buffers[n].numChannels, 0));
            buses[n].storage.assign(channels, std::vector<float>(frames, 0.0f));
            buses[n].pointers.clear();
            for (std::vector<float>& channel : buses[n].storage) {
                buses[n].pointers.push_back(channel.data());
            }
            buffers[n].channelBuffers32 = buses[n].pointers.empty() ? nullptr : buses[n].pointers.data();
            buffers[n].silenceFlags = 0;
        }
    }

    static void point_at_shared(Bus& bus, const vst::AudioBusBuffers& buffer,
                                float* const memory[2]) noexcept
    {
        const auto channels = std::min<std::size_t>(
            static_cast<std::size_t>(std::max(buffer.numChannels, 0)), 2);
        for (std::size_t c = 0; c < channels; ++c) {
            bus.pointers[c] = memory[c];
        }
    }

    // Main thread: the controller says its user did this.
    void edited(PluginEdit::Kind kind, vst::ParamID id, double normalized)
    {
        const ParameterSlot* const slot = parameter(id);
        if (slot == nullptr) {
            return;
        }
        if (std::this_thread::get_id() != main_thread_) {
            // It must not, but some do: the main thread asks for the values.
            values_changed_.store(true, std::memory_order_release);
            return;
        }
        const auto index = static_cast<std::size_t>(slot - parameters_.data());
        if (kind == PluginEdit::Kind::value) {
            // It is for the host to tell the processor. What the controller was
            // still to hear is older than this.
            sent_changed_[index].store(false, std::memory_order_relaxed);
            edited_[index].store(std::clamp(normalized, 0.0, 1.0), std::memory_order_relaxed);
            edited_changed_[index].store(true, std::memory_order_release);
            any_edited_.store(true, std::memory_order_release);
        }
        add_edit(kind, id, engine_value(normalized, slot->steps));
    }

    void collect_edits() override
    {
        if (!values_changed_.exchange(false, std::memory_order_acq_rel) || controller_ == nullptr) {
            return;
        }
        for (const ParameterSlot& each : parameters_) {
            add_edit(PluginEdit::Kind::reported, each.id,
                     engine_value(controller_->getParamNormalized(each.id), each.steps));
        }
    }

    // Audio thread: the controller is to hear the last value the plugin gave each
    // parameter in the block, such as a meter's.
    void hear_outputs() noexcept
    {
        for (int32 n = 0; n < out_changes_.getParameterCount(); ++n) {
            vst::IParamValueQueue* const queue = out_changes_.getParameterData(n);
            const ParameterSlot* const slot = parameter(queue->getParameterId());
            int32 offset = 0;
            vst::ParamValue value = 0.0;
            if (slot != nullptr && queue->getPointCount() > 0
                && queue->getPoint(queue->getPointCount() - 1, offset, value) == kResultTrue) {
                tell_later(*slot, value);
            }
        }
    }

    // Audio thread: the controller is to hear this value.
    void tell_later(const ParameterSlot& slot, double normalized) noexcept
    {
        const auto index = static_cast<std::size_t>(&slot - parameters_.data());
        sent_[index].store(normalized, std::memory_order_relaxed);
        sent_changed_[index].store(true, std::memory_order_release);
    }

    const ParameterSlot* parameter(vst::ParamID id) const noexcept
    {
        const auto found = std::ranges::lower_bound(parameters_, id, {}, &ParameterSlot::id);
        return found != parameters_.end() && found->id == id ? &*found : nullptr;
    }

    // The block's events and parameter changes, in order of time.
    void fill_events(std::uint32_t frames, const PluginEvent* events, std::uint32_t count) noexcept
    {
        events_->clear();
        out_events_->clear();
        changes_.clear();
        out_changes_.clear();
        // What the user did in the editor comes first. Between the two passes
        // another edit may come: that one waits for the next block.
        edits_in_block_ = 0;
        if (any_edited_.exchange(false, std::memory_order_acq_rel)) {
            for (std::size_t n = 0; n < parameters_.size(); ++n) {
                if (!edited_changed_[n].load(std::memory_order_relaxed)) {
                    continue;
                }
                if (edits_in_block_ == edit_order_.size()
                    || !changes_.count_point(parameters_[n].id)) {
                    any_edited_.store(true, std::memory_order_release);
                    break;
                }
                edit_order_[edits_in_block_++] = n;
            }
        }
        for (std::uint32_t n = 0; n < count; ++n) {
            const PluginEvent& event = events[order_[n]];
            if (event.kind == PluginEvent::Kind::param_value && parameter(event.id) != nullptr) {
                (void)changes_.count_point(event.id);
            } else if (const Moved moved = moved_by(event); moved.slot != nullptr) {
                (void)changes_.count_point(moved.slot->id);
            }
        }
        changes_.lay_out();
        for (std::size_t n = 0; n < edits_in_block_; ++n) {
            const std::size_t index = edit_order_[n];
            if (edited_changed_[index].exchange(false, std::memory_order_acquire)) {
                changes_.add_point(parameters_[index].id, 0,
                                   edited_[index].load(std::memory_order_relaxed));
            }
        }
        for (std::uint32_t n = 0; n < count; ++n) {
            const PluginEvent& event = events[order_[n]];
            const auto offset = static_cast<int32>(std::min(event.offset, frames - 1));
            switch (event.kind) {
            case PluginEvent::Kind::note_on:
                add_note(true, offset, event.note_id, event.channel, event.key,
                         static_cast<float>(event.value), event.port, event.tune);
                break;
            case PluginEvent::Kind::note_off:
            case PluginEvent::Kind::note_choke:
                add_note(false, offset, event.note_id, event.channel, event.key,
                         static_cast<float>(event.value), event.port);
                break;
            case PluginEvent::Kind::midi:
                if (const Moved moved = moved_by(event); moved.slot != nullptr) {
                    changes_.add_point(moved.slot->id, offset, moved.normalized);
                    tell_later(*moved.slot, moved.normalized);
                } else {
                    add_midi_note(offset, event);
                }
                break;
            case PluginEvent::Kind::param_value:
                if (event.id - first_of_notes < of_notes_.size()) {
                    set_of_notes(offset, event.id - first_of_notes, event.value);
                } else if (const ParameterSlot* slot = parameter(event.id); slot != nullptr) {
                    const double value = slot->steps > 0 ? event.value / slot->steps : event.value;
                    const double normalized = std::clamp(value, 0.0, 1.0);
                    changes_.add_point(slot->id, offset, normalized);
                    tell_later(*slot, normalized);
                }
                break;
            case PluginEvent::Kind::note_expression:
                add_expression(offset, event);
                break;
            case PluginEvent::Kind::param_mod: // only these take it in this format
                if (Playing* const note = playing(event.note_id);
                    note != nullptr && event.id - first_of_notes < of_notes_.size()) {
                    note->moved[event.id - first_of_notes] = event.value;
                    tell_of_note(offset, *note, event.id - first_of_notes);
                }
                break;
            }
        }
    }

    // ---- What single notes have (MPE-5, MPE-6) ----

    // Of each note, and moved for each: as parameters, which the format has not. The engine
    // knows them by ids from here on, which no parameter of a plugin may have.
    static constexpr std::uint32_t first_of_notes = 0xFFFF'FF00;
    static constexpr std::size_t its_volume = 0;
    static constexpr std::size_t its_pan = 1;
    static constexpr std::size_t its_tuning = 2;
    struct OfNote {
        const char* name;
        double min;
        double max;
        std::atomic<double> base{0.0}; // of every note
    };
    std::array<OfNote, 3> of_notes_{{{"Each note's volume (dB)", -60.0, 12.0},
                                     {"Each note's pan", -100.0, 100.0},
                                     {"Each note's tuning (semitones)", -48.0, 48.0}}};
    [[nodiscard]] bool has_of_note(std::size_t which) const noexcept
    {
        return which == its_volume ? has_volume_ : which == its_pan ? has_pan_ : tunes_notes_;
    }

    // The notes that were started, by their ids; the last ones, for none says when it has died
    // away.
    struct Playing {
        std::int32_t id = -1;
        bool held = false;
        double tune = 0.0; // in semitones, with its bend
        std::array<double, 3> moved{}; // by modulation, from the base
    };
    std::array<Playing, 256> playing_{};
    [[nodiscard]] Playing* playing(std::int32_t id) noexcept
    {
        Playing& its = playing_[static_cast<std::uint32_t>(id) % playing_.size()];
        return id >= 0 && its.id == id ? &its : nullptr;
    }

    void set_of_notes(int32 offset, std::size_t which, double value) noexcept
    {
        of_notes_[which].base.store(value, std::memory_order_relaxed);
        for (const Playing& note : playing_) {
            if (note.held) {
                tell_of_note(offset, note, which);
            }
        }
    }

    void tell_of_note(int32 offset, const Playing& note, std::size_t which) noexcept
    {
        if (!has_of_note(which)) {
            return;
        }
        const OfNote& its = of_notes_[which];
        const double value = std::clamp(
            its.base.load(std::memory_order_relaxed) + note.moved[which], its.min, its.max);
        vst::Event event{};
        event.sampleOffset = offset;
        event.flags = vst::Event::kIsLive;
        switch (which) {
        case its_volume: // as gains up to 4
            add_value(event, note.id, vst::kVolumeTypeID,
                      value <= its.min ? 0.0 : std::pow(10.0, value / 20.0) / 4.0);
            break;
        case its_pan:
            add_value(event, note.id, vst::kPanTypeID, 0.5 + value / 200.0);
            break;
        default:
            add_value(event, note.id, vst::kTuningTypeID, 0.5 + (note.tune + value) / 240.0);
            break;
        }
    }

    void add_note(bool on, int32 offset, std::int32_t note_id, std::int16_t channel,
                  std::int16_t key, float velocity, std::int16_t port,
                  double tune = 0.0) noexcept
    {
        if (key < 0 || key > 127) {
            return;
        }
        vst::Event event{};
        event.busIndex = std::max<int32>(port, 0);
        event.sampleOffset = offset;
        event.ppqPosition = 0.0;
        event.flags = vst::Event::kIsLive;
        const auto pitch = static_cast<Steinberg::int16>(key);
        const auto on_channel = static_cast<Steinberg::int16>(std::clamp<int>(channel, 0, 15));
        if (on) {
            event.type = vst::Event::kNoteOnEvent;
            event.noteOn = {};
            event.noteOn.channel = on_channel;
            event.noteOn.pitch = pitch;
            event.noteOn.velocity = velocity;
            event.noteOn.noteId = note_id;
            if (!tunes_notes_) {
                event.noteOn.tuning = static_cast<float>(100.0 * tune); // in cents
            }
        } else {
            event.type = vst::Event::kNoteOffEvent;
            event.noteOff = {};
            event.noteOff.channel = on_channel;
            event.noteOff.pitch = pitch;
            event.noteOff.velocity = velocity;
            event.noteOff.noteId = note_id;
        }
        (void)events_->addEvent(event);
        if (note_id < 0) {
            return;
        }
        if (!on) {
            if (Playing* const note = playing(note_id)) {
                note->held = false;
            }
            return;
        }
        Playing& note = playing_[static_cast<std::uint32_t>(note_id) % playing_.size()];
        note = {.id = note_id, .held = true, .tune = tune, .moved = {}};
        for (std::size_t n = 0; n < of_notes_.size(); ++n) {
            if (of_notes_[n].base.load(std::memory_order_relaxed) != 0.0
                || (n == its_tuning && tune != 0.0)) {
                tell_of_note(offset, note, n);
            }
        }
    }

    // An event for the note `note_id`, otherwise as `like`.
    void add_value(const vst::Event& like, std::int32_t note_id, vst::NoteExpressionTypeID type,
                   double value) noexcept
    {
        vst::Event event = like;
        event.type = vst::Event::kNoteExpressionValueEvent;
        event.noteExpressionValue = {};
        event.noteExpressionValue.typeId = type;
        event.noteExpressionValue.noteId = note_id;
        event.noteExpressionValue.value = std::clamp(value, 0.0, 1.0);
        (void)events_->addEvent(event);
    }

    // What a single note has (MPE-5, MPE-6), by what the plugin has for it.
    void add_expression(int32 offset, const PluginEvent& of) noexcept
    {
        vst::Event event{};
        event.busIndex = std::max<int32>(of.port, 0);
        event.sampleOffset = offset;
        event.flags = vst::Event::kIsLive;
        switch (of.id) {
        case engine::expression_tuning:
            if (Playing* const note = playing(of.note_id)) {
                note->tune = of.value;
                tell_of_note(offset, *note, its_tuning);
            }
            break;
        case engine::expression_volume:
            if (has_volume_) {
                add_value(event, of.note_id, vst::kVolumeTypeID, of.value / 4.0);
            }
            break;
        case engine::expression_pan:
            if (has_pan_) {
                add_value(event, of.note_id, vst::kPanTypeID, of.value);
            }
            break;
        case engine::expression_slide:
            if (slide_) {
                add_value(event, of.note_id, *slide_, of.value);
            }
            break;
        case engine::expression_pressure:
            if (pressure_) {
                add_value(event, of.note_id, *pressure_, of.value);
            } else if (of.key >= 0) {
                event.type = vst::Event::kPolyPressureEvent;
                event.polyPressure = {};
                event.polyPressure.channel =
                    static_cast<Steinberg::int16>(std::clamp<int>(of.channel, 0, 15));
                event.polyPressure.pitch = of.key;
                event.polyPressure.pressure = static_cast<float>(of.value);
                event.polyPressure.noteId = of.note_id;
                (void)events_->addEvent(event);
            }
            break;
        default:
            break;
        }
    }

    // Which note expressions the plugin has on its first input for notes, and which of them
    // it means a key's pressure and the finger's way along it to move.
    void map_expressions()
    {
        const Steinberg::FUnknownPtr<vst::INoteExpressionController> expressions(controller_);
        const int32 count = expressions ? expressions->getNoteExpressionCount(0, 0) : 0;
        bool bright = false;
        for (int32 n = 0; n < count; ++n) {
            vst::NoteExpressionTypeInfo info{};
            if (expressions->getNoteExpressionInfo(0, 0, n, info) == kResultOk) {
                tunes_notes_ = tunes_notes_ || info.typeId == vst::kTuningTypeID;
                has_volume_ = has_volume_ || info.typeId == vst::kVolumeTypeID;
                has_pan_ = has_pan_ || info.typeId == vst::kPanTypeID;
                bright = bright || info.typeId == vst::kBrightnessTypeID;
            }
        }
        if (const Steinberg::FUnknownPtr<vst::INoteExpressionPhysicalUIMapping> mapping(
                controller_);
            mapping) {
            std::array<vst::PhysicalUIMap, 2> maps{
                vst::PhysicalUIMap{vst::kPUIPressure, vst::kInvalidTypeID},
                vst::PhysicalUIMap{vst::kPUIYMovement, vst::kInvalidTypeID}};
            vst::PhysicalUIMapList list{static_cast<Steinberg::uint32>(maps.size()), maps.data()};
            if (mapping->getPhysicalUIMapping(0, 0, list) == kResultOk) {
                const auto given = [](const vst::PhysicalUIMap& map) {
                    return map.noteExpressionTypeID != vst::kInvalidTypeID
                               ? std::optional(map.noteExpressionTypeID)
                               : std::nullopt;
                };
                pressure_ = given(maps[0]);
                slide_ = given(maps[1]);
            }
        }
        if (!slide_ && bright) {
            slide_ = vst::kBrightnessTypeID;
        }
    }

    // A MIDI note on or off, as a note with no id.
    void add_midi_note(int32 offset, const PluginEvent& event) noexcept
    {
        const unsigned status = event.midi[0] & 0xF0u;
        const auto channel = static_cast<std::int16_t>(event.midi[0] & 0x0Fu);
        const auto key = static_cast<std::int16_t>(event.midi[1] & 0x7Fu);
        const float velocity = static_cast<float>(event.midi[2] & 0x7Fu) / 127.0f;
        if (status == 0x90u && velocity > 0.0f) {
            add_note(true, offset, -1, channel, key, velocity, event.port);
        } else if (status == 0x80u || status == 0x90u) {
            add_note(false, offset, -1, channel, key, velocity, event.port);
        }
    }

    // Tells the controller the values sent to the plugin since it last heard. Not
    // while the user holds the control: it stays where they have it.
    void tell_controller()
    {
        for (std::size_t n = 0; n < parameters_.size(); ++n) {
            if (sent_changed_[n].load(std::memory_order_relaxed) && !held(parameters_[n].id)
                && sent_changed_[n].exchange(false, std::memory_order_acquire)) {
                (void)controller_->setParamNormalized(parameters_[n].id,
                                                      sent_[n].load(std::memory_order_relaxed));
            }
        }
    }

    void tear_down() noexcept
    {
        if (component_link_ != nullptr && controller_link_ != nullptr) {
            component_link_->disconnect(controller_link_);
            controller_link_->disconnect(component_link_);
        }
        component_link_ = nullptr;
        controller_link_ = nullptr;
        if (controller_ != nullptr) {
            (void)controller_->setComponentHandler(nullptr);
        }
        if (separate_controller_ && controller_ != nullptr) {
            (void)controller_->terminate();
        }
        controller_ = nullptr;
        processor_ = nullptr;
        if (component_ != nullptr) {
            (void)component_->terminate();
        }
        component_ = nullptr;
    }

    vst::HostApplication& host_;
    const std::thread::id main_thread_ = std::this_thread::get_id();
    ComponentHandler handler_{
        [this](PluginEdit::Kind kind, vst::ParamID id, double value) { edited(kind, id, value); },
        [this] { request_restart(); },
        [this] { values_changed_.store(true, std::memory_order_release); },
        [this] {
            if (std::this_thread::get_id() == main_thread_) { // the only one it may say so on
                map_controllers();
            }
        }};
    PlugFrame frame_{work()};
    IPtr<vst::IComponent> component_;
    IPtr<vst::IAudioProcessor> processor_;
    IPtr<vst::IEditController> controller_;
    IPtr<vst::IConnectionPoint> component_link_;
    IPtr<vst::IConnectionPoint> controller_link_;
    bool separate_controller_ = false;

    std::vector<Bus> inputs_;
    int32 sidechain_ = -1; // the input that takes one
    bool tunes_notes_ = false; // by note expression
    bool has_volume_ = false;
    bool has_pan_ = false;
    std::optional<vst::NoteExpressionTypeID> pressure_;
    std::optional<vst::NoteExpressionTypeID> slide_;
    int32 mode_ = vst::kRealtime;
    std::vector<Bus> outputs_;
    std::vector<vst::AudioBusBuffers> input_buffers_;
    std::vector<vst::AudioBusBuffers> output_buffers_;
    void tell(const engine::PluginTransport& transport) noexcept
    {
        using Context = vst::ProcessContext;
        context_.state = Context::kTempoValid | Context::kTimeSigValid
                         | Context::kProjectTimeMusicValid | Context::kBarPositionValid
                         | Context::kCycleValid;
        if (transport.playing) {
            context_.state |= Context::kPlaying;
        }
        if (transport.loops) {
            context_.state |= Context::kCycleActive;
        }
        context_.projectTimeSamples = std::llround(transport.seconds * context_.sampleRate);
        context_.projectTimeMusic = transport.quarters;
        context_.barPositionMusic = transport.bar_start;
        context_.cycleStartMusic = transport.loop_start;
        context_.cycleEndMusic = transport.loop_end;
        context_.tempo = transport.bpm;
        context_.timeSigNumerator = transport.numerator;
        context_.timeSigDenominator = transport.denominator;
    }

    vst::ProcessContext context_{};

    // Sorted by id.
    std::vector<ParameterSlot> parameters_;
    // By channel, then controller: the control changes, pressure and pitch bend.
    static constexpr std::size_t controllers = vst::kCountCtrlNumber;
    std::array<std::atomic<vst::ParamID>, 16 * controllers> controlled_{};
    vst::ParamID program_parameter_ = vst::kNoParamId;
    std::unique_ptr<std::atomic<double>[]> sent_;
    std::unique_ptr<std::atomic<bool>[]> sent_changed_;
    // The other way: what the user set in the editor, for the plugin.
    std::unique_ptr<std::atomic<double>[]> edited_;
    std::unique_ptr<std::atomic<bool>[]> edited_changed_;
    std::atomic<bool> any_edited_{false};
    // The controller's values are to be asked for, as they changed by themselves.
    std::atomic<bool> values_changed_{false};

    IPtr<vst::EventList> events_;
    IPtr<vst::EventList> out_events_;
    ParameterChanges changes_;
    ParameterChanges out_changes_;
    std::vector<std::uint32_t> order_;
    // The parameters whose edits go into the block being put together.
    std::array<std::size_t, 256> edit_order_{};
    std::size_t edits_in_block_ = 0;
};

bool same_id(std::string_view a, std::string_view b)
{
    return std::ranges::equal(a, b, [](char x, char y) {
        return std::toupper(static_cast<unsigned char>(x)) == std::toupper(static_cast<unsigned char>(y));
    });
}

} // namespace

struct Vst3Host::Impl {
    // The SDK's host object ignores reference counting, so it lives here.
    vst::HostApplication host;
    std::map<fs::path, VST3::Hosting::Module::Ptr> modules;
};

Vst3Host::Vst3Host() : impl_(std::make_unique<Impl>()) {}

Vst3Host::~Vst3Host() = default;

std::unique_ptr<PluginInstance> Vst3Host::create(const fs::path& file, const std::string& id)
{
    auto found = impl_->modules.find(file);
    if (found == impl_->modules.end()) {
        std::string error;
        VST3::Hosting::Module::Ptr module = VST3::Hosting::Module::create(utf8(file), error);
        if (module == nullptr) {
            throw std::runtime_error("cannot load " + utf8(file) +
                                     (error.empty() ? std::string{} : ": " + error));
        }
        module->getFactory().setHostContext(&impl_->host);
        found = impl_->modules.emplace(file, std::move(module)).first;
    }
    const VST3::Hosting::PluginFactory& factory = found->second->getFactory();
    for (const VST3::Hosting::ClassInfo& info : factory.classInfos()) {
        if (info.category() == kVstAudioEffectClass && same_id(info.ID().toString(), id)) {
            return std::make_unique<Vst3Plugin>(impl_->host, factory, info);
        }
    }
    throw std::runtime_error("the module has no plugin " + id);
}

} // namespace evenflow::sandbox
