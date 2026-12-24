/* C versions of game/src/hasm/obj_shade_fast.s. */
#include "camera.h"
#include "math_util.h"
#include "objects.h"
#include "structs.h"
#include "textures_sprites.h"
#include "types.h"
#include "fastmath.h"

/**
 * Writes a grey to each vertex: `ambient`, plus for vertices that face the light (n . direction >> dotShift) *
 * diffuse >> lightShift. Batches with colours of their own keep them.
 * For the green, blue and alpha bytes the original stores a halfword twice; the second one has 0xFF for alpha.
 */
PORT_INLINE void shade_vertices(ObjectModel *model, Vertex *vertex, s32 x, s32 y, s32 z, s32 ambient, s32 diffuse,
                                s32 dotShift, s32 lightShift) {
    TriangleBatchInfo *batch = model->batches, *end = batch + model->numberOfBatches;
    Vec3s *normal = model->normals;

    do {
        s32 count = batch[1].verticesOffset - batch[0].verticesOffset;

        if (batch->miscData == BATCH_VTX_COL) {
            vertex += count;
            if (batch->flags & RENDER_ENVMAP) { // these have normals nevertheless
                normal += count;
            }
            continue;
        }
        for (; count > 0; count--, normal++, vertex++) {
            s32 dot = (normal->x * x + normal->y * y + normal->z * z) >> dotShift;
            s32 light = ambient;

            if (dot > 0) {
                light += (u32) (dot * diffuse) >> lightShift;
                if (light > 255) {
                    light = 255;
                }
            }
            // The two bytes only differ for an ambient light above 255, which is not clamped
            vertex->r = vertex->b = light | (light >> 8);
            vertex->g = light;
            vertex->a = 255;
        }
    } while (++batch < end);
}

/** Lights an object with the fixed direction of its shading properties, in object space. */
PORT_HOT void obj_shade_fast(ObjectModel *model, Object *obj, f32 intensity) {
    ShadeProperties *shading = obj->shading;
    s32 light;

    if (shading == NULL) {
        return;
    }
    light = port_f32_to_fix(shading->unk0 * intensity * 160.0f, 0);
    shade_vertices(model, obj->curVertData, shading->shadowDirX, shading->shadowDirY, shading->shadowDirZ, light, light,
                   11, 16);
}

/**
 * Lights an object from a direction in world space, or if inCameraSpace is set (menus), relative to the camera.
 */
PORT_HOT void calc_dynamic_lighting_for_object_2(Object *obj, ObjectModel *model, s16 inCameraSpace, f32 intensity) {
    ShadeProperties *shading = obj->shading;
    ObjectTransform inverse;
    Vec3f direction;
    MtxF mtx;
    f32 scale;

    if (shading == NULL) {
        return;
    }
    direction.x = shading->shadowDirX * 4;
    direction.y = shading->shadowDirY * 4;
    direction.z = shading->shadowDirZ * 4;
    if (inCameraSpace) {
        mtxf_transform_dir(get_projection_matrix_f32(), &direction, &direction);
    }
    inverse.rotation.y_rotation = -obj->trans.rotation.y_rotation;
    inverse.rotation.x_rotation = -obj->trans.rotation.x_rotation;
    inverse.rotation.z_rotation = -obj->trans.rotation.z_rotation;
    inverse.scale = 1.0f;
    inverse.x_position = 0.0f;
    inverse.y_position = 0.0f;
    inverse.z_position = 0.0f;
    mtxf_from_inverse_transform(&mtx, &inverse);
    mtxf_transform_dir(&mtx, &direction, &direction);

    scale = shading->unk0 * intensity * 255.0f;
    shade_vertices(model, obj->curVertData, port_f32_to_fix(direction.x, 0), port_f32_to_fix(direction.y, 0),
                   port_f32_to_fix(direction.z, 0), port_f32_to_fix(shading->ambient * scale, 0),
                   port_f32_to_fix(shading->diffuse * scale, 0), 7, 21);
}
