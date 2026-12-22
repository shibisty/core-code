#include "textcodec.h"
#include "textcodectables.h"

#include <QCoreApplication>
#include <QHash>
#include <QStringEncoder>
#include <iterator>

namespace TextCodec {

namespace {

constexpr int kTableCount = int(std::size(TextCodecTables::kTables));

int tableIndex(const QString &id)
{
    for (int i = 0; i < kTableCount; ++i)
        if (id == QLatin1String(TextCodecTables::kTables[i].id))
            return i;
    return -1;
}

QStringConverter::Encoding qtEncoding(const QString &id)
{
    if (id == QLatin1String("utf-16le"))
        return QStringConverter::Utf16LE;
    if (id == QLatin1String("utf-16be"))
        return QStringConverter::Utf16BE;
    return QStringConverter::Utf8;
}

const QHash<char16_t, uchar> &reverse(int table)
{
    static QHash<char16_t, uchar> cache[kTableCount];
    QHash<char16_t, uchar> &h = cache[table];
    if (h.isEmpty()) {
        for (int i = 0; i < 128; ++i)
            h.insert(TextCodecTables::kTables[table].high[i], uchar(0x80 + i));
    }
    return h;
}

// Оценка «похоже на русский текст»: частые строчные буквы дают очки
int cyrillicScore(const QString &s)
{
    static const QString common = QStringLiteral("оеаинтсрвлкмдпуяыьгзбчйхжшюцщэфъё");
    int score = 0;
    for (QChar c : s) {
        const int i = common.indexOf(c);
        if (i >= 0)
            score += i < 10 ? 3 : 1;
        else if (c.unicode() >= 0x0410 && c.unicode() <= 0x042F)
            score += 0; // заглавные нейтральны: в неверной кодировке их слишком много
        else if (c.unicode() >= 0x2500 && c.unicode() <= 0x257F)
            score -= 2; // псевдографика — признак неверной таблицы
    }
    return score;
}

} // namespace

QVector<Info> all()
{
    QVector<Info> out{{QStringLiteral("utf-8"), QStringLiteral("UTF-8")},
                      {QStringLiteral("utf-8-bom"), QStringLiteral("UTF-8 with BOM")},
                      {QStringLiteral("utf-16le"), QStringLiteral("UTF-16 LE")},
                      {QStringLiteral("utf-16be"), QStringLiteral("UTF-16 BE")}};
    for (const auto &t : TextCodecTables::kTables)
        out.append({QString::fromLatin1(t.id), QString::fromLatin1(t.label)});
    return out;
}

QString label(const QString &id)
{
    for (const Info &i : all())
        if (i.id == id)
            return i.label;
    return id;
}

QString shortLabel(const QString &id)
{
    if (id == QLatin1String("utf-8"))
        return QStringLiteral("UTF-8");
    if (id == QLatin1String("utf-8-bom"))
        return QStringLiteral("UTF-8 BOM");
    if (id == QLatin1String("utf-16le"))
        return QStringLiteral("UTF-16 LE");
    if (id == QLatin1String("utf-16be"))
        return QStringLiteral("UTF-16 BE");
    if (id == QLatin1String("ibm866"))
        return QStringLiteral("CP866");
    QString s = id;
    if (s.startsWith(QLatin1String("windows-")))
        s = QStringLiteral("Windows-") + s.mid(8);
    return s.toUpper().replace(QLatin1String("WINDOWS-"), QLatin1String("Windows-"));
}

QString detect(const QByteArray &sample)
{
    if (sample.startsWith("\xEF\xBB\xBF"))
        return QStringLiteral("utf-8-bom");
    if (sample.startsWith("\xFF\xFE"))
        return QStringLiteral("utf-16le");
    if (sample.startsWith("\xFE\xFF"))
        return QStringLiteral("utf-16be");

    // Корректный UTF-8? (последний символ может быть обрезан концом выборки)
    QByteArray s = sample;
    int cut = 0;
    while (cut < 3 && !s.isEmpty() && (uchar(s.at(s.size() - 1 - cut)) & 0xC0) == 0x80)
        ++cut;
    if (cut < s.size() && (uchar(s.at(s.size() - 1 - cut)) & 0xC0) == 0xC0)
        s.chop(cut + 1);
    bool ascii = true;
    for (char c : std::as_const(s))
        if (uchar(c) >= 0x80) {
            ascii = false;
            break;
        }
    if (ascii)
        return QStringLiteral("utf-8");
    QStringDecoder utf8(QStringConverter::Utf8);
    const QString probe = utf8.decode(s); // EncodedData ленивый — конвертируем явно
    Q_UNUSED(probe);
    if (!utf8.hasError())
        return QStringLiteral("utf-8");

    // Однобайтовая: какая из кириллических даёт самый «русский» текст
    QString best = QStringLiteral("windows-1252");
    int bestScore = 20; // меньше — не кириллица
    for (const char *id : {"windows-1251", "koi8-r", "ibm866"}) {
        Decoder d{QString::fromLatin1(id)};
        const int score = cyrillicScore(d.decode(sample.left(64 * 1024)));
        if (score > bestScore) {
            bestScore = score;
            best = QString::fromLatin1(id);
        }
    }
    return best;
}

QByteArray bom(const QString &id)
{
    if (id == QLatin1String("utf-8-bom"))
        return QByteArray("\xEF\xBB\xBF");
    if (id == QLatin1String("utf-16le"))
        return QByteArray("\xFF\xFE");
    if (id == QLatin1String("utf-16be"))
        return QByteArray("\xFE\xFF");
    return QByteArray();
}

int bomLength(const QByteArray &head, const QString &id)
{
    const QByteArray b = bom(id);
    return (!b.isEmpty() && head.startsWith(b)) ? int(b.size()) : 0;
}

Decoder::Decoder(const QString &id) : m_id(id), m_table(tableIndex(id))
{
    if (m_table < 0)
        m_qt = std::make_unique<QStringDecoder>(qtEncoding(id)); // хранит незаконченный символ между кусками
}

QString Decoder::decode(const QByteArray &chunk)
{
    if (m_qt)
        return m_qt->decode(chunk);
    const auto &t = TextCodecTables::kTables[m_table];
    QString out;
    out.resize(chunk.size());
    QChar *d = out.data();
    for (qsizetype i = 0; i < chunk.size(); ++i) {
        const uchar c = uchar(chunk.at(i));
        d[i] = c < 0x80 ? QChar(c) : QChar(t.high[c - 0x80]);
    }
    return out;
}

QByteArray encode(const QString &text, const QString &id, bool *lossy)
{
    const int table = tableIndex(id);
    if (table < 0) {
        QStringEncoder enc(qtEncoding(id));
        return enc.encode(text);
    }
    const auto &rev = reverse(table);
    QByteArray out;
    out.resize(text.size());
    char *d = out.data();
    for (qsizetype i = 0; i < text.size(); ++i) {
        const char16_t u = text.at(i).unicode();
        if (u < 0x80) {
            d[i] = char(u);
        } else {
            auto it = rev.constFind(u);
            if (it != rev.constEnd()) {
                d[i] = char(it.value());
            } else {
                d[i] = '?';
                if (lossy)
                    *lossy = true;
            }
        }
    }
    return out;
}

} // namespace TextCodec
