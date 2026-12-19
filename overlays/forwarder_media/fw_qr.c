#include <string.h>

#include "fw_qr.h"

static bool ascii_ieq(const char *a, const char *b, size_t n)
{
	for (size_t i = 0; i < n; ++i) {
		unsigned char ca = (unsigned char)a[i];
		unsigned char cb = (unsigned char)b[i];
		if (ca >= 'A' && ca <= 'Z') ca += 'a' - 'A';
		if (cb >= 'A' && cb <= 'Z') cb += 'a' - 'A';
		if (ca != cb)
			return false;
	}
	return true;
}

bool fw_qr_validate_url(const char *raw, char url_out[FW_QR_MAX_TEXT], char host_out[FW_QR_MAX_HOST])
{
	if (!raw || !url_out || !host_out)
		return false;
	while (*raw == ' ' || *raw == '\t' || *raw == '\r' || *raw == '\n')
		++raw;
	size_t len = strlen(raw);
	while (len && (raw[len - 1] == ' ' || raw[len - 1] == '\t' ||
	               raw[len - 1] == '\r' || raw[len - 1] == '\n'))
		--len;
	if (len < 10 || len >= FW_QR_MAX_TEXT)
		return false;

	size_t scheme_len = 0;
	if (len > 8 && ascii_ieq(raw, "https://", 8))
		scheme_len = 8;
	else if (len > 7 && ascii_ieq(raw, "http://", 7))
		scheme_len = 7;
	else
		return false;

	for (size_t i = 0; i < len; ++i) {
		unsigned char c = (unsigned char)raw[i];
		if (c <= 0x20 || c >= 0x7f)
			return false;
	}

	const char *auth = raw + scheme_len;
	const char *auth_end = auth;
	while (auth_end < raw + len && *auth_end != '/' && *auth_end != '?' && *auth_end != '#')
		++auth_end;
	if (auth_end == auth)
		return false;
	// Refuse embedded userinfo (@) and IPv6 brackets.
	for (const char *p = auth; p < auth_end; ++p)
		if (*p == '@' || *p == '[' || *p == ']')
			return false;

	const char *colon = NULL;
	for (const char *p = auth; p < auth_end; ++p) {
		if (*p == ':') {
			if (colon) return false;
			colon = p;
		}
	}
	const char *host_end = colon ? colon : auth_end;
	if (colon) {
		// Validate optional numeric port 1..65535.
		if (colon + 1 >= auth_end)
			return false;
		unsigned port = 0;
		for (const char *p = colon + 1; p < auth_end; ++p) {
			if (*p < '0' || *p > '9')
				return false;
			port = port * 10u + (unsigned)(*p - '0');
			if (port > 65535u)
				return false;
		}
		if (!port)
			return false;
	}

	size_t host_len = (size_t)(host_end - auth);
	if (!host_len || host_len >= FW_QR_MAX_HOST || auth[0] == '.' || auth[host_len - 1] == '.')
		return false;
	bool has_dot = false;
	for (size_t i = 0; i < host_len; ++i) {
		char c = auth[i];
		bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
		          (c >= '0' && c <= '9') || c == '-' || c == '.';
		if (!ok)
			return false;
		if (c == '.') {
			if (i && auth[i - 1] == '.')
				return false;
			has_dot = true;
		}
	}
	if (!has_dot)
		return false;

	memcpy(url_out, raw, len);
	url_out[len] = '\0';
	// Normalize scheme lowercase.
	for (size_t i = 0; i < scheme_len - 3; ++i)
		if (url_out[i] >= 'A' && url_out[i] <= 'Z')
			url_out[i] = (char)(url_out[i] + ('a' - 'A'));
	for (size_t i = 0; i < host_len; ++i) {
		char c = auth[i];
		host_out[i] = (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
	}
	host_out[host_len] = '\0';
	return true;
}

// --- Minimal QR code decoder (versions 1..10, ECC L/M/Q/H) ---

// ECC blocks & ECC codewords per block: indexed [version 1..10][ecc_index: 0=M, 1=L, 2=H, 3=Q]
// Note: QR format bits encode level as: 00=M, 01=L, 10=H, 11=Q.
static const uint8_t qr_ecc_cw[11][4] = {
	{0,0,0,0},
	{10,  7, 17, 13}, {16, 10, 28, 22}, {26, 15, 22, 18}, {18, 20, 16, 26}, {24, 26, 22, 18},
	{16, 18, 28, 24}, {18, 20, 26, 18}, {22, 24, 26, 22}, {22, 30, 24, 20}, {26, 18, 28, 24},
};
static const uint8_t qr_blocks[11][4] = {
	{0,0,0,0},
	{1, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 2, 2}, {2, 1, 4, 2}, {2, 1, 4, 4},
	{4, 2, 4, 4}, {4, 2, 5, 6}, {4, 2, 6, 6}, {5, 2, 8, 8}, {5, 4, 8, 8},
};

static int raw_modules(int v)
{
	int r = (16 * v + 128) * v + 64;
	if (v >= 2) {
		int n = v / 7 + 2;
		r -= (25 * n - 10) * n - 55;
		if (v >= 7)
			r -= 36;
	}
	return r;
}

// GF(256) arithmetic with primitive polynomial 0x11d.
static uint8_t gf_exp[512], gf_log[256];
static bool gf_ready;

static void gf_init(void)
{
	if (gf_ready) return;
	unsigned x = 1;
	for (unsigned i = 0; i < 255; ++i) {
		gf_exp[i] = (uint8_t)x;
		gf_log[x] = (uint8_t)i;
		x <<= 1;
		if (x & 0x100u)
			x ^= 0x11du;
	}
	for (unsigned i = 255; i < 512; ++i)
		gf_exp[i] = gf_exp[i - 255];
	gf_log[0] = 0;
	gf_ready = true;
}

static uint8_t gf_mul(uint8_t a, uint8_t b)
{
	return (a && b) ? gf_exp[(unsigned)gf_log[a] + gf_log[b]] : 0;
}

static uint8_t gf_inv(uint8_t a)
{
	return a ? gf_exp[255 - gf_log[a]] : 0;
}

// Reed-Solomon correction (Berlekamp-Massey + Chien + Forney) in place.
static bool rs_correct(uint8_t *cw, int n, int ecc)
{
	gf_init();
	uint8_t syn[32];
	bool has_err = false;
	for (int i = 0; i < ecc; ++i) {
		uint8_t s = 0;
		uint8_t root = gf_exp[i];
		for (int j = 0; j < n; ++j)
			s = (uint8_t)(gf_mul(s, root) ^ cw[j]);
		syn[i] = s;
		if (s) has_err = true;
	}
	if (!has_err)
		return true;

	uint8_t C[33] = {1}, B[33] = {1};
	int L = 0, m = 1;
	uint8_t b = 1;
	for (int k = 0; k < ecc; ++k) {
		uint8_t d = syn[k];
		for (int i = 1; i <= L; ++i)
			d ^= gf_mul(C[i], syn[k - i]);
		if (d == 0) {
			++m;
		} else {
			uint8_t T[33];
			memcpy(T, C, sizeof(T));
			uint8_t coef = gf_mul(d, gf_inv(b));
			for (int i = 0; i + m <= ecc; ++i)
				C[i + m] ^= gf_mul(coef, B[i]);
			if (2 * L <= k) {
				L = k + 1 - L;
				memcpy(B, T, sizeof(B));
				b = d;
				m = 1;
			} else {
				++m;
			}
		}
	}
	if (L > ecc / 2)
		return false;

	// Chien search: find error positions.
	int pos[16];
	int found = 0;
	for (int i = 0; i < n; ++i) {
		uint8_t x = gf_exp[(255 - (n - 1 - i)) % 255];
		uint8_t sum = C[0];
		uint8_t xp = x;
		for (int j = 1; j <= L; ++j) {
			sum ^= gf_mul(C[j], xp);
			xp = gf_mul(xp, x);
		}
		if (sum == 0) {
			if (found >= 16) return false;
			pos[found++] = i;
		}
	}
	if (found != L)
		return false;

	// Error evaluator polynomial Omega = S * C mod x^ecc.
	uint8_t omega[32] = {0};
	for (int i = 0; i < ecc; ++i)
		for (int j = 0; j <= L && j <= i; ++j)
			omega[i] ^= gf_mul(syn[i - j], C[j]);

	// Forney algorithm (FCR = 0 for QR codes: e_p = X_p * Omega(X_p^-1) / C'(X_p^-1)).
	for (int k = 0; k < L; ++k) {
		int p = pos[k];
		uint8_t xi = gf_exp[(n - 1 - p) % 255];
		uint8_t xi_inv = gf_exp[(255 - (n - 1 - p)) % 255];
		uint8_t num = 0, den = 0;
		uint8_t xp = 1;
		for (int i = 0; i < ecc; ++i) {
			num ^= gf_mul(omega[i], xp);
			xp = gf_mul(xp, xi_inv);
		}
		xp = 1;
		for (int i = 1; i <= L; i += 2) {
			den ^= gf_mul(C[i], xp);
			xp = gf_mul(xp, gf_mul(xi_inv, xi_inv));
		}
		if (!den)
			return false;
		cw[p] ^= gf_mul(gf_mul(xi, num), gf_inv(den));
	}

	// Verify syndromes are all zero.
	for (int i = 0; i < ecc; ++i) {
		uint8_t s = 0, root = gf_exp[i];
		for (int j = 0; j < n; ++j)
			s = (uint8_t)(gf_mul(s, root) ^ cw[j]);
		if (s)
			return false;
	}
	return true;
}

static int popcount15(uint32_t x)
{
	int c = 0;
	for (; x; x &= x - 1u) ++c;
	return c;
}

static int decode_format_bits(uint32_t raw)
{
	raw ^= 0x5412u;
	int best = -1, best_d = 4;
	for (int fmt = 0; fmt < 32; ++fmt) {
		int rem = fmt;
		for (int i = 0; i < 10; ++i)
			rem = (rem << 1) ^ ((rem >> 9) * 0x537);
		uint32_t cand = (uint32_t)((fmt << 10) | rem);
		int d = popcount15(raw ^ cand);
		if (d < best_d) {
			best_d = d;
			best = fmt;
		}
	}
	return best;
}

static bool mask_bit(int mask, int x, int y)
{
	switch (mask) {
	case 0: return (x + y) % 2 == 0;
	case 1: return y % 2 == 0;
	case 2: return x % 3 == 0;
	case 3: return (x + y) % 3 == 0;
	case 4: return (x / 3 + y / 2) % 2 == 0;
	case 5: return x * y % 2 + x * y % 3 == 0;
	case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
	default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
	}
}

static void mark_function(uint8_t *isf, int v, int s)
{
	memset(isf, 0, (size_t)(s * s));
	for (int i = 0; i < s; ++i) {
		isf[6 * s + i] = 1;
		isf[i * s + 6] = 1;
	}
	int fx[3] = {3, s - 4, 3}, fy[3] = {3, 3, s - 4};
	for (int f = 0; f < 3; ++f)
		for (int dy = -4; dy <= 4; ++dy)
			for (int dx = -4; dx <= 4; ++dx) {
				int x = fx[f] + dx, y = fy[f] + dy;
				if (x >= 0 && x < s && y >= 0 && y < s)
					isf[y * s + x] = 1;
			}
	if (v >= 2) {
		int n = v / 7 + 2, pos[7];
		int step = (v * 8 + n * 3 + 5) / (n * 4 - 4) * 2;
		pos[0] = 6;
		for (int i = n - 1, p = s - 7; i >= 1; --i, p -= step)
			pos[i] = p;
		for (int i = 0; i < n; ++i)
			for (int j = 0; j < n; ++j) {
				if ((i == 0 && j == 0) || (i == 0 && j == n - 1) || (i == n - 1 && j == 0))
					continue;
				for (int dy = -2; dy <= 2; ++dy)
					for (int dx = -2; dx <= 2; ++dx)
						isf[(pos[i] + dy) * s + (pos[j] + dx)] = 1;
			}
	}
	for (int i = 0; i <= 8; ++i) {
		isf[8 * s + i] = 1;
		isf[i * s + 8] = 1;
	}
	for (int i = 0; i < 8; ++i) {
		isf[8 * s + (s - 1 - i)] = 1;
		isf[(s - 1 - i) * s + 8] = 1;
	}
	if (v >= 7) {
		for (int i = 0; i < 18; ++i) {
			int a = s - 11 + i % 3, b = i / 3;
			isf[b * s + a] = 1;
			isf[a * s + b] = 1;
		}
	}
}

typedef struct {
	const uint8_t *data;
	int bit_len;
	int pos;
} bit_reader;

static int br_read(bit_reader *br, int n)
{
	if (br->pos + n > br->bit_len)
		return -1;
	int v = 0;
	for (int i = 0; i < n; ++i) {
		int b = (br->data[br->pos >> 3] >> (7 - (br->pos & 7))) & 1;
		v = (v << 1) | b;
		++br->pos;
	}
	return v;
}

static bool decode_grid(const uint8_t *m, int v, char out[FW_QR_MAX_TEXT])
{
	int s = v * 4 + 17;
	uint32_t fmt1 = 0, fmt2 = 0;
	for (int i = 0; i <= 5; ++i) fmt1 |= (uint32_t)m[i * s + 8] << i;
	fmt1 |= (uint32_t)m[7 * s + 8] << 6;
	fmt1 |= (uint32_t)m[8 * s + 8] << 7;
	fmt1 |= (uint32_t)m[8 * s + 7] << 8;
	for (int i = 9; i < 15; ++i) fmt1 |= (uint32_t)m[8 * s + (14 - i)] << i;

	for (int i = 0; i < 8; ++i) fmt2 |= (uint32_t)m[8 * s + (s - 1 - i)] << i;
	for (int i = 8; i < 15; ++i) fmt2 |= (uint32_t)m[(s - 15 + i) * s + 8] << i;

	int fmt = decode_format_bits(fmt1);
	if (fmt < 0)
		fmt = decode_format_bits(fmt2);
	if (fmt < 0)
		return false;

	int ecc_lvl = (fmt >> 3) & 3;
	int mask = fmt & 7;

	uint8_t isf[57 * 57];
	mark_function(isf, v, s);

	int raw_cw = raw_modules(v) / 8;
	if (raw_cw <= 0 || raw_cw > 346)
		return false;
	uint8_t all[350];
	memset(all, 0, sizeof(all));

	int bit = 0;
	for (int right = s - 1; right >= 1; right -= 2) {
		if (right == 6)
			right = 5;
		for (int vert = 0; vert < s; ++vert) {
			for (int j = 0; j < 2; ++j) {
				int x = right - j;
				int up = ((right + 1) & 2) == 0;
				int y = up ? s - 1 - vert : vert;
				if (!isf[y * s + x] && bit < raw_cw * 8) {
					uint8_t val = m[y * s + x] ^ (mask_bit(mask, x, y) ? 1u : 0u);
					if (val)
						all[bit >> 3] |= (uint8_t)(1u << (7 - (bit & 7)));
					++bit;
				}
			}
		}
	}

	int nb = qr_blocks[v][ecc_lvl];
	int ecl = qr_ecc_cw[v][ecc_lvl];
	int nshort = nb - (raw_cw % nb);
	int short_len = raw_cw / nb;

	uint8_t blocks[8][160];
	int idx = 0;
	for (int i = 0; i < short_len + 1; ++i) {
		for (int j = 0; j < nb; ++j) {
			if (i != short_len - ecl || j >= nshort) {
				int bi = (i < short_len - ecl) ? i :
				         (j < nshort ? i - 1 : i);
				if (idx < raw_cw && bi < 160)
					blocks[j][bi] = all[idx++];
			}
		}
	}

	uint8_t payload[300];
	int plen = 0;
	for (int j = 0; j < nb; ++j) {
		int blen = short_len + (j < nshort ? 0 : 1);
		int dlen = blen - ecl;
		if (blen > 160 || dlen <= 0 || !rs_correct(blocks[j], blen, ecl))
			return false;
		if (plen + dlen > (int)sizeof(payload))
			return false;
		memcpy(payload + plen, blocks[j], (size_t)dlen);
		plen += dlen;
	}

	bit_reader br = { payload, plen * 8, 0 };
	size_t out_n = 0;
	static const char alnum[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";
	while (br.pos + 4 <= br.bit_len) {
		int mode = br_read(&br, 4);
		if (mode <= 0)
			break;
		if (mode == 4) { // Byte mode
			int count = br_read(&br, v < 10 ? 8 : 16);
			if (count < 0 || out_n + (size_t)count >= FW_QR_MAX_TEXT)
				return false;
			for (int i = 0; i < count; ++i) {
				int ch = br_read(&br, 8);
				if (ch < 0) return false;
				out[out_n++] = (char)ch;
			}
		} else if (mode == 2) { // Alphanumeric
			int count = br_read(&br, v < 10 ? 9 : 11);
			if (count < 0 || out_n + (size_t)count >= FW_QR_MAX_TEXT)
				return false;
			while (count >= 2) {
				int val = br_read(&br, 11);
				if (val < 0 || val >= 45 * 45) return false;
				out[out_n++] = alnum[val / 45];
				out[out_n++] = alnum[val % 45];
				count -= 2;
			}
			if (count == 1) {
				int val = br_read(&br, 6);
				if (val < 0 || val >= 45) return false;
				out[out_n++] = alnum[val];
			}
		} else if (mode == 1) { // Numeric
			int count = br_read(&br, v < 10 ? 10 : 12);
			if (count < 0 || out_n + (size_t)count >= FW_QR_MAX_TEXT)
				return false;
			while (count >= 3) {
				int val = br_read(&br, 10);
				if (val < 0 || val >= 1000) return false;
				out[out_n++] = (char)('0' + val / 100);
				out[out_n++] = (char)('0' + (val / 10) % 10);
				out[out_n++] = (char)('0' + val % 10);
				count -= 3;
			}
			if (count == 2) {
				int val = br_read(&br, 7);
				if (val < 0 || val >= 100) return false;
				out[out_n++] = (char)('0' + val / 10);
				out[out_n++] = (char)('0' + val % 10);
			} else if (count == 1) {
				int val = br_read(&br, 4);
				if (val < 0 || val >= 10) return false;
				out[out_n++] = (char)('0' + val);
			}
		} else {
			return false;
		}
	}
	if (!out_n)
		return false;
	out[out_n] = '\0';
	return true;
}

typedef struct {
	int32_t x, y;   // Q8 coordinates
	int32_t mod;    // Q8 module size
	unsigned count;
} finder_pt;

static bool ratio_ok(const int r[5])
{
	int total = r[0] + r[1] + r[2] + r[3] + r[4];
	if (total < 7)
		return false;
	// Check 1:1:3:1:1 with generous tolerance (~50% per run).
	int m = total; // 7 * module
	int tol = (m * 5) / 10;
	int d0 = r[0] * 7 - m, d1 = r[1] * 7 - m, d2 = r[2] * 7 - 3 * m;
	int d3 = r[3] * 7 - m, d4 = r[4] * 7 - m;
	if (d0 < 0) d0 = -d0;
	if (d1 < 0) d1 = -d1;
	if (d2 < 0) d2 = -d2;
	if (d3 < 0) d3 = -d3;
	if (d4 < 0) d4 = -d4;
	return d0 <= tol && d1 <= tol && d2 <= 3 * tol / 2 && d3 <= tol && d4 <= tol;
}

static bool check_vertical(const uint8_t *bin, unsigned w, unsigned h, int cx, int cy, int mod_est, int32_t *vy_q8)
{
	int r[5] = {0};
	int y = cy;
	while (y >= 0 && bin[(size_t)y * w + (unsigned)cx]) { ++r[2]; --y; }
	if (y < 0) return false;
	while (y >= 0 && !bin[(size_t)y * w + (unsigned)cx]) { ++r[1]; --y; }
	if (y < 0) return false;
	while (y >= 0 && bin[(size_t)y * w + (unsigned)cx]) { ++r[0]; --y; }
	int top = y + 1;
	y = cy + 1;
	while (y < (int)h && bin[(size_t)y * w + (unsigned)cx]) { ++r[2]; ++y; }
	if (y >= (int)h) return false;
	while (y < (int)h && !bin[(size_t)y * w + (unsigned)cx]) { ++r[3]; ++y; }
	if (y >= (int)h) return false;
	while (y < (int)h && bin[(size_t)y * w + (unsigned)cx]) { ++r[4]; ++y; }
	if (!ratio_ok(r))
		return false;
	int total = r[0] + r[1] + r[2] + r[3] + r[4];
	if (mod_est > 0 && (total * 2 < mod_est * 7 || total > mod_est * 14))
		return false;
	*vy_q8 = (top * 2 + total) * 128; // Q8 center
	return true;
}

static bool sample_and_decode(const uint8_t *bin, unsigned w, unsigned h,
	const finder_pt *tl, const finder_pt *tr, const finder_pt *bl, char out[FW_QR_MAX_TEXT])
{
	int32_t mod = (tl->mod + tr->mod + bl->mod) / 3;
	if (mod < 256)
		return false;
	int64_t dx1 = tr->x - tl->x, dy1 = tr->y - tl->y;
	int64_t dx2 = bl->x - tl->x, dy2 = bl->y - tl->y;
	// Distance in Q8 pixels -> estimate dimension = dist / mod + 7.
	uint64_t d1sq = (uint64_t)(dx1 * dx1 + dy1 * dy1);
	uint64_t d2sq = (uint64_t)(dx2 * dx2 + dy2 * dy2);
	uint32_t d1 = 0, d2 = 0;
	// Integer sqrt for d1sq, d2sq.
	uint64_t x = d1sq, r = 0, b = UINT64_C(1) << 62;
	while (b > x) b >>= 2;
	while (b) { if (x >= r + b) { x -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
	d1 = (uint32_t)r;
	x = d2sq; r = 0; b = UINT64_C(1) << 62;
	while (b > x) b >>= 2;
	while (b) { if (x >= r + b) { x -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
	d2 = (uint32_t)r;

	int dim_est = (int)(((d1 + d2) / 2u + (unsigned)(mod / 2)) / (unsigned)mod) + 7;
	int v_est = (dim_est - 17 + 2) / 4;
	if (v_est < 1) v_est = 1;
	if (v_est > 10) v_est = 10;

	// Try v_est, then v_est-1 and v_est+1 in case of slight pitch rounding.
	int tries[3] = { v_est, v_est - 1, v_est + 1 };
	uint8_t grid[57 * 57];
	for (int t = 0; t < 3; ++t) {
		int v = tries[t];
		if (v < 1 || v > 10)
			continue;
		int s = v * 4 + 17;
		int span = s - 7; // module distance between finder centers
		for (int gy = 0; gy < s; ++gy) {
			for (int gx = 0; gx < s; ++gx) {
				// Map module (gx, gy) where TL=(3,3), TR=(s-4,3), BL=(3,s-4).
				int64_t px = tl->x + (dx1 * (gx - 3) + dx2 * (gy - 3)) / span;
				int64_t py = tl->y + (dy1 * (gx - 3) + dy2 * (gy - 3)) / span;
				int ix = (int)((px + 128) >> 8);
				int iy = (int)((py + 128) >> 8);
				if (ix < 0 || ix >= (int)w || iy < 0 || iy >= (int)h)
					grid[gy * s + gx] = 0;
				else
					grid[gy * s + gx] = bin[(size_t)iy * w + (unsigned)ix];
			}
		}
		if (decode_grid(grid, v, out))
			return true;
	}
	return false;
}

bool fw_qr_decode_rgb565(const uint16_t *frame, unsigned w, unsigned h,
	bb_fw_alloc_fn alloc, bb_fw_dealloc_fn dealloc,
	char out[FW_QR_MAX_TEXT])
{
	if (!frame || !alloc || !dealloc || !out || w < 21 || h < 21 || w > 640 || h > 480)
		return false;

	size_t n = (size_t)w * h;
	uint8_t *bin = alloc(n);
	if (!bin)
		return false;

	// Compute mean luminance for clean binarization.
	uint64_t sum = 0;
	for (size_t i = 0; i < n; ++i) {
		uint16_t p = frame[i];
		unsigned r = (p >> 11) & 31u, g = (p >> 5) & 63u, b = p & 31u;
		unsigned lum = (r * 77u * 8u + g * 150u * 4u + b * 29u * 8u) >> 8;
		bin[i] = (uint8_t)lum;
		sum += lum;
	}
	uint8_t thresh = (uint8_t)(sum / n);
	for (size_t i = 0; i < n; ++i)
		bin[i] = bin[i] < thresh ? 1u : 0u;

	finder_pt pts[24];
	unsigned npts = 0;
	unsigned row_step = h > 240 ? 2u : 1u;

	for (unsigned y = 0; y < h; y += row_step) {
		const uint8_t *row = bin + (size_t)y * w;
		int runs[5] = {0};
		int state = 0;
		for (unsigned x = 0; x <= w; ++x) {
			uint8_t dark = x < w ? row[x] : 0u;
			if ((state & 1) == 0 ? dark : !dark) {
				++runs[state];
			} else if (state < 4) {
				++state;
				runs[state] = 1;
			} else {
				if (ratio_ok(runs)) {
					int total = runs[0] + runs[1] + runs[2] + runs[3] + runs[4];
					int32_t cx_q8 = ((int32_t)x * 2 - total) * 128;
					int cx = cx_q8 >> 8;
					int mod = total / 7;
					int32_t cy_q8 = 0;
					if (cx >= 0 && cx < (int)w &&
					    check_vertical(bin, w, h, cx, (int)y, mod > 0 ? mod : 1, &cy_q8)) {
						int32_t mod_q8 = (total << 8) / 7;
						bool merged = false;
						for (unsigned i = 0; i < npts; ++i) {
							int32_t dx = pts[i].x - cx_q8;
							int32_t dy = pts[i].y - cy_q8;
							if (dx < 0) dx = -dx;
							if (dy < 0) dy = -dy;
							if (dx < mod_q8 * 3 && dy < mod_q8 * 3) {
								unsigned c = pts[i].count;
								pts[i].x = (int32_t)(((int64_t)pts[i].x * c + cx_q8) / (c + 1));
								pts[i].y = (int32_t)(((int64_t)pts[i].y * c + cy_q8) / (c + 1));
								pts[i].mod = (int32_t)(((int64_t)pts[i].mod * c + mod_q8) / (c + 1));
								++pts[i].count;
								merged = true;
								break;
							}
						}
						if (!merged && npts < 24)
							pts[npts++] = (finder_pt){ cx_q8, cy_q8, mod_q8, 1 };
					}
				}
				runs[0] = runs[2];
				runs[1] = runs[3];
				runs[2] = runs[4];
				runs[3] = 1;
				runs[4] = 0;
				state = 3;
			}
		}
	}

	bool ok = false;
	// Try triples of strong finder centers.
	for (unsigned a = 0; a < npts && !ok; ++a) {
		for (unsigned b = a + 1; b < npts && !ok; ++b) {
			for (unsigned c = b + 1; c < npts && !ok; ++c) {
				const finder_pt *tri[3] = { &pts[a], &pts[b], &pts[c] };
				// Longest edge is hypotenuse between TR and BL; opposite vertex is TL.
				int64_t d2[3];
				for (int k = 0; k < 3; ++k) {
					const finder_pt *p = tri[(k + 1) % 3], *q = tri[(k + 2) % 3];
					int64_t dx = p->x - q->x, dy = p->y - q->y;
					d2[k] = dx * dx + dy * dy;
				}
				int tl_i = (d2[0] >= d2[1] && d2[0] >= d2[2]) ? 0 :
				           (d2[1] >= d2[2] ? 1 : 2);
				const finder_pt *tl = tri[tl_i];
				const finder_pt *p1 = tri[(tl_i + 1) % 3];
				const finder_pt *p2 = tri[(tl_i + 2) % 3];
				// Cross product (p1-tl) x (p2-tl) > 0 => p1 is TR, p2 is BL (screen Y down).
				int64_t cross = (int64_t)(p1->x - tl->x) * (p2->y - tl->y) -
				                (int64_t)(p1->y - tl->y) * (p2->x - tl->x);
				const finder_pt *tr = cross > 0 ? p1 : p2;
				const finder_pt *bl = cross > 0 ? p2 : p1;
				ok = sample_and_decode(bin, w, h, tl, tr, bl, out);
			}
		}
	}

	dealloc(bin);
	return ok;
}
