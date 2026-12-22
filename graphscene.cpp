#include "graphscene.h"

#include <QFile>
#include <QGraphicsLineItem>
#include <QGraphicsSceneMouseEvent>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPen>
#include <QSaveFile>
#include <QSet>
#include <QGraphicsView>
#include <QTimer>
#include <QUndoCommand>
#include <QUndoStack>
#include <QMap>
#include <algorithm>
#include <cmath>
#include <vector>
#include <utility>

#include "core/flownetwork.h"
#include "core/maxflow.h"
#include "uihelpers.h"
#include "labelplacer.h"
#include "io/csvimport.h"

namespace {
constexpr int kMaxCap = 1000000;
constexpr int kMaxId = 1000000;
constexpr int kMaxNodes = 5000;
constexpr int kMaxEdges = 50000;

// Добавление номера узла в контейнер ядра (vector<int> или set<int>)
template <class C>
auto addNodeId(C& c, int id, int) -> decltype(c.push_back(id), void()) { c.push_back(id); }
template <class C>
auto addNodeId(C& c, int id, long) -> decltype(c.insert(id), void()) { c.insert(id); }

QString roleToString(NodeRole r)
{
    switch (r) {
    case NodeRole::Source: return QStringLiteral("source");
    case NodeRole::Sink:   return QStringLiteral("sink");
    default:               return QStringLiteral("intermediate");
    }
}
} // namespace

namespace {
// Команда «снимок до / снимок после». Первый redo() пропускается: к моменту записи действие уже выполнено
class SnapshotCommand : public QUndoCommand
{
public:
    SnapshotCommand(GraphScene* s, GraphScene::Snapshot before, GraphScene::Snapshot after,
                    const QString& text)
        : QUndoCommand(text), scene_(s), before_(std::move(before)), after_(std::move(after)) {}
    void undo() override { scene_->applySnapshot(before_); }
    void redo() override
    {
        if (first_) { first_ = false; return; }
        scene_->applySnapshot(after_);
    }
private:
    GraphScene* scene_;
    GraphScene::Snapshot before_, after_;
    bool first_ = true;
};
} // namespace

GraphScene::GraphScene(QObject* parent)
    : QGraphicsScene(parent)
{
    connect(this, &GraphScene::modified,
            this, &GraphScene::scheduleRelayout);

    connect(this, &GraphScene::structureChanged,
            this, &GraphScene::scheduleRelayout);

    connect(this, &GraphScene::resultInvalidated,
            this, &GraphScene::scheduleRelayout);
    
    undo_ = new QUndoStack(this);
    undo_->setUndoLimit(100);          // ограничение памяти: 100 шагов
    current_ = takeSnapshot();
}

// Доступ к спискам узлов и рёбер

QVector<NodeItem*> GraphScene::nodeList() const
{
    QVector<NodeItem*> v;
    for (QGraphicsItem* it : items())
        if (it->type() == NodeItem::Type) v.append(static_cast<NodeItem*>(it));
    std::sort(v.begin(), v.end(), [](NodeItem* a, NodeItem* b) { return a->id() < b->id(); });
    return v;
}

QVector<EdgeItem*> GraphScene::edgeList() const
{
    QVector<EdgeItem*> v;
    for (QGraphicsItem* it : items())
        if (it->type() == EdgeItem::Type) v.append(static_cast<EdgeItem*>(it));
    std::sort(v.begin(), v.end(), [](EdgeItem* a, EdgeItem* b) { return a->id() < b->id(); });
    return v;
}

int GraphScene::nodeCount() const { return nodeList().size(); }
int GraphScene::edgeCount() const { return edgeList().size(); }

NodeItem* GraphScene::nodeAt(const QPointF& p) const
{
    for (QGraphicsItem* it : items(p))
        if (it->type() == NodeItem::Type) return static_cast<NodeItem*>(it);
    return nullptr;
}

QWidget* GraphScene::dialogParent() const
{
    return views().isEmpty() ? nullptr : views().first()->window();
}

void GraphScene::selectionCounts(int& nodes, int& edges) const
{
    nodes = edges = 0;
    for (QGraphicsItem* it : selectedItems()) {
        if (it->type() == NodeItem::Type) ++nodes;
        else if (it->type() == EdgeItem::Type) ++edges;
    }
}

// Изменение структуры графа

void GraphScene::structureEdited(const QString& what)
{
    if (batch_) return;
    if (hasResult_) clearResult();
    recordHistory(what.isEmpty() ? QStringLiteral("Изменение сети") : what);
    emit modified();
    emit structureChanged();
}

void GraphScene::nodeMoved()
{
    // Сдвинутый узел мог оказаться на пути чужого ребра (или освободить его): пересчитываем дуги
    // Для очень больших сетей это откладывается до остановки узла (relayoutLabels)
    const QVector<EdgeItem*> list = edgeList();
    if (list.size() <= 200)
        for (EdgeItem* e : list) e->rebuild();
    emit modified();
}

GraphScene::Snapshot GraphScene::takeSnapshot() const
{
    Snapshot s;
    for (NodeItem* n : nodeList()) s.nodes.append({n->id(), n->role(), n->pos(), n->isFailed()});
    for (EdgeItem* e : edgeList()) s.edges.append({e->id(), e->from()->id(), e->to()->id(), e->capacity(), e->isFailed()});
    s.nextNodeId = nextNodeId_;
    s.nextEdgeId = nextEdgeId_;
    return s;
}

