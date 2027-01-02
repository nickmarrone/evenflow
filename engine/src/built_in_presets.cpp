// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/built_in_presets.hpp>

#include <array>

namespace evenflow::engine {
namespace {

using Value = BuiltInPreset::Value;

// ---- Utility ------------------------------------------------------------------

constexpr std::array make_mono{Value{UtilitySetting::sides, UtilitySides::mono}};
constexpr std::array widen{Value{UtilitySetting::width, 140.0}};
constexpr std::array narrow{Value{UtilitySetting::width, 60.0}};
constexpr std::array swap_sides{Value{UtilitySetting::sides, UtilitySides::swapped}};
constexpr std::array turn_down{Value{UtilitySetting::gain, -6.0}};
constexpr std::array utility_presets{
    BuiltInPreset{"Mono", make_mono},
    BuiltInPreset{"Wider", widen},
    BuiltInPreset{"Narrower", narrow},
    BuiltInPreset{"Sides Swapped", swap_sides},
    BuiltInPreset{"6 dB Down", turn_down},
};

// ---- EQ -----------------------------------------------------------------------

constexpr std::array no_bass{Value{EqSetting::low_kill, 1.0}};
constexpr std::array bass_only{Value{EqSetting::mid_kill, 1.0}, Value{EqSetting::high_kill, 1.0}};
constexpr std::array warm{Value{EqSetting::low, 2.0}, Value{EqSetting::high, -2.5}};
constexpr std::array scooped{Value{EqSetting::low, 2.0}, Value{EqSetting::mid, -4.0},
                             Value{EqSetting::high, 2.0}};
constexpr std::array eq_presets{
    BuiltInPreset{"Without Bass", no_bass},
    BuiltInPreset{"Bass Only", bass_only},
    BuiltInPreset{"Warm", warm},
    BuiltInPreset{"Scooped Mids", scooped},
};

// ---- Parametric EQ ------------------------------------------------------------

using Peq = ParametricEqSetting;
// Its bands are numbered from 0 here.
constexpr std::array rumble_out{
    Value{Peq::band(0, Peq::on), 1.0},
    Value{Peq::band(0, Peq::type), ParametricEqTypes::low_cut_24},
    Value{Peq::band(0, Peq::frequency), 35.0},
};
constexpr std::array voice_clear{
    Value{Peq::band(0, Peq::on), 1.0},
    Value{Peq::band(0, Peq::type), ParametricEqTypes::low_cut_12},
    Value{Peq::band(0, Peq::frequency), 90.0},
    Value{Peq::band(2, Peq::on), 1.0},
    Value{Peq::band(2, Peq::frequency), 300.0},
    Value{Peq::band(2, Peq::gain), -2.5},
    Value{Peq::band(2, Peq::q), 1.0},
    Value{Peq::band(4, Peq::on), 1.0},
    Value{Peq::band(4, Peq::frequency), 3500.0},
    Value{Peq::band(4, Peq::gain), 2.5},
    Value{Peq::band(4, Peq::q), 0.8},
};
constexpr std::array air{
    Value{Peq::band(6, Peq::on), 1.0},
    Value{Peq::band(6, Peq::frequency), 11000.0},
    Value{Peq::band(6, Peq::gain), 3.0},
};
constexpr std::array mono_bass{
    Value{Peq::band(0, Peq::on), 1.0},
    Value{Peq::band(0, Peq::type), ParametricEqTypes::low_cut_24},
    Value{Peq::band(0, Peq::frequency), 120.0},
    Value{Peq::band(0, Peq::sides), ParametricEqSides::side},
};
constexpr std::array hum_50{
    Value{Peq::band(2, Peq::on), 1.0},
    Value{Peq::band(2, Peq::type), ParametricEqTypes::notch},
    Value{Peq::band(2, Peq::frequency), 50.0},
    Value{Peq::band(2, Peq::q), 12.0},
    Value{Peq::band(3, Peq::on), 1.0},
    Value{Peq::band(3, Peq::type), ParametricEqTypes::notch},
    Value{Peq::band(3, Peq::frequency), 150.0},
    Value{Peq::band(3, Peq::q), 12.0},
};
constexpr std::array hum_60{
    Value{Peq::band(2, Peq::on), 1.0},
    Value{Peq::band(2, Peq::type), ParametricEqTypes::notch},
    Value{Peq::band(2, Peq::frequency), 60.0},
    Value{Peq::band(2, Peq::q), 12.0},
    Value{Peq::band(3, Peq::on), 1.0},
    Value{Peq::band(3, Peq::type), ParametricEqTypes::notch},
    Value{Peq::band(3, Peq::frequency), 180.0},
    Value{Peq::band(3, Peq::q), 12.0},
};
constexpr std::array parametric_eq_presets{
    BuiltInPreset{"Rumble Out", rumble_out},   BuiltInPreset{"Clear Voice", voice_clear},
    BuiltInPreset{"More Air", air},            BuiltInPreset{"Bass in the Middle", mono_bass},
    BuiltInPreset{"Hum Out, 50 Hz", hum_50},   BuiltInPreset{"Hum Out, 60 Hz", hum_60},
};

// ---- Delay --------------------------------------------------------------------

constexpr std::array slapback{
    Value{DelaySetting::synced, 0.0},      Value{DelaySetting::left_time, 95.0},
    Value{DelaySetting::right_time, 95.0}, Value{DelaySetting::feedback, 8.0},
    Value{DelaySetting::high_cut, 1.0},    Value{DelaySetting::high_cut_frequency, 6000.0},
};
constexpr std::array quarter_echo{
    Value{DelaySetting::left_note, DelayNote::quarter},
    Value{DelaySetting::right_note, DelayNote::quarter},
    Value{DelaySetting::feedback, 45.0},
};
constexpr std::array across{
    Value{DelaySetting::left_note, DelayNote::eighth},
    Value{DelaySetting::right_note, DelayNote::eighth},
    Value{DelaySetting::ping_pong, 1.0},
    Value{DelaySetting::feedback, 50.0},
};
constexpr std::array dark_echo{
    Value{DelaySetting::left_note, DelayNote::quarter_dotted},
    Value{DelaySetting::right_note, DelayNote::quarter_dotted},
    Value{DelaySetting::feedback, 70.0},
    Value{DelaySetting::low_cut, 1.0},
    Value{DelaySetting::low_cut_frequency, 180.0},
    Value{DelaySetting::high_cut, 1.0},
    Value{DelaySetting::high_cut_frequency, 2200.0},
};
constexpr std::array two_times{
    Value{DelaySetting::linked, 0.0},
    Value{DelaySetting::left_note, DelayNote::eighth_dotted},
    Value{DelaySetting::right_note, DelayNote::quarter},
    Value{DelaySetting::feedback, 40.0},
};
constexpr std::array delay_presets{
    BuiltInPreset{"Slapback", slapback},
    BuiltInPreset{"Quarter Notes", quarter_echo},
    BuiltInPreset{"Side to Side", across},
    BuiltInPreset{"Dark and Long", dark_echo},
    BuiltInPreset{"Two Times", two_times},
};

// ---- Filter -------------------------------------------------------------------

constexpr std::array muffled{
    Value{FilterSetting::frequency, 700.0},
    Value{FilterSetting::resonance, 10.0},
};
constexpr std::array telephone{
    Value{FilterSetting::type, FilterType::band_pass},
    Value{FilterSetting::slope, FilterSlope::twelve},
    Value{FilterSetting::frequency, 1400.0},
    Value{FilterSetting::resonance, 25.0},
    Value{FilterSetting::drive, 6.0},
};
constexpr std::array follows_playing{
    Value{FilterSetting::frequency, 350.0}, Value{FilterSetting::resonance, 45.0},
    Value{FilterSetting::envelope, 3.0},    Value{FilterSetting::attack, 8.0},
    Value{FilterSetting::release, 180.0},
};
constexpr std::array slow_sweep{
    Value{FilterSetting::frequency, 900.0},
    Value{FilterSetting::resonance, 30.0},
    Value{FilterSetting::lfo, 1.5},
    Value{FilterSetting::lfo_phase, 60.0},
};
constexpr std::array filter_presets{
    BuiltInPreset{"Muffled", muffled},
    BuiltInPreset{"Telephone", telephone},
    BuiltInPreset{"Follows the Playing", follows_playing},
    BuiltInPreset{"Slow Sweep", slow_sweep},
};

// ---- Compressor ---------------------------------------------------------------

constexpr std::array gentle{
    Value{CompressorSetting::threshold, -18.0}, Value{CompressorSetting::ratio, 2.0},
    Value{CompressorSetting::knee, 12.0},       Value{CompressorSetting::attack, 25.0},
    Value{CompressorSetting::release_auto, 1.0},
    Value{CompressorSetting::detect, DetectChoice::rms},
};
constexpr std::array vocal{
    Value{CompressorSetting::threshold, -22.0}, Value{CompressorSetting::ratio, 3.0},
    Value{CompressorSetting::attack, 6.0},      Value{CompressorSetting::release, 90.0},
    Value{CompressorSetting::makeup, 3.0},
};
constexpr std::array punch{
    Value{CompressorSetting::threshold, -20.0}, Value{CompressorSetting::ratio, 4.0},
    Value{CompressorSetting::knee, 3.0},        Value{CompressorSetting::attack, 30.0},
    Value{CompressorSetting::release, 80.0},    Value{CompressorSetting::makeup, 3.0},
};
constexpr std::array group_glue{
    Value{CompressorSetting::threshold, -14.0}, Value{CompressorSetting::ratio, 1.8},
    Value{CompressorSetting::knee, 10.0},       Value{CompressorSetting::attack, 30.0},
    Value{CompressorSetting::release, 200.0},   Value{CompressorSetting::makeup, 1.0},
    Value{CompressorSetting::detect, DetectChoice::rms},
};
constexpr std::array peaks_held{
    Value{CompressorSetting::threshold, -3.0}, Value{CompressorSetting::limit, 1.0},
    Value{CompressorSetting::knee, 0.0},       Value{CompressorSetting::attack, 0.5},
    Value{CompressorSetting::release, 60.0},
    Value{CompressorSetting::look_ahead, LookAheadChoice::one_ms},
};
constexpr std::array compressor_presets{
    BuiltInPreset{"Gentle", gentle},         BuiltInPreset{"Even Vocal", vocal},
    BuiltInPreset{"Drum Punch", punch},      BuiltInPreset{"Hold a Group Together", group_glue},
    BuiltInPreset{"Hold the Peaks", peaks_held},
};

// ---- Limiter ------------------------------------------------------------------

constexpr std::array just_in_case{
    Value{LimiterSetting::ceiling, -1.0},
};
constexpr std::array louder{
    Value{LimiterSetting::gain, 6.0},
    Value{LimiterSetting::ceiling, -1.0},
    Value{LimiterSetting::look_ahead, LimiterLookAhead::five_ms},
};
constexpr std::array drums_flat{
    Value{LimiterSetting::gain, 9.0},
    Value{LimiterSetting::release, 40.0},
    Value{LimiterSetting::release_auto, 0.0},
    Value{LimiterSetting::look_ahead, LimiterLookAhead::one_ms},
};
constexpr std::array limiter_presets{
    BuiltInPreset{"Just in Case", just_in_case},
    BuiltInPreset{"Louder", louder},
    BuiltInPreset{"Flat Drums", drums_flat},
};

// ---- Gate ---------------------------------------------------------------------

constexpr std::array drum_alone{
    Value{GateSetting::threshold, -30.0}, Value{GateSetting::hysteresis, 6.0},
    Value{GateSetting::attack, 0.1},      Value{GateSetting::hold, 60.0},
    Value{GateSetting::release, 90.0},    Value{GateSetting::look_ahead, GateLookAhead::one_ms},
};
constexpr std::array hush{
    Value{GateSetting::threshold, -55.0}, Value{GateSetting::hysteresis, 6.0},
    Value{GateSetting::range, -18.0},     Value{GateSetting::attack, 5.0},
    Value{GateSetting::hold, 200.0},      Value{GateSetting::release, 400.0},
};
constexpr std::array chopped{
    Value{GateSetting::threshold, -24.0}, Value{GateSetting::attack, 0.5},
    Value{GateSetting::hold, 20.0},       Value{GateSetting::release, 10.0},
};
constexpr std::array gate_presets{
    BuiltInPreset{"One Drum Alone", drum_alone},
    BuiltInPreset{"Hush Between Words", hush},
    BuiltInPreset{"Chopped", chopped},
};

// ---- Saturator ----------------------------------------------------------------

constexpr std::array warm_tape{
    Value{SaturatorSetting::drive, 6.0},
    Value{SaturatorSetting::curve, ShapeCurve::tape},
    Value{SaturatorSetting::colour, -20.0},
};
constexpr std::array old_valve{
    Value{SaturatorSetting::drive, 12.0},
    Value{SaturatorSetting::curve, ShapeCurve::tube},
    Value{SaturatorSetting::bias, 25.0},
};
constexpr std::array folded{
    Value{SaturatorSetting::drive, 18.0},
    Value{SaturatorSetting::curve, ShapeCurve::fold},
};
constexpr std::array saturator_presets{
    BuiltInPreset{"Warm", warm_tape},
    BuiltInPreset{"Old Valve", old_valve},
    BuiltInPreset{"Folded", folded},
};

// ---- Classic Filter -----------------------------------------------------------

constexpr std::array round_bass{
    Value{ClassicFilterSetting::character, ClassicFilterCharacter::ladder},
    Value{ClassicFilterSetting::frequency, 400.0},
    Value{ClassicFilterSetting::resonance, 35.0},
    Value{ClassicFilterSetting::drive, 6.0},
    Value{ClassicFilterSetting::bass_compensation, 50.0},
};
constexpr std::array screaming{
    Value{ClassicFilterSetting::character, ClassicFilterCharacter::twin},
    Value{ClassicFilterSetting::low_cut, 120.0},
    Value{ClassicFilterSetting::frequency, 1200.0},
    Value{ClassicFilterSetting::resonance, 85.0},
    Value{ClassicFilterSetting::drive, 18.0},
};
constexpr std::array open_notch{
    Value{ClassicFilterSetting::character, ClassicFilterCharacter::sweep},
    Value{ClassicFilterSetting::frequency, 1000.0},
    Value{ClassicFilterSetting::resonance, 30.0},
    Value{ClassicFilterSetting::shape, 0.0},
};
// Not shut, or nothing is heard until something is mapped to Open.
constexpr std::array half_open_gate{
    Value{ClassicFilterSetting::character, ClassicFilterCharacter::low_pass_gate},
    Value{ClassicFilterSetting::open, 45.0},
};
constexpr std::array squelch{
    Value{ClassicFilterSetting::character, ClassicFilterCharacter::diode_ladder},
    Value{ClassicFilterSetting::frequency, 1500.0},
    Value{ClassicFilterSetting::resonance, 85.0},
    Value{ClassicFilterSetting::drive, 9.0},
    Value{ClassicFilterSetting::bass_compensation, 30.0},
};
constexpr std::array crushed_band{
    Value{ClassicFilterSetting::character, ClassicFilterCharacter::raw},
    Value{ClassicFilterSetting::raw_type, FilterPass::band},
    Value{ClassicFilterSetting::frequency, 900.0},
    Value{ClassicFilterSetting::resonance, 70.0},
    Value{ClassicFilterSetting::drive, 24.0},
};
constexpr std::array dirty_low{
    Value{ClassicFilterSetting::character, ClassicFilterCharacter::grit},
    Value{ClassicFilterSetting::frequency, 1200.0},
    Value{ClassicFilterSetting::resonance, 60.0},
    Value{ClassicFilterSetting::drive, 6.0},
};
constexpr std::array classic_filter_presets{
    BuiltInPreset{"Round Bass", round_bass},
    BuiltInPreset{"Screaming", screaming},
    BuiltInPreset{"Open Notch", open_notch},
    BuiltInPreset{"Half Open Gate", half_open_gate},
    BuiltInPreset{"Squelch", squelch},
    BuiltInPreset{"Crushed Band", crushed_band},
    BuiltInPreset{"Dirty Low", dirty_low},
};

// ---- Distortion ---------------------------------------------------------------

constexpr std::array crunch{
    Value{DistortionSetting::drive, 24.0},
    Value{DistortionSetting::middle, 3.0},
    Value{DistortionSetting::speaker, DistortionSpeaker::open_back},
};
constexpr std::array tight_lead{
    Value{DistortionSetting::drive, 46.0},     Value{DistortionSetting::low_cut, 120.0},
    Value{DistortionSetting::tightness, 60.0}, Value{DistortionSetting::output, -12.0},
    Value{DistortionSetting::speaker, DistortionSpeaker::tall_stack},
};
constexpr std::array toy{
    Value{DistortionSetting::drive, 6.0}, Value{DistortionSetting::crush, 1.0},
    Value{DistortionSetting::bits, 5.0},  Value{DistortionSetting::rate, 8000.0},
    Value{DistortionSetting::speaker, DistortionSpeaker::small_box},
};
constexpr std::array distortion_presets{
    BuiltInPreset{"Crunch", crunch},
    BuiltInPreset{"Tight Lead", tight_lead},
    BuiltInPreset{"Toy", toy},
};

// ---- Chorus -------------------------------------------------------------------

constexpr std::array slow_wide{
    Value{ChorusSetting::voices, 3.0},
    Value{ChorusSetting::depth, 4.0},
    Value{ChorusSetting::width, 150.0},
};
constexpr std::array doubled{
    Value{ChorusSetting::voices, 0.0},
    Value{ChorusSetting::delay, 24.0},
    Value{ChorusSetting::depth, 1.0},
    Value{ChorusSetting::lfo_waveform, 5.0},
};
constexpr std::array seasick{
    Value{ChorusSetting::depth, 9.0},
    Value{ChorusSetting::lfo_synced, 0.0},
    Value{ChorusSetting::lfo_rate, 0.7},
};
constexpr std::array chorus_presets{
    BuiltInPreset{"Seasick", seasick},
    BuiltInPreset{"Slow and Wide", slow_wide},
    BuiltInPreset{"Doubled", doubled},
};

// ---- Phaser -------------------------------------------------------------------

constexpr std::array four_stages{
    Value{PhaserSetting::feedback, 30.0},
};
constexpr std::array deep_sweep{
    Value{PhaserSetting::stages, 4.0},
    Value{PhaserSetting::depth, 3.0},
    Value{PhaserSetting::feedback, 60.0},
};
constexpr std::array answers_the_playing{
    Value{PhaserSetting::depth, 0.0},
    Value{PhaserSetting::follow, 60.0},
    Value{PhaserSetting::feedback, 40.0},
};
constexpr std::array phaser_presets{
    BuiltInPreset{"Follows the Playing", answers_the_playing},
    BuiltInPreset{"Four Stages", four_stages},
    BuiltInPreset{"Deep Sweep", deep_sweep},
};

// ---- Flanger ------------------------------------------------------------------

constexpr std::array jet{
    Value{FlangerSetting::depth, 1.0},
    Value{FlangerSetting::feedback, 75.0},
};
constexpr std::array tape_reels{
    Value{FlangerSetting::through_zero, 1.0},
    Value{FlangerSetting::depth, 1.5},
};
constexpr std::array still_comb{
    Value{FlangerSetting::depth, 0.0},
    Value{FlangerSetting::delay, 4.0},
    Value{FlangerSetting::feedback, 80.0},
};
constexpr std::array flanger_presets{
    BuiltInPreset{"Hollow Pipe", still_comb},
    BuiltInPreset{"Jet", jet},
    BuiltInPreset{"Tape Reels", tape_reels},
};

// ---- Reverb -------------------------------------------------------------------

constexpr std::array small_room{
    Value{ReverbSetting::pre_delay, 2.0}, Value{ReverbSetting::size, 18.0},
    Value{ReverbSetting::decay, 0.5},     Value{ReverbSetting::early, 2.0},
    Value{ReverbSetting::density, 70.0},
};
constexpr std::array hall{
    Value{ReverbSetting::pre_delay, 25.0}, Value{ReverbSetting::size, 75.0},
    Value{ReverbSetting::decay, 3.0},      Value{ReverbSetting::damping_high, 2.5},
    Value{ReverbSetting::low_cut, 100.0},
};
constexpr std::array plate{
    Value{ReverbSetting::pre_delay, 0.0},     Value{ReverbSetting::size, 35.0},
    Value{ReverbSetting::decay, 1.8},         Value{ReverbSetting::early, -12.0},
    Value{ReverbSetting::density, 100.0},     Value{ReverbSetting::damping_high, 1.4},
    Value{ReverbSetting::damping_low, 1.6},   Value{ReverbSetting::low_cut, 150.0},
};
constexpr std::array dark_space{
    Value{ReverbSetting::pre_delay, 40.0},   Value{ReverbSetting::size, 100.0},
    Value{ReverbSetting::decay, 9.0},        Value{ReverbSetting::damping_high, 4.0},
    Value{ReverbSetting::damping_high_frequency, 3000.0},
    Value{ReverbSetting::high_cut, 5000.0},  Value{ReverbSetting::low_cut, 120.0},
};
constexpr std::array reverb_presets{
    BuiltInPreset{"Small Room", small_room},
    BuiltInPreset{"Concert Hall", hall},
    BuiltInPreset{"Plate", plate},
    BuiltInPreset{"Large and Dark", dark_space},
};

// ---- Note Length --------------------------------------------------------------

constexpr std::array staccato{
    Value{NoteLengthSetting::unit, NoteLengthSetting::by_share},
    Value{NoteLengthSetting::share, 50.0},
};
constexpr std::array triggers{
    Value{NoteLengthSetting::unit, NoteLengthSetting::by_time},
    Value{NoteLengthSetting::milliseconds, 10.0},
};
constexpr std::array long_tones{
    Value{NoteLengthSetting::note, 17.0}, // 1 bar
};
constexpr std::array note_length_presets{
    BuiltInPreset{"Staccato", staccato},
    BuiltInPreset{"Short Triggers", triggers},
    BuiltInPreset{"One Bar", long_tones},
};

constexpr std::array climbing{
    Value{ArpeggiatorSetting::octaves, 3.0},
    Value{ArpeggiatorSetting::gate, 60.0},
};
constexpr std::array rolling{
    Value{ArpeggiatorSetting::order, ArpeggiatorSetting::up_and_down},
    Value{ArpeggiatorSetting::octaves, 2.0},
    Value{ArpeggiatorSetting::note, 6.0}, // 1/16 triplet
    Value{ArpeggiatorSetting::gate, 110.0},
};
constexpr std::array stabs{
    Value{ArpeggiatorSetting::order, ArpeggiatorSetting::together},
    Value{ArpeggiatorSetting::gate, 40.0},
    Value{ArpeggiatorSetting::pattern, 1.0},
    Value{ArpeggiatorSetting::steps, 8.0},
    Value{ArpeggiatorSetting::of_step(1, ArpeggiatorSetting::step_on), 0.0},
    Value{ArpeggiatorSetting::of_step(2, ArpeggiatorSetting::step_on), 0.0},
    Value{ArpeggiatorSetting::of_step(3, ArpeggiatorSetting::step_velocity), 80.0},
    Value{ArpeggiatorSetting::of_step(4, ArpeggiatorSetting::step_on), 0.0},
    Value{ArpeggiatorSetting::of_step(5, ArpeggiatorSetting::step_on), 0.0},
    Value{ArpeggiatorSetting::of_step(6, ArpeggiatorSetting::step_velocity), 90.0},
    Value{ArpeggiatorSetting::of_step(7, ArpeggiatorSetting::step_on), 0.0},
};
constexpr std::array wandering{
    Value{ArpeggiatorSetting::order, ArpeggiatorSetting::walk},
    Value{ArpeggiatorSetting::octaves, 2.0},
    Value{ArpeggiatorSetting::swing, 58.0},
};
constexpr std::array arpeggiator_presets{
    BuiltInPreset{"Climbing", climbing},
    BuiltInPreset{"Rolling", rolling},
    BuiltInPreset{"Three Against Four", stabs},
    BuiltInPreset{"Wandering", wandering},
};

constexpr std::array open_fifths{
    Value{ChordSetting::of_note(0, ChordSetting::note_interval), 7.0},
    Value{ChordSetting::of_note(1, ChordSetting::note_interval), 12.0},
};
constexpr std::array strummed_ninth{
    Value{ChordSetting::strum, 60.0},
    Value{ChordSetting::of_note(2, ChordSetting::note_on), 1.0},
    Value{ChordSetting::of_note(2, ChordSetting::note_interval), 11.0},
    Value{ChordSetting::of_note(3, ChordSetting::note_on), 1.0},
    Value{ChordSetting::of_note(3, ChordSetting::note_interval), 14.0},
};
constexpr std::array sevenths_in_key{
    Value{ChordSetting::in_scale, 1.0},
    Value{ChordSetting::of_note(0, ChordSetting::note_interval), 2.0},
    Value{ChordSetting::of_note(1, ChordSetting::note_interval), 4.0},
    Value{ChordSetting::of_note(2, ChordSetting::note_on), 1.0},
    Value{ChordSetting::of_note(2, ChordSetting::note_interval), 6.0},
    Value{ChordSetting::scale + EffectScaleSetting::name, 1.0},
};
constexpr std::array chord_presets{
    BuiltInPreset{"Open Fifths", open_fifths},
    BuiltInPreset{"Strummed Ninth", strummed_ninth},
    BuiltInPreset{"Sevenths in Minor", sevenths_in_key},
};

constexpr std::array only_pentatonic{
    Value{ScaleSetting::others, 1.0},
    Value{ScaleSetting::scale + EffectScaleSetting::name, 10.0},
};
constexpr std::array white_keys_minor{
    Value{ScaleSetting::scale + EffectScaleSetting::name, 1.0},
};
constexpr std::array octave_down{
    Value{ScaleSetting::transpose, -12.0},
    Value{ScaleSetting::scale + EffectScaleSetting::name, 18.0},
};
constexpr std::array scale_presets{
    BuiltInPreset{"Minor", white_keys_minor},
    BuiltInPreset{"Only the Pentatonic", only_pentatonic},
    BuiltInPreset{"An Octave Down", octave_down},
};

constexpr std::array human{
    Value{NoteRandomSetting::velocity, 12.0},
};
constexpr std::array octave_leaps{
    Value{NoteRandomSetting::pitch, 7.0},
    Value{NoteRandomSetting::pitch_chance, 25.0},
    Value{NoteRandomSetting::in_scale, 1.0},
    Value{NoteRandomSetting::pitch_direction, NoteRandomSetting::upward},
};
constexpr std::array sparse{
    Value{NoteRandomSetting::velocity, 20.0},
    Value{NoteRandomSetting::drop, 35.0},
};
constexpr std::array random_presets{
    BuiltInPreset{"Uneven Hand", human},
    BuiltInPreset{"Leaps in the Scale", octave_leaps},
    BuiltInPreset{"Sparse", sparse},
};

constexpr std::array softer{
    Value{VelocitySetting::high, 90.0},
};
constexpr std::array harder{
    Value{VelocitySetting::low, 40.0},
    Value{VelocitySetting::curve, 50.0},
};
constexpr std::array organ{
    Value{VelocitySetting::mode, 1.0},
};
constexpr std::array velocity_presets{
    BuiltInPreset{"Softer", softer},
    BuiltInPreset{"Light Touch", harder},
    BuiltInPreset{"All Alike", organ},
};

} // namespace

std::span<const BuiltInPreset> built_in_presets(EffectKind effect) noexcept
{
    switch (effect) {
    case EffectKind::hardware_instrument:
    case EffectKind::hardware_effect:
        return {}; // what suits it is up to the gear
    case EffectKind::utility:
        return utility_presets;
    case EffectKind::eq:
        return eq_presets;
    case EffectKind::parametric_eq:
        return parametric_eq_presets;
    case EffectKind::delay:
        return delay_presets;
    case EffectKind::filter:
        return filter_presets;
    case EffectKind::compressor:
        return compressor_presets;
    case EffectKind::limiter:
        return limiter_presets;
    case EffectKind::gate:
        return gate_presets;
    case EffectKind::saturator:
        return saturator_presets;
    case EffectKind::classic_filter:
        return classic_filter_presets;
    case EffectKind::distortion:
        return distortion_presets;
    case EffectKind::chorus:
        return chorus_presets;
    case EffectKind::phaser:
        return phaser_presets;
    case EffectKind::flanger:
        return flanger_presets;
    case EffectKind::reverb:
        return reverb_presets;
    case EffectKind::note_length:
        return note_length_presets;
    case EffectKind::arpeggiator:
        return arpeggiator_presets;
    case EffectKind::chord:
        return chord_presets;
    case EffectKind::scale:
        return scale_presets;
    case EffectKind::random:
        return random_presets;
    case EffectKind::velocity:
        return velocity_presets;
    }
    return {};
}

std::vector<double> settings_of(EffectKind effect, const BuiltInPreset& preset,
                                const std::vector<double>& now)
{
    const EffectType& type = effect_type(effect);
    std::vector<double> values = type.initial();
    for (const BuiltInPreset::Value& each : preset.values) {
        values.at(each.setting) = each.value;
    }
    if (const auto mix = type.setting("mix")) {
        values[*mix] = now.at(*mix);
    }
    return values;
}

} // namespace evenflow::engine
