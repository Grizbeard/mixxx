#include "controllers/scripting/screenlibrarymirror.h"

#include <QHeaderView>
#include <QMutexLocker>
#include <functional>

#include "control/controlobject.h"
#include "library/dao/trackschema.h"
#include "library/library.h"
#include "library/trackmodel.h"
#include "moc_screenlibrarymirror.cpp"
#include "widget/wlibrary.h"
#include "widget/wlibrarysidebar.h"
#include "widget/wtracktableview.h"

namespace {

constexpr int kPollIntervalMs = 250;

WTrackTableView* activeTrackView(Library* pLibrary) {
    if (!pLibrary) {
        return nullptr;
    }
    WLibrary* pLibraryWidget = pLibrary->getLibraryWidget();
    if (!pLibraryWidget) {
        return nullptr;
    }
    return dynamic_cast<WTrackTableView*>(pLibraryWidget->getActiveView());
}

/// At most this many sidebar items are mirrored.
constexpr int kMaxSources = 3000;

struct FlatSource {
    QModelIndex index;
    int depth;
};

/// The sidebar's items in display order: children only under expanded items.
QVector<FlatSource> flattenSidebar(const WLibrarySidebar* pSidebar) {
    QVector<FlatSource> result;
    const QAbstractItemModel* pModel = pSidebar ? pSidebar->model() : nullptr;
    if (!pModel) {
        return result;
    }
    std::function<void(const QModelIndex&, int)> walk = [&](const QModelIndex& parent, int depth) {
        const int rows = pModel->rowCount(parent);
        for (int row = 0; row < rows && result.size() < kMaxSources; ++row) {
            const QModelIndex index = pModel->index(row, 0, parent);
            result.append(FlatSource{index, depth});
            if (pSidebar->isExpanded(index)) {
                walk(index, depth + 1);
            }
        }
    };
    walk(QModelIndex(), 0);
    return result;
}

size_t hashSources(const QVector<ScreenLibraryMirror::SourceRow>& sources) {
    size_t hash = qHash(sources.size());
    for (const auto& source : sources) {
        hash = qHashMulti(hash, source.label, source.depth, source.hasChildren, source.expanded);
    }
    return hash;
}

QString cellText(const QAbstractItemModel* pModel, int row, int column) {
    if (column < 0) {
        return {};
    }
    return pModel->data(pModel->index(row, column), Qt::DisplayRole).toString();
}

} // namespace

ScreenLibraryMirror::ScreenLibraryMirror(std::shared_ptr<Library> pLibrary, QObject* pParent)
        : QAbstractListModel(pParent),
          m_pLibrary(pLibrary),
          m_pShared(std::make_shared<Shared>()) {
    m_timer.setInterval(kPollIntervalMs);
    connect(&m_timer, &QTimer::timeout, this, &ScreenLibraryMirror::poll);
}

ScreenLibraryMirror::~ScreenLibraryMirror() = default;

int ScreenLibraryMirror::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

QVariant ScreenLibraryMirror::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) {
        return {};
    }
    const Row& row = m_rows.at(index.row());
    switch (role) {
    case ArtistRole:
        return row.artist;
    case TitleRole:
        return row.title;
    case BpmRole:
        return row.bpm;
    case KeyRole:
        return row.key;
    case DurationRole:
        return row.duration;
    case ColorRole:
        return row.color;
    default:
        return {};
    }
}

QHash<int, QByteArray> ScreenLibraryMirror::roleNames() const {
    return {
            {ArtistRole, "artist"},
            {TitleRole, "title"},
            {BpmRole, "bpm"},
            {KeyRole, "key"},
            {DurationRole, "duration"},
            {ColorRole, "trackColor"},
    };
}

void ScreenLibraryMirror::setActive(bool active) {
    if (m_active == active) {
        return;
    }
    m_active = active;
    if (m_active) {
        poll();
        m_timer.start();
    } else {
        m_timer.stop();
    }
    emit activeChanged(m_active);
}

