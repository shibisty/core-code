#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

class ToolHost;

// Что чат с ИИ может узнать о редакторе и попросить у него. Реализует MainWindow.
class AiHost
{
public:
    virtual ~AiHost() = default;
    virtual ToolHost *aiToolHost() = 0;              // подключение, корень, текущая папка
    virtual QString aiConnectionName() const = 0;    // "" — ничего не подключено
    virtual QString aiCurrentFile() const = 0;
    virtual QString aiSelectedText() const = 0;
    virtual QStringList aiOpenFiles() const = 0;
    virtual bool aiIsFileDirty(const QString &path) const = 0;
    virtual void aiOpenFile(const QString &path, int line) = 0;
    virtual void aiFileChanged(const QString &path) = 0; // файл изменён ИИ: перечитать вкладку, обновить дерево
};

// Инструменты ИИ. Чтение (папки, файлы, поиск, git) выполняется сразу; изменения
// (запись, правка, удаление, команды) — по правилам из настроек: «только чтение»,
// «спрашивать» или «разрешать всё». Всё, что касается сервера, идёт через отдельное
// подключение инструментов (ToolHost::toolConnection) в рабочем потоке.
namespace AiTools {

enum class Kind { Read, Modify };

struct Tool
{
    QString name;
    QString description;   // для модели (по-английски)
    QJsonObject schema;    // JSON Schema аргументов
    Kind kind = Kind::Read;
};

struct Result
{
    QString text;          // что увидит модель
    bool error = false;
};

using Confirm = std::function<void(const QString &title, const QString &details, std::function<void(bool)> done)>;
using Done = std::function<void(const Result &)>;

enum class Policy { ReadOnly, Ask, AllowAll };
Policy policy(const QString &settingsKey = QStringLiteral("ai/permissions"));
QString policyCode(Policy p);
Policy policyFromCode(const QString &code);

void setHost(AiHost *host);

const QVector<Tool> &tools();
const Tool *find(const QString &name);
QVector<Tool> toolsFor(Policy p);   // при «только чтение» изменяющие инструменты не показываются
QString displayName(const QString &toolName); // «Reading file» и т. п. — для чата

void call(const QString &name, const QJsonObject &args, Policy policy, const Confirm &confirm, const Done &done);

// Что сейчас открыто — для системной подсказки
QString contextSummary();

} // namespace AiTools
