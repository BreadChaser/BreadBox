/* Compose Gambatte's decoded layers on PICA. GPL-2.0-or-later. */
#include "gb_stereo_gpu.h"
#include "gb_stereo_gpu_shbin.h"
#include "cold_code.h"
#include "platform_video.h"
#include "../gba/gpu_state.h"

BB_MENU_OBJECT;

enum { SIDE = BB_GB_STEREO_TEXTURE };
static struct {
 C3D_Tex base, object, flags, resolved, right;
 C3D_RenderTarget *resolve_target, *right_target;
 shaderProgram_s program;
 DVLB_s *binary;
 float (*vertices)[4];
 int projection, shifts;
 bool ready;
} gpu BB_SESSION_BSS;

void bb_gb_stereo_gpu_release(void)
{
 if(gspHasGpuRight()){
  video_gpu_idle();
  gba_gpu_detach_textures();
  if(gpu.resolve_target)C3D_RenderTargetDelete(gpu.resolve_target);
  if(gpu.right_target)C3D_RenderTargetDelete(gpu.right_target);
  if(gpu.base.data)C3D_TexDelete(&gpu.base);
  if(gpu.object.data)C3D_TexDelete(&gpu.object);
  if(gpu.flags.data)C3D_TexDelete(&gpu.flags);
  if(gpu.resolved.data)C3D_TexDelete(&gpu.resolved);
  if(gpu.right.data)C3D_TexDelete(&gpu.right);
 }
 if(gpu.binary){
  shaderProgramFree(&gpu.program);
  DVLB_Free(gpu.binary);
 }
 if(gpu.vertices)linearFree(gpu.vertices);
 memset(&gpu,0,sizeof(gpu));
}

static bool make_texture(C3D_Tex *tex, GPU_TEXCOLOR format)
{
 if(!C3D_TexInitVRAM(tex,SIDE,SIDE,format))
  return false;
 C3D_TexSetFilter(tex,GPU_NEAREST,GPU_NEAREST);
 C3D_TexSetWrap(tex,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
 return true;
}

bool bb_gb_stereo_gpu_init(void)
{
 if(gpu.ready)return true;
 if(!gspHasGpuRight() || !gba_gpu_ui_init())return false;
 if(!make_texture(&gpu.base,GPU_RGB565) || !make_texture(&gpu.object,GPU_RGB565) ||
    !make_texture(&gpu.flags,GPU_RGBA4) || !make_texture(&gpu.resolved,GPU_RGBA8) ||
    !make_texture(&gpu.right,GPU_RGBA8))
  goto fail;
 gpu.resolve_target=C3D_RenderTargetCreateFromTex(&gpu.resolved,GPU_TEXFACE_2D,0,-1);
 gpu.right_target=C3D_RenderTargetCreateFromTex(&gpu.right,GPU_TEXFACE_2D,0,GPU_RB_DEPTH24_STENCIL8);
 if(!gpu.resolve_target || !gpu.right_target)goto fail;
 gpu.binary=DVLB_ParseFile((u32 *)gb_stereo_gpu_shbin,gb_stereo_gpu_shbin_size);
 if(!gpu.binary)goto fail;
 shaderProgramInit(&gpu.program);
 shaderProgramSetVsh(&gpu.program,&gpu.binary->DVLE[0]);
 gpu.projection=shaderInstanceGetUniformLocation(gpu.program.vertexShader,"projection");
 gpu.shifts=shaderInstanceGetUniformLocation(gpu.program.vertexShader,"shifts");
 static const float corners[][4]={
  {0,0,0,1},{0,144,0,1},{160,0,0,1},{160,144,0,1}
 };
 gpu.vertices=linearAlloc(sizeof(corners));
 if(!gpu.vertices)goto fail;
 memcpy(gpu.vertices,corners,sizeof(corners));
 GSPGPU_FlushDataCache(gpu.vertices,sizeof(corners));
 gpu.ready=true;
 return true;
fail:
 bb_gb_stereo_gpu_release();
 return false;
}

static void upload(C3D_Tex *texture, const uint16_t *source, unsigned format)
{
 GSPGPU_FlushDataCache(source,SIDE*SIDE*sizeof(*source));
 GX_DisplayTransfer((u32 *)source,GX_BUFFER_DIM(SIDE,SIDE),texture->data,GX_BUFFER_DIM(SIDE,SIDE),
     GX_TRANSFER_IN_FORMAT(format)|GX_TRANSFER_OUT_FORMAT(format)|GX_TRANSFER_OUT_TILED(1));
}

static void passthrough(unsigned stage)
{
 C3D_TexEnv *env=C3D_GetTexEnv(stage);
 C3D_TexEnvInit(env);
 C3D_TexEnvSrc(env,C3D_Both,GPU_PREVIOUS,0,0);
 C3D_TexEnvFunc(env,C3D_Both,GPU_REPLACE);
}

static void setup(void)
{
 C3D_BindProgram(&gpu.program);
 C3D_CullFace(GPU_CULL_NONE);
 C3D_DepthMap(true,-1,0);
 C3D_LightEnvBind(NULL);
 C3D_AttrInfo *attr=C3D_GetAttrInfo();
 AttrInfo_Init(attr);
 AttrInfo_AddLoader(attr,0,GPU_FLOAT,4);
 C3D_BufInfo *buf=C3D_GetBufInfo();
 BufInfo_Init(buf);
 BufInfo_Add(buf,gpu.vertices,sizeof(*gpu.vertices),1,0);
 C3D_Mtx projection;
 Mtx_Ortho(&projection,0,SIDE,SIDE,0,0,1,true);
 C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,gpu.projection,&projection);
 C3D_TexEnvBufUpdate(C3D_Both,0);
 for(unsigned i=0;i<6;++i)passthrough(i);
 C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
}

