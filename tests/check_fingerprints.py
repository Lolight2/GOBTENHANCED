"""Portable SHA-256, collision and relocation tests using synthetic inputs only."""
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
cases = []
for n in range(1,49):
    data = bytes((i*71+n*19) & 255 for i in range(4*n))
    digest = struct.unpack('>8I',hashlib.sha256(data).digest())
    cases.append('    {%d,{%s}},' % (n,','.join('0x%08xu'%x for x in digest)))
program = r'''
#include <assert.h>
#include "fingerprint.c"

static const struct { unsigned n, h[8]; } vectors[] = {
VECTORS
};
static uint32_t sample(void *ctx,uint32_t off) {
    (void)off;
    return *(const uint32_t *)ctx;
}

int main(void) {
    for (unsigned i=0;i<48;i++) {
        unsigned n=vectors[i].n;
        fingerprint p={0};
        p.count=(uint16_t)n;
        for(unsigned j=0;j<8;j++) p.digest[j]=vectors[i].h[j];
        uint32_t w[48]={0};
        for(unsigned j=0;j<4*n;j++)
            w[j/4]=(w[j/4]<<8) | ((j*71+n*19)&255);
        assert(matches(w,&p));
        w[n-1]^=1;
        assert(!matches(w,&p));
    }
    /* Force a matching byte hint but a wrong digest. */
    fingerprint p={0};
    uint32_t x=0, bad=0;
    p.count=1;
    p.off=32;
    while (hint(x,p.off)!=hints[0]) ++x;
    assert(!verify(&p,0,sample,&x,&bad) && bad==32);
    assert(!fp_fits(FP_PAIR,0));
    assert(!fp_fits((enum fp_group)99,~0u));
    /* For every high-half delta, both carry cases and either unchanged
       or relocated jumps must normalize exactly, including wraparound. */
    for(uint32_t h=0;h<65536;h++){
        uint32_t d=(h<<16)|0xfffcu, a=0x3c126543u, j=0x0ffeffffu;
        assert(fp_word_ok(a,a,d));
        assert(fp_word_ok(a,(a&0xffff0000u)|((a+h)&65535u),d));
        assert(fp_word_ok(a,(a&0xffff0000u)|((a+h+1)&65535u),d));
        assert(fp_word_ok(j,0x0c000000u|((j+(d>>2))&0x3ffffffu),d));
        assert(!fp_word_ok(a,a^0x10000u,d));
    }
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/'check'
    subprocess.run(['cc','-std=c99','-Wall','-Wextra','-Werror','-O2','-DGOBT_HOST_TEST',
                    '-I'+str(root/'include'),'-I'+str(root/'src'),'-x','c','-','-o',exe],
                   text=True,input=program.replace('VECTORS','\n'.join(cases)),check=True)
    subprocess.run([exe],check=True)
print('PASS: 48 SHA-256 lengths, changed words, byte-hint collision, bounds and 65536 high halves')
