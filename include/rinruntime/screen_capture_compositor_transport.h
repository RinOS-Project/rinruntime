/* SPDX-License-Identifier: MIT */
/* Public screen capture transport backed by the platform compositor.
 *
 * rin_screen_capture_* (screen_capture.h) is transport-agnostic; this
 * header provides the platform transport that speaks the compositor's
 * capture protocol: sessions target a whole output or a single window,
 * frames are delivered through a shared-memory region created by this
 * library, and the compositor produces no pixels for sessions the
 * platform capture authority has not authorized.
 *
 * One transport instance owns one compositor connection and at most
 * one capture session at a time.
 */

#ifndef RIN_RINRUNTIME_SCREEN_CAPTURE_COMPOSITOR_TRANSPORT_H
#define RIN_RINRUNTIME_SCREEN_CAPTURE_COMPOSITOR_TRANSPORT_H

#include <rinruntime/screen_capture.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Fills `transport` with the compositor-backed transport. The caller
 * keeps ownership of the struct; its context is allocated here and
 * released by rin_screen_capture_compositor_transport_destroy(). */
int rin_screen_capture_compositor_transport_create(
    RinScreenCaptureTransportV1* transport);
void rin_screen_capture_compositor_transport_destroy(
    RinScreenCaptureTransportV1* transport);

#ifdef __cplusplus
}
#endif

#endif /* RIN_RINRUNTIME_SCREEN_CAPTURE_COMPOSITOR_TRANSPORT_H */
