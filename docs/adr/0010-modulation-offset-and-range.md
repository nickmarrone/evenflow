# Modulation offsets a Base Value; one optional Range mapping sets it

Every parameter has a Base Value, set by its control or its automation. Modulation Amounts in Offset mode add to it, stack freely, and are measured as a signed fraction of the Destination's range, clamped at the ends. This keeps a modulated parameter's own control usable, unlike Live, where a mapped parameter is taken over.

Amounts can instead be in Range mode, setting the Base Value absolutely between a minimum and a maximum, as Live's macros do. A Destination takes at most one Range mapping; while it has one, its own control and automation are disabled and the Source is automated instead, so two absolute mappings never fight. New Macro mappings default to Range, which is what users of macros expect; mappings from every other Source default to Offset.

Modulation Amounts are themselves Destinations, so modulation can be modulated; feedback loops get a one-block delay. Per-voice modulation reaches plugins per note where the format allows (CLAP); elsewhere it follows the most recent voice and the mapping is marked mono.
