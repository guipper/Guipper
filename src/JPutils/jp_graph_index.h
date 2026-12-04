#pragma once
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace jp_graph_index {
// Match the old linear search's first match, including repeated node pointers.
// Rebuilt for each traversal: no object lifetime/invalidation state is retained.
template<typename Key, typename Node, typename GetKey>
std::unordered_map<Key, int> firstIndices(const std::vector<Node*>& nodes, GetKey key) {
    std::unordered_map<Key, int> result;
    result.reserve(nodes.size());
    for (int i = 0; i < static_cast<int>(nodes.size()); ++i)
        if (nodes[i]) result.emplace(key(nodes[i]), i);
    return result;
}

using Link = std::pair<int, int>; // destination box, inlet
using Connections = std::unordered_map<std::string, std::vector<Link>>;
// Store links in the exact old destination/inlet draw order. Iterate the real
// source boxes in reverse afterwards: duplicate names still draw every match,
// and the final arrow angle is set by the same last link as before.
template<typename InletCount, typename SourceName>
Connections connections(int count, InletCount inletCount, SourceName sourceName) {
    Connections result;
    for (int target = count - 1; target >= 0; --target)
        for (int inlet = inletCount(target) - 1; inlet >= 0; --inlet) {
            const std::optional<std::string> source = sourceName(target, inlet);
            if (source) result[*source].emplace_back(target, inlet);
        }
    return result;
}
} // namespace jp_graph_index
