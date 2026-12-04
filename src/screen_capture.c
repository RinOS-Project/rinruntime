/* SPDX-License-Identifier: MIT */
/* Client-side screen capture session state machine. See screen_capture.h.
 * This file contains no platform or authorization logic: it validates
 * configuration and delivered frames against the negotiated limits and
 * enforces the one-outstanding-frame rule. */

#include "rinruntime/screen_capture.h"

#include <stdlib.h>
#include <string.h>

struct RinScreenCaptureSession {
    RinScreenCaptureTransportV1 transport;
    int started;
    uint64_t cookie;
    RinScreenCaptureConfigV1 config;
    int frame_outstanding;
    uint64_t outstanding_sequence;
    uint64_t last_sequence;
    int have_sequence;
};

int rin_screen_capture_config_v1_is_valid(
    const RinScreenCaptureConfigV1* config) {
    if (!config) return 0;
    if (config->struct_size < sizeof(RinScreenCaptureConfigV1)) return 0;
    if (config->version != RIN_SCREEN_CAPTURE_VERSION) return 0;
    if (config->mode != RIN_SCREEN_CAPTURE_MODE_SINGLE &&
        config->mode != RIN_SCREEN_CAPTURE_MODE_CONTINUOUS) return 0;
    if (config->target.struct_size < sizeof(RinScreenCaptureTargetV1))
        return 0;
    if (config->target.kind != RIN_SCREEN_CAPTURE_TARGET_OUTPUT &&
        config->target.kind != RIN_SCREEN_CAPTURE_TARGET_WINDOW) return 0;
    if (config->preferred_format != 0 &&
        config->preferred_format != RIN_SCREEN_CAPTURE_FORMAT_BGRA8888 &&
        config->preferred_format != RIN_SCREEN_CAPTURE_FORMAT_RGBX8888 &&
        config->preferred_format != RIN_SCREEN_CAPTURE_FORMAT_NV12)
        return 0;
    return 1;
}

static int transport_is_valid(const RinScreenCaptureTransportV1* t) {
    if (!t) return 0;
    if (t->struct_size < sizeof(RinScreenCaptureTransportV1)) return 0;
    if (t->version != RIN_SCREEN_CAPTURE_VERSION) return 0;
    if (!t->open || !t->next_frame || !t->release_frame || !t->close)
        return 0;
    return 1;
}

RinScreenCaptureSession* rin_screen_capture_session_create(
    const RinScreenCaptureTransportV1* transport) {
    if (!transport_is_valid(transport)) return NULL;
    RinScreenCaptureSession* s =
        (RinScreenCaptureSession*)calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->transport = *transport;
    return s;
}

int rin_screen_capture_stop(RinScreenCaptureSession* session) {
    if (!session) return RIN_SCREEN_CAPTURE_ERROR_INVALID;
    if (!session->started) return RIN_SCREEN_CAPTURE_OK;
    if (session->frame_outstanding) {
        (void)session->transport.release_frame(
            session->transport.context, session->cookie,
            session->outstanding_sequence);
        session->frame_outstanding = 0;
    }
    int32_t rc = session->transport.close(session->transport.context,
                                          session->cookie);
    session->started = 0;
    session->cookie = 0;
    session->have_sequence = 0;
    return rc == 0 ? RIN_SCREEN_CAPTURE_OK : RIN_SCREEN_CAPTURE_ERROR_TRANSPORT;
}

void rin_screen_capture_session_destroy(RinScreenCaptureSession* session) {
    if (!session) return;
    (void)rin_screen_capture_stop(session);
    free(session);
}

int rin_screen_capture_start(
    RinScreenCaptureSession* session,
    const RinScreenCaptureConfigV1* config) {
    if (!session || !rin_screen_capture_config_v1_is_valid(config))
        return RIN_SCREEN_CAPTURE_ERROR_INVALID;
    if (session->started) return RIN_SCREEN_CAPTURE_ERROR_STATE;
    uint64_t cookie = 0;
    int32_t rc = session->transport.open(session->transport.context, config,
                                         &cookie);
    if (rc != 0) {
        return rc == RIN_SCREEN_CAPTURE_ERROR_NOT_AUTHORIZED
                   ? RIN_SCREEN_CAPTURE_ERROR_NOT_AUTHORIZED
                   : RIN_SCREEN_CAPTURE_ERROR_TRANSPORT;
    }
    session->config = *config;
    session->cookie = cookie;
    session->started = 1;
    session->have_sequence = 0;
    return RIN_SCREEN_CAPTURE_OK;
}

