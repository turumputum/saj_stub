#include <assert.h>
#include <stdio.h>
#include "probe.h"
int main(void)
{
    probe_t s={0};
    record_t r={0};
    assert(!request(&s,7000,&r));
    s.active=true;
    assert(!request(&s,4999,&r));
    for(unsigned n=0;n<8;n++){
        assert(request(&s,5000+n*2500,&r));
        assert(r.id==0xf4 && r.ext && !r.rtr && r.dlc==(n%2 ? 3 : 8));
        assert(r.data[0]==(n%4<2 ? 0x1c : 0x10) && r.data[1]==0 && r.data[2]==2);
        for(unsigned j=3;j<8;j++)assert(r.data[j]==0);
        assert(!request(&s,5001+n*2500,&r));
        ++s.fails;
    }
    assert(!request(&s,30000,&r));
    s=(probe_t){.active=true};
    assert(request(&s,5100,&r));
    record_t m={.ext=1,.id=0xf5,.dlc=8,.us=5200000};
    for(unsigned g=1;g<=84;g++) {
        m.data[0]=(uint8_t)g;
        observe(&s,&m);
        observe(&s,&m);
    }
    assert(s.f5==168 && s.groups==84 && s.cells==84 && !s.foreign);
    assert(!request(&s,7600,&r));
    assert(request(&s,7700,&r) && r.data[0]==0x1c && r.dlc==8);
    assert(!request(&s,180000,&r));
    m.ext=0;
    observe(&s,&m);
    assert(s.foreign && !request(&s,30000,&r));
    for(unsigned byte=0;byte<256;byte++) {
        s=(probe_t){.active=true};
        m.ext=1; m.data[0]=(uint8_t)byte;
        observe(&s,&m);
        assert(s.foreign==(byte<1 || byte>84));
    }
    puts("PASS TOP V9.8: probe allowlist, timing, silence, stop, all groups and 84 cells");
    return 0;
}
