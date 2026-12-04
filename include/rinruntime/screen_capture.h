/* SPDX-License-Identifier: MIT */
/* Public screen capture client API.
 *
 * A capture session delivers composed frames for one target: a whole
 * output (display) or a single window. Pixels are only ever produced for
 * sessions the platform capture authority has authorized; this client
 * library performs no authorization itself and never synthesizes frames.
 * Authorization, user consent, redaction of protected surfaces and
 * auditing are platform responsibilities behind the transport contract.
 *
 * The platform supplies a RinScreenCaptureTransportV1 (open / next_frame /
 * release_frame / close). This library owns the client-side session state
 * machine and validates every frame against the negotiated limits before
 * handing it to the caller.
 */

#ifndef RIN_RINRUNTIME_SCREEN_CAPTURE_H
#define RIN_RINRUNTIME_SCREEN_CAPTURE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RIN_SCREEN_CAPTURE_VERSION 1u

/* Status codes: zero is success, negative values are failures. */
#define RIN_SCREEN_CAPTURE_OK 0
#define RIN_SCREEN_CAPTURE_ERROR_INVALID (-1)
#define RIN_SCREEN_CAPTURE_ERROR_STATE (-2)
#define RIN_SCREEN_CAPTURE_ERROR_NOT_AUTHORIZED (-3)
#define RIN_SCREEN_CAPTURE_ERROR_FRAME_TOO_LARGE (-4)
#define RIN_SCREEN_CAPTURE_ERROR_SEQUENCE (-5)
#define RIN_SCREEN_CAPTURE_ERROR_TRANSPORT (-6)
#define RIN_SCREEN_CAPTURE_ERROR_NO_FRAME (-7)

typedef enum RinScreenCaptureTargetKind {
    RIN_SCREEN_CAPTURE_TARGET_OUTPUT = 1,
    RIN_SCREEN_CAPTURE_TARGET_WINDOW = 2
} RinScreenCaptureTargetKind;

typedef enum RinScreenCaptureMode {
    /* Deliver exactly one frame, then the session ends. */
    RIN_SCREEN_CAPTURE_MODE_SINGLE = 1,
    /* Deliver frames until stopped. */
    RIN_SCREEN_CAPTURE_MODE_CONTINUOUS = 2
} RinScreenCaptureMode;

typedef enum RinScreenCapturePixelFormat {
    RIN_SCREEN_CAPTURE_FORMAT_BGRA8888 = 1,
    RIN_SCREEN_CAPTURE_FORMAT_RGBX8888 = 2,
    RIN_SCREEN_CAPTURE_FORMAT_NV12 = 3
} RinScreenCapturePixelFormat;

/* Frame flag: protected content in this frame was redacted by the
 * platform before delivery; the pixels never contain protected surfaces. */
#define RIN_SCREEN_CAPTURE_FRAME_FLAG_REDACTED UINT32_C(0x00000001)
/* Frame flag: one or more frames were dropped before this frame because
 * the bounded delivery buffer was full. Drops are accounted, not silent. */
#define RIN_SCREEN_CAPTURE_FRAME_FLAG_DROPPED_BEFORE UINT32_C(0x00000002)
#define RIN_SCREEN_CAPTURE_FRAME_KNOWN_FLAGS \
    (RIN_SCREEN_CAPTURE_FRAME_FLAG_REDACTED | \
     RIN_SCREEN_CAPTURE_FRAME_FLAG_DROPPED_BEFORE)

typedef struct RinScreenCaptureTargetV1 {
    uint32_t struct_size;
    uint32_t kind; /* RinScreenCaptureTargetKind */
    /* Output index for TARGET_OUTPUT; window identifier (as reported by
     * window enumeration) for TARGET_WINDOW. */
    uint64_t id;
    uint64_t reserved[2];
} RinScreenCaptureTargetV1;

