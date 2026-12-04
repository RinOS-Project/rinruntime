/* SPDX-License-Identifier: MIT */
/* Compositor-backed transport for the public screen capture API.
 *
 * Mirrors the compositor connection pattern used by the window API:
 * a private unix stream socket, a HELLO negotiation, and fixed-size
 * request/reply messages whose header carries the status. Capture
 * frames travel through a shared-memory region this library creates
 * per session (the compositor writes the frame, then replies with the
 * frame metadata). Authorization, consent, redaction of protected
 * surfaces and auditing stay on the platform side of the protocol;
 * this file only moves bytes for sessions the platform authorized.
 */
#include <rinruntime/screen_capture_compositor_transport.h>

#include "platform.h"
#include "private_service_socket.h"

#include <rin/ipc/shm_abi.h>
#include <rinruntime/rin_compositor_protocol.h>

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define CAPTURE_TRANSPORT_MAX_PAYLOAD 16384u
/* The session state machine in screen_capture.c rejects frames above
 * the negotiated client limits; the shared region is sized by the
 * platform ceiling so any authorized frame fits. */
#define CAPTURE_TRANSPORT_REGION_BYTES (64u * 1024u * 1024u)

typedef struct CaptureTransport {
    int fd;
    uint32_t protocol_version;
    uint32_t next_request_id;
    uint32_t name_counter;
    int shm_handle;
    uint8_t* shm_address;
    char shm_name[RIN_SHM_NAME_MAX];
    uint32_t session_id;
    uint64_t last_sequence;
} CaptureTransport;

