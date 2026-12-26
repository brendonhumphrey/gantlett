#include "TemplateChooser.h"

#include "MainWindow.h"
#include "render/ChartPicture.h"

#include <QButtonGroup>
#include <QContextMenuEvent>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

namespace {

constexpr int kTileWidth = 210;
constexpr int kPictureHeight = 130;
constexpr int kSpacing = 16;
constexpr int kMargin = 20;

} // namespace

// One template: its picture with its name beneath, ringed when it's the one chosen.
class TemplateTile : public QAbstractButton
{
public:
    explicit TemplateTile(const QString &name)
    {
        setText(name);
        setToolTip(name);
        setCheckable(true);
        setFocusPolicy(Qt::StrongFocus);
        setFixedSize(sizeHint());
    }

    QSize sizeHint() const override { return {kTileWidth, kPictureHeight + 8 + fontMetrics().height()}; }

    void setPicture(const QImage &image)
    {
        m_picture = image;
        update();
    }

    std::function<void()> opened;
    std::function<void(const QPoint &)> menuRequested;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        const QRectF frame(0, 0, width(), kPictureHeight);
        QPainterPath shape;
        shape.addRoundedRect(frame, 6, 6);
        p.save();
        p.setClipPath(shape);
        p.fillRect(frame, palette().color(QPalette::Base));
        if (!m_picture.isNull()) {
            QRectF at(QPointF(), QSizeF(m_picture.size()).scaled(frame.size(), Qt::KeepAspectRatio));
            at.moveCenter(frame.center());
            p.drawImage(at, m_picture, QRectF(m_picture.rect()));
        }
        p.restore();
        QColor line = palette().color(QPalette::WindowText);
        line.setAlphaF(0.15f);
        const double weight = isChecked() ? 3 : 1;
        p.setPen(QPen(isChecked() ? palette().color(QPalette::Highlight) : line, weight));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(frame.adjusted(weight / 2, weight / 2, -weight / 2, -weight / 2), 6, 6);
        p.setPen(palette().color(QPalette::WindowText));
        p.drawText(QRect(0, kPictureHeight + 4, width(), height() - kPictureHeight - 4), Qt::AlignHCenter | Qt::AlignTop,
                   fontMetrics().elidedText(text(), Qt::ElideRight, width()));
    }

    void mouseDoubleClickEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton && opened)
            opened();
    }

    void contextMenuEvent(QContextMenuEvent *e) override
    {
        if (menuRequested)
            menuRequested(e->globalPos());
    }

private:
    QImage m_picture;
};

TemplateChooser *TemplateChooser::show(MainWindow *from)
{
    static QPointer<TemplateChooser> window;
    if (!window)
        window = new TemplateChooser;
    window->m_from = from;
    if (!window->isVisible())
        window->m_week->setDate(QDate::currentDate());
    window->reload();
    window->QWidget::show();
    window->raise();
    window->activateWindow();
    return window;
}

