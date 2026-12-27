#include "theme.h"
#include "settings.h"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QHash>
#include <QIcon>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QPointer>
#include <QProxyStyle>
#include <QStandardPaths>
#include <QStyleFactory>
#include <QStyleHints>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <optional>
#include <utility>

namespace {

QString chosenTheme;
QString chosenStyle;
QString platformStyle;

class FusionStyle : public QProxyStyle
{
public:
    FusionStyle() : QProxyStyle("Fusion") {}

    using QProxyStyle::polish;

    int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget, QStyleHintReturn *data) const override
    {
        return hint == SH_UnderlineShortcut || hint == SH_ComboBox_Popup ? 0 : QProxyStyle::styleHint(hint, option, widget, data);
    }

    void polish(QWidget *widget) override
    {
        QProxyStyle::polish(widget);
        if (auto *combo = qobject_cast<QComboBox *>(widget); combo && !qobject_cast<QStyledItemDelegate *>(combo->itemDelegate()))
            combo->setItemDelegate(new QStyledItemDelegate(combo));
    }
};

const QHash<QString, QString> DarkColors = {
    {"badge", "#c94040"},
    {"fresh", "#e05d5d"},
    {"online", "#23a55a"},
    {"away", "#f0b232"},
    {"offline", "#80848e"},
    {"side", "#1a1a1a"},
    {"window", "#222222"},
    {"text", "#ffffff"},
    {"muted", "#9d9d9d"},
    {"button", "#3c3c3c"},
    {"border", "#4a4a4a"},
    {"hover", "#464646"},
    {"hover-border", "#5a5a5a"},
    {"pressed", "#333333"},
    {"disabled", "#2a2a2a"},
    {"disabled-text", "#6e6e6e"},
    {"disabled-border", "#333333"},
    {"field", "#2d2d2d"},
    {"alternate", "#262626"},
    {"separator", "#3c3c3c"},
    {"scroll", "#4a4a4a"},
    {"scroll-hover", "#5a5a5a"},
    {"check-border", "#5a5a5a"},
    {"plus", ":/plus.svg"},
    {"download", ":/download.svg"},
    {"arrow", ":/arrow-down.svg"},
};

const QHash<QString, QString> LightColors = {
    {"badge", "#c94040"},
    {"fresh", "#c94040"},
    {"online", "#23a55a"},
    {"away", "#f0b232"},
    {"offline", "#80848e"},
    {"side", "#eaecee"},
    {"window", "#f7f7f7"},
    {"text", "#1b1b1b"},
    {"muted", "#666666"},
    {"button", "#f3f3f3"},
    {"border", "#d4d4d4"},
    {"hover", "#e9e9e9"},
    {"hover-border", "#bdbdbd"},
    {"pressed", "#e0e0e0"},
    {"disabled", "#f6f6f6"},
    {"disabled-text", "#a3a3a3"},
    {"disabled-border", "#e3e3e3"},
    {"field", "#ffffff"},
    {"alternate", "#f7f7f7"},
    {"separator", "#e3e3e3"},
    {"scroll", "#c6c6c6"},
    {"scroll-hover", "#a6a6a6"},
    {"check-border", "#a6a6a6"},
    {"plus", ":/plus-light.svg"},
    {"download", ":/download-light.svg"},
    {"arrow", ":/arrow-down-light.svg"},
};

const QHash<QString, QString> RetroColors = {
    {"badge", "#c94040"},
    {"fresh", "#e05d5d"},
    {"online", "#23a55a"},
    {"away", "#f0b232"},
    {"offline", "#80848e"},
    {"side", "rgba(0, 0, 0, 85)"},
    {"window", "#1d252c"},
    {"text", "#e8e8e8"},
    {"muted", "#8a959e"},
    {"button", "#323d47"},
    {"border", "#323d47"},
    {"hover", "#3f4b56"},
    {"hover-border", "#3f4b56"},
    {"pressed", "#27313a"},
    {"disabled", "#20282f"},
    {"disabled-text", "#626d76"},
    {"disabled-border", "#20282f"},
    {"field", "#11161a"},
    {"alternate", "#192026"},
    {"separator", "#2e3942"},
    {"scroll", "#3f4b56"},
    {"scroll-hover", "#50606c"},
    {"check-border", "#50606c"},
    {"plus", ":/plus.svg"},
    {"download", ":/download.svg"},
    {"arrow", ":/arrow-down.svg"},
};

