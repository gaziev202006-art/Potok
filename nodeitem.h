#pragma once
#include <QGraphicsItem>
#include <QList>

class EdgeItem;

enum class NodeRole { Intermediate, Source, Sink };

class NodeItem : public QGraphicsItem
{
public:
    enum { Type = UserType + 1 };
    static constexpr qreal Radius = 22.0;
    static constexpr qreal MinGap = 30.0;                              // минимальный зазор между краями узлов
    static constexpr qreal MinCenterDistance = 2 * Radius + MinGap;    // то же, между центрами

    explicit NodeItem(int id);

    int id() const { return id_; }
    NodeRole role() const { return role_; }
    void setRole(NodeRole r);

    bool isFailed() const { return failed_; }
    void setFailed(bool on);             // имитация отказа узла (отключает и его рёбра)

    void addEdge(EdgeItem* e) { edges_.append(e); }
    void removeEdge(EdgeItem* e) { edges_.removeOne(e); }
    const QList<EdgeItem*>& edges() const { return edges_; }

    int type() const override { return Type; }
    QRectF boundingRect() const override;
    QPainterPath shape() const override;
    void paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*) override;

protected:
    QVariant itemChange(GraphicsItemChange change, const QVariant& value) override;

private:
    int id_;
    NodeRole role_ = NodeRole::Intermediate;
    bool failed_ = false;
    QList<EdgeItem*> edges_;
};