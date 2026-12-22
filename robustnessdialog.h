#pragma once
#include <QDialog>
#include <QFutureWatcher>
#include <QTimer>
#include <atomic>

#include "core/flownetwork.h"
#include "core/robustness.h"

namespace Ui { class RobustnessDialog; }

// Окно «Устойчивость сети»: запускает анализ отказов в отдельном потоке,
// показывает таблицу влияния каждого ребра и узла на максимальный поток
// Окно работает с КОПИЕЙ сети, поэтому правка схемы во время анализа ему не мешает
class RobustnessDialog : public QDialog
{
    Q_OBJECT
public:
    explicit RobustnessDialog(QWidget* parent = nullptr);
    ~RobustnessDialog() override;

    // Запускает анализ для переданной копии сети (предыдущий анализ, если идёт, отменяется)
    void start(const core::FlowNetwork& net);

    // Сеть на схеме изменилась: результаты больше не соответствуют схеме
    void markStale();

signals:
    void rerunRequested();                            // кнопка «Пересчитать»
    void showElementRequested(bool isNode, int id);   // «Показать на схеме»

public slots:
    void reject() override;                           // Закрыть / Esc / крестик

private slots:
    void onFinished();
    void onTick();
    void onCancel();
    void onShow();
    void onExport();
    void refillTable();

private:
    void cancelAndWait();
    void updateInfo();
    void updateUi();

    Ui::RobustnessDialog* ui;
    QFutureWatcher<core::RobustnessResult> watcher_;
    QTimer timer_;                       // опрос прогресса из потока GUI
    std::atomic<int> done_{0};
    std::atomic<int> total_{0};
    std::atomic<bool> cancel_{false};
    core::RobustnessResult result_;
    bool hasResult_ = false;
    bool running_ = false;
    bool stale_ = false;
};