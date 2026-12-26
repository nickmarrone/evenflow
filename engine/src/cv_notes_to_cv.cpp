// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_notes_to_cv.hpp>

#include "setting_limits.hpp"

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

namespace {

constexpr std::array<CvInputPort, CvNotesToCv::inputs> ports_in{{{.kind = CvInputKind::choice}}};
constexpr std::array<CvRange, CvNotesToCv::outputs> ranges{cv_bipolar, cv_unipolar, cv_unipolar,
                                                           cv_bipolar};

constexpr std::array<EffectSettingChoice, note_choice_words.size()> note_choices{{
    {.word = "recent", .name = "Most Recent"},
    {.word = "lowest", .name = "Lowest"},
    {.word = "highest", .name = "Highest"},
}};
constexpr std::array<EffectSetting, CvNotesToCv::inputs> settings_in{{
    {.key = "which",
     .name = "Note",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(note_choices.size() - 1),
     .choices = note_choices},
}};

} // namespace

void check_settings(const NotesToCv& notes)
{
    detail::check_for_project(notes);
}

std::span<const EffectSetting> NotesToCv::settings() const noexcept
{
    return settings_in;
}

std::string NotesToCv::output_name(std::size_t output) const
{
    constexpr std::array<const char*, outputs> names{"Pitch", "Gate", "Velocity", "Random"};
    return output < names.size() ? names[output] : "";
}

CvPorts CvNotesToCv::ports() const noexcept
{
    return {.inputs = ports_in, .outputs = ranges};
}

std::unique_ptr<CvModule> NotesToCv::module(const ModuleMaking& making) const
{
    return std::make_unique<CvNotesToCv>(making.seed);
}

void CvNotesToCv::starts(std::int64_t /*frame*/, std::uint8_t /*note*/,
                         std::uint8_t /*velocity_at*/, Volts& volts) noexcept EVENFLOW_REALTIME
{
    volts.random = cv_bipolar.high * draw();
}

// SplitMix64, as for the voices of a track. From -1 to +1.
double CvNotesToCv::draw() noexcept EVENFLOW_REALTIME
{
    random_ += 0x9E3779B97F4A7C15ULL;
    std::uint64_t mixed = random_;
    mixed = (mixed ^ (mixed >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    mixed = (mixed ^ (mixed >> 27U)) * 0x94D049BB133111EBULL;
    mixed ^= mixed >> 31U;
    return static_cast<double>(mixed >> 11U) * 0x1.0p-52 - 1.0;
}

void CvNotesToCv::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    choose(static_cast<NoteChoice>(std::clamp<long>(
        std::lround(stretch.in(which).from * static_cast<double>(note_choice_words.size() - 1)), 0,
        static_cast<long>(note_choice_words.size()) - 1)));
    stretch.out(gate, hear(stretch, stretch.last(gate) > 0.0) ? cv_gate_volts : 0.0);
    stretch.out(pitch, at().pitch);
    stretch.out(velocity, at().velocity);
    stretch.out(random, at().random);
    stretch.rest();
}

void CvNotesToCv::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvNotesToCv&>(previous);
    take_over_notes(was);
    random_ = was.random_;
}

} // namespace evenflow::engine