bool GraphScene::sameTopology(const Snapshot& a, const Snapshot& b)
{
    if (a.nodes.size() != b.nodes.size() || a.edges.size() != b.edges.size()) return false;
    for (int i = 0; i < a.nodes.size(); ++i)
        if (a.nodes[i].id != b.nodes[i].id || a.nodes[i].role != b.nodes[i].role ||
            a.nodes[i].failed != b.nodes[i].failed) return false;
    for (int i = 0; i < a.edges.size(); ++i) {
        const EdgeState &x = a.edges[i], &y = b.edges[i];
        if (x.id != y.id || x.from != y.from || x.to != y.to || x.cap != y.cap || x.failed != y.failed)
            return false;
    }
    return true;
}

bool GraphScene::sameState(const Snapshot& a, const Snapshot& b)
{
    if (!sameTopology(a, b)) return false;
    for (int i = 0; i < a.nodes.size(); ++i)
        if (a.nodes[i].pos != b.nodes[i].pos) return false;
    return true;
}

// Записать текущее состояние в историю, если оно отличается от прошлого зафиксированного
void GraphScene::recordHistory(const QString& text)
{
    const Snapshot now = takeSnapshot();
    if (sameState(now, current_)) return;
    undo_->push(new SnapshotCommand(this, current_, now, text));
    current_ = now;
}

void GraphScene::resetHistory()
{
    undo_->clear();
    current_ = takeSnapshot();
}

// Привести сцену к состоянию s (отмена/повтор)
void GraphScene::applySnapshot(const Snapshot& s)
{
    cancelEdgeDrag();

    // Только координаты: сцену не пересоздаём, результат расчёта сохраняется
    if (sameTopology(s, takeSnapshot())) {
        QHash<int, NodeItem*> byId;
        for (NodeItem* n : nodeList()) byId.insert(n->id(), n);
        for (const NodeState& ns : s.nodes)
            if (NodeItem* n = byId.value(ns.id, nullptr)) n->setPos(ns.pos);
        for (EdgeItem* e : edgeList()) e->rebuild();
        current_ = s;
        emit modified();
        return;
    }

    // Структура изменилась: пересобираем сцену по снимку
    if (hasResult_) clearResult();     // результат устарел
    clearSelection();
    clear();
    batch_ = true;
    QHash<int, NodeItem*> byId;
    for (const NodeState& ns : s.nodes) {
        NodeItem* it = addNode(ns.pos, ns.id);
        it->setRole(ns.role);
        it->setFailed(ns.failed);
        byId.insert(ns.id, it);
    }
    for (const EdgeState& es : s.edges) {
        EdgeItem* e = addEdge(byId.value(es.from), byId.value(es.to), es.cap, es.id);
        e->setFailed(es.failed);
    }
    batch_ = false;
    nextNodeId_ = s.nextNodeId;
    nextEdgeId_ = s.nextEdgeId;
    current_ = s;
    emit modified();
    emit structureChanged();
}

void GraphScene::scheduleRelayout()
{
    if (!labelTimer_) {
        labelTimer_ = new QTimer(this);
        labelTimer_->setSingleShot(true);
        labelTimer_->setInterval(100);     // debounce: при перетаскивании считаем, когда узел «остановился»
        connect(labelTimer_, &QTimer::timeout, this, &GraphScene::relayoutLabels);
    }
    labelTimer_->start();
}

// Расставляет плашки подписей рёбер так, чтобы они не налезали друг на друга, на узлы и чужие рёбра
void GraphScene::relayoutLabels()
{
    for (EdgeItem* e : edgeList()) e->rebuild();   // дуги обхода узлов актуальны к моменту расстановки подписей
    const qreal R = NodeItem::Radius;

    // неподвижные препятствия: узлы и плашки «Исток/Сток»
    std::vector<QRectF> obstacles;
    for (NodeItem* n : nodeList()) {
        const QPointF c = n->pos();
        obstacles.push_back(QRectF(c.x() - R - 4, c.y() - R - 4, 2 * R + 8, 2 * R + 8));
        if (n->role() == NodeRole::Source || n->role() == NodeRole::Sink)
            obstacles.push_back(QRectF(c.x() - 38, c.y() + R - 2, 76, 28));
    }

    // запросы на размещение
    std::vector<viz::LabelRequest> reqs;
    std::vector<EdgeItem*> owners;
    for (EdgeItem* e : edgeList()) {
        viz::LabelRequest rq;
        rq.edgeId = e->id();
        rq.path = e->polyline();
        if (rq.path.size() < 2) continue;      // ребро не нарисовано (узлы слишком близко)
        rq.size = e->labelSize();
        rq.startClip = 6;                      // путь уже начинается у границы узла
        rq.endClip = 22;                       // не заходить на наконечник стрелки
        reqs.push_back(rq);
        owners.push_back(e);
    }

    viz::LabelPlacer placer;
    const std::vector<viz::LabelPlacement> res = placer.place(reqs, obstacles);
    for (size_t i = 0; i < res.size(); ++i)
        owners[i]->setLabelCenter(res[i].center);
}

void GraphScene::clearResult()
{
    if (!hasResult_) return;
    for (EdgeItem* e : edgeList()) e->clearResult();
    hasResult_ = false;
    emit resultInvalidated();
}

void GraphScene::setShowCut(bool on)
{
    showCut_ = on;
    for (EdgeItem* e : edgeList()) e->setCutVisible(on);
}

NodeItem* GraphScene::addNode(const QPointF& pos, int id)
{
    if (id < 0) id = nextNodeId_;
    nextNodeId_ = std::max(nextNodeId_, id + 1);
    auto* n = new NodeItem(id);
    n->setPos(pos);
    addItem(n);
    structureEdited(QStringLiteral("Добавление узла"));
    return n;
}