TemplateChooser::TemplateChooser()
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(QStringLiteral("New from Template"));

    auto *content = new QWidget;
    auto *cl = new QVBoxLayout(content);
    cl->setContentsMargins(kMargin, kMargin, kMargin, kMargin);
    cl->setSpacing(10);
    const auto section = [&](const QString &title) {
        auto *heading = new QLabel(title);
        QFont f = heading->font();
        f.setBold(true);
        heading->setFont(f);
        cl->addWidget(heading);
        auto *grid = new QGridLayout;
        grid->setSpacing(kSpacing);
        grid->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        cl->addLayout(grid);
        return grid;
    };
    m_builtInGrid = section(QStringLiteral("Gantlett"));
    cl->addSpacing(10);
    m_ownGrid = section(QStringLiteral("My Templates"));
    m_noneOfYourOwn = new QLabel(QStringLiteral("Choose File ▸ Save as Template… to keep a chart here."));
    m_noneOfYourOwn->setForegroundRole(QPalette::PlaceholderText);
    cl->addWidget(m_noneOfYourOwn);
    cl->addStretch(1);

    m_scroll = new QScrollArea;
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setWidget(content);
    m_scroll->viewport()->installEventFilter(this);
    // Arrow keys move the choice, as in any exclusive group.
    m_group = new QButtonGroup(this);

    m_week = new QDateEdit(QDate::currentDate());
    m_week->setCalendarPopup(true);
    auto *weekLabel = new QLabel(QStringLiteral("Starts in the &week of"));
    weekLabel->setBuddy(m_week);
    auto *buttons = new QDialogButtonBox;
    m_choose = buttons->addButton(QStringLiteral("Choose"), QDialogButtonBox::AcceptRole);
    m_choose->setDefault(true);
    buttons->addButton(QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &TemplateChooser::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &TemplateChooser::reject);

    auto *line = new QFrame;
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    auto *bottom = new QHBoxLayout;
    bottom->setContentsMargins(16, 8, 16, 16);
    bottom->addWidget(weekLabel);
    bottom->addWidget(m_week);
    bottom->addStretch(1);
    bottom->addWidget(buttons);
    auto *vl = new QVBoxLayout(this);
    vl->setContentsMargins(0, 0, 0, 0);
    vl->setSpacing(0);
    vl->addWidget(m_scroll, 1);
    vl->addWidget(line);
    vl->addLayout(bottom);
    setMinimumSize(560, 380);
    resize(760, 660);
}

const ChartTemplate *TemplateChooser::selected() const
{
    for (const ChartTemplate &t : m_templates)
        if (t.path == m_chosen)
            return &t;
    return nullptr;
}

void TemplateChooser::reload()
{
    QVector<ChartTemplate> now = TemplateLibrary::builtIn() + TemplateLibrary().templates();
    // Left alone when nothing has changed, which is nearly always, so that coming to the front
    // doesn't take a tile away from under the click that brought it.
    if (now != m_templates || m_tiles.isEmpty()) {
        m_templates = std::move(now);
        rebuild();
    }
    if (!selected())
        choose(m_templates.isEmpty() ? QString() : m_templates.first().path);
}

void TemplateChooser::choose(const QString &path)
{
    m_chosen = path;
    for (int i = 0; i < m_tiles.size(); ++i)
        if (m_templates[i].path == path) {
            m_tiles[i]->setChecked(true);
            // Where the arrow keys start from, and Return still means Choose.
            m_tiles[i]->setFocus();
        }
    m_choose->setEnabled(selected());
}

void TemplateChooser::rebuild()
{
    for (TemplateTile *tile : std::as_const(m_tiles)) {
        m_group->removeButton(tile);
        tile->hide();
        tile->deleteLater(); // it may be the one whose menu asked for this
    }
    m_tiles.clear();
    for (const ChartTemplate &t : std::as_const(m_templates)) {
        auto *tile = new TemplateTile(t.name);
        if (const auto drawn = m_pictures.constFind(t.path); drawn != m_pictures.cend())
            tile->setPicture(drawn->image);
        tile->setChecked(t.path == m_chosen);
        const QString path = t.path;
        connect(tile, &QAbstractButton::toggled, this, [this, path](bool on) {
            if (on && m_chosen != path)
                choose(path);
        });
        tile->opened = [this, path] {
            choose(path);
            accept();
        };
        if (!t.isBuiltIn)
            tile->menuRequested = [this, t](const QPoint &at) { showMenu(t, at); };
        m_group->addButton(tile);
        m_tiles.append(tile);
    }
    m_noneOfYourOwn->setVisible(std::all_of(m_templates.cbegin(), m_templates.cend(), [](const ChartTemplate &t) { return t.isBuiltIn; }));
    m_columns = 0;
    layOutTiles();
    // Now, rather than when the layout gets to it, so the one chosen can take the focus.
    for (TemplateTile *tile : std::as_const(m_tiles))
        tile->show();
    if (!m_drawing) {
        m_drawing = true;
        QTimer::singleShot(0, this, &TemplateChooser::drawNextPicture);
    }
}

