#include "mainwindow.h"
#include "ui_mainwindow.h"
#include "report.h"

#include <QDesktopServices>
#include <QGuiApplication>
#include <QUrl>
#include <QActionGroup>
#include <QCloseEvent>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QListWidgetItem>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>
#include <QTimer>
#include <QStandardPaths>
#include <QDir>
#include <QCoreApplication>
#include <QUndoStack>
#include <QMenuBar>
#include <QResizeEvent>
#include <QFontMetrics>
#include <QHash>
#include <QSignalBlocker>
#include <QFile>
#include <string>

#include "graphscene.h"
#include "uihelpers.h"
#include "exporter.h"
#include "fitheader.h"
#include "io/csvimport.h"
#include "robustnessdialog.h"

namespace {

enum class ExportKind { Png, Svg, Csv, Json };

// Диалог выбора файла + запись. Все проверки (пусто, нет результата) – до диалога
void runExport(QWidget* parent, QGraphicsScene* qs, ExportKind kind)
{
    auto* scene = qobject_cast<GraphScene*>(qs);
    if (!scene) return;

    QString title, filter, suffix;
    bool needResult = false;
    switch (kind) {
    case ExportKind::Png:  title = QStringLiteral("Экспорт в PNG");  filter = QStringLiteral("Изображение PNG (*.png)"); suffix = QStringLiteral("png");  break;
    case ExportKind::Svg:  title = QStringLiteral("Экспорт в SVG");  filter = QStringLiteral("Векторное изображение SVG (*.svg)"); suffix = QStringLiteral("svg");  break;
    case ExportKind::Csv:  title = QStringLiteral("Экспорт в CSV");  filter = QStringLiteral("Таблица CSV (*.csv)"); suffix = QStringLiteral("csv");  needResult = true; break;
    case ExportKind::Json: title = QStringLiteral("Экспорт результата в JSON"); filter = QStringLiteral("Файл JSON (*.json)"); suffix = QStringLiteral("json"); needResult = true; break;
    }

    if (scene->nodeCount() == 0) {
        QMessageBox::information(parent, title, QStringLiteral("Сеть пуста – экспортировать нечего."));
        return;
    }
    if (needResult && !scene->lastResult()) {
        QMessageBox::information(parent, title,
            QStringLiteral("Нет актуального результата расчёта.\nСначала нажмите «Рассчитать» (F5): "
                           "таблица потоков строится по результату расчёта."));
        return;
    }

    QSettings st;
    const QString dir = st.value("export/dir",
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString();
    const QString base = QFileInfo(parent->windowFilePath()).completeBaseName();
    QString path = QFileDialog::getSaveFileName(parent, title,
        dir + "/" + (base.isEmpty() ? QStringLiteral("potok") : base) + "." + suffix, filter);
    if (path.isEmpty()) return;
    if (QFileInfo(path).suffix().isEmpty()) path += "." + suffix;
    st.setValue("export/dir", QFileInfo(path).absolutePath());

    QString err;
    bool ok = false;
    switch (kind) {
    case ExportKind::Png:  ok = exporter::savePng(scene, path, &err); break;
    case ExportKind::Svg:  ok = exporter::saveSvg(scene, path, &err); break;
    case ExportKind::Csv:  ok = exporter::saveCsv(*scene->lastResult(), path, &err); break;
    case ExportKind::Json: ok = exporter::saveResultJson(*scene->lastResult(), path, &err); break;
    }
    if (ok) emit scene->statusMessage(QStringLiteral("Экспортировано: ") + path);
    else    QMessageBox::warning(parent, title, QStringLiteral("Не удалось сохранить файл:\n") + err);
}

// Текст пути шага: «1 → 3 → 7 → 12». Рёбра, пройденные против направления, помечаются
QString stepPathText(const QHash<int, const ResultRow*>& idx, const StepRow& st)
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

QHash<int, const ResultRow*> edgeIndex(const ResultSummary& r)
{
    QHash<int, const ResultRow*> h;
    for (const ResultRow& row : r.rows) h.insert(row.edgeId, &row);
    return h;
}

// Папка с примерами проектов: рядом с exe, а при запуске из VS – в корне проекта (Potok/examples)
// Если папки нет или в неё нельзя писать (например, Program Files), возвращает «Документы»
QString examplesDir(bool forWriting)
{
    QDir d(QCoreApplication::applicationDirPath());
    for (int i = 0; i < 6; ++i) {
        if (d.exists(QStringLiteral("examples"))) {
            const QString p = d.filePath(QStringLiteral("examples"));
            if (!forWriting || QFileInfo(p).isWritable()) return p;
            break;
        }
        if (!d.cdUp()) break;
    }
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

} // namespace

// Создание интерфейса и начальная настройка

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent), ui(new Ui::MainWindow)
{
    ui->setupUi(this);

    ui->view->setMinimumSize(320, 240);

    // Начальная ширина панели – 38 % окна. Один раз, дальше размером управляет пользователь
    QTimer::singleShot(0, this, [this] {
        resizeDocks({ui->dockResults}, {qMax(460, width() * 38 / 100)}, Qt::Horizontal);
    });

    // Подключение пунктов меню, которые не заданы в файле интерфейса
    {
        const struct { QAction* act; ExportKind kind; } exports[] = {
            { ui->actExportPng,  ExportKind::Png  },
            { ui->actExportSvg,  ExportKind::Svg  },
            { ui->actExportCsv,  ExportKind::Csv  },
            { ui->actExportJson, ExportKind::Json },
        };
        for (const auto& it : exports) {
            const ExportKind kind = it.kind;
            connect(it.act, &QAction::triggered, this, [this, kind] {
                runExport(this, ui->view->scene(), kind);
            });
        }

        // сетка: состояние хранится в настройках
        const bool gridOn = QSettings().value("view/showGrid", true).toBool();
        ui->actShowGrid->setChecked(gridOn);
        ui->view->setGridVisible(gridOn);
        connect(ui->actShowGrid, &QAction::toggled, this, [this](bool on) {
            ui->view->setGridVisible(on);
            QSettings().setValue("view/showGrid", on);
        });
    }

    scene_ = new GraphScene(this);
    ui->view->attachScene(scene_);

    // Действия отмены и повтора в начале меню правки
    {
        QUndoStack* us = scene_->undoStack();
        QAction* undoA = us->createUndoAction(this, QStringLiteral("Отменить"));
        QAction* redoA = us->createRedoAction(this, QStringLiteral("Повторить"));
        undoA->setShortcut(QKeySequence::Undo);                        // Ctrl+Z
        redoA->setShortcuts({QKeySequence::Redo,                       // Ctrl+Y
                             QKeySequence(QStringLiteral("Ctrl+Shift+Z"))});
        QAction* first = ui->menuEdit->actions().value(0);             // «Выбор»
        ui->menuEdit->insertAction(first, undoA);
        ui->menuEdit->insertAction(first, redoA);
        ui->menuEdit->insertSeparator(first);
    }

    setupToolbarExtras();
    setupActions();
    setupStatusBar();
    setupResultTable();
    fillLegend();
    setupSteps();

    connect(scene_, &GraphScene::statusMessage, this,
            [this](const QString& m) { statusBar()->showMessage(m, 6000); });
    connect(scene_, &GraphScene::modified, this, &MainWindow::onModified);
    connect(scene_, &GraphScene::structureChanged, this, &MainWindow::refreshIssues);
    connect(scene_, &GraphScene::resultInvalidated, this, &MainWindow::onResultInvalidated);
    connect(scene_, &GraphScene::cleared, this, [this] { onResultInvalidated(); refreshIssues(); });
    connect(scene_, &QGraphicsScene::selectionChanged, this, &MainWindow::updateActions);

    QSettings s;
    restoreGeometry(s.value(QStringLiteral("window/geometry")).toByteArray());
    ui->actShowCut->setChecked(s.value(QStringLiteral("view/showCut"), true).toBool());
    scene_->setShowCut(ui->actShowCut->isChecked());

    onResultInvalidated();
    refreshIssues();
    updateActions();
    updateTitle();
    statusBar()->showMessage(QStringLiteral("Готово. Файл → Открыть… или N – добавить узлы."), 8000);
}

MainWindow::~MainWindow()
{
    scene_->disconnect(this);   // сцена удаляется после нас: не вызывать наши слоты при её разрушении
    delete ui;
}

QMenu* MainWindow::createPopupMenu() { return nullptr; }


void MainWindow::setupToolbarExtras()
{
    auto* label = new QLabel(QStringLiteral("  Алгоритм: "), this);
    algoCombo_ = new QComboBox(this);
    algoCombo_->addItems({QStringLiteral("Форд-Фалкерсон"), QStringLiteral("Эдмондс-Карп"), QStringLiteral("Диниц")});
    algoCombo_->setCurrentIndex(0);
    algoCombo_->setToolTip(QStringLiteral("Алгоритм поиска максимального потока"));
    ui->mainToolBar->insertWidget(ui->actCompute, label);
    ui->mainToolBar->insertWidget(ui->actCompute, algoCombo_);
    ui->mainToolBar->setContextMenuPolicy(Qt::PreventContextMenu);
    ui->dockResults->setContextMenuPolicy(Qt::PreventContextMenu);
}

void MainWindow::setupActions()
{
    // инструменты – взаимоисключающая группа
    auto* tools = new QActionGroup(this);
    tools->setExclusive(true);
    tools->addAction(ui->actSelect);
    tools->addAction(ui->actAddNode);
    tools->addAction(ui->actAddEdge);
    connect(ui->actSelect, &QAction::triggered, this, [this] { scene_->setTool(GraphScene::Tool::Select); });
    connect(ui->actAddNode, &QAction::triggered, this, [this] { scene_->setTool(GraphScene::Tool::AddNode); });
    connect(ui->actAddEdge, &QAction::triggered, this, [this] { scene_->setTool(GraphScene::Tool::AddEdge); });

    // сочетания клавиш, которых не может задать Designer (несколько на одно действие)
    ui->actSelect->setShortcuts({QKeySequence(QStringLiteral("V")), QKeySequence(Qt::Key_Escape)});
    ui->actDelete->setShortcuts({QKeySequence(Qt::Key_Delete), QKeySequence(Qt::Key_Backspace)});
    ui->actZoomIn->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Plus), QKeySequence(Qt::CTRL | Qt::Key_Equal)});

    // файл
    connect(ui->actNew, &QAction::triggered, this, [this] { newProject(); });
    connect(ui->actOpen, &QAction::triggered, this, [this] { openProject(); });
    connect(ui->actImportCsv, &QAction::triggered, this, [this] { importCsv(); });
    connect(ui->actSave, &QAction::triggered, this, [this] { saveProject(); });
    connect(ui->actSaveAs, &QAction::triggered, this, [this] { saveProjectAs(); });
    connect(ui->actExit, &QAction::triggered, this, &QWidget::close);

    // правка
    connect(ui->actDelete, &QAction::triggered, this, [this] { scene_->removeSelected(); });
    connect(ui->actReverse, &QAction::triggered, this, [this] { scene_->reverseSelected(); });
    connect(ui->actToggleFail, &QAction::triggered, this, [this] { scene_->toggleFailedSelected(); });
    connect(ui->actRestoreAll, &QAction::triggered, this, [this] { scene_->restoreAllFailed(); });
    connect(ui->actEditCap, &QAction::triggered, this, [this] { scene_->editSelectedCapacity(); });
    connect(ui->actSetSource, &QAction::triggered, this, [this] { scene_->assignRole(NodeRole::Source); });
    connect(ui->actSetSink, &QAction::triggered, this, [this] { scene_->assignRole(NodeRole::Sink); });
    connect(ui->actSelectAll, &QAction::triggered, this, [this] {
        for (QGraphicsItem* it : scene_->items()) it->setSelected(true);
    });

    // вид
    connect(ui->actZoomIn, &QAction::triggered, ui->view, &GraphView::zoomIn);
    connect(ui->actZoomOut, &QAction::triggered, ui->view, &GraphView::zoomOut);
    connect(ui->actFitAll, &QAction::triggered, ui->view, &GraphView::fitAll);
    connect(ui->actShowCut, &QAction::toggled, this, [this](bool on) { scene_->setShowCut(on); });
    connect(ui->actShowResults, &QAction::toggled, ui->dockResults, &QWidget::setVisible);

    // расчёт
    connect(ui->actCompute, &QAction::triggered, this, &MainWindow::onCompute);
    connect(ui->actShowIssues, &QAction::triggered, this, [this] {
        ui->actShowResults->setChecked(true);
        ui->tabs->setCurrentWidget(ui->tabIssues);
    });
    connect(ui->actRobust, &QAction::triggered, this, [this] { openRobustness(); });
    ui->actReport->setEnabled(true);   // в .ui пункт выключен; доступность проверяет сама exportReport()
    connect(ui->actReport, &QAction::triggered, this, [this] { exportReport(); });

    // справка
    connect(ui->actLegend, &QAction::triggered, this, [this] {
        ui->actShowResults->setChecked(true);
        ui->tabs->setCurrentWidget(ui->tabLegend);
    });
    connect(ui->actAbout, &QAction::triggered, this, [this] {
        QMessageBox::about(this, QStringLiteral("О программе"),
            QStringLiteral("<b>ПС «Поток»</b> – моделирование и анализ потоковых сетей.<br>"
                           "Курсовая работа, МГТУ им. Н. Э. Баумана, ИУ6."));
    });

    // контекстное меню: политику ставим на сам GraphView, а не на viewport
    ui->view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui->view, &QWidget::customContextMenuRequested, this,
            [this](const QPoint& p) {
                onViewContextMenu(ui->view->viewport()->mapFrom(ui->view, p));
            });
}

