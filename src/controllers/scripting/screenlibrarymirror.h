#pragma once

#include <QAbstractListModel>
#include <QColor>
#include <QMutex>
#include <QTimer>
#include <QVariantList>
#include <QVector>
#include <functional>
#include <memory>

class Library;

/// Mirrors the track list shown in Mixxx's main library view (whatever
/// crate, playlist or search is open there) into a controller screen's QML
/// scene, together with its selected row. Selecting or loading a row from the
/// screen selects it in that view, so the controller's own LOAD buttons and
/// browse knob, which act on the main library, stay in step with the screen.
///
/// Lives on the controller thread and is exposed to QML as the context
/// property "libraryMirror". The library view belongs to the main thread, so
/// every read and selection happens there: while `active`, the mirror asks
/// the main thread for a snapshot a few times per second and applies the
/// result on its next tick. Rows are only re-sent when the list changes.
class ScreenLibraryMirror : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(bool active READ isActive WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(bool available READ isAvailable NOTIFY availableChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY countChanged)
    Q_PROPERTY(int selectedRow READ selectedRow NOTIFY selectedRowChanged)
    Q_PROPERTY(QString selectedTitle READ selectedTitle NOTIFY selectedRowChanged)
    Q_PROPERTY(QString selectedArtist READ selectedArtist NOTIFY selectedRowChanged)
    /// The sidebar (sources) tree, flattened: only expanded items show their
    /// children. Each entry: {label, depth, hasChildren, expanded}.
    Q_PROPERTY(QVariantList sources READ sources NOTIFY sourcesChanged)
    Q_PROPERTY(int currentSource READ currentSource NOTIFY currentSourceChanged)

  public:
    enum Role {
        ArtistRole = Qt::UserRole + 1,
        TitleRole,
        BpmRole,
        KeyRole,
        DurationRole,
        ColorRole,
    };

    struct Row {
        QString artist;
        QString title;
        QString bpm;
        QString key;
        QString duration;
        QColor color;
    };

    /// What identifies the list currently shown, to tell when to re-send rows.
    struct Signature {
        const void* pModel{nullptr};
        int rowCount{-1};
        int sortSection{-1};
        int sortOrder{-1};
        QString sample; // a few cells, to catch a new search with the same count
        bool operator==(const Signature& other) const = default;
    };

    struct SourceRow {
        QString label;
        int depth{0};
        bool hasChildren{false};
        bool expanded{false};
    };

    struct Snapshot {
        Signature signature;
        bool available{false};
        bool rowsIncluded{false};
        QVector<Row> rows;
        int selectedRow{-1};
        // Which request produced this snapshot (see m_requestSequence).
        quint64 requestSequence{0};
        // The sidebar, re-sent only when its hash changes.
        bool sourcesIncluded{false};
        size_t sourcesHash{0};
        QVector<SourceRow> sources;
        int currentSource{-1};
    };

    /// At most this many rows are mirrored.
    static constexpr int kMaxRows = 20000;

    ScreenLibraryMirror(std::shared_ptr<Library> pLibrary, QObject* pParent);
    ~ScreenLibraryMirror() override;

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    bool isActive() const {
        return m_active;
    }
    void setActive(bool active);
    bool isAvailable() const {
        return m_available;
    }
    int count() const {
        return static_cast<int>(m_rows.size());
    }
    int totalCount() const {
        return m_signature.rowCount < 0 ? 0 : m_signature.rowCount;
    }
    int selectedRow() const {
        return m_selectedRow;
    }
    QString selectedTitle() const {
        return m_selectedRow >= 0 && m_selectedRow < m_rows.size() ? m_rows.at(m_selectedRow).title
                                                                     : QString();
    }
    QString selectedArtist() const {
        return m_selectedRow >= 0 && m_selectedRow < m_rows.size() ? m_rows.at(m_selectedRow).artist
                                                                     : QString();
    }

    /// Select `row` in the main library view (as if clicked there).
    Q_INVOKABLE void selectRow(int row);
    /// Select `row` and load it onto deck `deck` (1-4).
    Q_INVOKABLE void loadRowToDeck(int row, int deck);

    QVariantList sources() const {
        return m_sources;
    }
    int currentSource() const {
        return m_currentSource;
    }
    /// Open sidebar item `row` (of `sources`), as if clicked in Mixxx.
    Q_INVOKABLE void activateSource(int row);
    /// Expand or collapse sidebar item `row`.
    Q_INVOKABLE void toggleSource(int row);

    /// Reads the active library view and the sidebar. Main thread only.
    static Snapshot takeSnapshot(
            Library* pLibrary, const Signature& known, size_t knownSourcesHash);

  signals:
    void activeChanged(bool active);
    void availableChanged(bool available);
    void countChanged();
    void selectedRowChanged(int row);
    void sourcesChanged();
    void currentSourceChanged(int row);

  private slots:
    void poll();

  private:
    struct Shared {
        QMutex mutex;
        bool busy{false};
        bool hasResult{false};
        Snapshot result;
    };

    void apply(Snapshot&& snapshot);
    void runOnMainThread(std::function<void(Library*)> task);
    void showPendingSelection(int row);
    void showPendingSource(int row);
    void runOnSource(int row, std::function<void(Library*, const QModelIndex&)> task);

    const std::weak_ptr<Library> m_pLibrary;
    const std::shared_ptr<Shared> m_pShared;
    QTimer m_timer;
    bool m_active{false};
    bool m_available{false};
    int m_selectedRow{-1};
    // Main-thread tasks run in the order they are posted, so a snapshot
    // requested after a tap reflects it. Snapshots requested before the latest
    // tap still carry the old selection; their selection is ignored, or the
    // highlight would flick back to the previous row for a tick.
    quint64 m_requestSequence{0};
    quint64 m_tapSequence{0};
    quint64 m_sourceTapSequence{0};
    QVariantList m_sources;
    size_t m_sourcesHash{0};
    int m_currentSource{-1};
    Signature m_signature;
    QVector<Row> m_rows;
};
