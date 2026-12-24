/* C version of game/src/hasm/obj_animate.s. */
#include "objects.h"
#include "structs.h"
#include "types.h"
#include "fastmath.h"

/*
 * Animation data after the length word (which the loader skips); n is the number of animated positions:
 *   head of frame 0     6 x s16   offset x, y, z, -, -, tilt
 *   positions           n x 3 x s16, relative to the vertices of the model
 *   for each next frame:
 *     head              6 x s16   not aligned
 *     differences       n x 3 x s8
 */
#define HEAD_SIZE 12

extern s32 D_8011D644; // buffer for the differences between two frames

PORT_INLINE s32 read_s16(u8 *data) {
    return data[0] | ((s8) data[1] << 8);
}

/** Adds the differences of one frame to the positions, or takes them away again. */
PORT_HOT static void step_frame(Vec3s *position, s8 *delta, s32 count, s32 backwards) {
    s16 *p = &position->x, *end = p + count * 3;

    if (backwards) {
        do {
            p[0] -= *delta++;
            p[1] -= *delta++;
            p[2] -= *delta++;
            p += 3;
        } while (p < end);
    } else {
        do {
            p[0] += *delta++;
            p[1] += *delta++;
            p[2] += *delta++;
            p += 3;
        } while (p < end);
    }
}

/** Rebuilds the positions of frame 0. */
static void first_frame(Vec3s *position, ObjectModel *model, u8 *anim) {
    s16 *slot = (s16 *) model->animatedVertexIndices, *end = slot + model->numberOfVertices;
    Vec3s *offset = (Vec3s *) (anim + HEAD_SIZE);
    Vertex *vertex = model->vertices;

    do {
        s32 n = *slot++;

        if (n != -1) {
            position[n].x = vertex->x + offset[n].x;
            position[n].y = vertex->y + offset[n].y;
            position[n].z = vertex->z + offset[n].z;
        }
        vertex++;
    } while (slot < end);
}

#ifdef DKR_FAST_MATH
/** Writes the vertices between two frames. */
PORT_HOT static void blend_frame(Vertex *out, ObjectModel *model, Vec3s *position, s8 *delta, s32 blend) {
    s16 *slot = (s16 *) model->animatedVertexIndices, *end = slot + model->numberOfVertices;

    do {
        s32 n = *slot++;

        if (n != -1) {
            Vec3s *p = &position[n];
            s8 *d = &delta[n * 3];

            out->x = p->x + ((d[0] * blend) >> 4);
            out->y = p->y + ((d[1] * blend) >> 4);
            out->z = p->z + ((d[2] * blend) >> 4);
        }
        out++;
    } while (slot < end);
}
#else
static void blend_frame(Vertex *out, ObjectModel *model, Vec3s *position, s8 *delta, s32 blend) {
    s16 *slot = (s16 *) model->animatedVertexIndices, *end = slot + model->numberOfVertices;
    Vec3s *blended = (Vec3s *) D_8011D644;
    s32 i;

    for (i = 0; i < model->numberOfAnimatedVertices; i++) {
        blended[i].x = (delta[i * 3] * blend) >> 4;
        blended[i].y = (delta[i * 3 + 1] * blend) >> 4;
        blended[i].z = (delta[i * 3 + 2] * blend) >> 4;
    }
    do {
        s32 n = *slot++;

        if (n != -1) {
            out->x = position[n].x + blended[n].x;
            out->y = position[n].y + blended[n].y;
            out->z = position[n].z + blended[n].z;
        }
        out++;
    } while (slot < end);
}
#endif

/**
 * Writes the vertices for obj->animationID and obj->animFrame (in 1/16 frames) to the vertex buffer of the model
 * instance that is not on screen, and the position of the head. vertices[2] holds the positions at the last whole
 * frame, which is moved to the new one frame by frame. Returns FALSE if there was nothing to do.
 */
s32 obj_animate(Object *obj) {
    s32 modelIndex = obj->modelIndex;
    ModelInstance *inst;
    ObjectModel *model;
    s32 frame16 = obj->animFrame, animation = obj->animationID;
    s32 last, frame, current, stride, blend;
    Vec3s *position;
    u8 *anim, *head, *nextHead;

    if (modelIndex < 0) {
        modelIndex = 0;
    }
    if (modelIndex >= obj->header->numberOfModelIds) {
        modelIndex = obj->header->numberOfModelIds; // one too far, as in the original
    }
    inst = obj->modelInstances[modelIndex];
    model = inst->objModel;
    if (model->animations == NULL) {
        return FALSE;
    }
    if (frame16 == inst->animationFrameCount && animation == inst->animationID) {
        return FALSE;
    }

    if (animation < 0) {
        animation = 0;
    }
    if (animation >= model->numberOfAnimations) {
        animation = model->numberOfAnimations - 1;
    }
    last = model->numberOfAnimations > 0 ? model->animations[animation].animLength - 2 : 0;
    frame = (s32) ((u32) frame16 >> 4); // negative numbers become large
    if (frame > last) {
        inst->animationID = -1;
        frame16 = 0;
        frame = 0;
    }
    current = animation == inst->animationID ? inst->animationFrame : -1;
    inst->animationID = animation;
    inst->animationFrameCount = frame16;
    inst->animationFrame = frame;

    anim = model->animations[animation].animData;
    position = (Vec3s *) inst->vertices[2];
    if (frame == 0 || current == -1) {
        first_frame(position, model, anim);
        current = 0;
    }

    stride = model->numberOfAnimatedVertices * 3 + HEAD_SIZE;
#define DELTAS(n) ((s8 *) (anim + stride * ((n) + 2))) /* from frame n to n + 1 */
    for (; current < frame; current++) {
        step_frame(position, DELTAS(current), model->numberOfAnimatedVertices, FALSE);
    }
    while (current > frame) {
        current--;
        step_frame(position, DELTAS(current), model->numberOfAnimatedVertices, TRUE);
    }

    blend = frame16 & 0xF;
    nextHead = (u8 *) DELTAS(frame) - HEAD_SIZE;
    head = frame != 0 ? nextHead - stride : anim;
#define BLEND_HEAD(offset)                                                                 \
    (read_s16(head + (offset)) +                                                           \
     (((read_s16(nextHead + (offset)) - read_s16(head + (offset))) * blend) >> 4))
    inst->offsetX = BLEND_HEAD(0);
    inst->offsetY = BLEND_HEAD(2);
    inst->offsetZ = BLEND_HEAD(4);
    inst->headTilt = BLEND_HEAD(10);

    inst->animationTaskNum ^= 1;
    blend_frame(inst->vertices[inst->animationTaskNum], model, position, DELTAS(frame), blend);
    return TRUE;
}