void ScreenLibraryMirror::runOnMainThread(std::function<void(Library*)> task) {
    const std::shared_ptr<Library> pLibrary = m_pLibrary.lock();
    if (!pLibrary) {
        return;
    }
    // The Library object lives on the main thread; its event loop runs the task.
    std::weak_ptr<Library> pWeakLibrary = pLibrary;
    QMetaObject::invokeMethod(
            pLibrary.get(),
            [pWeakLibrary, task = std::move(task)]() {
                if (const auto pLibrary = pWeakLibrary.lock()) {
                    task(pLibrary.get());
                }
            },
            Qt::QueuedConnection);
}

void ScreenLibraryMirror::poll() {
    {
        QMutexLocker lock(&m_pShared->mutex);
        if (m_pShared->hasResult) {
            Snapshot snapshot = std::move(m_pShared->result);
            m_pShared->result = Snapshot();
            m_pShared->hasResult = false;
            lock.unlock();
            apply(std::move(snapshot));
            lock.relock();
        }
        if (m_pShared->busy || !m_active) {
            return;
        }
        m_pShared->busy = true;
    }
    const std::shared_ptr<Shared> pShared = m_pShared;
    const Signature known = m_signature;
    const size_t knownSourcesHash = m_sourcesHash;
    const quint64 sequence = ++m_requestSequence;
    runOnMainThread([pShared, known, knownSourcesHash, sequence](Library* pLibrary) {
        Snapshot snapshot = takeSnapshot(pLibrary, known, knownSourcesHash);
        snapshot.requestSequence = sequence;
        QMutexLocker lock(&pShared->mutex);
        pShared->result = std::move(snapshot);
        pShared->hasResult = true;
        pShared->busy = false;
    });
}

void ScreenLibraryMirror::apply(Snapshot&& snapshot) {
    if (snapshot.available != m_available) {
        m_available = snapshot.available;
        emit availableChanged(m_available);
    }
    if (snapshot.sourcesIncluded) {
        QVariantList sources;
        sources.reserve(snapshot.sources.size());
        for (const SourceRow& source : std::as_const(snapshot.sources)) {
            sources.append(QVariantMap{
                    {QStringLiteral("label"), source.label},
                    {QStringLiteral("depth"), source.depth},
                    {QStringLiteral("hasChildren"), source.hasChildren},
                    {QStringLiteral("expanded"), source.expanded},
            });
        }
        m_sources = std::move(sources);
        m_sourcesHash = snapshot.sourcesHash;
        emit sourcesChanged();
    }
    int currentSource = snapshot.currentSource;
    if (snapshot.requestSequence < m_sourceTapSequence) {
        currentSource = m_currentSource; // requested before the latest tap
    }
    if (currentSource != m_currentSource || snapshot.sourcesIncluded) {
        m_currentSource = currentSource;
        emit currentSourceChanged(m_currentSource);
    }

    int selected = snapshot.selectedRow;
    if (snapshot.requestSequence < m_tapSequence) {
        // Requested before the latest tap reached Mixxx: keep the tapped row.
        selected = m_selectedRow;
    }
    if (snapshot.rowsIncluded) {
        beginResetModel();
        m_rows = std::move(snapshot.rows);
        m_signature = snapshot.signature;
        endResetModel();
        emit countChanged();
        // The selected title and artist may have changed with the rows.
        m_selectedRow = selected;
        emit selectedRowChanged(m_selectedRow);
    }
    if (selected != m_selectedRow) {
        m_selectedRow = selected;
        emit selectedRowChanged(m_selectedRow);
    }
}

void ScreenLibraryMirror::showPendingSelection(int row) {
    // Every snapshot requested from now on is posted after the selection.
    m_tapSequence = ++m_requestSequence;
    if (m_selectedRow != row) {
        m_selectedRow = row;
        emit selectedRowChanged(m_selectedRow);
    }
}

