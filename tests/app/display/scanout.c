/* A bright rectangle with black (or recycled) texels outside it. Check
 * every subpixel against software linear sampling clamped to the picture. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "platform_video.h"
#include "app_config.h"

psx3d_config g_cfg;
static int scale, count;
static unsigned char picture[480][800];
static Tex3DS_SubTexture src;
static C2D_DrawParams dst;
static bool aa;
bool video_top_aa(void) { return aa; }
bool video_top_plain(void) { return aa && scale == 1; }

static int check_axis(float start, float length, float uv, float span, float origin, float size, int n)
{
	int pixels = 0;
	for (int i = 0; i < size*scale; ++i) {
		float sample = origin + (i+.5f)/scale;
		if (sample < start || sample >= start+length) continue;
		pixels++;
		float actual = uv + span*((sample-start)/length);
		float ideal = (sample-origin)*n/size;
		float expected = fmaxf(.5f, fminf(n-.5f, ideal));
		/* White inside, black outside. Linear filtering weights the
		 * first and last texels by their distance to the border. */
		float weight = fminf(1, fminf(actual+.5f, n+.5f-actual));
		assert(lroundf(255*weight) == 255);
		assert(fabsf(actual-expected) < .001f);
	}
	return pixels;
}

bool C2D_DrawImage(C2D_Image im, const C2D_DrawParams *p, const C2D_ImageTint *tint)
{
	const Tex3DS_SubTexture *s = im.subtex;
	assert(!tint);
	count++;
	if (!g_cfg.smooth) {
		assert(s == &src && p == &dst);
		return true;
	}
	int cols = check_axis(p->pos.x,p->pos.w,(s->left-src.left)*1024,(s->right-s->left)*1024,dst.pos.x,dst.pos.w,src.width);
	int rows = check_axis(p->pos.y,p->pos.h,(src.top-s->top)*512,(s->top-s->bottom)*512,dst.pos.y,dst.pos.h,src.height);
	int x = ceilf((p->pos.x-dst.pos.x)*scale-.5f);
	int y = ceilf((p->pos.y-dst.pos.y)*scale-.5f);
	for (int j=y; j<y+rows; j++) for (int i=x; i<x+cols; i++) {
			assert(!picture[j][i]);
			picture[j][i] = 255;
		}
	return true;
}

int main(void)
{
	const int widths[] = {256,320,368,512,640};
	for (int i=0;i<5;i++) for (int h=240;h<=480;h+=240) for (int mode=0;mode<3;mode++) {
		int w=widths[i], y=h==240?256:0;
		aa=mode!=0;
		scale=mode==2?2:1;
		src=(Tex3DS_SubTexture){w,h,0,1-y/512.f,w/1024.f,1-(y+h)/512.f};
		for (int smooth=0;smooth<=1;smooth++) for (int j=0;j<3;j++) {
			dst=(C2D_DrawParams){{j==0?40:j==1?0:39.5f,0,j==1?400:320,240}};
			g_cfg.smooth=smooth;
			count=0;
			assert(ps1_draw_scanout((C2D_Image){NULL,&src},&dst,NULL));
			if (smooth) {
				for (int y=0; y<240*scale; y++) for (int x=0; x<dst.pos.w*scale; x++) {
					assert(picture[y][x] == 255);
					picture[y][x] = 0;
				}
			}
			assert(count>=1 && count<=9);
			if (!smooth || (j==0 && w>=320*scale && h>=240*scale)) assert(count==1);
		}
	}
	puts("PS1 scanout: native and supersampled smooth edges, stereo offsets and nearest passed");
}
