// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/groove.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace evenflow::engine {
namespace {

// Rounds towards the earlier one below 0 too.
constexpr Tick floor_of(Tick value, Tick by) noexcept
{
    return value / by - (value % by < 0 ? 1 : 0);
}

} // namespace

bool Groove::valid() const noexcept
{
    return step > 1 && !steps.empty() && steps.size() <= most_steps
           && std::ranges::all_of(steps, [this](const Step& each) {
                  return each.move >= -step / 2 && each.move <= step / 2
                         && std::abs(each.velocity) <= MidiNote::max_velocity;
              });
}

Groove::Place Groove::at(Tick tick) const noexcept
{
    const Tick n = floor_of(tick + step / 2, step);
    const auto count = static_cast<Tick>(steps.size());
    return {.grid = n * step,
            .step = steps[static_cast<std::size_t>(n - floor_of(n, count) * count)]};
}

bool GrooveUse::valid() const noexcept
{
    return timing >= least_amount && timing <= most_amount && velocity >= least_amount
           && velocity <= most_amount && quantize >= 0 && quantize <= 100 && random >= 0
           && random <= 100;
}

GrooveMove groove_move(const Groove& groove, const GrooveUse& use, Tick tick,
                       double drawn) noexcept
{
    const Groove::Place place = groove.at(tick);
    const auto share = [](int percent) { return static_cast<double>(percent) / 100.0; };
    return {.ticks = share(use.quantize) * static_cast<double>(place.grid - tick)
                     + share(use.timing) * static_cast<double>(place.step.move)
                     + share(use.random) * drawn * static_cast<double>(groove.step) / 4.0,
            .velocity = static_cast<int>(std::lround(share(use.velocity) * place.step.velocity))};
}

std::uint8_t grooved_velocity(const MidiNote& note, const Groove& groove, const GrooveUse& use,
                              Tick begins) noexcept
{
    return static_cast<std::uint8_t>(
        std::clamp(note.velocity + groove_move(groove, use, note.start - begins, 0.0).velocity,
                   int{MidiNote::min_velocity}, int{MidiNote::max_velocity}));
}

Groove groove_of(std::span<const GrooveStart> starts, Tick step, Tick bar, Tick length,
                 std::string name)
{
    if (step <= 1 || bar <= 0 || bar % step != 0
        || static_cast<std::size_t>(Groove::most_bars * (bar / step)) > Groove::most_steps) {
        throw std::invalid_argument("a groove has a grid that its bars are a multiple of");
    }
    const Tick bars = std::clamp<Tick>((length + bar - 1) / bar, 1, Groove::most_bars);
    const auto count = static_cast<std::size_t>(bars * (bar / step));
    struct Sum {
        double move = 0.0;
        double velocity = 0.0;
        int notes = 0;
    };
    std::vector<Sum> sums(count);
    double velocity = 0.0; // of all
    for (const GrooveStart& each : starts) {
        const Tick n = floor_of(each.start + step / 2, step);
        Sum& sum = sums[static_cast<std::size_t>(
            n - floor_of(n, static_cast<Tick>(count)) * static_cast<Tick>(count))];
        sum.move += static_cast<double>(each.start - n * step);
        sum.velocity += each.velocity;
        ++sum.notes;
        velocity += each.velocity / static_cast<double>(starts.size());
    }
    Groove groove{.name = std::move(name), .step = step};
    std::ranges::transform(sums, std::back_inserter(groove.steps), [velocity](const Sum& sum) {
        return sum.notes == 0
                   ? Groove::Step{}
                   : Groove::Step{
                         .move = std::llround(sum.move / sum.notes),
                         .velocity = static_cast<int>(
                             std::lround(sum.velocity / sum.notes - velocity))};
    });
    return groove;
}

Groove groove_of(std::span<const MidiNote> notes, Tick step, Tick bar, Tick length,
                 std::string name)
{
    std::vector<GrooveStart> starts;
    for (const MidiNote& note : notes) {
        if (!note.off) {
            starts.push_back({.start = note.start, .velocity = note.velocity});
        }
    }
    return groove_of(starts, step, bar, length, std::move(name));
}

const std::vector<Groove>& factory_grooves()
{
    static const std::vector<Groove> all = [] {
        std::vector<Groove> made;
        for (const auto& [grid, step] : {std::pair{"1/8", ticks_per_quarter_note / 2},
                                         {"1/16", ticks_per_quarter_note / 4}}) {
            // Where every second step is, in per cent of two of them.
            for (const int swing : {54, 58, 62, 66, 71}) {
                made.push_back(
                    {.id = {},
                     .name = "Swing " + std::string(grid) + " " + std::to_string(swing) + " %",
                     .step = step,
                     .steps = {{}, {.move = 2 * step * (swing - 50) / 100, .velocity = 0}}});
            }
        }
        return made;
    }();
    return all;
}

} // namespace evenflow::engine