struct Style {
    QString id;
    QStringList sheets;
    const QHash<QString, QString> *darkColors;
    const QHash<QString, QString> *lightColors;
    bool offered;
};

const QList<Style> Styles = {
    {"retro", {":/launcher.qss", ":/retro.qss"}, &RetroColors, nullptr, true},
    {"classic", {":/launcher.qss"}, &DarkColors, &LightColors, true},
    {"plain", {}, nullptr, nullptr, false},
};

const Style &current() {
    for (const Style &style : Styles)
        if (style.offered && style.id == chosenStyle) return style;
    return Styles.first();
}

QString resourceText(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

QString styleSheet() {
    const Style &look = current();
    if (look.sheets.isEmpty()) return QString();
    QString style;
    for (const QString &sheet : look.sheets)
        style += resourceText(sheet);
#ifndef Q_OS_WIN
    if (look.id != "retro") style += resourceText(":/launcher-linux.qss");
#endif
    const QHash<QString, QString> &colors = Theme::dark() ? *look.darkColors : *look.lightColors;
    for (auto it = colors.begin(); it != colors.end(); ++it)
        style.replace("@" + it.key() + "@", it.value());
    return style;
}

QPalette retroPalette() {
    QPalette palette;
    palette.setColor(QPalette::Window, QColor("#1d252c"));
    palette.setColor(QPalette::WindowText, QColor("#e8e8e8"));
    palette.setColor(QPalette::Base, QColor("#11161a"));
    palette.setColor(QPalette::AlternateBase, QColor("#192026"));
    palette.setColor(QPalette::ToolTipBase, QColor("#121318"));
    palette.setColor(QPalette::ToolTipText, QColor("#e6e9ed"));
    palette.setColor(QPalette::Text, QColor("#e8e8e8"));
    palette.setColor(QPalette::Button, QColor("#323d47"));
    palette.setColor(QPalette::ButtonText, QColor("#e8e8e8"));
    palette.setColor(QPalette::BrightText, Qt::red);
    palette.setColor(QPalette::Light, QColor("#3f4b56"));
    palette.setColor(QPalette::Midlight, QColor("#36424c"));
    palette.setColor(QPalette::Mid, QColor("#50606c"));
    palette.setColor(QPalette::Dark, QColor("#2e3942"));
    palette.setColor(QPalette::Shadow, QColor("#0c0f12"));
    palette.setColor(QPalette::Link, QColor("#5fb3ba"));
    palette.setColor(QPalette::Highlight, QColor("#3a7a80"));
    palette.setColor(QPalette::HighlightedText, QColor("#ffffff"));
    palette.setColor(QPalette::PlaceholderText, QColor("#8a959e"));
    palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor("#626d76"));
    palette.setColor(QPalette::Disabled, QPalette::Text, QColor("#626d76"));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor("#626d76"));
    palette.setColor(QPalette::Disabled, QPalette::Button, QColor("#20282f"));
    return palette;
}

#ifndef Q_OS_WIN
std::optional<bool> desktopDark;

bool desktopPrefersDark() {
    if (qEnvironmentVariable("GTK_THEME").contains("dark", Qt::CaseInsensitive))
        return true;
    const QString config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    for (const QString &gtk : {QStringLiteral("gtk-4.0"), QStringLiteral("gtk-3.0")}) {
        QFile file(config + "/" + gtk + "/settings.ini");
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
            continue;
        for (const QString &line : QString::fromUtf8(file.readAll()).split('\n')) {
            const QString key = line.section('=', 0, 0).trimmed();
            const QString value = line.section('=', 1).trimmed();
            if (key == "gtk-application-prefer-dark-theme" && (value == "1" || value.compare("true", Qt::CaseInsensitive) == 0))
                return true;
            if (key == "gtk-theme-name" && value.contains("dark", Qt::CaseInsensitive))
                return true;
        }
    }
    return false;
}

