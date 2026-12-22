#pragma once
// Модуль формирования отчёта о расчёте (PDF и HTML)
// Читает сцену и результат

#include <QImage>
#include <QSize>
#include <QString>

#include "graphscene.h"

namespace report {

struct Options {
    QString projectName;     // имя файла проекта или «Без имени»
    QString appVersion;      // версия программы для подвала отчёта
    int maxRows = 3000;      // сколько строк таблицы рёбер выводить
    int maxSteps = 200;      // сколько шагов алгоритма выводить
};

// Рисует схему сети (текущее состояние сцены, без выделения) в картинку
// Пустая сцена - пустое изображение
QImage renderScheme(GraphScene* scene, int maxWidthPx = 1600);

// Собирает полный HTML-документ. imgSrc – адрес картинки схемы внутри HTML
QString buildHtml(GraphScene* scene, const ResultSummary& r, const Options& o,
                  const QString& imgSrc, const QSize& imgDisplaySize);

// Запись в файл, при ошибке возвращают false и заполняют *err
bool savePdf(GraphScene* scene, const ResultSummary& r, const Options& o,
             const QString& path, QString* err);
bool saveHtml(GraphScene* scene, const ResultSummary& r, const Options& o,
              const QString& path, QString* err);

} // namespace report