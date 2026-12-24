/* C versions of game/src/hasm/collision.s, with the same results bit by bit, with and without DKR_FAST_MATH. */
#include "collision.h"

#include "macros.h"
#include "textures_sprites.h"
#include "types.h"
#include "fastmath.h"

#define MAX_SEGMENTS 10
#define MAX_PUSHES 10

extern LevelModel *gCurrentLevelModel;

extern f32 gCollisionNormalX;
extern f32 gCollisionNormalY;
extern f32 gCollisionNormalZ;
extern s32 gHitWall;
extern s32 gCollisionMode;

/* Segments and facets, see COLLISION_IS_SEGMENT. The facets that follow a segment belong to it. */
extern s32 *gCollisionCandidates;
extern s8 *gCollisionSurfaces;
extern s32 gNumCollisionCandidates;

#ifdef DKR_FAST_MATH
/*
 * Nearly all candidates are rejected by the distance of the target from their plane. That test is done here in fixed
 * point and with a margin, so that it only rejects what the float test would reject; the rest takes the float path.
 * Coordinates have 14 fraction bits and must be below 2^15, normals have 28. The float distance is off by less than
 * 0.03 at that size (seven roundings of numbers below 2^17), the fixed one by less than 0.001.
 */
#define DIST_BITS 14
#define NORMAL_BITS 28
#define TO_DIST(x) ((s32) ((x) * (1 << DIST_BITS)))
#define MARGIN TO_DIST(0.0625)
#define COORD_LIMIT (1 << (15 + DIST_BITS))

typedef struct FixedPlane {
    s32 a, b, c, d;
} FixedPlane;

static FixedPlane sPlanes[MAX_COLLISION_CANDIDATES];
static s32 sPlanesValid; // FALSE if a number is too large for the fixed point format

typedef struct FixedPoint {
    s32 x, y, z;
} FixedPoint;

/* FALSE if out of range */
static s32 fixed_point(FixedPoint *out, Vec3f *in) {
    out->x = port_f32_to_fix(in->x, DIST_BITS);
    out->y = port_f32_to_fix(in->y, DIST_BITS);
    out->z = port_f32_to_fix(in->z, DIST_BITS);
    return (u32) (out->x + COORD_LIMIT) < 2u * COORD_LIMIT && (u32) (out->y + COORD_LIMIT) < 2u * COORD_LIMIT &&
           (u32) (out->z + COORD_LIMIT) < 2u * COORD_LIMIT;
}

PORT_INLINE s32 fixed_distance(FixedPlane *plane, FixedPoint *p) {
    return (s32) ((port_mull(p->x, plane->a) + port_mull(p->y, plane->b) + port_mull(p->z, plane->c)) >> NORMAL_BITS) + plane->d;
}

/* Called for every new candidate list: the game does not change planes between that and resolve_collisions. */
PORT_HOT static void convert_planes(s32 count) {
    f32 *planes = NULL;
    s32 i;

#define IN_RANGE(x, bits) ((u32) ((x) + (1 << (bits))) < (2u << (bits)))
    sPlanesValid = TRUE;
    for (i = 0; i < count; i++) {
        s32 entry = gCollisionCandidates[i];

        if (COLLISION_IS_SEGMENT(entry)) {
            planes = COLLISION_SEGMENT(entry)->collisionPlanes;
            // Far above everything, so that it is skipped without a test of its own. resolve_collisions still has to
            // look at the entry when it takes the float path.
            sPlanes[i].a = sPlanes[i].b = sPlanes[i].c = 0;
            sPlanes[i].d = 0x7FFFFFFF;
        } else {
            f32 *plane = &planes[((CollisionFacetPlanes *) entry)->basePlaneIndex * 4];
            sPlanes[i].a = port_f32_to_fix(plane[0], NORMAL_BITS);
            sPlanes[i].b = port_f32_to_fix(plane[1], NORMAL_BITS);
            sPlanes[i].c = port_f32_to_fix(plane[2], NORMAL_BITS);
            sPlanes[i].d = port_f32_to_fix(plane[3], DIST_BITS);
            if (!IN_RANGE(sPlanes[i].a, NORMAL_BITS + 1) || !IN_RANGE(sPlanes[i].b, NORMAL_BITS + 1) ||
                !IN_RANGE(sPlanes[i].c, NORMAL_BITS + 1) || !IN_RANGE(sPlanes[i].d, 16 + DIST_BITS)) {
                sPlanesValid = FALSE;
            }
        }
    }
}
#endif

