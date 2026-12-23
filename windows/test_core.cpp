#include "core.h"
#include <cassert>
#include <iostream>

int main() {
    Settings s;
    assert(s.vk=='0' && s.level==0.089);
    assert(parse(L" f ",L"0.1",s) && s.vk=='F' && s.level==0.1);
    assert(parse(L"空格",L"0",s) && s.vk==32);
    assert(parse(L"Space",L"1",s) && s.vk==32);
    assert(!parse(L"F1",L"0.5",s));
    for (auto input : {L"",L"2",L"-1",L"0.9.9",L"NaN",L"abc"})
        assert(!parse(L"x",input,s));
    assert(s.vk==32 && s.level==1);
    int16_t data[]{-16384,16384};
    assert(rms(data,2)==0.5 && rms(nullptr,0)==0);
    Cycle c;
    c.start(1000);
    assert(!c.step(2999,1,0.5,1000));
    assert(c.step(3000,1,0.5,1000) && c.phase==Cycle::Listening);
    assert(!c.step(3001,0.5,0.5,1000));
    assert(c.step(3002,0.51,0.5,1000) && c.phase==Cycle::Cooldown);
    assert(!c.step(4001,1,0.5,1000));
    assert(c.step(4002,0,0.5,1000) && c.phase==Cycle::Listening);
    assert(!c.step(124001,0,0.5,1000));
    assert(c.step(124002,0,0.5,1000));
    std::cout<<"PASS: defaults, validation, RMS, trigger, cooldown, timeout\n";
}
