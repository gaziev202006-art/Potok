#include "robustnessdialog.h"
#include "ui_robustnessdialog.h"

#include <QtConcurrent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QMessageBox>
#include <QSaveFile>
#include <QSettings>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTableWidgetItem>
#include <QVariant>
#include <climits>

#include "fitheader.h"

namespace {

// Текст в столбце «Элемент»: «1 → 3» для ребра, «5» для узла
QString elementText(const core::FailureImpact& it)
{
    if (it.kind == core::FailureKind::Node) return QString::number(it.id);
    return QStringLiteral("%1 → %2").arg(it.from).arg(it.to);
}

QString typeText(const core::FailureImpact& it)
{
    return it.kind == core::FailureKind::Node ? QStringLiteral("Узел") : QStringLiteral("Ребро");
}

} // namespace

RobustnessDialog::RobustnessDialog(QWidget* parent)
    : QDialog(parent), ui(new Ui::RobustnessDialog)
{
    ui->setupUi(this);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);

    // таблица: тот же заголовок с долями столбцов, что и в панели результатов
    auto* t = ui->tableImpact;
    auto* h = new FitHeader(t);
    t->setHorizontalHeader(h);
    h->setSectionsClickable(true);
    h->setWeights({12, 22, 26, 20, 20});
    h->setSortIndicator(3, Qt::DescendingOrder);   // по умолчанию: самое большое «Снижение» сверху
    t->verticalHeader()->setVisible(false);
    t->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);

    connect(&watcher_, &QFutureWatcher<core::RobustnessResult>::finished,
            this, &RobustnessDialog::onFinished);
    connect(&timer_, &QTimer::timeout, this, &RobustnessDialog::onTick);

    connect(ui->btnCancel, &QPushButton::clicked, this, &RobustnessDialog::onCancel);
    connect(ui->btnRerun, &QPushButton::clicked, this, &RobustnessDialog::rerunRequested);
    connect(ui->btnShow, &QPushButton::clicked, this, &RobustnessDialog::onShow);
    connect(ui->btnExport, &QPushButton::clicked, this, &RobustnessDialog::onExport);
    connect(ui->btnClose, &QPushButton::clicked, this, &QDialog::reject);

    connect(ui->comboKind, &QComboBox::currentIndexChanged, this, &RobustnessDialog::refillTable);
    connect(ui->checkAll, &QCheckBox::toggled, this, &RobustnessDialog::refillTable);
    connect(ui->spinTop, &QSpinBox::valueChanged, this, &RobustnessDialog::refillTable);

    connect(t, &QTableWidget::currentCellChanged, this, [this] { updateUi(); });
    connect(t, &QTableWidget::cellDoubleClicked, this, [this] { onShow(); });

    updateUi();
}

RobustnessDialog::~RobustnessDialog()
{
    cancelAndWait();    // поток использует поля этого объекта – дождаться его завершения
    delete ui;
}

// Запуск и остановка фонового анализа

void RobustnessDialog::start(const core::FlowNetwork& net)
{
    cancelAndWait();

    result_ = core::RobustnessResult();
    hasResult_ = false;
    stale_ = false;
    done_ = 0;
    total_ = 0;
    cancel_ = false;
    ui->tableImpact->setRowCount(0);
    ui->progressBar->setRange(0, 0);                  // «бегунок», пока объём работы неизвестен
    ui->labelInfo->setText(QStringLiteral("Идёт анализ отказов…"));
    running_ = true;
    updateUi();

    // Функция прогресса вызывается из рабочего потока: только атомарные переменные
    auto progress = [this](int d, int t) {
        done_ = d;
        total_ = t;
        return !cancel_.load();                       // false – ядро прервёт анализ
    };
    watcher_.setFuture(QtConcurrent::run([net, progress]() {
        return core::analyzeRobustness(net, core::Algorithm::Dinic, progress);
    }));
    timer_.start(100);
}

void RobustnessDialog::cancelAndWait()
{
    if (!running_) return;
    cancel_ = true;
    watcher_.waitForFinished();
    timer_.stop();
    running_ = false;
}

