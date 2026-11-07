/* SPDX-License-Identifier: MIT */
/* Bounded multi-display topology shared by Settings and display brokers. */
#ifndef RINRUNTIME_DISPLAY_TOPOLOGY_POLICY_H
#define RINRUNTIME_DISPLAY_TOPOLOGY_POLICY_H

#include <stddef.h>
#include <stdint.h>

static inline void rinruntime_display_zero(void* memory, uint32_t size)
{
    volatile uint8_t* bytes = (volatile uint8_t*)memory;
    if (bytes == NULL) return;
    while (size-- != 0u) *bytes++ = 0u;
}

#define RINRUNTIME_DISPLAY_TOPOLOGY_VERSION UINT32_C(1)
#define RINRUNTIME_DISPLAY_TOPOLOGY_MAX UINT32_C(8)
#define RINRUNTIME_DISPLAY_FLAG_CONNECTED UINT32_C(0x00000001)
#define RINRUNTIME_DISPLAY_FLAG_PRIMARY UINT32_C(0x00000002)
#define RINRUNTIME_DISPLAY_FLAG_ENABLED UINT32_C(0x00000004)
#define RINRUNTIME_DISPLAY_FLAG_HDR UINT32_C(0x00000008)
#define RINRUNTIME_DISPLAY_FLAG_MASK \
    (RINRUNTIME_DISPLAY_FLAG_CONNECTED | RINRUNTIME_DISPLAY_FLAG_PRIMARY | \
     RINRUNTIME_DISPLAY_FLAG_ENABLED | RINRUNTIME_DISPLAY_FLAG_HDR)

static inline int rinruntime_display_live_id(uint64_t value)
{
    return value != 0u && value != UINT64_MAX;
}

typedef struct RinRuntimeDisplayTargetV1 {
    uint32_t struct_size;
    uint32_t version;
    uint64_t target_id;
    uint64_t generation;
    int32_t x;
    int32_t y;
    uint32_t width;
    uint32_t height;
    uint32_t scale_percent;
    uint32_t flags;
    uint32_t reserved0;
    uint32_t reserved1;
} RinRuntimeDisplayTargetV1;

typedef struct RinRuntimeDisplayTopologyV1 {
    uint32_t struct_size;
    uint32_t version;
    uint64_t generation;
    uint32_t target_count;
    uint32_t primary_index;
    int32_t virtual_x;
    int32_t virtual_y;
    uint32_t virtual_width;
    uint32_t virtual_height;
    uint32_t reserved0;
    RinRuntimeDisplayTargetV1 targets[RINRUNTIME_DISPLAY_TOPOLOGY_MAX];
} RinRuntimeDisplayTopologyV1;

typedef struct RinRuntimeDisplayTargetSelectionV1 {
    uint32_t struct_size;
    uint32_t version;
    uint64_t topology_generation;
    uint64_t target_id;
    uint32_t flags;
    uint32_t reserved0;
} RinRuntimeDisplayTargetSelectionV1;

#if defined(__cplusplus)
static_assert(sizeof(RinRuntimeDisplayTargetV1) == 56u,
              "display target ABI drift");
#if UINTPTR_MAX == UINT32_MAX
static_assert(sizeof(RinRuntimeDisplayTopologyV1) == 492u,
              "display topology ABI drift");
#else
static_assert(sizeof(RinRuntimeDisplayTopologyV1) == 496u,
              "display topology ABI drift");
#endif
static_assert(sizeof(RinRuntimeDisplayTargetSelectionV1) == 32u,
              "display target selection ABI drift");
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(RinRuntimeDisplayTargetV1) == 56u,
               "display target ABI drift");
#if UINTPTR_MAX == UINT32_MAX
_Static_assert(sizeof(RinRuntimeDisplayTopologyV1) == 492u,
               "display topology ABI drift");
#else
_Static_assert(sizeof(RinRuntimeDisplayTopologyV1) == 496u,
               "display topology ABI drift");
#endif
_Static_assert(sizeof(RinRuntimeDisplayTargetSelectionV1) == 32u,
               "display target selection ABI drift");