static void draw(int color, int flags, int window)
{
 C3D_FVUnifSet(GPU_VERTEX_SHADER,gpu.shifts,-color/(float)SIDE,-flags/(float)SIDE,-window/(float)SIDE,0);
 C3D_DirtyTexEnv(C3D_GetTexEnv(0));
 C3D_DrawArrays(GPU_TRIANGLE_STRIP,0,4);
}

static void window_gate(unsigned stage, GPU_TEVSRC sample)
{
 C3D_TexEnv *env=C3D_GetTexEnv(stage);
 C3D_TexEnvSrc(env,C3D_Alpha,GPU_PREVIOUS,sample,0);
 C3D_TexEnvOpAlpha(env,GPU_TEVOP_A_SRC_ALPHA,GPU_TEVOP_A_SRC_R,GPU_TEVOP_A_SRC_ALPHA);
 C3D_TexEnvFunc(env,C3D_Alpha,GPU_ADD);
}

static bool resolve_base(int background)
{
 if(bb_gb_stereo_skip(GB3D_BASE_TARGET))return false;
 bb_gb_stereo_stage(GB3D_BASE_TARGET);
 C3D_FrameDrawOn(gpu.resolve_target);
 C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
 C3D_StencilTest(false,GPU_ALWAYS,0,255,0);
 C3D_AlphaTest(false,GPU_ALWAYS,0);
 C3D_TexSetWrap(&gpu.base,GPU_REPEAT,GPU_CLAMP_TO_EDGE);
 C3D_TexSetWrap(&gpu.flags,GPU_REPEAT,GPU_CLAMP_TO_EDGE);
 C3D_TexBind(0,&gpu.base);
 C3D_TexBind(1,&gpu.flags);
 C3D_TexBind(2,&gpu.flags);
 C3D_TexEnv *env=C3D_GetTexEnv(0);
 C3D_TexEnvSrc(env,C3D_RGB,GPU_TEXTURE0,0,0);
 C3D_TexEnvSrc(env,C3D_Alpha,GPU_TEXTURE1,0,0);
 C3D_TexEnvOpAlpha(env,GPU_TEVOP_A_SRC_G,0,0);
 if(bb_gb_stereo_skip(GB3D_BASE_DRAW))return false;
 bb_gb_stereo_stage(GB3D_BASE_DRAW);
 draw(0,0,0);
 /* If either sample is window, the first pass is the correct source.
  * Adding its 255 mask saturates alpha; a valid base keeps its priority. */
 window_gate(1,GPU_TEXTURE1);
 window_gate(2,GPU_TEXTURE2);
 C3D_AlphaTest(true,GPU_LESS,255);
 if(bb_gb_stereo_skip(GB3D_BASE_WINDOW))return false;
 bb_gb_stereo_stage(GB3D_BASE_WINDOW);
 draw(background,background,0);
 passthrough(1);
 passthrough(2);
 return true;
}

