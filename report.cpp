#include "report.h"

#include <QBuffer>
#include <QDateTime>
#include <QFont>
#include <QHash>
#include <QMarginsF>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSaveFile>
#include <QTextDocument>
#include <QUrl>
#include <algorithm>

#include "edgeitem.h"
#include "nodeitem.h"

namespace report {
namespace {

QString esc(const QString& s) { return s.toHtmlEscaped(); }

QString percent(qint64 flow, qint64 cap)
{
    if (cap <= 0) return QStringLiteral("0,0");
    return QString::number(100.0 * double(flow) / double(cap), 'f', 1).replace('.', ',');
}

// Размер картинки в документе: не шире 640 px и не выше 640 px (чтобы влезла на страницу A4)
QSize displaySize(const QImage& img)
{
    if (img.isNull()) return QSize();
    double w = 640.0;
    double h = w * img.height() / img.width();
    if (h > 640.0) { h = 640.0; w = h * img.width() / img.height(); }
    return QSize(qRound(w), qRound(h));
}

QString headRow(const QStringList& names)
{
    QString s = QStringLiteral("<thead><tr>");
    for (const QString& n : names)
        s += QStringLiteral("<th bgcolor='#e3eaf5'>") + esc(n) + QStringLiteral("</th>");
    return s + QStringLiteral("</tr></thead>");
}

QString kv(const QString& k, const QString& v)
{
    return QStringLiteral("<tr><td width='45%' bgcolor='#f0f3f8'>%1</td><td><b>%2</b></td></tr>")
        .arg(esc(k), esc(v));
}

const QString kTable = QStringLiteral("<table border='1' cellspacing='0' cellpadding='4' width='100%'>");

// «1 → 3 → 7 → 12»; рёбра, пройденные против направления, помечаются в конце
QString pathText(const QHash<int, const ResultRow*>& idx, const StepRow& st)
{
    QStringList nodes;
    bool hasBack = false;
    for (int j = 0; j < st.edgeIds.size(); ++j) {
        const ResultRow* row = idx.value(st.edgeIds[j], nullptr);
        if (!row) continue;
        const bool back = st.reverse[j];
        hasBack = hasBack || back;
        if (nodes.isEmpty()) nodes << QString::number(back ? row->to : row->from);
        nodes << QString::number(back ? row->from : row->to);
    }
    QString s = nodes.join(QStringLiteral(" → "));
    if (hasBack) s += QStringLiteral(" (с возвратом потока)");
    return s;
}

} // namespace

// Отрисовка схемы сети для отчёта

QImage renderScheme(GraphScene* scene, int maxWidthPx)
{
    if (!scene || scene->nodeCount() == 0) return QImage();

    // Границы считаем сами: узлы, плашки «Исток/Сток» и точки рёбер (подписи лежат на рёбрах)
    const qreal R = NodeItem::Radius;
    QRectF rect;
    bool first = true;
    auto add = [&](const QRectF& r) {
        rect = first ? r : rect.united(r);
        first = false;
    };
    for (QGraphicsItem* it : scene->items()) {
        if (it->type() == NodeItem::Type) {
            auto* n = static_cast<NodeItem*>(it);
            const QPointF c = n->pos();
            add(QRectF(c.x() - R - 6, c.y() - R - 6, 2 * R + 12, 2 * R + 12));
            if (n->role() == NodeRole::Source || n->role() == NodeRole::Sink)
                add(QRectF(c.x() - 42, c.y() + R - 2, 84, 34));
        } else if (it->type() == EdgeItem::Type) {
            auto* e = static_cast<EdgeItem*>(it);
            for (const QPointF& pt : e->polyline())
                add(QRectF(pt.x() - 24, pt.y() - 18, 48, 36));
        }
    }
    if (first || rect.isEmpty()) return QImage();
    rect.adjust(-30, -30, 30, 30);

    // выделение на картинке не нужно: снимаем и потом возвращаем
    const QList<QGraphicsItem*> selected = scene->selectedItems();
    scene->clearSelection();

    qreal k = std::min<qreal>(2.0, maxWidthPx / rect.width());
    k = std::min<qreal>(k, 3000.0 / rect.height());
    k = std::max<qreal>(k, 0.05);

    QImage img(qMax(1, qRound(rect.width() * k)), qMax(1, qRound(rect.height() * k)),
               QImage::Format_RGB32);
    img.fill(Qt::white);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);
        scene->render(&p, QRectF(QPointF(0, 0), QSizeF(img.size())), rect, Qt::IgnoreAspectRatio);
    }
    for (QGraphicsItem* it : selected) it->setSelected(true);
    return img;
}

