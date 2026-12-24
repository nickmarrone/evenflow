# Long sound keeps fixed addresses, and its parts come and go

*Made on 2026-12-24 with [#497](https://github.com/nickmarrone/evenflow/issues/497), for [DSK-1 to DSK-8](../spec/m4/04-from-the-disk.md).*

Everything that plays a clip reads its samples through a plain pointer: whole frames, interpolation between them, and what a stretcher is fed. That code is what makes clips sound right, and much of it is vectorised. A long file is not in memory whole, so somebody has to know which of it is.

A sound that is played from the disk reserves addresses for all of its frames, and gives memory only to the parts, of 16,384 frames each, that are needed. Before a voice renders it holds the parts it is about to read, which takes one atomic operation for each and fails if one is not there. While a part is held it stays. The code that renders is the same as for sound in memory, reads the same pointers, and so gives the same samples, bit for bit. A few threads fill the parts that were asked for and give back those that nobody asked for in the last 8 seconds.

What a voice cannot hold it does not read: it is silent for that while, and the audio thread never touches a page that is not there.

A project of long recordings takes many addresses and little memory. 40 stereo tracks of ten minutes reserve 9 GB of the 128 TB that a 64-bit process has. Evenflow therefore needs a 64-bit system, which it did already.

## Rejected

- **A ring for each voice**, which a thread fills. It is the usual way, but a loop, a jump, a reversed clip and a stretcher's lead-in each need another place at once, and all code that reads samples would have to know about the ring's ends.
- **Map the file into memory.** The least code, but a page that is not there makes the audio thread wait for the disk, a file cut short by another program ends the app, and integer or compressed files have no floats to map.
- **Parts at any address, with a table.** Every read would look up its part, and the vectorised loops would have to be split at each edge.
