# The Sandbox round trip: shared memory, counters and a semaphore, with a bounded wait

Each audio block the engine hands its Sandbox the input of every plugin and waits for the output within the same block (ADR 0005, PLG-11). The audio thread may not allocate, lock or do I/O (RT-1). It may wait, but only for a bounded time, because a Sandbox that hangs must not stall it (PLG-12). RealtimeSanitizer checks this in CI, so the mechanism has to pass it.

The engine and the Sandbox share one fixed block of memory. It holds every slot's audio and events, a control area for loading plugins, and two block counters: one counts blocks requested, the other blocks done. A counter is the only sign that a block is done. The wake-ups are only hints. The engine waits at most a set time, by default half the block's duration. If the Sandbox misses that, the tracks it serves play silence for the block, a problem is posted, and the engine writes no new block until the done counter catches up. The engine never waits on a Sandbox that is already late. All the Sandboxes in a block share that time. When one misses it, the plugins whose turn comes later, such as those on Groups and Main, are waited for half as long again, once in a block: otherwise one Sandbox that hangs would silence them too. By default the whole wait is then at most three quarters of the block.

The wake-up is a counting semaphore in each direction:

- Linux: an unnamed process-shared POSIX semaphore inside the shared memory.
- macOS: `os_sync_wait_on_address` on a word in the shared memory, which needs macOS 14.4 or later. Older systems report that at run time.
- Windows: a named semaphore, with millisecond timeouts.

`ipc.hpp` hides the platform code behind one small interface.

We chose this over:

- **Pipes, sockets and `poll`.** RealtimeSanitizer flags them as I/O, and they copy every sample.
- **A raw futex through `syscall`.** It is flagged as well.
- **Spinning on the counter.** It needs no system call but burns a core per Sandbox for the whole wait.
- **A process-shared mutex and condition variable.** They take a lock, and a crashed Sandbox can leave the mutex held.

Changing this later means changing the shared layout and the protocol on both sides together.