// Единственное правило «здесь занято»: расстояние между центрами не меньше NodeItem::MinCenterDistance
bool GraphScene::isPlaceFree(const QPointF& pos) const
{
    for (NodeItem* n : nodeList())
        if (QLineF(n->pos(), pos).length() < NodeItem::MinCenterDistance)
            return false;
    return true;
}

bool GraphScene::canAddEdge(NodeItem* a, NodeItem* b, QString* why) const
{
    if (a == b) {
        if (why) *why = QStringLiteral("Петли (ребро из узла в себя) запрещены.");
        return false;
    }
    for (EdgeItem* e : a->edges())
        if (e->from() == a && e->to() == b) {
            if (why) *why = QStringLiteral("Ребро %1 → %2 уже существует.").arg(a->id()).arg(b->id());
            return false;
        }
    return true;
}

EdgeItem* GraphScene::addEdge(NodeItem* a, NodeItem* b, int capacity, int id)
{
    if (id < 0) id = nextEdgeId_;
    nextEdgeId_ = std::max(nextEdgeId_, id + 1);
    auto* e = new EdgeItem(id, a, b, capacity);
    e->setCutVisible(showCut_);
    addItem(e);
    for (EdgeItem* x : a->edges()) x->rebuild();   // встречное ребро становится дугой
    for (EdgeItem* x : b->edges()) x->rebuild();
    structureEdited(QStringLiteral("Добавление ребра"));
    return e;
}

void GraphScene::removeSelected()
{
    QList<NodeItem*> nodes;
    QList<EdgeItem*> edges;
    for (QGraphicsItem* it : selectedItems()) {
        if (it->type() == NodeItem::Type) nodes << static_cast<NodeItem*>(it);
        else if (it->type() == EdgeItem::Type) edges << static_cast<EdgeItem*>(it);
    }
    if (nodes.isEmpty() && edges.isEmpty()) return;

    QStringList special;
    for (NodeItem* n : nodes) {
        if (n->role() == NodeRole::Source) special << QStringLiteral("исток (узел %1)").arg(n->id());
        else if (n->role() == NodeRole::Sink) special << QStringLiteral("сток (узел %1)").arg(n->id());
    }
    if (!special.isEmpty()) {
        const QString text = QStringLiteral(
            "Вы удаляете %1.\n\nПосле удаления сеть станет некорректной: расчёт будет "
            "недоступен, пока исток и сток не назначены заново.\n\nУдалить?")
            .arg(special.join(QStringLiteral(" и ")));
        if (!uih::askYesNo(dialogParent(), QStringLiteral("Удаление истока/стока"), text))
            return;
    }

    QSet<EdgeItem*> doomedEdges(edges.begin(), edges.end());
    for (NodeItem* n : nodes)
        for (EdgeItem* e : n->edges()) doomedEdges.insert(e);
    const QSet<NodeItem*> doomedNodes(nodes.begin(), nodes.end());

    QSet<NodeItem*> touched;
    for (EdgeItem* e : std::as_const(doomedEdges)) { touched.insert(e->from()); touched.insert(e->to()); }

    for (EdgeItem* e : std::as_const(doomedEdges)) { e->detach(); removeItem(e); delete e; }
    for (NodeItem* n : nodes) { removeItem(n); delete n; }

    for (NodeItem* n : std::as_const(touched))
        if (!doomedNodes.contains(n))
            for (EdgeItem* e : n->edges()) e->rebuild();   // дуга снова становится прямой

    structureEdited(QStringLiteral("Удаление"));
    emit statusMessage(QStringLiteral("Удалено."));
}

void GraphScene::reverseSelected()
{
    int done = 0, skipped = 0;
    for (QGraphicsItem* it : selectedItems()) {
        if (it->type() != EdgeItem::Type) continue;
        auto* e = static_cast<EdgeItem*>(it);
        bool dup = false;
        for (EdgeItem* x : e->to()->edges())
            if (x != e && x->from() == e->to() && x->to() == e->from()) dup = true;
        if (dup) { ++skipped; continue; }
        e->reverse();
        ++done;
    }
    if (done) structureEdited(QStringLiteral("Смена направления"));
    if (skipped)
        emit statusMessage(QStringLiteral("Не развёрнуто рёбер: %1 (обратное ребро уже есть).").arg(skipped));
    else if (done)
        emit statusMessage(QStringLiteral("Направление изменено у рёбер: %1.").arg(done));
}

void GraphScene::askCapacity(const QList<EdgeItem*>& list)
{
    if (list.isEmpty()) return;
    int value = 0;
    if (!uih::getInt(dialogParent(), QStringLiteral("Пропускная способность"),
                     QStringLiteral("Введите пропускную способность (1 … 1 000 000):"),
                     list.first()->capacity(), 1, kMaxCap, value))
        return;
    for (EdgeItem* e : list) e->setCapacity(value);
    structureEdited(QStringLiteral("Изменение пропускной способности"));
}

void GraphScene::editSelectedCapacity()
{
    QList<EdgeItem*> list;
    for (QGraphicsItem* it : selectedItems())
        if (it->type() == EdgeItem::Type) list << static_cast<EdgeItem*>(it);
    askCapacity(list);
}

void GraphScene::editCapacityOf(EdgeItem* e) { askCapacity({e}); }