QPalette darkPalette() {
    QPalette palette;
    palette.setColor(QPalette::Window, QColor("#222222"));
    palette.setColor(QPalette::WindowText, QColor("#ffffff"));
    palette.setColor(QPalette::Base, QColor("#2d2d2d"));
    palette.setColor(QPalette::AlternateBase, QColor("#262626"));
    palette.setColor(QPalette::ToolTipBase, QColor("#2d2d2d"));
    palette.setColor(QPalette::ToolTipText, QColor("#ffffff"));
    palette.setColor(QPalette::Text, QColor("#ffffff"));
    palette.setColor(QPalette::Button, QColor("#3c3c3c"));
    palette.setColor(QPalette::ButtonText, QColor("#ffffff"));
    palette.setColor(QPalette::BrightText, Qt::red);
    palette.setColor(QPalette::Link, QColor("#3a7a80"));
    palette.setColor(QPalette::Highlight, QColor("#3a7a80"));
    palette.setColor(QPalette::HighlightedText, QColor("#ffffff"));
    palette.setColor(QPalette::PlaceholderText, QColor("#9d9d9d"));
    palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor("#6e6e6e"));
    palette.setColor(QPalette::Disabled, QPalette::Text, QColor("#6e6e6e"));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor("#6e6e6e"));
    palette.setColor(QPalette::Disabled, QPalette::Button, QColor("#2a2a2a"));
    palette.setColor(QPalette::Disabled, QPalette::Base, QColor("#222222"));
    palette.setColor(QPalette::Disabled, QPalette::Window, QColor("#222222"));
    return palette;
}

QPalette lightPalette() {
    QStyle *fusion = QStyleFactory::create("Fusion");
    const QPalette palette = fusion ? fusion->standardPalette() : QPalette();
    delete fusion;
    return palette;
}
#endif

QList<QPair<QPointer<QAction>, QString>> menuIcons;

QPixmap tinted(const QString &name, const QColor &color) {
    QPixmap pixmap = QIcon(name.startsWith(':') ? name : ":/icons/" + name + ".svg").pixmap(QSize(32, 32));
    QPainter painter(&pixmap);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(pixmap.rect(), color);
    return pixmap;
}

void setTabIcons(QTabBar *tabs, const QStringList &icons, bool main) {
    const bool shown = chosenStyle == "retro";
    tabs->setIconSize(QSize(16, 16));
    for (int i = 0; i < tabs->count() && i < icons.size(); ++i) {
        QIcon icon;
        if (shown) {
            icon.addPixmap(tinted(icons.at(i), QColor(main ? "#e8e8e8" : "#8a959e")), QIcon::Normal, QIcon::Off);
            icon.addPixmap(tinted(icons.at(i), QColor(main ? "#f8f8f8" : "#e8e8e8")), QIcon::Normal, QIcon::On);
            icon.addPixmap(tinted(icons.at(i), QColor("#5d6266")), QIcon::Disabled, QIcon::Off);
        }
        tabs->setTabIcon(i, icon);
    }
}

class TabIcons : public QObject
{
public:
    TabIcons(QTabBar *tabs, const QStringList &icons, bool main) : QObject(tabs), m_icons(icons), m_main(main) {}

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::StyleChange && m_style != chosenStyle) {
            m_style = chosenStyle;
            setTabIcons(static_cast<QTabBar *>(watched), m_icons, m_main);
        }
        return false;
    }

private:
    QStringList m_icons;
    QString m_style = chosenStyle;
    bool m_main;
};

void setMenuIcon(QAction *action, const QString &icon) {
    QIcon drawn;
    if (chosenStyle == "retro") {
        drawn.addPixmap(tinted(icon, QColor("#e8e8e8")), QIcon::Normal);
        drawn.addPixmap(tinted(icon, QColor("#626d76")), QIcon::Disabled);
    }
    action->setIcon(drawn);
}

void refresh() {
#ifndef Q_OS_WIN
    desktopDark.reset();
    qApp->setPalette(chosenStyle == "retro" ? retroPalette() : Theme::dark() ? darkPalette() : lightPalette());
#else
    qApp->setPalette(chosenStyle == "retro" ? retroPalette() : QPalette());
#endif
    qApp->setStyleSheet(styleSheet());
    for (const auto &[action, icon] : menuIcons)
        if (action) setMenuIcon(action, icon);
}

}

