# The reverb's tail is a feedback delay network

How a reverb sounds can be bounded by measurements but not settled by them (the effects spec, "Decided in review", 3). So two tails of different structure were built (#241), and a person chose between them by ear (#242):

- **Network:** eight delay lines, mixed by a Hadamard matrix and fed back (a feedback delay network), with allpass diffusers on the input and a slow wobble of the line lengths.
- **Loop:** two branches of allpasses and delays that feed each other in a figure of eight, with four allpass diffusers on the input.

Both met the measured requirements before the choice. Each one's 1 kHz decay time came within 0.94 to 1.09 of *Decay* across 0.3 to 6 s and every *Size*. Each also met the requirements on damping, width, freeze, and the absence of ringing (RVB-1 to RVB-7). Both were rendered on drums, a voice and a synth at three settings (room, hall, long), with an impulse response.

**Chosen: Network.** The person who listened chose it by ear and gave no further reasons at the time. In its favour beyond the ear:

- **Diffuse with one input.** Every line feeds every other, so the echo density builds fast. Each side's output is its own mix of the lines, which makes two different sides from a mono input (RVB-5) without a separate decorrelator.
- **Easy to set and to freeze.** Each line has its own decay that sets its loss for *Decay*, so the decay time follows from the lengths alone. Frozen, the matrix is lossless, which keeps the tail at its level (RVB-6).
- **Easy to scale.** Lengths, number of lines, and the matrix can be changed without changing the structure. The Loop's taps were fitted to its published lengths.

The Loop tail, the *Candidate* setting that crossed between the two (proposed RVB-8), and the per-candidate tests were removed. The renders for listening stay, now of the Network alone, for the listening checks (TEST-9).

## Rejected

- **Keep both, as a setting.** That would double the tests and the CPU budget, and add a setting with no clear meaning to a person who has not heard both.
- **Loop.** Not chosen by ear.
