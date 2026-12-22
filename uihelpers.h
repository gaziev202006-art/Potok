#pragma once
// Диалоги с русскими кнопками (не зависят от наличия перевода Qt)
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QString>
#include <QWidget>

namespace uih {

// Вопрос «Да / Нет». По умолчанию выбрано «Нет»
inline bool askYesNo(QWidget* parent, const QString& title, const QString& text,
                     bool defaultYes = false)
{
    QMessageBox box(QMessageBox::Question, title, text, QMessageBox::NoButton, parent);
    QPushButton* yes = box.addButton(QStringLiteral("Да"), QMessageBox::YesRole);
    QPushButton* no  = box.addButton(QStringLiteral("Нет"), QMessageBox::NoRole);
    box.setDefaultButton(defaultYes ? yes : no);
    box.setEscapeButton(no);
    box.exec();
    return box.clickedButton() == yes;
}

enum class SaveAnswer { Save, Discard, Cancel };

// «Сохранить / Не сохранять / Отмена»
inline SaveAnswer askSave(QWidget* parent, const QString& text)
{
    QMessageBox box(QMessageBox::Warning, QStringLiteral("Несохранённые изменения"),
                    text, QMessageBox::NoButton, parent);
    QPushButton* save    = box.addButton(QStringLiteral("Сохранить"), QMessageBox::AcceptRole);
    QPushButton* discard = box.addButton(QStringLiteral("Не сохранять"), QMessageBox::DestructiveRole);
    QPushButton* cancel  = box.addButton(QStringLiteral("Отмена"), QMessageBox::RejectRole);
    box.setDefaultButton(save);
    box.setEscapeButton(cancel);
    box.exec();
    if (box.clickedButton() == save)    return SaveAnswer::Save;
    if (box.clickedButton() == discard) return SaveAnswer::Discard;
    return SaveAnswer::Cancel;
}

// Ввод целого числа с русскими кнопками
inline bool getInt(QWidget* parent, const QString& title, const QString& label,
                   int value, int minValue, int maxValue, int& result)
{
    QInputDialog dlg(parent);
    dlg.setInputMode(QInputDialog::IntInput);
    dlg.setWindowTitle(title);
    dlg.setLabelText(label);
    dlg.setIntRange(minValue, maxValue);
    dlg.setIntValue(value);
    dlg.setOkButtonText(QStringLiteral("OK"));
    dlg.setCancelButtonText(QStringLiteral("Отмена"));
    if (dlg.exec() != QDialog::Accepted)
        return false;
    result = dlg.intValue();
    return true;
}

} // namespace uih