#ifndef GPU_PICA_SPRITE_RENDERER_H
#define GPU_PICA_SPRITE_RENDERER_H

// Rectangle command dispatch, page wrapping and sprite submission.
// Included after the renderer's texture and primitive helpers.

// Wide, short, opaque framebuffer sprites can sample a native snapshot.
// Quantize RGB5 and apply modulation in the consuming draw, avoiding a
// separate RGBA8 decode draw for every strip. Mask-set makes every visible
// texel opaque; colour zero without STP must still remain transparent.
static bool PICA_COLD __attribute__((section(".pica_rtt.text")))
native_sprite(int x, int y, int w, int h, int u, int v, u32 col, u32 cmd)
{
	if (rtt_old() || (pica_debug & (PICA_DEBUG_NO_DRAW | PICA_DEBUG_REFERENCE_CACHE)) || !native_tex.data || !frame_open ||
		w < 128 || w > 256 || h > 4 ||
		(cmd & 2) || (ps.mask & 3) != 1 || ((ps.texpage >> 7) & 3) != 2 ||
		(ps.texpage & 0x3000) || (ps.texwin & 0x3ff) ||
		x < ps.dx1 || y < ps.dy1 || x+w > ps.dx2 || y+h > ps.dy2) return false;
	int sx=(ps.texpage&15)*64+u, sy=((ps.texpage>>4)&1)*256+v;
	int bx=sx&~7, by=sy&~7, cw=((sx+w+7)&~7)-bx, ch=((sy+h+7)&~7)-by;
	if (cw>256 || ch>16 || bx+cw>VRAM_W || by+ch>VRAM_H) return false;
	flush();
	pvtx *out=alloc_verts(6);
	if (!out) return false;
	// The render target has top-down native tile rows; texture sampling
	// flips V. Copy the band verbatim and reverse the consuming UVs.
	int first=(int)(out-vbuf), tu=sx-bx, tv=ch-(sy-by);
	if (cmd&1) col=0xff808080;
	pvtx q[6]={
		{ x,y,tu,tv,col }, { x+w,y,tu+w,tv,col }, { x,y+h,tu,tv-h,col },
		{ x+w,y,tu+w,tv,col }, { x+w,y+h,tu+w,tv-h,col }, { x,y+h,tu,tv-h,col } };
	to_gpu(q,6);
	memcpy(out,q,sizeof(q));
	C3D_FrameSplit(0); st_splits++;
	GX_TextureCopy((u32*)((u16*)vram_tex.data+tiled(bx,by,VRAM_W)),
		GX_BUFFER_DIM(cw,VRAM_W-cw),
		(u32*)((u16*)native_tex.data+tiled(0,16-ch,256)),
		GX_BUFFER_DIM(cw,256-cw),cw*ch*2,8);
	if (base_dirty) apply_base();
	C3D_SetScissor(GPU_SCISSOR_NORMAL,ps.dx1,0,ps.dx2,VRAM_H);
	C3D_FVUnifSet(GPU_VERTEX_SHADER,u_texscale,1.f/256,1.f/16,0,0);
	C3D_TexBind(0,&native_tex); clear_tex_cache();
	for (int i=0;i<6;i++) C3D_TexEnvInit(C3D_GetTexEnv(i));
	C3D_TexEnv *e=C3D_GetTexEnv(0);
	C3D_TexEnvSrc(e,C3D_RGB,GPU_TEXTURE0,GPU_CONSTANT,0);
	C3D_TexEnvFunc(e,C3D_RGB,GPU_MODULATE); C3D_TexEnvColor(e,0x001f1f1f);
	C3D_TexEnvSrc(e,C3D_Alpha,GPU_TEXTURE0,GPU_TEXTURE0,0);
	C3D_TexEnvOpAlpha(e,GPU_TEVOP_A_SRC_R,GPU_TEVOP_A_SRC_G,0);
	C3D_TexEnvFunc(e,C3D_Alpha,GPU_ADD); C3D_TexEnvScale(e,C3D_Alpha,GPU_TEVSCALE_4);
	e=C3D_GetTexEnv(1); C3D_TexEnvScale(e,C3D_RGB,GPU_TEVSCALE_4);
	C3D_TexEnvSrc(e,C3D_Alpha,GPU_PREVIOUS,GPU_TEXTURE0,0);
	C3D_TexEnvOpAlpha(e,GPU_TEVOP_A_SRC_ALPHA,GPU_TEVOP_A_SRC_B,0);
	C3D_TexEnvFunc(e,C3D_Alpha,GPU_ADD); C3D_TexEnvScale(e,C3D_Alpha,GPU_TEVSCALE_4);
	e=C3D_GetTexEnv(2); C3D_TexEnvScale(e,C3D_RGB,GPU_TEVSCALE_2);
	C3D_TexEnvScale(e,C3D_Alpha,GPU_TEVSCALE_4);
	e=C3D_GetTexEnv(3);
	// Sprites have one colour. Keep the tint independent of vertex
	// interpolation by supplying it directly as a TEV constant.
	C3D_TexEnvSrc(e,C3D_RGB,GPU_PREVIOUS,GPU_CONSTANT,0);
	C3D_TexEnvColor(e,col);
	C3D_TexEnvFunc(e,C3D_RGB,GPU_MODULATE); C3D_TexEnvScale(e,C3D_RGB,GPU_TEVSCALE_2);
	C3D_TexEnvSrc(e,C3D_Alpha,GPU_PREVIOUS,GPU_TEXTURE0,0);
	C3D_TexEnvFunc(e,C3D_Alpha,GPU_ADD); C3D_TexEnvScale(e,C3D_Alpha,GPU_TEVSCALE_4);
	C3D_AlphaTest(true,GPU_GREATER,0);
	C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ZERO);
	C3D_DrawArrays(GPU_TRIANGLES,first,6);