/**
 * Collects the triangles that resolve_collisions has to test: takes the rectangle (seen from above) around all origins
 * and targets, and picks the triangles in up to 10 segments whose grid cells touch it. Which batches count depends on
 * their flags, on the surface type and on the vehicle.
 */
PORT_HOT s32 generate_collision_candidates(s32 numPoints, Vec3f *origins, Vec3f *targets, s32 vehicleID) {
    s32 minX = 100000, maxX = -100000, minZ = 100000, maxZ = -100000;
    LevelModel *level = gCurrentLevelModel;
    LevelModelSegment *segments[MAX_SEGMENTS];
    s16 masks[MAX_SEGMENTS];
    LevelModelSegmentBoundingBox *box = level->segmentsBoundingBoxes;
    s32 numSegments = 0, count = 0;
    s32 i, j;

    for (i = 0; i < numPoints; i++) {
        for (j = 0; j < 2; j++) {
            Vec3f *p = j == 0 ? &origins[i] : &targets[i];
            s32 x = port_f32_to_fix(p->x, 0), z = port_f32_to_fix(p->z, 0);

            if (maxX < x) {
                maxX = x;
            }
            if (minX > x) {
                minX = x;
            }
            if (maxZ < z) {
                maxZ = z;
            }
            if (minZ > z) {
                minZ = z;
            }
        }
    }

    minX -= 20;
    maxX += 20;
    minZ -= 20;
    maxZ += 20;
    // Only possible without points
    if (maxX < minX) {
        s32 temp = minX;
        minX = maxX;
        maxX = temp;
    }
    if (maxZ < minZ) {
        s32 temp = minZ;
        minZ = maxZ;
        maxZ = temp;
    }

    for (i = 0; i < level->numberOfSegments; i++, box++) {
        if (minX <= box->x2 + 5 && maxX >= box->x1 - 5 && minZ <= box->z2 + 5 && maxZ >= box->z1 - 5) {
            masks[numSegments] = compute_grid_overlap_mask(box, minX, minZ, maxX, maxZ);
            segments[numSegments] = &level->segments[i];
            if (++numSegments == MAX_SEGMENTS) {
                break;
            }
        }
    }

    for (i = 0; i < numSegments; i++) {
        LevelModelSegment *segment = segments[i];
        TriangleBatchInfo *batch = segment->batches;
        TriangleBatchInfo *end = batch + segment->numberOfBatches;
        s32 mask = masks[i];

        // The original only looks for a full list after adding a triangle, and then writes past the end if a segment
        // was the 500th entry.
        if (count >= MAX_COLLISION_CANDIDATES) {
            break;
        }
        gCollisionCandidates[count++] = COLLISION_ENTRY(segment);

        do {
            s32 surface = SURFACE_DEFAULT; // also for batches without a texture
            CollisionFacetPlanes *facet;
            s16 *cells, *lastCells;

            if (batch->flags & RENDER_NO_COLLISION) {
                continue;
            }
            // Projectiles, items and the camera pass through invisible surfaces
            if (vehicleID == VEHICLE_NO_OVERRIDE && (batch->flags & RENDER_HIDDEN)) {
                continue;
            }
            if (batch->textureIndex != 0xFF) {
                surface = level->textures[batch->textureIndex].surfaceType;
                if (surface == SURFACE_WATER_CALM || (vehicleID == VEHICLE_PLANE && surface == SURFACE_INVIS_WALL) ||
                    (vehicleID != VEHICLE_CAR && surface == SURFACE_UNK12)) {
                    continue;
                }
            }

            cells = &segment->unk10[batch[0].facesOffset];
            lastCells = &segment->unk10[batch[1].facesOffset];
            facet = &segment->collisionFacets[batch[0].facesOffset];
            // Tests the first triangle even if the batch is empty
            do {
                s32 common = *cells++ & mask;

                if ((common & 0xFF) && (common & 0xFF00)) {
                    if (count >= MAX_COLLISION_CANDIDATES) {
                        goto full;
                    }
                    gCollisionCandidates[count] = (s32) facet;
                    gCollisionSurfaces[count] = surface;
                    count++;
                }
                facet++;
            } while (cells < lastCells);
        } while (++batch < end);
    }

full:
    gNumCollisionCandidates = count;
#ifdef DKR_FAST_MATH
    convert_planes(count);
#endif
    return 0;
}

/**
 * Divides the bounding box in 8 columns (x) and 8 rows (z) and returns which of them the rectangle touches: columns in
 * the low byte, rows in the high byte. The part of the rectangle outside the box counts for the nearest cell.
 */
