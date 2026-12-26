/*
 * vgapatch.c - VGAFix-XP7-efi patch tool (v1.0 Beta)
 *
 * Builds the patched Standard VGA driver (vgapnp.sys) and vgastd.inf from the
 * target Windows' OWN files (XP x64, Vista x64, 7 x64), so no Microsoft file has
 * to be redistributed.
 *
 *   vgapatch sys <vgapnp.sys>  <patch file> <output>        [--log <file>]
 *   vgapatch inf <display.inf> <output>     nt5 | nt6       [--log <file>]
 *
 * sys: a build listed in the patch file gets its exact patch (Vista / 7: plus the
 *      prepared test signature). Any other 64-bit build is patched by searching
 *      for the VGA-status check; that result carries no signature.
 * inf: rule-based edits, so it works on any display.inf of these Windows versions:
 *      adds PCI\CC_0380, puts framebuf first, and either adds a source-disk entry
 *      (nt6, for DISM) or removes CopyFiles (nt5, so XP never copies the original
 *      driver back over the patched one).
 *
 * Exit code: 0 = done (sys: known build, exact patch, or already patched that way)
 *            1 = done (sys: patched by search - not signed)
 *            2 = not done (nothing written)
 *
 * Builds without a C library on Windows (kernel32 only), and with the normal
 * C library on Linux (-DVP_POSIX) so the same code can be tested there.
 */

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;
typedef unsigned long long u64;

#ifdef VP_POSIX
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#endif

/* ------------------------------------------------------------------ platform */

#ifdef VP_POSIX

static void *vp_alloc(u32 n) { return calloc(1, n ? n : 1); }
static void  vp_free(void *p) { free(p); }
static void  plat_stdout(const char *s, u32 n) { fwrite(s, 1, n, stdout); fflush(stdout); }
static int   plat_read(const char *path, u8 **buf, u32 *len)
{
    FILE *f = fopen(path, "rb"); long n; u8 *b;
    if (!f) return 0;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 64 * 1024 * 1024) { fclose(f); return 0; }
    b = (u8 *)vp_alloc((u32)n + 16);
    if (n && fread(b, 1, (size_t)n, f) != (size_t)n) { fclose(f); vp_free(b); return 0; }
    fclose(f); *buf = b; *len = (u32)n; return 1;
}
static int plat_write(const char *path, const u8 *buf, u32 len, int append)
{
    FILE *f = fopen(path, append ? "ab" : "wb");
    if (!f) return 0;
    if (len && fwrite(buf, 1, len, f) != len) { fclose(f); return 0; }
    return fclose(f) == 0;
}
#define vp_memcpy memcpy
#define vp_memset memset
#define vp_memcmp memcmp

#else /* Windows, no C library */

