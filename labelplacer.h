#pragma once
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QVector>
#include <vector>

namespace viz {

/// Запрос на размещение подписи одного ребра
struct LabelRequest {
    int edgeId = -1;
    QVector<QPointF> path;   // ломаная ребра в координатах сцены, от начала к концу
                             // (прямое ребро – 2 точки, кривую дискретизировать 12–16 точками)
    QSizeF size;             // размер плашки подписи
    double startClip = 0;    // отступ от начала ребра (радиус узла + запас)
    double endClip = 0;      // отступ от конца ребра (радиус узла + запас, под стрелку)
};

/// Результат: где поставить плашку
struct LabelPlacement {
    int edgeId = -1;
    QPointF center;          // центр плашки в координатах сцены
    bool beside = false;     // плашка сдвинута в сторону от линии ребра
    bool ok = true;          // false – наложения на узлы или другие подписи избежать не удалось
};

/// Эвристическое размещение подписей рёбер по функции штрафа
/// Для каждой подписи строится набор кандидатов (положения вдоль ребра × на линии / справа / слева),
/// затем жадный выбор (сначала самые стеснённые) и несколько проходов покоординатного улучшения
/// Точное оптимальное размещение NP-трудно, поэтому гарантируется минимизация штрафа,
/// а не полное отсутствие наложений
class LabelPlacer {
public:
    struct Params {
        double gap            = 3.0;     // минимальный зазор между плашкой и препятствием, px
        double wOverlapLabel  = 1000.0;  // штраф за наложение на другую подпись
        double wOverlapNode   = 1000.0;  // штраф за наложение на узел / плашку «Исток/Сток»
        double wCrossEdge     = 40.0;    // штраф, тк плашка лежит на чужом ребре (за каждое ребро)
        double wOffCenter     = 12.0;    // штраф - удаление от середины ребра (0…1 -> 0…w)
        double wBeside        = 6.0;     // штраф, если плашка не на линии, а сбоку
        int    passes         = 4;       // число проходов улучшения
    };
    Params params;

    /// @param reqs       подписи рёбер
    /// @param obstacles  неподвижные препятствия: прямоугольники узлов (с запасом) и плашек «Исток/Сток»
    std::vector<LabelPlacement> place(const std::vector<LabelRequest>& reqs,
                                      const std::vector<QRectF>& obstacles) const;
};

} // namespace viz