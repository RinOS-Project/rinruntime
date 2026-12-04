#define _DEFAULT_SOURCE 1
/* Loopback test: the public screen capture API over the compositor
 * transport, against a mock compositor bound to the real compositor
 * socket path, with malloc-backed shared memory. Exercises the full
 * client path (HELLO negotiation, capture begin/frame/end, frame
 * validation in the session state machine) without a running OS.
 * Returns 77 (skip) when the socket directory cannot be created. */
#include <rinruntime/screen_capture.h>
#include <rinruntime/screen_capture_compositor_transport.h>
#include <rinruntime/rin_compositor_protocol.h>

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <errno.h>
#include <sys/un.h>
#include <unistd.h>

/* ---- platform stubs (in-process shm registry) ---- */
typedef struct ShmEntry { char name[64]; uint8_t* ptr; uint32_t size; } ShmEntry;
static ShmEntry g_shm[8];
static int g_shm_count = 0;
int rin_shm_get(const char* name, uint32_t size, uint32_t flags) {
    (void)flags;
    for (int i = 0; i < g_shm_count; ++i)
        if (strcmp(g_shm[i].name, name) == 0) return i;
    if (g_shm_count >= 8) return -1;
    int id = g_shm_count++;
    snprintf(g_shm[id].name, sizeof(g_shm[id].name), "%s", name);
    g_shm[id].ptr = (uint8_t*)calloc(1, size);
    g_shm[id].size = size;
    return id;
}
void* rin_shm_at(int handle, void* hint, uint32_t prot) {
    (void)hint; (void)prot;
    return (handle >= 0 && handle < g_shm_count) ? g_shm[handle].ptr : NULL;
}
int rin_shm_dt(int handle, void* address) { (void)handle; (void)address; return 0; }
uint64_t rin_monotonic_ms(void) { return 1234567; }

/* ---- mock compositor ---- */
static int read_full(int fd, void* buf, size_t n) {
    uint8_t* p = (uint8_t*)buf;
    while (n) { ssize_t r = recv(fd, p, n, 0); if (r <= 0) return -1; p += r; n -= (size_t)r; }
    return 0;
}
static int write_full(int fd, const void* buf, size_t n) {
    const uint8_t* p = (const uint8_t*)buf;
    while (n) { ssize_t r = send(fd, p, n, 0); if (r <= 0) return -1; p += r; n -= (size_t)r; }
    return 0;
}
static void* server_main(void* arg) {
    (void)arg;
    int listener = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un addr; memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, RIN_COMPOSITOR_SOCKET_PATH, sizeof(addr.sun_path) - 1);
    unlink(RIN_COMPOSITOR_SOCKET_PATH);
    if (bind(listener, (struct sockaddr*)&addr, sizeof(addr)) != 0) { perror("bind"); exit(2); }
    listen(listener, 4);
    int fd = -1;
    while (fd < 0) {
        fd = accept(listener, NULL, NULL);
        if (fd < 0) { perror("accept"); exit(2); }
        /* Skip connections that close without a header (probes). */
        RinCompositorHeader peek_hdr;
        if (read_full(fd, &peek_hdr, sizeof(peek_hdr)) != 0) { close(fd); fd = -1; continue; }
        /* First header is HELLO; handle it inline below by replaying. */
        RinCompositorHeader hdr = peek_hdr;
        uint8_t payload0[16384];
        if (hdr.payload_size > sizeof(payload0) ||
            (hdr.payload_size && read_full(fd, payload0, hdr.payload_size) != 0)) { close(fd); fd = -1; continue; }
        {
            RinCompositorHeader reply = hdr; reply.payload_size = sizeof(RinCompositorHelloV1); reply.reserved = 0;
            RinCompositorHelloV1* hello = (RinCompositorHelloV1*)payload0;
            hello->features |= RIN_COMPOSITOR_FEATURE_SCREEN_CAPTURE;
            hello->min_protocol_version = 3; hello->max_protocol_version = 3;
            if (write_full(fd, &reply, sizeof(reply)) != 0 ||
                write_full(fd, hello, sizeof(*hello)) != 0) { close(fd); fd = -1; continue; }
        }
        break;
    }
    uint8_t payload[16384];
    for (;;) {
        RinCompositorHeader hdr;
        if (read_full(fd, &hdr, sizeof(hdr)) != 0) break;
        if (hdr.payload_size > sizeof(payload)) break;
        if (hdr.payload_size && read_full(fd, payload, hdr.payload_size) != 0) break;
        RinCompositorHeader reply = hdr;
        reply.payload_size = 0;
        reply.reserved = 0;
        const void* reply_payload = NULL;
        if (hdr.type == RIN_COMPOSITOR_HELLO) {
            RinCompositorHelloV1* hello = (RinCompositorHelloV1*)payload;
            hello->features |= RIN_COMPOSITOR_FEATURE_SCREEN_CAPTURE;
            hello->min_protocol_version = 3;
            hello->max_protocol_version = 3;
            reply_payload = hello; reply.payload_size = sizeof(*hello);
        } else if (hdr.type == RIN_COMPOSITOR_CAPTURE_BEGIN) {
            static RinCompositorCaptureSessionV1 s;
            memset(&s, 0, sizeof(s));
            s.struct_size = sizeof(s); s.version = 1; s.session_id = 9;
            reply_payload = &s; reply.payload_size = sizeof(s);
        } else if (hdr.type == RIN_COMPOSITOR_CAPTURE_FRAME) {
            RinCompositorCaptureFrameRequestV1* req = (RinCompositorCaptureFrameRequestV1*)payload;
            /* write a 2x2 frame into the client region via the registry */
            for (int i = 0; i < g_shm_count; ++i) {
                uint32_t* px = (uint32_t*)g_shm[i].ptr;
                px[0] = 0xFF0000FFu; px[1] = 0xFF00FF00u; px[2] = 0xFFFF0000u; px[3] = 0xFF112233u;
            }
            static RinCompositorCaptureFrameInfoV1 info;
            memset(&info, 0, sizeof(info));
            info.struct_size = sizeof(info); info.version = 1;
            info.flags = (uint16_t)RIN_COMPOSITOR_CAPTURE_FRAME_FLAG_REDACTED;
            info.session_id = req->session_id;
            info.width = 2; info.height = 2; info.pitch = 8; info.format = 0;
            info.bytes = 16; info.sequence = 1; info.timestamp_ns = 42;
            reply_payload = &info; reply.payload_size = sizeof(info);
        } else if (hdr.type == RIN_COMPOSITOR_CAPTURE_END) {
            /* no payload */
        } else {
            reply.reserved = (uint32_t)-95; /* EOPNOTSUPP-ish */
        }
        if (write_full(fd, &reply, sizeof(reply)) != 0) break;
        if (reply_payload && write_full(fd, reply_payload, reply.payload_size) != 0) break;
        if (hdr.type == RIN_COMPOSITOR_CAPTURE_END) break;
    }
    close(fd); close(listener);
    return NULL;
}

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %d %s\n", __LINE__, #cond); ++failures; } } while (0)