static int send_exact(CaptureTransport* t, const void* data, size_t size) {
    const uint8_t* p = (const uint8_t*)data;
    while (size > 0) {
        ssize_t n = send(t->fd, p, size, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        p += (size_t)n;
        size -= (size_t)n;
    }
    return 0;
}

static int receive_exact(CaptureTransport* t, void* data, size_t size) {
    uint8_t* p = (uint8_t*)data;
    while (size > 0) {
        ssize_t n = recv(t->fd, p, size, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        p += (size_t)n;
        size -= (size_t)n;
    }
    return 0;
}

static void drop_connection(CaptureTransport* t) {
    if (t->fd >= 0) close(t->fd);
    t->fd = -1;
    t->session_id = 0;
}

static void drop_region(CaptureTransport* t) {
    if (t->shm_address) {
        (void)rin_shm_dt(t->shm_handle, t->shm_address);
        t->shm_address = NULL;
    } else if (t->shm_handle >= 0) {
        (void)rin_shm_dt(t->shm_handle, NULL);
    }
    t->shm_handle = -1;
    t->shm_name[0] = '\0';
}

/* One request/reply round trip. Returns 0 and sets *status_out to the
 * platform status (0 or a negative errno value) on success. */
static int rpc(CaptureTransport* t, uint32_t type, const void* payload,
               uint32_t payload_size, void* reply_payload,
               uint32_t reply_capacity, uint32_t* reply_size_out,
               int32_t* status_out) {
    RinCompositorHeader request;
    RinCompositorHeader reply;
    uint8_t discard[256];
    if (reply_size_out) *reply_size_out = 0;
    if (status_out) *status_out = -1;
    if (t->fd < 0) return -1;
    if (payload_size > CAPTURE_TRANSPORT_MAX_PAYLOAD ||
        (payload_size != 0 && !payload))
        return -1;
    uint32_t request_id = t->next_request_id++;
    if (request_id == 0) request_id = t->next_request_id++;
    memset(&request, 0, sizeof(request));
    request.magic = RIN_COMPOSITOR_MAGIC;
    request.version = t->protocol_version;
    request.type = type;
    request.payload_size = payload_size;
    request.request_id = request_id;
    if (send_exact(t, &request, sizeof(request)) != 0 ||
        (payload_size != 0 && send_exact(t, payload, payload_size) != 0)) {
        drop_connection(t);
        return -1;
    }
    if (receive_exact(t, &reply, sizeof(reply)) != 0 ||
        reply.magic != RIN_COMPOSITOR_MAGIC || reply.type != type ||
        reply.request_id != request_id ||
        reply.version != request.version ||
        reply.payload_size > CAPTURE_TRANSPORT_MAX_PAYLOAD) {
        drop_connection(t);
        return -1;
    }
    if (reply.payload_size != 0) {
        if (reply.payload_size > reply_capacity || !reply_payload) {
            if (reply.payload_size <= sizeof(discard) &&
                receive_exact(t, discard, reply.payload_size) != 0) {
                drop_connection(t);
                return -1;
            } else if (reply.payload_size > sizeof(discard)) {
                drop_connection(t);
                return -1;
            }
        } else if (receive_exact(t, reply_payload, reply.payload_size) !=
                   0) {
            drop_connection(t);
            return -1;
        }
    }
    if (reply_size_out) *reply_size_out = reply.payload_size;
    if (status_out) *status_out = (int32_t)reply.reserved;
    return 0;
}

static int map_status(int32_t status) {
    switch (status) {
        case 0:
            return RIN_SCREEN_CAPTURE_OK;
        case -EPERM:
        case -EACCES:
            return RIN_SCREEN_CAPTURE_ERROR_NOT_AUTHORIZED;
        case -EAGAIN:
            return RIN_SCREEN_CAPTURE_ERROR_NO_FRAME;
        case -EMSGSIZE:
        case -ENOSPC:
            return RIN_SCREEN_CAPTURE_ERROR_FRAME_TOO_LARGE;
        case -EINVAL:
            return RIN_SCREEN_CAPTURE_ERROR_INVALID;
        default:
            return RIN_SCREEN_CAPTURE_ERROR_TRANSPORT;
    }
}

static int negotiate(CaptureTransport* t) {
    RinCompositorHelloV1 hello;
    RinCompositorHelloV1 reply;
    uint32_t reply_size = 0;
    int32_t status = -1;
    memset(&hello, 0, sizeof(hello));
    hello.struct_size = sizeof(hello);
    hello.version = 1u;
    hello.min_protocol_version = RIN_COMPOSITOR_MIN_PROTOCOL_VERSION;
    hello.max_protocol_version = RIN_COMPOSITOR_PROTOCOL_VERSION;
    hello.features = RIN_COMPOSITOR_FEATURE_SHM_BUFFERS |
                     RIN_COMPOSITOR_FEATURE_SCREEN_CAPTURE;
    t->protocol_version = RIN_COMPOSITOR_PROTOCOL_VERSION;
    if (rpc(t, RIN_COMPOSITOR_HELLO, &hello, sizeof(hello), &reply,
            sizeof(reply), &reply_size, &status) != 0 ||
        status != 0 || reply_size != sizeof(reply) ||
        !rin_compositor_hello_valid(&reply) ||
        reply.min_protocol_version != reply.max_protocol_version ||
        reply.min_protocol_version < RIN_COMPOSITOR_MIN_PROTOCOL_VERSION ||
        reply.max_protocol_version > RIN_COMPOSITOR_PROTOCOL_VERSION)
        return -1;
    if ((reply.features & RIN_COMPOSITOR_FEATURE_SCREEN_CAPTURE) == 0)
        return -1;
    t->protocol_version = reply.max_protocol_version;
    return 0;
}

static int connect_compositor(CaptureTransport* t) {
    if (t->fd >= 0) return 0;
    int fd = rinruntime_create_private_unix_stream_socket();
    if (fd < 0) return -1;
    struct sockaddr_un address;
    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    strncpy(address.sun_path, RIN_COMPOSITOR_SOCKET_PATH,
            sizeof(address.sun_path) - 1u);
    if (connect(fd, (const struct sockaddr*)&address, sizeof(address)) !=
        0) {
        close(fd);
        return -1;
    }
    t->fd = fd;
    if (negotiate(t) != 0) {
        drop_connection(t);
        return -1;
    }
    return 0;
}

static int32_t transport_open(void* context,
                              const RinScreenCaptureConfigV1* config,
                              uint64_t* session_cookie_out) {
    CaptureTransport* t = (CaptureTransport*)context;
    if (!t || !config || !session_cookie_out)
        return RIN_SCREEN_CAPTURE_ERROR_INVALID;
    if (t->session_id != 0) return RIN_SCREEN_CAPTURE_ERROR_STATE;
    if (connect_compositor(t) != 0)
        return RIN_SCREEN_CAPTURE_ERROR_TRANSPORT;

    const uint32_t region_bytes =
        config->max_frame_bytes != 0 &&
                config->max_frame_bytes < CAPTURE_TRANSPORT_REGION_BYTES
            ? config->max_frame_bytes
            : CAPTURE_TRANSPORT_REGION_BYTES;
    snprintf(t->shm_name, sizeof(t->shm_name), "rin.capture.%llu.%u",
             (unsigned long long)rin_monotonic_ms(),
             (unsigned)t->name_counter++);
    t->shm_handle = rin_shm_get(t->shm_name, region_bytes,
                                RIN_SHM_FLAG_CREAT | RIN_SHM_FLAG_EXCL |
                                    RIN_SHM_FLAG_UNLINK_ON_CLOSE);
    if (t->shm_handle < 0) return RIN_SCREEN_CAPTURE_ERROR_TRANSPORT;
    t->shm_address = (uint8_t*)rin_shm_at(
        t->shm_handle, NULL, RIN_SHM_PROT_READ | RIN_SHM_PROT_WRITE);
    if (!t->shm_address) {
        drop_region(t);
        return RIN_SCREEN_CAPTURE_ERROR_TRANSPORT;
    }

    RinCompositorCaptureBeginV1 begin;
    memset(&begin, 0, sizeof(begin));
    begin.struct_size = sizeof(begin);
    begin.version = RIN_COMPOSITOR_CAPTURE_VERSION;
    begin.target_kind = config->target.kind ==
                                RIN_SCREEN_CAPTURE_TARGET_WINDOW
                            ? RIN_COMPOSITOR_CAPTURE_TARGET_WINDOW
                            : RIN_COMPOSITOR_CAPTURE_TARGET_OUTPUT;
    begin.mode = config->mode == RIN_SCREEN_CAPTURE_MODE_CONTINUOUS
                     ? RIN_COMPOSITOR_CAPTURE_MODE_CONTINUOUS
                     : RIN_COMPOSITOR_CAPTURE_MODE_SINGLE;
    begin.target_id = config->target.id;
    begin.max_frame_bytes = config->max_frame_bytes;
    strncpy(begin.shm_name, t->shm_name, sizeof(begin.shm_name) - 1u);
    begin.shm_bytes = region_bytes;

    RinCompositorCaptureSessionV1 session;
    uint32_t reply_size = 0;
    int32_t status = -1;
    if (rpc(t, RIN_COMPOSITOR_CAPTURE_BEGIN, &begin, sizeof(begin),
            &session, sizeof(session), &reply_size, &status) != 0) {
        drop_region(t);
        return RIN_SCREEN_CAPTURE_ERROR_TRANSPORT;
    }
    if (status != 0 || reply_size != sizeof(session) ||
        session.session_id == 0) {
        drop_region(t);
        return map_status(status);
    }
    t->session_id = session.session_id;
    t->last_sequence = 0;
    *session_cookie_out = session.session_id;
    return RIN_SCREEN_CAPTURE_OK;
}

static int32_t transport_next_frame(void* context, uint64_t session_cookie,
                                    RinScreenCaptureFrameV1* frame_out) {
    CaptureTransport* t = (CaptureTransport*)context;
    if (!t || !frame_out || session_cookie == 0 ||
        session_cookie != t->session_id || !t->shm_address)
        return RIN_SCREEN_CAPTURE_ERROR_STATE;
    RinCompositorCaptureFrameRequestV1 request;
    memset(&request, 0, sizeof(request));
    request.struct_size = sizeof(request);
    request.version = RIN_COMPOSITOR_CAPTURE_VERSION;
    request.session_id = t->session_id;
    RinCompositorCaptureFrameInfoV1 info;
    uint32_t reply_size = 0;
    int32_t status = -1;
    if (rpc(t, RIN_COMPOSITOR_CAPTURE_FRAME, &request, sizeof(request),
            &info, sizeof(info), &reply_size, &status) != 0)
        return RIN_SCREEN_CAPTURE_ERROR_TRANSPORT;
    if (status != 0) return map_status(status);
    if (reply_size != sizeof(info) || info.session_id != t->session_id ||
        info.bytes == 0 ||
        info.bytes > CAPTURE_TRANSPORT_REGION_BYTES ||
        (info.flags & ~(uint16_t)RIN_COMPOSITOR_CAPTURE_FRAME_KNOWN_FLAGS) !=
            0)
        return RIN_SCREEN_CAPTURE_ERROR_TRANSPORT;
    memset(frame_out, 0, sizeof(*frame_out));
    frame_out->struct_size = sizeof(*frame_out);
    frame_out->format = info.format == 1
                            ? RIN_SCREEN_CAPTURE_FORMAT_RGBX8888
                            : RIN_SCREEN_CAPTURE_FORMAT_BGRA8888;
    frame_out->width = info.width;
    frame_out->height = info.height;
    frame_out->stride = info.pitch;
    if (info.flags & RIN_COMPOSITOR_CAPTURE_FRAME_FLAG_REDACTED)
        frame_out->flags |= RIN_SCREEN_CAPTURE_FRAME_FLAG_REDACTED;
    if (info.flags & RIN_COMPOSITOR_CAPTURE_FRAME_FLAG_DROPPED_BEFORE)
        frame_out->flags |= RIN_SCREEN_CAPTURE_FRAME_FLAG_DROPPED_BEFORE;
    frame_out->sequence = info.sequence;
    frame_out->timestamp_ns = info.timestamp_ns;
    frame_out->data = t->shm_address;
    frame_out->data_size = info.bytes;
    t->last_sequence = info.sequence;
    return RIN_SCREEN_CAPTURE_OK;
}

static int32_t transport_release_frame(void* context,
                                       uint64_t session_cookie,
                                       uint64_t sequence) {
    CaptureTransport* t = (CaptureTransport*)context;
    if (!t || session_cookie == 0 || session_cookie != t->session_id ||
        sequence != t->last_sequence)
        return RIN_SCREEN_CAPTURE_ERROR_STATE;
    /* Frames are delivered into the session's shared region and stay
     * valid until the next frame request overwrites them; there is no
     * per-frame release on the wire. */
    return RIN_SCREEN_CAPTURE_OK;
}

static int32_t transport_close(void* context, uint64_t session_cookie) {
    CaptureTransport* t = (CaptureTransport*)context;
    if (!t || session_cookie == 0 || session_cookie != t->session_id)
        return RIN_SCREEN_CAPTURE_ERROR_STATE;
    RinCompositorCaptureEndV1 end;
    memset(&end, 0, sizeof(end));
    end.struct_size = sizeof(end);
    end.version = RIN_COMPOSITOR_CAPTURE_VERSION;
    end.session_id = t->session_id;
    int32_t status = -1;
    (void)rpc(t, RIN_COMPOSITOR_CAPTURE_END, &end, sizeof(end), NULL, 0,
              NULL, &status);
    t->session_id = 0;
    drop_region(t);
    return map_status(status);
}

int rin_screen_capture_compositor_transport_create(
    RinScreenCaptureTransportV1* transport) {
    if (!transport) return RIN_SCREEN_CAPTURE_ERROR_INVALID;
    CaptureTransport* t = (CaptureTransport*)calloc(1, sizeof(*t));
    if (!t) return RIN_SCREEN_CAPTURE_ERROR_TRANSPORT;
    t->fd = -1;
    t->shm_handle = -1;
    t->protocol_version = RIN_COMPOSITOR_PROTOCOL_VERSION;
    t->next_request_id = 1;
    memset(transport, 0, sizeof(*transport));
    transport->struct_size = sizeof(*transport);
    transport->version = RIN_SCREEN_CAPTURE_VERSION;
    transport->context = t;
    transport->open = &transport_open;
    transport->next_frame = &transport_next_frame;
    transport->release_frame = &transport_release_frame;
    transport->close = &transport_close;
    return RIN_SCREEN_CAPTURE_OK;
}

void rin_screen_capture_compositor_transport_destroy(
    RinScreenCaptureTransportV1* transport) {
    if (!transport || !transport->context) return;
    CaptureTransport* t = (CaptureTransport*)transport->context;
    if (t->session_id != 0)
        (void)transport_close(t, t->session_id);
    drop_region(t);
    drop_connection(t);
    free(t);
    transport->context = NULL;
}
