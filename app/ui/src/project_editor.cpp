// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/project_editor.hpp>

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <optional>

namespace evenflow::app {

ProjectEditor::ProjectEditor(engine::Project& project, engine::Engine& engine, Clock clock,
                             const EditLock* lock)
    : project_(project),
      engine_(engine),
      history_(project),
      hand_over_([this] { update_engine(); },
                 clock ? clock : Clock([] { return std::chrono::steady_clock::now(); })),
      lock_(lock),
      clock_(clock ? std::move(clock) : Clock([] { return std::chrono::steady_clock::now(); }))
{
}

std::string ProjectEditor::commit(EditName name, const std::function<std::string()>& make,
                                  Gesture gesture, Delivery delivery)
{
    if (!name.plays && holds_back()) {
        return EditLock::message;
    }
    follow_scenes();
    try {
        std::string refused = make();
        if (!refused.empty()) {
            return refused;
        }
        std::optional<engine::ProjectSnapshot> after = history_.unrecorded();
        if (after) {
            deliver(delivery);
            history_.add(std::move(name.text), gesture, std::move(*after));
        }
        return {};
    } catch (const engine::FrozenTrack&) { // FRZ-4
        take_back();
        return "The track is frozen. Unfreeze it to change its Devices, notes or Stretch.";
    } catch (...) {
        take_back();
        throw;
    }
}

void ProjectEditor::take_back()
{
    if (history_.revert()) {
        // The engine may have been given the edit, or part of it.
        hand_over_.later();
        engine_.update_tempo(project_);
    }
}

void ProjectEditor::update_engine()
{
    std::optional<engine::Project> other;
    for (const auto& [whose, heard] : heard_) {
        if (heard.differs()) {
            if (!other) {
                other.emplace(project_);
            }
            heard.change(*other);
        }
    }
    engine_.update(other ? *other : project_);
}

void ProjectEditor::follow_scenes()
{
    while (const std::optional<engine::SceneChange> change = engine_.take_scene_change()) {
        history_.set_unrecorded(change->tempo, change->time_signature);
    }
}

void ProjectEditor::deliver(Delivery delivery)
{
    switch (delivery.reach_) {
    case Delivery::Reach::document:
        hand_over_.soon(delivery.interval_, delivery.settle_);
        break;
    case Delivery::Reach::mixer:
        engine_.update_mixer(project_);
        break;
    case Delivery::Reach::tempo:
        engine_.update_tempo(project_);
        break;
    }
}

bool ProjectEditor::undo()
{
    if (holds_back()) {
        return false;
    }
    follow_scenes();
    if (!history_.undo()) {
        return false;
    }
    restored();
    return true;
}

bool ProjectEditor::redo()
{
    if (holds_back()) {
        return false;
    }
    follow_scenes();
    if (!history_.redo()) {
        return false;
    }
    restored();
    return true;
}

bool ProjectEditor::go_to(std::size_t position)
{
    if (holds_back()) {
        return false;
    }
    follow_scenes();
    if (!history_.go_to(position)) {
        return false;
    }
    restored();
    return true;
}

void ProjectEditor::restored()
{
    // One new render graph, as for any edit: what both documents hold keeps
    // its ids, so it plays on; plugins load and unload as the graph says.
    engine_.update_tempo(project_);
    engine::PluginHost& plugins = engine_.plugins();
    // A state is best put back while the plugin is in the other one, which may be before
    // the document is back, or after. Otherwise the plugin loads it once more.
    std::vector<const PluginChange*> states;
    for (const PluginChange& change : history_.plugins_to_restore()) {
        if (!change.parameter
            && !plugins.restore_state(change.device, change.in_b, change.state_after, false)) {
            states.push_back(&change);
        }
    }
    hand_over_.now();
    for (const PluginChange* const change : states) {
        (void)plugins.restore_state(change->device, change->in_b, change->state_after, true);
    }
    if (!states.empty()) {
        hand_over_.now();
    }
    for (const PluginChange& change : history_.plugins_to_restore()) {
        if (change.parameter) {
            plugins.restore_parameter(change.device, change.in_b, *change.parameter, change.after);
        }
        hands_[change.device].sent = clock_();
    }
}

namespace {

// Values that come without a hold belong together if they are no further apart than this,
// and may be the plugin's answer to what it was sent this long before.
constexpr std::chrono::milliseconds together{1000};

} // namespace

std::optional<bool> ProjectEditor::plugin_in_b(engine::DeviceId device) const
{
    const engine::Track* const track = project_.track_with(device);
    const auto* const plugin =
        track != nullptr ? track->device<engine::PluginDevice>(device) : nullptr;
    return plugin != nullptr ? std::optional(plugin->in_b) : std::nullopt;
}

void ProjectEditor::record_parameter(engine::DeviceId device, std::uint32_t parameter,
                                     double before, double after, Gesture gesture)
{
    const std::optional<bool> in_b = plugin_in_b(device);
    const auto info = engine_.plugins().parameter(device, parameter);
    if (!in_b || !info) {
        return;
    }
    history_.record_plugin("Change " + info->name,
                           {.device = device,
                            .in_b = *in_b,
                            .parameter = parameter,
                            .before = before,
                            .after = after},
                           gesture, "Change Plugin Settings");
}

bool ProjectEditor::set_plugin_parameter(engine::DeviceId device, std::uint32_t parameter,
                                         double value, Gesture gesture)
{
    const auto before = engine_.plugins().parameter(device, parameter);
    if (!before || !engine_.plugins().set_parameter(device, parameter, value)) {
        return false;
    }
    hands_[device].sent = clock_();
    record_parameter(device, parameter, before->value, value, gesture);
    return true;
}

bool ProjectEditor::copy_plugin_state(engine::DeviceId device)
{
    if (holds_back()) {
        return true; // it has said why
    }
    engine::PluginHost& plugins = engine_.plugins();
    const std::optional<bool> in_b = plugin_in_b(device);
    const engine::PluginStates before = plugins.states_to_copy(device);
    if (!in_b || !plugins.copy_to_other_state(device)) {
        return false;
    }
    history_.record_plugin("Copy to the Other State",
                           {.device = device,
                            .in_b = !*in_b,
                            // One it was never in is the same.
                            .state_before = before.other ? before.other : before.present,
                            .state_after = plugins.other_state(device)});
    return true;
}

void ProjectEditor::load_plugin_state(engine::DeviceId device, const std::string& state,
                                      std::string name, Gesture gesture)
{
    engine::PluginHost& plugins = engine_.plugins();
    const std::optional<bool> in_b = plugin_in_b(device);
    if (!in_b) {
        return;
    }
    const std::optional<std::string> before = plugins.states_to_copy(device).present;
    (void)plugins.restore_state(device, *in_b, state, true);
    hand_over_.now();
    history_.record_plugin(std::move(name), {.device = device,
                                             .in_b = *in_b,
                                             .state_before = before,
                                             .state_after = state},
                           gesture);
}

void ProjectEditor::follow_plugin_edit(const engine::DevicePluginEdit& made)
{
    using Kind = engine::PluginEdit::Kind;
    PluginHand& hand = hands_[made.device];
    const std::uint32_t parameter = made.edit.parameter;
    if (made.edit.kind == Kind::begin) {
        // Several at once, as of a pad with two axes, are one gesture.
        if (hand.held.empty() || hand.held.contains(parameter)) {
            hand.gesture = Gesture::start();
        }
        hand.held.insert(parameter);
        hand.own.erase(parameter);
        return;
    }
    if (made.edit.kind == Kind::end) {
        hand.held.erase(parameter);
        return;
    }
    if (!hand.held.contains(parameter)) {
        const auto now = clock_();
        if (engine_.plugins().editor_state(made.device) == engine::PluginEditorState::closed
            || (hand.sent && now - *hand.sent < together)) {
            return;
        }
        if (hand.held.empty()
            && (!hand.last_loose || now - *hand.last_loose >= together || !hand.gesture)) {
            hand.gesture = Gesture::start();
        }
        hand.last_loose = now;
    }
    // Moved while a performance is recorded, it is that, and no edit (REC-4).
    const engine::PluginParameterDestination moved{made.device, parameter};
    if (engine_.recorder().state().now && project_.has(moved)) {
        if (engine_.controllers().held(moved) == nullptr) {
            hand.own.erase(parameter);
        }
        const double own = hand.own.try_emplace(parameter, made.before).first->second;
        engine_.controllers().take_over(moved, made.edit.value);
        (void)engine_.plugins().set_parameter(made.device, parameter, own);
        return;
    }
    record_parameter(made.device, parameter, made.before, made.edit.value, hand.gesture);
}

} // namespace evenflow::app
