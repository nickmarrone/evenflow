# On Linux the app talks to JACK through libjack, not JUCE

Evenflow is a JACK client on Linux, served by PipeWire (IO-1). JUCE 9's JACK backend names its ports `in_N` and `out_N`, fixes the client name at compile time, and carries audio only. We need ports named after the user's channels (IO-4, IO-6), and later JACK MIDI ports, per-port latency (LAT-3) and the xrun count (RT-4). So the app's JACK client calls libjack directly and drives the engine's audio callback itself; it does not use JUCE. JUCE still provides the window, and device I/O for the ALSA fallback and the other platforms.

The app links libjack at build time; PipeWire's libjack serves it at run time (`pw-jack`, or a distribution's PipeWire JACK package). If the ALSA fallback must also work where no libjack is installed, we will load libjack at run time instead.
