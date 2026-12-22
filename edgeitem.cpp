#include "edgeitem.h"

#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPathStroker>
#include <cmath>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsScene>
#include <QLineF>

#include "graphscene.h"
#include "nodeitem.h"

namespace {
QPointF unit(const QPointF& v)
{
    const qreal l = std::hypot(v.x(), v.y());
    return l > 1e-9 ? v / l : QPointF(1, 0);
}
QFont labelFont()
{
    QFont f;
    f.setPointSizeF(9);
    return f;
}
} // namespace

namespace {
// Ищет чужой узел, мешающий прямому ребру a→b. Если такой есть, возвращает true и
// опорную точку ctrl квадратичной кривой, которая огибает узел с зазором
bool bypassControl(QGraphicsScene* sc, const NodeItem* from, const NodeItem* to,
                   const QPointF& a, const QPointF& b, QPointF& ctrl)
{
    if (!sc) return false;                       // ребро ещё не добавлено в сцену
    const QPointF d = b - a;
    const qreal len = std::hypot(d.x(), d.y());
    if (len < 1e-6) return false;
    const QPointF u = d / len;
    const QPointF n(-u.y(), u.x());
    const qreal clear = NodeItem::Radius + 14;   // желаемый зазор от центра чужого узла до линии

    QVector<QPointF> centers;
    const QRectF box = QRectF(a, b).normalized().adjusted(-200, -200, 200, 200);
    for (QGraphicsItem* it : sc->items(box, Qt::IntersectsItemBoundingRect)) {
        auto* o = qgraphicsitem_cast<NodeItem*>(it);
        if (o && o != from && o != to) centers << o->pos();
    }

    // ближайший к отрезку узел, который ближе допустимого
    bool found = false;
    qreal bestDist = clear, bestT = 0.5, bestS = 0;
    for (const QPointF& c : centers) {
        const QPointF v = c - a;
        const qreal t = qBound<qreal>(0.0, QPointF::dotProduct(v, u) / len, 1.0);
        const qreal dist = std::hypot(v.x() - d.x() * t, v.y() - d.y() * t);
        if (dist < bestDist) {
            found = true; bestDist = dist; bestT = t; bestS = QPointF::dotProduct(v, n);
        }
    }
    if (!found) return false;

    // Отклонение квадратичной кривой от хорды в точке t равно 2·t·(1−t)·h (h – смещение опорной точки)
    const qreal t = qBound<qreal>(0.12, bestT, 0.88);
    const qreal k = 2 * t * (1 - t);
    const QPointF mid = (a + b) / 2.0;
    const int side = bestS >= 0 ? -1 : 1;                       // уходим в сторону, противоположную узлу
    const qreal h1 = qMin<qreal>((clear - std::abs(bestS)) / k, 260.0);
    const qreal h2 = qMin<qreal>((clear + std::abs(bestS)) / k, 260.0);
    const QPointF c1 = mid + n * (side * h1);
    const QPointF c2 = mid - n * (side * h2);

    auto isFree = [&](const QPointF& cp) {          // кривая не задевает ни один узел рядом
        for (int i = 1; i < 24; ++i) {
            const qreal s = i / 24.0, w = 1 - s;
            const QPointF p = w * w * a + 2 * w * s * cp + s * s * b;
            for (const QPointF& c : centers)
                if (QLineF(p, c).length() < NodeItem::Radius + 10) return false;
        }
        return true;
    };
    ctrl = isFree(c1) ? c1 : (isFree(c2) ? c2 : c1);
    return true;
}
} // namespace

EdgeItem::EdgeItem(int id, NodeItem* from, NodeItem* to, int capacity)
    : id_(id), from_(from), to_(to), cap_(capacity)
{
    setFlag(ItemIsSelectable);
    setZValue(1);
    from_->addEdge(this);
    to_->addEdge(this);
    rebuild();
}

void EdgeItem::detach()
{
    from_->removeEdge(this);
    to_->removeEdge(this);
}

void EdgeItem::setCapacity(int c) { cap_ = c; rebuild(); }
void EdgeItem::reverse() { std::swap(from_, to_); rebuild(); }