void RobustnessDialog::reject()
{
    cancelAndWait();
    QDialog::reject();
}

void RobustnessDialog::onCancel()
{
    cancel_ = true;
    ui->labelInfo->setText(QStringLiteral("Отмена…"));
    updateUi();
}

void RobustnessDialog::onTick()
{
    if (!running_) return;
    const int t = total_.load();
    const int d = done_.load();
    if (t > 0) {
        ui->progressBar->setRange(0, t);
        ui->progressBar->setValue(d);
        if (!cancel_.load())
            ui->labelInfo->setText(QStringLiteral("Идёт анализ отказов: %1 из %2…").arg(d).arg(t));
    }
}

void RobustnessDialog::onFinished()
{
    if (!running_ || !watcher_.isFinished()) return;
    timer_.stop();
    result_ = watcher_.result();
    running_ = false;

    if (!result_.ok) {
        hasResult_ = false;
        ui->tableImpact->setRowCount(0);
        if (result_.cancelled) {
            ui->labelInfo->setText(QStringLiteral("Анализ отменён. Нажмите «Пересчитать», чтобы запустить его заново."));
        } else {
            ui->labelInfo->setText(QStringLiteral("<span style='color:#b4142a'><b>Анализ не выполнен:</b> %1</span>")
                .arg(QString::fromUtf8(result_.error.c_str()).toHtmlEscaped()));
        }
        updateUi();
        return;
    }

    hasResult_ = true;
    {
        QSignalBlocker b(ui->spinTop);                // верхняя граница «Первые N» – число элементов
        ui->spinTop->setMaximum(qMax(1, static_cast<int>(result_.items.size())));
    }
    refillTable();
    updateInfo();
    updateUi();
}

// Отображение результатов анализа

void RobustnessDialog::updateInfo()
{
    if (running_ || !hasResult_) return;

    int edges = 0, nodes = 0;
    for (const core::FailureImpact& it : result_.items) {
        if (it.kind == core::FailureKind::Node) ++nodes; else ++edges;
    }

    QString s;
    if (stale_)
        s += QStringLiteral("<span style='color:#b4142a'><b>⚠ Сеть изменена после анализа – результаты устарели.</b> "
                            "Нажмите «Пересчитать».</span><br>");
    s += QStringLiteral("<b>Максимальный поток исправной сети: %1.</b><br>"
                        "Проанализировано отказов: %2 (рёбер: %3, узлов: %4). "
                        "Пересчитано: %5; у остальных поток равен нулю, и их отказ поток не снижает.<br>"
                        "Время: %6 мс. Красным выделены отказы, после которых поток падает до нуля.")
             .arg(static_cast<qlonglong>(result_.baseFlow))
             .arg(result_.items.size()).arg(edges).arg(nodes)
             .arg(static_cast<qlonglong>(result_.recomputedCount))
             .arg(static_cast<double>(result_.elapsedMs), 0, 'f', 1);
    ui->labelInfo->setText(s);
}

void RobustnessDialog::refillTable()
{
    QTableWidget* t = ui->tableImpact;
    t->setSortingEnabled(false);
    t->setRowCount(0);
    if (!hasResult_) { updateUi(); return; }

    const int kind = ui->comboKind->currentIndex();                 // 0 – все, 1 – рёбра, 2 – узлы
    const int limit = ui->checkAll->isChecked() ? INT_MAX : ui->spinTop->value();

    auto cell = [](const QVariant& v) {
        auto* c = new QTableWidgetItem;
        c->setData(Qt::DisplayRole, v);
        c->setTextAlignment(Qt::AlignCenter);
        return c;
    };

    int row = 0;
    for (const core::FailureImpact& it : result_.items) {           // items уже по убыванию снижения
        const bool isNode = it.kind == core::FailureKind::Node;
        if (kind == 1 && isNode) continue;
        if (kind == 2 && !isNode) continue;
        if (row >= limit) break;

        const qlonglong after = static_cast<qlonglong>(it.flowAfter);
        const qlonglong drop = static_cast<qlonglong>(it.drop);
        const double pct = qRound(10.0 * static_cast<double>(it.dropPercent)) / 10.0;

        t->insertRow(row);
        QTableWidgetItem* items[5] = {
            cell(typeText(it)),
            cell(elementText(it)),
            cell(after),
            cell(drop),
            cell(pct)};
        items[0]->setData(Qt::UserRole, isNode);                    // по этим данным «Показать на схеме»
        items[0]->setData(Qt::UserRole + 1, it.id);

        const bool critical = (after == 0 && static_cast<qlonglong>(result_.baseFlow) > 0);
        for (int c = 0; c < 5; ++c) {
            if (critical) items[c]->setBackground(QColor(255, 226, 226));
            else if (drop == 0) items[c]->setForeground(QColor(130, 130, 130));
            t->setItem(row, c, items[c]);
        }
        ++row;
    }
    t->setSortingEnabled(true);
    updateUi();
}

