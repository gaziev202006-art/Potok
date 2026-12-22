#include "io/csvimport.h"
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "core/maxflow.h"
#include "core/robustness.h"
#include <algorithm>
#include <iostream>
#include <set>
#include <utility>
#include <initializer_list>

static int failed = 0;
#define CHECK(c) do { if (!(c)) { std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ \
    << "  " << #c << "\n"; ++failed; } } while (0)

// Эталон – сеть из ДЗ №5 (исток 1, сток 12, поток 87). Данные читаются из examples/hw5.csv:
// Номер ребра = его номер строки в файле (с 1)
namespace core {
struct ExampleEdge { int from; int to; long long cap; };

inline const std::vector<ExampleEdge>& hw5Edges() {
    static std::vector<ExampleEdge> v;
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        const std::string path = std::string(POTOK_EXAMPLES_DIR) + "/hw5.csv";
        std::ifstream f(path, std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        const io::CsvImportResult r = io::parseEdgeListCsv(ss.str());
        if (!r.ok) {
            std::cerr << "Не удалось прочитать " << path << ": " << r.error << "\n";
        } else {
            for (const io::CsvEdge& e : r.edges) v.push_back({e.from, e.to, e.capacity});
        }
    }
    return v;
}
} // namespace core

static core::FlowNetwork hw5Network() {
    core::FlowNetwork net;
    for (int i = 1; i <= 12; ++i) net.addNode(i);
    int id = 1;
    for (const auto& e : core::hw5Edges()) net.addEdge(id++, e.from, e.to, e.cap);
    net.setSource(1);
    net.setSink(12);
    return net;
}

static void testHomework() {
    CHECK(core::hw5Edges().size() == 25);   // иначе файл примера не найден или повреждён
    using core::Algorithm;
    const std::set<std::pair<int, int>> expectedCut = {
        {1, 4}, {1, 5}, {2, 12}, {3, 7}, {3, 8}, {6, 9}};
    for (Algorithm alg : {Algorithm::FordFulkerson, Algorithm::EdmondsKarp, Algorithm::Dinic}) {
        core::FlowNetwork net = hw5Network();
        core::FlowResult r = core::solveMaxFlow(net, alg);
        CHECK(r.ok);
        CHECK(r.maxFlow == 87);
        CHECK(r.minCutCapacity == 87);

        std::set<std::pair<int, int>> cut;
        for (int eid : r.cutEdgeIds) {
            const auto& e = core::hw5Edges()[eid - 1];
            cut.insert({e.from, e.to});
        }
        CHECK(cut == expectedCut);

        std::vector<int> a = r.sourceSideNodes;
        std::sort(a.begin(), a.end());
        CHECK((a == std::vector<int>{1, 2, 3, 6}));

        // 0 <= f <= c и сохранение потока в промежуточных узлах
        for (int v = 2; v <= 11; ++v) {
            long long in = 0, out = 0;
            int id = 1;
            for (const auto& e : core::hw5Edges()) {
                long long f = r.flowByEdge.at(id++);
                if (e.to == v) in += f;
                if (e.from == v) out += f;
            }
            CHECK(in == out);
        }
        int id = 1;
        for (const auto& e : core::hw5Edges()) {
            long long f = r.flowByEdge.at(id++);
            CHECK(f >= 0 && f <= e.cap);
        }
    }
}

static void testSimple() {
    core::FlowNetwork net;
    net.addNode(1); net.addNode(2); net.addNode(3);
    net.addEdge(1, 1, 2, 5);
    net.addEdge(2, 2, 3, 3);
    net.setSource(1); net.setSink(3);
    for (int a = 0; a < 3; ++a) {
        auto r = core::solveMaxFlow(net, static_cast<core::Algorithm>(a));
        CHECK(r.ok && r.maxFlow == 3);
    }
}

static void testNoPath() {
    core::FlowNetwork net;
    net.addNode(1); net.addNode(2); net.addNode(3);
    net.addEdge(1, 1, 2, 5);
    net.setSource(1); net.setSink(3);
    for (int a = 0; a < 3; ++a) {
        auto r = core::solveMaxFlow(net, static_cast<core::Algorithm>(a));
        CHECK(r.ok && r.maxFlow == 0 && r.cutEdgeIds.empty());
    }
}

