#pragma once
#include <QMainWindow>
#include <QString>
#include <QVector>

class QComboBox;
class QLabel;
class QMenu;
class RobustnessDialog;
class GraphScene;
struct ResultSummary;
namespace Ui { class MainWindow; }

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

protected:
    void closeEvent(QCloseEvent* e) override;
    QMenu* createPopupMenu() override;      // nullptr: панели нельзя скрыть через контекстное меню

private slots:
    void onCompute();
    void onViewContextMenu(const QPoint& pos);
    void updateActions();
    void refreshIssues();
    void onResultInvalidated();
    void onModified();
    void onStepToggled(bool on);

private:
    void setupToolbarExtras();
    void setupActions();
    void setupStatusBar();
    void setupResultTable();
    void fillLegend();
    void showResult(const ResultSummary& r);
    void setupSteps();
    void goToStep(int k);
    void leaveStepMode();

    bool maybeSave();
    bool saveProject();
    bool saveProjectAs();
    bool doSave(const QString& path);
    void newProject();
    void openProject();
    void importCsv();
    void openRobustness();
    void exportReport();
    bool runRobustness();
    void finishLoad(const QString& path);
    void setDirty(bool d);
    void updateTitle();

    Ui::MainWindow* ui;
    GraphScene* scene_ = nullptr;
    QComboBox* algoCombo_ = nullptr;
    QLabel* labelCounts_ = nullptr;
    QLabel* labelState_ = nullptr;
    QString currentPath_;
    bool dirty_ = false;
    bool stepMode_ = false;
    int stepIndex_ = 0;

    RobustnessDialog* robustDlg_ = nullptr;
    QVector<int> robustEdgeIds_;       // номер ребра в ядре -> id ребра на сцене (для текущего анализа)
};