/*
 * Survive Royale - small baked meshes from props.bin (M9: placeholder player).
 * Uploaded once into a static VBO/IBO; drawn with the terrain's P0 world
 * program (terrain_draw_mesh), so it costs no extra shader program.
 */
#ifndef SR_PROPS_MESH_H
#define SR_PROPS_MESH_H

#include <GLES2/gl2.h>
#include <android/asset_manager.h>
#include <stdint.h>

typedef struct PropsMesh {
    int     ready;
    GLuint  vbo, ibo;
    GLsizei icount;
    uint32_t vcount;
} PropsMesh;

int  props_mesh_load(PropsMesh *m, AAssetManager *am, uint32_t section_id);
void props_mesh_lost(PropsMesh *m);

#endif /* SR_PROPS_MESH_H */