void Theme::apply(QApplication &app) {
    QApplication::setEffectEnabled(Qt::UI_AnimateCombo, false);
    platformStyle = app.style()->name();
    QObject::connect(app.styleHints(), &QStyleHints::colorSchemeChanged, &app, refresh);
    use(Settings::style(), Settings::theme());
}

void Theme::use(const QString &style, const QString &theme) {
    const QString before = chosenStyle;
    chosenStyle = style;
    chosenStyle = current().id;
    chosenTheme = alwaysDark(chosenStyle) ? QStringLiteral("dark") : theme;
    if (chosenStyle != before) {
        qApp->setStyleSheet(QString());
        if (chosenStyle == "plain") qApp->setStyle(QStyleFactory::create(platformStyle));
        else qApp->setStyle(new FusionStyle);
    }
    QGuiApplication::styleHints()->setColorScheme(chosenTheme == "dark" ? Qt::ColorScheme::Dark
        : chosenTheme == "light" ? Qt::ColorScheme::Light : Qt::ColorScheme::Unknown);
    refresh();
}

QStringList Theme::styles() {
    QStringList ids;
    for (const Style &style : Styles)
        if (style.offered) ids << style.id;
    return ids;
}

QString Theme::style() {
    return chosenStyle;
}

bool Theme::alwaysDark(const QString &style) {
    for (const Style &look : Styles)
        if (look.id == style) return look.darkColors && !look.lightColors;
    return false;
}

QIcon Theme::icon(const QString &path) {
    QPixmap pixmap(path);
    if (!dark()) {
        QPainter painter(&pixmap);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(pixmap.rect(), QColor(0x3c, 0x3c, 0x3c));
    }
    return QIcon(pixmap);
}

QPixmap Theme::glyph(const QString &name, const QColor &color, int size, qreal ratio) {
    QPixmap pixmap = QIcon(name.startsWith(':') ? name : ":/icons/" + name + ".svg").pixmap(QSize(size, size), ratio);
    QPainter painter(&pixmap);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(pixmap.rect(), color);
    return pixmap;
}

QIcon Theme::toolIcon(const QString &name, int size) {
    QIcon icon;
    for (const qreal ratio : {1.0, 1.25, 1.5, 2.0}) {
        for (const auto &[mode, shown] : {std::pair(QIcon::Normal, "muted"), std::pair(QIcon::Active, "text"), std::pair(QIcon::Disabled, "disabled-text")}) {
            QPixmap pixmap = glyph(name, QColor(color(shown)), size, ratio);
            pixmap.setDevicePixelRatio(1);
            icon.addPixmap(pixmap, mode);
        }
    }
    return icon;
}

QColor Theme::shade(int alpha) {
    return dark() ? QColor(255, 255, 255, alpha) : QColor(0, 0, 0, alpha);
}

int Theme::corner() {
    return chosenStyle == "retro" ? 1 : 4;
}

QString Theme::color(const QString &name) {
    const Style &look = current();
    return (!look.lightColors || dark() ? *look.darkColors : *look.lightColors).value(name);
}

bool Theme::dark() {
    if (chosenTheme == "dark") return true;
    if (chosenTheme == "light") return false;
    const Qt::ColorScheme scheme = QGuiApplication::styleHints()->colorScheme();
#ifndef Q_OS_WIN
    if (scheme == Qt::ColorScheme::Unknown) {
        if (!desktopDark) desktopDark = desktopPrefersDark();
        return *desktopDark;
    }
#endif
    return scheme == Qt::ColorScheme::Dark;
}

void Theme::decorate(QTabBar *tabs, const QStringList &icons, bool main) {
    setTabIcons(tabs, icons, main);
    tabs->installEventFilter(new TabIcons(tabs, icons, main));
}

void Theme::decorate(QAction *action, const QString &icon) {
    menuIcons.removeIf([](const auto &entry) { return !entry.first; });
    menuIcons.append({action, icon});
    setMenuIcon(action, icon);
}
