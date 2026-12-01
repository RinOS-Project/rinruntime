/* SPDX-License-Identifier: MIT */
/*
 * EventLoop duplicate-handle parity: several logical watches on one native
 * handle with different masks must each receive level-ready notifications
 * without starving each other, and removing one must not disturb the rest.
 * The wait adapter is a real poll(2) call, so the results are compared with
 * the POSIX reference behaviour.
 */
#include <rinruntime/event_loop.hpp>

#include <cassert>
#include <cstddef>
#include <cstdint>

#if defined(__unix__) || defined(__APPLE__)
#include <poll.h>
#include <unistd.h>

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

struct PollContext {
    std::size_t rotation = 0u;
};

std::uint32_t toPoll(std::uint32_t events) {
    std::uint32_t result = 0u;
    if (events & EventLoop::WAIT_READABLE) result |= POLLIN;
    if (events & EventLoop::WAIT_WRITABLE) result |= POLLOUT;
    return result;
}

std::uint32_t fromPoll(short revents) {
    std::uint32_t result = 0u;
    if (revents & POLLIN) result |= EventLoop::WAIT_READABLE;
    if (revents & POLLOUT) result |= EventLoop::WAIT_WRITABLE;
    if (revents & POLLERR) result |= EventLoop::WAIT_ERROR;
    if (revents & POLLHUP) result |= EventLoop::WAIT_HANGUP;
    return result;
}

/* poll(2) adapter: one native poll for every logical request, then report the
 * first matching request, rotating the start so repeated level-ready results
 * cycle through the watches that share a handle. */
bool pollBackend(void* context, const EventLoop::WaitRequest* requests,
                 EventLoop::Size count, std::uint64_t, EventLoop::WaitResult* out) {
    PollContext* state = static_cast<PollContext*>(context);
    struct pollfd fds[16];
    for (EventLoop::Size index = 0u; index < count; ++index) {
        fds[index].fd = static_cast<int>(requests[index].nativeHandle);
        fds[index].events = static_cast<short>(toPoll(requests[index].events));
        fds[index].revents = 0;
    }
    if (count == 0u || poll(fds, count, 0) <= 0) return false;
    for (EventLoop::Size step = 0u; step < count; ++step) {
        const EventLoop::Size index =
            static_cast<EventLoop::Size>((state->rotation + step) % count);
        const std::uint32_t ready = fromPoll(fds[index].revents) &
                                    requests[index].events;
        if (ready == 0u) continue;
        out->id = requests[index].id;
        out->events = ready;
        state->rotation = static_cast<std::size_t>(index) + 1u;
        return true;
    }
    return false;
}

}  // namespace

int main() {
    int pipeFds[2] = {-1, -1};
    assert(pipe(pipeFds) == 0);
    const std::uint64_t readEnd = static_cast<std::uint64_t>(pipeFds[0]);

    EventLoop loop;
    PollContext context;
    /* Same handle, three logical requests with different masks. */
    const EventLoop::WaitId readOnly =
        loop.watch(readEnd, EventLoop::WAIT_READABLE, tagged(1u));
    const EventLoop::WaitId readAndError = loop.watch(
        readEnd, EventLoop::WAIT_READABLE | EventLoop::WAIT_ERROR, tagged(2u));
    const EventLoop::WaitId writeOnly =
        loop.watch(readEnd, EventLoop::WAIT_WRITABLE, tagged(3u));
    assert(readOnly != 0u && readAndError != 0u && writeOnly != 0u);

    /* Make the read end level-ready and drain the wait set for a while. */
    assert(write(pipeFds[1], "x", 1) == 1);
    std::size_t firstCount = 0u;
    std::size_t secondCount = 0u;
    std::size_t writeCount = 0u;
    for (int turn = 0; turn < 12; ++turn) {
        Event output;
        if (!loop.wait(0u, pollBackend, &context, &output)) continue;
        if (output.key == 1u) ++firstCount;
        else if (output.key == 2u) ++secondCount;
        else if (output.key == 3u) ++writeCount;
    }
    /* Both readable watches get turns; the write-only watch never does, since
     * the read end is not writable. */
    assert(firstCount >= 1u);
    assert(secondCount >= 1u);
    assert(writeCount == 0u);
    assert(firstCount + secondCount == 12u);

    /* Removing one readable watch leaves the other intact. */
    assert(loop.unwatch(readOnly));
    std::size_t remaining = 0u;
    for (int turn = 0; turn < 6; ++turn) {
        Event output;
        if (!loop.wait(0u, pollBackend, &context, &output)) continue;
        assert(output.key == 2u);
        ++remaining;
    }
    assert(remaining == 6u);

    /* Once the byte is consumed the handle is no longer readable, so no
     * readiness is reported even though the watch is still registered. */
    char byte = 0;
    assert(read(pipeFds[0], &byte, 1) == 1);
    Event output;
    assert(!loop.wait(0u, pollBackend, &context, &output));

    assert(loop.unwatch(readAndError));
    assert(loop.unwatch(writeOnly));
    close(pipeFds[0]);
    close(pipeFds[1]);
    return 0;
}

#else

int main() { return 0; }

#endif