// Формирование HTML-документа отчёта

QString buildHtml(GraphScene* scene, const ResultSummary& r, const Options& o,
                  const QString& imgSrc, const QSize& imgSize)
{
    // Общие сведения о сети
    int srcId = -1, snkId = -1;
    QStringList failedNodes, failedEdges;

    // nodeList()/edgeList() у GraphScene закрыты, поэтому собираем элементы через items()
    QList<NodeItem*> nodes;
    QList<EdgeItem*> edges;
    for (QGraphicsItem* it : scene->items()) {
        if (it->type() == NodeItem::Type) nodes << static_cast<NodeItem*>(it);
        else if (it->type() == EdgeItem::Type) edges << static_cast<EdgeItem*>(it);
    }
    std::sort(nodes.begin(), nodes.end(), [](NodeItem* a, NodeItem* b) { return a->id() < b->id(); });
    std::sort(edges.begin(), edges.end(), [](EdgeItem* a, EdgeItem* b) { return a->id() < b->id(); });

    for (NodeItem* n : nodes) {
        if (n->role() == NodeRole::Source) srcId = n->id();
        if (n->role() == NodeRole::Sink)   snkId = n->id();
        if (n->isFailed()) failedNodes << QString::number(n->id());
    }
    for (EdgeItem* e : edges)
        if (e->isFailed())
            failedEdges << QStringLiteral("%1 → %2").arg(e->from()->id()).arg(e->to()->id());
    int inactiveEdges = 0;
    for (const ResultRow& row : r.rows) if (row.failed) ++inactiveEdges;

    int sec = 0;
    auto h2 = [&sec](const QString& t) {
        ++sec;
        return QStringLiteral("<h2>%1. %2</h2>").arg(sec).arg(esc(t));
    };

    QString h;
    h += QStringLiteral(
        "<html><head><meta charset='utf-8'><title>Отчёт о расчёте потоковой сети</title>"
        "<style>body{font-family:'Segoe UI',Arial,sans-serif;} "
        "h1{font-size:18pt;} h2{font-size:13pt;margin-top:16px;} "
        "table{border-collapse:collapse;}</style></head><body>");
    h += QStringLiteral("<h1>Отчёт о расчёте потоковой сети</h1>");
    h += QStringLiteral("<p>Проект: <b>%1</b><br>Дата формирования: %2<br>Программа: ПС «Поток», версия %3</p>")
             .arg(esc(o.projectName),
                  QDateTime::currentDateTime().toString(QStringLiteral("dd.MM.yyyy HH:mm")),
                  esc(o.appVersion));

    // Раздел с исходными данными
    h += h2(QStringLiteral("Исходные данные"));
    h += kTable;
    h += kv(QStringLiteral("Узлов"), QString::number(scene->nodeCount()));
    h += kv(QStringLiteral("Рёбер"), QString::number(scene->edgeCount()));
    h += kv(QStringLiteral("Исток"), srcId >= 0 ? QString::number(srcId) : QStringLiteral("–"));
    h += kv(QStringLiteral("Сток"), snkId >= 0 ? QString::number(snkId) : QStringLiteral("–"));
    h += kv(QStringLiteral("Алгоритм"), r.algorithm);
    h += QStringLiteral("</table>");

    // Раздел с результатами расчёта
    h += h2(QStringLiteral("Результат расчёта"));
    h += kTable;
    h += kv(QStringLiteral("Максимальный поток"), QString::number(r.maxFlow));
    h += kv(QStringLiteral("Пропускная способность минимального разреза"),
            QStringLiteral("%1 (%2)").arg(r.cutCapacity)
                .arg(r.maxFlow == r.cutCapacity ? QStringLiteral("совпадает с потоком")
                                                : QStringLiteral("НЕ совпадает с потоком!")));
    h += kv(QStringLiteral("Рёбер в разрезе"), QString::number(r.cutEdgeCount));
    h += kv(QStringLiteral("Время расчёта"), QString::number(r.elapsedMs, 'f', 3).replace('.', ',') + QStringLiteral(" мс"));
    h += QStringLiteral("</table>");

    // Раздел со схемой сети
    if (!imgSrc.isEmpty()) {
        h += h2(QStringLiteral("Схема сети"));
        h += QStringLiteral("<p><img src='%1' width='%2' height='%3'></p>")
                 .arg(imgSrc).arg(imgSize.width()).arg(imgSize.height());
        h += QStringLiteral("<p><i>На рёбрах: поток / пропускная способность. Рёбра минимального разреза "
                            "выделены синим. Серый пунктир и крест на узле – отключённые элементы.</i></p>");
    }

    // Раздел с таблицей рёбер
    h += h2(QStringLiteral("Потоки по рёбрам"));
    h += kTable;
    h += headRow({QStringLiteral("Ребро"), QStringLiteral("Поток"),
                  QStringLiteral("Пропускная способность"), QStringLiteral("Загрузка, %"),
                  QStringLiteral("В разрезе")});
    const int rowCount = std::min<int>(r.rows.size(), o.maxRows);
    for (int i = 0; i < rowCount; ++i) {
        const ResultRow& row = r.rows[i];
        const QString bg = row.inCut ? QStringLiteral(" bgcolor='#d6e4ff'") : QString();
        QString edge = QStringLiteral("%1 → %2").arg(row.from).arg(row.to);
        if (row.failed) edge += QStringLiteral(" (отключено)");
        auto cell = [&](const QString& text) {
            const QString t = row.failed ? QStringLiteral("<font color='#999999'>%1</font>").arg(esc(text))
                                         : esc(text);
            return QStringLiteral("<td align='center'%1>%2</td>").arg(bg, t);
        };
        h += QStringLiteral("<tr>") + cell(edge) + cell(QString::number(row.flow))
           + cell(QString::number(row.capacity)) + cell(percent(row.flow, row.capacity))
           + cell(row.inCut ? QStringLiteral("да") : QStringLiteral("–")) + QStringLiteral("</tr>");
    }
    h += QStringLiteral("</table>");
    if (rowCount < r.rows.size())
        h += QStringLiteral("<p><i>Показаны первые %1 из %2 рёбер. Полная таблица – «Экспорт в CSV».</i></p>")
                 .arg(rowCount).arg(r.rows.size());

    // Раздел с минимальным разрезом
    h += h2(QStringLiteral("Минимальный разрез"));
    if (r.cutEdgeCount == 0) {
        h += QStringLiteral("<p>Рёбер в разрезе нет (максимальный поток равен 0 или сток недостижим).</p>");
    } else {
        h += kTable;
        h += headRow({QStringLiteral("Ребро"), QStringLiteral("Пропускная способность"),
                      QStringLiteral("Поток")});
        qint64 sum = 0;
        for (const ResultRow& row : r.rows) {
            if (!row.inCut) continue;
            sum += row.capacity;
            h += QStringLiteral("<tr><td align='center'>%1 → %2</td><td align='center'>%3</td>"
                                "<td align='center'>%4</td></tr>")
                     .arg(row.from).arg(row.to).arg(row.capacity).arg(row.flow);
        }
        h += QStringLiteral("<tr><td align='center'><b>Сумма</b></td><td align='center'><b>%1</b></td>"
                            "<td align='center'><b>%2</b></td></tr></table>").arg(sum).arg(r.maxFlow);
        h += QStringLiteral("<p>Сумма пропускных способностей рёбер разреза равна максимальному потоку "
                            "(теорема Форда-Фалкерсона).</p>");
    }

    // Раздел с ходом алгоритма
    h += h2(QStringLiteral("Ход алгоритма"));
    if (r.steps.isEmpty()) {
        h += QStringLiteral("<p>Увеличивающих путей не найдено: максимальный поток равен 0.</p>");
    } else {
        QHash<int, const ResultRow*> idx;
        for (const ResultRow& row : r.rows) idx.insert(row.edgeId, &row);
        h += QStringLiteral("<p>Каждый шаг – один увеличивающий путь. Всего шагов: %1.</p>").arg(r.steps.size());
        h += kTable;
        h += headRow({QStringLiteral("Шаг"), QStringLiteral("Путь"),
                      QStringLiteral("Добавлено"), QStringLiteral("Поток после шага")});
        const int stepCount = std::min<int>(r.steps.size(), o.maxSteps);
        for (int i = 0; i < stepCount; ++i) {
            const StepRow& st = r.steps[i];
            h += QStringLiteral("<tr><td align='center'>%1</td><td>%2</td>"
                                "<td align='center'>+%3</td><td align='center'>%4</td></tr>")
                     .arg(i + 1).arg(esc(pathText(idx, st))).arg(st.bottleneck).arg(st.totalAfter);
        }
        h += QStringLiteral("</table>");
        if (stepCount < r.steps.size())
            h += QStringLiteral("<p><i>Показаны первые %1 шагов из %2.</i></p>").arg(stepCount).arg(r.steps.size());
    }

    // Раздел об имитации отказа при наличии отключённых элементов
    if (!failedNodes.isEmpty() || !failedEdges.isEmpty()) {
        h += h2(QStringLiteral("Имитация отказа"));
        h += QStringLiteral("<p>Расчёт выполнен без отключённых элементов.</p>");
        h += kTable;
        h += kv(QStringLiteral("Отключённые узлы"),
                failedNodes.isEmpty() ? QStringLiteral("нет") : failedNodes.join(QStringLiteral(", ")));
        h += kv(QStringLiteral("Отключённые рёбра"),
                failedEdges.isEmpty() ? QStringLiteral("нет") : failedEdges.join(QStringLiteral("; ")));
        h += kv(QStringLiteral("Всего рёбер вне работы (с учётом рёбер отключённых узлов)"),
                QString::number(inactiveEdges));
        h += QStringLiteral("</table>");
    }

    h += QStringLiteral("<hr><p><small>Сформировано программой ПС «Поток».</small></p></body></html>");
    return h;
}

