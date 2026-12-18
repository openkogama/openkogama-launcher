#include "emotes.h"

#include <QPixmapCache>
#include <QRegularExpression>
#include <QTextCursor>
#include <QTextDocument>
#include <QUrl>

const QStringList &Emotes::names()
{
    static const QStringList all = {"smile", "lol", "love", "cool", "scared", "sad",
        "sob", "angry", "heart", "star", "fire", "gamecoin"};
    return all;
}

QPixmap Emotes::picture(const QString &name, int size, qreal ratio)
{
    const QString key = QStringLiteral("emote %1 %2 %3").arg(name).arg(size).arg(ratio);
    QPixmap pixmap;
    if (QPixmapCache::find(key, &pixmap)) return pixmap;
    pixmap.load(":/emotes/" + name + ".png");
    if (pixmap.isNull()) return pixmap;
    const int pixels = qRound(size * ratio);
    const int whole = (pixels + pixmap.width() - 1) / pixmap.width() * pixmap.width();
    pixmap = pixmap.scaled(whole, whole, Qt::KeepAspectRatio, Qt::FastTransformation);
    if (whole != pixels) pixmap = pixmap.scaled(pixels, pixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    pixmap.setDevicePixelRatio(ratio);
    QPixmapCache::insert(key, pixmap);
    return pixmap;
}

QPixmap Emotes::resource(const QUrl &url, qreal ratio)
{
    return picture(url.path().section('/', 1), url.path().section('/', 0, 0).toInt(), ratio);
}

QString Emotes::textOf(const QTextCursor &selected)
{
    QString text;
    for (int at = selected.selectionStart(); at < selected.selectionEnd(); ++at) {
        const QChar letter = selected.document()->characterAt(at);
        if (letter == QChar::ObjectReplacementCharacter) {
            QTextCursor picture(selected);
            picture.setPosition(at + 1);
            const QString source = picture.charFormat().toImageFormat().name();
            if (source.startsWith("emote:")) text += ":" + source.section('/', 1) + ":";
        } else if (letter == QChar::ParagraphSeparator || letter == QChar::LineSeparator || letter.isNonCharacter()) {
            text += '\n';
        } else {
            text += letter == QChar::Nbsp ? QChar(' ') : letter;
        }
    }
    return text;
}

QString Emotes::toHtml(const QString &escaped)
{
    static const QRegularExpression emote(":([a-z0-9_]+):");
    QString html;
    QString rest;
    qsizetype from = 0;
    for (auto match = emote.match(escaped); match.hasMatch(); match = emote.match(escaped, from)) {
        const bool known = names().contains(match.captured(1));
        const QString before = escaped.mid(from, (known ? match.capturedStart() : match.capturedEnd() - 1) - from);
        html += before;
        rest += before;
        if (known) html += "<img src=\"emote:%SIZE%/" + match.captured(1) + "\" style=\"vertical-align: middle;\">";
        from = known ? match.capturedEnd() : match.capturedEnd() - 1;
    }
    html += escaped.mid(from);
    rest += escaped.mid(from);
    return html.replace("%SIZE%", QString::number(rest.trimmed().isEmpty() ? Big : Small));
}
