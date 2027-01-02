// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/find.hpp>

#include <evenflow/engine/effects.hpp>

#include <algorithm>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

namespace evenflow::app {

namespace {

// Without case, for Latin letters with their accents, Greek and Cyrillic, which is what
// takes two bytes of UTF-8 at most. Others are left as they are.
std::string without_case(std::string_view text)
{
    std::string plain;
    plain.reserve(text.size());
    for (std::size_t n = 0; n < text.size(); ++n) {
        const auto byte = static_cast<unsigned char>(text[n]);
        if (byte >= 'A' && byte <= 'Z') {
            plain += static_cast<char>(byte + ('a' - 'A'));
            continue;
        }
        const bool pair = byte >= 0xC2 && byte <= 0xDF && n + 1 < text.size();
        if (!pair) {
            plain += text[n];
            continue;
        }
        unsigned letter = ((byte & 0x1FU) << 6U)
                          | (static_cast<unsigned char>(text[++n]) & 0x3FU);
        const auto within = [&letter](unsigned low, unsigned high) {
            return letter >= low && letter <= high;
        };
        if ((within(0xC0, 0xDE) && letter != 0xD7) || within(0x391, 0x3A9) || within(0x410, 0x42F)) {
            letter += 0x20;
        } else if (within(0x400, 0x40F)) {
            letter += 0x50;
        } else if ((within(0x100, 0x137) || within(0x14A, 0x177)) && letter % 2 == 0) {
            letter += 1;
        } else if ((within(0x139, 0x148) || within(0x179, 0x17E)) && letter % 2 == 1) {
            letter += 1;
        }
        plain += static_cast<char>(0xC0U | (letter >> 6U));
        plain += static_cast<char>(0x80U | (letter & 0x3FU));
    }
    return plain;
}

std::string joined(const std::string& before, const std::string& name)
{
    return before.empty() ? name : before + " > " + name;
}

const char* kind_of(const engine::Track& track)
{
    switch (track.kind) {
        case engine::TrackKind::audio: return "Audio Track";
        case engine::TrackKind::midi: return "MIDI Track";
        case engine::TrackKind::group: return "Group";
        case engine::TrackKind::return_track: return "Return";
    }
    return "";
}

class Search {
public:
    Search(const engine::Project& project, NameMatch wanted, const FindHardware& hardware)
        : project_(project), wanted_(std::move(wanted)), hardware_(hardware)
    {
    }

    std::vector<Found> all()
    {
        for (const engine::Track& track : project_.tracks()) {
            add({.kind = Found::Kind::track, .name = track.name, .what = kind_of(track),
                 .where = groups_over(track), .track = track.id});
        }
        add({.kind = Found::Kind::track, .name = "Main", .what = "Main",
             .track = engine::main_track});
        for (std::size_t n = 0; n < project_.scenes().size(); ++n) {
            const engine::Scene& scene = project_.scenes()[n];
            add({.kind = Found::Kind::scene, .name = scene.name, .what = "Scene",
                 .where = "Scene " + std::to_string(n + 1), .scene = scene.id});
        }
        for (std::size_t n = 0; n < project_.places().size(); ++n) {
            const engine::Place& place = project_.places()[n];
            add({.kind = Found::Kind::place,
                 .name = place.name.empty() ? "Place " + std::to_string(n + 1) : place.name,
                 .what = "Place",
                 .where = bar_of(place.at),
                 .place = place.id,
                 .position = place.at});
        }
        for (const engine::Track& track : project_.tracks()) {
            for (std::size_t n = 0; n < track.slots.size(); ++n) {
                if (const engine::AnyClip& clip = track.slots[n].clip; !clip.empty()) {
                    add({.kind = Found::Kind::clip, .name = clip->name, .what = "Clip",
                         .where = track.name + ", Scene " + std::to_string(n + 1),
                         .track = track.id, .clip = clip->id});
                }
            }
            for (const engine::TimelineClip& placed : track.timeline) {
                add({.kind = Found::Kind::clip,
                     .name = placed.clip->name,
                     .what = "Clip",
                     .where = at_bar(track, placed.position),
                     .track = track.id,
                     .clip = placed.id(),
                     .position = placed.position});
            }
        }
        for (const engine::Track& track : project_.tracks()) {
            for (const auto& row : track.takes) {
                for (const engine::TimelineClip& take : row) {
                    add({.kind = Found::Kind::take,
                         .name = take.clip->name,
                         .what = "Take",
                         .where = at_bar(track, take.position),
                         .track = track.id,
                         .clip = take.id(),
                         .position = take.position});
                }
            }
        }
        for (const engine::Track& track : project_.tracks()) {
            devices(track.devices, track.id, track.name);
        }
        devices(project_.main().devices, engine::main_track, "Main");
        for (const engine::Track& track : project_.tracks()) {
            modulators(track, track.id, track.name);
        }
        modulators(project_.main(), engine::main_track, "Main");
        for (const engine::Modulator& modulator : project_.modulators()) {
            add_source(modulator, "Project", {});
        }
        for (const engine::Outboard& outboard : hardware_.outboards) {
            for (const engine::Track& track : project_.tracks()) {
                hears(track, track.name, outboard);
            }
            hears(project_.main(), "Main", outboard);
        }
        std::ranges::stable_sort(found_, {}, &Ranked::rank);
        std::vector<Found> found;
        for (Ranked& each : found_) {
            found.push_back(std::move(each.found));
        }
        return found;
    }

private:
    struct Ranked {
        int rank = 0;
        Found found;
    };