typedef void *HANDLE;
typedef unsigned long DWORD;
typedef int BOOL;
typedef unsigned long long size_t_;
#define WINAPI_IMPORT __declspec(dllimport)
WINAPI_IMPORT HANDLE CreateFileA(const char *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
WINAPI_IMPORT BOOL   ReadFile(HANDLE, void *, DWORD, DWORD *, void *);
WINAPI_IMPORT BOOL   WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
WINAPI_IMPORT DWORD  GetFileSize(HANDLE, DWORD *);
WINAPI_IMPORT BOOL   CloseHandle(HANDLE);
WINAPI_IMPORT HANDLE GetStdHandle(DWORD);
WINAPI_IMPORT const char *GetCommandLineA(void);
WINAPI_IMPORT void  *GetProcessHeap(void);
WINAPI_IMPORT void  *HeapAlloc(void *, DWORD, size_t_);
WINAPI_IMPORT BOOL   HeapFree(void *, DWORD, void *);
WINAPI_IMPORT void   ExitProcess(unsigned int);

#define GENERIC_READ      0x80000000UL
#define GENERIC_WRITE     0x40000000UL
#define FILE_APPEND_DATA  0x00000004UL
#define FILE_SHARE_ALL    7UL    /* read | write | delete: the source may be open elsewhere */
#define FILE_SHARE_READ   1UL
#define CREATE_ALWAYS     2UL
#define OPEN_EXISTING     3UL
#define OPEN_ALWAYS       4UL
#define INVALID_H         ((HANDLE)(long long)-1)

/* the compiler may turn loops into these calls: provide them (volatile = no re-recognition) */
void *memcpy(void *d, const void *s, size_t_ n)
{ volatile u8 *dd = (volatile u8 *)d; const volatile u8 *ss = (const volatile u8 *)s; while (n--) *dd++ = *ss++; return d; }
void *memset(void *d, int c, size_t_ n)
{ volatile u8 *dd = (volatile u8 *)d; while (n--) *dd++ = (u8)c; return d; }
int memcmp(const void *a, const void *b, size_t_ n)
{ const volatile u8 *x = (const volatile u8 *)a, *y = (const volatile u8 *)b;
  while (n--) { if (*x != *y) return *x < *y ? -1 : 1; x++; y++; } return 0; }
#define vp_memcpy memcpy
#define vp_memset memset
#define vp_memcmp memcmp

static void *vp_alloc(u32 n) { return HeapAlloc(GetProcessHeap(), 8 /*zero*/, (size_t_)(n ? n : 1)); }
static void  vp_free(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
static void  plat_stdout(const char *s, u32 n)
{ DWORD w; HANDLE h = GetStdHandle((DWORD)-11); if (h && h != INVALID_H) WriteFile(h, s, n, &w, 0); }
static int plat_read(const char *path, u8 **buf, u32 *len)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_ALL, 0, OPEN_EXISTING, 0, 0);
    DWORD n, got, total = 0; u8 *b;
    if (h == INVALID_H) return 0;
    n = GetFileSize(h, 0);
    if (n == 0xFFFFFFFFUL || n > 64UL * 1024 * 1024) { CloseHandle(h); return 0; }
    b = (u8 *)vp_alloc(n + 16);
    while (total < n) {
        if (!ReadFile(h, b + total, n - total, &got, 0) || got == 0) { CloseHandle(h); vp_free(b); return 0; }
        total += got;
    }
    CloseHandle(h); *buf = b; *len = n; return 1;
}
static int plat_write(const char *path, const u8 *buf, u32 len, int append)
{
    HANDLE h; DWORD put, total = 0;
    h = append ? CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ, 0, OPEN_ALWAYS, 0, 0)
               : CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (h == INVALID_H) return 0;
    while (total < len) {
        if (!WriteFile(h, buf + total, len - total, &put, 0) || put == 0) { CloseHandle(h); return 0; }
        total += put;
    }
    CloseHandle(h); return 1;
}
#endif

/* ------------------------------------------------------------------- helpers */

static u32 vp_strlen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }

static u8 *g_log; static u32 g_loglen, g_logcap;

static void out_raw(const char *s, u32 n)
{
    plat_stdout(s, n);
    if (g_logcap - g_loglen < n + 1) {
        u32 nc = g_logcap ? g_logcap * 2 : 4096; u8 *nb;
        while (nc - g_loglen < n + 1) nc *= 2;
        nb = (u8 *)vp_alloc(nc);
        if (g_log) { vp_memcpy(nb, g_log, g_loglen); vp_free(g_log); }
        g_log = nb; g_logcap = nc;
    }
    vp_memcpy(g_log + g_loglen, s, n); g_loglen += n;
}
static void out(const char *s) { out_raw(s, vp_strlen(s)); }
static void out_dec(u32 v)
{
    char t[12]; int i = 11; t[i] = 0;
    if (!v) t[--i] = '0';
    while (v) { t[--i] = (char)('0' + v % 10); v /= 10; }
    out(t + i);
}
static void out_hex(u32 v)
{
    char t[10]; int i = 9; t[i] = 0;
    if (!v) t[--i] = '0';
    while (v) { t[--i] = "0123456789ABCDEF"[v & 15]; v >>= 4; }
    out(t + i);
}
static void out_hexbytes(const u8 *p, u32 n)
{
    u32 i; char t[3]; t[2] = 0;
    for (i = 0; i < n; i++) { t[0] = "0123456789abcdef"[p[i] >> 4]; t[1] = "0123456789abcdef"[p[i] & 15]; out(t); }
}
#define IND "        "
static void say(const char *s) { out(IND); out(s); out("\n"); }

/* ---------------------------------------------------------------- SHA-256, CRC32 */

