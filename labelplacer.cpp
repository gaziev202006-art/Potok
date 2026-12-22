#include "labelplacer.h"

#include <QLineF>
#include <algorithm>
#include <cmath>
#include <limits>

namespace viz {
namespace {

struct Candidate {
    QRectF rect;
    double staticCost = 0;   // штраф, не зависящий от выбора других подписей
    bool beside = false;
};

QRectF boundsOf(const QVector<QPointF>& pts)
{
    double x0 = pts[0].x(), x1 = x0, y0 = pts[0].y(), y1 = y0;
    for (const QPointF& p : pts) {
        x0 = std::min(x0, p.x()); x1 = std::max(x1, p.x());
        y0 = std::min(y0, p.y()); y1 = std::max(y1, p.y());
    }
    return QRectF(x0 - 1, y0 - 1, x1 - x0 + 2, y1 - y0 + 2);   // +1 px: не вырожденный
}

bool segmentHitsRect(const QLineF& s, const QRectF& r)
{
    if (r.contains(s.p1()) || r.contains(s.p2())) return true;
    const QLineF sides[4] = {
        QLineF(r.topLeft(),     r.topRight()),
        QLineF(r.topRight(),    r.bottomRight()),
        QLineF(r.bottomRight(), r.bottomLeft()),
        QLineF(r.bottomLeft(),  r.topLeft())};
    QPointF ip;
    for (const QLineF& e : sides)
        if (s.intersects(e, &ip) == QLineF::BoundedIntersection) return true;
    return false;
}

bool pathHitsRect(const QVector<QPointF>& path, const QRectF& r)
{
    for (int k = 1; k < path.size(); ++k)
        if (segmentHitsRect(QLineF(path[k - 1], path[k]), r)) return true;
    return false;
}

} // namespace

std::vector<LabelPlacement> LabelPlacer::place(const std::vector<LabelRequest>& reqs,
                                               const std::vector<QRectF>& obstacles) const
{
    const int n = int(reqs.size());
    std::vector<LabelPlacement> out(n);
    std::vector<QRectF> bounds(n);
    std::vector<std::vector<Candidate>> cands(n);

    for (int i = 0; i < n; ++i) {
        out[i].edgeId = reqs[i].edgeId;
        if (reqs[i].path.size() >= 2) bounds[i] = boundsOf(reqs[i].path);
    }

    static const double kFrac[] = {0.5, 0.42, 0.58, 0.34, 0.66, 0.26, 0.74};
    static const int    kSide[] = {0, 1, -1};     // 0 – на линии, ±1 – по разные стороны
    const double gap = params.gap;

    // Сбор кандидатов и расчёт их статического штрафа
    for (int i = 0; i < n; ++i) {
        const LabelRequest& rq = reqs[i];
        if (rq.path.size() < 2) { out[i].ok = false; continue; }

        QVector<double> cum(rq.path.size(), 0.0);   // накопленная длина вдоль ломаной
        for (int k = 1; k < rq.path.size(); ++k)
            cum[k] = cum[k - 1] + QLineF(rq.path[k - 1], rq.path[k]).length();
        const double L = cum.back();
        double lo = rq.startClip, hi = L - rq.endClip;
        const bool degenerate = hi < lo;            // ребро слишком короткое – берём середину
        const double hw = rq.size.width() / 2, hh = rq.size.height() / 2;

        for (double f : kFrac) {
            const double s = degenerate ? L / 2 : lo + (hi - lo) * f;
            int k = 1;
            while (k < cum.size() - 1 && cum[k] < s) ++k;
            const QLineF seg(rq.path[k - 1], rq.path[k]);
            const double len = std::max(seg.length(), 1e-9);
            const double u = std::clamp((s - cum[k - 1]) / len, 0.0, 1.0);
            const QPointF p = seg.pointAt(u);
            const QPointF t(seg.dx() / len, seg.dy() / len);   // касательная
            const QPointF nrm(-t.y(), t.x());                  // нормаль
            // на сколько сдвинуть центр, чтобы плашка (прямоугольник) не касалась линии
            const double support = std::abs(nrm.x()) * hw + std::abs(nrm.y()) * hh + gap;

            for (int side : kSide) {
                Candidate c;
                c.beside = (side != 0);
                const QPointF ctr = p + nrm * (side * support);
                c.rect = QRectF(ctr.x() - hw, ctr.y() - hh, rq.size.width(), rq.size.height());
                const QRectF infl = c.rect.adjusted(-gap, -gap, gap, gap);

                double cost = params.wOffCenter * std::abs(f - 0.5) * 2.0
                            + (c.beside ? params.wBeside : 0.0);
                for (const QRectF& ob : obstacles)
                    if (infl.intersects(ob)) cost += params.wOverlapNode;
                for (int j = 0; j < n; ++j) {
                    if (j == i || reqs[j].path.size() < 2) continue;
                    if (!bounds[j].intersects(infl)) continue;
                    if (pathHitsRect(reqs[j].path, infl)) cost += params.wCrossEdge;
                }
                if (c.beside && pathHitsRect(rq.path, c.rect)) cost += params.wCrossEdge; // изгиб своей кривой
                c.staticCost = cost;
                cands[i].push_back(c);
            }
        }
    }

    // Жадный выбор позиций и локальное улучшение
    std::vector<int> chosen(n, -1);

    auto dynamicCost = [&](int i, const Candidate& c) {
        const QRectF infl = c.rect.adjusted(-gap / 2, -gap / 2, gap / 2, gap / 2);
        double d = 0;
        for (int j = 0; j < n; ++j) {
            if (j == i || chosen[j] < 0) continue;
            if (infl.intersects(cands[j][chosen[j]].rect)) d += params.wOverlapLabel;
        }
        return d;
    };
    auto pickBest = [&](int i) {
        int best = chosen[i];
        double bestCost = best >= 0 ? cands[i][best].staticCost + dynamicCost(i, cands[i][best])
                                    : std::numeric_limits<double>::infinity();
        for (int k = 0; k < int(cands[i].size()); ++k) {
            const double c = cands[i][k].staticCost + dynamicCost(i, cands[i][k]);
            if (c < bestCost - 1e-9) { bestCost = c; best = k; }   // строго лучше – иначе не дёргаем
        }
        return best;
    };

    std::vector<int> order, freeCount(n, 0);
    for (int i = 0; i < n; ++i) {
        if (cands[i].empty()) continue;
        order.push_back(i);
        for (const Candidate& c : cands[i])
            if (c.staticCost < params.wOverlapNode) ++freeCount[i];
    }
    // сначала самые стеснённые: у них меньше всего допустимых вариантов
    std::sort(order.begin(), order.end(), [&](int a, int b) { return freeCount[a] < freeCount[b]; });

    for (int i : order) chosen[i] = pickBest(i);
    for (int pass = 0; pass < params.passes; ++pass) {
        bool changed = false;
        for (int i : order) {
            const int b = pickBest(i);
            if (b != chosen[i]) { chosen[i] = b; changed = true; }
        }
        if (!changed) break;
    }

    // Запись итоговых позиций подписей
    for (int i : order) {
        const Candidate& c = cands[i][chosen[i]];
        out[i].center = c.rect.center();
        out[i].beside = c.beside;
        out[i].ok = c.staticCost < params.wOverlapNode && dynamicCost(i, c) == 0.0;
    }
    return out;
}

} // namespace viz