    void add(Found found)
    {
        if (const auto rank = wanted_.rank(found.name)) {
            found_.push_back({*rank, std::move(found)});
        }
    }

    // By its name or, whole, by its tag, which is what the window shows of it elsewhere. One
    // that nobody has named, as ENV 1, is found by "envelope" too.
    void add_source(const engine::Modulator& modulator, const std::string& where,
                    engine::TrackId track)
    {
        const std::string tag = project_.tag_of(modulator.id);
        Found found{.kind = Found::Kind::source, .name = modulator.name, .what = "CV " + tag,
                    .where = where, .track = track, .modulator = modulator.id};
        if (wanted_.is(tag)) {
            found_.push_back({0, std::move(found)});
        } else if (const auto by_kind =
                       engine::is_named_by_tag(modulator)
                           ? wanted_.rank(engine::modulator_kind_name(modulator.kind))
                           : std::nullopt;
                   by_kind && !wanted_.rank(found.name)) {
            found_.push_back({*by_kind, std::move(found)});
        } else {
            add(std::move(found));
        }
    }

    [[nodiscard]] std::string at_bar(const engine::Track& track, engine::Tick position) const
    {
        return track.name + ", " + bar_of(position);
    }

    [[nodiscard]] std::string bar_of(engine::Tick position) const
    {
        return "bar "
               + std::to_string(engine::bar_beat_tick(position,
                                                      project_.tempo_map().meter_at(position))
                                    .bar);
    }

    // By the input of the track, or by a Device that plays the Outboard.
    void hears(const engine::Track& track, const std::string& name,
               const engine::Outboard& outboard)
    {
        const auto input = std::ranges::find(hardware_.inputs, track.audio_input.hardware,
                                             &engine::HardwareInput::name);
        bool heard = input != hardware_.inputs.end()
                     && (std::ranges::count(outboard.inputs, input->left) > 0
                         || (input->right && std::ranges::count(outboard.inputs, *input->right) > 0));
        engine::for_each_device(track.devices, [&](const engine::Device& device) {
            const engine::Outboard* const plays = engine::outboard_of(
                device, hardware_.outboards, hardware_.cv_outputs, hardware_.outputs);
            heard = heard || plays == &outboard;
        });
        if (heard) {
            add({.kind = Found::Kind::outboard, .name = outboard.name, .what = "Outboard",
                 .where = name, .track = track.id});
        }
    }