// Сохранение отчёта в файл

bool savePdf(GraphScene* scene, const ResultSummary& r, const Options& o,
             const QString& path, QString* err)
{
    const QImage img = renderScheme(scene);
    const QString src = img.isNull() ? QString() : QStringLiteral("scheme.png");

    QTextDocument doc;
    doc.setDefaultFont(QFont(QStringLiteral("Segoe UI"), 10));
    doc.setDocumentMargin(0);
    if (!img.isNull())
        doc.addResource(QTextDocument::ImageResource, QUrl(src), QVariant::fromValue(img));
    doc.setHtml(buildHtml(scene, r, o, src, displaySize(img)));

    QSaveFile f(path);                       // запись во временный файл + атомарная замена
    if (!f.open(QIODevice::WriteOnly)) {
        if (err) *err = f.errorString();
        return false;
    }
    {
        QPdfWriter w(&f);
        w.setPageSize(QPageSize(QPageSize::A4));
        w.setPageMargins(QMarginsF(15, 15, 15, 15), QPageLayout::Millimeter);
        w.setResolution(96);                 // 1 px документа = 1 px экрана, размеры картинки не «ужимаются»
        w.setTitle(QStringLiteral("Отчёт о расчёте потоковой сети"));
        doc.print(&w);
    }                                        // писатель закрыт – данные записаны в f
    if (!f.commit()) {
        if (err) *err = f.errorString();
        return false;
    }
    return true;
}

bool saveHtml(GraphScene* scene, const ResultSummary& r, const Options& o,
              const QString& path, QString* err)
{
    const QImage img = renderScheme(scene);
    QString src;
    if (!img.isNull()) {                     // картинка вшивается в сам файл (data URI)
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        src = QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
    }
    const QString html = buildHtml(scene, r, o, src, displaySize(img));

    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (err) *err = f.errorString();
        return false;
    }
    f.write(html.toUtf8());
    if (!f.commit()) {
        if (err) *err = f.errorString();
        return false;
    }
    return true;
}

} // namespace report