void MainWindow::setupStatusBar()
{
    labelCounts_ = new QLabel(this);
    labelState_ = new QLabel(this);
    labelState_->setMinimumWidth(200);
    statusBar()->addPermanentWidget(labelCounts_);
    statusBar()->addPermanentWidget(labelState_);
}

void MainWindow::setupResultTable()
{
    auto* t = ui->tableEdges;

    auto* h = new FitHeader(t);          // заменяем стандартный заголовок
    t->setHorizontalHeader(h);
    h->setSectionsClickable(true);   // заголовок можно щёлкать: сортировка по столбцу

    t->setColumnCount(5);
    t->setHorizontalHeaderLabels(QStringList{
        QStringLiteral("Ребро"),
        QStringLiteral("Поток"),
        QStringLiteral("Пропускная\nспособность"),
        QStringLiteral("Загрузка, %"),
        QStringLiteral("В разрезе")});
    h->setWeights({18, 14, 26, 24, 18});  // доли столбцов

    t->verticalHeader()->setVisible(false);
    t->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
}

void MainWindow::fillLegend()
{
    ui->textLegend->setHtml(QString::fromUtf8(R"HTML(
<h3>Подпись на ребре</h3>
<p><b>поток / пропускная способность</b>. До расчёта показана только пропускная способность.</p>
<h3>Цвета рёбер</h3>
<p><span style="color:#787878"><b>━</b></span> тонкая серая – поток равен 0<br>
<span style="color:#1e8c6e"><b>━</b></span> зелёная – ребро загружено частично (чем больше доля, тем толще)<br>
<span style="color:#dc5014"><b>━</b></span> толстая оранжево-красная – ребро насыщено (поток = пропускной способности)<br>
<span style="color:#286eff"><b>▒</b></span> синее выделение и синяя рамка подписи – ребро минимального разреза</p>
<p>Рёбра разреза ведут из множества узлов, достижимых из истока в остаточной сети, в остальные.
Сумма их пропускных способностей равна максимальному потоку.</p>
<h3>Имитация отказа</h3>
<p>Серое пунктирное ребро или узел с красным крестом – элемент отключён (клавиша <b>X</b>).
Расчёт выполняется без него. Повторное нажатие возвращает элемент в работу.</p>
<h3>Управление</h3>
<p><b>V / Esc</b> – выбор; <b>N</b> – узел; <b>E</b> – ребро (протяните от узла к узлу)<br>
<b>Delete / Backspace</b> – удалить; <b>R</b> – развернуть ребро<br>
<b>F2</b> или двойной щелчок по ребру – пропускная способность<br>
<b>F5</b> – рассчитать; <b>F7</b> – проверка сети; <b>F9</b> – панель результатов<br>
<b>Колесо</b> или <b>Ctrl +</b> / <b>Ctrl −</b> – масштаб; <b>Ctrl 0</b> – показать всё<br>
<b>Средняя кнопка мыши</b> – сдвиг холста; правая кнопка – контекстное меню</p>
)HTML"));
}

// Обновление состояния элементов интерфейса

void MainWindow::updateActions()
{
    int nodes = 0, edges = 0;
    scene_->selectionCounts(nodes, edges);
    ui->actDelete->setEnabled(nodes + edges > 0);
    ui->actReverse->setEnabled(edges > 0);
    ui->actEditCap->setEnabled(edges > 0);
    ui->actToggleFail->setEnabled(nodes + edges > 0);
    ui->actSetSource->setEnabled(nodes == 1);
    ui->actSetSink->setEnabled(nodes == 1);
}

void MainWindow::refreshIssues()
{
    QStringList errs, warns;
    scene_->collectIssues(errs, warns);

    ui->listIssues->clear();
    for (const QString& e : errs) {
        auto* it = new QListWidgetItem(QStringLiteral("✖ ") + e, ui->listIssues);
        it->setForeground(QColor(180, 20, 40));
    }
    for (const QString& w : warns) {
        auto* it = new QListWidgetItem(QStringLiteral("⚠ ") + w, ui->listIssues);
        it->setForeground(QColor(170, 100, 0));
    }
    if (errs.isEmpty() && warns.isEmpty()) {
        auto* it = new QListWidgetItem(QStringLiteral("✔ Замечаний нет."), ui->listIssues);
        it->setForeground(QColor(30, 130, 60));
    }
    const int total = errs.size() + warns.size();
    ui->tabs->setTabText(ui->tabs->indexOf(ui->tabIssues),
                         total ? QStringLiteral("Проверка (%1)").arg(total) : QStringLiteral("Проверка"));

    QString text, color;
    if (scene_->nodeCount() == 0)  { text = QStringLiteral("● Сеть пуста"); color = QStringLiteral("#707070"); }
    else if (!errs.isEmpty())      { text = QStringLiteral("● Ошибок: %1").arg(errs.size()); color = QStringLiteral("#b4142a"); }
    else if (!warns.isEmpty())     { text = QStringLiteral("● Предупреждений: %1").arg(warns.size()); color = QStringLiteral("#aa6400"); }
    else                           { text = QStringLiteral("● Сеть корректна"); color = QStringLiteral("#1e823c"); }
    labelState_->setText(text);
    labelState_->setStyleSheet(QStringLiteral("QLabel { color: %1; font-weight: bold; padding: 0 8px; }").arg(color));
    labelCounts_->setText(QStringLiteral("Узлов: %1   Рёбер: %2").arg(scene_->nodeCount()).arg(scene_->edgeCount()));

    ui->actCompute->setEnabled(errs.isEmpty());   // блокировка расчёта при ошибках
    ui->actStep->setEnabled(errs.isEmpty());
    ui->actRobust->setEnabled(errs.isEmpty());
}

void MainWindow::onResultInvalidated()
{
    if (stepMode_) leaveStepMode();   // правка сети устарила результат – пошаговый режим закрывается
    ui->tableEdges->setRowCount(0);
    ui->labelSummary->setText(QStringLiteral(
        "<i>Расчёт не выполнен или устарел после правки сети.<br>Нажмите «Рассчитать» (F5).</i>"));
}

void MainWindow::onModified()
{
    if (!dirty_) setDirty(true);
}

void MainWindow::setDirty(bool d)
{
    dirty_ = d;
    updateTitle();
}

void MainWindow::updateTitle()
{
    const QString name = currentPath_.isEmpty() ? QStringLiteral("Без имени")
                                                : QFileInfo(currentPath_).fileName();
    setWindowTitle(name + QStringLiteral("[*] — ПС «Поток»"));
    setWindowModified(dirty_);
}

// Запуск расчёта и отображение результатов

void MainWindow::onCompute()
{
    if (stepMode_) leaveStepMode();
    ResultSummary r;
    if (!scene_->compute(algoCombo_->currentIndex(), r)) {
        ui->labelSummary->setText(QStringLiteral("<span style='color:#b4142a'><b>Расчёт не выполнен:</b> %1</span>")
                                      .arg(r.error.toHtmlEscaped()));
        ui->tableEdges->setRowCount(0);
        ui->tabs->setCurrentWidget(ui->tabResult);
        statusBar()->showMessage(QStringLiteral("Расчёт не выполнен."), 5000);
        return;
    }
    showResult(r);
    statusBar()->showMessage(QStringLiteral("Максимальный поток: %1 (%2, %3 мс).")
                                 .arg(r.maxFlow).arg(r.algorithm).arg(r.elapsedMs, 0, 'f', 3), 8000);
}

// Пункт меню «Расчёт → Устойчивость сети…»: показывает окно и запускает анализ
void MainWindow::openRobustness()
{
    if (robustDlg_ && robustDlg_->isVisible()) {    // окно уже открыто – просто вынести вперёд
        robustDlg_->raise();
        robustDlg_->activateWindow();
        return;
    }
    if (!runRobustness()) return;
    robustDlg_->show();
    robustDlg_->raise();
    robustDlg_->activateWindow();
}


// Снимает копию сети со сцены и запускает анализ в окне. Возвращает false, если анализ невозможен
bool MainWindow::runRobustness()
{
    core::FlowNetwork net;
    QVector<int> edgeIds;
    QString err;
    if (!scene_->buildAnalysisNetwork(net, edgeIds, &err)) {
        QMessageBox::information(this, QStringLiteral("Устойчивость сети"),
                                 QStringLiteral("Анализ невозможен: ") + err);
        return false;
    }


    if (!robustDlg_) {
        robustDlg_ = new RobustnessDialog(this);
        connect(robustDlg_, &RobustnessDialog::rerunRequested, this, [this] { runRobustness(); });
        connect(robustDlg_, &RobustnessDialog::showElementRequested, this,
                [this](bool isNode, int id) {
            int sceneId = id;
            if (!isNode) {                                  // ребро: номер в ядре -> id на сцене
                if (id < 0 || id >= robustEdgeIds_.size()) return;
                sceneId = robustEdgeIds_[id];
            }
            QGraphicsItem* it = scene_->findElement(isNode, sceneId);
            if (!it) {
                statusBar()->showMessage(QStringLiteral("Элемент не найден: сеть была изменена."), 5000);
                return;
            }
            scene_->clearSelection();
            it->setSelected(true);
            ui->view->ensureVisible(it, 150, 150);
        });
        // любое изменение структуры сети делает результаты анализа устаревшими
        connect(scene_, &GraphScene::structureChanged, robustDlg_, &RobustnessDialog::markStale);
        connect(scene_, &GraphScene::cleared, robustDlg_, &RobustnessDialog::markStale);
    }
    robustEdgeIds_ = edgeIds;
    robustDlg_->start(net);
    return true;
}

void MainWindow::showResult(const ResultSummary& r)
{
    ui->labelSummary->setText(
        QStringLiteral("<p style='font-size:13pt'><b>Максимальный поток: %1</b></p>"
                       "Пропускная способность минимального разреза: <b>%2</b>"
                       " (%3)<br>Рёбер в разрезе: <b>%4</b><br>Алгоритм: %5<br>Время: %6 мс")
            .arg(r.maxFlow).arg(r.cutCapacity)
            .arg(r.maxFlow == r.cutCapacity ? QStringLiteral("совпадает с потоком ✔")
                                            : QStringLiteral("НЕ совпадает с потоком!"))
            .arg(r.cutEdgeCount).arg(r.algorithm).arg(r.elapsedMs, 0, 'f', 3));

    QTableWidget* t = ui->tableEdges;
    t->setSortingEnabled(false);
    t->setRowCount(r.rows.size());
    auto cell = [](const QVariant& v) {
        auto* it = new QTableWidgetItem;
        it->setData(Qt::DisplayRole, v);
        it->setTextAlignment(Qt::AlignCenter);
        return it;
    };
    for (int i = 0; i < r.rows.size(); ++i) {
        const ResultRow& row = r.rows[i];
        const double load = row.capacity ? qRound(1000.0 * row.flow / row.capacity) / 10.0 : 0.0;
        QTableWidgetItem* items[5] = {
            cell(QStringLiteral("%1 → %2").arg(row.from).arg(row.to)),
            cell(QVariant::fromValue(row.flow)),
            cell(QVariant::fromValue(row.capacity)),
            cell(load),
            cell(row.inCut ? QStringLiteral("да") : QStringLiteral("–"))};
        for (int c = 0; c < 5; ++c) {
            if (row.inCut) items[c]->setBackground(QColor(214, 228, 255));
            if (row.failed) {
                items[c]->setForeground(QColor(150, 150, 150));
                items[c]->setToolTip(QStringLiteral("Ребро отключено (имитация отказа)"));
            }
            t->setItem(i, c, items[c]);
        }
    }
    t->setSortingEnabled(true);
    ui->tabs->setCurrentWidget(ui->tabResult);
}

// Пункт «Отчёт…»: формирует PDF или HTML по текущему результату расчёта
void MainWindow::exportReport()
{
    const QString title = QStringLiteral("Отчёт о расчёте");
    if (scene_->nodeCount() == 0) {
        QMessageBox::information(this, title, QStringLiteral("Сеть пуста – отчёт строить не из чего."));
        return;
    }
    if (!scene_->lastResult()) {
        QMessageBox::information(this, title,
            QStringLiteral("Нет актуального результата расчёта.\nСначала нажмите «Рассчитать» (F5)."));
        return;
    }
    if (stepMode_) leaveStepMode();            // на схеме в отчёте должен быть итоговый вид
    const ResultSummary* res = scene_->lastResult();
    if (!res) return;

    QSettings st;
    const QString dir = st.value("export/dir",
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString();
    const QString base = currentPath_.isEmpty() ? QStringLiteral("potok")
                                                : QFileInfo(currentPath_).completeBaseName();
    QString selected;
    QString path = QFileDialog::getSaveFileName(
        this, title, dir + "/" + base + QStringLiteral("_report.pdf"),
        QStringLiteral("Документ PDF (*.pdf);;Страница HTML (*.html)"), &selected);
    if (path.isEmpty()) return;

    QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix != QStringLiteral("pdf") && suffix != QStringLiteral("html") && suffix != QStringLiteral("htm")) {
        suffix = selected.contains(QStringLiteral("html")) ? QStringLiteral("html") : QStringLiteral("pdf");
        path += "." + suffix;
    }
    st.setValue("export/dir", QFileInfo(path).absolutePath());

    report::Options opt;
    opt.projectName = currentPath_.isEmpty() ? QStringLiteral("Без имени") : QFileInfo(currentPath_).fileName();
    opt.appVersion = QStringLiteral("0.8");

    QString err;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = (suffix == QStringLiteral("pdf"))
        ? report::savePdf(scene_, *res, opt, path, &err)
        : report::saveHtml(scene_, *res, opt, path, &err);
    QGuiApplication::restoreOverrideCursor();

    if (!ok) {
        QMessageBox::warning(this, title, QStringLiteral("Не удалось сохранить отчёт:\n") + err);
        return;
    }
    statusBar()->showMessage(QStringLiteral("Отчёт сохранён: ") + path, 8000);
    if (uih::askYesNo(this, title, QStringLiteral("Отчёт сохранён.\nОткрыть его сейчас?")))
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

// Работа с файлами проекта

bool MainWindow::maybeSave()
{
    if (!dirty_) return true;
    const QString name = currentPath_.isEmpty() ? QStringLiteral("Без имени") : QFileInfo(currentPath_).fileName();
    switch (uih::askSave(this, QStringLiteral("Проект «%1» был изменён.\nСохранить изменения?").arg(name))) {
    case uih::SaveAnswer::Save:    return saveProject();
    case uih::SaveAnswer::Discard: return true;
    default:                       return false;
    }
}

bool MainWindow::doSave(const QString& path)
{
    QString err;
    if (!scene_->saveJson(path, &err)) {
        QMessageBox::critical(this, QStringLiteral("Ошибка сохранения"), err);
        return false;
    }
    currentPath_ = path;
    setDirty(false);
    statusBar()->showMessage(QStringLiteral("Сохранено: ") + path, 5000);
    return true;
}

bool MainWindow::saveProject()
{
    return currentPath_.isEmpty() ? saveProjectAs() : doSave(currentPath_);
}

bool MainWindow::saveProjectAs()
{
    const QString start = currentPath_.isEmpty()
        ? examplesDir(true) + QStringLiteral("/network.json")   // новый проект – в папку examples
        : currentPath_;                                          // уже сохранённый – рядом с его файлом
    QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Сохранить проект"), start,
        QStringLiteral("Проект ПС «Поток» (*.json)"));
    if (path.isEmpty()) return false;
    if (!path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) path += QStringLiteral(".json");
    return doSave(path);
}

void MainWindow::finishLoad(const QString& path)
{
    currentPath_ = path;
    setDirty(false);
    QTimer::singleShot(0, ui->view, &GraphView::fitAll);
}

void MainWindow::newProject()
{
    if (!maybeSave()) return;
    scene_->clearAll();
    ui->view->resetView();
    finishLoad(QString());
}


void MainWindow::openProject()
{
    if (!maybeSave()) return;
    const QString startDir = currentPath_.isEmpty() ? examplesDir(false)
                                                    : QFileInfo(currentPath_).absolutePath();
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Открыть проект"), startDir,
        QStringLiteral("Проект ПС «Поток» (*.json);;Все файлы (*)"));
    if (path.isEmpty()) return;
    QString err;
    ui->view->resetView();
    if (!scene_->loadJson(path, &err)) {
        QMessageBox::warning(this, QStringLiteral("Ошибка открытия"),
                             QStringLiteral("Файл не загружен, текущая сеть не изменена.\n\n") + err);
        return;
    }
    finishLoad(path);
}