void TemplateChooser::layOutTiles()
{
    const int columns = std::max(1, (m_scroll->viewport()->width() - 2 * kMargin + kSpacing) / (kTileWidth + kSpacing));
    if (columns == m_columns)
        return;
    m_columns = columns;
    int builtIn = 0, own = 0;
    for (int i = 0; i < m_tiles.size(); ++i) {
        int &n = m_templates[i].isBuiltIn ? builtIn : own;
        // Adding a widget to a layout takes it out of the place it had.
        (m_templates[i].isBuiltIn ? m_builtInGrid : m_ownGrid)->addWidget(m_tiles[i], n / columns, n % columns);
        ++n;
    }
}

// One at a time, so a folder of large plans fills in rather than holding up the window.
void TemplateChooser::drawNextPicture()
{
    for (int i = 0; i < m_templates.size(); ++i) {
        const ChartTemplate &t = m_templates[i];
        if (const auto drawn = m_pictures.constFind(t.path); drawn != m_pictures.cend() && drawn->project == t.project)
            continue;
        const QSize pixels = (QSizeF(kTileWidth, kPictureHeight) * devicePixelRatioF()).toSize();
        const QImage image = ChartPicture::thumbnail(t.project, pixels);
        m_pictures.insert(t.path, {t.project, image});
        m_tiles[i]->setPicture(image);
        QTimer::singleShot(0, this, &TemplateChooser::drawNextPicture);
        return;
    }
    m_drawing = false;
}

void TemplateChooser::accept()
{
    const ChartTemplate *t = selected();
    if (!t)
        return;
    MainWindow::startFrom(Templates::newChart(t->project, m_week->date()), t->isBuiltIn ? QString() : t->name, m_from);
    QDialog::accept();
}

bool TemplateChooser::event(QEvent *e)
{
    // Files can come and go in the folder while the window is behind.
    if (e->type() == QEvent::WindowActivate)
        reload();
    return QDialog::event(e);
}

bool TemplateChooser::eventFilter(QObject *watched, QEvent *e)
{
    if (watched == m_scroll->viewport() && e->type() == QEvent::Resize)
        layOutTiles();
    return QDialog::eventFilter(watched, e);
}

void TemplateChooser::showMenu(const ChartTemplate &of, const QPoint &globalPos)
{
    // A copy, since the tile this came from goes when the templates are reread.
    const ChartTemplate t = of;
    QMenu menu;
    QAction *rename = menu.addAction(QStringLiteral("Rename…"));
    menu.addSeparator();
    QAction *remove = menu.addAction(QStringLiteral("Delete…"));
    QAction *picked = menu.exec(globalPos);
    if (picked == rename)
        renameTemplate(t);
    else if (picked == remove)
        deleteTemplate(t);
}

void TemplateChooser::renameTemplate(const ChartTemplate &of)
{
    bool ok = false;
    const QString name =
        QInputDialog::getText(this, QStringLiteral("Rename Template"), QStringLiteral("Name:"), QLineEdit::Normal, of.name, &ok);
    if (!ok)
        return;
    QString error;
    if (!TemplateLibrary().rename(of.name, name, &error))
        QMessageBox::warning(this, QStringLiteral("Rename Template"), error);
    reload();
}

void TemplateChooser::deleteTemplate(const ChartTemplate &of)
{
    QMessageBox box(QMessageBox::Warning, QStringLiteral("Delete Template"), QStringLiteral("Delete “%1”?").arg(of.name),
                    QMessageBox::NoButton, this);
    box.setInformativeText(QStringLiteral("Charts made from it aren't affected. This can't be undone."));
    QPushButton *del = box.addButton(QStringLiteral("Delete"), QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() != del)
        return;
    QString error;
    if (!TemplateLibrary().remove(of.name, &error))
        QMessageBox::warning(this, QStringLiteral("Delete Template"), error);
    reload();
}
