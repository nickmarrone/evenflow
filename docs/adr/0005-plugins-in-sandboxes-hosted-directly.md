# Plugins run in sandbox processes and are hosted with their own SDKs

Plugins never run inside the app. They run in Sandbox processes: by default one shared Sandbox; optionally one per vendor or one per plugin, and any plugin can be forced to run alone. There is no in-process mode. A crashed Sandbox silences its plugins and marks them crashed; the user reloads them from their last autosaved state, and the app and project survive. Every extra process adds a cross-process round trip per audio block, which is why sharing is the default.

The Sandbox hosts VST3 and CLAP directly with their SDKs (both MIT), not through JUCE. JUCE 9 cannot host CLAP, sends VST3 parameters one value per block, and drops VST3 note expression, which would rule out sample-accurate automation and the per-voice modulation that CLAP and VST3 offer. AU comes next, LV2 later; VST2 is not supported.

Plugin editors open as floating windows on every platform: macOS has no public API for embedding a view from another process, and cross-process window parenting on Windows is fragile.
