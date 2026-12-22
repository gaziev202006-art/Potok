#pragma once
#include <QGraphicsItem>
#include <QPainterPath>
#include <QPolygonF>
#include <QSizeF>
#include <QVector>

class NodeItem;

class EdgeItem : public QGraphicsItem
{
public:
    enum { Type = UserType + 2 };

    EdgeItem(int id, NodeItem* from, NodeItem* to, int capacity);

    int id() const { return id_; }
    NodeItem* from() const { return from_; }
    NodeItem* to() const { return to_; }
    int capacity() const { return cap_; }
    void setCapacity(int c);
    void reverse();
    void detach();                       // убрать себя из списков узлов (перед удалением)

    void setFailed(bool on);             // имитация отказа самого ребра
    bool isFailed() const { return failed_; }
    bool inactive() const;               // не работает: отказало ребро или любой из его узлов

    void setResult(qint64 flow, bool inCut);
    void clearResult();
    void setCutVisible(bool on);
    bool hasResult() const { return hasResult_; }
    void setPathHighlight(bool on);      // подсветка текущего пути в пошаговом режиме
    qint64 flow() const { return flow_; }

    void rebuild();                      // пересчитать геометрию (подпись возвращается на середину)

    // для размещения подписей (LabelPlacer)
    QVector<QPointF> polyline() const;   // ломаная ребра в координатах сцены
    QSizeF labelSize() const { return labelRect_.size(); }
    void setLabelCenter(const QPointF& c);   // поставить плашку подписи в заданный центр

    int type() const override { return Type; }
    QRectF boundingRect() const override;
    QPainterPath shape() const override;
    void paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*) override;

protected:
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent* e) override;

private:
    void styleFor(QColor& color, qreal& width) const;
    QString labelText() const;

    int id_;
    NodeItem* from_;
    NodeItem* to_;
    int cap_;
    qint64 flow_ = 0;
    bool hasResult_ = false;
    bool inCut_ = false;
    bool cutVisible_ = true;
    bool pathHl_ = false;                // ребро входит в подсвеченный путь
    bool failed_ = false;
    qreal labelT_ = 0.5;                 // положение подписи по умолчанию (0..1)

    bool valid_ = false;
    bool curved_ = false;                // ребро нарисовано дугой (есть встречное)
    QPainterPath path_;                  // от границы узла до острия
    QPainterPath linePath_;              // до основания наконечника
    QPolygonF arrow_;
    QRectF labelRect_;
};