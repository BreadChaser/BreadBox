/* The printed spines' highlight (box_light.c, box_light.v.pica), computed as the GPU's fragment lighting does it:
 * the rolled normal from the shader's quaternion, the view vector in the same frame, the key light, D0 = (N.H)^p.
 * Checks: the quaternion is a unit one at both edges (the GPU normalizes it between them, as d0 does); the highlight moves one way across
 * the face as the camera pans; PS1 plastic's lobe is narrower than card's. The CPU cannot check the shader itself or
 * the Old's frame time: those are the emulator and hardware runs.
 * The constants are the shader's (rollcard, rollplastic) and box_light.c's (powers, key): keep them in step. */
#include <assert.h>
#include <math.h>
#include <stdio.h>

static const double roll[2][4] = {{0.05, -0.15, 0.00117647, 0.98742088}, {0.05, -0.22, 0.00172549, 0.97437159}};
static const double power[2] = {28, 76}, key[3] = {-.38, .45, .81};

static void rotate(const double q[4], const double v[3], double out[3])
{
    /* v' = v + 2 w (q x v) + 2 q x (q x v), q = (x, y, z, w) */
    double t[3] = {2 * (q[1] * v[2] - q[2] * v[1]), 2 * (q[2] * v[0] - q[0] * v[2]), 2 * (q[0] * v[1] - q[1] * v[0])};
    out[0] = v[0] + q[3] * t[0] + (q[1] * t[2] - q[2] * t[1]);
    out[1] = v[1] + q[3] * t[1] + (q[2] * t[0] - q[0] * t[2]);
    out[2] = v[2] + q[3] * t[2] + (q[0] * t[1] - q[1] * t[0]);
}
static void unit(double v[3]) { double n = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); for (int i = 0; i < 3; i++) v[i] /= n; }

/* D0 at a point `alpha` (0 left .. 255 right) of a 30 mm face at x 0..30, the camera at (cx, 60, -400) (room mm, the
 * face looks along -z; the shader flips z so the face looks along +z). */
static double d0(int plastic, double alpha, double cx)
{
    const double *r = roll[plastic];
    double q[4] = {r[0], r[1] + r[2] * alpha, 0, r[3]}, qn = sqrt(q[0] * q[0] + q[1] * q[1] + q[3] * q[3]);
    for (int i = 0; i < 4; i++) q[i] /= qn;
    double n[3], z[3] = {0, 0, 1};
    rotate(q, z, n);
    double px = 30 * alpha / 255, v[3] = {cx - px, 60 - 0, -(-400 - 0)};
    unit(v);
    double l[3] = {key[0], key[1], key[2]}, h[3];
    unit(l);
    for (int i = 0; i < 3; i++) h[i] = l[i] + v[i];
    unit(h);
    double nh = n[0] * h[0] + n[1] * h[1] + n[2] * h[2];
    return nh > 0 ? pow(nh, power[plastic]) : 0;
}

int main(void)
{
    for (int m = 0; m < 2; m++)
        for (int a = 0; a <= 255; a += 255) {
            const double *r = roll[m];
            double y = r[1] + r[2] * a, len = sqrt(r[0] * r[0] + y * y + r[3] * r[3]);
            assert(fabs(len - 1) < .001);   /* unit at the edges; the GPU normalizes the interpolated one per fragment */
        }
    for (int m = 0; m < 2; m++) {
        double last = -1;
        for (double cx = -300; cx <= 300; cx += 50) {   /* the camera pans left to right: the peak moves one way */
            int best = 0;
            for (int a = 1; a <= 255; a++) if (d0(m, a, cx) > d0(m, best, cx)) best = a;
            assert(best >= last);
            last = best;
        }
    }
    /* the lobe's width across the face at a fixed camera: plastic narrower than card */
    double width[2];
    for (int m = 0; m < 2; m++) {
        double peak = 0;
        for (int a = 0; a <= 255; a++) if (d0(m, a, 0) > peak) peak = d0(m, a, 0);
        int over = 0;
        for (int a = 0; a <= 255; a++) over += d0(m, a, 0) > peak / 2;
        width[m] = over;
    }
    assert(width[1] < width[0]);
    printf("spine highlight: unit quaternions at the edges, the peak follows the camera, plastic %g < card %g wide: PASS\n",
           width[1], width[0]);
    return 0;
}