void MainWindow::importCsv()
{
    const QString title = QStringLiteral("Импорт списка рёбер (CSV)");
    const QString startDir = currentPath_.isEmpty() ? examplesDir(false)
                                                    : QFileInfo(currentPath_).absolutePath();
    const QString path = QFileDialog::getOpenFileName(
        this, title, startDir,
        QStringLiteral("Список рёбер (*.csv *.txt);;Все файлы (*)"));
    if (path.isEmpty()) return;

    // 1. читаем и проверяем файл; сеть при этом не трогаем
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, title, QStringLiteral("Не удалось открыть файл:\n") + f.errorString());
        return;
    }
    if (f.size() > 50LL * 1024 * 1024) {
        QMessageBox::warning(this, title, QStringLiteral("Файл слишком большой (более 50 МБ)."));
        return;
    }
    const QByteArray raw = f.readAll();
    const io::CsvImportResult res =
        io::parseEdgeListCsv(std::string(raw.constData(), static_cast<size_t>(raw.size())));
    if (!res.ok) {
        QMessageBox::warning(this, title,
            QStringLiteral("Файл не импортирован, текущая сеть не изменена.\n\n")
            + QString::fromUtf8(res.error.c_str()));
        return;
    }

    // 2. файл корректен: подтверждаем замену текущей сети
    const bool hadUnsaved = dirty_;
    if (!maybeSave()) return;
    if (!hadUnsaved && scene_->nodeCount() > 0 &&
        !uih::askYesNo(this, title, QStringLiteral("Текущая сеть будет заменена импортированной.\nПродолжить?")))
        return;

    // 3. импорт
    ui->view->resetView();
    const bool rolesAssigned = scene_->importEdgeList(res);
    finishLoad(QString());
    setDirty(true);                 // у импортированной сети ещё нет файла проекта

    QString msg = QStringLiteral("Импортировано: узлов %1, рёбер %2. ")
                      .arg(res.nodeIds.size()).arg(res.edges.size());
    msg += rolesAssigned
        ? QStringLiteral("Исток и сток определены автоматически (узлы без входящих и без исходящих рёбер).")
        : QStringLiteral("Исток и сток однозначно не определены: выделите узел и назначьте их вручную.");
    statusBar()->showMessage(msg, 12000);
}