void GraphScene::assignRole(NodeRole role)
{
    NodeItem* sel = nullptr;
    int cnt = 0;
    for (QGraphicsItem* it : selectedItems())
        if (it->type() == NodeItem::Type) { sel = static_cast<NodeItem*>(it); ++cnt; }
    if (cnt != 1) {
        emit statusMessage(QStringLiteral("Выделите ровно один узел."));
        return;
    }
    if (sel->isFailed()) {
        emit statusMessage(QStringLiteral("Узел отключён: сначала верните его в работу (X)."));
        return;
    }
    if (sel->role() == role) {
        sel->setRole(NodeRole::Intermediate);          // повторное назначение снимает роль
    } else {
        for (NodeItem* n : nodeList())
            if (n != sel && n->role() == role) n->setRole(NodeRole::Intermediate);
        sel->setRole(role);
    }
    structureEdited(QStringLiteral("Назначение роли"));
}

// Отказ / восстановление выделенных рёбер и узлов. Если среди выделенного есть работающий элемент,
// отключаем всё выделенное, иначе возвращаем всё в работу. Исток и сток отключать нельзя
void GraphScene::toggleFailedSelected()
{
    QList<NodeItem*> nodes;
    QList<EdgeItem*> edges;
    for (QGraphicsItem* it : selectedItems()) {
        if (it->type() == NodeItem::Type) nodes << static_cast<NodeItem*>(it);
        else if (it->type() == EdgeItem::Type) edges << static_cast<EdgeItem*>(it);
    }
    if (nodes.isEmpty() && edges.isEmpty()) {
        emit statusMessage(QStringLiteral("Выделите ребро или узел, чтобы имитировать его отказ."));
        return;
    }

    bool anyWorking = false;
    for (NodeItem* n : nodes)
        if (!n->isFailed() && n->role() == NodeRole::Intermediate) anyWorking = true;
    for (EdgeItem* e : edges)
        if (!e->isFailed()) anyWorking = true;
    const bool fail = anyWorking;

    int changed = 0, skipped = 0;
    for (NodeItem* n : nodes) {
        if (n->role() != NodeRole::Intermediate) { ++skipped; continue; }   // исток/сток
        if (n->isFailed() != fail) { n->setFailed(fail); ++changed; }
    }
    for (EdgeItem* e : edges)
        if (e->isFailed() != fail) { e->setFailed(fail); ++changed; }

    if (changed) structureEdited(fail ? QStringLiteral("Имитация отказа") : QStringLiteral("Восстановление элементов"));
    QString msg = changed
        ? (fail ? QStringLiteral("Отключено элементов: %1. Нажмите «Рассчитать» (F5).").arg(changed)
                : QStringLiteral("Возвращено в работу элементов: %1.").arg(changed))
        : QString();
    if (skipped) msg += QStringLiteral(" Исток и сток отключать нельзя.");
    if (!msg.isEmpty()) emit statusMessage(msg.trimmed());
}


void GraphScene::restoreAllFailed()
{
    int n = 0;
    for (NodeItem* x : nodeList()) if (x->isFailed()) { x->setFailed(false); ++n; }
    for (EdgeItem* e : edgeList()) if (e->isFailed()) { e->setFailed(false); ++n; }
    if (!n) { emit statusMessage(QStringLiteral("Отключённых элементов нет.")); return; }
    structureEdited(QStringLiteral("Восстановление всех элементов"));
    emit statusMessage(QStringLiteral("Возвращено в работу элементов: %1.").arg(n));
}

void GraphScene::clearAll()
{
    cancelEdgeDrag();
    edgeFrom_ = nullptr;
    clear();                       // удаляет все элементы
    nextNodeId_ = 1;
    nextEdgeId_ = 1;
    hasResult_ = false;
    resetHistory();
    emit cleared();
}


// Сохранение и загрузка в формате JSON

bool GraphScene::saveJson(const QString& path, QString* err) const
{
    QJsonArray nodes, edges;
    for (NodeItem* n : nodeList()) {
        QJsonObject o;
        o[QStringLiteral("id")] = n->id();
        o[QStringLiteral("role")] = roleToString(n->role());
        o[QStringLiteral("x")] = n->pos().x();
        o[QStringLiteral("y")] = n->pos().y();
        if (n->isFailed()) o[QStringLiteral("failed")] = true;
        nodes.append(o);
    }
    for (EdgeItem* e : edgeList()) {
        QJsonObject o;
        o[QStringLiteral("id")] = e->id();
        o[QStringLiteral("from")] = e->from()->id();
        o[QStringLiteral("to")] = e->to()->id();
        o[QStringLiteral("capacity")] = e->capacity();
        if (e->isFailed()) o[QStringLiteral("failed")] = true;
        edges.append(o);
    }
    QJsonObject root;
    root[QStringLiteral("format")] = QStringLiteral("potok-project");
    root[QStringLiteral("version")] = 1;
    root[QStringLiteral("nodes")] = nodes;
    root[QStringLiteral("edges")] = edges;

    QSaveFile f(path);   // запись во временный файл + атомарная замена
    if (!f.open(QIODevice::WriteOnly)) {
        if (err) *err = QStringLiteral("Не удалось открыть файл для записи: ") + f.errorString();
        return false;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        if (err) *err = QStringLiteral("Не удалось записать файл: ") + f.errorString();
        return false;
    }
    return true;
}

