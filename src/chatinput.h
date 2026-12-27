#pragma once

#include <QTextEdit>

class ChatInput : public QTextEdit
{
    Q_OBJECT

public:
    explicit ChatInput(int corner);
    QString text() const;

protected:
    QVariant loadResource(int type, const QUrl &url) override;
    QMimeData *createMimeDataFromSelection() const override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    void drawEmotes();
    void fit();

    bool m_drawing = false;
};
