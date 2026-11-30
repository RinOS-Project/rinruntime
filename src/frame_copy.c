/* SPDX-License-Identifier: MIT */
/* Synchronous CPU frame copy with BGRA8 <-> RGBA8 channel swapping, as
 * specified in rinruntime/frame_copy.h. Every check runs before the first
 * destination byte is written, so a failed copy leaves the destination
 * unchanged. */

#include <rinruntime/frame_copy.h>

#include <stdint.h>
#include <string.h>

#define RINRUNTIME_FRAME_PIXEL_STRIDE UINT32_C(4)

static int frame_copy_format_known(uint32_t format)
{
    return format == RINRUNTIME_FRAME_PIXEL_BGRA8 ||
           format == RINRUNTIME_FRAME_PIXEL_RGBA8;
}

/* Bytes spanned by a frame whose last row ends at its final active pixel. */
static uint64_t frame_copy_span(uint32_t width, uint32_t height,
                                uint32_t pitch)
{
    return (uint64_t)(height - 1u) * pitch +
           (uint64_t)width * RINRUNTIME_FRAME_PIXEL_STRIDE;
}

static int frame_copy_ranges_overlap(uint64_t left, uint64_t left_size,
                                     uint64_t right, uint64_t right_size)
{
    return left_size != 0u && right_size != 0u &&
           left < right + right_size && right < left + left_size;
}

RinResultCode rinruntime_frame_copy_v1(const RinRuntimeFrameCopyV1* request)
{
    const uint64_t row_bytes =
        request ? (uint64_t)request->width * RINRUNTIME_FRAME_PIXEL_STRIDE : 0u;
    uint64_t source_span;
    uint64_t destination_span;
    const uint8_t* source;
    uint8_t* destination;
    int swap;
    uint32_t row;
    uint32_t column;

    if (request == NULL) return RIN_RESULT_INVALID_ARGUMENT;
    if (request->struct_size != sizeof(*request) ||
        request->version != RINRUNTIME_FRAME_COPY_V1_VERSION ||
        request->reserved[0] != 0u || request->reserved[1] != 0u ||
        request->width == 0u || request->height == 0u)
        return RIN_RESULT_INVALID_ARGUMENT;
    if (!frame_copy_format_known(request->source_format) ||
        !frame_copy_format_known(request->destination_format))
        return RIN_RESULT_NOT_SUPPORTED;
    if (request->source_pitch < row_bytes ||
        request->destination_pitch < row_bytes)
        return RIN_RESULT_BUFFER_TOO_SMALL;

    source_span = frame_copy_span(request->width, request->height,
                                  request->source_pitch);
    destination_span = frame_copy_span(request->width, request->height,
                                       request->destination_pitch);
    if (request->source.size < source_span ||
        request->destination.size < destination_span)
        return RIN_RESULT_BUFFER_TOO_SMALL;
    if ((request->source.size != 0u && request->source.address == 0u) ||
        (request->destination.size != 0u && request->destination.address == 0u))
        return RIN_RESULT_INVALID_ARGUMENT;
    if (frame_copy_ranges_overlap(request->source.address, source_span,
                                  request->destination.address,
                                  destination_span))
        return RIN_RESULT_INVALID_ARGUMENT;

    source = (const uint8_t*)(uintptr_t)request->source.address;
    destination = (uint8_t*)(uintptr_t)request->destination.address;
    swap = request->source_format != request->destination_format;

    for (row = 0u; row < request->height; ++row) {
        const uint8_t* source_row =
            source + (uint64_t)row * request->source_pitch;
        uint8_t* destination_row =
            destination + (uint64_t)row * request->destination_pitch;
        for (column = 0u; column < request->width; ++column) {
            const uint8_t* input =
                source_row + (uint64_t)column * RINRUNTIME_FRAME_PIXEL_STRIDE;
            uint8_t* output =
                destination_row + (uint64_t)column * RINRUNTIME_FRAME_PIXEL_STRIDE;
            if (swap) {
                output[0] = input[2];
                output[1] = input[1];
                output[2] = input[0];
                output[3] = input[3];
            } else {
                memcpy(output, input, RINRUNTIME_FRAME_PIXEL_STRIDE);
            }
        }
        /* Inter-row padding is zeroed; bytes after the final active pixel of
         * the last row are left untouched. */
        if (row + 1u < request->height &&
            request->destination_pitch > row_bytes) {
            memset(destination_row + row_bytes, 0,
                   (size_t)(request->destination_pitch - row_bytes));
        }
    }
    return RIN_RESULT_OK;
}