bool GraphScene::loadJson(const QString& path, QString* err)
{
    auto fail = [&](const QString& m) { if (err) *err = m; return false; };
    auto readInt = [](const QJsonValue& v, int lo, int hi, int& out) {
        if (!v.isDouble()) return false;
        const double d = v.toDouble();
        if (!std::isfinite(d) || d != std::floor(d) || d < lo || d > hi) return false;
        out = static_cast<int>(d);
        return true;
    };

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("Не удалось открыть файл: ") + f.errorString());
    if (f.size() > 50 * 1024 * 1024)
        return fail(QStringLiteral("Файл слишком большой (более 50 МБ)."));

    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError)
        return fail(QStringLiteral("Файл не является корректным JSON: %1 (позиция %2).")
                        .arg(pe.errorString()).arg(pe.offset));
    if (!doc.isObject()) return fail(QStringLiteral("Корень файла должен быть объектом."));

    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("format")).toString() != QStringLiteral("potok-project"))
        return fail(QStringLiteral("Это не файл проекта ПС «Поток» (поле format)."));
    if (root.value(QStringLiteral("version")).toInt(-1) != 1)
        return fail(QStringLiteral("Неподдерживаемая версия формата."));
    if (!root.value(QStringLiteral("nodes")).isArray() || !root.value(QStringLiteral("edges")).isArray())
        return fail(QStringLiteral("Отсутствует массив nodes или edges."));

    const QJsonArray ja = root.value(QStringLiteral("nodes")).toArray();
    const QJsonArray jb = root.value(QStringLiteral("edges")).toArray();
    if (ja.size() > kMaxNodes) return fail(QStringLiteral("Слишком много узлов (максимум %1).").arg(kMaxNodes));
    if (jb.size() > kMaxEdges) return fail(QStringLiteral("Слишком много рёбер (максимум %1).").arg(kMaxEdges));

    // Сначала проверяем входные данные и не меняем текущую сцену
    struct PN { int id; NodeRole role; QPointF pos; bool failed = false; };
    struct PE { int id, from, to, cap; bool failed = false; };
    QVector<PN> pn;
    QVector<PE> pe2;
    QSet<int> nodeIds, edgeIds;
    QSet<QPair<int, int>> pairs;
    int sources = 0, sinks = 0;

    for (int i = 0; i < ja.size(); ++i) {
        const QString where = QStringLiteral("узел №%1").arg(i + 1);
        if (!ja[i].isObject()) return fail(where + QStringLiteral(": ожидался объект."));
        const QJsonObject o = ja[i].toObject();
        PN n;
        if (!readInt(o.value(QStringLiteral("id")), 1, kMaxId, n.id))
            return fail(where + QStringLiteral(": некорректный id (целое 1…%1).").arg(kMaxId));
        if (nodeIds.contains(n.id)) return fail(where + QStringLiteral(": повторяющийся id %1.").arg(n.id));
        nodeIds.insert(n.id);
        const QString role = o.value(QStringLiteral("role")).toString();
        if (role == QStringLiteral("source")) { n.role = NodeRole::Source; ++sources; }
        else if (role == QStringLiteral("sink")) { n.role = NodeRole::Sink; ++sinks; }
        else if (role == QStringLiteral("intermediate")) n.role = NodeRole::Intermediate;
        else return fail(where + QStringLiteral(": неизвестная роль «%1».").arg(role));
        const QJsonValue x = o.value(QStringLiteral("x")), y = o.value(QStringLiteral("y"));
        if (!x.isDouble() || !y.isDouble() || !std::isfinite(x.toDouble()) || !std::isfinite(y.toDouble()) ||
            std::abs(x.toDouble()) > 1e7 || std::abs(y.toDouble()) > 1e7)
            return fail(where + QStringLiteral(": некорректные координаты."));
        n.pos = QPointF(x.toDouble(), y.toDouble());
        if (o.contains(QStringLiteral("failed"))) {
            if (!o.value(QStringLiteral("failed")).isBool())
                return fail(where + QStringLiteral(": поле failed должно быть true или false."));
            n.failed = o.value(QStringLiteral("failed")).toBool();
            if (n.failed && n.role != NodeRole::Intermediate)
                return fail(where + QStringLiteral(": исток и сток не могут быть отключены."));
        }
        pn.append(n);
    }
    if (sources > 1) return fail(QStringLiteral("В проекте больше одного истока."));
    if (sinks > 1) return fail(QStringLiteral("В проекте больше одного стока."));

    for (int i = 0; i < jb.size(); ++i) {
        const QString where = QStringLiteral("ребро №%1").arg(i + 1);
        if (!jb[i].isObject()) return fail(where + QStringLiteral(": ожидался объект."));
        const QJsonObject o = jb[i].toObject();
        PE e;
        if (!readInt(o.value(QStringLiteral("id")), 1, kMaxId, e.id))
            return fail(where + QStringLiteral(": некорректный id."));
        if (edgeIds.contains(e.id)) return fail(where + QStringLiteral(": повторяющийся id %1.").arg(e.id));
        edgeIds.insert(e.id);
        if (!readInt(o.value(QStringLiteral("from")), 1, kMaxId, e.from) ||
            !readInt(o.value(QStringLiteral("to")), 1, kMaxId, e.to))
            return fail(where + QStringLiteral(": некорректные концы ребра."));
        if (!nodeIds.contains(e.from) || !nodeIds.contains(e.to))
            return fail(where + QStringLiteral(": ссылка на несуществующий узел."));
        if (e.from == e.to) return fail(where + QStringLiteral(": петли запрещены."));
        if (!readInt(o.value(QStringLiteral("capacity")), 1, kMaxCap, e.cap))
            return fail(where + QStringLiteral(": пропускная способность должна быть целым числом 1…%1.").arg(kMaxCap));
        const QPair<int, int> key(e.from, e.to);
        if (pairs.contains(key))
            return fail(where + QStringLiteral(": дубль ребра %1 → %2.").arg(e.from).arg(e.to));
        pairs.insert(key);
        if (o.contains(QStringLiteral("failed"))) {
            if (!o.value(QStringLiteral("failed")).isBool())
                return fail(where + QStringLiteral(": поле failed должно быть true или false."));
            e.failed = o.value(QStringLiteral("failed")).toBool();
        }
        pe2.append(e);
    }

    // После успешной проверки заменяем содержимое сцены
    batch_ = true;
    clearAll();
    QHash<int, NodeItem*> byId;
    for (const PN& n : pn) {
        NodeItem* it = addNode(n.pos, n.id);
        it->setRole(n.role);
        it->setFailed(n.failed);
        byId.insert(n.id, it);
    }
    for (const PE& e : pe2) addEdge(byId[e.from], byId[e.to], e.cap, e.id)->setFailed(e.failed);
    batch_ = false;
    structureEdited();
    resetHistory();
    scheduleRelayout();
    return true;
}