// static
ScreenLibraryMirror::Snapshot ScreenLibraryMirror::takeSnapshot(
        Library* pLibrary, const Signature& known, size_t knownSourcesHash) {
    Snapshot snapshot;

    // Sidebar (sources)
    if (const WLibrarySidebar* pSidebar = pLibrary ? pLibrary->getSidebarWidget() : nullptr) {
        const QVector<FlatSource> flat = flattenSidebar(pSidebar);
        const QModelIndex current = pSidebar->currentIndex();
        QVector<SourceRow> sources;
        sources.reserve(flat.size());
        for (int i = 0; i < flat.size(); ++i) {
            const QModelIndex& index = flat.at(i).index;
            sources.append(SourceRow{index.data(Qt::DisplayRole).toString(),
                    flat.at(i).depth,
                    pSidebar->model()->hasChildren(index),
                    pSidebar->isExpanded(index)});
            if (index == current) {
                snapshot.currentSource = i;
            }
        }
        snapshot.sourcesHash = hashSources(sources);
        if (snapshot.sourcesHash != knownSourcesHash) {
            snapshot.sourcesIncluded = true;
            snapshot.sources = std::move(sources);
        }
    }

    WTrackTableView* pView = activeTrackView(pLibrary);
    QAbstractItemModel* pModel = pView ? pView->model() : nullptr;
    // The view's model is the track model (what WTrackTableView::getTrackModel() returns).
    TrackModel* pTrackModel = dynamic_cast<TrackModel*>(pModel);
    if (!pView || !pTrackModel || !pModel) {
        // Not a track list (e.g. a sidebar overview page): nothing to show.
        snapshot.signature = Signature{};
        snapshot.rowsIncluded = known.pModel != nullptr || known.rowCount != -1;
        return snapshot;
    }
    snapshot.available = true;

    const int rowCount = pModel->rowCount();
    const int artistColumn = pTrackModel->fieldIndex(LIBRARYTABLE_ARTIST);
    const int titleColumn = pTrackModel->fieldIndex(LIBRARYTABLE_TITLE);
    const int bpmColumn = pTrackModel->fieldIndex(LIBRARYTABLE_BPM);
    const int keyColumn = pTrackModel->fieldIndex(LIBRARYTABLE_KEY);
    const int durationColumn = pTrackModel->fieldIndex(LIBRARYTABLE_DURATION);
    const int colorColumn = pTrackModel->fieldIndex(LIBRARYTABLE_COLOR);

    Signature& signature = snapshot.signature;
    signature.pModel = pModel;
    signature.rowCount = rowCount;
    if (const QHeaderView* pHeader = pView->horizontalHeader()) {
        signature.sortSection = pHeader->sortIndicatorSection();
        signature.sortOrder = static_cast<int>(pHeader->sortIndicatorOrder());
    }
    if (rowCount > 0) {
        for (int row : {0, rowCount / 2, rowCount - 1}) {
            signature.sample += cellText(pModel, row, titleColumn) + QChar('\x1f') +
                    cellText(pModel, row, artistColumn) + QChar('\x1e');
        }
    }

    const QModelIndex current = pView->currentIndex();
    snapshot.selectedRow = current.isValid() ? current.row() : -1;

    if (signature == known) {
        return snapshot; // same list: only the selection is news
    }
    snapshot.rowsIncluded = true;
    const int mirrored = std::min(rowCount, kMaxRows);
    snapshot.rows.reserve(mirrored);
    for (int row = 0; row < mirrored; ++row) {
        Row entry;
        entry.artist = cellText(pModel, row, artistColumn);
        entry.title = cellText(pModel, row, titleColumn);
        bool ok = false;
        const double bpm = pModel->data(pModel->index(row, bpmColumn), Qt::DisplayRole)
                                   .toDouble(&ok);
        entry.bpm = ok && bpm > 0 ? QString::number(bpm, 'f', 1) : QString();
        entry.key = cellText(pModel, row, keyColumn);
        entry.duration = cellText(pModel, row, durationColumn);
        // No colour is sent as transparent: an invalid QColor reaches QML as black.
        entry.color = QColor(Qt::transparent);
        if (colorColumn >= 0) {
            const QVariant color = pModel->data(pModel->index(row, colorColumn), Qt::DisplayRole);
            if (color.canConvert<QColor>() && color.value<QColor>().isValid()) {
                entry.color = color.value<QColor>();
            }
        }
        snapshot.rows.append(std::move(entry));
    }
    return snapshot;
}

