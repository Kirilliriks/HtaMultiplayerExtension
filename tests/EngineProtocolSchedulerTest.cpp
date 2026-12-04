// EngineProtocolSchedulerTest.cpp - offline test of the EngineProtocolScheduler (no game: its frames are RunFrame
// calls, the listener registration is stubbed). Build and run on any OS:
//   c++ -std=c++20 -I../engine-protocol/src/native/engine-protocol-sdk EngineProtocolSchedulerTest.cpp
//       ../engine-protocol/src/native/engine-protocol-sdk/tools/EngineProtocolScheduler.cpp
#include "tools/EngineProtocolScheduler.h"

#include <iostream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// no EngineProtocol here: registering a listener succeeds and does nothing
bool EngineListener::Add(EngineProtocolEventType, EngineProtocolListenerFunction, void*)
{
    return true;
}

void EngineListener::UnregisterListeners()
{
}

namespace
{
    int failures = 0;
    void Check(bool condition, std::string_view description)
    {
        std::cout << (condition ? "PASS " : "FAIL ") << description << '\n';
        failures += condition ? 0 : 1;
    }

    // frames until the scheduler's clock passed seconds from now
    void RunFramesFor(EngineProtocolScheduler& scheduler, double seconds)
    {
        const double end = scheduler.Now() + seconds;
        while (scheduler.Now() < end)
        {
            scheduler.RunFrame();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        scheduler.RunFrame();
    }
}

int main()
{
    EngineProtocolScheduler scheduler;
    Check(scheduler.Start(), "starts");

    std::vector<std::string> ran;
    scheduler.RunNextFrame([&] {
        ran.push_back("first");
        scheduler.RunNextFrame([&] { ran.push_back("scheduled by a task"); });
    });
    Check(ran.empty(), "nothing runs in the frame it is scheduled in");
    scheduler.RunFrame();
    Check(ran == std::vector<std::string>{"first"}, "the next frame runs it, not what it schedules");
    scheduler.RunFrame();
    Check(ran.size() == 2 && ran[1] == "scheduled by a task", "... which runs the frame after");

    int later = 0;
    EngineProtocolScheduler::Handle cancelled = scheduler.RunAfter(0.01, [&] { later += 100; });
    EngineProtocolScheduler::Handle timer = scheduler.RunAfter(0.05, [&] { ++later; });
    scheduler.Cancel(cancelled);
    scheduler.RunFrame();
    Check(later == 0 && cancelled == 0 && scheduler.IsScheduled(timer), "a timer waits; a cancelled one is gone");
    RunFramesFor(scheduler, 0.08);
    Check(later == 1 && !scheduler.IsScheduled(timer), "it runs once when due");

    int repeats = 0;
    EngineProtocolScheduler::Handle repeating = 0;
    repeating = scheduler.RunEvery(0.02, [&] {
        if (++repeats == 3)
        {
            scheduler.Cancel(repeating);  // a task may cancel itself
        }
    });
    RunFramesFor(scheduler, 0.2);
    Check(repeats == 3 && repeating == 0, "a repeating task runs until it cancels itself");

    int nested = 0;
    scheduler.RunNextFrame([&] {
        // a modal window: frames run inside the task
        scheduler.RunNextFrame([&] { ++nested; });
        scheduler.RunFrame();
        scheduler.RunFrame();
    });
    scheduler.RunFrame();
    Check(nested == 1, "frames run inside a task (a modal window) run what comes due");

    std::vector<std::string> order;
    EngineProtocolScheduler::Handle second = 0;
    scheduler.RunNextFrame([&] {
        order.push_back("modal opens");
        scheduler.RunFrame();  // a modal window's frame
        order.push_back(scheduler.IsScheduled(second) ? "second still waits" : "modal closes");
    });
    second = scheduler.RunNextFrame([&] { order.push_back("second"); });
    scheduler.RunFrame();
    Check(order == std::vector<std::string>{"modal opens", "second", "modal closes"},
          "a task due in the frame of one that shows a modal window runs in the modal's frames");

    std::vector<int> postedOrder;
    scheduler.Post([&] {
        postedOrder.push_back(1);
        scheduler.Post([&] { postedOrder.push_back(4); });
        scheduler.RunFrame();  // a modal window's frame
    });
    scheduler.Post([&] { postedOrder.push_back(2); });
    scheduler.Post([&] { postedOrder.push_back(3); });
    scheduler.RunFrame();
    Check(postedOrder == std::vector<int>{1, 2, 3, 4}, "posted tasks run in the order posted, across a modal window");
    int postedLater = 0;
    scheduler.Post([&] { scheduler.Post([&] { ++postedLater; }); });
    scheduler.RunFrame();
    Check(postedLater == 0, "a task posted by a posted one waits for the next frame");
    scheduler.RunFrame();
    Check(postedLater == 1, "... and runs then");

    int ticks = 0;
    int reentered = 0;
    bool inside = false;
    EngineProtocolScheduler::Handle ticking = scheduler.RunEvery(0.01, [&] {
        reentered += inside ? 1 : 0;
        if (++ticks == 1)
        {
            inside = true;
            RunFramesFor(scheduler, 0.05);  // its own modal window, open for several intervals
            inside = false;
        }
    });
    RunFramesFor(scheduler, 0.03);
    Check(reentered == 0 && ticks >= 2 && scheduler.IsScheduled(ticking),
          "a repeating task does not run inside its own modal window, and goes on after it");
    scheduler.Cancel(ticking);

    int posted = 0;
    std::thread other([&] { scheduler.Post([&] { ++posted; }); });
    other.join();
    Check(posted == 0, "a task posted from another thread waits for a frame");
    scheduler.RunFrame();
    Check(posted == 1, "... and runs on the frame's thread");

    std::cout << (failures == 0 ? "ALL PASSED" : "FAILED") << " (" << failures << " failures)\n";
    return failures == 0 ? 0 : 1;
}
