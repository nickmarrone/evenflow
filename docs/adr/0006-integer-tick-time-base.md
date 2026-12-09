# Musical time is integer ticks, 80 640 per quarter note

Musical positions and lengths are 64-bit integer ticks, 80 640 per quarter note (2⁸·3²·5·7), so triplets, quintuplets and septuplets land exactly and repeated edits never drift. Floating-point beats were the simpler alternative but cannot represent a triplet exactly. The tick rate is part of the project file format, so changing it later needs a migration.
