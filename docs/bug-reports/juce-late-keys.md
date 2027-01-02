# JUCE on Linux: a key or click that arrives while a window is drawn waits until something else happens

## Versions

- JUCE `develop` at `251ce1eb42` (2026-12-28). 9.0.7 has the same code.
- Ubuntu 26.04.1, x86_64, libX11 1.8.13
- Measured in Xvfb, with the X shared memory extension

## Summary

After JUCE has drawn a window through shared memory, it asks Xlib whether the picture has been shown, with `XCheckTypedWindowEvent`. That call reads everything the X server has sent into Xlib's own queue. If a key press is among it, nothing is left on the connection for the event loop to wake up for. The key is then handled only when the app next makes a request to the server, or the server sends something else.

`823a0b9d58` ("X11: Dispatch events that a reply has already read into Xlib's queue") solved the same problem for replies. It does not cover this case: it relies on Xlib's after-function, and `XCheckTypedWindowEvent` is not a request, so Xlib does not call that function.

We found it as a test of the window in which a press of Tab was missed about once in 250 runs.

## Steps to reproduce

The program draws its window once for each key press, and does a little work on the message thread after drawing. A second connection to the X server sends the key press at a random moment in the 50 ms after the repaint was asked for.

`Main.cpp`:

```cpp
// A key that arrives while JUCE draws waits until something else happens (Linux, X11).
#define JUCE_GUI_BASICS_INCLUDE_XHEADERS 1
#include <juce_gui_basics/juce_gui_basics.h>

// Draws only when asked to. Each time it then does a little work, once, on the message thread.
struct TestWindow final : juce::Component
{
    TestWindow()
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        setBounds (50, 50, 400, 300);
        addToDesktop (0);
        setVisible (true);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::darkgreen);

        if (workMs > 0)
            juce::MessageManager::callAsync ([ms = workMs] { juce::Thread::sleep (ms); });
    }

    bool keyPressed (const juce::KeyPress&) override { arrived.signal(); return true; }

    juce::WaitableEvent arrived;
    int workMs = 0;
};

// Has the window repainted, sends it one key press meanwhile, as another client of the X server,
// and waits until the key is handled.
struct Sender final : juce::Thread
{
    Sender (TestWindow& w, int n) : Thread ("sender"), window (w), presses (n) {}

    void run() override
    {
        auto* d = XOpenDisplay (nullptr);
        const auto target = (::Window) (juce::pointer_sized_uint) handle;
        juce::Random random (1);
        int late = 0, queued = 0, woken = 0;
        sleep (500);

        for (int i = 0; i < presses; ++i)
        {
            window.arrived.reset();
            juce::MessageManager::callAsync ([this] { window.repaint(); });

            std::this_thread::sleep_for (std::chrono::microseconds (random.nextInt (50000)));

            XKeyEvent k {};
            k.type = 2; /* KeyPress */ k.display = d; k.window = target; k.root = DefaultRootWindow (d);
            k.keycode = XKeysymToKeycode (d, XK_a); k.same_screen = True;
            XSendEvent (d, target, True, KeyPressMask, (XEvent*) &k);
            k.type = 3; /* KeyRelease */
            XSendEvent (d, target, True, KeyReleaseMask, (XEvent*) &k);
            XFlush (d);

            if (! window.arrived.wait (500))
            {
                ++late;

                // Is it in Xlib's queue? (This is not a request, so it changes nothing.)
                juce::WaitableEvent looked;
                juce::MessageManager::callAsync ([&]
                {
                    auto* display = juce::XWindowSystem::getInstance()->getDisplay();
                    queued += XEventsQueued (display, QueuedAlready) > 0 ? 1 : 0;
                    looked.signal();
                });
                looked.wait();

                // Does it turn up once the app talks to the X server?
                juce::MessageManager::callAsync ([this] { window.repaint(); });
                woken += window.arrived.wait (500) ? 1 : 0;
            }
        }

        std::printf ("%d presses, %d not handled within 500 ms (%d of these in Xlib's queue, %d handled after another repaint)\n",
                     presses, late, queued, woken);
        std::fflush (stdout);
        XCloseDisplay (d);
        juce::MessageManager::callAsync ([] { juce::JUCEApplicationBase::quit(); });
    }

    TestWindow& window;
    void* handle = window.getWindowHandle();
    int presses;
};

struct App final : juce::JUCEApplication
{
    const juce::String getApplicationName() override    { return "LateKeys"; }
    const juce::String getApplicationVersion() override { return "1"; }
    bool moreThanOneInstanceAllowed() override          { return true; }

    void initialise (const juce::String& args) override
    {
        const auto words = juce::StringArray::fromTokens (args, false);
        window = std::make_unique<TestWindow>();
        const auto number = [&] (int i, int fallback) { return words[i].isEmpty() ? fallback : words[i].getIntValue(); };
        window->workMs = number (1, 30);
        sender = std::make_unique<Sender> (*window, number (0, 300));
        sender->startThread();
    }

    void shutdown() override { if (sender) sender->stopThread (2000); sender.reset(); window.reset(); }

    std::unique_ptr<TestWindow> window;
    std::unique_ptr<Sender> sender;
};

START_JUCE_APPLICATION (App)
```

`CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.22)
project(LateKeys VERSION 1 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
add_subdirectory(${JUCE_DIR} juce EXCLUDE_FROM_ALL)
juce_add_gui_app(LateKeys PRODUCT_NAME LateKeys)
target_sources(LateKeys PRIVATE Main.cpp)
target_compile_definitions(LateKeys PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(LateKeys PRIVATE juce::juce_gui_basics X11)
```

```sh
cmake -S . -B build -DJUCE_DIR=/path/to/JUCE -DCMAKE_BUILD_TYPE=Release && cmake --build build --target LateKeys
LateKeys 300 30   # 300 key presses, 30 ms of work after each drawing
```

**Expected:** every key press is handled as soon as the message thread is free.

**Actual:** 300 key presses in each run, on `develop` at `251ce1eb42`:

| Work after drawing | Not handled within 500 ms | With the fix below |
| --- | --- | --- |
| none | 0 | 0 |
| 10 ms | 0 | 0 |
| 20 ms | 16 | 0 |
| 30 ms | 24 | 0 |

All 40 late keys were in Xlib's queue when the program looked there, and all 40 were handled once the window was repainted.

## Root cause

In `modules/juce_gui_basics/native/juce_XWindowSystem_linux.cpp`, line numbers from `251ce1eb42`:

1. The event loop handles messages from JUCE's internal queue, for up to 100 ms before it looks at the X connection again.
2. One of them is the timer for the vertical blank. It draws the window, and the picture goes to the server with `XShmPutImage`.
3. The next message takes longer than a frame. Meanwhile the server sends the completion event of the picture, and a key press.
4. The timer for the vertical blank comes again, in the same round, and calls `processPendingPaintsForWindow()` (line 2718). `xCheckTypedWindowEvent (display, windowH, shmCompletionEvent, &evt)` (line 2729) reads both events into Xlib's queue, and takes out only the completion event.
5. The connection is no longer readable, so `poll()` does not wake for it, and `afterXRequest()` (line 3953) has not been called. The key stays in Xlib's queue.

If something is drawn again soon, the key is late by about a frame. It is noticed when that was the last repaint, for example with a single key press in a window that is otherwise still.

### The same with Xlib alone

A second connection sends a key press and its release, then the first connection does nothing but the check:

```
before:          connection readable, 0 events in Xlib's queue
after the check: connection not readable, 2 events in Xlib's queue, after-function called 0 times
after a request: 2 events in Xlib's queue, after-function called once
```

## Proposed fix

Look at the queue after the check too, as after a request:

```diff
--- a/modules/juce_gui_basics/native/juce_XWindowSystem_linux.cpp
+++ b/modules/juce_gui_basics/native/juce_XWindowSystem_linux.cpp
@@ -2728,6 +2728,10 @@ void XWindowSystem::processPendingPaintsForWindow (::Window windowH)
         XEvent evt;
         while (X11Symbols::getInstance()->xCheckTypedWindowEvent (display, windowH, shmCompletionEvent, &evt))
             removePendingPaintForWindow (windowH);
+
+        // The check reads everything the server has sent into Xlib's queue, but it isn't a request,
+        // so Xlib doesn't call the after-function.
+        afterXRequest (display);
     }
    #endif
 }
```

I tested it with the program above only. The other calls of this kind in the file (`XCheckTypedWindowEvent` in lines 1664 and 4525, `XCheckWindowEvent` in lines 1991 and 3338) may need the same; I have not examined them.

## What Evenflow does until then

`app/src/queued_input.cpp` looks into Xlib's queue every 30 ms, and if anything lies there it makes one request (`XSync`), after which JUCE handles it. A key is then late by 30 ms at most, and we need no changed copy of JUCE. It can go once we use a version of JUCE with a fix.
