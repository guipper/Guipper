#include "../src/JPutils/jp_graph_index.h"
#include <cassert>
#include <functional>
#include <random>
#include <tuple>
#include <iostream>

struct Node { std::string name; std::vector<std::optional<std::string>> inputs; int fbo = 0; };
using Draw = std::tuple<int,int,int>;

int main() {
    // Property comparison with the old source/destination/inlet nested loops:
    // duplicates, absent inputs, self-links and cyclic names keep their order.
    std::mt19937 rng(20261204);
    for (int count : {0,1,7,50,100}) for(int sample=0;sample<20;++sample) {
        std::vector<Node> nodes(count);
        for(auto& node:nodes) {
            node.name="box"+std::to_string(rng()%8);
            for(int i=0, n=int(rng()%6);i<n;++i)
                node.inputs.push_back(rng()%5==0 ? std::nullopt : std::optional<std::string>("box"+std::to_string(rng()%10)));
        }
        std::vector<Draw> oldDraw,newDraw;
        for(int source=count-1;source>=0;--source)
            for(int target=count-1;target>=0;--target)
                for(int inlet=int(nodes[target].inputs.size())-1;inlet>=0;--inlet)
                    if(nodes[target].inputs[inlet] && *nodes[target].inputs[inlet]==nodes[source].name)
                        oldDraw.emplace_back(source,target,inlet);
        auto indexed=jp_graph_index::connections(count,[&](int i){return int(nodes[i].inputs.size());},
            [&](int i,int j){return nodes[i].inputs[j];});
        for(int source=count-1;source>=0;--source) {
            auto links=indexed.find(nodes[source].name);
            if(links!=indexed.end())for(const auto& link:links->second)newDraw.emplace_back(source,link.first,link.second);
        }
        assert(oldDraw==newDraw);
    }
    Node a,b,c;
    std::vector<Node*> nodes{&a,nullptr,&b,&a,&c};
    auto first=jp_graph_index::firstIndices<int*>(nodes,[](Node* n){return &n->fbo;});
    assert(first.size()==3 && first.at(&a.fbo)==0 && first.at(&b.fbo)==2 && first.at(&c.fbo)==4);
    // Traversing with the map still terminates cycles and ignores inputs from
    // another graph, while marking exactly the same dependency closure.
    int external=0;
    std::vector<std::vector<int*>> inputs{{&b.fbo},{},{&c.fbo,&external},{},{&a.fbo}};
    auto closure=[&](bool indexed){
        std::vector<bool> marked(nodes.size());
        std::function<void(int)> mark=[&](int i){
            if(i<0 || i>=int(nodes.size()) || !nodes[i] || marked[i])return;
            marked[i]=true;
            for(auto* input:inputs[i]) {
                if(indexed) {auto it=first.find(input);if(it!=first.end())mark(it->second);}
                else for(int j=0;j<int(nodes.size());++j)if(nodes[j] && &nodes[j]->fbo==input){mark(j);break;}
            }
        };
        mark(0);return marked;
    };
    assert(closure(true)==closure(false));
    nodes.erase(nodes.begin()); // deletion/reorder rebuilds the first index
    first=jp_graph_index::firstIndices<int*>(nodes,[](Node* n){return &n->fbo;});
    assert(first.at(&a.fbo)==2 && first.at(&b.fbo)==1);
    std::cout << "graph_index_tests passed\n";
}