    void modulators(const auto& track, engine::TrackId id, const std::string& name)
    {
        engine::for_each_modulators(track, [&](const auto& all, const auto& stack) {
            std::string where = name;
            if (stack) {
                where = joined(name, device_name(*track.device(*stack)));
            }
            for (const engine::Modulator& modulator : all) {
                add_source(modulator, where, id);
            }
        });
    }

    [[nodiscard]] std::string groups_over(const engine::Track& track) const
    {
        std::string names;
        for (auto group = track.group; group;) {
            const auto at = std::ranges::find(project_.tracks(), *group, &engine::Track::id);
            if (at == project_.tracks().end()) {
                break;
            }
            names = names.empty() ? at->name : joined(at->name, names);
            group = at->group;
        }
        return names;
    }

    void devices(const std::vector<engine::Device>& chain, engine::TrackId track,
                 const std::string& where)
    {
        for (const engine::Device& device : chain) {
            const auto* const stack = std::get_if<engine::StackDevice>(&device);
            const std::string is = device_kind_name(device);
            Found found{.kind = Found::Kind::device, .name = device_name(device),
                        .what = stack != nullptr                 ? "Stack"
                                : engine::is_midi_effect(device) ? "MIDI effect"
                                                                 : "Device",
                        .where = where,
                        .track = track,
                        .device = engine::id_of(device)};
            if (found.name != is) { // one with a name of its own is found by what it is too
                found.what = is;
            }
            if (const auto by_kind = wanted_.rank(is); by_kind && !wanted_.rank(found.name)) {
                found_.push_back({*by_kind, std::move(found)});
            } else {
                add(std::move(found));
            }
            if (stack != nullptr) {
                for (const engine::Layer& layer : stack->layers) {
                    devices(layer.devices, track, joined(where, stack->name + ": " + layer.name));
                }
            }
        }
    }

    const engine::Project& project_;
    NameMatch wanted_;
    FindHardware hardware_;
    std::vector<Ranked> found_;
};

} // namespace

NameMatch::NameMatch(std::string_view typed)
{
    if (const auto first = typed.find_first_not_of(' '); first != std::string_view::npos) {
        wanted_ = without_case(typed.substr(first, typed.find_last_not_of(' ') - first + 1));
    }
}

bool NameMatch::is(std::string_view name) const
{
    return without_case(name) == wanted_;
}

std::optional<int> NameMatch::rank(std::string_view name) const
{
    const std::string plain = without_case(name);
    std::optional<int> best;
    for (auto at = plain.find(wanted_); at != std::string::npos; at = plain.find(wanted_, at + 1)) {
        const auto before = at == 0 ? 0U : static_cast<unsigned char>(plain[at - 1]);
        const bool in_word = before >= 0x80 || (before >= 'a' && before <= 'z')
                             || (before >= '0' && before <= '9');
        best = std::min(best.value_or(2), at == 0 ? 0 : in_word ? 2 : 1);
    }
    return best;
}

std::string device_name(const engine::Device& device)
{
    const std::string& own = engine::own_name_of(device);
    return own.empty() ? device_kind_name(device) : own;
}

std::string device_kind_name(const engine::Device& device)
{
    return std::visit(
        [](const auto& each) -> std::string {
            using Kind = std::decay_t<decltype(each)>;
            if constexpr (std::is_same_v<Kind, engine::EffectDevice>) {
                return std::string(engine::effect_type(each.effect).name);
            } else if constexpr (std::is_same_v<Kind, engine::PitchGateDevice>) {
                return "Pitch and gate";
            } else if constexpr (std::is_same_v<Kind, engine::CvLevelDevice>) {
                return "CV level";
            } else if constexpr (std::is_same_v<Kind, engine::ClockDevice>) {
                return "Clock";
            } else {
                return each.name;
            }
        },
        device);
}

std::vector<Found> find_in(const engine::Project& project, std::string_view text,
                           const FindHardware& hardware)
{
    NameMatch wanted(text);
    return wanted.empty() ? std::vector<Found>{}
                          : Search(project, std::move(wanted), hardware).all();
}

} // namespace evenflow::app
