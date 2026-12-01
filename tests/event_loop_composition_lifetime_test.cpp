/* SPDX-License-Identifier: MIT */
/*
 * EventLoop composition lifetime: text passed to post() and scheduleAt() is
 * copied, so the producer may reuse or release its buffer immediately.
 * Invalid UTF-8 and selections inside a character are refused, and a
 * cancelled timer's payload is never read afterwards.
 */
#include <rinruntime/event_loop.hpp>

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

using RinRuntime::Event;
using RinRuntime::EventLoop;
using RinRuntime::EventType;

Event composition(const char* text, std::uint32_t size, std::uint32_t selStart,
                  std::uint32_t selEnd) {
    Event event;
    event.type = EventType::TextComposition;
    event.compositionText = text;
    event.compositionSize = size;
    event.compositionSelectionStart = selStart;
    event.compositionSelectionEnd = selEnd;
    return event;
}

bool sameText(const Event& event, const char* expected, std::uint32_t size) {
    return event.compositionSize == size && event.compositionText != nullptr &&
           std::memcmp(event.compositionText, expected, size) == 0;
}

void testPostCopiesTextBeforeDispatch() {
    EventLoop loop;
    char buffer[] = "\xE6\x97\xA5\xE6\x9C\xAC";  /* 日本 */
    const std::uint32_t size = static_cast<std::uint32_t>(sizeof(buffer) - 1u);
    assert(loop.post(composition(buffer, size, 0u, size)));
    /* The producer reuses its buffer straight away. */
    std::memset(buffer, 'X', sizeof(buffer) - 1u);

    Event output;
    assert(loop.runOne(0u, &output));
    assert(output.type == EventType::TextComposition);
    assert(sameText(output, "\xE6\x97\xA5\xE6\x9C\xAC", size));
    assert(output.compositionSelectionStart == 0u);
    assert(output.compositionSelectionEnd == size);
}

void testInvalidUtf8AndBoundariesAreRefused() {
    EventLoop loop;
    const char invalid[] = {static_cast<char>(0xff), 'a', 0};
    assert(!loop.post(composition(invalid, 2u, 0u, 2u)));
    /* A selection that starts inside the 3-byte character is refused. */
    const char japanese[] = "\xE6\x97\xA5";
    assert(!loop.post(composition(japanese, 3u, 1u, 3u)));
    assert(!loop.post(composition(japanese, 3u, 0u, 4u)));
    assert(loop.pendingEvents() == 0u);
    assert(loop.post(composition(japanese, 3u, 0u, 3u)));
    assert(loop.pendingEvents() == 1u);
}

void testCancelledTimerPayloadIsNotRead() {
    EventLoop loop;
    char first[] = "first";
    const EventLoop::TimerId cancelled =
        loop.scheduleAt(10u, composition(first, 5u, 0u, 5u));
    assert(cancelled != 0u);
    /* Release the buffer and cancel; then reuse the pool slot. */
    std::memset(first, 0, sizeof(first));
    assert(loop.cancelTimer(cancelled));
    assert(!loop.cancelTimer(cancelled));

    char second[] = "second";
    assert(loop.post(composition(second, 6u, 0u, 6u)));

    Event output;
    assert(loop.runOne(100u, &output));
    assert(sameText(output, "second", 6u));
    /* The cancelled timer never fires. */
    assert(!loop.runOne(100u, &output));
}

void testTimerAndPostKeepTheirOwnText() {
    EventLoop loop;
    char a[] = "alpha";
    char b[] = "beta";
    assert(loop.scheduleAt(5u, composition(a, 5u, 0u, 5u)) != 0u);
    assert(loop.post(composition(b, 4u, 0u, 4u)));
    std::memset(a, 'z', 5u);
    std::memset(b, 'z', 4u);

    Event output;
    assert(loop.runOne(10u, &output));
    assert(sameText(output, "beta", 4u) || sameText(output, "alpha", 5u));
    const bool firstWasPost = sameText(output, "beta", 4u);
    assert(loop.runOne(10u, &output));
    assert(firstWasPost ? sameText(output, "alpha", 5u)
                        : sameText(output, "beta", 4u));
}

}  // namespace

int main() {
    testPostCopiesTextBeforeDispatch();
    testInvalidUtf8AndBoundariesAreRefused();
    testCancelledTimerPayloadIsNotRead();
    testTimerAndPostKeepTheirOwnText();
    return 0;
}
