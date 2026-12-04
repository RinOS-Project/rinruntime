#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "rinruntime/screen_capture.h"

static uint8_t g_pixels[64 * 64 * 4];
static int g_authorized = 1;
static uint64_t g_seq = 0;
static uint32_t g_frame_bytes = 64;
static int g_released = 0;

static int32_t fake_open(void* ctx, const RinScreenCaptureConfigV1* cfg,
                         uint64_t* out) {
    (void)ctx; (void)cfg;
    if (!g_authorized) return RIN_SCREEN_CAPTURE_ERROR_NOT_AUTHORIZED;
    *out = 42; g_seq = 0; return 0;
}
static int32_t fake_next(void* ctx, uint64_t cookie,
                         RinScreenCaptureFrameV1* f) {
    (void)ctx; assert(cookie == 42);
    memset(f, 0, sizeof(*f));
    f->struct_size = sizeof(*f);
    f->format = RIN_SCREEN_CAPTURE_FORMAT_BGRA8888;
    f->width = 4; f->height = 4; f->stride = 16;
    f->sequence = ++g_seq; f->timestamp_ns = g_seq * 1000;
    f->data = g_pixels; f->data_size = g_frame_bytes;
    return 0;
}
static int32_t fake_release(void* ctx, uint64_t cookie, uint64_t seq) {
    (void)ctx; (void)cookie; (void)seq; g_released++; return 0;
}
static int32_t fake_close(void* ctx, uint64_t cookie) {
    (void)ctx; (void)cookie; return 0;
}

static RinScreenCaptureTransportV1 make_transport(void) {
    RinScreenCaptureTransportV1 t; memset(&t, 0, sizeof(t));
    t.struct_size = sizeof(t); t.version = RIN_SCREEN_CAPTURE_VERSION;
    t.open = fake_open; t.next_frame = fake_next;
    t.release_frame = fake_release; t.close = fake_close;
    return t;
}
static RinScreenCaptureConfigV1 make_config(uint32_t kind, uint16_t mode) {
    RinScreenCaptureConfigV1 c; memset(&c, 0, sizeof(c));
    c.struct_size = sizeof(c); c.version = RIN_SCREEN_CAPTURE_VERSION;
    c.mode = mode;
    c.target.struct_size = sizeof(c.target); c.target.kind = kind;
    c.target.id = 7;
    return c;
}

int main(void) {
    RinScreenCaptureTransportV1 t = make_transport();
    /* invalid configs */
    RinScreenCaptureConfigV1 bad = make_config(99, 2);
    assert(!rin_screen_capture_config_v1_is_valid(&bad));
    assert(rin_screen_capture_config_v1_is_valid(&(RinScreenCaptureConfigV1){0}) == 0);

    /* unauthorized open propagates NOT_AUTHORIZED, no session state */
    g_authorized = 0;
    RinScreenCaptureSession* s = rin_screen_capture_session_create(&t);
    assert(s);
    RinScreenCaptureConfigV1 c = make_config(RIN_SCREEN_CAPTURE_TARGET_OUTPUT,
                                             RIN_SCREEN_CAPTURE_MODE_CONTINUOUS);
    assert(rin_screen_capture_start(s, &c) == RIN_SCREEN_CAPTURE_ERROR_NOT_AUTHORIZED);
    g_authorized = 1;

    /* continuous: two frames, monotonic sequence enforced */
    assert(rin_screen_capture_start(s, &c) == RIN_SCREEN_CAPTURE_OK);
    RinScreenCaptureFrameV1 f;
    assert(rin_screen_capture_acquire_frame(s, &f) == RIN_SCREEN_CAPTURE_OK);
    assert(f.sequence == 1 && f.data == g_pixels);
    assert(rin_screen_capture_acquire_frame(s, &f) == RIN_SCREEN_CAPTURE_ERROR_STATE);
    assert(rin_screen_capture_release_frame(s) == RIN_SCREEN_CAPTURE_OK);
    assert(rin_screen_capture_acquire_frame(s, &f) == RIN_SCREEN_CAPTURE_OK);
    assert(f.sequence == 2);
    assert(rin_screen_capture_stop(s) == RIN_SCREEN_CAPTURE_OK);
    rin_screen_capture_session_destroy(s);

    /* oversized frame rejected as FRAME_TOO_LARGE */
    s = rin_screen_capture_session_create(&t);
    c = make_config(RIN_SCREEN_CAPTURE_TARGET_WINDOW, RIN_SCREEN_CAPTURE_MODE_CONTINUOUS);
    c.max_frame_bytes = 32; g_frame_bytes = 64;
    assert(rin_screen_capture_start(s, &c) == RIN_SCREEN_CAPTURE_OK);
    assert(rin_screen_capture_acquire_frame(s, &f) == RIN_SCREEN_CAPTURE_ERROR_FRAME_TOO_LARGE);
    rin_screen_capture_session_destroy(s);
    g_frame_bytes = 64;

    /* snapshot convenience path copies pixels */
    uint8_t buf[256]; RinScreenCaptureFrameV1 sf;
    c = make_config(RIN_SCREEN_CAPTURE_TARGET_WINDOW, RIN_SCREEN_CAPTURE_MODE_SINGLE);
    assert(rin_screen_capture_snapshot(&t, &c, buf, sizeof(buf), &sf) == RIN_SCREEN_CAPTURE_OK);
    assert(sf.data == buf && sf.data_size == 64);
    assert(g_released >= 3);
    printf("screen_capture_test: PASS\n");
    return 0;
}
