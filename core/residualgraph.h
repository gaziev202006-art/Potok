#pragma once
#include "flownetwork.h"
#include <unordered_map>
#include <vector>

namespace core {

struct Arc {
    int to;
    long long cap;   // остаточная пропускная способность
    int edgeId;      // ID ребра модели
};

// Остаточная сеть. Пара дуг ребра k: arcs[2k] (прямая), arcs[2k+1] (обратная);
// обратная дуга всегда arc ^ 1. Поток ребра = остаток обратной дуги
// Отключённые рёбра и петли пропускаются
class ResidualGraph {
public:
    explicit ResidualGraph(const FlowNetwork& net) {
        nodeIds.assign(net.nodes().begin(), net.nodes().end());
        for (int i = 0; i < static_cast<int>(nodeIds.size()); ++i) idx_[nodeIds[i]] = i;
        adj.assign(nodeIds.size(), {});
        s_ = idx_.at(net.source());
        t_ = idx_.at(net.sink());
        for (const Edge& e : net.edges()) {
            if (e.disabled || e.from == e.to) continue;
            int u = idx_.at(e.from), v = idx_.at(e.to);
            int a = static_cast<int>(arcs.size());
            arcs.push_back({v, e.capacity, e.id});
            arcs.push_back({u, 0, e.id});
            adj[u].push_back(a);
            adj[v].push_back(a + 1);
        }
    }

    int vertexCount() const { return static_cast<int>(nodeIds.size()); }
    int source() const { return s_; }
    int sink() const { return t_; }
    int pairCount() const { return static_cast<int>(arcs.size()) / 2; }

    void push(int arc, long long f) {
        arcs[arc].cap -= f;
        arcs[arc ^ 1].cap += f;
    }

    std::vector<Arc> arcs;
    std::vector<std::vector<int>> adj;   // adj[v] – индексы в arcs
    std::vector<int> nodeIds;            // плотный индекс -> ID узла

private:
    std::unordered_map<int, int> idx_;
    int s_ = 0, t_ = 0;
};

} // namespace core