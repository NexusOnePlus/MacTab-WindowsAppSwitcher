#pragma once

#include "pch.h"
#include "image.h"

// Window previews for the panel's window strip.
//
// PrintWindow drives the target's own paint path: it can take tens of
// milliseconds per window, and on a hung application it blocks for as long as
// the window takes to answer. Neither belongs on the UI thread, which owes the
// user a reveal in one frame. So the capture runs on a worker, one request at a
// time, and the results are posted back to the UI thread that owns the panel.
//
// Only the most recent request matters. Expanding an app, quitting one, or
// moving to another app replaces the list, and a picture of a window nobody is
// looking at is waste; Request replaces the queue and Cancel abandons it.
//
// A window that cannot be captured is simply not delivered. The panel keeps
// the app's icon on that tile, which is what it draws before the first picture
// lands anyway, so a failure is indistinguishable from a slow one and never a
// hole.

namespace mactab::previews {

// One delivered picture, heap-allocated by the worker and posted as lParam of
// the message Start was given. The receiver owns it.
struct Result {
    uint64_t epoch = 0;   // the gesture the picture was captured for
    int      index = 0;   // which window of that app
    Bitmap   bitmap;
};

// Spawn the worker. Safe to call again; the second call is a no-op.
bool Start(HWND notifyWindow, UINT notifyMessage);

// Join the worker. Anything queued is abandoned; anything already posted is
// still the receiver's to free.
void Stop();

// Replace whatever is queued with these windows, captured at `size` pixels and
// delivered with `epoch` so the receiver can drop a superseded result.
void Request(const std::vector<HWND>& windows, int size, uint64_t epoch);

// Drop the queued request. A capture already in flight finishes and is posted;
// the receiver's epoch check is what discards it.
void Cancel();

} // namespace mactab::previews
