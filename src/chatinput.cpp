#include "chatinput.h"
#include "emotes.h"

#include <QAbstractTextDocumentLayout>
#include <QKeyEvent>
#include <QMimeData>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QTextBlock>
#include <algorithm>
#include <cmath>

namespace {

constexpr int MostLines = 5;
constexpr int Padding = 5;
constexpr int Side = 3;

}

ChatInput::ChatInput(int corner)
{
    setAcceptRichText(false);
    setViewportMargins(Side, 0, corner, 0);
    document()->setDocumentMargin(Padding);
    connect(this, &QTextEdit::textChanged, this, &ChatInput::drawEmotes);
    connect(document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged, this, &ChatInput::fit);
    fit();
}

void ChatInput::fit()
{
    const int line = fontMetrics().lineSpacing();
    const int text = int(std::ceil(document()->size().height()));
    const int most = line * MostLines + Padding * 2;
    setVerticalScrollBarPolicy(text > most ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    setFixedHeight(std::clamp(text, line + Padding * 2, most) + 2);
}

QString ChatInput::text() const
{
    QTextCursor all(document());
    all.select(QTextCursor::Document);
    return Emotes::textOf(all);
}

QVariant ChatInput::loadResource(int type, const QUrl &url)
{
    return url.scheme() == "emote" ? QVariant(Emotes::resource(url, devicePixelRatioF())) : QTextEdit::loadResource(type, url);
}

QMimeData *ChatInput::createMimeDataFromSelection() const
{
    auto *data = new QMimeData;
    data->setText(Emotes::textOf(textCursor()));
    return data;
}

void ChatInput::keyPressEvent(QKeyEvent *event)
{
    if (currentCharFormat().hasProperty(QTextFormat::ImageName)) setCurrentCharFormat({});
    QTextEdit::keyPressEvent(event);
}

void ChatInput::drawEmotes()
{
    if (m_drawing) return;
    const QScopedValueRollback<bool> guard(m_drawing, true);
    static const QRegularExpression written(":([a-z0-9_]+):");
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
        for (auto match = written.match(block.text()); match.hasMatch();) {
            if (!Emotes::names().contains(match.captured(1))) {
                match = written.match(block.text(), match.capturedEnd() - 1);
                continue;
            }
            QTextCursor cursor(block);
            cursor.joinPreviousEditBlock();
            cursor.setPosition(block.position() + int(match.capturedStart()));
            cursor.setPosition(block.position() + int(match.capturedEnd()), QTextCursor::KeepAnchor);
            QTextImageFormat image;
            image.setName(QStringLiteral("emote:%1/%2").arg(Emotes::Small).arg(match.captured(1)));
            image.setVerticalAlignment(QTextCharFormat::AlignMiddle);
            cursor.insertImage(image);
            cursor.endEditBlock();
            match = written.match(block.text(), match.capturedStart() + 1);
        }
    }
}
