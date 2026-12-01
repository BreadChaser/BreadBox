// Nothing the Room draws lies closer to another surface than the 3DS's 16-bit depth buffer can tell.
//
// The top screen's depth buffer has 16 bits: with the room's camera one step is about 10 mm at Home's distance. Two
// surfaces that face the same way, overlap, and lie closer than that show through each other in streaks that move
// with the camera (the bookcase's back boards 2 mm apart, the framed print 1 mm over its frame, the wall picture
// 2 mm off its backing). Checked here on the shipped room, with the app's own code: every depth-tested triangle of
// the file (all parts but the added glows), the cubbies' backs as room_case_mesh makes them, and the layers on the
// two side walls at the distances room_wall_of read from the file. Every pair that faces the same way within 3
// degrees, lies 0.3 to 60 mm apart and shares more than 8 x 8 mm is looked at from every camera stop and from
// halfway along the glide from Home to it, through room_camera: where the shared area is on screen, a ray through
// its middle must find the two surfaces two depth units apart from a stop and one along a glide.
// The room build runs the same check in Python (tools/room/lamplight/depth.py) and stops when it fails; this one is
// the app's side of it. Then three broken rooms must fail: a board 2 mm in front of the cubbies' backs, the wall
// picture 2 mm off its backing, and a copy of the Settings place's fronts 5 mm nearer.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "room.h"
#include "room_walls.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef struct { float p[3][3], n[3], c[3]; const char *name; bool both; } tri;   // both: drawn without culling (the app's layers)
static tri *T;
static int nt, cap;

static void add2(const float a[3], const float b[3], const float c[3], const char *name, bool both)
{
	if (nt == cap) T = realloc(T, (cap = cap ? cap * 2 : 4096) * sizeof(tri));
	tri *t = &T[nt];
	memcpy(t->p[0], a, 12); memcpy(t->p[1], b, 12); memcpy(t->p[2], c, 12);
	float u[3], v[3];
	for (int i = 0; i < 3; i++) { u[i] = b[i] - a[i]; v[i] = c[i] - a[i]; t->c[i] = (a[i] + b[i] + c[i]) / 3; }
	t->n[0] = u[1] * v[2] - u[2] * v[1]; t->n[1] = u[2] * v[0] - u[0] * v[2]; t->n[2] = u[0] * v[1] - u[1] * v[0];
	float l = sqrtf(t->n[0] * t->n[0] + t->n[1] * t->n[1] + t->n[2] * t->n[2]);
	if (l < 100) return;   // under half a square centimetre: no surface
	for (int i = 0; i < 3; i++) t->n[i] /= l;
	t->name = name;
	t->both = both;
	nt++;
}
static void add(const float a[3], const float b[3], const float c[3], const char *name) { add2(a, b, c, name, !strcmp(name, "fringe") || !strncmp(name, "app:", 4)); }

static void add_quad(const room_vertex q[4], const char *name)
{
	float p[4][3];
	for (int i = 0; i < 4; i++) { p[i][0] = q[i].x; p[i][1] = q[i].y; p[i][2] = q[i].z; }
	add(p[0], p[1], p[2], name); add(p[0], p[2], p[3], name);
}

static void *slurp(const char *path, size_t *size)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	*size = (size_t)ftell(f);
	rewind(f);
	void *p = malloc(*size);
	if (fread(p, 1, *size, f) != *size) { free(p); p = NULL; }
	fclose(f);
	return p;
}

