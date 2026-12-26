#include "MarkerPalette.h"

#include "Palette.h"
#include "render/MarkerRender.h"

#include <QApplication>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QVBoxLayout>

namespace {

// Starts a drag carrying the marker's id, which the canvas drops onto an item.
class MarkerList : public QListWidget
{
public:
    using QListWidget::QListWidget;

protected:
    void startDrag(Qt::DropActions) override
    {
        QListWidgetItem *item = currentItem();
        if (!item)
            return;
        Palette::startDrag(this, MarkerPalette::kMarkerMime, item->data(Qt::UserRole).toString().toUtf8(), item->icon().pixmap(22, 22));
    }
};

} // namespace

QIcon MarkerPalette::chipIcon(const MarkerDefinition &d, int size)
{
    const qreal dpr = qApp ? qApp->devicePixelRatio() : 1.0;
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    MarkerValue strongest;
    strongest.markerID = d.id;
    if (d.kind == MarkerKind::Level)
        strongest.level = int(d.levels.size()) - 1;
    MarkerRender::paintChip(p, {d, strongest}, QRectF(1, 1, size - 2, size - 2));
    return QIcon(pm);
}

MarkerPalette::MarkerPalette(Document *doc, QWidget *parent) : QWidget(parent), m_doc(doc)
{
    m_list = new MarkerList;
    m_list->setDragEnabled(true);
    m_list->setDragDropMode(QAbstractItemView::DragOnly);
    m_list->setIconSize(QSize(18, 18));
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->viewport()->setAutoFillBackground(false); // part of the column, not a well in it
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
    m_list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *empty = new QLabel(QStringLiteral("No markers yet. Click + to add one."));
    empty->setWordWrap(true);
    empty->setForegroundRole(QPalette::PlaceholderText);
    empty->setObjectName(QStringLiteral("emptyNote"));

    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(2);
    l->addWidget(empty);
    l->addWidget(m_list);

    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        m_doc->setSelection(Selection::ofMarker(QUuid::fromString(item->data(Qt::UserRole).toString())));
    });
    connect(m_list, &QListWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *item = m_list->itemAt(pos);
        if (!item)
            return;
        const QUuid id = QUuid::fromString(item->data(Qt::UserRole).toString());
        QMenu menu(this);
        menu.addAction(QStringLiteral("Delete Marker"), this, [this, id] { deleteMarker(id); });
        menu.exec(m_list->viewport()->mapToGlobal(pos));
    });
    connect(m_doc, &Document::modelChanged, this, &MarkerPalette::rebuild);
    connect(m_doc, &Document::selectionChanged, this, &MarkerPalette::syncSelection);
    rebuild();
}

void MarkerPalette::rebuild()
{
    const QSignalBlocker b(m_list);
    m_list->clear();
    const ChartModel &m = m_doc->model();
    for (const MarkerDefinition &d : m.markers) {
        auto *item = new QListWidgetItem(chipIcon(d), d.name);
        item->setData(Qt::UserRole, d.id.toString());
        QString tip = MarkerRender::legendText(d);
        item->setToolTip(tip + QStringLiteral("\nDrag onto a task, milestone, or summary."));
        m_list->addItem(item);
    }
    m_list->setVisible(!m.markers.isEmpty());
    findChild<QLabel *>(QStringLiteral("emptyNote"))->setVisible(m.markers.isEmpty());
    m_list->setFixedHeight(m.markers.isEmpty() ? 0 : m_list->sizeHintForRow(0) * m.markers.size() + 4);
    syncSelection();
}

void MarkerPalette::syncSelection()
{
    const QUuid selected = m_doc->selection().marker;
    const QSignalBlocker b(m_list);
    for (int i = 0; i < m_list->count(); ++i)
        m_list->item(i)->setSelected(QUuid::fromString(m_list->item(i)->data(Qt::UserRole).toString()) == selected);
}

void MarkerPalette::addMarker(MarkerKind kind)
{
    QUuid id;
    m_doc->apply(QStringLiteral("Add Marker"), [&](ChartModel &m) { id = m.addMarker(kind); });
    m_doc->setSelection(Selection::ofMarker(id));
}

void MarkerPalette::deleteMarker(const QUuid &id)
{
    m_doc->apply(QStringLiteral("Delete Marker"), [&](ChartModel &m) { m.removeMarker(id); });
}