typedef struct RinScreenCaptureConfigV1 {
    uint32_t struct_size;
    uint16_t version;
    uint16_t mode; /* RinScreenCaptureMode */
    RinScreenCaptureTargetV1 target;
    /* Delivery limits. Zero selects the platform default; a delivered
     * frame larger than a nonzero limit is rejected, never truncated. */
    uint32_t max_width;
    uint32_t max_height;
    uint32_t max_frame_bytes;
    uint32_t preferred_format; /* RinScreenCapturePixelFormat, 0 = any */
    uint64_t reserved[2];
} RinScreenCaptureConfigV1;

/* A borrowed frame. data stays valid until
 * rin_screen_capture_release_frame() or session stop/destroy. */
typedef struct RinScreenCaptureFrameV1 {
    uint32_t struct_size;
    uint32_t format; /* RinScreenCapturePixelFormat */
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t flags; /* RIN_SCREEN_CAPTURE_FRAME_FLAG_* */
    uint64_t sequence;
    uint64_t timestamp_ns; /* monotonic clock */
    const uint8_t* data;
    uint32_t data_size;
    uint32_t reserved0;
    uint64_t reserved[2];
} RinScreenCaptureFrameV1;

/* Platform transport contract. The platform implementation is the
 * authorization owner: open() must fail with
 * RIN_SCREEN_CAPTURE_ERROR_NOT_AUTHORIZED unless the session has been
 * authorized (including user consent where the platform requires it). */
typedef int32_t (*RinScreenCaptureTransportOpenFn)(
    void* context, const RinScreenCaptureConfigV1* config,
    uint64_t* session_cookie_out);
typedef int32_t (*RinScreenCaptureTransportNextFrameFn)(
    void* context, uint64_t session_cookie,
    RinScreenCaptureFrameV1* frame_out);
typedef int32_t (*RinScreenCaptureTransportReleaseFrameFn)(
    void* context, uint64_t session_cookie, uint64_t sequence);
typedef int32_t (*RinScreenCaptureTransportCloseFn)(
    void* context, uint64_t session_cookie);

typedef struct RinScreenCaptureTransportV1 {
    uint32_t struct_size;
    uint16_t version;
    uint16_t flags;
    void* context;
    RinScreenCaptureTransportOpenFn open;
    RinScreenCaptureTransportNextFrameFn next_frame;
    RinScreenCaptureTransportReleaseFrameFn release_frame;
    RinScreenCaptureTransportCloseFn close;
    uint64_t reserved[4];
} RinScreenCaptureTransportV1;

typedef struct RinScreenCaptureSession RinScreenCaptureSession;

/* Validates a config without opening anything. */
int rin_screen_capture_config_v1_is_valid(
    const RinScreenCaptureConfigV1* config);

RinScreenCaptureSession* rin_screen_capture_session_create(
    const RinScreenCaptureTransportV1* transport);
void rin_screen_capture_session_destroy(RinScreenCaptureSession* session);

/* Opens the platform session. Fails with NOT_AUTHORIZED when the
 * platform capture authority has not authorized this session. */
int rin_screen_capture_start(
    RinScreenCaptureSession* session,
    const RinScreenCaptureConfigV1* config);
/* Stops the session; an outstanding frame is released implicitly. Safe
 * to call on a session that was never started (returns OK). */
int rin_screen_capture_stop(RinScreenCaptureSession* session);

/* Acquires the next frame. Only one frame may be outstanding at a time.
 * In SINGLE mode a successful acquire ends the session after release. */
int rin_screen_capture_acquire_frame(
    RinScreenCaptureSession* session, RinScreenCaptureFrameV1* frame_out);
int rin_screen_capture_release_frame(RinScreenCaptureSession* session);

/* Convenience single-frame capture: create + start + acquire + release +
 * stop for MODE_SINGLE configs. The frame is copied into caller storage;
 * frame_out receives the metadata of the copied frame with data pointing
 * at copy_buffer. */
int rin_screen_capture_snapshot(
    const RinScreenCaptureTransportV1* transport,
    const RinScreenCaptureConfigV1* config,
    uint8_t* copy_buffer, uint32_t copy_capacity,
    RinScreenCaptureFrameV1* frame_out);

#ifdef __cplusplus
}
#endif

#endif /* RIN_RINRUNTIME_SCREEN_CAPTURE_H */
