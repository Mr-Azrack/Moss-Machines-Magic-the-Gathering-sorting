#include "../Main/motion_profile.h"
#include <cassert>
#include <iostream>
#include <vector>
#include <algorithm>
#include <random>

void testXY(uint32_t x, uint32_t y) {
    CoordinatedXY out(x,y,false), back(x,y,true);
    assert(out.ticks == std::max(x,y));
    std::vector<uint8_t> pulses;
    uint32_t sx=0, sy=0;
    for(uint32_t i=0;i<out.ticks;i++) {
        auto m=out.next();
        assert(m>0 && m<=3);
        pulses.push_back(m);
        sx+=(m&1)!=0; sy+=(m&2)!=0;
        assert(sx==uint64_t(i+1)*x/out.ticks);
        assert(sy==uint64_t(i+1)*y/out.ticks);
    }
    assert(sx==x && sy==y);
    for(auto it=pulses.rbegin();it!=pulses.rend();++it) assert(back.next()==*it);
    if(!out.ticks) assert(out.next()==0 && back.next()==0);
}
void testRamp(uint16_t start,uint16_t cruise,uint32_t rampSteps,uint32_t n,uint32_t tail) {
    MotionRamp r; r.configure(start,cruise,rampSteps);
    assert(r.delayAt(0,n,tail)==start);
    if(!n) return;
    assert(r.delayAt(n-1,n,tail)==start);
    uint32_t active=n>tail?n-tail:0;
    for(uint32_t i=0;i<n;i++) {
        uint16_t d=r.delayAt(i,n,tail);
        assert(d>=cruise && d<=start);
        if(i>=active) assert(d==start);
        else {
            assert(d==r.delayAt(active-1-i,n,tail));
            if(i && i<active/2) assert(d<=r.delayAt(i-1,n,tail));
        }
    }
    if(active>2*r.bandSteps*MotionRamp::BANDS) assert(r.delayAt(active/2,n,tail)==cruise);
}
int main(){
    uint32_t tested=0;
    for(uint32_t x=0;x<=100;x++)for(uint32_t y=0;y<=100;y++){testXY(x,y);tested++;}
    std::mt19937 rng(12);
    for(int i=0;i<500;i++){testXY(rng()%32768,rng()%32768);tested++;}
    testXY(1026,927); tested++;
    testXY(32767,1); tested++;
    for(uint32_t n: {0U,1U,2U,3U,32U,100U,192U,384U,1026U,6000U,28050U,70000U,155000U}){
        testRamp(1400,700,192,n,0);
        testRamp(150,75,6000,n,0);
        testRamp(150,75,6000,n,3000);
        testRamp(1400,600,288,n,0);
        testRamp(150,65,8800,n,0);
        testRamp(150,65,8800,n,4000);
        testRamp(150,65,8800,n,2000);
        testRamp(150,60,8800,n,0);
    }
    std::cout<<"PASS: "<<tested<<" XY vectors; exact reverse masks; 104 ramp profiles with bounds, symmetry and slow tail\n";
}