// Импорт списка рёбер: координат в CSV нет, поэтому узлы раскладываются слоями
// Слой узла = расстояние (в рёбрах) от узлов без входящих рёбер; сток уходит в последний слой
bool GraphScene::importEdgeList(const io::CsvImportResult& data)
{
    constexpr qreal kColStep = 240;   // расстояние между колонками
    constexpr qreal kRowStep = 110;   // расстояние между узлами в колонке

    QHash<int, int> inDeg, outDeg;
    QHash<int, QVector<int>> adj;
    for (int id : data.nodeIds) { inDeg[id] = 0; outDeg[id] = 0; }
    for (const io::CsvEdge& e : data.edges) {
        ++outDeg[e.from];
        ++inDeg[e.to];
        adj[e.from].append(e.to);
    }
    QVector<int> starts, sinks;
    for (int id : data.nodeIds) {
        if (inDeg[id] == 0) starts.append(id);
        if (outDeg[id] == 0) sinks.append(id);
    }
    const bool autoRoles = (starts.size() == 1 && sinks.size() == 1);

    // слои: поиск в ширину от узлов без входящих рёбер
    QHash<int, int> layer;
    auto bfs = [&](const QVector<int>& seeds) {
        QList<int> queue;
        for (int s : seeds)
            if (!layer.contains(s)) { layer.insert(s, 0); queue << s; }
        while (!queue.isEmpty()) {
            const int u = queue.takeFirst();
            const int lu = layer.value(u);
            for (int v : adj.value(u))
                if (!layer.contains(v)) { layer.insert(v, lu + 1); queue << v; }
        }
    };
    bfs(starts);
    for (int id : data.nodeIds)          // узлы, недостижимые от «входов» (например, цикл)
        if (!layer.contains(id)) bfs(QVector<int>{id});

    if (autoRoles) {                     // сток – в последнюю колонку
        int maxL = 0;
        for (int id : data.nodeIds)
            if (id != sinks[0]) maxL = std::max(maxL, layer.value(id));
        layer[sinks[0]] = std::max(layer.value(sinks[0]), maxL + 1);
    }

    // Порядок узлов в колонках: барицентрический метод. Узел встаёт на среднюю высоту своих соседей
    // из соседних колонок; несколько проходов вперёд и назад. Обычно это уменьшает число пересечений рёбер
    QHash<int, QVector<int>> nbr;        // неориентированные соседи
    for (const io::CsvEdge& e : data.edges) { nbr[e.from].append(e.to); nbr[e.to].append(e.from); }

    QMap<int, QVector<int>> columns;     // слой -> узлы (сначала по возрастанию номера)
    for (int id : data.nodeIds) columns[layer.value(id)].append(id);

    QHash<int, qreal> y;
    auto placeColumn = [&](const QVector<int>& col) {
        const int n = col.size();
        for (int i = 0; i < n; ++i) y[col[i]] = (i - (n - 1) / 2.0) * kRowStep;
    };
    for (auto it = columns.cbegin(); it != columns.cend(); ++it) placeColumn(it.value());

    auto sweep = [&](bool forward) {
        QList<int> keys = columns.keys();
        if (!forward) std::reverse(keys.begin(), keys.end());
        for (int k : keys) {
            QVector<int>& col = columns[k];
            QHash<int, qreal> bc;        // барицентр каждого узла колонки
            for (int id : col) {
                qreal sum = 0; int cnt = 0;
                for (int nb : nbr.value(id)) {
                    const int ln = layer.value(nb);
                    if (forward ? (ln < k) : (ln > k)) { sum += y.value(nb); ++cnt; }
                }
                bc[id] = cnt ? sum / cnt : y.value(id);
            }
            std::stable_sort(col.begin(), col.end(), [&](int p, int q) { return bc[p] < bc[q]; });
            placeColumn(col);
        }
    };
    for (int pass = 0; pass < 4; ++pass) { sweep(true); sweep(false); }

    QHash<int, QPointF> pos;
    for (int id : data.nodeIds) pos.insert(id, QPointF(layer.value(id) * kColStep, y.value(id)));

    // построение сцены – так же, как в loadJson
    batch_ = true;
    clearAll();
    QHash<int, NodeItem*> byId;
    for (int id : data.nodeIds) byId.insert(id, addNode(pos.value(id), id));
    for (const io::CsvEdge& e : data.edges) addEdge(byId.value(e.from), byId.value(e.to), e.capacity);
    if (autoRoles) {
        byId.value(starts[0])->setRole(NodeRole::Source);
        byId.value(sinks[0])->setRole(NodeRole::Sink);
    }
    batch_ = false;
    structureEdited();
    resetHistory();
    scheduleRelayout();
    return autoRoles;
}

// Проверка корректности сети