void MainWindow::closeEvent(QCloseEvent* e)
{
    if (!maybeSave()) { e->ignore(); return; }
    if (robustDlg_) robustDlg_->close();   // остановить анализ, если он идёт
    QSettings s;
    s.setValue(QStringLiteral("window/geometry"), saveGeometry());
    s.setValue(QStringLiteral("view/showCut"), ui->actShowCut->isChecked());
    e->accept();
}

// Контекстное меню сцены

void MainWindow::onViewContextMenu(const QPoint& pos)
{
    const QPointF sp = ui->view->mapToScene(pos);
    QGraphicsItem* it = scene_->itemAt(sp, ui->view->transform());
    QMenu menu(this);
    QAction* addHere = nullptr;

    if (it) {
        if (!it->isSelected()) { scene_->clearSelection(); it->setSelected(true); }
        if (it->type() == EdgeItem::Type) {
            menu.addAction(ui->actEditCap);
            menu.addAction(ui->actReverse);
            menu.addAction(ui->actToggleFail);
        } else if (it->type() == NodeItem::Type) {
            menu.addAction(ui->actSetSource);
            menu.addAction(ui->actSetSink);
            menu.addAction(ui->actToggleFail);
        }
        menu.addSeparator();
        menu.addAction(ui->actDelete);
    } else {
        addHere = menu.addAction(QStringLiteral("Добавить узел здесь"));
        menu.addSeparator();
        menu.addAction(ui->actFitAll);
        menu.addAction(ui->actSelectAll);
        menu.addSeparator();
        menu.addAction(ui->actRestoreAll);
    }
    QAction* chosen = menu.exec(ui->view->viewport()->mapToGlobal(pos));
    if (addHere && chosen == addHere) scene_->addNode(sp);
}