// The surfaces of the room as the app draws them. broken: 0 as shipped, 1 a board 2 mm before the cubbies' backs,
// 2 the wall picture 2 mm off its backing, 3 the Settings place's fronts again 5 mm nearer.
static void gather(const room_file *f, int broken)
{
	nt = 0;
	const room_bbr_header *h = f->head;
	for (unsigned i = 0; i < h->npart; i++) {
		const room_bbr_part *p = &f->part[i];
		if (p->mode == ROOM_MODE_ADD) continue;   // glows, steam, beams: added without a depth write
		for (unsigned k = 0; k + 2 < p->count; k += 3) {
			float q[3][3];
			for (int j = 0; j < 3; j++) {
				room_vertex v = room_vertex_at(f, f->idx[p->first + k + j]);
				q[j][0] = v.x; q[j][1] = v.y; q[j][2] = v.z;
			}
			add(q[0], q[1], q[2], p->name);
			if (broken == 3 && !strncmp(p->name, "p_set", 12)) {
				float n[3] = { (q[1][1] - q[0][1]) * (q[2][2] - q[0][2]) - (q[1][2] - q[0][2]) * (q[2][1] - q[0][1]), 0,
					(q[1][0] - q[0][0]) * (q[2][1] - q[0][1]) - (q[1][1] - q[0][1]) * (q[2][0] - q[0][0]) };
				if (n[2] < 0 && fabsf(n[2]) > 4000 && fabsf(n[0]) < .3f * fabsf(n[2])) {
					for (int j = 0; j < 3; j++) q[j][2] -= 5;
					add(q[0], q[1], q[2], "doubled");
				}
			}
		}
	}
	// the cubbies' backs, as the app makes them for a library of three systems
	static room_vertex mesh[24 * 36];
	room_section s[3] = { { ROOM_SPINE_MIXED, 4, 20 }, { ROOM_SPINE_CARTON, 10, 27 }, { ROOM_SPINE_JEWEL, 12, 14 } };
	room_case_plan plan;
	room_case_plan_make(f, s, 3, &plan);
	int first[ROOM_CUBBIES + 1], backs = 0;
	room_case_mesh(f, s, &plan, 2, mesh, 24 * 36, first, &backs);
	CHECK(backs == 24 * 6, "the cubbies' backs: %d vertices", backs);
	for (int i = 0; i + 2 < backs; i += 3) {
		float q[3][3];
		for (int j = 0; j < 3; j++) { q[j][0] = mesh[i + j].x; q[j][1] = mesh[i + j].y; q[j][2] = mesh[i + j].z; }
		add(q[0], q[1], q[2], "app: cubby backs");
		if (broken == 1) {
			for (int j = 0; j < 3; j++) q[j][2] -= 2;
			add(q[0], q[1], q[2], "app: a second back board");
		}
	}
	// the side walls' layers at the distances the app read from the file
	static const char *const layer[2][3] = { { "app: poster picture", "", "" }, { "app: card shadows", "app: cards", "app: pins" } };
	for (int k = 0; k < 2; k++) {
		room_wall w;
		CHECK(room_wall_of(f, k ? "board" : "poster", &w), "the %s", k ? "board" : "poster");
		if (broken == 2 && !k) w.layer[0] = 2;
		for (int l = 0; l < (k ? 3 : 1); l++) {
			room_vertex q[4];
			static const float st[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
			for (int i = 0; i < 4; i++) room_wall_point(&w, st[w.plane[5] > 0 ? i : 3 - i][0], st[w.plane[5] > 0 ? i : 3 - i][1], w.layer[l], &q[i]);
			add_quad(q, layer[k][l]);
		}
	}
}

// the area two triangles share in the plane (u, v) and its middle: b clipped against a's edges
static float shared(const float a[3][2], const float b[3][2], float mid[2])
{
	float A[3][2];
	memcpy(A, a, sizeof(A));
	if ((A[1][0] - A[0][0]) * (A[2][1] - A[0][1]) - (A[2][0] - A[0][0]) * (A[1][1] - A[0][1]) < 0) {
		float t0 = A[1][0], t1 = A[1][1];
		A[1][0] = A[2][0]; A[1][1] = A[2][1]; A[2][0] = t0; A[2][1] = t1;
	}
	float poly[16][2], out[16][2];
	int n = 3;
	memcpy(poly, b, 6 * sizeof(float));
	for (int k = 0; k < 3 && n >= 3; k++) {
		const float *p0 = A[k], *p1 = A[(k + 1) % 3];
		int m = 0;
		for (int i = 0; i < n; i++) {
			const float *c = poly[i], *d = poly[(i + 1) % n];
			float sc = (p1[0] - p0[0]) * (c[1] - p0[1]) - (p1[1] - p0[1]) * (c[0] - p0[0]);
			float sd = (p1[0] - p0[0]) * (d[1] - p0[1]) - (p1[1] - p0[1]) * (d[0] - p0[0]);
			if (sc >= 0 && m < 15) { out[m][0] = c[0]; out[m][1] = c[1]; m++; }
			if ((sc >= 0) != (sd >= 0) && m < 15) {
				float t = sc / (sc - sd);
				out[m][0] = c[0] + (d[0] - c[0]) * t; out[m][1] = c[1] + (d[1] - c[1]) * t; m++;
			}
		}
		n = m;
		memcpy(poly, out, sizeof(poly));
	}
	if (n < 3) return 0;
	float area = 0;
	mid[0] = mid[1] = 0;
	for (int i = 0; i < n; i++) {
		area += poly[i][0] * poly[(i + 1) % n][1] - poly[i][1] * poly[(i + 1) % n][0];
		mid[0] += poly[i][0] / n; mid[1] += poly[i][1] / n;
	}
	return fabsf(area) / 2;
}

static float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// the 16-bit depth of a point under the camera's matrix (rows 2 and 3: z in -w..0), and whether it is on screen
static bool depth_of(const float m[16], const float q[3], float *units)
{
	float c[4];
	for (int r = 0; r < 4; r++) c[r] = m[r * 4] * q[0] + m[r * 4 + 1] * q[1] + m[r * 4 + 2] * q[2] + m[r * 4 + 3];
	*units = c[3] > 0 ? -c[2] / c[3] * 65535.0f : 0;
	return c[3] > 0 && fabsf(c[0]) <= c[3] && fabsf(c[1]) <= c[3] && c[2] <= 0 && c[2] >= -c[3];
}

// How many pairs lie inside the depth step, worst first in `worst` (the names of the closest pair and its numbers).
static int check(const room_file *f, const char *want, bool say)
{
	static const char *const stops[] = { "home", "continue", "library", "settings", "together", "share", "poster", "board" };
	room_pose pose[16];
	bool glide[16];
	int np = 0;
	room_pose home;
	CHECK(room_pose_of(f, "home", &home), "pose.home");
	for (unsigned i = 0; i < sizeof(stops) / sizeof(stops[0]); i++) {
		room_pose p;
		if (!room_pose_of(f, stops[i], &p)) continue;
		glide[np] = false;
		pose[np++] = p;
		if (i) {
			room_pose g = p;
			for (int k = 0; k < 3; k++) { g.pos[k] = (p.pos[k] + home.pos[k]) / 2; g.look[k] = (p.look[k] + home.look[k]) / 2; }
			g.F = (p.F + home.F) / 2;
			glide[np] = true;
			pose[np++] = g;
		}
	}
	float M[16][16];
	for (int i = 0; i < np; i++) { float r[3], u[3], at[3]; room_camera(&pose[i], 0, M[i], r, u, at); }
	int bad = 0, pairs = 0, hit = 0;
	const float cosang = cosf(3.0f * 3.14159265f / 180);
	for (int i = 0; i < nt; i++) {
		const tri *a = &T[i];
		float u[3] = { a->n[2], 0, -a->n[0] };   // n x up
		float ul = sqrtf(u[0] * u[0] + u[2] * u[2]);
		if (ul < .1f) { u[0] = 1; u[1] = u[2] = 0; } else { u[0] /= ul; u[2] /= ul; }
		float v[3] = { a->n[1] * u[2] - a->n[2] * u[1], a->n[2] * u[0] - a->n[0] * u[2], a->n[0] * u[1] - a->n[1] * u[0] };
		float a2[3][2];
		for (int k = 0; k < 3; k++) { a2[k][0] = dot(a->p[k], u); a2[k][1] = dot(a->p[k], v); }
		for (int j = i + 1; j < nt; j++) {
			const tri *b = &T[j];
			// the same facing; a layer the app draws without culling is seen from both sides
			float same = dot(a->n, b->n);
			if ((a->both || b->both ? fabsf(same) : same) < cosang) continue;
			float d[3] = { b->c[0] - a->c[0], b->c[1] - a->c[1], b->c[2] - a->c[2] };
			float gap = fabsf(dot(d, a->n));
			if (gap <= .3f || gap >= 60) continue;
			float b2[3][2], mid[2];
			for (int k = 0; k < 3; k++) { b2[k][0] = dot(b->p[k], u); b2[k][1] = dot(b->p[k], v); }
			if (shared(a2, b2, mid) < 64) continue;
			pairs++;
			// the shared area's middle on a's plane, and where the ray from each camera through it meets b's plane
			float pa[3], off = dot(a->c, a->n);
			for (int k = 0; k < 3; k++) pa[k] = u[k] * mid[0] + v[k] * mid[1] + a->n[k] * off;
			float worst = 1e9f;
			int at = -1;
			for (int c = 0; c < np; c++) {
				float ua, ub, ray[3] = { pa[0] - pose[c].pos[0], pa[1] - pose[c].pos[1], pa[2] - pose[c].pos[2] };
				float den = dot(b->n, ray);
				if (!depth_of(M[c], pa, &ua) || fabsf(den) < 1e-6f) continue;
				// a face of the file is drawn only towards its front: both must be seen from here
				if ((!a->both && dot(a->n, ray) >= 0) || (!b->both && dot(b->n, ray) >= 0)) continue;
				float t = (dot(b->n, b->c) - dot(b->n, pose[c].pos)) / den, pb[3];
				for (int k = 0; k < 3; k++) pb[k] = pose[c].pos[k] + ray[k] * t;
				if (!depth_of(M[c], pb, &ub)) continue;
				float need = glide[c] ? 1.0f : 2.0f, got = fabsf(ua - ub);
				if (got < need && got / need < worst) { worst = got / need; at = c; }
			}
			if (at < 0) continue;
			bad++;
			if (want && (!strcmp(a->name, want) || !strcmp(b->name, want))) hit++;
			if (say) printf("  %s / %s %.1f mm apart: %.2f of the depth units needed (view %d%s)\n", a->name, b->name, gap, worst, at, glide[at] ? ", along a glide" : "");
		}
	}
	if (want) return hit;
	CHECK(pairs > 100, "only %d close pairs looked at", pairs);
	return bad;
}

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "assets/romfs/room/room.bbr";
	size_t size;
	void *data = slurp(path, &size);
	if (!data) { printf("FAIL: cannot read %s\n", path); return 1; }
	room_file f;
	char err[64];
	CHECK(room_parse(&f, data, size, err, sizeof(err)), "parse: %s", err);
	if (fails) return 1;
	gather(&f, 0);
	int n = nt, bad = check(&f, NULL, true);
	CHECK(bad == 0, "%d pairs of surfaces inside the 16-bit depth step", bad);
	static const char *const broken[] = { "", "app: a second back board", "app: poster picture", "doubled" };
	for (int k = 1; k <= 3; k++) {
		gather(&f, k);
		CHECK(check(&f, broken[k], false) > 0, "not caught: %s", broken[k]);
	}
	free(data);
	free(T);
	if (!fails) printf("room depth PASS: %d surfaces, none inside the depth step from 15 views; three broken rooms caught\n", n);
	return fails != 0;
}
