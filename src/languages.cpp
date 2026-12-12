#include "languages.h"
#include "settings.h"
#include <QCoreApplication>
#include <QDir>
#include <QLibraryInfo>
#include <QLocale>
#include <QMap>
#include <QTranslator>

namespace {
const QString Prefix = "launcher_";
const QString Suffix = ".qm";

QString usualName(const QLocale &locale)
{
    QMap<QString, int> counts;
    for (const QLocale &variant : QLocale::matchingLocales(locale.language(), locale.script(), QLocale::AnyTerritory))
        ++counts[variant.nativeLanguageName()];
    QString name = locale.nativeLanguageName();
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        if (it.value() > counts.value(name)) name = it.key();
    return name;
}

QLocale chosenLocale()
{
    const QString chosen = Settings::language();
    return chosen.isEmpty() ? QLocale::system() : QLocale(chosen);
}

QTranslator *launcherTranslator = nullptr;
QTranslator *qtTranslator = nullptr;

void apply(QCoreApplication &app)
{
    const QLocale locale = chosenLocale();
    app.removeTranslator(launcherTranslator);
    app.removeTranslator(qtTranslator);
    if (launcherTranslator->load(locale, "launcher", "_", ":/i18n")) app.installTranslator(launcherTranslator);
    if (qtTranslator->load(locale, "qt", "_", QLibraryInfo::path(QLibraryInfo::TranslationsPath))) app.installTranslator(qtTranslator);
}
}

namespace Languages {

QStringList available()
{
    QStringList codes;
    for (const QString &file : QDir(":/i18n").entryList({Prefix + "*" + Suffix}, QDir::Files, QDir::Name))
        codes << file.mid(Prefix.size(), file.size() - Prefix.size() - Suffix.size());
    return codes;
}

QString nameOf(const QString &code)
{
    const QLocale locale(code);
    const QString name = code.contains('_') ? locale.nativeLanguageName() : usualName(locale);
    return name.isEmpty() ? code : name.left(1).toUpper() + name.mid(1);
}

QString current()
{
    return chosenLocale().bcp47Name();
}

void install(QCoreApplication &app)
{
    launcherTranslator = new QTranslator(&app);
    qtTranslator = new QTranslator(&app);
    apply(app);
}

void reload()
{
    if (QCoreApplication *app = QCoreApplication::instance(); app && launcherTranslator) apply(*app);
}

}
