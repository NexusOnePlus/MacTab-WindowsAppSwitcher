#include "pch.h"
#include <condition_variable>
#include <thread>

#include "previews.h"
#include "common.h"
#include "diag.h"
#include "thumbnail.h"

namespace mactab::previews {
namespace {

std::mutex              g_lock;
std::condition_variable g_wake;

std::thread g_worker;
bool        g_stopping = false;
bool        g_haveJob  = false;

// Where results go. Kept here rather than on the job: the job is reset when it
// is dequeued, and a PostMessage with a null HWND is not an error, it posts to
// the calling thread's own queue, where nothing will ever read it.
HWND g_notifyWindow  = nullptr;
UINT g_notifyMessage = 0;

// One request to capture an app's windows. The notification target is copied
// onto the job when it is dequeued, so the worker never reads the globals that
// Stop clears, and a job that outlived a Stop cannot post to a window that is
// already gone.
struct Job {
    std::vector<HWND> windows;
    int               size    = 0;
    uint64_t          epoch   = 0;
    HWND              notify  = nullptr;
    UINT              message = 0;
};

Job g_job;

void WorkerMain() {
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(g_lock);
            g_wake.wait(lock, [] { return g_stopping || g_haveJob; });
            if (g_stopping)
                return;

            job      = std::move(g_job);
            g_job    = Job{};
            g_haveJob = false;
            job.notify  = g_notifyWindow;
            job.message = g_notifyMessage;
        }

        // Twice the tile: the panel letterboxes the picture to keep the
        // window's aspect ratio, so the drawn area is smaller than the tile and
        // a capture at tile size would be upscaled back.
        const int capture = (std::max)(job.size * 2, 64);

        for (size_t i = 0; i < job.windows.size(); ++i) {
            const double started = NowMs();
            Bitmap shot = thumbnail::Snapshot(job.windows[i], capture, capture);
            if (shot.Empty()) {
                MACTAB_WARN("previews: window %p produced no picture after %.1f ms",
                            static_cast<void*>(job.windows[i]), NowMs() - started);
                continue;
            }

            MACTAB_DIAG("previews: window %p captured %dx%d in %.1f ms",
                        static_cast<void*>(job.windows[i]), shot.width, shot.height,
                        NowMs() - started);

            auto* result = new Result{ job.epoch, static_cast<int>(i),
                                       std::move(shot) };

            if (!::PostMessageW(job.notify, job.message,
                                static_cast<WPARAM>(job.epoch),
                                reinterpret_cast<LPARAM>(result))) {
                MACTAB_WARN("previews: PostMessage failed (err %lu); dropping a tile",
                            ::GetLastError());
                delete result;
                break;
            }
        }
    }
}

} // namespace

bool Start(HWND notifyWindow, UINT notifyMessage) {
    std::lock_guard<std::mutex> guard(g_lock);
    if (g_worker.joinable())
        return true;

    g_notifyWindow  = notifyWindow;
    g_notifyMessage = notifyMessage;
    g_stopping      = false;

    g_worker = std::thread(WorkerMain);
    MACTAB_DIAG("previews: worker started");
    return true;
}

void Stop() {
    {
        std::lock_guard<std::mutex> guard(g_lock);
        if (!g_worker.joinable())
            return;

        g_stopping = true;
        g_haveJob  = false;
        g_job.windows.clear();
    }

    g_wake.notify_all();
    g_worker.join();

    g_notifyWindow  = nullptr;
    g_notifyMessage = 0;

    MACTAB_DIAG("previews: worker stopped");
}

void Request(const std::vector<HWND>& windows, int size, uint64_t epoch) {
    std::lock_guard<std::mutex> guard(g_lock);
    if (g_stopping || !g_worker.joinable())
        return;

    g_job.windows = windows;
    g_job.size    = size;
    g_job.epoch   = epoch;
    g_haveJob     = true;

    g_wake.notify_one();
    MACTAB_DIAG("previews: %zu window(s) queued at %d px (epoch %llu)",
                windows.size(), size, static_cast<unsigned long long>(epoch));
}

void Cancel() {
    std::lock_guard<std::mutex> guard(g_lock);
    g_haveJob = false;
    g_job.windows.clear();
}

} // namespace mactab::previews