static void testSourceEqualsSink() {
    core::FlowNetwork net;
    net.addNode(1);
    net.setSource(1); net.setSink(1);
    auto r = core::solveMaxFlow(net, core::Algorithm::Dinic);
    CHECK(!r.ok && !r.error.empty());
}

static const core::FailureImpact* findItem(const core::RobustnessResult& r, core::FailureKind k, int id) {
    for (const auto& it : r.items)
        if (it.kind == k && it.id == id) return &it;
    return nullptr;
}

// Цепочка 1→2→3: любой элемент критический (снижение 100 %)
static void testRobustnessChain() {
    core::FlowNetwork net;
    net.addNode(1); net.addNode(2); net.addNode(3);
    net.addEdge(1, 1, 2, 5);
    net.addEdge(2, 2, 3, 3);
    net.setSource(1); net.setSink(3);
    auto r = core::analyzeRobustness(net);
    CHECK(r.ok && r.baseFlow == 3);
    CHECK(r.items.size() == 3);                 // 2 ребра + узел 2
    for (const auto& it : r.items) CHECK(it.drop == 3 && it.flowAfter == 0 && it.dropPercent == 100.0);
}

// Два параллельных пути: 1→2→4 (4) и 1→3→4 (6). Поток 10
static void testRobustnessParallel() {
    core::FlowNetwork net;
    for (int i = 1; i <= 4; ++i) net.addNode(i);
    net.addEdge(1, 1, 2, 4); net.addEdge(2, 2, 4, 4);
    net.addEdge(3, 1, 3, 6); net.addEdge(4, 3, 4, 6);
    net.setSource(1); net.setSink(4);
    auto r = core::analyzeRobustness(net);
    CHECK(r.ok && r.baseFlow == 10);
    CHECK(r.items.size() == 6);
    CHECK(r.items.front().drop == 6);
    CHECK(findItem(r, core::FailureKind::Edge, 1)->drop == 4);
    CHECK(findItem(r, core::FailureKind::Edge, 3)->drop == 6);
    CHECK(findItem(r, core::FailureKind::Node, 2)->drop == 4);
    CHECK(findItem(r, core::FailureKind::Node, 3)->drop == 6);
    CHECK(findItem(r, core::FailureKind::Node, 3)->flowAfter == 4);
}

// Тупиковая ветка 2→4 не несёт потока: снижение 0, пересчёт пропускается
static void testRobustnessDeadEnd() {
    core::FlowNetwork net;
    for (int i = 1; i <= 4; ++i) net.addNode(i);
    net.addEdge(1, 1, 2, 5); net.addEdge(2, 2, 3, 3); net.addEdge(3, 2, 4, 5);
    net.setSource(1); net.setSink(3);
    auto r = core::analyzeRobustness(net);
    CHECK(r.ok && r.baseFlow == 3);
    const auto* e = findItem(r, core::FailureKind::Edge, 3);
    CHECK(e && e->drop == 0 && !e->recomputed);
    const auto* n = findItem(r, core::FailureKind::Node, 4);
    CHECK(n && n->drop == 0 && !n->recomputed);
    CHECK(r.items.back().drop == 0);            // нулевые – в конце списка
}

// Сверка с независимым пересчётом «в лоб» другим алгоритмом для всех элементов примера ДЗ
static void testRobustnessHw5() {
    core::FlowNetwork net = hw5Network();
    auto r = core::analyzeRobustness(net, core::Algorithm::Dinic);
    CHECK(r.ok && r.baseFlow == 87);
    CHECK(r.items.size() == 25 + 10);           // 25 рёбер + узлы 2…11
    for (size_t i = 1; i < r.items.size(); ++i) CHECK(r.items[i - 1].drop >= r.items[i].drop);
    for (const auto& it : r.items) {
        core::FlowNetwork n2;
        for (int v : net.nodes())
            if (!(it.kind == core::FailureKind::Node && v == it.id)) n2.addNode(v);
        for (const auto& e : net.edges()) {
            if (it.kind == core::FailureKind::Edge && e.id == it.id) continue;
            if (it.kind == core::FailureKind::Node && (e.from == it.id || e.to == it.id)) continue;
            n2.addEdge(e.id, e.from, e.to, e.capacity);
        }
        n2.setSource(net.source()); n2.setSink(net.sink());
        auto r2 = core::solveMaxFlow(n2, core::Algorithm::EdmondsKarp);
        CHECK(r2.ok && r2.maxFlow == it.flowAfter);
    }
}

