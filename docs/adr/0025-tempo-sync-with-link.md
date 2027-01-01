# Tempo sync uses Ableton's Link library

*Tempo sync* ([SYNC-19](../spec/m5/08-sync-places-and-voltages.md)) is to work with the other programs and gear on the network that speak Link. Its only description is Ableton's own source, which is offered under the GPL, version 2 or later. That goes with our AGPLv3.

The engine uses that library, version 4.1.1, as a submodule. It is headers only and brings Asio (Boost Software Licence) for the network. We take the tempo, the beat, and start and stop; the part that sends sound is left out. `TempoSync` is the one place that includes it. The library is made, with its thread, the first time the user switches *Tempo sync* on, and sends nothing while it is off.

An implementation of our own would have saved a dependency, but the protocol would have had to be worked out from the same source, and every fault in it would be heard by others on the network. Leaving it out was the other choice, as MIDI and CV clocks are there; they need a cable, though, and one that leads.

What follows from it: Evenflow as a whole can never be offered under a licence that does not go with the GPL, which was so before because of Rubber Band and JUCE. Tests of it run in a network namespace of their own, so that they never join what the developer's computer is connected to.