int rin_screen_capture_acquire_frame(
    RinScreenCaptureSession* session, RinScreenCaptureFrameV1* frame_out) {
    if (!session || !frame_out) return RIN_SCREEN_CAPTURE_ERROR_INVALID;
    if (!session->started) return RIN_SCREEN_CAPTURE_ERROR_STATE;
    if (session->frame_outstanding) return RIN_SCREEN_CAPTURE_ERROR_STATE;
    RinScreenCaptureFrameV1 frame;
    memset(&frame, 0, sizeof(frame));
    int32_t rc = session->transport.next_frame(session->transport.context,
                                               session->cookie, &frame);
    if (rc != 0) {
        return rc == RIN_SCREEN_CAPTURE_ERROR_NO_FRAME
                   ? RIN_SCREEN_CAPTURE_ERROR_NO_FRAME
                   : RIN_SCREEN_CAPTURE_ERROR_TRANSPORT;
    }
    /* Validate the delivered frame against the negotiated limits before
     * the caller can see any pixel. A bad frame is released immediately
     * and the session stays usable. */
    int failure = 0;
    if (frame.struct_size < sizeof(RinScreenCaptureFrameV1))
        failure = RIN_SCREEN_CAPTURE_ERROR_INVALID;
    else if (!frame.data || frame.data_size == 0)
        failure = RIN_SCREEN_CAPTURE_ERROR_INVALID;
    else if (frame.width == 0 || frame.height == 0)
        failure = RIN_SCREEN_CAPTURE_ERROR_INVALID;
    else if (frame.flags & ~RIN_SCREEN_CAPTURE_FRAME_KNOWN_FLAGS)
        failure = RIN_SCREEN_CAPTURE_ERROR_INVALID;
    else if ((session->config.max_width &&
              frame.width > session->config.max_width) ||
             (session->config.max_height &&
              frame.height > session->config.max_height) ||
             (session->config.max_frame_bytes &&
              frame.data_size > session->config.max_frame_bytes))
        failure = RIN_SCREEN_CAPTURE_ERROR_FRAME_TOO_LARGE;
    else if (session->have_sequence &&
             frame.sequence <= session->last_sequence)
        failure = RIN_SCREEN_CAPTURE_ERROR_SEQUENCE;
    if (failure) {
        (void)session->transport.release_frame(session->transport.context,
                                               session->cookie,
                                               frame.sequence);
        return failure;
    }
    session->frame_outstanding = 1;
    session->outstanding_sequence = frame.sequence;
    session->last_sequence = frame.sequence;
    session->have_sequence = 1;
    *frame_out = frame;
    return RIN_SCREEN_CAPTURE_OK;
}

int rin_screen_capture_release_frame(RinScreenCaptureSession* session) {
    if (!session) return RIN_SCREEN_CAPTURE_ERROR_INVALID;
    if (!session->frame_outstanding) return RIN_SCREEN_CAPTURE_ERROR_STATE;
    int32_t rc = session->transport.release_frame(
        session->transport.context, session->cookie,
        session->outstanding_sequence);
    session->frame_outstanding = 0;
    if (session->config.mode == RIN_SCREEN_CAPTURE_MODE_SINGLE) {
        (void)rin_screen_capture_stop(session);
    }
    return rc == 0 ? RIN_SCREEN_CAPTURE_OK : RIN_SCREEN_CAPTURE_ERROR_TRANSPORT;
}

int rin_screen_capture_snapshot(
    const RinScreenCaptureTransportV1* transport,
    const RinScreenCaptureConfigV1* config,
    uint8_t* copy_buffer, uint32_t copy_capacity,
    RinScreenCaptureFrameV1* frame_out) {
    if (!copy_buffer || !frame_out)
        return RIN_SCREEN_CAPTURE_ERROR_INVALID;
    if (!config || config->mode != RIN_SCREEN_CAPTURE_MODE_SINGLE)
        return RIN_SCREEN_CAPTURE_ERROR_INVALID;
    RinScreenCaptureSession* s = rin_screen_capture_session_create(transport);
    if (!s) return RIN_SCREEN_CAPTURE_ERROR_INVALID;
    int rc = rin_screen_capture_start(s, config);
    if (rc != RIN_SCREEN_CAPTURE_OK) {
        rin_screen_capture_session_destroy(s);
        return rc;
    }
    RinScreenCaptureFrameV1 frame;
    rc = rin_screen_capture_acquire_frame(s, &frame);
    if (rc == RIN_SCREEN_CAPTURE_OK) {
        if (frame.data_size > copy_capacity) {
            rc = RIN_SCREEN_CAPTURE_ERROR_FRAME_TOO_LARGE;
        } else {
            memcpy(copy_buffer, frame.data, frame.data_size);
            *frame_out = frame;
            frame_out->data = copy_buffer;
        }
        (void)rin_screen_capture_release_frame(s);
    }
    rin_screen_capture_session_destroy(s);
    return rc;
}
