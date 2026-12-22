#include "maxflow.h"
#include "residualgraph.h"
#include <algorithm>
#include <chrono>
#include <limits>
#include <queue>

namespace core {

const char* algorithmName(Algorithm a) {
    switch (a) {
    case Algorithm::FordFulkerson: return "Форда-Фалкерсона";
    case Algorithm::EdmondsKarp:   return "Эдмондса-Карпа";
    case Algorithm::Dinic:         return "Диница";
    }
    return "?";
}

namespace {

constexpr long long kInf = std::numeric_limits<long long>::max();

std::vector<int> restorePath(const ResidualGraph& g, const std::vector<int>& parentArc) {
    std::vector<int> path;
    int v = g.sink();
    while (v != g.source()) {
        int a = parentArc[v];
        path.push_back(a);
        v = g.arcs[a ^ 1].to;          // начало дуги = конец обратной
    }
    std::reverse(path.begin(), path.end());
    return path;
}

// Итеративный поиск увеличивающего пути в глубину (Форд-Фалкерсон)
bool findPathDfs(const ResidualGraph& g, std::vector<int>& path) {
    const int n = g.vertexCount();
    std::vector<int> parentArc(n, -1);
    std::vector<char> seen(n, 0);
    std::vector<size_t> it(n, 0);
    std::vector<int> stack{g.source()};
    seen[g.source()] = 1;
    while (!stack.empty()) {
        int v = stack.back();
        if (v == g.sink()) break;
        bool advanced = false;
        while (it[v] < g.adj[v].size()) {
            int a = g.adj[v][it[v]++];
            const Arc& e = g.arcs[a];
            if (e.cap > 0 && !seen[e.to]) {
                seen[e.to] = 1;
                parentArc[e.to] = a;
                stack.push_back(e.to);
                advanced = true;
                break;
            }
        }
        if (!advanced) stack.pop_back();
    }
    if (!seen[g.sink()]) return false;
    path = restorePath(g, parentArc);
    return true;
}

// Поиск кратчайшего увеличивающего пути в ширину (Эдмондс-Карп)
bool findPathBfs(const ResidualGraph& g, std::vector<int>& path) {
    const int n = g.vertexCount();
    std::vector<int> parentArc(n, -1);
    std::vector<char> seen(n, 0);
    std::queue<int> q;
    q.push(g.source());
    seen[g.source()] = 1;
    while (!q.empty() && !seen[g.sink()]) {
        int v = q.front(); q.pop();
        for (int a : g.adj[v]) {
            const Arc& e = g.arcs[a];
            if (e.cap > 0 && !seen[e.to]) {
                seen[e.to] = 1;
                parentArc[e.to] = a;
                q.push(e.to);
            }
        }
    }
    if (!seen[g.sink()]) return false;
    path = restorePath(g, parentArc);
    return true;
}

long long bottleneckOf(const ResidualGraph& g, const std::vector<int>& path) {
    long long b = kInf;
    for (int a : path) b = std::min(b, g.arcs[a].cap);
    return b;
}

void addStep(const ResidualGraph& g, const std::vector<int>& path,
             long long b, long long total, FlowResult& r) {
    AugmentStep st;
    st.bottleneck = b;
    st.totalAfter = total;
    for (int a : path) {
        st.pathEdgeIds.push_back(g.arcs[a].edgeId);
        st.reverse.push_back((a & 1) != 0);
    }
    r.steps.push_back(std::move(st));
}

// Построение уровневого графа и поиск блокирующего потока в алгоритме Диница
struct DinicSolver {
    ResidualGraph& g;
    std::vector<int> level;
    std::vector<size_t> it;

    explicit DinicSolver(ResidualGraph& graph) : g(graph) {}

    bool buildLevels() {
        level.assign(g.vertexCount(), -1);
        std::queue<int> q;
        level[g.source()] = 0;
        q.push(g.source());
        while (!q.empty()) {
            int v = q.front(); q.pop();
            for (int a : g.adj[v]) {
                const Arc& e = g.arcs[a];
                if (e.cap > 0 && level[e.to] < 0) {
                    level[e.to] = level[v] + 1;
                    q.push(e.to);
                }
            }
        }
        return level[g.sink()] >= 0;
    }

