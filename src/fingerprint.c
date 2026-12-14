/* Firmware recognition for GOBTENHANCED. No allocation, shared scratch or firmware calls. */
#include "fingerprint.h"
#include <stddef.h>

typedef struct {
    uint32_t off;
    uint16_t count, first;
    uint32_t digest[8];
} fingerprint;
#include "fingerprints.inc"

#define GROUP(a) { a, sizeof(a) / sizeof((a)[0]) }
static const struct { const fingerprint *p; size_t n; } groups[] = {
    [FP_HID] = GROUP(fp_hid), [FP_AUDIO] = GROUP(fp_audio), [FP_RADIO] = GROUP(fp_radio),
    [FP_ROUTE] = GROUP(fp_route), [FP_PAIR] = GROUP(fp_pair), [FP_TABLE] = GROUP(fp_table),
    [FP_DIMP] = GROUP(fp_dimp), [FP_DBS] = GROUP(fp_dbs)
};

static uint32_t ror(uint32_t x, unsigned n) { return (x >> n) | (x << (32u-n)); }

/* SHA-256 specialized to a short sequence of whole, big-endian words.
 * Use a rolling schedule to keep the kernel stack bounded. */
static int matches(const uint32_t *words, const fingerprint *ref)
{
    static const uint32_t k[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u,
    };
    uint32_t h[8] = {0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
                     0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u};
    uint32_t n = ref->count, end = (n+18u) & ~15u, i, j;
    for (i=0; i<end; i+=16u) {
        uint32_t w[16], a=h[0], b=h[1], c=h[2], d=h[3], e=h[4], f=h[5], g=h[6], z=h[7];
        for (j=0; j<16u; ++j) {
            uint32_t t=i+j;
            w[j] = t<n ? words[t] : t==n ? 0x80000000u : t==end-1u ? n*32u : 0u;
        }
        for (j=0; j<64u; ++j) {
            uint32_t t=j&15u, s1, s0;
            if (j>=16u) {
                uint32_t x=w[(j+1u)&15u], y=w[(j+14u)&15u];
                w[t] += (ror(x,7)^ror(x,18)^(x>>3)) + w[(j+9u)&15u] +
                        (ror(y,17)^ror(y,19)^(y>>10));
            }
            s1=z+(ror(e,6)^ror(e,11)^ror(e,25))+((e&f)^(~e&g))+k[j]+w[t];
            s0=(ror(a,2)^ror(a,13)^ror(a,22))+((a&b)^(a&c)^(b&c));
            z=g; g=f; f=e; e=d+s1; d=c; c=b; b=a; a=s1+s0;
        }
        h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=z;
    }
    for (i=0; i<8u; ++i) if (h[i]!=ref->digest[i]) return 0;
    return 1;
}

/* RC4 accepted either an unchanged instruction or its MIPS relocation.
 * Reverse those options, including the optional signed-low carry on LUI. */
static unsigned candidates(uint32_t live, uint32_t delta, uint32_t v[3])
{
    unsigned n = 1;
    uint32_t op = live >> 26, base = live & 0xffff0000u;
    v[0] = live;
    if (!delta) return n;
    if (op==2u || op==3u) {
        if (!(delta & 3u))
            v[n++] = (live & 0xfc000000u) | ((live - (delta>>2)) & 0x03ffffffu);
    } else if (op==15u) {
        v[n++] = base | ((live - (delta>>16)) & 0xffffu);
        v[n++] = base | ((live - (delta>>16) - 1u) & 0xffffu);
    } else if (op==9u || op==32u || op==33u || op==35u || op==36u || op==37u ||
               op==40u || op==41u || op==43u) {
        v[n++] = base | ((live - delta) & 0xffffu);
    }
    return n;
}

#ifdef GOBT_HOST_TEST
int fp_word_ok(uint32_t orig, uint32_t live, uint32_t delta)
{
    uint32_t v[3];
    unsigned n=candidates(live,delta,v);
    while (n) if (v[--n]==orig) return 1;
    return 0;
}
#endif

static uint8_t hint(uint32_t word, uint32_t off)
{
    uint32_t x = word ^ (off * 0x9e3779b9u);
    x = (x ^ (x>>16)) * 0x7feb352du;
    x = (x ^ (x>>15)) * 0x846ca68bu;
    return (uint8_t)(x ^ (x>>16));
}

/* One byte per position filters impossible candidates and localizes errors.
 * Resolve ambiguous hints by full SHA-256, never by trusting the hint.
 * The cap bounds worst-case work on malformed modules. */
static int verify(const fingerprint *ref, uint32_t delta,
                  uint32_t (*read32)(void *, uint32_t), void *ctx, uint32_t *bad)
{
    enum { MAX_CHOICES = 6 };  /* worst case across the 4 MiB kernel, step 4 */
    struct choice { uint32_t at, n, word[3]; } choices[MAX_CHOICES];
    uint32_t words[FP_WORDS], i, trial, total=1, used=0;
    for (i=0; i<ref->count; ++i) {
        uint32_t off=ref->off+i*4u, v[3], j, found=0;
        uint32_t live=read32(ctx,off), n=candidates(live,delta,v);
        for (j=0; j<n; ++j) {
            if (j && v[j]==live) continue;
            if (hint(v[j],off)==hints[ref->first+i]) v[found++]=v[j];
        }
        if (!found || total*found > (1u << MAX_CHOICES)) { if (bad) *bad=off; return 0; }
        words[i]=v[0];
        if (found>1u) {
            struct choice *c=&choices[used++];
            c->at=i; c->n=found;
            for (j=0; j<found; ++j) c->word[j]=v[j];
            total*=found;
        }
    }
    for (trial=0; trial<total; ++trial) {
        uint32_t t=trial;
        for (i=0; i<used; ++i) {
            const struct choice *c=&choices[i];
            words[c->at]=c->word[t%c->n];
            t/=c->n;
        }
        if (matches(words,ref)) return 1;
    }
    if (bad) *bad=ref->off;
    return 0;
}

int fp_fits(enum fp_group group, uint32_t size)
{
    size_t i;
    if ((unsigned)group >= sizeof(groups)/sizeof(groups[0])) return 0;
    for (i=0; i<groups[group].n; ++i) {
        const fingerprint *p=&groups[group].p[i];
        if (p->off+4u*p->count>size) return 0;
    }
    return 1;
}

int fp_check(enum fp_group group, uint32_t size, uint32_t delta,
             uint32_t (*read32)(void *, uint32_t), void *ctx, uint32_t *bad)
{
    size_t i;
    if (!fp_fits(group,size)) return 0;
    for (i=0; i<groups[group].n; ++i)
        if (!verify(&groups[group].p[i],delta,read32,ctx,bad)) return 0;
    return 1;
}
