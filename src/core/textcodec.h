#pragma once

#include <QByteArray>
#include <QString>
#include <QStringDecoder>
#include <QVector>
#include <memory>

// Кодировки текстовых файлов: определение, чтение кусками, запись.
// UTF-8/UTF-16 — средствами Qt; однобайтовые (Windows-1251, KOI8-R, CP866…) —
// своими таблицами, чтобы работать одинаково на всех платформах (Qt под
// Windows собирается без ICU и этих кодировок не знает).
namespace TextCodec {

struct Info
{
    QString id;      // "utf-8", "utf-8-bom", "windows-1251"…
    QString label;   // для меню
};

QVector<Info> all();
QString label(const QString &id);
QString shortLabel(const QString &id);   // для статус-бара: "UTF-8", "Windows-1251"

// По первым байтам файла: BOM, корректный UTF-8, иначе — однобайтовая кодировка
// (кириллица угадывается по частоте букв: Windows-1251 / KOI8-R / CP866).
QString detect(const QByteArray &sample);

QByteArray bom(const QString &id);       // BOM, который пишется в начало файла
int bomLength(const QByteArray &head, const QString &id);

// Потоковое декодирование: кусок может обрываться посреди многобайтового символа
class Decoder
{
public:
    explicit Decoder(const QString &id);
    QString decode(const QByteArray &chunk);
private:
    QString m_id;
    int m_table = -1;
    std::unique_ptr<QStringDecoder> m_qt;
};

// lossy — в кодировке нет каких-то символов (заменены на '?')
QByteArray encode(const QString &text, const QString &id, bool *lossy = nullptr);

} // namespace TextCodec