    // Проталкивает поток по одному пути; path заполняется в обратном порядке
    long long dfs(int v, long long pushed, std::vector<int>& path) {
        if (v == g.sink()) return pushed;
        for (size_t& i = it[v]; i < g.adj[v].size(); ++i) {
            int a = g.adj[v][i];
            const Arc& e = g.arcs[a];
            if (e.cap > 0 && level[e.to] == level[v] + 1) {
                long long got = dfs(e.to, std::min(pushed, e.cap), path);
                if (got > 0) {
                    g.push(a, got);
                    path.push_back(a);
                    return got;
                }
            }
        }
        return 0;
    }

    long long run(FlowResult& r) {
        long long total = 0;
        while (buildLevels()) {
            it.assign(g.vertexCount(), 0);
            for (;;) {
                std::vector<int> path;
                long long f = dfs(g.source(), kInf, path);
                if (f == 0) break;
                std::reverse(path.begin(), path.end());
                total += f;
                addStep(g, path, f, total, r);
            }
        }
        return total;
    }
};

} // namespace

FlowResult solveMaxFlow(const FlowNetwork& net, Algorithm alg) {
    FlowResult r;
    r.algorithm = alg;
    const std::string err = net.validate();
    if (!err.empty()) {
        r.error = err;
        return r;
    }

    const auto t0 = std::chrono::steady_clock::now();
    ResidualGraph g(net);
    long long total = 0;

    if (alg == Algorithm::Dinic) {
        DinicSolver d(g);
        total = d.run(r);
    } else {
        std::vector<int> path;
        for (;;) {
            bool found = (alg == Algorithm::FordFulkerson) ? findPathDfs(g, path)
                                                           : findPathBfs(g, path);
            if (!found) break;
            long long b = bottleneckOf(g, path);
            for (int a : path) g.push(a, b);
            total += b;
            addStep(g, path, b, total, r);
        }
    }
    r.maxFlow = total;

    // Потоки по рёбрам (отключённые – 0)
    for (const Edge& e : net.edges()) r.flowByEdge[e.id] = 0;
    for (int k = 0; k < g.pairCount(); ++k)
        r.flowByEdge[g.arcs[2 * k].edgeId] = g.arcs[2 * k + 1].cap;

    // Минимальный разрез: достижимые из истока по остаточной сети
    std::vector<char> reach(g.vertexCount(), 0);
    std::queue<int> q;
    reach[g.source()] = 1;
    q.push(g.source());
    while (!q.empty()) {
        int v = q.front(); q.pop();
        for (int a : g.adj[v]) {
            const Arc& e = g.arcs[a];
            if (e.cap > 0 && !reach[e.to]) { reach[e.to] = 1; q.push(e.to); }
        }
    }
    for (int v = 0; v < g.vertexCount(); ++v)
        if (reach[v]) r.sourceSideNodes.push_back(g.nodeIds[v]);
    for (int k = 0; k < g.pairCount(); ++k) {
        int u = g.arcs[2 * k + 1].to;   // начало ребра
        int v = g.arcs[2 * k].to;       // конец ребра
        if (reach[u] && !reach[v]) {
            r.cutEdgeIds.push_back(g.arcs[2 * k].edgeId);
            // исходная пропускная способность = сумма остатков пары
            r.minCutCapacity += g.arcs[2 * k].cap + g.arcs[2 * k + 1].cap;
        }
    }

    r.elapsedMs = std::chrono::duration<double, std::milli>(
                      std::chrono::steady_clock::now() - t0).count();

    // Теорема о максимальном потоке и минимальном разрезе – самопроверка
    if (r.minCutCapacity != r.maxFlow) {
        r.error = "Внутренняя ошибка: пропускная способность разреза не равна потоку";
        return r;
    }
    r.ok = true;
    return r;
}

} // namespace core