void EdgeItem::setFailed(bool on)
{
    if (failed_ == on) return;
    failed_ = on;
    rebuild();
}


bool EdgeItem::inactive() const
{
    return failed_ || from_->isFailed() || to_->isFailed();
}

void EdgeItem::setResult(qint64 flow, bool inCut)
{
    hasResult_ = true;
    flow_ = flow;
    inCut_ = inCut;
    rebuild();
}

void EdgeItem::clearResult()
{
    hasResult_ = false;
    flow_ = 0;
    inCut_ = false;
    pathHl_ = false;
    rebuild();
}

void EdgeItem::setPathHighlight(bool on)
{
    if (pathHl_ == on) return;
    pathHl_ = on;
    update();
}

void EdgeItem::setCutVisible(bool on)
{
    cutVisible_ = on;
    update();
}

QString EdgeItem::labelText() const
{
    if (inactive()) return QStringLiteral("× %1").arg(cap_);     // отключено: поток не показываем
    return hasResult_ ? QStringLiteral("%1 / %2").arg(flow_).arg(cap_)
                      : QString::number(cap_);
}

// Цвет и толщина: 0 – тонкая серая; частично – зелёная (толще при большей доле); насыщено – толстая оранжево-красная
void EdgeItem::styleFor(QColor& color, qreal& width) const
{
    if (inactive()) { color = QColor(165, 165, 165); width = 1.5; return; }
    if (!hasResult_ || flow_ <= 0) { color = QColor(120, 120, 120); width = 1.6; return; }
    if (flow_ >= cap_)             { color = QColor(220, 80, 20);   width = 4.2; return; }
    const qreal ratio = qreal(flow_) / qreal(cap_);
    color = QColor(30, 140, 110);
    width = 1.8 + 2.4 * ratio;
}

void EdgeItem::rebuild()
{
    const QPointF a = from_->pos(), b = to_->pos();
    const QPointF d = b - a;
    const qreal len = std::hypot(d.x(), d.y());
    const qreal R = NodeItem::Radius + 1.0;
    const qreal gap = len - 2 * R;                 // зазор между границами узлов

    // 1. Всё, что требует запроса к сцене, считаем ДО prepareGeometryChange():
    //    иначе сцена перестроит свой индекс, пока геометрия ребра «в полёте», и индекс будет испорчен
    bool counter = false;
    bool bypass = false;
    QPointF ctrl;
    if (gap >= 6) {
        for (EdgeItem* e : to_->edges())
            if (e != this && e->from_ == to_ && e->to_ == from_) { counter = true; break; }
        if (!counter) bypass = bypassControl(scene(), from_, to_, a, b, ctrl);
    }

    // 2. Теперь можно менять геометрию
    prepareGeometryChange();
    path_ = QPainterPath();
    linePath_ = QPainterPath();
    arrow_.clear();
    labelRect_ = QRectF();
    valid_ = false;

    if (gap < 6) { update(); return; }             // узлы почти соприкасаются – рисовать нечего

    const bool arc = counter || bypass;

    QColor color; qreal width;
    styleFor(color, width);
    const qreal fullArrow = 9 + 1.5 * width;
    const qreal arrowLen = qMin(fullArrow, gap * 0.6);       // на коротком ребре наконечник уменьшается
    const qreal arrowHalf = (3.5 + 0.9 * width) * (arrowLen / fullArrow);

    QPointF start, end, tangent;
    if (arc) {
        if (counter) {
            const QPointF n(d.y() / len, -d.x() / len);
            ctrl = (a + b) / 2.0 + n * 60.0;
        }
        start = a + unit(ctrl - a) * R;
        end = b - unit(b - ctrl) * R;
        tangent = unit(b - ctrl);
    } else {
        const QPointF u = d / len;
        start = a + u * R;
        end = b - u * R;
        tangent = u;
    }
    const QPointF lineEnd = end - tangent * arrowLen;   // линия кончается у основания наконечника

    path_ = QPainterPath(start);
    linePath_ = QPainterPath(start);
    if (arc) { path_.quadTo(ctrl, end); linePath_.quadTo(ctrl, lineEnd); }
    else     { path_.lineTo(end);       linePath_.lineTo(lineEnd); }

    const QPointF nrm(-tangent.y(), tangent.x());
    arrow_ << end << (lineEnd + nrm * arrowHalf) << (lineEnd - nrm * arrowHalf);

    const QFontMetricsF fm(labelFont());
    const QSizeF sz(fm.horizontalAdvance(labelText()) + 10, fm.height() + 4);
    const QPointF c = path_.pointAtPercent(labelT_);
    labelRect_ = QRectF(c.x() - sz.width() / 2, c.y() - sz.height() / 2, sz.width(), sz.height());

    curved_ = arc;
    valid_ = true;
    update();
}

