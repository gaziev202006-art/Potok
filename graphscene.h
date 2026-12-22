#pragma once
#include <QGraphicsScene>
#include <QStringList>
#include <QVector>

#include "edgeitem.h"
#include "nodeitem.h"
#include "core/flownetwork.h"

class QGraphicsLineItem;
class QWidget;
class QUndoStack;
class QTimer;

namespace io { struct CsvImportResult; }

struct ResultRow {
    int edgeId = 0;
    int from = 0;
    int to = 0;
    qint64 flow = 0;
    qint64 capacity = 0;
    bool inCut = false;
    bool failed = false;            // ребро отключено (отказ ребра или его узла)
};

struct StepRow {                    // один увеличивающий путь
    QVector<int> edgeIds;           // id рёбер сцены по порядку пути
    QVector<bool> reverse;          // true – ребро пройдено против направления
    qint64 bottleneck = 0;
    qint64 totalAfter = 0;
};

struct ResultSummary {
    bool ok = false;
    QString error;
    QString algorithm;
    qint64 maxFlow = 0;
    qint64 cutCapacity = 0;
    int cutEdgeCount = 0;
    double elapsedMs = 0;
    QVector<ResultRow> rows;
    QVector<StepRow> steps;
};

class GraphScene : public QGraphicsScene
{
    Q_OBJECT
public:
    enum class Tool { Select, AddNode, AddEdge };

    explicit GraphScene(QObject* parent = nullptr);

    void setTool(Tool t);
    Tool tool() const { return tool_; }

    NodeItem* addNode(const QPointF& pos, int id = -1);
    EdgeItem* addEdge(NodeItem* a, NodeItem* b, int capacity, int id = -1);
    bool canAddEdge(NodeItem* a, NodeItem* b, QString* why) const;
    bool isPlaceFree(const QPointF& pos) const;   // можно ли поставить новый узел в эту точку

    void removeSelected();
    void reverseSelected();
    void editSelectedCapacity();
    void editCapacityOf(EdgeItem* e);
    void assignRole(NodeRole role);
    void toggleFailedSelected();    // отключить / вернуть в работу выделенные элементы
    void restoreAllFailed();        // вернуть в работу всё
    void clearAll();

    void selectionCounts(int& nodes, int& edges) const;
    int nodeCount() const;
    int edgeCount() const;

    bool saveJson(const QString& path, QString* err) const;
    bool loadJson(const QString& path, QString* err);

    // Создаёт сеть из списка рёбер (CSV): раскладка слоями, исток/сток по возможности автоматически
    // Возвращает true, если исток и сток назначены автоматически
    bool importEdgeList(const io::CsvImportResult& data);

    void collectIssues(QStringList& errors, QStringList& warnings) const;
    bool compute(int algorithmIndex, ResultSummary& out);
    // Копия сети для анализа устойчивости. net – пустая сеть. edgeSceneIds[i] – id ребра на сцене,
    // у которого в ядре номер i. Возвращает false (и текст в err), если исток или сток не назначены
    bool buildAnalysisNetwork(core::FlowNetwork& net, QVector<int>& edgeSceneIds, QString* err) const;
    QGraphicsItem* findElement(bool isNode, int id) const;   // узел или ребро по id на сцене
    void showStep(int k);   // состояние после k шагов; k = число шагов + 1 – итог с разрезом
    void clearResult();
    void setShowCut(bool on);

    void nodeMoved();   // вызывается узлом при перемещении
    void relayoutLabels();

    const ResultSummary* lastResult() const { return hasResult_ ? &last_ : nullptr; }

    // История изменений для отмены и повтора
    struct NodeState { int id = 0; NodeRole role = NodeRole::Intermediate; QPointF pos; bool failed = false; };
    struct EdgeState { int id = 0; int from = 0; int to = 0; int cap = 0; bool failed = false; };
    struct Snapshot {
        QVector<NodeState> nodes;      // отсортированы по id
        QVector<EdgeState> edges;      // отсортированы по id
        int nextNodeId = 1;
        int nextEdgeId = 1;
    };
    QUndoStack* undoStack() const { return undo_; }
    void applySnapshot(const Snapshot& s);   // вызывается командами отмены/повтора

signals:
    void statusMessage(const QString& text);
    void resultInvalidated();
    void modified();
    void structureChanged();
    void cleared();

protected:
    void mousePressEvent(QGraphicsSceneMouseEvent* ev) override;
    void mouseMoveEvent(QGraphicsSceneMouseEvent* ev) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent* ev) override;

private:
    QVector<NodeItem*> nodeList() const;
    QVector<EdgeItem*> edgeList() const;
    NodeItem* nodeAt(const QPointF& p) const;
    QWidget* dialogParent() const;

    void structureEdited(const QString& what = QString());
    Snapshot takeSnapshot() const;
    void recordHistory(const QString& text);
    void resetHistory();
    static bool sameTopology(const Snapshot& a, const Snapshot& b);
    static bool sameState(const Snapshot& a, const Snapshot& b);

    void cancelEdgeDrag();
    void askCapacity(const QList<EdgeItem*>& list);

    Tool tool_ = Tool::Select;
    int nextNodeId_ = 1;
    int nextEdgeId_ = 1;
    bool showCut_ = true;
    bool hasResult_ = false;
    bool batch_ = false;               // пакетное изменение: сигналы откладываются
    NodeItem* edgeFrom_ = nullptr;
    QGraphicsLineItem* tempLine_ = nullptr;

    QUndoStack* undo_ = nullptr;
    Snapshot current_;                 // последнее зафиксированное состояние

    ResultSummary last_;

    void scheduleRelayout();           // отложенный (100 мс) пересчёт положения подписей
    QTimer* labelTimer_ = nullptr;
};