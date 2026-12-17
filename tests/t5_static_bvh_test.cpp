#include "t5_static_bvh.h"
#include <cstdio>
#include <random>
#include <limits>

int main()
{
    std::mt19937 rng(150016);
    std::uniform_real_distribution<float> position(-4096,4096), extent(0,128);
    std::vector<T5StaticBvh::Bounds> boxes(4096);
    for(auto &b:boxes) for(unsigned j=0;j<3;++j)
    {
        b.lo[j]=position(rng); b.hi[j]=b.lo[j]+extent(rng);
    }
    T5StaticBvh bvh;
    if(!bvh.Build(boxes)) return 1;
    unsigned long long visits=0,results=0;
    std::vector<unsigned> actual,expected;
    for(unsigned n=0;n<100000;++n)
    {
        T5StaticBvh::Bounds q;
        for(unsigned j=0;j<3;++j)
        {
            q.lo[j]=position(rng); q.hi[j]=q.lo[j]+extent(rng);
        }
        if(n<boxes.size()) q=boxes[n]; // Inclusive boundary and identical boxes.
        unsigned nodes=0; bvh.Query(q,actual,&nodes); visits+=nodes;
        expected.clear();
        for(unsigned i=0;i<boxes.size();++i)
        {
            bool overlap=true;
            for(unsigned j=0;j<3;++j)
                if(boxes[i].hi[j]<q.lo[j] || boxes[i].lo[j]>q.hi[j]) overlap=false;
            if(overlap) expected.push_back(i);
        }
        if(actual!=expected) { std::printf("Mismatch at %u\n",n); return 2; }
        results+=actual.size();
    }
    boxes[0].lo[0]=std::numeric_limits<float>::quiet_NaN();
    if(bvh.Build(boxes) || bvh.Ready()) return 3;
    std::printf("PASS queries=100000 boxes=4096 nodes=%llu candidates=%llu invalid_bounds_fallback=pass\n",visits,results);
    return 0;
}
