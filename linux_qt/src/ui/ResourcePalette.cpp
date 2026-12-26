#include "ResourcePalette.h"

#include "Icons.h"
#include "InspectorWidgets.h"
#include "Palette.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>

namespace {

// Starts a drag carrying the resource's id, which the canvas drops onto a task.
class ResourceList : public QListWidget
{
public:
    using QListWidget::QListWidget;

protected:
    void startDrag(Qt::DropActions) override
    {
        QListWidgetItem *item = currentItem();
        if (!item)
            return;
        Palette::startDrag(this, ResourcePalette::kResourceMime, item->data(Qt::UserRole).toString().toUtf8(), item->icon().pixmap(22, 22));
    }
};

} // namespace

ResourcePalette::ResourcePalette(Document *doc, QWidget *parent) : QWidget(parent), m_doc(doc)
{
    m_list = new ResourceList;
    m_list->setDragEnabled(true);
    m_list->setDragDropMode(QAbstractItemView::DragOnly);
    m_list->setIconSize(QSize(22, 22));
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->viewport()->setAutoFillBackground(false); // part of the column, not a well in it
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->setToolTip(QStringLiteral("Drag a resource onto a task to allocate it"));
    m_list->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
    m_list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *empty = new QLabel(QStringLiteral("No resources yet. Click + to add one."));
    empty->setWordWrap(true);
    empty->setForegroundRole(QPalette::PlaceholderText);
    empty->setObjectName(QStringLiteral("emptyNote"));

    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(2);
    l->addWidget(empty);
    l->addWidget(m_list);

    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        m_doc->setSelection(Selection::ofResource(QUuid::fromString(item->data(Qt::UserRole).toString())));
    });
    connect(m_list, &QListWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *item = m_list->itemAt(pos);
        if (!item)
            return;
        const QUuid id = QUuid::fromString(item->data(Qt::UserRole).toString());
        QMenu menu(this);
        menu.addAction(QStringLiteral("Delete Resource"), this, [this, id] { deleteResource(id); });
        menu.exec(m_list->viewport()->mapToGlobal(pos));
    });
    connect(m_doc, &Document::modelChanged, this, &ResourcePalette::rebuild);
    connect(m_doc, &Document::selectionChanged, this, &ResourcePalette::syncSelection);
    rebuild();
}

void ResourcePalette::rebuild()
{
    m_rebuilding = true;
    m_list->clear();
    const ChartModel &m = m_doc->model();
    for (const Resource &r : m.resources) {
        auto *item = new QListWidgetItem(Icons::resourceBadge(r), r.name);
        item->setData(Qt::UserRole, r.id.toString());
        item->setToolTip(QStringLiteral("%1 · %2% · %3").arg(r.name).arg(std::lround(r.availability * 100))
                             .arg(r.workCalendar.shortDescription()));
        m_list->addItem(item);
    }
    m_list->setVisible(!m.resources.isEmpty());
    findChild<QLabel *>(QStringLiteral("emptyNote"))->setVisible(m.resources.isEmpty());
    // Sized to its rows, so the column scrolls as a whole rather than this list inside it.
    m_list->setFixedHeight(m.resources.isEmpty() ? 0 : m_list->sizeHintForRow(0) * m.resources.size() + 4);
    m_rebuilding = false;
    syncSelection();
}

void ResourcePalette::syncSelection()
{
    const QUuid selected = m_doc->selection().resource;
    const QSignalBlocker b(m_list);
    for (int i = 0; i < m_list->count(); ++i)
        m_list->item(i)->setSelected(QUuid::fromString(m_list->item(i)->data(Qt::UserRole).toString()) == selected);
}

void ResourcePalette::addResource()
{
    QUuid id;
    m_doc->apply(QStringLiteral("Add Resource"), [&](ChartModel &m) { id = m.addResource(); });
    m_doc->setSelection(Selection::ofResource(id));
    emit resourceAdded(id);
}

void ResourcePalette::deleteResource(const QUuid &id)
{
    m_doc->apply(QStringLiteral("Delete Resource"), [&](ChartModel &m) { m.removeResource(id); });
}

PaletteSection::PaletteSection(const QString &title, const QString &settingsKey, QWidget *content, QWidget *accessory,
                               QWidget *parent)
    : QWidget(parent)
{
    auto *toggle = new DisclosureHeader(title);
    toggle->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); // the whole heading is the target

    auto *header = new QHBoxLayout;
    header->setContentsMargins(0, 0, 0, 0);
    header->addWidget(toggle, 1);
    if (accessory)
        header->addWidget(accessory);

    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(2);
    l->addLayout(header);
    l->addWidget(content);

    const QString key = QStringLiteral("palette/") + settingsKey + QStringLiteral("Open");
    auto apply = [content](bool open) { content->setVisible(open); };
    const bool open = QSettings().value(key, true).toBool();
    toggle->setChecked(open);
    apply(open);
    connect(toggle, &QToolButton::toggled, this, [key, apply](bool on) {
        apply(on);
        QSettings().setValue(key, on);
    });
}