// Пошаговый просмотр работы алгоритма


void MainWindow::setupSteps()
{
    connect(ui->actStep, &QAction::toggled, this, &MainWindow::onStepToggled);
    connect(ui->btnStepFirst, &QPushButton::clicked, this, [this] { goToStep(0); });
    connect(ui->btnStepPrev,  &QPushButton::clicked, this, [this] { goToStep(stepIndex_ - 1); });
    connect(ui->btnStepNext,  &QPushButton::clicked, this, [this] { goToStep(stepIndex_ + 1); });
    connect(ui->btnStepLast,  &QPushButton::clicked, this, [this] { goToStep(1 << 30); });
    connect(ui->listSteps, &QListWidget::currentRowChanged, this, [this](int row) {
        if (stepMode_ && row >= 0 && row != stepIndex_) goToStep(row);
    });
    leaveStepMode();   // начальное состояние: панель выключена
}


void MainWindow::onStepToggled(bool on)
{
    if (!on) { leaveStepMode(); return; }

    auto uncheck = [this] { QSignalBlocker b(ui->actStep); ui->actStep->setChecked(false); };

    if (!scene_->lastResult()) {            // результата нет – считаем выбранным алгоритмом
        ResultSummary r;
        if (!scene_->compute(algoCombo_->currentIndex(), r)) {
            uncheck();
            QMessageBox::information(this, QStringLiteral("Пошаговый режим"),
                                     QStringLiteral("Расчёт невозможен: ") + r.error);
            return;
        }
        showResult(r);
    }
    const ResultSummary* res = scene_->lastResult();
    if (!res || res->steps.isEmpty()) {
        uncheck();
        QMessageBox::information(this, QStringLiteral("Пошаговый режим"),
            QStringLiteral("Увеличивающих путей нет: максимальный поток равен 0, показывать нечего."));
        return;
    }

    {
        QSignalBlocker b(ui->listSteps);
        ui->listSteps->clear();
        ui->listSteps->addItem(QStringLiteral("Начало: поток 0"));
        const auto idx = edgeIndex(*res);
        for (int i = 0; i < res->steps.size(); ++i) {
            const StepRow& st = res->steps[i];
            ui->listSteps->addItem(QStringLiteral("Шаг %1: %2  (+%3, всего %4)")
                .arg(i + 1).arg(stepPathText(idx, st)).arg(st.bottleneck).arg(st.totalAfter));
        }
        ui->listSteps->addItem(QStringLiteral("Итог: минимальный разрез"));
    }
    stepMode_ = true;
    ui->actShowResults->setChecked(true);
    ui->tabs->setCurrentWidget(ui->tabSteps);
    goToStep(0);
}


