#pragma once
// Экспорт: изображения (PNG, SVG) и результаты расчёта (CSV, JSON)
#include <QString>

class QGraphicsScene;
struct ResultSummary;

namespace exporter {

// Сеть в PNG. scale – во сколько раз увеличить относительно размера на сцене (чёткость)
bool savePng(QGraphicsScene* scene, const QString& path, QString* err, double scale = 2.0);

// Сеть в SVG (векторный формат)
bool saveSvg(QGraphicsScene* scene, const QString& path, QString* err);

// Таблица потоков: from;to;capacity;flow;saturated;in_min_cut
bool saveCsv(const ResultSummary& r, const QString& path, QString* err);

// Результат расчёта в JSON (формат potok-result, версия 1)
bool saveResultJson(const ResultSummary& r, const QString& path, QString* err);

} // namespace exporter