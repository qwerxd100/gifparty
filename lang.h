#pragma once
#include <QLocale>
#include <QString>

// Every text is written in all three languages in the place that shows it, so none can be forgotten.
enum class Lang { Ru, En, Uk };
inline Lang lang = Lang::En;

inline QString T(const char *ru, const char *en, const char *uk) {
    return QString::fromUtf8(lang == Lang::Ru ? ru : lang == Lang::Uk ? uk : en);
}
// "ru", "en", "uk"; anything else means the language of the system.
inline void setLanguage(QString code) {
    if (code != "ru" && code != "en" && code != "uk") code = QLocale::system().uiLanguages().value(0).left(2);
    lang = code == "ru" ? Lang::Ru : code == "uk" ? Lang::Uk : Lang::En;
}