#endif

static inline int rinruntime_display_target_valid(
    const RinRuntimeDisplayTargetV1* target)
{
    return target != NULL && target->struct_size == sizeof(*target) &&
           target->version == RINRUNTIME_DISPLAY_TOPOLOGY_VERSION &&
           rinruntime_display_live_id(target->target_id) &&
           rinruntime_display_live_id(target->generation) &&
           target->width >= 320u && target->width <= 16384u &&
           target->height >= 200u && target->height <= 8640u &&
           target->scale_percent >= 50u && target->scale_percent <= 300u &&
           (target->flags & ~RINRUNTIME_DISPLAY_FLAG_MASK) == 0u &&
           (target->flags & RINRUNTIME_DISPLAY_FLAG_CONNECTED) != 0u &&
           target->reserved0 == 0u && target->reserved1 == 0u;
}

static inline int rinruntime_display_topology_valid(
    const RinRuntimeDisplayTopologyV1* topology)
{
    int64_t min_x = INT64_MAX;
    int64_t min_y = INT64_MAX;
    int64_t max_x = INT64_MIN;
    int64_t max_y = INT64_MIN;
    uint32_t primary_count = 0u;
    uint32_t index;
    if (topology == NULL || topology->struct_size != sizeof(*topology) ||
        topology->version != RINRUNTIME_DISPLAY_TOPOLOGY_VERSION ||
        !rinruntime_display_live_id(topology->generation) ||
        topology->target_count == 0u ||
        topology->target_count > RINRUNTIME_DISPLAY_TOPOLOGY_MAX ||
        topology->primary_index >= topology->target_count ||
        topology->reserved0 != 0u)
        return 0;
    for (index = 0u; index < topology->target_count; ++index) {
        const RinRuntimeDisplayTargetV1* target = &topology->targets[index];
        uint32_t other;
        int64_t right;
        int64_t bottom;
        if (!rinruntime_display_target_valid(target) ||
            target->generation != topology->generation)
            return 0;
        right = (int64_t)target->x + (int64_t)target->width;
        bottom = (int64_t)target->y + (int64_t)target->height;
        if (right > INT32_MAX || right < INT32_MIN ||
            bottom > INT32_MAX || bottom < INT32_MIN)
            return 0;
        if ((target->flags & RINRUNTIME_DISPLAY_FLAG_PRIMARY) != 0u) {
            ++primary_count;
            if (index != topology->primary_index ||
                (target->flags & RINRUNTIME_DISPLAY_FLAG_ENABLED) == 0u)
                return 0;
        }
        if ((target->flags & RINRUNTIME_DISPLAY_FLAG_ENABLED) != 0u) {
            if (target->x < min_x) min_x = target->x;
            if (target->y < min_y) min_y = target->y;
            if (right > max_x) max_x = right;
            if (bottom > max_y) max_y = bottom;
        }
        for (other = 0u; other < index; ++other) {
            const RinRuntimeDisplayTargetV1* prior = &topology->targets[other];
            int64_t prior_right = (int64_t)prior->x + prior->width;
            int64_t prior_bottom = (int64_t)prior->y + prior->height;
            if (prior->target_id == target->target_id ||
                ((target->flags & RINRUNTIME_DISPLAY_FLAG_ENABLED) != 0u &&
                 (prior->flags & RINRUNTIME_DISPLAY_FLAG_ENABLED) != 0u &&
                 target->x < prior_right && prior->x < right &&
                 target->y < prior_bottom && prior->y < bottom))
                return 0;
        }
    }
    if (primary_count != 1u || min_x == INT64_MAX || min_y == INT64_MAX ||
        max_x <= min_x || max_y <= min_y ||
        topology->virtual_x != min_x || topology->virtual_y != min_y ||
        topology->virtual_width != (uint32_t)(max_x - min_x) ||
        topology->virtual_height != (uint32_t)(max_y - min_y))
        return 0;
    for (index = topology->target_count;
         index < RINRUNTIME_DISPLAY_TOPOLOGY_MAX; ++index) {
        const uint8_t* bytes = (const uint8_t*)&topology->targets[index];
        uint32_t byte;
        for (byte = 0u; byte < sizeof(topology->targets[index]); ++byte)
            if (bytes[byte] != 0u) return 0;
    }
    return 1;
}

