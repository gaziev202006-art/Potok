#include "exporter.h"

#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QSaveFile>
#include <QSvgGenerator>
#include <QtMath>
#include <algorithm>

#include "graphscene.h"

namespace exporter {
namespace {

// Запись «всё или ничего»: при сбое старый файл остаётся нетронутым
bool writeAtomic(const QString& path, const QByteArray& data, QString* err)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (err) *err = f.errorString();
        return false;
    }
    if (f.write(data) != data.size() || !f.commit()) {
        if (err) *err = f.errorString();
        return false;
    }
    return true;
}

// На время отрисовки снимаем выделение, чтобы жёлтая подсветка не попала в файл
struct SelectionGuard {
    QGraphicsScene* scene;
    QList<QGraphicsItem*> items;
    explicit SelectionGuard(QGraphicsScene* s) : scene(s), items(s->selectedItems()) { scene->clearSelection(); }
    ~SelectionGuard() { for (QGraphicsItem* it : items) it->setSelected(true); }
};

bool hasContent(QGraphicsScene* scene, QString* err)
{
    if (!scene || scene->items().isEmpty()) {
        if (err) *err = QStringLiteral("Сеть пуста – нечего экспортировать.");
        return false;
    }
    return true;
}

QRectF contentRect(QGraphicsScene* scene)
{
    return scene->itemsBoundingRect().adjusted(-30, -30, 30, 30);
}

} // namespace

bool savePng(QGraphicsScene* scene, const QString& path, QString* err, double scale)
{
    if (!hasContent(scene, err)) return false;

    const QRectF src = contentRect(scene);
    const double maxSide = 16000.0;                       // защита от огромных изображений
    scale = std::min(scale, maxSide / std::max(src.width(), src.height()));
    const QSize px(std::max(1, qCeil(src.width() * scale)), std::max(1, qCeil(src.height() * scale)));

    QImage img(px, QImage::Format_RGB32);
    if (img.isNull()) {
        if (err) *err = QStringLiteral("Не хватило памяти для изображения.");
        return false;
    }
    img.fill(Qt::white);
    {
        SelectionGuard guard(scene);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::TextAntialiasing);
        scene->render(&p, QRectF(QPointF(0, 0), QSizeF(px)), src);
    }
    if (!img.save(path, "PNG")) {
        if (err) *err = QStringLiteral("Не удалось записать файл (проверьте путь и права доступа).");
        return false;
    }
    return true;
}

bool saveSvg(QGraphicsScene* scene, const QString& path, QString* err)
{
    if (!hasContent(scene, err)) return false;

    const QRectF src = contentRect(scene);
    const QRectF target(0, 0, src.width(), src.height());

    QSvgGenerator gen;
    gen.setFileName(path);
    gen.setSize(QSize(qCeil(src.width()), qCeil(src.height())));
    gen.setViewBox(target);
    gen.setTitle(QStringLiteral("ПС «Поток» – потоковая сеть"));

    SelectionGuard guard(scene);
    QPainter p;
    if (!p.begin(&gen)) {
        if (err) *err = QStringLiteral("Не удалось создать файл (проверьте путь и права доступа).");
        return false;
    }
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(target, Qt::white);
    scene->render(&p, target, src);
    p.end();
    return true;
}

bool saveCsv(const ResultSummary& r, const QString& path, QString* err)
{
    QString text = QStringLiteral("from;to;capacity;flow;saturated;in_min_cut\r\n");
    for (const ResultRow& row : r.rows) {
        text += QStringLiteral("%1;%2;%3;%4;%5;%6\r\n")
                    .arg(row.from).arg(row.to).arg(row.capacity).arg(row.flow)
                    .arg(row.flow >= row.capacity ? 1 : 0)
                    .arg(row.inCut ? 1 : 0);
    }
    QByteArray data("\xEF\xBB\xBF");                       // BOM: Excel сразу понимает UTF-8
    data += text.toUtf8();
    return writeAtomic(path, data, err);
}

bool saveResultJson(const ResultSummary& r, const QString& path, QString* err)
{
    QJsonArray edges;
    for (const ResultRow& row : r.rows) {
        QJsonObject e;
        e["id"] = row.edgeId;
        e["from"] = row.from;
        e["to"] = row.to;
        e["capacity"] = row.capacity;
        e["flow"] = row.flow;
        e["saturated"] = row.flow >= row.capacity;
        e["inMinCut"] = row.inCut;
        edges.append(e);
    }
    QJsonObject root;
    root["format"] = QStringLiteral("potok-result");
    root["version"] = 1;
    root["algorithm"] = r.algorithm;
    root["maxFlow"] = r.maxFlow;
    root["minCutCapacity"] = r.cutCapacity;
    root["minCutEdgeCount"] = r.cutEdgeCount;
    root["elapsedMs"] = r.elapsedMs;
    root["edges"] = edges;
    return writeAtomic(path, QJsonDocument(root).toJson(QJsonDocument::Indented), err);
}

} // namespace exporter