/* One highlight from the room's key light on the spines (owner's pick B2, MATERIAL-AND-COLOUR.md): the
 * GPU's fragment lighting, one D0 distribution lobe on N.H (broad and weak on card, narrower and stronger on PS1
 * plastic), added after the room's texture x lit colour stage. No extra draw: the spine batches are drawn with this
 * program and light environment instead of the room's, then everything is put back. */
#ifndef BB_SHELF_FLAT_LOOK
#include "box_light.h"
#include "cold_code.h"
#include "box_light_shbin.h"
#include "app_log.h"
#include <stdlib.h>
BB_MENU_OBJECT;   /* the whole file lives in the layout gaps, strings and zeroed state included */

typedef struct {
    DVLB_s *dvlb;
    shaderProgram_s program;
    C3D_LightEnv env[2];
    C3D_Light light[2];
    C3D_LightLut lut[2];
    int plastic;
} box_light_state;
static box_light_state *L;   /* made with the room, freed with it (on the heap: the zeroed window is small) */

/* Per material: lobe exponent and specular gain (white, a little warm); the roll of the long edges is in the shader.
 * The key is the one that lights the hands, seen from the shelf face (z toward the camera). */
static const struct { float power, gain; } material[2] BB_MENU_TEXT_CONST = {{28, .23f}, {76, .62f}};
/* The one tuning control (MATERIAL-AND-COLOUR.md "B2 tuning control"): both materials' specular gain, trial range
 * 0.65-1.35. The lobe widths stay fixed. */
#define SHELF_SPECULAR_STRENGTH 1.25f
static const float key_light[3] BB_MENU_TEXT_CONST = {-.38f, .45f, .81f};

static const char say_unlit[] BB_MENU_TEXT_CONST = "room: no memory for the spines' light: drawn unlit\n";
BB_MENU_CODE bool box_light_open(void)
{
    if (L) return true;
    L = calloc(1, sizeof(*L));
    if (!L) { log_printf(say_unlit); return false; }
    L->dvlb = DVLB_ParseFile((u32 *)box_light_shbin, box_light_shbin_size);
    if (!L->dvlb) { free(L); L = NULL; log_printf(say_unlit); return false; }
    shaderProgramInit(&L->program);
    shaderProgramSetVsh(&L->program, &L->dvlb->DVLE[0]);
    L->plastic = shaderInstanceGetUniformLocation(L->program.vertexShader, "plastic");
    for (int i = 0; i < 2; i++) {
        C3D_LightEnv *e = &L->env[i];
        C3D_LightEnvInit(e);
        float g = material[i].gain * SHELF_SPECULAR_STRENGTH;
        const C3D_Material m = {.specular0 = {g, g * .95f, g * .89f}};
        C3D_LightEnvMaterial(e, &m);
        LightLut_Phong(&L->lut[i], material[i].power);
        C3D_LightEnvLut(e, GPU_LUT_D0, GPU_LUTINPUT_NH, false, &L->lut[i]);
        C3D_LightInit(&L->light[i], e);
        C3D_LightColor(&L->light[i], 1, 1, 1);
        C3D_FVec key = FVec4_New(key_light[0], key_light[1], key_light[2], 0);   /* w = 0: a direction */
        C3D_LightPosition(&L->light[i], &key);
    }
    return true;
}

BB_MENU_CODE void box_light_close(void)
{
    if (!L) return;
    shaderProgramFree(&L->program);
    DVLB_Free(L->dvlb);
    free(L);
    L = NULL;
}

BB_MENU_CODE bool box_light_begin(bool plastic)
{
    if (!L) return false;
    C3D_BindProgram(&L->program);   /* the room's uniforms stay in their registers (box_light.v.pica) */
    C3D_BoolUnifSet(GPU_VERTEX_SHADER, L->plastic, plastic);   /* the edges' roll (box_light.v.pica) */
    C3D_LightEnvBind(&L->env[plastic]);
    C3D_TexEnv *e = C3D_GetTexEnv(1);   /* the highlight added after the texture x lit colour stage */
    C3D_TexEnvInit(e);
    C3D_TexEnvSrc(e, C3D_RGB, GPU_PREVIOUS, GPU_FRAGMENT_SECONDARY_COLOR, 0);
    C3D_TexEnvFunc(e, C3D_RGB, GPU_ADD);
    return true;
}

BB_MENU_CODE void box_light_end(shaderProgram_s *room)
{
    C3D_LightEnvBind(NULL);
    C3D_TexEnvInit(C3D_GetTexEnv(1));
    C3D_BindProgram(room);
}
#endif
