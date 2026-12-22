#pragma once
#include <QHeaderView>
#include <QResizeEvent>
#include <QVector>

// Горизонтальный заголовок таблицы, всегда занимающий всю ширину таблицы
// Ширина столбцов хранится как доли от целого:
//  - при изменении размера таблицы столбцы масштабируются пропорционально;
//  - при перетаскивании границы меняются два соседних столбца (сумма постоянна);
//  - ни один столбец не уже minimumSectionSize()
class FitHeader : public QHeaderView
{
public:
    explicit FitHeader(QWidget* parent = nullptr)
        : QHeaderView(Qt::Horizontal, parent)
    {
        setSectionResizeMode(QHeaderView::Interactive);
        setStretchLastSection(false);
        setSectionsMovable(false);
        setSectionsClickable(false);
        setHighlightSections(false);
        setDefaultAlignment(Qt::AlignCenter);
        setMinimumSectionSize(56);
        connect(this, &QHeaderView::sectionResized, this,
                [this](int i, int oldSize, int newSize) { onUserResize(i, oldSize, newSize); });
    }

    // Начальные доли столбцов (любые положительные числа, нормализуются)
    void setWeights(const QVector<int>& w)
    {
        double sum = 0;
        for (int v : w) sum += v;
        weights_.clear();
        if (sum <= 0) return;
        for (int v : w) weights_.push_back(v / sum);
        fit();
    }

protected:
    void resizeEvent(QResizeEvent* e) override
    {
        QHeaderView::resizeEvent(e);
        fit();
    }

private:
    // Расставить ширины по долям
    void fit()
    {
        const int n = count();
        if (n == 0 || weights_.size() != n || width() <= 0) return;
        busy_ = true;
        const int total = width();
        const int minW  = minimumSectionSize();
        int used = 0;
        for (int k = 0; k < n - 1; ++k) {
            const int w = qMax(minW, qRound(weights_[k] * total));
            resizeSection(k, w);
            used += w;
        }
        resizeSection(n - 1, qMax(minW, total - used));
        busy_ = false;
    }

    // Пользователь двигает границу столбца i: левый берёт, правый отдаёт
    void onUserResize(int i, int /*oldSize*/, int newSize)
    {
        if (busy_ || count() < 2 || weights_.size() != count()) return;
        const int n = count();
        if (i >= n - 1) {            // правый край последнего столбца двигать нельзя
            fit();
            return;
        }
        busy_ = true;
        const int minW = minimumSectionSize();
        const int pair = sectionSize(i) + sectionSize(i + 1);
        const int left = qBound(minW, newSize, pair - minW);
        resizeSection(i, left);
        resizeSection(i + 1, pair - left);

        double total = 0;
        for (int k = 0; k < n; ++k) total += sectionSize(k);
        if (total > 0)
            for (int k = 0; k < n; ++k) weights_[k] = sectionSize(k) / total;
        busy_ = false;
    }

    QVector<double> weights_;
    bool busy_ = false;
};