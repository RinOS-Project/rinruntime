/* SPDX-License-Identifier: MIT */
/*
 * EventLoop due-timer fairness: a timer that re-registers itself as due,
 * a full queue, and timers that share a deadline must all make progress in a
 * bounded number of turns, and due timers must dispatch in deadline order.
 */
#include <rinruntime/event_loop.hpp>

#include <cassert>
#include <cstddef>
#include <cstdint>

namespace {

using RinRuntime::Event;
using RinRuntime::EventLoop;
using RinRuntime::EventType;

Event tagged(std::uint32_t key) {
    Event event;
    event.type = EventType::KeyDown;
    event.key = key;
    return event;
}

/* Run turns until `loop` is empty or the budget runs out.  Returns the number
 * of turns used, or the budget plus one if work remained. */
std::size_t drain(EventLoop& loop, std::uint64_t now, std::size_t budget,
                  std::size_t& timerDispatches, std::size_t& eventDispatches) {
    for (std::size_t turn = 0u; turn < budget; ++turn) {
        Event output;
        if (!loop.runOne(now, &output)) {
            if (loop.pendingEvents() == 0u) return turn;
            continue;
        }
        if (output.type == EventType::KeyDown && output.key >= 1000u)
            ++timerDispatches;
        else
            ++eventDispatches;
    }
    return budget + 1u;
}

void testDueTimersDispatchInDeadlineOrder() {
    EventLoop loop;
    assert(loop.scheduleAt(5u, tagged(3u)) != 0u);
    assert(loop.scheduleAt(3u, tagged(2u)) != 0u);
    assert(loop.scheduleAt(9u, tagged(4u)) != 0u);
    Event out;
    assert(loop.runOne(10u, &out) && out.key == 2u);
    assert(loop.runOne(10u, &out) && out.key == 3u);
    assert(loop.runOne(10u, &out) && out.key == 4u);
    assert(!loop.runOne(10u, &out));
}

void testSelfReschedulingTimerDoesNotStarveEvents() {
    EventLoop loop;
    std::size_t timers = 0u;
    std::size_t events = 0u;
    /* A due timer is re-armed at `now` after each dispatch, so it is always
     * due.  Queue events must still drain within a bounded number of turns. */
    const std::uint64_t now = 100u;
    assert(loop.scheduleAt(now, tagged(1000u)) != 0u);
    for (std::uint32_t index = 0u; index < 40u; ++index)
        assert(loop.post(tagged(index)));

    std::size_t turns = 0u;
    while (events < 40u && turns < 200u) {
        Event output;
        assert(loop.runOne(now, &output));
        ++turns;
        if (output.key == 1000u) {
            ++timers;
            /* Re-arm: the timer is due again immediately. */
            assert(loop.scheduleAt(now, tagged(1000u)) != 0u);
        } else {
            ++events;
        }
    }
    assert(events == 40u);
    assert(turns <= 2u * 40u + 2u);
    assert(timers >= 1u);
}

void testFullQueueStillAdmitsTimerDispatch() {
    EventLoop loop;
    std::uint32_t admitted = 0u;
    while (loop.post(tagged(admitted))) ++admitted;
    assert(admitted > 0u);
    assert(!loop.post(tagged(9999u)));
    assert(loop.scheduleAt(1u, tagged(1000u)) != 0u);

    /* With a due timer and a full queue, both must dispatch in bounded turns. */
    std::size_t timers = 0u;
    std::size_t events = 0u;
    const std::size_t budget = static_cast<std::size_t>(admitted) * 2u + 4u;
    std::size_t turn = 0u;
    for (; turn < budget && loop.pendingEvents() != 0u; ++turn) {
        Event output;
        if (!loop.runOne(10u, &output)) break;
        if (output.key == 1000u) ++timers; else ++events;
    }
    assert(timers == 1u);
    assert(events == admitted);
    assert(loop.pendingEvents() == 0u);
    assert(turn <= budget);
}

void testEqualDeadlinesBothDispatch() {
    EventLoop loop;
    assert(loop.scheduleAt(5u, tagged(1000u)) != 0u);
    assert(loop.scheduleAt(5u, tagged(1001u)) != 0u);
    assert(loop.post(tagged(7u)));
    std::size_t timers = 0u;
    std::size_t events = 0u;
    const std::size_t turns = drain(loop, 10u, 8u, timers, events);
    assert(turns <= 8u);
    assert(timers == 2u);
    assert(events == 1u);
}

}  // namespace

int main() {
    testDueTimersDispatchInDeadlineOrder();
    testSelfReschedulingTimerDoesNotStarveEvents();
    testFullQueueStillAdmitsTimerDispatch();
    testEqualDeadlinesBothDispatch();
    return 0;
}