static const u32 K256[64] = {
 0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
 0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
 0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
 0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
 0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
 0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
 0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
 0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha256(const u8 *d, u32 n, u8 out32[32])
{
    u32 h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    u64 bits = (u64)n * 8; u32 total = ((n + 8) / 64 + 1) * 64, off, i;
    u8 *m = (u8 *)vp_alloc(total);
    vp_memcpy(m, d, n); m[n] = 0x80;
    for (i = 0; i < 8; i++) m[total - 1 - i] = (u8)(bits >> (8 * i));
    for (off = 0; off < total; off += 64) {
        u32 w[64], a, b, c, dd, e, f, g, hh, t1, t2;
        for (i = 0; i < 16; i++)
            w[i] = ((u32)m[off+4*i] << 24) | ((u32)m[off+4*i+1] << 16) | ((u32)m[off+4*i+2] << 8) | m[off+4*i+3];
        for (i = 16; i < 64; i++) {
            u32 s0 = ROR(w[i-15],7) ^ ROR(w[i-15],18) ^ (w[i-15] >> 3);
            u32 s1 = ROR(w[i-2],17) ^ ROR(w[i-2],19) ^ (w[i-2] >> 10);
            w[i] = w[i-16] + s0 + w[i-7] + s1;
        }
        a=h[0]; b=h[1]; c=h[2]; dd=h[3]; e=h[4]; f=h[5]; g=h[6]; hh=h[7];
        for (i = 0; i < 64; i++) {
            t1 = hh + (ROR(e,6) ^ ROR(e,11) ^ ROR(e,25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
            t2 = (ROR(a,2) ^ ROR(a,13) ^ ROR(a,22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh=g; g=f; f=e; e=dd+t1; dd=c; c=b; b=a; a=t1+t2;
        }
        h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=dd; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=hh;
    }
    for (i = 0; i < 8; i++) { out32[4*i]=(u8)(h[i]>>24); out32[4*i+1]=(u8)(h[i]>>16); out32[4*i+2]=(u8)(h[i]>>8); out32[4*i+3]=(u8)h[i]; }
    vp_free(m);
}

/* ------------------------------------------------------------- patch-file parse */

static int hexv(char c)
{ if (c >= '0' && c <= '9') return c - '0'; if (c >= 'a' && c <= 'f') return c - 'a' + 10; if (c >= 'A' && c <= 'F') return c - 'A' + 10; return -1; }

/* decodes hex text s[0..n) into out; returns byte count or -1 */
static int hexdecode(const char *s, u32 n, u8 *o)
{
    u32 i, k = 0;
    if (n & 1) return -1;
    for (i = 0; i < n; i += 2) { int a = hexv(s[i]), b = hexv(s[i+1]); if (a < 0 || b < 0) return -1; o[k++] = (u8)(a * 16 + b); }
    return (int)k;
}
static u32 parse_num(const char *s, u32 n, int base)
{
    u32 v = 0, i;
    for (i = 0; i < n; i++) { int d = hexv(s[i]); if (d < 0 || d >= base) break; v = v * (u32)base + (u32)d; }
    return v;
}

typedef struct { const char *p; u32 n; } Str;

/* next line of the patch file; returns 0 at the end. trailing CR removed. */
static int next_line(const u8 *buf, u32 len, u32 *pos, Str *ln)
{
    u32 s = *pos, e;
    if (s >= len) return 0;
    e = s; while (e < len && buf[e] != '\n') e++;
    *pos = e < len ? e + 1 : e;
    if (e > s && buf[e-1] == '\r') e--;
    ln->p = (const char *)buf + s; ln->n = e - s;
    return 1;
}
static int starts(Str l, const char *kw)
{
    u32 k = vp_strlen(kw), i;
    if (l.n < k) return 0;
    for (i = 0; i < k; i++) if (l.p[i] != kw[i]) return 0;
    return l.n == k || l.p[k] == ' ';
}
/* value text after "KEY " */
static Str after(Str l, const char *kw)
{
    Str r; u32 k = vp_strlen(kw);
    r.p = l.p + (l.n > k ? k + 1 : k); r.n = l.n > k ? l.n - k - 1 : 0; return r;
}
static Str token(Str *s)   /* splits off one space-separated token */
{
    Str t; u32 i = 0;
    while (i < s->n && s->p[i] == ' ') i++;
    t.p = s->p + i; t.n = 0;
    while (i + t.n < s->n && s->p[i + t.n] != ' ') t.n++;
    s->p += i + t.n; s->n -= i + t.n;
    return t;
}

/* ------------------------------------------------------------------ PE helpers */

static u32 rd32(const u8 *p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }
static void wr32(u8 *p, u32 v) { p[0]=(u8)v; p[1]=(u8)(v>>8); p[2]=(u8)(v>>16); p[3]=(u8)(v>>24); }

static u32 pe_checksum(const u8 *d, u32 n, u32 chkoff)
{
    u32 sum = 0, i;
    for (i = 0; i < n; i += 2) {
        u32 w;
        if (i == chkoff || i == chkoff + 2) continue;
        w = d[i] | (i + 1 < n ? ((u32)d[i+1] << 8) : 0);
        sum += w; sum = (sum & 0xFFFF) + (sum >> 16);
    }
    sum = (sum & 0xFFFF) + (sum >> 16);
    return sum + n;
}


/* ------------------------------------------------------------------- sys mode */

typedef struct { u32 off; u32 n; u8 old[16]; u8 neu[16]; } SetOp;
typedef struct {
    char name[96];
    u32 srcsize, dstsize;
    u8 srcsha[32], dstsha[32];
    int have_src, have_dst;
    SetOp ops[8]; u32 nops;
    u8 *app; u32 applen;
} Build;
#define MAXBUILD 8

static void copy_name(char *dst, Str v)
{
    u32 n = v.n < 95 ? v.n : 95;
    vp_memcpy(dst, v.p, n); dst[n] = 0;
}

static u32 parse_builds(const u8 *pf, u32 pflen, Build *B)
{
    Str ln; u32 pos = 0, nb = 0; Build *cur = 0;
    while (next_line(pf, pflen, &pos, &ln)) {
        if (ln.n == 0 || ln.p[0] == '#') continue;
        if (starts(ln, "BUILD")) {
            if (nb >= MAXBUILD) { cur = 0; continue; }
            cur = &B[nb++]; vp_memset(cur, 0, sizeof *cur);
            copy_name(cur->name, after(ln, "BUILD"));
            continue;
        }
        if (!cur) continue;
        if (starts(ln, "SRC-SIZE"))        { Str v = after(ln, "SRC-SIZE"); cur->srcsize = parse_num(v.p, v.n, 10); }
        else if (starts(ln, "DST-SIZE"))   { Str v = after(ln, "DST-SIZE"); cur->dstsize = parse_num(v.p, v.n, 10); }
        else if (starts(ln, "SRC-SHA256")) { Str v = after(ln, "SRC-SHA256"); cur->have_src = hexdecode(v.p, v.n, cur->srcsha) == 32; }
        else if (starts(ln, "DST-SHA256")) { Str v = after(ln, "DST-SHA256"); cur->have_dst = hexdecode(v.p, v.n, cur->dstsha) == 32; }
        else if (starts(ln, "SET") && cur->nops < 8) {
            Str r = after(ln, "SET"), a = token(&r), b = token(&r), c = token(&r);
            SetOp *o = &cur->ops[cur->nops];
            o->off = parse_num(a.p, a.n, 16); o->n = b.n / 2;
            if (o->n && o->n <= 16 && c.n == b.n &&
                hexdecode(b.p, b.n, o->old) == (int)o->n && hexdecode(c.p, c.n, o->neu) == (int)o->n) cur->nops++;
        }
        else if (starts(ln, "APPEND")) {
            Str v = after(ln, "APPEND"); int k;
            cur->app = (u8 *)vp_alloc(v.n / 2 + 1);
            k = hexdecode(v.p, v.n, cur->app); cur->applen = k < 0 ? 0 : (u32)k;
        }
    }
    return nb;
}

/* FF 15 <rel32>           call [VideoPortGetVgaStatus]
   83 7C 24 <30|40> 00     cmp dword [rsp+30h|40h], 0
   then, unpatched:  74 xx (je  -> give up)  -> 90 90  (Vista, 7)
                     75 xx (jne -> go on)    -> EB xx  (XP)
         patched:    90 90  or  EB xx                                   */
static int is_site(const u8 *d, u32 i)
{
    return d[i] == 0xFF && d[i+1] == 0x15 && d[i+6] == 0x83 && d[i+7] == 0x7C && d[i+8] == 0x24 &&
           (d[i+9] == 0x30 || d[i+9] == 0x40) && d[i+10] == 0x00;
}
static void find_sites(const u8 *d, u32 n, u32 *nun, u32 *atun, u32 *npat)
{
    u32 i;
    *nun = 0; *npat = 0; *atun = 0;
    for (i = 0; i + 13 <= n; i++) {
        if (!is_site(d, i)) continue;
        if (d[i+11] == 0x74 || d[i+11] == 0x75) { if (!*nun) *atun = i + 11; (*nun)++; }
        else if ((d[i+11] == 0x90 && d[i+12] == 0x90) || d[i+11] == 0xEB) (*npat)++;
    }
}

static int is_pe64(const u8 *d, u32 n, u32 *pe)
{
    if (n < 0x200 || d[0] != 'M' || d[1] != 'Z') return 0;
    *pe = rd32(d + 0x3C);
    if (*pe + 0x108 >= n || rd32(d + *pe) != 0x4550u) return 0;
    return d[*pe + 4] == 0x64 && d[*pe + 5] == 0x86 && d[*pe + 24] == 0x0B && d[*pe + 25] == 0x02;
}

static int do_sys(const u8 *src, u32 srclen, const u8 *pf, u32 pflen, u8 **outb, u32 *outlen)
{
    Build *B = (Build *)vp_alloc(sizeof(Build) * MAXBUILD);
    u32 nb = parse_builds(pf, pflen, B), i, k, pe = 0, nun, atun, npat;
    u8 h[32]; u8 *res;

    sha256(src, srclen, h);
    out(IND "vgapnp.sys: "); out_dec(srclen); out(" bytes, SHA-256 "); out_hexbytes(h, 6); out("...\n");

    for (i = 0; i < nb; i++) {                       /* already the patched file of a known build */
        if (B[i].have_dst && srclen == B[i].dstsize && vp_memcmp(h, B[i].dstsha, 32) == 0) {
            out(IND "build     : "); out(B[i].name); out("\n");
            say("result    : already patched - used as it is");
            res = (u8 *)vp_alloc(srclen); vp_memcpy(res, src, srclen);
            *outb = res; *outlen = srclen; return 0;
        }
    }
    for (i = 0; i < nb; i++) {                       /* a known build: exact patch */
        Build *b = &B[i]; u32 reslen; u8 rh[32]; int bad = 0;
        if (!b->have_src || srclen != b->srcsize || vp_memcmp(h, b->srcsha, 32) != 0) continue;
        out(IND "build     : "); out(b->name); out("\n");
        reslen = srclen + b->applen; res = (u8 *)vp_alloc(reslen);
        vp_memcpy(res, src, srclen);
        for (k = 0; k < b->nops; k++) {
            SetOp *o = &b->ops[k];
            if (o->off + o->n > srclen || vp_memcmp(res + o->off, o->old, o->n) != 0) bad = 1;
            else vp_memcpy(res + o->off, o->neu, o->n);
        }
        if (b->applen) vp_memcpy(res + srclen, b->app, b->applen);
        sha256(res, reslen, rh);
        if (!bad && b->have_dst && reslen == b->dstsize && vp_memcmp(rh, b->dstsha, 32) == 0) {
            say(b->applen ? "result    : exact patch, test-signed" : "result    : exact patch");
            *outb = res; *outlen = reslen; return 0;
        }
        vp_free(res);
        say("note      : the exact patch did not reproduce the prepared file - using the search instead");
        break;
    }

    /* any other build: search for the VGA-status check */
    if (!is_pe64(src, srclen, &pe)) { say("result    : not a 64-bit driver file - not patched"); return 2; }
    find_sites(src, srclen, &nun, &atun, &npat);
    if (nun == 0 && npat == 1) {
        say("build     : not in the patch list");
        say("result    : the VGA-status check is already patched in this file - used as it is (not signed)");
        res = (u8 *)vp_alloc(srclen); vp_memcpy(res, src, srclen);
        *outb = res; *outlen = srclen; return 1;
    }
    if (nun != 1) {
        say("build     : not in the patch list");
        if (nun == 0) say("result    : the VGA-status check was not found - not patched");
        else { out(IND "result    : "); out_dec(nun); out(" possible places found, not sure which - not patched\n"); }
        return 2;
    }
    {
        u32 reslen = srclen, opt = pe + 24, dir = opt + 112 + 8 * 4, sva, ssz;
        res = (u8 *)vp_alloc(srclen + 16); vp_memcpy(res, src, srclen);
        if (res[atun] == 0x74) { res[atun] = 0x90; res[atun + 1] = 0x90; }
        else res[atun] = 0xEB;
        sva = rd32(res + dir); ssz = rd32(res + dir + 4);
        if (ssz) {                                   /* an old signature is invalid now: remove it */
            if (sva + ssz == reslen && sva < reslen) reslen = sva;
            wr32(res + dir, 0); wr32(res + dir + 4, 0);
        }
        wr32(res + opt + 64, 0);
        wr32(res + opt + 64, pe_checksum(res, reslen, opt + 64));
        say("build     : not in the patch list");
        out(IND "result    : patched by search at file offset 0x"); out_hex(atun);
        out(src[atun] == 0x74 ? " (je -> nop nop), not signed\n" : " (jne -> jmp), not signed\n");
        *outb = res; *outlen = reslen; return 1;
    }
}

/* ------------------------------------------------------------------- inf mode */

typedef struct { u8 *b; u32 n, cap; } Buf;
static void buf_add(Buf *B, const u8 *p, u32 n)
{
    if (B->cap - B->n < n + 4) {
        u32 nc = B->cap ? B->cap * 2 : 8192; u8 *nb;
        while (nc - B->n < n + 4) nc *= 2;
        nb = (u8 *)vp_alloc(nc); if (B->b) { vp_memcpy(nb, B->b, B->n); vp_free(B->b); }
        B->b = nb; B->cap = nc;
    }
    vp_memcpy(B->b + B->n, p, n); B->n += n;
}
static void buf_line(Buf *B, const char *s) { buf_add(B, (const u8 *)s, vp_strlen(s)); buf_add(B, (const u8 *)"\r\n", 2); }

typedef struct { const u8 *p; u32 n; } Line;

static u8 lc(u8 c) { return (c >= 'A' && c <= 'Z') ? (u8)(c + 32) : c; }
static u32 skipws(Line l) { u32 i = 0; while (i < l.n && (l.p[i] == ' ' || l.p[i] == '\t')) i++; return i; }
static int is_comment(Line l) { u32 i = skipws(l); return i >= l.n || l.p[i] == ';'; }
/* case-insensitive search, returns index or -1 */
static int find_ci(Line l, const char *s)
{
    u32 k = vp_strlen(s), i, j;
    for (i = 0; i + k <= l.n; i++) {
        for (j = 0; j < k && lc(l.p[i + j]) == lc((u8)s[j]); j++) ;
        if (j == k) return (int)i;
    }
    return -1;
}
static int starts_ci(Line l, const char *s)
{
    u32 i = skipws(l), k = vp_strlen(s), j;
    if (l.n - i < k) return 0;
    for (j = 0; j < k; j++) if (lc(l.p[i + j]) != lc((u8)s[j])) return 0;
    return 1;
}
/* "[name]" header? compares name case-insensitively ("*" = any header) */
static int is_section(Line l, const char *name)
{
    u32 i = skipws(l), k, j;
    if (i >= l.n || l.p[i] != '[') return 0;
    if (name[0] == '*') return 1;
    k = vp_strlen(name);
    if (l.n - i - 1 < k + 1) return 0;
    for (j = 0; j < k; j++) if (lc(l.p[i + 1 + j]) != lc((u8)name[j])) return 0;
    return l.p[i + 1 + k] == ']';
}

static int do_inf(const u8 *src, u32 srclen, int nt5, u8 **outb, u32 *outlen)
{
    u8 *dec; u32 dn = 0, i, nl = 0, nonascii = 0;
    Line *L; Buf O = {0, 0, 0};
    int has_sdn = 0, has_0380 = 0, a0301 = -1, astd = -1, aver = -1, in_sec;
    int done_0380 = 0;

    dec = (u8 *)vp_alloc(srclen + 16);
    if (srclen >= 2 && ((src[0] == 0xFF && src[1] == 0xFE) || (src[0] == 0xFE && src[1] == 0xFF))) {
        int be = src[0] == 0xFE;
        for (i = 2; i + 1 < srclen; i += 2) {
            u32 c = be ? (((u32)src[i] << 8) | src[i+1]) : (src[i] | ((u32)src[i+1] << 8));
            if (c == '\r') continue;
            if (c > 127) { c = '?'; nonascii++; }
            dec[dn++] = (u8)c;
        }
    } else {
        i = (srclen >= 3 && src[0] == 0xEF && src[1] == 0xBB && src[2] == 0xBF) ? 3 : 0;
        for (; i < srclen; i++) if (src[i] != '\r') dec[dn++] = src[i];
    }
    for (i = 0; i < dn; i++) if (dec[i] == '\n') nl++;
    L = (Line *)vp_alloc((nl + 2) * (u32)sizeof(Line));
    { u32 s = 0, k = 0;
      for (i = 0; i < dn; i++) if (dec[i] == '\n') { L[k].p = dec + s; L[k].n = i - s; k++; s = i + 1; }
      if (s < dn) { L[k].p = dec + s; L[k].n = dn - s; k++; }
      nl = k; }
    out(IND "display.inf: "); out_dec(nl); out(" lines\n");
    if (nl < 5) { say("result    : this does not look like display.inf - not built"); return 2; }

    /* survey */
    for (i = 0; i < nl; i++) {
        if (is_comment(L[i])) continue;
        if (is_section(L[i], "SourceDisksNames")) has_sdn = 1;
        if (aver < 0 && is_section(L[i], "Version")) aver = (int)i;
        if (astd < 0 && starts_ci(L[i], "[Std.Mfg")) astd = (int)i;
        if (find_ci(L[i], "PCI\\CC_0380") >= 0) has_0380 = 1;
        if (a0301 < 0 && find_ci(L[i], "PCI\\CC_0301") >= 0 && find_ci(L[i], "vga") >= 0) a0301 = (int)i;
    }
    if (!has_0380 && a0301 < 0 && astd < 0) { say("result    : no Standard VGA model section found - not built"); return 2; }

    in_sec = 0;   /* 1 = [vga], 2 = [vga_SoftwareDeviceSettings] */
    for (i = 0; i < nl; i++) {
        Line l = L[i];
        if (!nt5 && !has_sdn && (int)i == aver) {
            buf_line(&O, ";;++ Added by VGAFix-XP7-efi");
            buf_line(&O, "[SourceDisksNames]");
            buf_line(&O, "3426=windows cd");
            buf_line(&O, "");
            buf_line(&O, "[SourceDisksFiles]");
            buf_line(&O, "vgapnp.sys = 3426");
            buf_line(&O, ";;--");
            buf_line(&O, "");
            say("added     : source-disk entry for vgapnp.sys (for DISM)");
        }
        if (!is_comment(l) && l.p[skipws(l)] == '[')
            in_sec = is_section(l, "vga") ? 1 : is_section(l, "vga_SoftwareDeviceSettings") ? 2 : 0;

        if (!nt5 && !is_comment(l) && starts_ci(l, "LayoutFile")) {
            buf_line(&O, ";; Commented by VGAFix-XP7-efi");
            buf_add(&O, (const u8 *)";; ", 3); buf_add(&O, l.p + skipws(l), l.n - skipws(l)); buf_add(&O, (const u8 *)"\r\n", 2);
            say("changed   : LayoutFile commented out");
            continue;
        }
        if (nt5 && in_sec == 1 && !is_comment(l) && starts_ci(l, "CopyFiles")) {
            buf_add(&O, (const u8 *)";", 1); buf_add(&O, l.p, l.n);
            buf_line(&O, "   ; VGAFix-XP7-efi: vgapnp.sys is already in place");
            say("changed   : CopyFiles removed from [vga] (XP keeps the patched vgapnp.sys)");
            continue;
        }
        if (in_sec == 2 && !is_comment(l) && find_ci(l, "InstalledDisplayDrivers") >= 0) {
            buf_line(&O, "HKR,, InstalledDisplayDrivers,     %REG_MULTI_SZ%, framebuf, vga");
            say("changed   : display drivers set to framebuf, vga");
            continue;
        }
        buf_add(&O, l.p, l.n); buf_add(&O, (const u8 *)"\r\n", 2);

        if (!has_0380 && !done_0380 && a0301 >= 0 && (int)i == a0301) {
            int at = find_ci(l, "PCI\\CC_0301");
            buf_add(&O, l.p, (u32)at + 9); buf_add(&O, (const u8 *)"80", 2);   /* "PCI\CC_03" + "80" */
            buf_add(&O, l.p + at + 11, l.n - (u32)at - 11); buf_add(&O, (const u8 *)"\r\n", 2);
            done_0380 = 1;
        }
        if (!has_0380 && !done_0380 && a0301 < 0 && (int)i == astd) {
            buf_line(&O, "%stdVga% = vga,PCI\\CC_0380");
            done_0380 = 1;
        }
    }
    if (has_0380) say("class 0380: already in the file");
    else say("added     : PCI\\CC_0380 -> Standard VGA");
    if (nonascii) { out(IND "note      : "); out_dec(nonascii); out(" non-ASCII character(s) written as '?'\n"); }
    vp_free(dec); vp_free(L);
    *outb = O.b; *outlen = O.n;
    return 0;
}

/* ----------------------------------------------------------------------- main */

static int run(int argc, char **argv)
{
    u8 *src = 0, *pf = 0, *res = 0; u32 srclen = 0, pflen = 0, reslen = 0;
    const char *logf = 0; int rc, i;

    if (argc < 5 || (argv[1][0] != 's' && argv[1][0] != 'i')) {
        out("VGAFix-XP7-efi patch tool\n"
            "  vgapatch sys <vgapnp.sys>  <patch file> <output> [--log <file>]\n"
            "  vgapatch inf <display.inf> <output> nt5|nt6      [--log <file>]\n");
        return 2;
    }
    for (i = 5; i + 1 < argc; i++) if (argv[i][0] == '-' && argv[i][1] == '-' && argv[i][2] == 'l') logf = argv[i + 1];
    if (!plat_read(argv[2], &src, &srclen)) { out(IND "ERROR: cannot read "); out(argv[2]); out("\n"); rc = 2; goto done; }

    if (argv[1][0] == 's') {
        if (!plat_read(argv[3], &pf, &pflen)) { out(IND "ERROR: cannot read the patch file "); out(argv[3]); out("\n"); rc = 2; goto done; }
        rc = do_sys(src, srclen, pf, pflen, &res, &reslen);
        if (rc < 2 && !plat_write(argv[4], res, reslen, 0)) { out(IND "ERROR: cannot write "); out(argv[4]); out("\n"); rc = 2; }
    } else {
        int nt5 = argv[4][0] == 'n' && argv[4][1] == 't' && argv[4][2] == '5';
        rc = do_inf(src, srclen, nt5, &res, &reslen);
        if (rc < 2 && !plat_write(argv[3], res, reslen, 0)) { out(IND "ERROR: cannot write "); out(argv[3]); out("\n"); rc = 2; }
    }
done:
    if (logf) plat_write(logf, g_log, g_loglen, 1);
    return rc;
}

#ifdef VP_POSIX
int main(int argc, char **argv) { return run(argc, argv); }
#else
void mainCRTStartup(void)
{
    /* split the command line into arguments (double quotes group, no escapes) */
    const char *cl = GetCommandLineA(); char *buf; char *argv[16]; int argc = 0; u32 n = vp_strlen(cl), i = 0, o = 0;
    buf = (char *)vp_alloc(n + 2);
    while (i < n && argc < 15) {
        while (i < n && cl[i] == ' ') i++;
        if (i >= n) break;
        argv[argc++] = buf + o;
        if (cl[i] == '"') { i++; while (i < n && cl[i] != '"') buf[o++] = cl[i++]; if (i < n) i++; }
        else while (i < n && cl[i] != ' ') buf[o++] = cl[i++];
        buf[o++] = 0;
    }
    argv[argc] = 0;
    ExitProcess((unsigned int)run(argc, argv));
}
#endif