#ifdef PICA_SIM_HASH
	// This path has no atlas entry. Include its ordered snapshot and draw
	// explicitly, rather than silently omitting it from cold-boot hashes.
	u32 record[] = { 0x4e415456, (u32)sx, (u32)sy, (u32)x, (u32)y,
		(u32)w, (u32)h, col, ps.texpage, ps.mask };
	sim_hash(record, sizeof(record));
#endif
	vstart=vpos; seq++; st_batches++; st_prims++; st_gpu_copies++;
	psx3d_skip.render_prims++;
	known_fx0=1; known_fx1=0; alt_fx0=1; alt_fx1=0;
	mark_drawn(x,y,x+w-1,y+h-1);
	base_dirty=state_dirty=true; sent_valid=false;
	return true;
}

// Single pass, in bounds and no deferred geometry. Keep the original
// primitive order and never read from the write-only vertex buffer.
static noinline __attribute__((section(".bb_ps1_helpers.text")))
void sprite_inside(int x, int y, int right, int bottom, int u, int v, int u1, int v1,
	u32 col, int blend, int mode, tcache *tex)
{
	int fine = !rtt_old();
	mark_drawn(x, y, right - fine, bottom - fine);
	bool untex = !tex, semi = blend != BL_OPAQUE;
	if (untex) {
		tex = plain;
		u = u1 = plain->ax + 8;
		v = v1 = plain->ay + 8;
	}
	col = (mode == TX_RAW ? 0x808080 : col & 0xffffff) |
		(!semi ? 0xff000000 : untex ? 0x40000000 : 0x80000000);
	use_state(DRAW_MODE(BL_HALF, TX_MOD, 0, false));
	u32a *o = (u32a *)alloc_verts(6);
	if (!o) return;
	u32 l = x * GPU_UNIT, t = (u32)(y * GPU_UNIT) << 16;
	u32 r = right * GPU_UNIT - (right == VRAM_W);
	u32 b = (u32)(bottom * GPU_UNIT - (bottom == VRAM_H)) << 16;
	u32 vt = (u32)v << 16, vb = (u32)v1 << 16;
	o[0] = l | t; o[1] = (u16)u | vt; o[2] = col;
	o[3] = o[9] = r | t; o[4] = o[10] = (u16)u1 | vt; o[5] = o[11] = col;
	o[6] = o[15] = l | b; o[7] = o[16] = (u16)u | vb; o[8] = o[17] = col;
	o[12] = r | b; o[13] = (u16)u1 | vb; o[14] = col;
	batch_semi |= semi;
	batch_untex |= untex;
	tex->used_seq = seq + 1;
	st_prims++; psx3d_skip.render_prims++;
}