int main(void) {
    if (mkdir("/run/rin", 0755) != 0 && errno != EEXIST) {
        printf("transport_loopback_test: SKIP (socket dir)\n");
        return 77;
    }
    pthread_t th;
    if (pthread_create(&th, NULL, server_main, NULL) != 0) { printf("no server\n"); return 2; }
    for (int i = 0; i < 200; ++i) {
        if (access(RIN_COMPOSITOR_SOCKET_PATH, F_OK) == 0) break;
        usleep(10000);
    }


    RinScreenCaptureTransportV1 transport;
    CHECK(rin_screen_capture_compositor_transport_create(&transport) == 0);
    RinScreenCaptureConfigV1 config;
    memset(&config, 0, sizeof(config));
    config.struct_size = sizeof(config);
    config.version = RIN_SCREEN_CAPTURE_VERSION;
    config.mode = RIN_SCREEN_CAPTURE_MODE_SINGLE;
    config.target.struct_size = sizeof(config.target);
    config.target.kind = RIN_SCREEN_CAPTURE_TARGET_OUTPUT;
    config.target.id = 0;
    config.max_frame_bytes = 1u << 20;

    RinScreenCaptureSession* session = rin_screen_capture_session_create(&transport);
    CHECK(session != NULL);
    int rc1 = rin_screen_capture_start(session, &config);
    CHECK(rc1 == RIN_SCREEN_CAPTURE_OK);
    RinScreenCaptureFrameV1 frame;
    int rc2 = rin_screen_capture_acquire_frame(session, &frame);
    CHECK(rc2 == RIN_SCREEN_CAPTURE_OK);
    CHECK(frame.width == 2 && frame.height == 2 && frame.data_size == 16);
    CHECK((frame.flags & RIN_SCREEN_CAPTURE_FRAME_FLAG_REDACTED) != 0);
    CHECK(((const uint32_t*)frame.data)[1] == 0xFF00FF00u);
    int rc3 = rin_screen_capture_release_frame(session);
    CHECK(rc3 == RIN_SCREEN_CAPTURE_OK);
    int rc4 = rin_screen_capture_stop(session);
    CHECK(rc4 == RIN_SCREEN_CAPTURE_OK);
    rin_screen_capture_session_destroy(session);
    rin_screen_capture_compositor_transport_destroy(&transport);
    pthread_join(th, NULL);
    if (!failures) printf("transport_loopback_test: PASS\n");
    return failures ? 1 : 0;
}
