#pragma once
// Анализ устойчивости сети к отказам рёбер и узлов. Без Qt
// Для каждого ребра и каждого узла (кроме истока и стока) считается максимальный поток
// сети без этого элемента. Результат отсортирован по убыванию снижения потока
#include <functional>
#include <string>
#include <vector>

#include "core/flownetwork.h"
#include "core/maxflow.h"

namespace core {

enum class FailureKind { Edge, Node };

struct FailureImpact {
    FailureKind kind = FailureKind::Edge;
    int id = 0;                  // id ребра или номер узла
    int from = 0, to = 0;        // концы (только для ребра)
    long long flowAfter = 0;     // максимальный поток после отказа
    long long drop = 0;          // снижение: baseFlow - flowAfter
    double dropPercent = 0;      // снижение в процентах от baseFlow
    bool recomputed = false;     // false: элемент не несёт потока, снижение заведомо 0 (пересчёт пропущен)
};

struct RobustnessResult {
    bool ok = false;
    bool cancelled = false;
    std::string error;
    Algorithm algorithm = Algorithm::Dinic;
    long long baseFlow = 0;
    std::vector<FailureImpact> items;   // по убыванию drop
    int recomputedCount = 0;            // сколько расчётов реально выполнено
    double elapsedMs = 0;
};

// progress(done, total) вызывается после каждого пересчёта; вернуть false – отменить анализ
using ProgressFn = std::function<bool(int done, int total)>;

RobustnessResult analyzeRobustness(const FlowNetwork& net,
                                   Algorithm alg = Algorithm::Dinic,
                                   const ProgressFn& progress = ProgressFn());

} // namespace core