void RobustnessDialog::updateUi()
{
    const bool haveRes = hasResult_ && !running_;
    ui->progressBar->setVisible(running_);
    ui->btnCancel->setVisible(running_);
    if (running_) ui->btnCancel->setEnabled(!cancel_.load());
    ui->btnRerun->setEnabled(!running_);
    ui->btnExport->setEnabled(haveRes);
    ui->comboKind->setEnabled(haveRes);
    ui->checkAll->setEnabled(haveRes);
    ui->spinTop->setEnabled(haveRes && !ui->checkAll->isChecked());
    ui->btnShow->setEnabled(haveRes && !stale_ && ui->tableImpact->currentRow() >= 0);
}

void RobustnessDialog::markStale()
{
    if (stale_ || (!hasResult_ && !running_)) return;
    stale_ = true;
    updateInfo();
    updateUi();
}

void RobustnessDialog::onShow()
{
    const int row = ui->tableImpact->currentRow();
    if (row < 0 || stale_ || running_) return;
    const QTableWidgetItem* it = ui->tableImpact->item(row, 0);
    if (!it) return;
    emit showElementRequested(it->data(Qt::UserRole).toBool(), it->data(Qt::UserRole + 1).toInt());
}

// Экспорт таблицы устойчивости

void RobustnessDialog::onExport()
{
    if (!hasResult_) return;
    const QString title = QStringLiteral("Экспорт анализа устойчивости");

    QSettings st;
    const QString dir = st.value("export/dir",
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString();
    QString path = QFileDialog::getSaveFileName(this, title, dir + QStringLiteral("/robustness.csv"),
                                                QStringLiteral("Таблица CSV (*.csv)"));
    if (path.isEmpty()) return;
    if (QFileInfo(path).suffix().isEmpty()) path += QStringLiteral(".csv");
    st.setValue("export/dir", QFileInfo(path).absolutePath());

    QString text = QStringLiteral("Тип;Элемент;Поток после отказа;Снижение;Снижение %;Пересчитан\r\n");
    for (const core::FailureImpact& it : result_.items) {
        QString pct = QString::number(static_cast<double>(it.dropPercent), 'f', 1);
        pct.replace('.', ',');                                      // для русской локали Excel
        text += QStringLiteral("%1;%2;%3;%4;%5;%6\r\n")
                    .arg(typeText(it), elementText(it))
                    .arg(static_cast<qlonglong>(it.flowAfter))
                    .arg(static_cast<qlonglong>(it.drop))
                    .arg(pct)
                    .arg(it.recomputed ? QStringLiteral("да") : QStringLiteral("нет"));
    }

    QSaveFile f(path);                                              // запись целиком или никак
    if (!f.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(this, title, QStringLiteral("Не удалось создать файл:\n") + f.errorString());
        return;
    }
    f.write(QByteArray::fromHex("EFBBBF"));                         // BOM, чтобы Excel узнал UTF-8
    f.write(text.toUtf8());
    if (!f.commit()) {
        QMessageBox::warning(this, title, QStringLiteral("Не удалось сохранить файл:\n") + f.errorString());
        return;
    }
    ui->labelInfo->setText(ui->labelInfo->text() + QStringLiteral("<br><i>Экспортировано: %1</i>")
                                                       .arg(path.toHtmlEscaped()));
}