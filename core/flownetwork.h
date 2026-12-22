#pragma once
#include <algorithm>
#include <string>
#include <vector>

namespace core {

struct Edge {
    int id;
    int from;
    int to;
    long long capacity;
    bool disabled = false;   // для будущей имитации отказов
};

// Доменная модель сети (без Qt). ID стабильны и задаются снаружи
class FlowNetwork {
public:
    void addNode(int id) { nodes_.push_back(id); }
    void addEdge(int id, int from, int to, long long cap, bool disabled = false) {
        edges_.push_back({id, from, to, cap, disabled});
    }
    void setSource(int id) { source_ = id; }
    void setSink(int id) { sink_ = id; }

    const std::vector<int>& nodes() const { return nodes_; }
    const std::vector<Edge>& edges() const { return edges_; }
    int source() const { return source_; }
    int sink() const { return sink_; }

    bool hasNode(int id) const {
        return std::find(nodes_.begin(), nodes_.end(), id) != nodes_.end();
    }

    // Пустая строка = сеть корректна для расчёта
    std::string validate() const {
        if (!hasNode(source_)) return "Исток не задан";
        if (!hasNode(sink_)) return "Сток не задан";
        if (source_ == sink_) return "Исток и сток совпадают";
        for (const Edge& e : edges_) {
            if (!hasNode(e.from) || !hasNode(e.to))
                return "Ребро " + std::to_string(e.id) + " ссылается на несуществующий узел";
            if (e.capacity < 0)
                return "Ребро " + std::to_string(e.id) + ": отрицательная пропускная способность";
        }
        return {};
    }

private:
    std::vector<int> nodes_;
    std::vector<Edge> edges_;
    int source_ = -1;
    int sink_ = -1;
};

} // namespace core