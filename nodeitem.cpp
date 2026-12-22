#include "nodeitem.h"

#include <QFont>
#include <QPainter>
#include <QGraphicsScene>
#include <QGuiApplication>
#include <cmath>

#include "edgeitem.h"
#include "graphscene.h"


NodeItem::NodeItem(int id) : id_(id)
{
    setFlags(ItemIsSelectable | ItemIsMovable | ItemSendsGeometryChanges);
    setZValue(3);
}

void NodeItem::setRole(NodeRole r)
{
    role_ = r;
    update();
}

void NodeItem::setFailed(bool on)
{
    if (failed_ == on) return;
    failed_ = on;
    update();
    for (EdgeItem* e : std::as_const(edges_)) e->rebuild();   // рёбра узла меняют вид
}

QRectF NodeItem::boundingRect() const
{
    const qreal r = Radius + 4;
    return QRectF(-r - 14, -r, 2 * (r + 14), 2 * r + 22);
}

QPainterPath NodeItem::shape() const
{
    QPainterPath p;
    p.addEllipse(QPointF(0, 0), Radius, Radius);
    return p;
}

void NodeItem::paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*)
{
    p->setRenderHint(QPainter::Antialiasing);


    QColor fill(232, 238, 250), border(70, 90, 140);
    if (role_ == NodeRole::Source) { fill = QColor(204, 236, 204); border = QColor(40, 130, 60); }
    if (role_ == NodeRole::Sink)   { fill = QColor(246, 212, 212); border = QColor(170, 50, 50); }
    if (failed_)                   { fill = QColor(228, 228, 228); border = QColor(140, 140, 140); }


    const bool sel = isSelected();
    p->setPen(QPen(sel ? QColor(255, 160, 0) : border, sel ? 3.5 : 2.0,
                   (failed_ && !sel) ? Qt::DashLine : Qt::SolidLine));
    p->setBrush(fill);
    p->drawEllipse(QPointF(0, 0), Radius, Radius);


    if (failed_) {   // красный крест: узел отключён (имитация отказа)
        const qreal k = Radius * 0.62;
        p->setPen(QPen(QColor(200, 50, 50), 2.5, Qt::SolidLine, Qt::RoundCap));
        p->drawLine(QPointF(-k, -k), QPointF(k, k));
        p->drawLine(QPointF(-k, k), QPointF(k, -k));
    }


    QFont f = p->font();
    f.setBold(true);
    f.setPointSize(10);
    p->setFont(f);
    p->setPen(failed_ ? QColor(110, 110, 110) : QColor(Qt::black));
    p->drawText(QRectF(-Radius, -Radius, 2 * Radius, 2 * Radius), Qt::AlignCenter,
                QString::number(id_));


    if (role_ != NodeRole::Intermediate) {
        QFont lf;
        lf.setPointSize(8);
        p->setFont(lf);
        const QRectF plate(-24, Radius + 2, 48, 16);
        p->setPen(QPen(border, 1));
        p->setBrush(QColor(255, 255, 255, 240));
        p->drawRoundedRect(plate, 3, 3);
        p->setPen(Qt::black);
        p->drawText(plate, Qt::AlignCenter,
                    role_ == NodeRole::Source ? QStringLiteral("Исток") : QStringLiteral("Сток"));
    }
}

QVariant NodeItem::itemChange(GraphicsItemChange change, const QVariant& value)
{
    // Ограничение действует только при перетаскивании мышью: загрузка файла и отмена
    // (Ctrl+Z) расставляют узлы как записано и ничего не «поправляют»
    if (change == ItemPositionChange && scene() && (QGuiApplication::mouseButtons() & Qt::LeftButton)) {
        QPointF p = value.toPointF();
        const qreal minDist = MinCenterDistance;
        const QSizeF box(2 * minDist, 2 * minDist);
        for (int pass = 0; pass < 3; ++pass) {          // несколько проходов: рядом может быть несколько узлов
            bool moved = false;
            const QRectF area(QPointF(p.x() - minDist, p.y() - minDist), box);
            for (QGraphicsItem* it : scene()->items(area, Qt::IntersectsItemBoundingRect)) {
                auto* o = qgraphicsitem_cast<NodeItem*>(it);
                if (!o || o == this) continue;
                if (isSelected() && o->isSelected()) continue;   // выделенные узлы едут вместе, расстояние между ними не меняется
                const QPointF dv = p - o->pos();
                const qreal l = std::hypot(dv.x(), dv.y());
                if (l >= minDist) continue;
                const QPointF dir = l > 1e-6 ? dv / l : QPointF(1, 0);
                p = o->pos() + dir * minDist;
                moved = true;
            }
            if (!moved) break;
        }
        return p;
    }

    if (change == ItemPositionHasChanged) {
        for (EdgeItem* e : std::as_const(edges_))
            e->rebuild();
        if (auto* s = qobject_cast<GraphScene*>(scene()))
            s->nodeMoved();
    }
    return QGraphicsItem::itemChange(change, value);
}