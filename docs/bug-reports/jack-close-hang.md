# pipewire-jack: `jack_deactivate()` / `jack_client_close()` hangs forever when a linked peer is torn down at the same moment

## Versions

- Hangs: 1.6.2 (Ubuntu package 1.6.2-1ubuntu1.3, and a plain build of tag 1.6.2)
- Hangs: master at `3181412573359289be7f18a160dc1e702095608a` (2026-12-22), client side built from source, daemon 1.6.2
- 1.6.12: not run. By reading, it has the same `pthread_cancel()` path.
- Linux 7.0, x86_64, glibc

## Summary

When a JACK client is closed just as the server takes a link away from it, its main thread can wait forever in `do_sync()`. The reply to the sync has arrived, but the client has stopped reading its socket: the connection was paused, and the message that resumes it was lost.

`jack_deactivate()` stops the data thread with `pthread_cancel()`. If the cancellation lands in the `write()` that wakes the main loop, the item that would resume the connection stays queued on the main loop with no wakeup.

## Steps to reproduce

Two clients, one link; deactivate one, then the other at once. Each run is a forked child, and one that takes over 3 s counts as a hang.

```c
/* gcc -O1 -o jack-close-hang jack-close-hang.c -ljack && pw-jack ./jack-close-hang 200 */
#include <jack/jack.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static int once(void)
{
    char an[32], bn[32];
    snprintf(an, sizeof an, "hang-a-%d", getpid());
    snprintf(bn, sizeof bn, "hang-b-%d", getpid());
    jack_client_t *b = jack_client_open(bn, JackNoStartServer, NULL);
    jack_client_t *a = jack_client_open(an, JackNoStartServer, NULL);
    if (!a || !b) return 2;
    jack_port_t *out = jack_port_register(a, "out", JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
    jack_port_t *in = jack_port_register(b, "in", JACK_DEFAULT_AUDIO_TYPE, JackPortIsInput, 0);
    if (!out || !in || jack_activate(a) || jack_activate(b)) return 2;
    if (jack_connect(b, jack_port_name(out), jack_port_name(in))) return 2;
    usleep(30000);
    jack_deactivate(b);   /* the server now takes the link away from a ... */
    jack_deactivate(a);   /* ... while a stops its data thread: hangs here */
    jack_client_close(a);
    jack_client_close(b);
    return 0;
}

int main(int argc, char **argv)
{
    int runs = argc > 1 ? atoi(argv[1]) : 200, hangs = 0, errors = 0;
    for (int i = 0; i < runs; i++) {
        int status = 0, ms = 0;
        pid_t p = fork();
        if (p == 0) _exit(once());
        while (waitpid(p, &status, WNOHANG) == 0) {
            usleep(1000);
            if (++ms > 3000) {
                hangs++;
                kill(p, SIGKILL);
                waitpid(p, &status, 0);
                status = 0;
                break;
            }
        }
        errors += status != 0;
    }
    printf("%d runs, %d hangs, %d errors\n", runs, hangs, errors);
    return 0;
}
```

I ran it against a private daemon with only a dummy driver and no session manager.

**Expected:** every run ends.

**Actual:**

| Client libraries | Runs | Hangs |
| --- | --- | --- |
| 1.6.2, Ubuntu package | 800 | 20 (2.5 %) |
| master `31814125` | 400 | 28 (7 %) |

One of the 400 runs on master ended with an error instead (a JACK call failed); I did not look into it.

## Stack of a hung client (1.6.2)

```
#3  pthread_cond_wait ()
#4  loop_wait (abstime=<optimized out>)   spa/plugins/support/loop.c:692
#5  do_sync ()                            pipewire-jack/src/pipewire-jack.c:1344
#6  jack_deactivate ()                    pipewire-jack/src/pipewire-jack.c:4964
#7  main program
```

All other threads are idle in `epoll_wait`. The data thread is gone (already joined).

## Root cause

Line numbers are for tag 1.6.2.

1. The peer's deactivation makes the server remove the link. The client's main loop gets `port_set_io` with no memory and calls `queue_memmap_free()` (`pipewire-jack.c:3187`, `2411`). That **pauses the connection** (`pw_core_set_paused(c->core, true)`, line 2415), which drops `SPA_IO_IN` from the socket's mask (`module-protocol-native.c:1215`), and invokes `do_queue_memmap_free` on the data loop.
2. The data thread wakes and runs it from `flush_all_queues()` (`loop.c:327`). It invokes `do_memmap_free` on the main loop (`pipewire-jack.c:2407`); that function is what resumes the connection (line 2398).
3. In that invoke, `loop_queue_invoke()` first publishes the item (`loop.c:456`), then signals the main loop (`loop.c:474`) with a `write()` to an eventfd (`system.c:209`).
4. Meanwhile the application's thread is in `jack_deactivate()`, which calls `pw_data_loop_stop()` (`pipewire-jack.c:4942`). As libjack sets `loop.cancel` (line 4303), that is a `pthread_cancel()` (`data-loop.c:285`).
5. `write()` is a cancellation point. If the cancellation is pending there, the thread ends **after the item is queued and before the main loop is woken**. The flush in `loop_leave()` does not help: it flushes the data loop's queues, and the lost wakeup is the main loop's.
6. `jack_deactivate()` goes on to `do_sync()` (line 4964). The server answers, but the socket is not polled for input, so nothing wakes the main loop, and `do_memmap_free` never runs.