void MainWindow::goToStep(int k)
{
    const ResultSummary* r = scene_->lastResult();
    if (!stepMode_ || !r) return;
    const int n = r->steps.size();
    k = qBound(0, k, n + 1);
    stepIndex_ = k;
    scene_->showStep(k);

    QString text;
    if (k == 0) {
        text = QStringLiteral("<b>Начало.</b> Поток равен 0.<br>Нажмите «Вперёд», чтобы увидеть первый путь.");
    } else if (k <= n) {
        const StepRow& st = r->steps[k - 1];
        const auto idx = edgeIndex(*r);
        text = QStringLiteral("<b>Шаг %1 из %2</b><br>Путь: %3<br>"
                              "Добавлено потока: <b>+%4</b> (ограничено самым «узким» ребром пути)<br>"
                              "Поток после шага: <b>%5</b>")
                   .arg(k).arg(n).arg(stepPathText(idx, st)).arg(st.bottleneck).arg(st.totalAfter);
        QStringList back;
        for (int j = 0; j < st.edgeIds.size(); ++j)
            if (st.reverse[j])
                if (const ResultRow* row = idx.value(st.edgeIds[j], nullptr))
                    back << QStringLiteral("%1→%2").arg(row->from).arg(row->to);
        if (!back.isEmpty())
            text += QStringLiteral("<br><i>Возврат: на ребре %1 поток уменьшен на %2.</i>")
                        .arg(back.join(QStringLiteral(", "))).arg(st.bottleneck);
    } else {
        text = QStringLiteral("<b>Итог.</b> Максимальный поток: <b>%1</b>.<br>"
                              "Синим выделен минимальный разрез.").arg(r->maxFlow);
    }
    ui->labelStep->setText(text);
    { QSignalBlocker b(ui->listSteps); ui->listSteps->setCurrentRow(k); }
    ui->btnStepFirst->setEnabled(k > 0);
    ui->btnStepPrev->setEnabled(k > 0);
    ui->btnStepNext->setEnabled(k < n + 1);
    ui->btnStepLast->setEnabled(k < n + 1);
}


void MainWindow::leaveStepMode()
{
    if (stepMode_) {
        stepMode_ = false;
        scene_->showStep(1 << 30);       // вернуть итоговый вид (если результат ещё актуален)
    }
    { QSignalBlocker b(ui->actStep); ui->actStep->setChecked(false); }
    { QSignalBlocker b(ui->listSteps); ui->listSteps->clear(); }
    ui->labelStep->setText(QStringLiteral(
        "Пошаговый режим выключен.<br>Включите: Расчёт → Пошаговый режим (F6)."));
    ui->btnStepFirst->setEnabled(false);
    ui->btnStepPrev->setEnabled(false);
    ui->btnStepNext->setEnabled(false);
    ui->btnStepLast->setEnabled(false);
}