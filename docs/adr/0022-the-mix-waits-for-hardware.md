# What plays through hardware leaves early, and the mix waits for it

*Proposed on 2026-12-23 with the spec of [milestone 4](../spec/m4/README.md), and not agreed yet ([Q11](../spec/m4/open-points.md#q11)).*

What Evenflow sends to a modular or an effects unit comes back a round trip later: the latency of the outputs and of the inputs, some 10 ms at 48 kHz and 128 frames. Notes and voltages have left together with the sound of Main until now (CV-6), which is right for gear that is heard beside Evenflow, and late for gear that is heard through it.

A round trip is treated as the latency of a plugin is. What goes to an Outboard or a Hardware Device leaves earlier than Main's sound by the round trip, and all other paths are delayed to match (LAT-1). The gear's sound then arrives in its place, live, recorded and in an export. Outputs that belong to no such gear stay with Main's sound.

This makes Evenflow's total latency longer by up to the round trip. Playing live is kept out of it: what is monitored is not held back for other tracks (LAT-8). What remains is that launches and moves of a control on a held-back track are heard later.

## Rejected

- **Put it right only in the recording.** No latency is added, but the modular drags for as long as one plays with it, which for a performance is always.
- **Send everything to all hardware early.** One rule, but a modular that is heard through its own mixer would then be ahead.
- **Leave it to the port's offset (SYNC-3).** It can send early already, but the user would have to work out the number for each buffer size, and CV outputs have none.