void ScreenLibraryMirror::selectRow(int row) {
    if (row < 0) {
        return;
    }
    const Signature expected = m_signature;
    runOnMainThread([row, expected](Library* pLibrary) {
        WTrackTableView* pView = activeTrackView(pLibrary);
        // Only if the view still shows the list the screen was looking at.
        if (!pView || pView->model() != expected.pModel || row >= pView->model()->rowCount()) {
            return;
        }
        pView->selectRow(row);
        pView->scrollTo(pView->model()->index(row, 0));
    });
    // Show the new selection now, not a poll later.
    showPendingSelection(row);
}

void ScreenLibraryMirror::loadRowToDeck(int row, int deck) {
    if (row < 0 || deck < 1) {
        return;
    }
    const Signature expected = m_signature;
    runOnMainThread([row, deck, expected](Library* pLibrary) {
        WTrackTableView* pView = activeTrackView(pLibrary);
        if (!pView || pView->model() != expected.pModel || row >= pView->model()->rowCount()) {
            return;
        }
        pView->selectRow(row);
        pView->scrollTo(pView->model()->index(row, 0));
        // The same path as the controller's LOAD buttons: load the view's
        // selected track onto the deck.
        ControlObject::set(
                ConfigKey(QStringLiteral("[Channel%1]").arg(deck),
                        QStringLiteral("LoadSelectedTrack")),
                1.0);
    });
    showPendingSelection(row);
}

void ScreenLibraryMirror::showPendingSource(int row) {
    m_sourceTapSequence = ++m_requestSequence;
    if (m_currentSource != row) {
        m_currentSource = row;
        emit currentSourceChanged(m_currentSource);
    }
}

void ScreenLibraryMirror::runOnSource(
        int row, std::function<void(Library*, const QModelIndex&)> task) {
    if (row < 0) {
        return;
    }
    const size_t expectedHash = m_sourcesHash;
    runOnMainThread([row, expectedHash, task = std::move(task)](Library* pLibrary) {
        WLibrarySidebar* pSidebar = pLibrary->getSidebarWidget();
        if (!pSidebar) {
            return;
        }
        // Resolve the row against the tree the screen was showing; if the
        // tree has changed since, do nothing rather than act on another item.
        const QVector<FlatSource> flat = flattenSidebar(pSidebar);
        QVector<SourceRow> sources;
        sources.reserve(flat.size());
        for (const auto& item : flat) {
            sources.append(SourceRow{item.index.data(Qt::DisplayRole).toString(),
                    item.depth,
                    pSidebar->model()->hasChildren(item.index),
                    pSidebar->isExpanded(item.index)});
        }
        if (hashSources(sources) != expectedHash || row >= flat.size()) {
            return;
        }
        task(pLibrary, flat.at(row).index);
    });
}

void ScreenLibraryMirror::activateSource(int row) {
    runOnSource(row, [](Library* pLibrary, const QModelIndex& index) {
        WLibrarySidebar* pSidebar = pLibrary->getSidebarWidget();
        pSidebar->setCurrentIndex(index);
        pSidebar->scrollTo(index);
        // What a mouse click on the item does: the sidebar model opens it.
        Q_EMIT pSidebar->clicked(index);
    });
    showPendingSource(row);
}

void ScreenLibraryMirror::toggleSource(int row) {
    runOnSource(row, [](Library* pLibrary, const QModelIndex& index) {
        WLibrarySidebar* pSidebar = pLibrary->getSidebarWidget();
        // Expanding emits expanded(), which lets the model load children lazily.
        pSidebar->setExpanded(index, !pSidebar->isExpanded(index));
    });
}
