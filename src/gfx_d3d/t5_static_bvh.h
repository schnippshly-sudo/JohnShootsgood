#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <vector>

// An immutable index of native world-space bounds. Geometry and transforms
// remain in the retained clipmap. Query results retain native instance order.
class T5StaticBvh
{
public:
    struct Bounds
    {
        std::array<float, 3> lo{}, hi{};
    };

    bool Build(const std::vector<Bounds> &bounds)
    {
        nodes.clear(); order.clear(); boxes.clear(); ready=false;
        for(const auto &b:bounds)
            for(unsigned j=0;j<3;++j)
                if(!std::isfinite(b.lo[j]) || !std::isfinite(b.hi[j]) || b.lo[j]>b.hi[j])
                    return false;
        boxes=bounds;
        order.resize(boxes.size());
        std::iota(order.begin(),order.end(),0u);
        if(!order.empty()) BuildNode(0,unsigned(order.size()));
        ready=true;
        return true;
    }

    bool Ready() const { return ready; }
    size_t Bytes() const
    {
        return boxes.capacity()*sizeof(Bounds)+order.capacity()*sizeof(unsigned)+nodes.capacity()*sizeof(Node);
    }
    void Query(const Bounds &query,std::vector<unsigned> &result,unsigned *visited=nullptr) const
    {
        result.clear();
        if(!ready) return;
        if(nodes.empty()) return;
        // Median splitting bounds the depth by the number of bits in an index.
        std::array<unsigned,64> stack{};
        unsigned count=0; stack[count++]=0;
        while(count)
        {
            const auto &n=nodes[stack[--count]];
            if(visited) ++*visited;
            if(!Overlaps(n.bounds,query)) continue;
            if(n.count)
            {
                for(unsigned i=n.first;i<n.first+n.count;++i)
                    if(Overlaps(boxes[order[i]],query)) result.push_back(order[i]);
            }
            else
            {
                stack[count++]=n.left; stack[count++]=n.right;
            }
        }
        std::sort(result.begin(),result.end());
    }
private:
    struct Node
    {
        Bounds bounds;
        unsigned first=0,count=0,left=0,right=0;
    };
    static bool Overlaps(const Bounds &a,const Bounds &b)
    {
        for(unsigned j=0;j<3;++j)
            if(a.hi[j]<b.lo[j] || a.lo[j]>b.hi[j]) return false;
        return true;
    }
    unsigned BuildNode(unsigned first,unsigned end)
    {
        Node n; n.bounds=boxes[order[first]];
        for(unsigned i=first+1;i<end;++i)
            for(unsigned j=0;j<3;++j)
            {
                n.bounds.lo[j]=std::min(n.bounds.lo[j],boxes[order[i]].lo[j]);
                n.bounds.hi[j]=std::max(n.bounds.hi[j],boxes[order[i]].hi[j]);
            }
        const unsigned index=unsigned(nodes.size()); nodes.push_back(n);
        if(end-first<=8) { nodes[index].first=first; nodes[index].count=end-first; return index; }
        unsigned axis=0;
        for(unsigned j=1;j<3;++j)
            if(double(n.bounds.hi[j])-n.bounds.lo[j]>double(n.bounds.hi[axis])-n.bounds.lo[axis]) axis=j;
        const unsigned mid=first+(end-first)/2;
        auto center=[&](unsigned i) { return double(boxes[i].lo[axis])+boxes[i].hi[axis]; };
        std::nth_element(order.begin()+first,order.begin()+mid,order.begin()+end,
            [&](unsigned a,unsigned b) { const double x=center(a),y=center(b); return x==y?a<b:x<y; });
        const unsigned left=BuildNode(first,mid),right=BuildNode(mid,end);
        nodes[index].left=left; nodes[index].right=right;
        return index;
    }
    bool ready=false;
    std::vector<Bounds> boxes;
    std::vector<unsigned> order;
    std::vector<Node> nodes;
};
