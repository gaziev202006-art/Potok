#pragma once
// Холст: масштаб колесом, сдвиг средней кнопкой, автопрокрутка у края при перетаскивании узла,
// фон с необязательной сеткой
#include <QApplication>
#include <QColor>
#include <QCursor>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QScrollBar>
#include <QTimer>
#include <QVector>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

#include "nodeitem.h"

class GraphView : public QGraphicsView
{
    Q_OBJECT
public:
    explicit GraphView(QWidget* parent = nullptr) : QGraphicsView(parent)
    {
        setRenderHint(QPainter::Antialiasing);
        setDragMode(QGraphicsView::RubberBandDrag);
        setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
        setResizeAnchor(AnchorViewCenter);
        resetSceneRect();

        scrollTimer_.setInterval(25);
        connect(&scrollTimer_, &QTimer::timeout, this, &GraphView::autoScrollTick);
        scrollTimer_.start();
    }

    void attachScene(QGraphicsScene* s)
    {
        setScene(s);
        connect(s, &QGraphicsScene::changed, this, &GraphView::growSceneRect);
    }

    void resetView()               // для нового проекта
    {
        resetTransform();
        resetSceneRect();
        centerOn(0, 0);
    }

    // сетка
    bool gridVisible() const { return showGrid_; }
    void setGridVisible(bool on)
    {
        if (showGrid_ == on) return;
        showGrid_ = on;
        viewport()->update();
    }

public slots:
    void zoomIn()  { zoomBy(1.15, false); }
    void zoomOut() { zoomBy(1.0 / 1.15, false); }

    void fitAll()
    {
        if (!scene()) return;
        QRectF r = scene()->itemsBoundingRect();
        if (r.isNull()) { resetTransform(); centerOn(0, 0); return; }
        r.adjust(-40, -40, 40, 40);
        fitInView(r, Qt::KeepAspectRatio);
        if (transform().m11() > 1.5) {
            resetTransform();
            scale(1.5, 1.5);
            centerOn(r.center());
        }
    }

protected:
    void wheelEvent(QWheelEvent* e) override
    {
        zoomBy(e->angleDelta().y() > 0 ? 1.15 : 1.0 / 1.15, true);
        e->accept();
    }

    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button() == Qt::MiddleButton) {
            panning_ = true;
            panLast_ = e->position().toPoint();
            setCursor(Qt::ClosedHandCursor);
            e->accept();
            return;
        }
        QGraphicsView::mousePressEvent(e);
    }

    void mouseMoveEvent(QMouseEvent* e) override
    {
        if (panning_) {
            const QPoint p = e->position().toPoint();
            const QPoint d = p - panLast_;
            panLast_ = p;
            ensureRoomAround();
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() - d.x());
            verticalScrollBar()->setValue(verticalScrollBar()->value() - d.y());
            e->accept();
            return;
        }
        QGraphicsView::mouseMoveEvent(e);
    }

    void mouseReleaseEvent(QMouseEvent* e) override
    {
        if (panning_ && e->button() == Qt::MiddleButton) {
            panning_ = false;
            unsetCursor();
            e->accept();
            return;
        }
        QGraphicsView::mouseReleaseEvent(e);
    }

    // Фон: белый или клетчатый (флажок «Показывать сетку»)
    void drawBackground(QPainter* p, const QRectF& r) override
    {
        if (!showGrid_) {
            p->fillRect(r, Qt::white);
            return;
        }
        p->fillRect(r, QColor(250, 250, 252));

        const int step = 25;
        const bool showMinor = p->worldTransform().m11() >= 0.5;   // при сильном отдалении мелкую сетку не рисуем
        const qreal left = std::floor(r.left() / step) * step;
        const qreal top  = std::floor(r.top()  / step) * step;

        QVector<QLineF> minor, major;
        for (qreal x = left; x < r.right(); x += step) {
            const QLineF ln(x, r.top(), x, r.bottom());
            if (qRound(x / step) % 4 == 0) major.append(ln); else if (showMinor) minor.append(ln);
        }
        for (qreal y = top; y < r.bottom(); y += step) {
            const QLineF ln(r.left(), y, r.right(), y);
            if (qRound(y / step) % 4 == 0) major.append(ln); else if (showMinor) minor.append(ln);
        }
        p->setPen(QPen(QColor(226, 230, 238), 0));   // ширина 0 = линия в 1 px при любом масштабе
        p->drawLines(minor);
        p->setPen(QPen(QColor(204, 210, 224), 0));
        p->drawLines(major);
    }

private slots:
    void growSceneRect()           // сцена только растёт
    {
        if (!scene()) return;
        const QRectF items = scene()->itemsBoundingRect();
        if (items.isNull()) return;
        const QRectF want = items.adjusted(-300, -300, 300, 300);
        if (!sceneRect_.contains(want)) {
            sceneRect_ = sceneRect_.united(want);
            setSceneRect(sceneRect_);
        }
    }

    void autoScrollTick()
    {
        if (!scene() || !(QApplication::mouseButtons() & Qt::LeftButton)) return;
        QGraphicsItem* grab = scene()->mouseGrabberItem();
        if (!grab || grab->type() != NodeItem::Type) return;   // только при перетаскивании узла

        const QPoint p = viewport()->mapFromGlobal(QCursor::pos());
        const QRect r = viewport()->rect();
        constexpr int zone = 28, maxSpeed = 32;
        auto speed = [&](int pos, int lo, int hi) {
            if (pos < lo + zone) return -std::min(maxSpeed, maxSpeed * (lo + zone - pos) / zone);
            if (pos > hi - zone) return std::min(maxSpeed, maxSpeed * (pos - (hi - zone)) / zone);
            return 0;
        };
        const int dx = speed(p.x(), r.left(), r.right());
        const int dy = speed(p.y(), r.top(), r.bottom());
        if (!dx && !dy) return;

        ensureRoomAround();
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() + dx);
        verticalScrollBar()->setValue(verticalScrollBar()->value() + dy);

        // Синтетическое движение мыши, чтобы узел догонял курсор при прокрутке
        QMouseEvent ev(QEvent::MouseMove, QPointF(p), QPointF(QCursor::pos()),
                       Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(viewport(), &ev);
    }

private:
    void resetSceneRect()
    {
        sceneRect_ = QRectF(-600, -400, 1200, 800);
        setSceneRect(sceneRect_);
    }

    void ensureRoomAround()
    {
        const QRectF vis = mapToScene(viewport()->rect()).boundingRect();
        const QRectF want = vis.adjusted(-400, -400, 400, 400);
        if (!sceneRect_.contains(want)) {
            sceneRect_ = sceneRect_.united(want);
            setSceneRect(sceneRect_);
        }
    }

    void zoomBy(double factor, bool underMouse)
    {
        const double cur = transform().m11();
        const double target = std::clamp(cur * factor, 0.2, 3.0);
        factor = target / cur;
        setTransformationAnchor(underMouse ? AnchorUnderMouse : AnchorViewCenter);
        scale(factor, factor);
    }

    QTimer scrollTimer_;
    QRectF sceneRect_;
    bool panning_ = false;
    QPoint panLast_;
    bool showGrid_ = true;
};