void GraphScene::collectIssues(QStringList& errors, QStringList& warnings) const
{
    errors.clear();
    warnings.clear();
    const QVector<NodeItem*> nodes = nodeList();
    if (nodes.isEmpty()) {
        errors << QStringLiteral("E00: Сеть пуста – добавьте узлы и рёбра.");
        return;
    }
    NodeItem *src = nullptr, *snk = nullptr;
    for (NodeItem* n : nodes) {
        if (n->role() == NodeRole::Source) src = n;
        if (n->role() == NodeRole::Sink) snk = n;
    }
    if (!src) errors << QStringLiteral("E01: Не назначен исток.");
    if (!snk) errors << QStringLiteral("E01: Не назначен сток.");


    if (src && snk) {   // достижимость стока по работающим рёбрам
        QSet<NodeItem*> seen{src};
        QList<NodeItem*> queue{src};
        while (!queue.isEmpty()) {
            NodeItem* u = queue.takeFirst();
            for (EdgeItem* e : u->edges())
                if (e->from() == u && !e->inactive() && !seen.contains(e->to())) {
                    seen.insert(e->to());
                    queue << e->to();
                }
        }
        if (!seen.contains(snk))
            warnings << QStringLiteral("W02: Сток недостижим из истока – максимальный поток будет равен 0.");
    }


    int failedNodes = 0, failedEdges = 0;
    for (NodeItem* n : nodes) {
        if (n->isFailed()) { ++failedNodes; continue; }
        if (n->edges().isEmpty())
            warnings << QStringLiteral("W04: Узел %1 не связан ни с одним ребром.").arg(n->id());
    }
    for (EdgeItem* e : edgeList()) if (e->isFailed()) ++failedEdges;
    if (failedNodes || failedEdges)
        warnings << QStringLiteral("W05: Имитация отказа: отключено узлов – %1, рёбер – %2. "
                                   "Расчёт выполняется без них.").arg(failedNodes).arg(failedEdges);
}

// Расчёт максимального потока

bool GraphScene::compute(int algorithmIndex, ResultSummary& out)
{
    out = ResultSummary();
    QStringList errs, warns;
    collectIssues(errs, warns);
    if (!errs.isEmpty()) { out.error = errs.first(); return false; }

    const QVector<NodeItem*> nodes = nodeList();
    const QVector<EdgeItem*> edges = edgeList();
    const int idx = qBound(0, algorithmIndex, 2);
    static const QString names[] = {QStringLiteral("Форд-Фалкерсон"), QStringLiteral("Эдмондс-Карп"),
                                    QStringLiteral("Диниц")};

    // Единственная точка вызова алгоритмов расчёта из ядра
    core::FlowNetwork net;
    for (NodeItem* n : nodes) {
        net.addNode(n->id());
        if (n->role() == NodeRole::Source) net.setSource(n->id());
        if (n->role() == NodeRole::Sink)   net.setSink(n->id());
    }
    for (int i = 0; i < edges.size(); ++i) {
        core::Edge ce;
        ce.id = i;                              // номер ребра в ядре = индекс в списке
        ce.from = edges[i]->from()->id();
        ce.to = edges[i]->to()->id();
        ce.capacity = edges[i]->capacity();
        ce.disabled = edges[i]->inactive();
        net.addEdge(ce.id, ce.from, ce.to, ce.capacity, ce.disabled);
    }
    auto res = core::solveMaxFlow(net, static_cast<core::Algorithm>(idx));
    if (!res.ok) { out.error = QString::fromStdString(res.error); return false; }

    QSet<int> cut;
    for (const auto& id : res.cutEdgeIds) cut.insert(static_cast<int>(id));
    out.maxFlow = static_cast<qint64>(res.maxFlow);
    out.cutCapacity = static_cast<qint64>(res.minCutCapacity);
    out.elapsedMs = static_cast<double>(res.elapsedMs);
    QVector<qint64> flows(edges.size());
    for (int i = 0; i < edges.size(); ++i) flows[i] = static_cast<qint64>(res.flowByEdge[i]);

    out.algorithm = names[idx];
    for (int i = 0; i < edges.size(); ++i) {
        ResultRow r;
        r.edgeId = edges[i]->id();
        r.from = edges[i]->from()->id();
        r.to = edges[i]->to()->id();
        r.flow = flows[i];
        r.capacity = edges[i]->capacity();
        r.inCut = cut.contains(i);
        r.failed = edges[i]->inactive();
        if (r.inCut) ++out.cutEdgeCount;
        out.rows.append(r);
        edges[i]->setResult(r.flow, r.inCut);
    }

    for (const core::AugmentStep& st : res.steps) {
        StepRow sr;
        sr.bottleneck = static_cast<qint64>(st.bottleneck);
        sr.totalAfter = static_cast<qint64>(st.totalAfter);
        for (size_t j = 0; j < st.pathEdgeIds.size(); ++j) {
            const int ci = st.pathEdgeIds[j];
            if (ci < 0 || ci >= edges.size()) continue;
            sr.edgeIds.append(edges[ci]->id());
            sr.reverse.append(j < st.reverse.size() && st.reverse[j]);
        }
        out.steps.append(sr);
    }
    
    hasResult_ = true;
    out.ok = true;

    last_ = out;

    scheduleRelayout();
    return true;
}

