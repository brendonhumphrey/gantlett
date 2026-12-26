#pragma once

#include "model/Filter.h"

#include <QTimer>
#include <QWidget>
#include <functional>

class CanvasView;
class Document;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QToolButton;

// The two strips above the canvas: finding an item by name, and choosing which items show
// (see docs/spec/find-and-filter.md).

// Edit ▸ Find. What's looked for is the window's, not the chart's: never saved or undone.
class FindStrip : public QWidget
{
    Q_OBJECT
public:
    FindStrip(Document *doc, CanvasView *canvas, QWidget *parent = nullptr);

    // Opens the strip, or goes back to its field.
    void begin();
    // Goes to the next match (or the one before), bringing it into view if it's hidden. Works
    // with the strip closed.
    void step(bool backwards);
    bool canStep() const;
    void close();
    QString status() const;

signals:
    void changed(); // whether there's anything to step through

protected:
    bool eventFilter(QObject *watched, QEvent *e) override;

private:
    // The match gone to, while what's selected is still it, and otherwise the one object
    // selected: where a step goes on from.
    QUuid origin() const;
    void typed();
    void refresh();

    Document *m_doc;
    CanvasView *m_canvas;
    QLineEdit *m_field;
    QLabel *m_status;
    QToolButton *m_previous, *m_next;
    QUuid m_current; // the match last gone to
};

// View ▸ Show Filter: the choices of the chart in front. It's there whenever that chart is
// filtered, so nobody takes it for the whole plan.
class FilterStrip : public QWidget
{
    Q_OBJECT
public:
    FilterStrip(Document *doc, CanvasView *canvas, QWidget *parent = nullptr);

    bool isShown() const;
    void toggle();
    // Closes the strip and turns the filter off.
    void close();
    // As narrow as it goes, with its three menus as one.
    QSize minimumSizeHint() const override;

signals:
    void shownChanged();

protected:
    bool eventFilter(QObject *watched, QEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;

private:
    // One thing to filter by: what its menu lists, and what of it is ticked.
    struct Choice {
        QString title, plural;
        std::function<QList<std::pair<QString, bool>>()> options;
        std::function<void(ChartFilter &, int index, bool on)> set;
        std::function<void(ChartFilter &)> clear;
        QToolButton *button = nullptr;
    };
    ChartFilter filter() const;
    void change(const std::function<void(ChartFilter &)> &edit);
    void sendText();
    // Puts `text` in the field in place of whatever was being typed, which isn't sent.
    void showText(const QString &text);
    void fill(QMenu *menu, const Choice &choice);
    void refresh();
    void fitMenus();

    Document *m_doc;
    CanvasView *m_canvas;
    QHBoxLayout *m_layout;
    QLabel *m_glyph;
    QLineEdit *m_field;
    QList<Choice> m_choices;
    QToolButton *m_showOnly;
    QLabel *m_count;
    QPushButton *m_done;
    QTimer m_pause; // a moment after typing stops, so a word is one step to undo
    // Opened to make choices in, whether or not any has been.
    bool m_open = false;
    // The text last sent, so that its coming back isn't taken for a change made elsewhere
    // while more is being typed.
    QString m_sent;
};