QRectF EdgeItem::boundingRect() const
{
    if (!valid_) return QRectF();
    return path_.boundingRect().united(labelRect_).adjusted(-14, -14, 14, 14);
}

QPainterPath EdgeItem::shape() const
{
    QPainterPath s;
    if (!valid_) return s;
    QPainterPathStroker st;
    st.setWidth(12);
    s = st.createStroke(path_);
    s.addPolygon(arrow_);
    s.addRect(labelRect_);
    return s;
}

void EdgeItem::paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*)
{
    if (!valid_) return;
    p->setRenderHint(QPainter::Antialiasing);

    QColor color; qreal width;
    styleFor(color, width);
    const bool cut = cutVisible_ && inCut_ && hasResult_;

    p->setBrush(Qt::NoBrush);
    if (cut) {   // синее свечение ПОД линией: не портит цвет насыщения и не закрывает подпись
        const QPen glow(QColor(40, 110, 255, 95), width + 9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p->setPen(glow);
        p->drawPath(linePath_);
        p->drawPolygon(arrow_);
    }

    if (pathHl_) {   // текущий увеличивающий путь
    const QPen hl(QColor(180, 40, 200, 140), width + 8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p->setPen(hl);
        p->drawPath(linePath_);
        p->drawPolygon(arrow_);
    }

    if (isSelected()) {
        const QPen sel(QColor(255, 200, 0, 150), width + 7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p->setPen(sel);
        p->drawPath(linePath_);
        p->drawPolygon(arrow_);
    }

    p->setPen(QPen(color, width, inactive() ? Qt::DashLine : Qt::SolidLine, Qt::FlatCap));
    p->drawPath(linePath_);
    p->setPen(Qt::NoPen);
    p->setBrush(color);
    p->drawPolygon(arrow_);

    // Подпись «поток / пропускная способность» на белой плашке
    p->setFont(labelFont());
    p->setBrush(QColor(255, 255, 255, 235));
    QColor frame(150, 150, 150);
    qreal fw = 1.0;
    if (cut) { frame = QColor(40, 110, 255); fw = 1.6; }
    if (pathHl_) { frame = QColor(170, 30, 190); fw = 1.8; }
    if (isSelected()) { frame = QColor(230, 160, 0); fw = 1.6; }
    p->setPen(QPen(frame, fw));
    p->drawRoundedRect(labelRect_, 4, 4);
    p->setPen(inactive() ? QColor(130, 130, 130) : QColor(Qt::black));
    p->drawText(labelRect_, Qt::AlignCenter, labelText());
}

void EdgeItem::mouseDoubleClickEvent(QGraphicsSceneMouseEvent* e)
{
    if (auto* s = qobject_cast<GraphScene*>(scene()))
        s->editCapacityOf(this);
    e->accept();
}

QVector<QPointF> EdgeItem::polyline() const
{
    QVector<QPointF> pts;
    if (!valid_) return pts;
    if (!curved_) {                          // прямое ребро – две точки
        pts << path_.pointAtPercent(0.0) << path_.pointAtPercent(1.0);
        return pts;
    }
    constexpr int N = 16;                    // дуга – 17 точек
    for (int i = 0; i <= N; ++i) pts << path_.pointAtPercent(qreal(i) / N);
    return pts;
}

void EdgeItem::setLabelCenter(const QPointF& c)
{
    if (!valid_) return;
    const QRectF r(c.x() - labelRect_.width() / 2, c.y() - labelRect_.height() / 2,
                   labelRect_.width(), labelRect_.height());
    if (r == labelRect_) return;
    prepareGeometryChange();
    labelRect_ = r;
    update();
}