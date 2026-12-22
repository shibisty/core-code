#pragma once

#include <QFrame>
#include <QHash>
#include <functional>

class QTabWidget;

// Правая боковая панель с вкладками: Claude (чат), Git и т. д.
// Страница может создаваться лениво — при первом открытии вкладки
// (Git не запускает git на сервере, пока его не открыли).
class SidePanel : public QFrame
{
    Q_OBJECT
public:
    explicit SidePanel(QWidget *parent = nullptr);

    // Готовая страница
    void addPage(const QString &id, const QString &title, QWidget *page);
    // Страница, которую создаст factory при первом показе
    void addLazyPage(const QString &id, const QString &title, std::function<QWidget *()> factory);

    void setCurrent(const QString &id);       // создаёт ленивую страницу при необходимости
    QString currentId() const;
    QWidget *page(const QString &id) const;   // nullptr, если ещё не создана
    QWidget *ensurePage(const QString &id);   // создать ленивую, если нужно
    void setTitle(const QString &id, const QString &title);
    QList<QWidget *> pages() const;           // созданные страницы

signals:
    void currentChanged(const QString &id);
    void pageCreated(const QString &id, QWidget *page);

private:
    int indexOf(const QString &id) const;

    QTabWidget *m_tabs;
    QHash<QString, std::function<QWidget *()>> m_factories; // ещё не созданные
};