s32 compute_grid_overlap_mask(LevelModelSegmentBoundingBox *bbox, s32 x1, s32 z1, s32 x2, s32 z2) {
    s32 mask = 0, bit, start, size;

    if (bbox == NULL) {
        return 0;
    }

#define TO_RANGE(v, low, high) \
    if (v < low) {             \
        v = low;               \
    }                          \
    if (v > high) {            \
        v = high;              \
    }
    TO_RANGE(x2, bbox->x1, bbox->x2)
    TO_RANGE(x1, bbox->x1, bbox->x2)
    TO_RANGE(z2, bbox->z1, bbox->z2)
    TO_RANGE(z1, bbox->z1, bbox->z2)

    start = bbox->x1;
    size = ((bbox->x2 - start) >> 3) + 1;
    for (bit = 1; bit < 0x100; bit <<= 1, start += size) {
        if (start + size >= x1 && x2 >= start) {
            mask |= bit;
        }
    }
    start = bbox->z1;
    size = ((bbox->z2 - start) >> 3) + 1;
    for (; bit < 0x10000; bit <<= 1, start += size) {
        if (start + size >= z1 && z2 >= start) {
            mask |= bit;
        }
    }
    return mask;
}

PORT_INLINE f32 plane_distance(f32 *plane, f32 x, f32 y, f32 z) {
    return x * plane[0] + y * plane[1] + z * plane[2] + plane[3];
}

/* TRUE if the point is at most 4 units outside of each edge of the triangle. */
static s32 inside_triangle(CollisionFacetPlanes *facet, f32 *planes, f32 x, f32 y, f32 z) {
    s32 i;

    for (i = 0; i < 3; i++) {
        s32 index = facet->edgeBisectorPlane[i];
        f32 distance = plane_distance(&planes[(index & 0x7FFF) * 4], x, y, z);

        if (index & 0x8000) {
            distance = -distance;
        }
        if (!(distance <= 4.0f)) {
            return FALSE;
        }
    }
    return TRUE;
}

static void set_collision_normal(f32 *plane) {
    gCollisionNormalX = plane[0];
    gCollisionNormalY = plane[1];
    gCollisionNormalZ = plane[2];
}

/* target -= plane normal * distance */
static void push_out(Vec3f *target, f32 *plane, f32 distance) {
    target->x -= plane[0] * distance;
    target->y -= plane[1] * distance;
    target->z -= plane[2] * distance;
}

/**
 * First pass: finds the first candidate that the sphere crosses from above on its way from origin to target, and moves
 * the target out of it. Returns whether there was one.
 */
PORT_HOT static s32 resolve_crossing(Vec3f *origin, Vec3f *target, f32 radius, s8 *surface) {
    f32 *planes = NULL, *plane;
    s32 i, count = gNumCollisionCandidates;
#ifdef DKR_FAST_MATH
    FixedPoint fixedOrigin, fixedTarget;
    s32 fixed = sPlanesValid & fixed_point(&fixedTarget, target) & fixed_point(&fixedOrigin, origin);
    s32 fixedRadius = port_f32_to_fix(radius, DIST_BITS);
    FixedPlane *fixedPlane = sPlanes;
#endif

    for (i = 0; i < count; i++) {
        f32 targetDist, originDist, denominator, factor, x, y, z;
        CollisionFacetPlanes *facet;
        s32 entry;

#ifdef DKR_FAST_MATH
        if (port_likely(fixed)) {
            s32 limit = fixedRadius - TO_DIST(0.1);

            for (; i < count; i++, fixedPlane++) {
                if (fixed_distance(fixedPlane, &fixedTarget) < limit + MARGIN &&
                    fixed_distance(fixedPlane, &fixedOrigin) > limit - MARGIN) {
                    break;
                }
            }
            if (i == count) {
                break;
            }
            fixedPlane++;
            entry = i;
            while (!COLLISION_IS_SEGMENT(gCollisionCandidates[entry])) {
                entry--;
            }
            planes = COLLISION_SEGMENT(gCollisionCandidates[entry])->collisionPlanes;
        }
#endif
        entry = gCollisionCandidates[i];
        if (COLLISION_IS_SEGMENT(entry)) {
            planes = COLLISION_SEGMENT(entry)->collisionPlanes;
            continue;
        }
        facet = (CollisionFacetPlanes *) entry;
        plane = &planes[facet->basePlaneIndex * 4];

        targetDist = plane_distance(plane, target->x, target->y, target->z) - radius;
        if (!(targetDist < -0.1f)) {
            continue;
        }
        originDist = plane_distance(plane, origin->x, origin->y, origin->z) - radius;
        if (originDist < -0.1f) {
            continue;
        }

        denominator = originDist - targetDist;
        factor = denominator == 0.0f ? 0.0f : port_divf(originDist, denominator);
        x = origin->x + (target->x - origin->x) * factor;
        y = origin->y + (target->y - origin->y) * factor;
        z = origin->z + (target->z - origin->z) * factor;
        if (!inside_triangle(facet, planes, x, y, z)) {
            continue;
        }

        if (plane[1] >= 0.707f && gCollisionSurfaces[i] != SURFACE_STONE && gCollisionMode == COLLISION_MODE_DEFAULT) {
            // Gentle slope: up, so that nothing slides down
            target->y = port_divf(radius - (target->x * plane[0] + target->z * plane[2] + plane[3]), plane[1]);
        } else {
            if (plane[1] < 0.45f && gCollisionMode != COLLISION_MODE_NO_WALLS) {
                gHitWall = TRUE;
                set_collision_normal(plane);
            }
            push_out(target, plane, targetDist);
        }
        if (!gHitWall) {
            set_collision_normal(plane);
        }
        if (*surface < gCollisionSurfaces[i]) {
            *surface = gCollisionSurfaces[i];
        }
        return TRUE;
    }
    return FALSE;
}