static bool resolve_objects(int scenery, int actor)
{
 if(bb_gb_stereo_skip(GB3D_RIGHT_CLEAR))return false;
 bb_gb_stereo_stage(GB3D_RIGHT_CLEAR);
 C3D_RenderTargetClear(gpu.right_target,C3D_CLEAR_DEPTH,0,0);
 if(bb_gb_stereo_skip(GB3D_RIGHT_TARGET))return false;
 bb_gb_stereo_stage(GB3D_RIGHT_TARGET);
 C3D_FrameDrawOn(gpu.right_target);
 C3D_TexBind(0,&gpu.resolved);
 C3D_TexEnv *env=C3D_GetTexEnv(0);
 C3D_TexEnvInit(env);
 C3D_TexEnvSrc(env,C3D_RGB,GPU_TEXTURE0,0,0);
 C3D_TexEnvSrc(env,C3D_Alpha,GPU_CONSTANT,0,0);
 C3D_TexEnvColor(env,0xffffffff);
 C3D_AlphaTest(false,GPU_ALWAYS,0);
 if(bb_gb_stereo_skip(GB3D_RIGHT_BASE))return false;
 bb_gb_stereo_stage(GB3D_RIGHT_BASE);
 draw(0,0,0);
 /* Save the resolved background priority in stencil for shifted sprites.
  * Stencil 1 blocks scenery. Stencil 2 blocks both sprite classes. */
 C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_DEPTH);
 C3D_TexEnvSrc(env,C3D_Alpha,GPU_TEXTURE0,0,0);
 C3D_StencilOp(GPU_STENCIL_KEEP,GPU_STENCIL_KEEP,GPU_STENCIL_REPLACE);
 C3D_StencilTest(true,GPU_ALWAYS,1,255,255);
 C3D_AlphaTest(true,GPU_GREATER,0);
 if(bb_gb_stereo_skip(GB3D_STENCIL_SCENERY))return false;
 bb_gb_stereo_stage(GB3D_STENCIL_SCENERY);
 draw(0,0,0);
 C3D_StencilTest(true,GPU_ALWAYS,2,255,255);
 C3D_AlphaTest(true,GPU_GREATER,127);
 if(bb_gb_stereo_skip(GB3D_STENCIL_ACTOR))return false;
 bb_gb_stereo_stage(GB3D_STENCIL_ACTOR);
 draw(0,0,0);
 C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
 C3D_StencilOp(GPU_STENCIL_KEEP,GPU_STENCIL_KEEP,GPU_STENCIL_KEEP);
 C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ZERO,GPU_ONE);
 C3D_TexSetWrap(&gpu.flags,GPU_CLAMP_TO_BORDER,GPU_CLAMP_TO_EDGE);
 C3D_TexBind(0,&gpu.object);
 C3D_TexBind(1,&gpu.flags);
 C3D_TexEnvSrc(env,C3D_Alpha,GPU_TEXTURE1,0,0);
 C3D_StencilTest(true,GPU_EQUAL,0,255,0);
 C3D_TexEnvOpAlpha(env,GPU_TEVOP_A_SRC_B,0,0);
 C3D_AlphaTest(true,GPU_GREATER,127);
 if(bb_gb_stereo_skip(GB3D_OBJ_SCENERY))return false;
 bb_gb_stereo_stage(GB3D_OBJ_SCENERY);
 draw(scenery,scenery,0);
 C3D_StencilTest(true,GPU_NOTEQUAL,2,255,0);
 C3D_TexEnvOpAlpha(env,GPU_TEVOP_A_SRC_ALPHA,0,0);
 if(bb_gb_stereo_skip(GB3D_OBJ_ACTOR))return false;
 bb_gb_stereo_stage(GB3D_OBJ_ACTOR);
 draw(actor,actor,0);
 return true;
}

C3D_Tex *bb_gb_stereo_gpu_draw(const bb_gb_stereo_planes *planes, unsigned strength, bool smooth)
{
 if(!gpu.ready)return NULL;
#define STEP(stage) do{ if(bb_gb_stereo_skip(stage))goto skipped; bb_gb_stereo_stage(stage); }while(0)
 STEP(GB3D_SPLIT);
 C3D_FrameSplit(0);
 STEP(GB3D_DT_BASE);
 upload(&gpu.base,&planes->base[0][0],GX_TRANSFER_FMT_RGB565);
 STEP(GB3D_DT_OBJECT);
 upload(&gpu.object,&planes->object[0][0],GX_TRANSFER_FMT_RGB565);
 STEP(GB3D_DT_FLAGS);
 upload(&gpu.flags,&planes->flags[0][0],GX_TRANSFER_FMT_RGBA4);
 STEP(GB3D_SETUP);
 setup();
 if(!resolve_base((BB_GB_STEREO_EDGE*strength+128)/256))goto skipped;
 int object=(2*strength+128)/256;
 if(!resolve_objects(object,-object))goto skipped;
 STEP(GB3D_RESTORE);
 gba_gpu_restore_ui();
 C3D_TexSetFilter(&gpu.right,smooth?GPU_LINEAR:GPU_NEAREST,smooth?GPU_LINEAR:GPU_NEAREST);
 bb_gb_stereo_stage(GB3D_DRAWN);
 return &gpu.right;
skipped:
 gba_gpu_restore_ui();
 return NULL;
#undef STEP
}
