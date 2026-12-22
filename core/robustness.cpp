#include "core/robustness.h"

#include <algorithm>
#include <chrono>
#include <unordered_map>

namespace core {
namespace {

// Копия сети без выключенных рёбер, а также без ребра skipEdge и узла skipNode (-1 – ничего не пропускать)
// Узел удаляется вместе со всеми своими рёбрами
FlowNetwork buildWithout(const FlowNetwork& net, int skipEdge, int skipNode)
{
    FlowNetwork r;
    for (int v : net.nodes())
        if (v != skipNode) r.addNode(v);
    for (const Edge& e : net.edges()) {
        if (e.disabled || e.id == skipEdge || e.from == skipNode || e.to == skipNode) continue;
        r.addEdge(e.id, e.from, e.to, e.capacity);
    }
    r.setSource(net.source());
    r.setSink(net.sink());
    return r;
}

} // namespace

RobustnessResult analyzeRobustness(const FlowNetwork& net, Algorithm alg, const ProgressFn& progress)
{
    const auto t0 = std::chrono::steady_clock::now();
    RobustnessResult out;
    out.algorithm = alg;

    const FlowNetwork base = buildWithout(net, -1, -1);
    const FlowResult br = solveMaxFlow(base, alg);
    if (!br.ok) { out.error = br.error; return out; }
    out.baseFlow = br.maxFlow;

    auto flowOf = [&](int edgeId) {
        auto it = br.flowByEdge.find(edgeId);
        return it == br.flowByEdge.end() ? 0LL : it->second;
    };

    // поток через узел = сумма потоков по входящим рёбрам
    std::unordered_map<int, long long> through;
    for (const Edge& e : base.edges()) through[e.to] += flowOf(e.id);

    std::vector<FailureImpact> items;
    for (const Edge& e : base.edges()) {
        FailureImpact it;
        it.kind = FailureKind::Edge;
        it.id = e.id; it.from = e.from; it.to = e.to;
        it.flowAfter = out.baseFlow;
        it.recomputed = flowOf(e.id) > 0;
        items.push_back(it);
    }
    for (int v : base.nodes()) {
        if (v == base.source() || v == base.sink()) continue;
        FailureImpact it;
        it.kind = FailureKind::Node;
        it.id = v;
        it.flowAfter = out.baseFlow;
        it.recomputed = through[v] > 0;
        items.push_back(it);
    }

    int total = 0;
    for (const FailureImpact& it : items) if (it.recomputed) ++total;

    int done = 0;
    for (FailureImpact& it : items) {
        if (!it.recomputed) continue;
        const FlowNetwork reduced = buildWithout(base,
            it.kind == FailureKind::Edge ? it.id : -1,
            it.kind == FailureKind::Node ? it.id : -1);
        const FlowResult r = solveMaxFlow(reduced, alg);
        if (!r.ok) { out.error = r.error; return out; }
        it.flowAfter = r.maxFlow;
        ++done;
        if (progress && !progress(done, total)) {
            out.cancelled = true;
            out.error = "Анализ отменён пользователем";
            return out;
        }
    }

    for (FailureImpact& it : items) {
        it.drop = out.baseFlow - it.flowAfter;
        it.dropPercent = out.baseFlow > 0 ? 100.0 * double(it.drop) / double(out.baseFlow) : 0.0;
    }
    std::sort(items.begin(), items.end(), [](const FailureImpact& a, const FailureImpact& b) {
        if (a.drop != b.drop) return a.drop > b.drop;
        if (a.kind != b.kind) return a.kind == FailureKind::Edge;   // при равенстве сначала рёбра
        return a.id < b.id;
    });

    out.items = std::move(items);
    out.recomputedCount = done;
    out.ok = true;
    out.elapsedMs = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - t0).count();
    return out;
}

} // namespace core