#pragma once

#include <QString>
#include <QVector>
#include <QPair>
#include <QHash>

// Список языков интерфейса: {отображаемое имя, код локали для файла перевода
// ssheditor_<код>.qm}. Английский — основной (исходный) язык приложения,
// для него отдельный .qm не нужен, используется как есть.
//
// Коды подобраны по ISO 639-1 там, где он существует; для языков без
// двухбуквенного кода использован ISO 639-3 (три буквы) — это стандартная
// практика Qt (QTranslator одинаково грузит оба варианта).
inline const QVector<QPair<QString, QString>> &interfaceLanguages()
{
    static const QVector<QPair<QString, QString>> list = {
        {"English", "en"},           // основной язык
        {"中文 (Chinese)", "zh"},
        {"العربية (Arabic)", "ar"},
        {"हिन्दी (Hindi)", "hi"},
        {"Español (Spanish)", "es"},
        {"বাংলা (Bengali)", "bn"},
        {"Português (Portuguese)", "pt"},
        {"Русский (Russian)", "ru"},
        {"日本語 (Japanese)", "ja"},
        {"Deutsch (German)", "de"},
        {"한국어 (Korean)", "ko"},
        {"Français (French)", "fr"},
        {"Basa Jawa (Javanese)", "jv"},
        {"తెలుగు (Telugu)", "te"},
        {"मराठी (Marathi)", "mr"},
        {"Tiếng Việt (Vietnamese)", "vi"},
        {"தமிழ் (Tamil)", "ta"},
        {"Italiano (Italian)", "it"},
        {"Türkçe (Turkish)", "tr"},
        {"اردو (Urdu)", "ur"},
        {"ਪੰਜਾਬੀ (Punjabi)", "pa"},
        {"Українська (Ukrainian)", "uk"},
        {"ગુજરાતી (Gujarati)", "gu"},
        {"ไทย (Thai)", "th"},
        {"Polski (Polish)", "pl"},
        {"മലയാളം (Malayalam)", "ml"},
        {"ಕನ್ನಡ (Kannada)", "kn"},
        {"ଓଡ଼ିଆ (Odia)", "or"},
        {"မြန်မာ (Burmese)", "my"},
        {"Azərbaycan (Azerbaijani)", "az"},
        {"فارسی (Persian)", "fa"},
        {"Basa Sunda (Sundanese)", "su"},
        {"پښتو (Pashto)", "ps"},
        {"Română (Romanian)", "ro"},
        {"भोजपुरी (Bhojpuri)", "bho"},
        {"Hausa", "ha"},
        {"मैथिली (Maithili)", "mai"},
        {"Bahasa Melayu (Malay)", "ms"},
        {"Srpskohrvatski (Serbo-Croatian)", "sh"},
        {"अवधी (Awadhi)", "awa"},
        {"Oʻzbekcha (Uzbek)", "uz"},
        {"Yorùbá (Yoruba)", "yo"},
        {"Nederlands (Dutch)", "nl"},
        {"سنڌي (Sindhi)", "sd"},
        {"Igbo", "ig"},
        {"አማርኛ (Amharic)", "am"},
        {"Afaan Oromoo (Oromo)", "om"},
        {"Bahasa Indonesia (Indonesian)", "id"},
        {"Tagalog", "tl"},
        {"नेपाली (Nepali)", "ne"},
        {"অসমীয়া (Assamese)", "as"},
        {"سرائیکی (Saraiki)", "skr"},
        {"Cebuano", "ceb"},
        {"Magyar (Hungarian)", "hu"},
        {"চাটগাঁইয়া (Chittagonian)", "ctg"},
        {"Vahcuengh (Zhuang)", "za"},
        {"chiShona (Shona)", "sn"},
        {"Basa Madhura (Madurese)", "mad"},
        {"සිංහල (Sinhala)", "si"},
        {"मारवाड़ी (Marwari)", "mwr"},
        {"मगही (Magahi)", "mag"},
        {"हरियाणवी (Haryanvi)", "bgc"},
        {"Ελληνικά (Greek)", "el"},
        {"Čeština (Czech)", "cs"},
        {"छत्तीसगढ़ी (Chhattisgarhi)", "hne"},
        {"Fulfulde (Fula)", "ff"},
        {"دکنی (Dakhni)", "dcc"},
        {"Malagasy", "mg"},
        {"Беларуская (Belarusian)", "be"},
    };
    return list;
}

#include <QStringList>
#include <QLocale>

// Fallback chain for strings a translation does not have yet (Qt asks the most
// recently installed translator first): Bhojpuri shows Hindi, Sindhi shows Urdu,
// and so on, before falling back to English. Ends with the code's own fallbacks only.
inline QStringList languageFallbacks(const QString &code)
{
    static const QHash<QString, QStringList> chains = {
        {"pt", {"es"}},     {"jv", {"id"}},  {"su", {"id"}},  {"mad", {"id"}}, {"ms", {"id"}},
        {"mr", {"hi"}},     {"pa", {"hi"}},  {"gu", {"hi"}},  {"or", {"hi"}},  {"ne", {"hi"}},
        {"bho", {"hi"}},    {"mai", {"hi"}}, {"awa", {"hi"}}, {"mwr", {"hi"}}, {"mag", {"hi"}},
        {"bgc", {"hi"}},    {"hne", {"hi"}},
        {"as", {"bn"}},     {"ctg", {"bn"}},
        {"sd", {"ur"}},     {"skr", {"ur"}}, {"dcc", {"ur"}},
        {"ps", {"fa"}},     {"az", {"tr"}},
        {"uz", {"ru"}},     {"be", {"ru"}},
        {"ceb", {"tl"}},    {"za", {"zh"}},
        {"ff", {"fr"}},     {"mg", {"fr"}},
    };
    return chains.value(code);
}

// Translations checked by a native speaker; the rest are drafts and are marked
// "(beta)" in the language list.
inline bool isReviewedLanguage(const QString &code)
{
    return code == QLatin1String("en") || code == QLatin1String("ru");
}

// Name of Qt's own translation (buttons, standard dialogs) for a language code,
// where it differs from the code itself.
inline QString qtTranslationCode(const QString &code)
{
    if (code == QLatin1String("zh")) return QStringLiteral("zh_CN");
    if (code == QLatin1String("pt")) return QStringLiteral("pt_BR");
    if (code == QLatin1String("sh")) return QStringLiteral("hr");
    return code;
}

// Right-to-left scripts among the interface languages (Arabic script).
inline bool isRightToLeftLanguage(const QString &code)
{
    static const QStringList rtl = {"ar", "fa", "ur", "ps", "sd", "skr", "dcc"};
    return rtl.contains(code);
}
