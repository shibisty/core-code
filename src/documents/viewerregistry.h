#pragma once

#include <QString>
#include <QHash>
#include <functional>
#include "documentview.h"

// Сопоставляет расширения файлов с фабрикой нужного DocumentView. Если
// расширение не зарегистрировано ни за одним типом — используется фабрика
// по умолчанию (обычный текстовый редактор).
class ViewerRegistry
{
public:
    using Factory = std::function<DocumentView *(QWidget *parent)>;

    static ViewerRegistry &instance();

    void registerExtensions(const QStringList &extensions, Factory factory);
    void setDefaultFactory(Factory factory);

    // Создаёт вьювер, подходящий для файла fileName (по расширению).
    DocumentView *create(const QString &fileName, QWidget *parent) const;

    // Создаёт вьювер конкретного зарегистрированного типа явно — например,
    // для пункта контекстного меню "Открыть как Hex" вне зависимости от
    // расширения файла.
    DocumentView *createByExtensionHint(const QString &extensionHint, QWidget *parent) const;

private:
    QHash<QString, Factory> m_byExtension; // расширение в нижнем регистре -> фабрика
    Factory m_defaultFactory;
};