// one sprite (or a part of one) at x, y with page texels from u, v
static void sprite(int x, int y, int sw, int sh, int u, int v, u32 col, u32 cmd, u32 clut)
{
	bool textured = cmd & 4;
	int u0 = 0, v0 = 0, u1 = 0, v1 = 0;
	tcache *tex = NULL;
	if (textured) {
		bool fx = ps.texpage & (1 << 12), fy = ps.texpage & (1 << 13);
		// Split at each wrap in either direction, including repeated pages.
		// Flipped texels run u, u-1, ... 0, 255; their first span is u+1.
		if (sw > (fx ? u + 1 : 256 - u)) {
			int k = fx ? u + 1 : 256 - u;
			sprite(x, y, k, sh, u, v, col, cmd, clut);
			sprite(x + k, y, sw - k, sh, fx ? 255 : 0, v, col, cmd, clut);
			return;
		}
		if (sh > (fy ? v + 1 : 256 - v)) {
			int k = fy ? v + 1 : 256 - v;
			sprite(x, y, sw, k, u, v, col, cmd, clut);
			sprite(x, y + k, sw, sh - k, u, fy ? 255 : 0, col, cmd, clut);
			return;
		}
		u0 = u; v0 = v;
		u1 = u0 + sw; v1 = v0 + sh;
		if (fx) { u0 = u0 + 1; u1 = u0 - sw; }   // x flip
		if (fy) { v0 = v0 + 1; v1 = v0 - sh; }   // y flip
		int ua = u0 < u1 ? u0 : u1, ub = u0 < u1 ? u1 : u0;
		int va = v0 < v1 ? v0 : v1, vb = v0 < v1 ? v1 : v0;
		// Most sprites are small assets. Do not fetch the RTT-only code or
		// resource descriptors for them on the Old's small caches.
		if (sw >= 128 && sh <= 4 && native_sprite(x,y,sw,sh,u,v,col,cmd)) return;
		tex = texture_for(ps.texpage, clut, ua, ub - 1, va, vb - 1);
		u0 += tex->ax - tex->rx; u1 += tex->ax - tex->rx;
		v0 += tex->ay - tex->ry; v1 += tex->ay - tex->ry;
	}
	int texmode = !textured ? TX_NONE : (cmd & 1) ? TX_RAW : TX_MOD;
	if (!addq.n && ready && !(pica_debug & 4096) && blend_of(cmd) <= BL_HALF &&
		x >= ps.dx1 && y >= ps.dy1 && x + sw <= ps.dx2 && y + sh <= ps.dy2) {
		sprite_inside(x, y, x + sw, y + sh, u0, v0, u1, v1, col, blend_of(cmd), texmode, tex);
		return;
	}
	pvtx q[4] = { { x, y, u0, v0, col }, { x + sw, y, u1, v0, col }, { x, y + sh, u0, v1, col },
		{ x + sw, y + sh, u1, v1, col } };
	emit_quad(q, blend_of(cmd), texmode, tex);
}

static void PICA_COLD draw_rect_impl(const u32 *w, u32 cmd)
{
	bool textured = cmd & 4;
	int sw, sh;
	switch ((cmd >> 3) & 3) {
	case 1: sw = sh = 1; break;
	case 2: sw = sh = 8; break;
	case 3: sw = sh = 16; break;
	default: {
		u32 wh = w[textured ? 3 : 2];
		sw = wh & 0x3ff; sh = (wh >> 16) & 0x1ff;
	}
	}
	if (!sw || !sh)
		return;
	int x = sext11(sext11(w[1]) + ps.ox), y = sext11(sext11(w[1] >> 16) + ps.oy);
	u32 col = (w[0] & 0xffffff) | 0xff000000;
	u32 uv = textured ? w[2] : 0;
	sprite(x, y, sw, sh, uv & 0xff, (uv >> 8) & 0xff, col, cmd, uv >> 16);
}

static void draw_rect(const u32 *w, u32 cmd)
{
 u64 started = phase_begin(1);
 draw_rect_impl(w, cmd);
 phase_end(1, started);
}

#endif
