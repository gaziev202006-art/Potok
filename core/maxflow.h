#pragma once
#include "flownetwork.h"
#include <string>
#include <unordered_map>
#include <vector>

namespace core {

enum class Algorithm { FordFulkerson = 0, EdmondsKarp = 1, Dinic = 2 };

const char* algorithmName(Algorithm a);

// Один шаг: найден увеличивающий путь (основа пошагового режима)
struct AugmentStep {
    std::vector<int> pathEdgeIds;   // рёбра пути по порядку
    std::vector<bool> reverse;      // true – ребро пройдено против направления
    long long bottleneck = 0;
    long long totalAfter = 0;
};

struct FlowResult {
    bool ok = false;
    std::string error;
    Algorithm algorithm = Algorithm::EdmondsKarp;
    long long maxFlow = 0;
    long long minCutCapacity = 0;
    std::unordered_map<int, long long> flowByEdge;
    std::vector<int> cutEdgeIds;
    std::vector<int> sourceSideNodes;
    std::vector<AugmentStep> steps;
    double elapsedMs = 0;
};

// Расчёт максимального потока и минимального разреза
FlowResult solveMaxFlow(const FlowNetwork& net, Algorithm alg);

} // namespace core