static inline int rinruntime_display_topology_init(
    RinRuntimeDisplayTopologyV1* output,
    const RinRuntimeDisplayTargetV1* targets, uint32_t target_count,
    uint32_t primary_index, uint64_t generation)
{
    RinRuntimeDisplayTopologyV1 candidate;
    int64_t min_x = INT64_MAX;
    int64_t min_y = INT64_MAX;
    int64_t max_x = INT64_MIN;
    int64_t max_y = INT64_MIN;
    uint32_t index;
    if (output == NULL || targets == NULL || target_count == 0u ||
        target_count > RINRUNTIME_DISPLAY_TOPOLOGY_MAX ||
        primary_index >= target_count || !rinruntime_display_live_id(generation))
        return 0;
    rinruntime_display_zero(&candidate, (uint32_t)sizeof(candidate));
    candidate.struct_size = sizeof(candidate);
    candidate.version = RINRUNTIME_DISPLAY_TOPOLOGY_VERSION;
    candidate.generation = generation;
    candidate.target_count = target_count;
    candidate.primary_index = primary_index;
    for (index = 0u; index < target_count; ++index) {
        candidate.targets[index] = targets[index];
        if (candidate.targets[index].struct_size == 0u)
            candidate.targets[index].struct_size = sizeof(candidate.targets[index]);
        if (candidate.targets[index].version == 0u)
            candidate.targets[index].version =
                RINRUNTIME_DISPLAY_TOPOLOGY_VERSION;
        if ((candidate.targets[index].flags &
             RINRUNTIME_DISPLAY_FLAG_ENABLED) != 0u) {
            int64_t right = (int64_t)candidate.targets[index].x +
                candidate.targets[index].width;
            int64_t bottom = (int64_t)candidate.targets[index].y +
                candidate.targets[index].height;
            if (candidate.targets[index].x < min_x)
                min_x = candidate.targets[index].x;
            if (candidate.targets[index].y < min_y)
                min_y = candidate.targets[index].y;
            if (right > max_x) max_x = right;
            if (bottom > max_y) max_y = bottom;
        }
    }
    if (min_x == INT64_MAX || min_y == INT64_MAX || max_x <= min_x ||
        max_y <= min_y || max_x - min_x > UINT32_MAX ||
        max_y - min_y > UINT32_MAX)
        return 0;
    candidate.virtual_x = (int32_t)min_x;
    candidate.virtual_y = (int32_t)min_y;
    candidate.virtual_width = (uint32_t)(max_x - min_x);
    candidate.virtual_height = (uint32_t)(max_y - min_y);
    if (!rinruntime_display_topology_valid(&candidate)) return 0;
    *output = candidate;
    return 1;
}

static inline int rinruntime_display_target_select(
    const RinRuntimeDisplayTopologyV1* topology, uint64_t expected_generation,
    uint64_t target_id, RinRuntimeDisplayTargetSelectionV1* output)
{
    uint32_t index;
    if (output == NULL) return 0;
    rinruntime_display_zero(output, (uint32_t)sizeof(*output));
    if (!rinruntime_display_topology_valid(topology) ||
        !rinruntime_display_live_id(expected_generation) ||
        expected_generation != topology->generation ||
        !rinruntime_display_live_id(target_id))
        return 0;
    for (index = 0u; index < topology->target_count; ++index) {
        if (topology->targets[index].target_id == target_id) {
            output->struct_size = sizeof(*output);
            output->version = RINRUNTIME_DISPLAY_TOPOLOGY_VERSION;
            output->topology_generation = topology->generation;
            output->target_id = target_id;
            output->flags = topology->targets[index].flags;
            return 1;
        }
    }
    return 0;
}

#endif /* RINRUNTIME_DISPLAY_TOPOLOGY_POLICY_H */
