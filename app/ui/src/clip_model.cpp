// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/clip_model.hpp>

#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/stretch.hpp>
#include <evenflow/engine/timeline_edit.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <filesystem>
#include <limits>
#include <locale>
#include <span>
#include <sstream>
#include <utility>

namespace evenflow::app {

namespace {

std::string tempo_from_text(engine::TempoFrom from, bool sure)
{
    using enum engine::TempoFrom;
    std::string text;
    switch (from) {
    case unknown: return {};
    case file: text = "as its file says"; break;
    case loop: text = "as a loop"; break;
    case transients: text = "from its transients"; break;
    case length: text = "from its length"; break;
    case recording: text = "as recorded"; break;
    case user: text = "as set"; break;
    }
    return "Tempo: " + text + (sure ? "" : ", not sure");
}

using clip_region::Region;
using engine::Tick;

// How a stretched clip's ticks and its file's frames correspond. Needs audio.
engine::AnchorMap anchor_map(const engine::AudioClip& clip)
{
    return {clip.anchors, 1.0,
            engine::frames_per_tick(clip.audio->sample_rate(), clip.source_tempo)};
}

const char* const could_not = "That cannot be done to this clip.";
const char* const offline_message =
    "This clip's file is offline. Link the file to change that.";

std::string format_tempo(engine::Tempo tempo)
{
    const std::int32_t hundredths = tempo.hundredths_of_bpm();
    const std::int32_t cents = hundredths % 100;
    return std::to_string(hundredths / 100) + (cents < 10 ? ".0" : ".") + std::to_string(cents);
}

// The tick where a stretched clip's file ends.
Tick file_end_tick(engine::AudioClip clip)
{
    clip.end_tick.reset();
    return clip.region_end_tick();
}

// As long as a MIDI clip can be made: far more than anyone plays, and short
// of what a slip of the keyboard asks for.
constexpr Tick max_midi_bars = 9999;

// Whether the clip plays by its Anchors.
bool by_ticks(const engine::AudioClip& clip)
{
    return clip.stretch && !clip.anchors.empty();
}


// Where a stretched clip's audio sits and what plays of it: what an Anchor
// edit changes, applied to the Project together.
struct Layout {
    std::vector<engine::Anchor> anchors;
    engine::Tempo source_tempo;
    Tick start = 0;
    std::optional<Tick> end;
    bool loop = false;
    std::optional<Tick> loop_start;
    std::optional<Tick> loop_length;
};

Layout layout_of(const engine::AudioClip& clip)
{
    return {clip.anchors, clip.source_tempo, clip.start_tick, clip.end_tick,
            clip.loop,    clip.loop_start,   clip.loop_length};
}

// The tempo, in BPM, that Anchors imply: the file's frames between the first
// and last against the ticks between them. Not rounded to a Tempo.
double implied_bpm(std::span<const engine::Anchor> anchors, std::uint32_t sample_rate)
{
    const auto frames = static_cast<double>(anchors.back().sample - anchors.front().sample);
    const auto ticks = static_cast<double>(anchors.back().tick - anchors.front().tick);
    return 60.0 * sample_rate * ticks
           / (static_cast<double>(engine::ticks_per_quarter_note) * frames);
}

double implied_bpm_of(const engine::AudioClip& clip)
{
    return clip.anchors.size() < 2 ? clip.source_tempo.bpm()
                                   : implied_bpm(clip.anchors, clip.audio->sample_rate());
}

// The tempo at which one tick lasts `frames_per_tick` frames.
engine::Tempo tempo_of(double frames_per_tick, std::uint32_t sample_rate)
{
    return engine::Tempo::from_bpm(60.0 * sample_rate
                                   / (frames_per_tick
                                      * static_cast<double>(engine::ticks_per_quarter_note)));
}

// Whether `layout` can be given to the Project: the Anchors are valid for the
// file and the region starts before it ends.
bool fits(const engine::AudioClip& clip, Layout layout)
{
    if (!engine::valid_anchors(layout.anchors, clip.audio->frames()) || layout.start < 0) {
        return false;
    }
    engine::AudioClip trial = clip;
    trial.anchors = std::move(layout.anchors);
    trial.end_tick = layout.end;
    return layout.start < trial.region_end_tick();
}

// Gives the Project `layout`, which fits(). With two Anchors or more the
// source tempo is the one they imply.
void apply_layout(engine::Project& project, engine::ClipId clip, Layout layout,
                  std::uint32_t sample_rate)
{
    if (layout.anchors.size() >= 2) {
        layout.source_tempo = engine::Tempo::from_bpm(implied_bpm(layout.anchors, sample_rate));
    }
    project.set_clip_anchors(clip, std::move(layout.anchors));
    project.set_clip_source_tempo(clip, layout.source_tempo);
    project.set_clip_tick_region(clip, layout.start, layout.end);
    project.set_clip_loop(clip, layout.loop, layout.loop_start, layout.loop_length);
}

// "120", "90.5 BPM": a tempo Evenflow can have, in BPM.
std::optional<double> parse_tempo(std::string text)
{
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.pop_back();
    }
    if (text.size() >= 3) {
        std::string tail = text.substr(text.size() - 3);
        std::ranges::transform(tail, tail.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (tail == "bpm") {
            text.resize(text.size() - 3);
        }
    }
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    double bpm = 0.0;
    char extra = 0;
    if (!(in >> bpm) || (in >> std::ws, in.get(extra)) || !std::isfinite(bpm)) {
        return std::nullopt;
    }
    return bpm;
}

bool is_tempo(double bpm)
{
    const double hundredths = std::round(bpm * 100.0);
    return hundredths >= engine::Tempo::min_hundredths_of_bpm
           && hundredths <= engine::Tempo::max_hundredths_of_bpm;
}

// Scales a position in ticks.
Tick scaled(Tick tick, double factor)
{
    return static_cast<Tick>(std::llround(static_cast<double>(tick) * factor));
}

const char* const need_stretch = "Turn Stretch on to edit Anchors.";
const char* const no_such_anchor = "There is no such Anchor.";
const char* const cannot_there = "That cannot be done there.";

} // namespace

std::string audio_file_patterns()
{
    std::string patterns;
    for (const char* extension : {"wav", "wave", "aif", "aiff", "flac", "ogg", "oga", "mp3"}) {
        std::string upper = extension;
        std::ranges::transform(upper, upper.begin(), [](unsigned char c) {
            return static_cast<char>(std::toupper(c));
        });
        patterns += (patterns.empty() ? "*." : ";*.") + std::string(extension) + ";*." + upper;
    }
    return patterns;
}

const std::vector<engine::TimeSignature>& time_signature_choices()
{
    static const std::vector<engine::TimeSignature> choices{
        {2, 4}, {3, 4}, {4, 4}, {5, 4}, {6, 4}, {7, 4},
        {3, 8}, {5, 8}, {6, 8}, {7, 8}, {9, 8}, {12, 8}};
    return choices;
}

std::string time_signature_name(const engine::TimeSignature& signature)
{
    return std::to_string(signature.numerator) + "/" + std::to_string(signature.denominator);
}

ClipModel::ClipModel(ProjectSession& session, GroovesModel& grooves)
    : session_(session), grooves_(grooves)
{
}

std::optional<ClipModel::Place> ClipModel::find(const Target& target) const
{
    if (target.project != session_.generation()) {
        return std::nullopt;
    }
    return session_.project().find_clip(target.clip);
}

engine::TimeSignature ClipModel::signature_of(const Place& place) const
{
    const auto& own = place.basics().time_signature;
    return own.value_or(session_.project().time_signature());
}

bool ClipModel::musical(const Place& place)
{
    return place.midi != nullptr || by_ticks(*place.audio);
}

Region ClipModel::region_of(const Place& place) const
{
    if (place.midi != nullptr) {
        const engine::MidiClip& clip = *place.midi;
        return {.start = clip.start,
                .end = clip.end,
                .limit = clip.length,
                .loop = clip.loop,
                .loop_start = clip.loop_start,
                .loop_length = clip.loop_length};
    }
    const engine::AudioClip& clip = *place.audio;
    if (!by_ticks(clip)) {
        Region region{.start = static_cast<std::int64_t>(clip.start),
                      .limit = clip.audio ? static_cast<std::int64_t>(clip.audio->frames()) : 0};
        if (clip.end) {
            region.end = static_cast<std::int64_t>(*clip.end);
        }
        return region;
    }
    // The end may go as far as the bar the file ends in: a loop recorded a
    // little short can then still be a whole number of bars, with silence for
    // what is missing.
    const Tick file_end = file_end_tick(clip);
    const Tick bar = signature_of(place).ticks_per_bar();
    const Tick limit = std::max<Tick>((file_end + bar - 1) / bar * bar, clip.end_tick.value_or(0));
    Region region{.start = clip.start_tick,
                  .end = clip.end_tick,
                  .limit = limit,
                  .loop = clip.loop,
                  .loop_start = clip.loop_start,
                  .loop_length = clip.loop_length};
    if (!region.end && file_end != limit) {
        region.end = file_end;
    }
    return region;
}

void ClipModel::apply(const Place& place, const Region& region)
{
    engine::Project& project = session_.project();
    const engine::ClipId id = place.id();
    if (place.midi != nullptr) {
        if (region.limit > place.midi->length) {
            project.set_midi_clip_length(id, region.limit);
        }
        project.set_midi_clip_region(id, region.start, region.end);
        project.set_midi_clip_loop(id, region.loop, region.loop_start,
                                   region.loop_length);
        return;
    }
    const engine::AudioClip& clip = *place.audio;
    if (!by_ticks(clip)) {
        std::optional<std::size_t> end;
        if (region.end_or_limit() != region.limit) {
            end = static_cast<std::size_t>(region.end_or_limit());
        }
        project.set_clip_region(id, static_cast<std::size_t>(region.start), end);
        return;
    }
    // An end where the file ends stays where the file ends.
    std::optional<Tick> end = region.end_or_limit();
    if (*end == file_end_tick(clip)) {
        end.reset();
    }
    project.set_clip_tick_region(id, region.start, end);
    project.set_clip_loop(id, region.loop, region.loop_start, region.loop_length);
}

ClipModel::View ClipModel::view() const
{
    View view;
    const auto selected = session_.grid().selected_clip();
    const auto found = selected ? session_.project().find_clip(*selected) : std::nullopt;
    if (!found) {
        return view;
    }
    const Place& place = *found;
    const engine::Track& track = session_.project().track(place.track);

    const auto common = [&view](const auto& clip) {
        view.name = clip.name;
        view.colour = clip.colour;
        view.active = clip.active;
        view.launch_mode = clip.launch_mode;
        view.legato = clip.legato;
        view.velocity_to_volume = clip.velocity_to_volume;
        view.next_action = clip.next_action;
        view.launch_quantization = clip.launch_quantization;
        view.time_signature = clip.time_signature;
        view.loop = clip.loop;
        view.target.clip = clip.id;
    };
    view.shown = true;
    view.selected = session_.grid().selected_clip_ids().size();
    view.midi = place.midi != nullptr;
    view.target.project = session_.generation();
    if (view.midi) {
        common(*place.midi);
    } else {
        common(*place.audio);
    }

    view.seen_colour = view.colour ? view.colour : track.colour;
    view.signature = signature_of(place);
    if (place.timeline != nullptr) {
        view.on_timeline = on_timeline(place);
    }

    if (place.audio != nullptr && place.audio->offline()) {
        // Nothing of the file is known, so no position is shown (AUD-50).
        const engine::AudioClip& clip = *place.audio;
        view.offline = true;
        view.file = engine::utf8_generic(clip.file);
        view.offline_reason = clip.fault ? clip.fault->message : "\"" + view.file + "\" is offline";
        view.can_loop = false;
        view.gain_db = clip.gain_db;
        view.declick = clip.declick;
        view.stretch = clip.stretch;
        view.stretch_mode = clip.stretch_mode;
        view.slices = clip.slices;
        view.transpose = clip.transpose;
        view.detune_cents = clip.detune_cents;
        view.preserve_formants = clip.preserve_formants;
        view.can_transpose = clip.can_transpose();
        return view;
    }
    const Region region = region_of(place);
    const engine::TimeSignature signature = signature_of(place);
    if (musical(place)) {
        view.start = clip_region::format_position(region.start, signature);
        view.end = clip_region::format_position(region.end_or_limit(), signature);
        view.loop_start = clip_region::format_position(region.loop_begin(), signature);
        view.loop_length = clip_region::format_length(region.loop_span(), signature);
    } else {
        const std::uint32_t rate = place.audio->audio ? place.audio->audio->sample_rate() : 1;
        view.start = clip_region::format_seconds(region.start, rate);
        view.end = clip_region::format_seconds(region.end_or_limit(), rate);
        view.can_loop = false;
    }
    if (view.midi) {
        return view;
    }

    const engine::AudioClip& clip = *place.audio;
    view.gain_db = clip.gain_db;
    view.declick = clip.declick;
    view.reversed = clip.reversed.has_value();
    view.stretch = clip.stretch;
    view.stretch_mode = clip.stretch_mode;
    view.slices = clip.slices;
    if (clip.stretch_mode == engine::StretchMode::slices && clip.groove) {
        view.groove = clip.groove;
        const engine::Groove* const its = session_.project().groove(clip.groove->groove);
        view.groove_name = its != nullptr ? its->name : std::string();
    }
    view.transpose = clip.transpose;
    view.detune_cents = clip.detune_cents;
    view.preserve_formants = clip.preserve_formants;
    view.can_transpose = clip.can_transpose();
    view.overview = clip.overview;
    view.transient_sensitivity = clip.transient_sensitivity;
    view.frames = clip.audio ? clip.audio->frames() : 0;
    if (clip.audio && clip.audio->frames() > 0) {
        const auto frames = static_cast<double>(clip.audio->frames());
        for (const std::size_t frame : engine::transients_of(clip)) {
            view.transients.push_back(
                {.frame = frame, .position = static_cast<double>(frame) / frames});
        }
        if (by_ticks(clip)) {
            const engine::AnchorMap map = anchor_map(clip);
            std::size_t hint = 0;
            const auto at = [&](Tick tick) {
                return map.frame_at(static_cast<double>(tick), hint) / frames;
            };
            const engine::TimeSignature anchor_signature = signature_of(place);
            for (const engine::Anchor& anchor : clip.anchors) {
                view.anchors.push_back(
                    {.tick = anchor.tick,
                     .sample = anchor.sample,
                     .position = static_cast<double>(anchor.sample) / frames,
                     .text = clip_region::format_position(anchor.tick, anchor_signature)});
            }
            view.source_tempo = format_tempo(clip.implied_tempo());
            view.tempo_from = tempo_from_text(clip.tempo_from, clip.tempo_sure);
            view.markers = {.start = at(region.start),
                            .end = at(region.end_or_limit()),
                            .loop_start = at(region.loop_begin()),
                            .loop_end = at(region.loop_begin() + region.loop_span())};
            if (clip.stretch_mode == engine::StretchMode::slices) {
                const Tick from = clip.loop ? std::min(region.start, region.loop_begin())
                                            : region.start;
                const Tick to = clip.loop ? region.loop_begin() + region.loop_span()
                                          : region.end_or_limit();
                view.cuts = {at(from)};
                if (const Tick step = engine::ticks_of(clip.slices.cut_at); step > 0) {
                    for (Tick tick = (from / step + 1) * step; tick < to; tick += step) {
                        view.cuts.push_back(at(tick));
                    }
                } else {
                    for (const View::Transient& each : view.transients) {
                        if (each.position > at(from) && each.position < at(to)) {
                            view.cuts.push_back(each.position);
                        }
                    }
                }
                view.cuts.push_back(at(to));
            }
        } else {
            view.markers.start = static_cast<double>(region.start) / frames;
            view.markers.end = static_cast<double>(region.end_or_limit()) / frames;
        }
        if (const auto at = session_.grid().place_playing(clip.id)) {
            std::size_t hint = 0;
            view.playing = std::clamp(
                (by_ticks(clip) ? anchor_map(clip).frame_at(*at, hint) : *at) / frames, 0.0, 1.0);
        }
    }
    return view;
}

template <class Make>
std::string ClipModel::edit(const Target& target, EditName name, Make&& make, Gesture gesture,
                            Delivery delivery)
{
    const std::optional<Place> place = find(target);
    if (!place) {
        return "That clip is no longer in the Project.";
    }
    try {
        return session_.editor().edit(
            std::move(name), [&]() -> std::string { return make(*place); }, gesture, delivery);
    } catch (const std::exception&) {
        // What the Project refuses is refused here first; this is for what
        // was missed, so that it is a message and not the end of the app.
        return could_not;
    }
}

template <class Make>
std::string ClipModel::edit_each(const Target& target, EditName name, Make&& make, Gesture gesture,
                                 Delivery delivery)
{
    return edit(
        target, std::move(name),
        [&](const Place& place) -> std::string {
            if (std::string refused = make(place); !refused.empty()) {
                return refused;
            }
            const std::vector<engine::ClipId> all = session_.grid().selected_clip_ids();
            if (std::ranges::find(all, target.clip) == all.end()) {
                return {};
            }
            for (const engine::ClipId id : all) {
                if (const auto other = session_.project().find_clip(id); other && id != target.clip) {
                    (void)make(*other); // one that cannot have it is left as it is
                }
            }
            return {};
        },
        gesture, delivery);
}

std::string ClipModel::set_position(const Target& target, Field field, const std::string& text)
{
    const char* const names[] = {"Change Clip Start", "Change Clip End", "Change Loop Start",
                                 "Change Loop Length"};
    return edit(target, names[static_cast<std::size_t>(field)], [&](const Place& place) -> std::string {
        if (place.audio != nullptr && place.audio->offline()) {
            return offline_message;
        }
        const engine::TimeSignature signature = signature_of(place);
        Region region = region_of(place);
        std::optional<std::int64_t> value;
        if (musical(place)) {
            value = field == Field::loop_length ? clip_region::parse_length(text, signature)
                                                : clip_region::parse_position(text, signature);
        } else if (field == Field::start || field == Field::end) {
            value = clip_region::parse_seconds(
                text, place.audio->audio ? place.audio->audio->sample_rate() : 1);
        } else {
            return "Only a stretched clip can loop.";
        }
        if (!value) {
            return musical(place)
                       ? field == Field::loop_length
                             ? "Type a length as bars and beats, such as \"1 bar 2 beats\"."
                             : "Type a position as bar.beat, such as \"2.1\"."
                       : "Type a time in seconds, such as \"1.5\".";
        }
        clip_region::Outcome outcome;
        switch (field) {
        case Field::start:
            outcome = clip_region::set_start(region, *value);
            break;
        case Field::end:
            if (place.midi != nullptr && *value > region.limit) {
                // Nothing holds a MIDI clip to a length: it grows.
                if (*value > max_midi_bars * signature.ticks_per_bar()) {
                    return "A MIDI clip is at most " + std::to_string(max_midi_bars)
                           + " bars long.";
                }
                region.limit = *value;
            }
            outcome = clip_region::set_end(region, *value);
            break;
        case Field::loop_start:
            outcome = clip_region::set_loop_start(region, *value);
            break;
        case Field::loop_length:
            outcome = clip_region::set_loop_length(region, *value);
            break;
        }
        if (outcome.region) {
            apply(place, *outcome.region);
        }
        return outcome.message;
    });
}

// ---- On the Timeline ---------------------------------------------------------------------

namespace {

std::uint32_t rate_of(const engine::TimelineClip& clip)
{
    // One that is missing counts as TimelineClip::end() does.
    const engine::AudioClip* const audio = clip.clip.audio();
    return audio != nullptr && !audio->offline() ? audio->audio->sample_rate() : 48'000;
}

// The clip after this one, if an audio clip touches its end.
const engine::TimelineClip* touched(const engine::Project& project, const engine::ClipPlace& place)
{
    const auto& timeline = project.track(place.track).timeline;
    const auto next = std::ranges::find(timeline, place.id(), &engine::TimelineClip::id) + 1;
    return next != timeline.end() && place.timeline->clip.audio()
                   && engine::clips_touch(*place.timeline, *next, project.tempo_map())
               ? &*next
               : nullptr;
}

const char* const type_a_length = "Type a length as bars and beats, such as \"1 bar 2 beats\".";
const char* const type_a_time = "Type a time in seconds, such as \"1.5\".";

} // namespace

std::string ClipModel::span_text(const engine::TimelineClip& clip, std::int64_t span) const
{
    if (span <= 0) {
        return "0";
    }
    return clip.by_ticks()
               ? clip_region::format_length(span, session_.project().time_signature())
               : clip_region::format_seconds(span, rate_of(clip));
}

std::optional<std::int64_t> ClipModel::span_of(const engine::TimelineClip& clip,
                                               const std::string& text) const
{
    return clip.by_ticks()
               ? clip_region::parse_length(text, session_.project().time_signature())
               : clip_region::parse_seconds(text, rate_of(clip));
}

std::string ClipModel::curve_text(double curve)
{
    const auto percent = std::lround(curve * 100.0);
    return (percent > 0 ? "+" : "") + std::to_string(percent) + " %";
}

ClipModel::View::OnTimeline ClipModel::on_timeline(const Place& place) const
{
    const engine::Project& project = session_.project();
    const engine::TimelineClip& clip = *place.timeline;
    View::OnTimeline shown;
    shown.position = clip_region::format_position(clip.position, project.tempo_map());
    shown.length = span_text(clip, clip.plays_for());
    if (clip.clip.audio()) {
        shown.fade_in = span_text(clip, clip.fade_in.length);
        shown.fade_out = span_text(clip, clip.fade_out.length);
        shown.curve_in = clip.fade_in.curve;
        shown.curve_out = clip.fade_out.curve;
        shown.can_crossfade = touched(project, place) != nullptr;
        shown.crossfade = "0";
        if (clip.crossfade && shown.can_crossfade) {
            shown.crossfade =
                clip_region::format_length(clip.crossfade->length, project.time_signature());
            shown.shape = clip.crossfade->shape;
        }
    }
    return shown;
}

template <class Make>
std::string ClipModel::edit_placed(const Target& target, EditName name, Make&& make)
{
    return edit(target, std::move(name), [&](const Place& place) -> std::string {
        if (place.timeline == nullptr) {
            return "That clip is not on the Timeline.";
        }
        return make(place, *place.timeline);
    });
}

std::string ClipModel::set_place(const Target& target, const std::string& text)
{
    return edit_placed(
        target, "Move Clip", [&](const Place& place, const engine::TimelineClip&) -> std::string {
            engine::Project& project = session_.project();
            const auto at = clip_region::parse_position(text, project.tempo_map());
            if (!at) {
                return "Type a position as bar.beat, such as \"33.1\".";
            }
            (void)project.move_clips({{.clip = target.clip, .track = place.track, .position = *at}});
            return {};
        });
}

std::string ClipModel::set_length(const Target& target, const std::string& text)
{
    return edit_placed(
        target, "Trim Clip", [&](const Place&, const engine::TimelineClip& clip) -> std::string {
            engine::Project& project = session_.project();
            const auto span = span_of(clip, text);
            if (!span) {
                return clip.by_ticks() ? type_a_length : type_a_time;
            }
            if (*span <= 0) {
                return "A clip is longer than nothing.";
            }
            const Tick from = clip.position;
            const Tick end =
                from + (clip.by_ticks()
                            ? *span
                            : static_cast<Tick>(std::llround(
                                  static_cast<double>(*span)
                                  / engine::frames_per_tick(rate_of(clip),
                                                            project.tempo_map().tempo_at(from)))));
            project.trim_clip(target.clip, from, std::max(end, from + 1));
            return project.find_clip(target.clip)->timeline->end(project.tempo_map()) + 1 < end
                       ? "It goes no further: there is no more to play, or the next clip is there."
                       : "";
        });
}

std::string ClipModel::set_fade(const Target& target, Edge edge, const std::string& text)
{
    return edit_placed(
        target, edge == Edge::start ? "Change Fade In" : "Change Fade Out",
        [&](const Place&, const engine::TimelineClip& clip) -> std::string {
            const auto span = span_of(clip, text);
            if (!span) {
                return clip.by_ticks() ? type_a_length : type_a_time;
            }
            engine::Project& project = session_.project();
            engine::Fade fade = edge == Edge::start ? clip.fade_in : clip.fade_out;
            fade.length = *span;
            const std::int64_t other = edge == Edge::start ? clip.fade_out.length
                                                           : clip.fade_in.length;
            const bool held = *span > clip.plays_for() - other;
            edge == Edge::start ? project.set_clip_fade_in(target.clip, fade)
                                : project.set_clip_fade_out(target.clip, fade);
            return held ? "Together the fades are at most as long as the clip." : "";
        });
}

namespace {

// A number typed with or without its "%".
std::optional<double> typed_percent(const std::string& text)
{
    std::istringstream typed(text);
    typed.imbue(std::locale::classic());
    double percent = 0.0;
    return typed >> percent ? std::optional(percent) : std::nullopt;
}

} // namespace

std::string ClipModel::set_fade_curve(const Target& target, Edge edge, const std::string& text)
{
    return edit_placed(
        target, "Change Fade Curve",
        [&](const Place&, const engine::TimelineClip& clip) -> std::string {
            const auto percent = typed_percent(text);
            if (!percent || !(std::abs(*percent) <= 100.0)) {
                return "Type a curve from -100 to 100 %.";
            }
            engine::Fade fade = edge == Edge::start ? clip.fade_in : clip.fade_out;
            fade.curve = *percent / 100.0;
            edge == Edge::start ? session_.project().set_clip_fade_in(target.clip, fade)
                                : session_.project().set_clip_fade_out(target.clip, fade);
            return {};
        });
}

std::string ClipModel::set_crossfade(const Target& target, const std::string& text)
{
    return edit_placed(
        target, "Change Crossfade",
        [&](const Place& place, const engine::TimelineClip& clip) -> std::string {
            engine::Project& project = session_.project();
            if (touched(project, place) == nullptr) {
                return "A crossfade needs an audio clip that begins where this one ends.";
            }
            const auto length = clip_region::parse_length(text, project.time_signature());
            if (!length) {
                return type_a_length;
            }
            if (*length <= 0) {
                project.set_crossfade(target.clip, std::nullopt);
                return {};
            }
            auto crossfade = clip.crossfade.value_or(engine::Crossfade{});
            crossfade.length = *length;
            project.set_crossfade(target.clip, crossfade);
            const auto& timeline = project.track(place.track).timeline;
            const auto n = std::ranges::find(timeline, target.clip, &engine::TimelineClip::id)
                           - timeline.begin();
            const Tick heard = 2 * engine::crossfade_reach(timeline, static_cast<std::size_t>(n),
                                                           project.tempo_map());
            return heard + 1 < *length
                       ? "There is audio for "
                             + clip_region::format_length(heard, project.time_signature()) + " of it."
                       : "";
        });
}

std::string ClipModel::set_crossfade_shape(const Target& target, engine::Crossfade::Shape shape)
{
    return edit_placed(target, "Change Crossfade",
                       [&](const Place&, const engine::TimelineClip& clip) -> std::string {
                           if (!clip.crossfade) {
                               return "There is no crossfade at the end of this clip.";
                           }
                           engine::Crossfade crossfade = *clip.crossfade;
                           crossfade.shape = shape;
                           session_.project().set_crossfade(target.clip, crossfade);
                           return {};
                       });
}

std::string ClipModel::set_loop(const Target& target, bool loop)
{
    return edit_each(target, loop ? "Turn Loop On" : "Turn Loop Off", [&](const Place& place) -> std::string {
        if (place.audio != nullptr && place.audio->offline()) {
            return offline_message;
        }
        if (!musical(place)) {
            return loop ? "Only a stretched clip can loop." : "";
        }
        Region region = clip_region::normalised(region_of(place));
        region.loop = loop;
        apply(place, region);
        return {};
    });
}

std::string ClipModel::crop(const Target& target, double from, double to)
{
    if (from > to) {
        std::swap(from, to);
    }
    return edit(target, "Crop", [&](const Place& place) -> std::string {
        if (place.audio == nullptr || !place.audio->audio) {
            return offline_message;
        }
        Region region = region_of(place);
        const auto place_of = [&](double position) {
            return tick_at(target, position)
                .value_or(std::llround(std::clamp(position, 0.0, 1.0)
                                       * static_cast<double>(place.audio->audio->frames())));
        };
        region.start = std::max<std::int64_t>(place_of(from), 0);
        region.end = std::min<std::int64_t>(place_of(to), region.limit);
        if (region.start >= *region.end) {
            return "There is nothing of the clip there.";
        }
        apply(place, clip_region::normalised(region));
        return {};
    });
}

namespace {

// Between the marks of the ruler, in pixels: "128.4" fits. Those between beats want more.
constexpr double least_spacing = 38.0;
constexpr double least_fine_spacing = 60.0;

double ticks_of_file(const engine::AudioClip& clip)
{
    const engine::AnchorMap map = anchor_map(clip);
    return std::max(1.0, map.tick_at(static_cast<double>(clip.audio->frames())) - map.tick_at(0.0));
}

// From mark to mark, where a tick is `each` pixels wide; `fine` for parts of a beat too.
Tick ruler_step(const engine::TimeSignature& signature, double each, bool fine)
{
    Tick step = signature.ticks_per_beat();
    if (static_cast<double>(step) * each < least_spacing) {
        step = signature.ticks_per_bar();
    }
    while (static_cast<double>(step) * each < least_spacing) {
        step *= 2;
    }
    constexpr Tick finest = engine::ticks_per_quarter_note / 32;
    while (fine && step <= signature.ticks_per_beat() && step % 2 == 0 && step / 2 >= finest
           && static_cast<double>(step / 2) * each >= least_fine_spacing) {
        step /= 2;
    }
    return step;
}

} // namespace

std::optional<Region> ClipModel::region(const Target& target) const
{
    const std::optional<Place> place = find(target);
    if (!place || (place->audio != nullptr && !place->audio->audio)) {
        return std::nullopt;
    }
    return region_of(*place);
}

std::string ClipModel::drag_edge(const Target& target, const Region& from, clip_region::Edge edge,
                                 std::int64_t to, std::int64_t least, Gesture gesture)
{
    using clip_region::Edge;
    const char* const name = edge == Edge::start        ? "Change Clip Start"
                             : edge == Edge::end        ? "Change Clip End"
                             : edge == Edge::loop_start ? "Change Loop Start"
                             : edge == Edge::loop_end   ? "Change Loop Length"
                                                        : "Move Loop";
    const Region next = clip_region::dragged(from, edge, to, least);
    return edit(
        target, name,
        [&](const Place& place) -> std::string {
            if (!(region_of(place) == next)) {
                apply(place, next);
            }
            return {};
        },
        gesture);
}

std::int64_t ClipModel::place_at(const Target& target, double position) const
{
    if (const auto tick = tick_at(target, position)) {
        return *tick;
    }
    const std::optional<Place> place = find(target);
    return place && place->audio != nullptr && place->audio->audio
               ? std::llround(std::clamp(position, 0.0, 1.0)
                              * static_cast<double>(place->audio->audio->frames()))
               : 0;
}

std::int64_t ClipModel::snap_step(const Target& target, double width) const
{
    const std::optional<Place> place = find(target);
    if (!place || place->audio == nullptr || !place->audio->audio || !by_ticks(*place->audio)) {
        return 0;
    }
    const engine::TimeSignature signature = signature_of(*place);
    return std::min(ruler_step(signature, width / ticks_of_file(*place->audio), true),
                    signature.ticks_per_beat());
}

double ClipModel::beat_near(const Target& target, double position, double width) const
{
    const std::optional<Place> place = find(target);
    const auto tick = tick_at(target, position);
    if (!tick) {
        return position;
    }
    const Tick step = std::max<Tick>(snap_step(target, width), 1);
    const Tick near = std::max<Tick>(*tick + step / 2, 0) / step * step;
    std::size_t hint = 0;
    return std::clamp(anchor_map(*place->audio).frame_at(static_cast<double>(near), hint)
                          / static_cast<double>(place->audio->audio->frames()),
                      0.0, 1.0);
}

std::string ClipModel::set_name(const Target& target, const std::string& name)
{
    if (name.empty()) {
        return {};
    }
    return edit(target, "Rename Clip", [&](const Place& place) -> std::string {
        session_.project().set_clip_name(place.id(), name);
        return {};
    });
}

std::string ClipModel::set_colour(const Target& target, std::optional<engine::Colour> colour)
{
    return edit_each(target, "Change Clip Colour", [&](const Place& place) -> std::string {
        session_.project().set_clip_colour(place.id(), colour);
        return {};
    });
}

std::string ClipModel::set_active(const Target& target, bool active)
{
    return edit_each(target, active ? "Activate Clip" : "Deactivate Clip", [&](const Place& place) -> std::string {
        session_.project().set_clip_active(place.id(), active);
        return {};
    });
}

std::string ClipModel::set_legato(const Target& target, bool legato)
{
    return edit_each(target, "Change Legato", [&](const Place& place) -> std::string {
        session_.project().set_clip_legato(place.id(), legato);
        return {};
    });
}

std::string ClipModel::set_velocity_to_volume(const Target& target, const std::string& percent)
{
    const auto typed = typed_percent(percent);
    if (!typed) {
        return "Velocity to volume is from 0 to 100 %.";
    }
    return edit_each(target, "Change Velocity to Volume", [&](const Place& place) -> std::string {
        session_.project().set_clip_velocity_to_volume(place.id(),
                                                       std::clamp(*typed / 100.0, 0.0, 1.0));
        return {};
    });
}

std::string ClipModel::set_next_action(const Target& target, const engine::NextAction& action,
                                       Gesture gesture)
{
    return edit_each(
        target, "Change Next Action",
        [&](const Place& place) -> std::string {
            session_.project().set_clip_next_action(place.id(), action);
            return {};
        },
        gesture);
}

std::string ClipModel::set_launch_mode(const Target& target, engine::LaunchMode mode)
{
    return edit_each(target, "Change Launch Mode", [&](const Place& place) -> std::string {
        session_.project().set_clip_launch_mode(place.id(), mode);
        return {};
    });
}

std::string ClipModel::set_launch_quantization(
    const Target& target, std::optional<engine::LaunchQuantization> quantization)
{
    return edit_each(target, "Change Clip Launch Quantization", [&](const Place& place) -> std::string {
        session_.project().set_clip_launch_quantization(place.id(), quantization);
        return {};
    });
}

std::string ClipModel::set_time_signature(const Target& target,
                                          std::optional<engine::TimeSignature> signature)
{
    return edit_each(target, "Change Clip Time Signature", [&](const Place& place) -> std::string {
        session_.project().set_clip_time_signature(place.id(), signature);
        return {};
    });
}

namespace {
const char* const not_audio = "Only an audio clip has that.";
}

std::string ClipModel::set_declick(const Target& target, bool declick)
{
    return edit_each(target, declick ? "Turn Declick On" : "Turn Declick Off", [&](const Place& place) -> std::string {
        if (place.audio == nullptr) {
            return not_audio;
        }
        session_.project().set_clip_declick(place.id(), declick);
        return {};
    });
}

std::string ClipModel::set_reversed(const Target& target, bool reversed)
{
    return edit_each(target, "Reverse Clip", [&](const Place& place) -> std::string {
        if (place.audio == nullptr) {
            return not_audio;
        }
        if (place.audio->offline()) {
            return "A clip whose file is missing cannot be reversed.";
        }
        if (place.audio->reversed.has_value() != reversed) {
            session_.project().reverse_clip(place.id());
        }
        return {};
    });
}

std::string ClipModel::set_stretch(const Target& target, bool stretch)
{
    return edit_each(target, stretch ? "Turn Stretch On" : "Turn Stretch Off", [&](const Place& place) -> std::string {
        if (place.audio == nullptr) {
            return not_audio;
        }
        if (place.audio->offline()) {
            return offline_message;
        }
        session_.project().set_clip_stretch(place.id(), stretch);
        return {};
    });
}

std::string ClipModel::set_stretch_mode(const Target& target, engine::StretchMode mode)
{
    return edit_each(target, "Change Stretch Mode", [&](const Place& place) -> std::string {
        if (place.audio == nullptr) {
            return not_audio;
        }
        session_.project().set_clip_stretch_mode(place.id(), mode);
        return {};
    });
}

std::string ClipModel::edit_slices(const Target& target,
                                   const std::function<void(engine::SliceSettings&)>& change)
{
    return edit_each(target, "Change Slices", [&](const Place& place) -> std::string {
        if (place.audio == nullptr) {
            return not_audio;
        }
        engine::SliceSettings slices = place.audio->slices;
        change(slices);
        session_.project().set_clip_slices(place.id(), slices);
        return {};
    });
}

std::string ClipModel::set_cut_at(const Target& target, engine::CutAt cut)
{
    return edit_slices(target, [cut](engine::SliceSettings& slices) { slices.cut_at = cut; });
}

std::string ClipModel::set_slice_length(const Target& target, const std::string& percent)
{
    const auto typed = typed_percent(percent);
    if (!typed) {
        return "The length of the slices is from 1 to 100 %.";
    }
    return edit_slices(target, [typed](engine::SliceSettings& slices) {
        slices.length = std::clamp(*typed / 100.0, engine::SliceSettings::least_length, 1.0);
    });
}

std::string ClipModel::set_slice_fill(const Target& target, bool fill)
{
    return edit_slices(target, [fill](engine::SliceSettings& slices) { slices.fill = fill; });
}

namespace {
const char* const need_pitch =
    "Only a stretched clip in Smooth or Slices can be transposed or detuned.";
}

std::string stretch_mode_name(engine::StretchMode mode)
{
    switch (mode) {
    case engine::StretchMode::repitch:
        return "Tape";
    case engine::StretchMode::high_quality:
        return "Smooth";
    case engine::StretchMode::slices:
        return "Slices";
    }
    return {};
}

std::string ClipModel::set_transpose(const Target& target, int semitones, Gesture gesture)
{
    semitones = std::clamp(semitones, -engine::AudioClip::max_transpose,
                           engine::AudioClip::max_transpose);
    return edit_each(
        target, "Change Transpose",
        [&](const Place& place) -> std::string {
            if (place.audio == nullptr) {
                return not_audio;
            }
            if (semitones != 0 && !place.audio->can_transpose()) {
                return need_pitch;
            }
            session_.project().set_clip_transpose(place.id(), semitones);
            return {};
        },
        gesture, gesture ? Delivery::once_still(pitch_interval) : Delivery());
}

std::string ClipModel::set_detune_cents(const Target& target, double cents, Gesture gesture)
{
    if (std::isnan(cents)) {
        return "That is not an amount of cents.";
    }
    cents = std::clamp(cents, -engine::AudioClip::max_detune_cents,
                       engine::AudioClip::max_detune_cents);
    return edit_each(
        target, "Change Detune",
        [&](const Place& place) -> std::string {
            if (place.audio == nullptr) {
                return not_audio;
            }
            if (cents != 0.0 && !place.audio->can_transpose()) {
                return need_pitch;
            }
            session_.project().set_clip_detune_cents(place.id(), cents);
            return {};
        },
        gesture, gesture ? Delivery::once_still(pitch_interval) : Delivery());
}

std::string ClipModel::set_preserve_formants(const Target& target, bool preserve)
{
    return edit_each(target, preserve ? "Preserve Formants" : "Do Not Preserve Formants",
                [&](const Place& place) -> std::string {
                    if (place.audio == nullptr) {
                        return not_audio;
                    }
                    session_.project().set_clip_preserve_formants(place.id(), preserve);
                    return {};
                });
}

std::string ClipModel::set_gain_db(const Target& target, double gain_db, Gesture gesture)
{
    if (!(gain_db <= engine::AudioClip::max_gain_db)) {
        gain_db = engine::AudioClip::max_gain_db; // NaN too
    }
    return edit_each(
        target, "Change Clip Gain",
        [&](const Place& place) -> std::string {
            if (place.audio == nullptr) {
                return not_audio;
            }
            session_.project().set_clip_gain_db(place.id(), gain_db);
            return {};
        },
        gesture, Delivery::every(gain_interval)); // a wheel turned without a gesture too
}

template <class Make>
std::string ClipModel::edit_anchors(const Target& target, EditName name, Make&& make,
                                    Gesture gesture)
{
    return edit(
        target, std::move(name),
        [&](const Place& place) -> std::string {
            if (place.audio == nullptr) {
                return "Only an audio clip has Anchors.";
            }
            if (place.audio->offline()) {
                return offline_message;
            }
            if (!by_ticks(*place.audio) || !place.audio->audio
                || place.audio->audio->frames() == 0) {
                return need_stretch;
            }
            return make(place, *place.audio);
        },
        gesture, gesture ? Delivery::every(gain_interval) : Delivery());
}

std::string ClipModel::position_text(const Target& target, Tick tick) const
{
    const std::optional<Place> place = find(target);
    if (!place) {
        return {};
    }
    constexpr Tick sixteenth = engine::ticks_per_quarter_note / 4;
    // A place between two frames of the file may be a hair before the line that it is on.
    const engine::BarBeatTick at =
        engine::bar_beat_tick(tick + sixteenth / 100, signature_of(*place));
    return std::to_string(at.bar) + "." + std::to_string(at.beat) + "."
           + std::to_string(at.tick / sixteenth + 1);
}

std::vector<ClipModel::RulerMark> ClipModel::ruler(const Target& target, double width,
                                                   const std::optional<Part>& part) const
{
    std::vector<RulerMark> marks;
    const std::optional<Place> place = find(target);
    if (!place || place->audio == nullptr || !place->audio->audio
        || place->audio->audio->frames() == 0 || width <= 0) {
        return marks;
    }
    const engine::AudioClip& clip = *place->audio;
    const auto frames = static_cast<double>(clip.audio->frames());
    const double from = part ? part->from : 0.0;
    const double to = part ? part->to : 1.0;
    if (!by_ticks(clip)) {
        const double seconds = frames / clip.audio->sample_rate();
        // In thousandths of a second.
        std::int64_t step = 1000;
        for (const std::int64_t next : {2, 5, 10, 15, 30, 60, 120, 300, 600, 1800, 3600}) {
            if (static_cast<double>(step) / 1000.0 * width / seconds < least_spacing) {
                step = next * 1000;
            }
        }
        for (const std::int64_t next : {500, 200, 100, 50, 20, 10}) {
            if (part && step <= 1000
                && static_cast<double>(next) / 1000.0 * width / seconds >= least_fine_spacing) {
                step = next;
            }
        }
        const auto time = [](std::int64_t ms) {
            std::string text = std::to_string(ms / 1000);
            if (ms % 1000 != 0) {
                text += "." + std::to_string(1000 + ms % 1000).substr(1);
                text.erase(text.find_last_not_of('0') + 1);
            }
            return text + " s";
        };
        for (auto at = static_cast<std::int64_t>(from * seconds * 1000.0) / step * step;
             static_cast<double>(at) / 1000.0 < seconds * to; at += step) {
            marks.push_back({static_cast<double>(at) / 1000.0 / seconds, true, time(at)});
        }
        return marks;
    }
    const engine::AnchorMap map = anchor_map(clip);
    const double last = map.tick_at(frames * to);
    const engine::TimeSignature signature = signature_of(*place);
    const Tick bar = signature.ticks_per_bar();
    const Tick beat = signature.ticks_per_beat();
    const Tick step = ruler_step(signature, width / ticks_of_file(clip), part.has_value());
    std::size_t hint = 0;
    for (Tick tick = std::max<Tick>(std::llround(map.tick_at(frames * from)), 0) / step * step;
         static_cast<double>(tick) < last - 0.5; tick += step) {
        const double position = map.frame_at(static_cast<double>(tick), hint) / frames;
        if (position < 0.0) {
            continue;
        }
        const engine::BarBeatTick at = engine::bar_beat_tick(tick, signature);
        const bool major = tick % bar == 0;
        marks.push_back({position, major,
                         major             ? std::to_string(at.bar)
                         : tick % beat == 0 ? std::to_string(at.bar) + "." + std::to_string(at.beat)
                                            : std::string()});
    }
    return marks;
}

std::optional<Tick> ClipModel::tick_at(const Target& target, double position) const
{
    const std::optional<Place> place = find(target);
    if (!place || place->audio == nullptr || !by_ticks(*place->audio) || !place->audio->audio) {
        return std::nullopt;
    }
    const auto frame = std::clamp(position, 0.0, 1.0)
                       * static_cast<double>(place->audio->audio->frames());
    return static_cast<Tick>(std::llround(anchor_map(*place->audio).tick_at(frame)));
}

std::vector<GridModel::NextChoiceItem> ClipModel::next_choices() const
{
    return session_.grid().next_choices();
}

std::string ClipModel::play_from(const Target& target, double position)
{
    const std::optional<Place> place = find(target);
    if (!place || place->audio == nullptr) {
        return "That clip is no longer in the Project.";
    }
    if (!place->audio->audio) {
        return {}; // offline: there is nothing to hear in it
    }
    const engine::AudioData& audio = *place->audio->audio;
    const double frame = std::clamp(position, 0.0, 1.0) * static_cast<double>(audio.frames());
    session_.grid().play_clip_from(place->track, target.clip,
                                   by_ticks(*place->audio)
                                       ? anchor_map(*place->audio).tick_at(frame)
                                       : frame / static_cast<double>(audio.sample_rate()));
    return {};
}

std::string ClipModel::add_anchor(const Target& target, Tick tick)
{
    return edit_anchors(target, "Add Anchor", [&](const Place& place, const engine::AudioClip& clip) {
        Layout layout = layout_of(clip);
        const auto at = std::ranges::find_if(layout.anchors, [tick](const engine::Anchor& anchor) {
            return anchor.tick >= tick;
        });
        if (tick < 0 || (at != layout.anchors.end() && at->tick == tick)) {
            return std::string(tick < 0 ? cannot_there : "There is an Anchor there already.");
        }
        const engine::AnchorMap map = anchor_map(clip);
        std::size_t hint = 0;
        const double frame = std::round(map.frame_at(static_cast<double>(tick), hint));
        if (!(frame >= 0.0) || frame > static_cast<double>(clip.audio->frames())) {
            return std::string("There is no audio there to pin.");
        }
        layout.anchors.insert(at, {.sample = static_cast<std::size_t>(frame), .tick = tick});
        if (!fits(clip, layout)) {
            return std::string("That audio is pinned by an Anchor already.");
        }
        apply_layout(session_.project(), place.id(), std::move(layout),
                     clip.audio->sample_rate());
        return std::string();
    });
}

std::string ClipModel::move_anchor(const Target& target, std::size_t index, Tick tick,
                                   Gesture gesture)
{
    return edit_anchors(
        target, "Move Anchor",
        [&](const Place& place, const engine::AudioClip& clip) {
            Layout layout = layout_of(clip);
            if (index >= layout.anchors.size()) {
                return std::string(no_such_anchor);
            }
            const Tick low = index > 0 ? layout.anchors[index - 1].tick + 1 : 0;
            const Tick high = index + 1 < layout.anchors.size()
                                  ? layout.anchors[index + 1].tick - 1
                                  : std::numeric_limits<Tick>::max();
            if (low > high) {
                return std::string(cannot_there);
            }
            layout.anchors[index].tick = std::clamp(tick, low, high);
            if (!fits(clip, layout)) {
                return std::string(cannot_there);
            }
            apply_layout(session_.project(), place.id(), std::move(layout),
                         clip.audio->sample_rate());
            return std::string();
        },
        gesture);
}

std::string ClipModel::slide_anchor(const Target& target, std::size_t index, std::size_t sample,
                                    Gesture gesture)
{
    return edit_anchors(
        target, "Slide Audio Under Anchor",
        [&](const Place& place, const engine::AudioClip& clip) {
            Layout layout = layout_of(clip);
            if (index >= layout.anchors.size()) {
                return std::string(no_such_anchor);
            }
            const std::size_t low = index > 0 ? layout.anchors[index - 1].sample + 1 : 0;
            const std::size_t high = index + 1 < layout.anchors.size()
                                         ? layout.anchors[index + 1].sample - 1
                                         : clip.audio->frames();
            if (low > high) {
                return std::string(cannot_there);
            }
            layout.anchors[index].sample = std::clamp(sample, low, high);
            if (!fits(clip, layout)) {
                return std::string(cannot_there);
            }
            apply_layout(session_.project(), place.id(), std::move(layout),
                         clip.audio->sample_rate());
            return std::string();
        },
        gesture);
}

template <class Make>
std::string ClipModel::edit_transients(const Target& target, EditName name, Make&& make,
                                       Gesture gesture)
{
    return edit(
        target, std::move(name),
        [&](const Place& place) -> std::string {
            if (place.audio == nullptr) {
                return "Only an audio clip has transients.";
            }
            if (place.audio->offline()) {
                return offline_message;
            }
            return make(place, engine::transients_of(*place.audio));
        },
        gesture, gesture ? Delivery::every(gain_interval) : Delivery());
}

namespace {

constexpr const char* no_such_transient = "That transient is no longer there.";

std::size_t frame_at(const engine::AudioClip& clip, double position)
{
    const auto frames = static_cast<double>(clip.audio->frames());
    return static_cast<std::size_t>(
        std::llround(std::clamp(position * frames, 0.0, std::max(frames - 1.0, 0.0))));
}

} // namespace

std::string ClipModel::set_transient_sensitivity(const Target& target, double sensitivity,
                                                 Gesture gesture)
{
    if (std::isnan(sensitivity)) {
        return "That is not a Sensitivity.";
    }
    return edit_transients(
        target, "Change Sensitivity",
        [&](const Place& place, const std::vector<std::size_t>&) -> std::string {
            session_.project().set_transient_sensitivity(place.id(),
                                                         std::clamp(sensitivity, 0.0, 1.0));
            return {};
        },
        gesture);
}

std::string ClipModel::add_transient(const Target& target, double position)
{
    return edit_transients(
        target, "Add Transient",
        [&](const Place& place, const std::vector<std::size_t>& before) -> std::string {
            session_.project().add_transient(place.id(), frame_at(*place.audio, position));
            return find(target) && engine::transients_of(*find(target)->audio) == before
                       ? "There is a transient there already."
                       : "";
        });
}

std::string ClipModel::move_transient(const Target& target, std::size_t index, double position,
                                      Gesture gesture)
{
    return edit_transients(
        target, "Move Transient",
        [&](const Place& place, const std::vector<std::size_t>& all) -> std::string {
            if (index >= all.size()) {
                return no_such_transient;
            }
            // As far from the next as two have to be.
            const std::size_t apart = place.audio->audio->sample_rate() / 500 + 1;
            const std::size_t low = index > 0 ? all[index - 1] + apart : 0;
            const std::size_t high = index + 1 < all.size() ? all[index + 1]
                                                            : place.audio->audio->frames() - 1;
            if (index + 1 < all.size() && low + apart > high) {
                return "There is no room for it to move.";
            }
            const std::size_t to =
                std::clamp(frame_at(*place.audio, position), std::min(low, high),
                           index + 1 < all.size() ? high - apart : high);
            if (to != all[index]) {
                session_.project().move_transient(place.id(), all[index], to);
            }
            return {};
        },
        gesture);
}

std::string ClipModel::delete_transient(const Target& target, std::size_t index)
{
    return edit_transients(
        target, "Delete Transient",
        [&](const Place& place, const std::vector<std::size_t>& all) -> std::string {
            if (index >= all.size()) {
                return no_such_transient;
            }
            session_.project().remove_transient(place.id(), all[index]);
            return {};
        });
}

std::string ClipModel::delete_anchor(const Target& target, std::size_t index)
{
    return edit_anchors(target, "Delete Anchor", [&](const Place& place, const engine::AudioClip& clip) {
        Layout layout = layout_of(clip);
        if (index >= layout.anchors.size()) {
            return std::string(no_such_anchor);
        }
        if (layout.anchors.size() < 2) {
            return std::string("A clip keeps at least one Anchor.");
        }
        // The last two leave the speed they had.
        layout.source_tempo = engine::Tempo::from_bpm(
            implied_bpm(clip.anchors, clip.audio->sample_rate()));
        layout.anchors.erase(layout.anchors.begin() + static_cast<std::ptrdiff_t>(index));
        if (!fits(clip, layout)) {
            return std::string(cannot_there);
        }
        apply_layout(session_.project(), place.id(), std::move(layout),
                     clip.audio->sample_rate());
        return std::string();
    });
}

std::string ClipModel::restretch(const Place& place, double bpm)
{
    const engine::AudioClip& clip = *place.audio;
    const std::uint32_t rate = clip.audio->sample_rate();
    Layout layout = layout_of(clip);
    if (layout.anchors.size() < 2) {
        layout.source_tempo = engine::Tempo::from_bpm(bpm);
    } else {
        // A higher tempo packs more beats into the same audio.
        const double factor = bpm / implied_bpm(clip.anchors, rate);
        Tick previous = -1;
        for (engine::Anchor& anchor : layout.anchors) {
            anchor.tick = std::max(scaled(anchor.tick, factor), previous + 1);
            previous = anchor.tick;
        }
        layout.start = scaled(layout.start, factor);
        if (layout.end) {
            layout.end = std::max(scaled(*layout.end, factor), layout.start + 1);
        }
        if (layout.loop_start) {
            layout.loop_start = scaled(*layout.loop_start, factor);
        }
        if (layout.loop_length) {
            layout.loop_length = std::max<Tick>(scaled(*layout.loop_length, factor), 1);
        }
    }
    if (!fits(clip, layout)) {
        return cannot_there;
    }
    apply_layout(session_.project(), place.id(), std::move(layout), rate);
    return {};
}

std::string ClipModel::set_source_tempo(const Target& target, const std::string& text)
{
    return edit_anchors(target, "Change Source Tempo", [&](const Place& place, const engine::AudioClip&) {
        const std::optional<double> bpm = parse_tempo(text);
        if (!bpm || !is_tempo(*bpm)) {
            return std::string("Type a tempo from 20 to 999 BPM, such as \"120\".");
        }
        return restretch(place, *bpm);
    });
}

std::string ClipModel::halve_source_tempo(const Target& target)
{
    return edit_anchors(target, "Halve Source Tempo", [&](const Place& place, const engine::AudioClip& clip) {
        const double bpm = implied_bpm_of(clip) / 2.0;
        return is_tempo(bpm) ? restretch(place, bpm) : std::string("That tempo is too slow.");
    });
}

std::string ClipModel::double_source_tempo(const Target& target)
{
    return edit_anchors(target, "Double Source Tempo", [&](const Place& place, const engine::AudioClip& clip) {
        const double bpm = implied_bpm_of(clip) * 2.0;
        return is_tempo(bpm) ? restretch(place, bpm) : std::string("That tempo is too fast.");
    });
}

namespace {

engine::Project::Frames frames_of(const engine::AudioClip& clip, ClipModel::Part part)
{
    const auto [from, to] = std::minmax(part.from, part.to);
    const std::size_t frames = clip.audio->frames();
    return {.first = frame_at(clip, from),
            .last = to >= 1.0 ? frames : frame_at(clip, to)};
}

constexpr const char* no_transients = "There are no transients there.";

} // namespace

std::string ClipModel::set_anchors_on_transients(const Target& target, Part part)
{
    return edit_anchors(target, "Set Anchors at Transients",
                        [&](const Place& place, const engine::AudioClip& clip) -> std::string {
                            const auto frames = frames_of(clip, part);
                            const auto all = engine::transients_of(clip);
                            if (std::ranges::none_of(all, [&](std::size_t frame) {
                                    return frame >= frames.first && frame < frames.last;
                                })) {
                                return no_transients;
                            }
                            (void)session_.project().set_anchors_on_transients(place.id(), frames);
                            return {};
                        });
}

std::span<const ClipModel::QuantizeStep> ClipModel::quantize_steps()
{
    constexpr Tick quarter = engine::ticks_per_quarter_note;
    static constexpr std::array<QuantizeStep, 8> steps{{{"1/4", quarter},
                                                        {"1/4 triplet", quarter * 2 / 3},
                                                        {"1/8", quarter / 2},
                                                        {"1/8 triplet", quarter / 3},
                                                        {"1/16", quarter / 4},
                                                        {"1/16 triplet", quarter / 6},
                                                        {"1/32", quarter / 8},
                                                        {"1/32 triplet", quarter / 12}}};
    return steps;
}

std::string ClipModel::quantize(const Target& target, std::size_t step, double strength, Part part)
{
    return edit_anchors(
        target, "Quantize Clip",
        [&](const Place& place, const engine::AudioClip& clip) -> std::string {
            if (step >= quantize_steps().size() || std::isnan(strength)) {
                return could_not;
            }
            strength = std::clamp(strength, 0.0, 1.0);
            const std::size_t moved = session_.project().quantize_transients(
                place.id(), quantize_steps()[step].ticks, strength, frames_of(clip, part));
            return moved == 0 && strength > 0.0 ? no_transients : "";
        });
}

const engine::Groove* ClipModel::its_groove() const
{
    const std::optional<engine::GrooveUse> use = view().groove;
    return use ? session_.project().groove(use->groove) : nullptr;
}

template <class Make>
std::string ClipModel::edit_groove(const Target& target, EditName name, Make&& make, Gesture gesture)
{
    return edit_each(
        target, std::move(name),
        [&](const Place& place) -> std::string {
            if (place.audio == nullptr || place.audio->stretch_mode != engine::StretchMode::slices) {
                return "A groove moves the slices of an audio clip: its mode has to be Slices.";
            }
            return make(place);
        },
        gesture);
}

std::string ClipModel::set_groove(const Target& target, const std::optional<engine::Groove>& groove)
{
    return edit_groove(target, "Change Groove", [&](const Place& place) -> std::string {
        engine::Project& project = session_.project();
        std::optional<engine::GrooveUse> use;
        if (groove) {
            use = place.audio->groove.value_or(engine::GrooveUse{});
            use->groove = project.add_groove(*groove);
        }
        project.set_clip_groove(place.id(), use);
        return {};
    });
}

std::string ClipModel::change_groove(const Target& target, const engine::GrooveUse& use,
                                     Gesture gesture)
{
    return edit_groove(
        target, "Change Groove Amounts",
        [&](const Place& place) -> std::string {
            session_.project().set_clip_groove(place.id(), use);
            return {};
        },
        gesture);
}

std::string ClipModel::write_groove(const Target& target)
{
    return edit_groove(target, "Write Groove", [&](const Place& place) -> std::string {
        if (place.audio->offline()) {
            return offline_message;
        }
        session_.project().write_groove(place.id(), grooves_.heard_amount());
        return {};
    });
}

std::string ClipModel::take_groove(const Target& target, std::size_t step)
{
    const std::optional<Place> place = find(target);
    if (!place) {
        return "That clip is no longer in the Project.";
    }
    if (place->audio == nullptr || step >= quantize_steps().size()) {
        return could_not;
    }
    if (place->audio->offline()) {
        return offline_message;
    }
    return grooves_.take(target.clip, quantize_steps()[step].ticks, quantize_steps()[step].name);
}

double ClipModel::transient_near(const Target& target, double position, double reach) const
{
    const std::optional<Place> place = find(target);
    if (!place || place->audio == nullptr || place->audio->offline()
        || place->audio->audio->frames() == 0) {
        return position;
    }
    const auto frames = static_cast<double>(place->audio->audio->frames());
    double near = position;
    for (const std::size_t frame : engine::transients_of(*place->audio)) {
        const double at = static_cast<double>(frame) / frames;
        if (const double off = std::abs(at - position); off <= reach) {
            reach = off;
            near = at;
        }
    }
    return near;
}

std::string ClipModel::find_tempo_again(const Target& target)
{
    return edit_anchors(target, "Find Tempo Again",
                        [&](const Place& place, const engine::AudioClip& clip) -> std::string {
                            if (!session_.project().find_tempo_again(place.id())) {
                                return "Its transients are still being looked for.";
                            }
                            return clip.tempo_sure ? "" : "Its transients do not agree on a tempo.";
                        });
}

std::string ClipModel::follow_beats(const Target& target, Follow follow)
{
    return edit_anchors(target, "Follow the Beats",
                        [&](const Place& place, const engine::AudioClip& clip) -> std::string {
                            if (session_.project().follow_beats(place.id(), follow)) {
                                return {};
                            }
                            return clip.found_transients && !clip.found_transients->complete()
                                       ? "Its transients are still being looked for."
                                       : "Its transients tell no beats that can be followed.";
                        });
}

std::string ClipModel::set_downbeat(const Target& target, Tick tick)
{
    return edit_anchors(target, "Set Downbeat", [&](const Place& place, const engine::AudioClip& clip) {
        const engine::AnchorMap map = anchor_map(clip);
        std::size_t hint = 0;
        const double frame = std::round(map.frame_at(static_cast<double>(tick), hint));
        if (tick < 0 || !(frame >= 0.0) || frame >= static_cast<double>(clip.audio->frames())) {
            return std::string("There is no audio there.");
        }
        Layout layout = layout_of(clip);
        if (layout.end && *layout.end <= tick) {
            return std::string("That is past the end of the clip.");
        }
        // The audio at `tick` is pinned to the new start; what was before it
        // goes, and the speed there stays.
        const engine::Tempo speed =
            tempo_of(map.frames_per_tick_at(static_cast<double>(tick), hint), clip.audio->sample_rate());
        std::erase_if(layout.anchors, [tick](const engine::Anchor& anchor) { return anchor.tick <= tick; });
        for (engine::Anchor& anchor : layout.anchors) {
            anchor.tick -= tick;
        }
        layout.anchors.insert(layout.anchors.begin(),
                              {.sample = static_cast<std::size_t>(frame), .tick = 0});
        layout.source_tempo = speed;
        layout.start = std::max<Tick>(layout.start - tick, 0);
        if (layout.end) {
            layout.end = *layout.end - tick;
        }
        if (layout.loop_start) {
            const Tick moved = *layout.loop_start - tick;
            layout.loop_start = std::max<Tick>(moved, 0);
            if (layout.loop_length && moved < 0) {
                layout.loop_length = *layout.loop_length + moved;
            }
        }
        if (layout.loop_length && *layout.loop_length <= 0) {
            layout.loop_start.reset();
            layout.loop_length.reset();
        }
        if (!fits(clip, layout)) {
            return std::string(cannot_there);
        }
        apply_layout(session_.project(), place.id(), std::move(layout),
                     clip.audio->sample_rate());
        return std::string();
    });
}

std::string ClipModel::fit_to_bars(const Target& target, int bars)
{
    return edit_anchors(target, "Fit to Bars", [&](const Place& place, const engine::AudioClip& clip) {
        const std::uint32_t rate = clip.audio->sample_rate();
        const auto frames = clip.audio->frames();
        const engine::AnchorMap map = anchor_map(clip);
        std::size_t hint = 0;
        const double first = std::round(map.frame_at(0.0, hint));
        if (bars < 1 || !(first < static_cast<double>(frames))) {
            return std::string(cannot_there);
        }
        Layout layout = layout_of(clip);
        const auto start = static_cast<std::size_t>(std::max(first, 0.0));
        const Tick length = static_cast<Tick>(bars) * signature_of(place).ticks_per_bar();
        layout.anchors = {{.sample = start, .tick = 0}, {.sample = frames, .tick = length}};
        if (!is_tempo(implied_bpm(layout.anchors, rate))) {
            return std::string("That would make a tempo outside 20 to 999 BPM.");
        }
        if (!fits(clip, layout)) {
            return std::string(cannot_there);
        }
        apply_layout(session_.project(), place.id(), std::move(layout), rate);
        return std::string();
    });
}

ControlSpec ClipModel::gain_control()
{
    return {.min = gain_floor_db,
            .max = engine::AudioClip::max_gain_db,
            .default_value = 0.0,
            .unit = "dB",
            .decimals = 1,
            .min_text = "-inf"};
}

ControlSpec ClipModel::transpose_control()
{
    return {.min = -engine::AudioClip::max_transpose,
            .max = engine::AudioClip::max_transpose,
            .default_value = 0.0,
            .unit = "st",
            .decimals = 0};
}

ControlSpec ClipModel::detune_control()
{
    return {.min = -engine::AudioClip::max_detune_cents,
            .max = engine::AudioClip::max_detune_cents,
            .default_value = 0.0,
            .unit = "ct",
            .decimals = 0};
}

ControlSpec ClipModel::sensitivity_control()
{
    return {.min = 0.0, .max = 100.0, .default_value = 50.0, .unit = "%", .decimals = 0};
}

double ClipModel::gain_from_control(double value) noexcept
{
    return value <= gain_floor_db ? -std::numeric_limits<double>::infinity() : value;
}

double ClipModel::control_from_gain(double gain_db) noexcept
{
    return std::max(gain_db, gain_floor_db);
}

} // namespace evenflow::app
