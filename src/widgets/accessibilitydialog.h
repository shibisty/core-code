#pragma once

#include <QDialog>
#include <QMap>
#include <QVariant>
#include <functional>

class QCheckBox;
class QComboBox;
class QFontComboBox;
class QLabel;
class QSpinBox;
class QDialogButtonBox;
class QFormLayout;

// Доступность и оформление: язык, тема (в том числе высокого контраста),
// размер шрифта интерфейса, шрифт редактора, масштаб боковых панелей,
// ширина и мигание курсора. Показывается при первом запуске и из
// View → Accessibility & Appearance…
//
// Изменения применяются сразу (окно за диалогом меняется на глазах) через
// колбэки; Cancel возвращает всё, как было до открытия.
class AccessibilityDialog : public QDialog
{
    Q_OBJECT
public:
    struct Hooks {
        std::function<void()> apply;                       // перечитать настройки и применить
        std::function<void(const QString &)> setLanguage;  // сменить язык интерфейса
    };

    AccessibilityDialog(const Hooks &hooks, bool firstRun, QWidget *parent = nullptr);

    static bool firstRunDone();
    static void markFirstRunDone();

protected:
    void reject() override;
    void changeEvent(QEvent *e) override;

private:
    void load();             // настройки -> поля
    void retranslate();
    void fillThemes();
    void restoreDefaults();
    void changed();          // поля -> настройки, применить
    void fitToContents();

    Hooks m_hooks;
    bool m_firstRun = false;
    bool m_loading = false;
    QMap<QString, QVariant> m_snapshot; // ключ -> значение до открытия (невалидное — ключа не было)
    QString m_snapshotLanguage;

    QLabel *m_intro;
    QFormLayout *m_form;
    QComboBox *m_language;
    QComboBox *m_theme;
    QComboBox *m_uiFont;
    QFontComboBox *m_editorFamily;
    QSpinBox *m_editorSize;
    QSpinBox *m_tree;
    QSpinBox *m_chat;
    QSpinBox *m_bottom;
    QSpinBox *m_caretWidth;
    QCheckBox *m_caretBlink;
    QLabel *m_note;
    QDialogButtonBox *m_buttons;
};