// Собирает для ядра копию текущей сети. Нумерация рёбер – как в compute(): номер = индекс в edgeList()
bool GraphScene::buildAnalysisNetwork(core::FlowNetwork& net, QVector<int>& edgeSceneIds, QString* err) const
{
    QStringList errs, warns;
    collectIssues(errs, warns);
    if (!errs.isEmpty()) {
        if (err) *err = errs.first();
        return false;
    }


    edgeSceneIds.clear();
    for (NodeItem* n : nodeList()) {
        if (n->isFailed()) continue;               // отказавший узел в анализе не участвует
        net.addNode(n->id());
        if (n->role() == NodeRole::Source) net.setSource(n->id());
        if (n->role() == NodeRole::Sink)   net.setSink(n->id());
    }
    int k = 0;
    for (EdgeItem* e : edgeList()) {
        if (e->inactive()) continue;
        net.addEdge(k++, e->from()->id(), e->to()->id(), e->capacity(), false);
        edgeSceneIds.append(e->id());              // номер в ядре = индекс в этом списке
    }
    return true;
}


QGraphicsItem* GraphScene::findElement(bool isNode, int id) const
{
    if (isNode) {
        for (NodeItem* n : nodeList())
            if (n->id() == id) return n;
    } else {
        for (EdgeItem* e : edgeList())
            if (e->id() == id) return e;
    }
    return nullptr;
}

// Показать состояние после k шагов. k = 0 – поток нулевой; 1…n – после k-го пути (он подсвечен);
// k = n + 1 – итоговый результат с минимальным разрезом
void GraphScene::showStep(int k)
{
    if (!hasResult_) return;
    const int n = last_.steps.size();
    k = qBound(0, k, n + 1);
    const bool fin = (k == n + 1);

    QHash<int, qint64> flow;
    QSet<int> cut, onPath;
    if (fin) {
        for (const ResultRow& r : std::as_const(last_.rows)) {
            flow.insert(r.edgeId, r.flow);
            if (r.inCut) cut.insert(r.edgeId);
        }
    } else {
        for (int i = 0; i < k; ++i) {
            const StepRow& st = last_.steps[i];
            for (int j = 0; j < st.edgeIds.size(); ++j)
                flow[st.edgeIds[j]] += st.reverse[j] ? -st.bottleneck : st.bottleneck;
        }
        if (k >= 1)
            for (int id : std::as_const(last_.steps[k - 1].edgeIds)) onPath.insert(id);
    }
    for (EdgeItem* e : edgeList()) {
        e->setResult(flow.value(e->id(), 0), cut.contains(e->id()));
        e->setPathHighlight(onPath.contains(e->id()));
    }
    scheduleRelayout();
}

// Обработка мыши и переключение инструментов

void GraphScene::setTool(Tool t)
{
    cancelEdgeDrag();
    tool_ = t;
    switch (t) {
    case Tool::Select:
        emit statusMessage(QStringLiteral("Выбор: перетаскивайте узлы, выделяйте рамкой, двойной щелчок по ребру – пропускная способность."));
        break;
    case Tool::AddNode:
        emit statusMessage(QStringLiteral("Узел: щёлкните по свободному месту холста."));
        break;
    case Tool::AddEdge:
        emit statusMessage(QStringLiteral("Ребро: зажмите кнопку на узле-начале и отпустите на узле-конце."));
        break;
    }
}

void GraphScene::cancelEdgeDrag()
{
    if (tempLine_) { removeItem(tempLine_); delete tempLine_; tempLine_ = nullptr; }
    edgeFrom_ = nullptr;
}

void GraphScene::mousePressEvent(QGraphicsSceneMouseEvent* ev)
{
    if (ev->button() == Qt::LeftButton) {
        if (tool_ == Tool::AddNode) {
            const QPointF p = ev->scenePos();
            if (isPlaceFree(p))
                addNode(p);
            else
                emit statusMessage(QStringLiteral("Здесь занято: узел нельзя ставить так близко к другому."));
            ev->accept();
            return;
        }
        if (tool_ == Tool::AddEdge) {
            if (NodeItem* n = nodeAt(ev->scenePos())) {
                edgeFrom_ = n;
                tempLine_ = addLine(QLineF(n->pos(), ev->scenePos()),
                                    QPen(QColor(90, 90, 90), 1.5, Qt::DashLine));
                tempLine_->setZValue(10);
            }
            ev->accept();
            return;
        }
    }
    QGraphicsScene::mousePressEvent(ev);
}

void GraphScene::mouseMoveEvent(QGraphicsSceneMouseEvent* ev)
{
    if (edgeFrom_ && tempLine_) {
        tempLine_->setLine(QLineF(edgeFrom_->pos(), ev->scenePos()));
        ev->accept();
        return;
    }
    QGraphicsScene::mouseMoveEvent(ev);
}

void GraphScene::mouseReleaseEvent(QGraphicsSceneMouseEvent* ev)
{
    if (tool_ == Tool::AddEdge && edgeFrom_ && ev->button() == Qt::LeftButton) {
        NodeItem* from = edgeFrom_;
        NodeItem* to = nodeAt(ev->scenePos());
        cancelEdgeDrag();
        if (to && to != from) {
            QString why;
            if (!canAddEdge(from, to, &why)) {
                emit statusMessage(why);
            } else {
                int cap = 0;
                if (uih::getInt(dialogParent(), QStringLiteral("Новое ребро %1 → %2").arg(from->id()).arg(to->id()),
                                QStringLiteral("Пропускная способность (1 … 1 000 000):"), 10, 1, kMaxCap, cap)) {
                    addEdge(from, to, cap);
                    emit statusMessage(QStringLiteral("Ребро %1 → %2 добавлено.").arg(from->id()).arg(to->id()));
                }
            }
        }
        ev->accept();
        return;
    }
    QGraphicsScene::mouseReleaseEvent(ev);
    if (ev->button() == Qt::LeftButton) recordHistory(QStringLiteral("Перемещение"));
}