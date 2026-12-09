# One app process; the audio thread renders an immutable graph on all cores

The UI and the engine share one process (plugins run outside it, see 0005). They communicate only through message queues, so the engine could move into its own process later.

Edits change the document on the UI thread, which compiles an immutable render graph and hands it to the audio thread with an atomic swap; the audio thread takes no locks and makes no allocations. The graph is processed by a worker pool across all cores from the first milestone, because adding parallelism to a single-threaded engine later means reworking it.