`queue_free_link()` (line 3255) pauses and resumes the same way, so it should have the same problem. I only saw the `do_memmap_free` case.

### Evidence

State of hung 1.6.2 processes, the same in all four examined for each item:

- `client->pending_sync` is ahead of `client->last_sync`, and `last_res` is 0.
- The connection's fd is in the epoll set with `events: 18` (`EPOLLERR | EPOLLHUP`, no `EPOLLIN`), and holds 720 unread bytes.
- The main loop's queue holds one item, `func = do_memmap_free`, while its wakeup eventfd has a count of 0.
- The queue was never given back: `impl->head` is still empty, so the thread ended between lines 456 and 507.

On master, four hung processes had the same epoll mask and the same 720 unread bytes; I did not dump the queue there.

Changing only the `write()` of 8 bytes, with a preloaded wrapper and the 1.6.2 packages:

| Wrapper | Runs | Hangs |
| --- | --- | --- |
| passes the call through | 400 | 9 (2 %) |
| cancellation disabled during the `write()` | 800 | 0 |
| busy-waits 100 µs before the `write()` | 160 | 83 (52 %) |
| busy-waits 100 µs, cancellation disabled during the `write()` | 160 | 0 |

### What it takes

600 runs each, 1.6.2 packages, one change at a time:

| Change | Hangs |
| --- | --- |
| none | 17 |
| audio link instead of MIDI | 13 |
| no process callbacks | 12 |
| only `jack_client_close()`, no `jack_deactivate()` before it | 9 |
| no link between the clients | 0 |
| no second client | 0 |
| the second client stays active | 0 |
| 1 ms pause between the two deactivations | 0 (still hangs with the busy-wait: 81 of 160) |

## Proposed fix

Do not let the thread be cancelled while it runs invoked functions. Against master; it also applies to 1.6.2, with an offset and some fuzz.

```diff
--- a/spa/plugins/support/loop.c
+++ b/spa/plugins/support/loop.c
@@ -327,7 +327,12 @@
 static void flush_all_queues(struct impl *impl)
 {
 	uint32_t flush_count;
-	int res;
+	int res, cancel_state;
+
+	/* The functions we call can invoke on another loop, which writes to an
+	 * eventfd. That is a cancellation point: when the thread is cancelled
+	 * there, the item stays queued on the other loop without a wakeup. */
+	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cancel_state);
 
 	flush_count = SPA_ATOMIC_INC(impl->flush_count);
 	while (true) {
@@ -391,6 +396,7 @@
 		if (recursed)
 			break;
 	}
+	pthread_setcancelstate(cancel_state, NULL);
 }
 
 static int
```

A cancellation that arrives meanwhile stays pending and takes effect at the next cancellation point, usually `epoll_wait`.

**Tested.** I built the client-side libraries from source with and without this patch and ran a longer version of the reproducer (two audio ports and a MIDI link):

| Build | Runs | Hangs | Runs, 300 µs busy-wait | Hangs |
| --- | --- | --- | --- | --- |
| 1.6.2 | 800 | 14 | 240 | 118 |
| 1.6.2 + patch | 800 | 0 | 240 | 0 |
| master | 800 | 57 | 240 | 22 |
| master + patch | 800 | 0 | 240 | 0 |

These builds did not load `module-rt`, and I did not run PipeWire's own test suite.

Holding the loop's lock around `pthread_cancel()` in `pw_data_loop_stop()` also gave 0 hangs in 1840 runs on 1.6.2. I prefer the patch above because that lock is held during the process callback, so stopping would have to wait for it. One batch of that variant also had 12 runs where a JACK call failed; a repeat of 800 had none, and I did not find out why.

## Related

- `dba60f1a` "data-loop: avoid race between start() and stop()" (in 1.6.12) adds a lock to `pw_data_loop_stop()`, but only on the branch that does not cancel, so it does not cover libjack.
- #5552, a deadlock in `jack_client_close()` right after `jack_activate()`, looks like a different problem. The change that followed it, `f6b60cbd`, is in the master I tested, which still hangs.
- I searched the issue tracker and found no report of this one.

## Proven and inferred

- **Proven by measurement:** the lost wakeup, the paused connection, that cancellation in this `write()` causes it, that master hangs, and that the patch stops it in these tests.
- **Inferred from the source:** that 1.6.12 is affected, that `queue_free_link()` can fail the same way, and that master loses the wakeup at the same place (its end state is the same and the same patch cures it).