static void testRobustnessCancel() {
    core::FlowNetwork net = hw5Network();
    auto r = core::analyzeRobustness(net, core::Algorithm::Dinic,
                                     [](int, int) { return false; });
    CHECK(!r.ok && r.cancelled && r.items.empty());
}

// Проверка имитации отказов на эталонной сети
// Строит сеть из hw5.csv, в которой отключены перечисленные рёбра (пары from,to)
// и узлы. Ребро, инцидентное отключённому узлу, тоже отключается
static core::FlowNetwork hw5Failed(std::initializer_list<std::pair<int, int>> offEdges,
                                   std::initializer_list<int> offNodes) {
    core::FlowNetwork net;
    for (int n = 1; n <= 12; ++n) net.addNode(n);
    net.setSource(1);
    net.setSink(12);
    int id = 1;
    for (const auto& e : core::hw5Edges()) {
        bool off = false;
        for (const auto& p : offEdges)
            if (p.first == e.from && p.second == e.to) off = true;
        for (int n : offNodes)
            if (n == e.from || n == e.to) off = true;
        net.addEdge(id++, e.from, e.to, e.cap, off);
    }
    return net;
}

static int hw5EdgeId(int from, int to) {
    int id = 1;
    for (const auto& e : core::hw5Edges()) {
        if (e.from == from && e.to == to) return id;
        ++id;
    }
    return -1;
}

static void testFailures() {
    const core::Algorithm algs[] = {core::Algorithm::FordFulkerson,
                                    core::Algorithm::EdmondsKarp,
                                    core::Algorithm::Dinic};
    for (core::Algorithm alg : algs) {
        // Без отказов: эталон 87
        core::FlowResult r0 = core::solveMaxFlow(hw5Failed({}, {}), alg);
        CHECK(r0.ok && r0.maxFlow == 87);

        // Отказ ребра 8->11: поток падает до 50
        core::FlowResult r1 = core::solveMaxFlow(hw5Failed({{8, 11}}, {}), alg);
        CHECK(r1.ok && r1.maxFlow == 50);
        CHECK(r1.minCutCapacity == r1.maxFlow);
        const int id811 = hw5EdgeId(8, 11);
        CHECK(id811 > 0);
        CHECK(std::find(r1.cutEdgeIds.begin(), r1.cutEdgeIds.end(), id811) == r1.cutEdgeIds.end());

        // Отказ ребра 1->3: поток 57
        core::FlowResult r2 = core::solveMaxFlow(hw5Failed({{1, 3}}, {}), alg);
        CHECK(r2.ok && r2.maxFlow == 57);

        // Отказ узла 11: поток 29
        core::FlowResult r3 = core::solveMaxFlow(hw5Failed({}, {11}), alg);
        CHECK(r3.ok && r3.maxFlow == 29);
        CHECK(r3.minCutCapacity == r3.maxFlow);

        // Отказ нескольких элементов сразу не увеличивает поток
        core::FlowResult r4 = core::solveMaxFlow(hw5Failed({{8, 11}}, {3}), alg);
        CHECK(r4.ok && r4.maxFlow <= 50);
    }
}

int main() {
    testHomework();
    testSimple();
    testNoPath();
    testSourceEqualsSink();
    testRobustnessChain();
    testRobustnessParallel();
    testRobustnessDeadEnd();
    testRobustnessHw5();
    testFailures();
    testRobustnessCancel();
    if (failed == 0) std::cout << "all tests passed\n";
    return failed == 0 ? 0 : 1;
}