/**
 * Second pass: the same for a target that is below a triangle, but not by more than its size and 3 units.
 */
PORT_HOT static s32 resolve_overlap(Vec3f *target, f32 radius) {
    f32 *planes = NULL, *plane;
    s32 i, count = gNumCollisionCandidates;
#ifdef DKR_FAST_MATH
    FixedPoint fixedTarget;
    s32 fixed = sPlanesValid & fixed_point(&fixedTarget, target);
    s32 fixedRadius = port_f32_to_fix(radius, DIST_BITS);
    FixedPlane *fixedPlane = sPlanes;
#endif

    for (i = 0; i < count; i++) {
        CollisionFacetPlanes *facet;
        f32 distance;
        s32 entry;

#ifdef DKR_FAST_MATH
        if (port_likely(fixed)) {
            // -(radius + 3) < distance - radius < -0.1
            s32 low = TO_DIST(-3) - MARGIN;
            u32 range = fixedRadius - TO_DIST(0.1) + MARGIN - low;

            for (; i < count; i++, fixedPlane++) {
                if ((u32) (fixed_distance(fixedPlane, &fixedTarget) - low) < range) {
                    break;
                }
            }
            if (i == count) {
                break;
            }
            fixedPlane++;
            entry = i;
            while (!COLLISION_IS_SEGMENT(gCollisionCandidates[entry])) {
                entry--;
            }
            planes = COLLISION_SEGMENT(gCollisionCandidates[entry])->collisionPlanes;
        }
#endif
        entry = gCollisionCandidates[i];
        if (COLLISION_IS_SEGMENT(entry)) {
            planes = COLLISION_SEGMENT(entry)->collisionPlanes;
            continue;
        }
        facet = (CollisionFacetPlanes *) entry;
        plane = &planes[facet->basePlaneIndex * 4];
        distance = plane_distance(plane, target->x, target->y, target->z) - radius;
        if (distance < -0.1f && !(distance <= -(radius + 3.0f)) &&
            inside_triangle(facet, planes, target->x, target->y, target->z)) {
            push_out(target, plane, distance);
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * Moves the target positions of numEntries (at least 1) spheres out of the candidates. After 11 pushes in one pass the
 * sphere stays at its origin. Raises `surface` to the highest type touched, sets gHitWall and the normal of the wall,
 * or else of the last surface, counts the spheres that crossed something in numCollisions and returns them as bits.
 */
s32 resolve_collisions(Vec3f *origin, Vec3f *target, f32 *radius, s8 *surface, s32 numEntries, s32 *numCollisions) {
    u8 result = 0, bit = 1;

    gHitWall = FALSE;
    if (gNumCollisionCandidates == 0) {
        return 0;
    }
    do {
        s32 pushes = 0;

        while (resolve_crossing(origin, target, *radius, surface)) {
            if (++pushes > MAX_PUSHES) {
                *target = *origin;
                break;
            }
        }
        if (pushes != 0) {
            (*numCollisions)++;
            result |= bit;
        }
        bit <<= 1;

        pushes = 0;
        while (resolve_overlap(target, *radius)) {
            if (++pushes > MAX_PUSHES) {
                *target = *origin;
                break;
            }
        }
        origin++;
        target++;
        radius++;
        surface++;
    } while (--numEntries > 0);

    return (s8) result;
}
