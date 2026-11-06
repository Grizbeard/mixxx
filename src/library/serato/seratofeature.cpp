#include "library/serato/seratofeature.h"

#include <QBuffer>
#include <QMap>
#include <QSet>
#include <QStandardPaths>
#include <QTextCodec>
#include <QtConcurrentRun>
#include <QtDebug>
#include <QtEndian>
#include <algorithm>
#include <cmath>

#include "library/dao/trackschema.h"
#include "library/library.h"
#include "library/queryutil.h"
#include "library/removabledevicewatcher.h"
#include "library/serato/seratoplaylistmodel.h"
#include "library/trackcollection.h"
#include "library/trackcollectionmanager.h"
#include "library/treeitem.h"
#include "moc_seratofeature.cpp"
#include "util/assert.h"
#include "util/db/dbconnectionpooled.h"
#include "util/db/dbconnectionpooler.h"
#include "widget/wlibrary.h"
#include "widget/wlibrarytextbrowser.h"

std::optional<double> seratoTrackLengthInSeconds(const QString& text) {
    // Minutes and seconds, or hours, minutes and seconds. Only the seconds
    // have a fraction.
    const QStringList parts = text.trimmed().split(QLatin1Char(':'));
    if (parts.size() > 3) {
        return std::nullopt;
    }
    double seconds = 0;
    for (int i = 0; i < parts.size(); ++i) {
        bool ok;
        const double value = parts.at(i).toDouble(&ok);
        if (!ok || !std::isfinite(value) || value < 0) {
            return std::nullopt;
        }
        if (i < parts.size() - 1 && value != std::floor(value)) {
            return std::nullopt;
        }
        seconds = seconds * 60 + value;
    }
    return seconds;
}

namespace {

// Serato Database Field IDs
// The "magic" value is the short 4 byte ascii code interpreted as quint32, so
// that we can use the value in a switch statement instead of going through
// a strcmp if/else ladder.
enum class FieldId : quint32 {
    Version = 0x7672736e,        // vrsn
    Track = 0x6f74726b,          // otrk
    FileType = 0x74747970,       // ttyp
    FilePath = 0x7066696c,       // pfil
    SongTitle = 0x74736e67,      // tsng
    Artist = 0x74617274,         // tart
    Album = 0x74616c62,          // talb
    Genre = 0x7467656e,          // tgen
    Comment = 0x74636f6d,        // tcom
    Grouping = 0x74677270,       // tgrp
    Label = 0x746c626c,          // tlbl
    Year = 0x74747972,           // ttyr
    Length = 0x746c656e,         // tlen
    Bitrate = 0x74626974,        // tbit
    SampleRate = 0x74736d70,     // tsmp
    Bpm = 0x7462706d,            // tbpm
    DateAddedText = 0x74616464,  // tadd
    DateAdded = 0x75616464,      // uadd
    Key = 0x746b6579,            // tkey
    BeatgridLocked = 0x6262676c, // bbgl
    FileTime = 0x75746d65,       // utme
    Missing = 0x626d6973,        // bmis
    Sorting = 0x7472736f,        // osrt
    ReverseOrder = 0x62726576,   // brev
    ColumnTitle = 0x6f766374,    // ovct
    ColumnName = 0x7476636e,     // tvcn
    ColumnWidth = 0x74766377,    // tvcw
    TrackPath = 0x7074726b,      // ptrk
};

struct serato_track_t {
    QString filetype;
    QString location;
    QString title;
    QString artist;
    QString album;
    QString genre;
    QString comment;
    QString grouping;
    QString label;
    int year = -1;
    std::optional<double> durationInSeconds;
    QString bitrate;
    QString samplerate;
    double bpm = -1.0;
    QString key;
    bool beatgridlocked = false;
    bool missing = false;
    quint32 filetime = 0;
    quint32 datetimeadded = 0;
};

const QString kDatabaseDirectory = QStringLiteral("_Serato_");
const QString kDatabaseFilename = QStringLiteral("database V2");
const QString kCrateDirectory = QStringLiteral("Subcrates");
const QString kCrateFilter = QStringLiteral("*.crate");
// Serato encodes crate folders in the crate's file name, e.g. a crate
// named "Techno%%Peak Time.crate" is displayed by Serato inside a
// "Techno" folder. This has no equivalent in Mixxx's own crate schema,
// so we only reconstruct it for display in the Serato sidebar tree.
const QString kCrateFolderDelimiter = QStringLiteral("%%");
const QString kSmartCrateDirectory = QStringLiteral("Smart Crates");
const QString kSmartCrateFilter = QStringLiteral("*.scrate");

const QString kSeratoLibraryTable = QStringLiteral("serato_library");
const QString kSeratoPlaylistsTable = QStringLiteral("serato_playlists");
const QString kSeratoPlaylistTracksTable = QStringLiteral("serato_playlist_tracks");

constexpr int kHeaderSize = 2 * sizeof(quint32);

int createPlaylist(const QSqlDatabase& database, const QString& name, const QString& databasePath) {
    QSqlQuery query(database);
    query.prepare(
            "INSERT INTO serato_playlists (name, serato_db)"
            "VALUES (:name, :serato_db)");
    query.bindValue(":name", name);
    query.bindValue(":serato_db", databasePath);

    if (!query.exec()) {
        LOG_FAILED_QUERY(query) << "databasePath: " << databasePath;
        return -1;
    }

    return query.lastInsertId().toInt();
}

int insertTrackIntoPlaylist(const QSqlDatabase& database, int playlistId, int trackId, int position) {
    QSqlQuery query(database);
    query.prepare(
            "INSERT INTO serato_playlist_tracks (playlist_id, track_id, position) "
            "VALUES (:playlist_id, :track_id, :position)");
    query.bindValue(":playlist_id", playlistId);
    query.bindValue(":track_id", trackId);
    query.bindValue(":position", position);

    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return -1;
    }

    return query.lastInsertId().toInt();
}

inline QString utf16beToQString(const QByteArray& data, const quint32 size) {
    return QTextCodec::codecForName("UTF-16BE")->toUnicode(data, size);
}

inline bool bytesToBoolean(const QByteArray& data) {
    VERIFY_OR_DEBUG_ASSERT(!data.isEmpty()) {
        return false;
    }
    return data.at(0) != 0;
}

inline quint32 bytesToUInt32(const QByteArray& data) {
    VERIFY_OR_DEBUG_ASSERT(data.size() >= static_cast<int>(sizeof(quint32))) {
        return 0;
    }
    return qFromBigEndian<quint32>(data.constData());
}

inline bool parseTrack(serato_track_t* track, QIODevice* buffer) {
    QByteArray headerData = buffer->read(kHeaderSize);
    while (headerData.length() == kHeaderSize) {
        quint32 fieldId = bytesToUInt32(headerData.mid(0, sizeof(quint32)));
        quint32 fieldSize = bytesToUInt32(headerData.mid(sizeof(quint32), kHeaderSize));

        // Read field data
        QByteArray data = buffer->read(fieldSize);
        if (static_cast<quint32>(data.length()) != fieldSize) {
            QString fieldName = QString(headerData.mid(0, sizeof(quint32)));
            qWarning() << "Failed to read "
                       << fieldSize
                       << " bytes for "
                       << fieldName
                       << " field.";
            return false;
        }

        // Parse field data
        switch (static_cast<FieldId>(fieldId)) {
        case FieldId::FileType:
            track->filetype = utf16beToQString(data, fieldSize);
            break;
        case FieldId::FilePath:
            track->location = utf16beToQString(data, fieldSize);
            break;
        case FieldId::SongTitle:
            track->title = utf16beToQString(data, fieldSize);
            break;
        case FieldId::Artist:
            track->artist = utf16beToQString(data, fieldSize);
            break;
        case FieldId::Album:
            track->album = utf16beToQString(data, fieldSize);
            break;
        case FieldId::Genre:
            track->genre = utf16beToQString(data, fieldSize);
            break;
        case FieldId::Length:
            track->durationInSeconds =
                    seratoTrackLengthInSeconds(utf16beToQString(data, fieldSize));
            break;
        case FieldId::Bitrate:
            track->bitrate = utf16beToQString(data, fieldSize);
            break;
        case FieldId::SampleRate:
            track->samplerate = utf16beToQString(data, fieldSize);
            break;
        case FieldId::Bpm: {
            bool ok;
            double bpm = utf16beToQString(data, fieldSize).toDouble(&ok);
            if (ok) {
                track->bpm = bpm;
            }
            break;
        }
        case FieldId::Comment:
            track->comment = utf16beToQString(data, fieldSize);
            break;
        case FieldId::Grouping:
            track->grouping = utf16beToQString(data, fieldSize);
            break;
        case FieldId::Label:
            track->label = utf16beToQString(data, fieldSize);
            break;
        case FieldId::Year: {
            // 4-digit year as string (YYYY)
            bool ok;
            int year = utf16beToQString(data, fieldSize).toInt(&ok);
            if (ok) {
                track->year = year;
            }
            break;
        }
        case FieldId::Key:
            track->key = utf16beToQString(data, fieldSize);
            break;
        case FieldId::BeatgridLocked:
            track->beatgridlocked = bytesToBoolean(data);
            break;
        case FieldId::Missing:
            if (fieldSize == 1) {
                track->missing = bytesToBoolean(data);
            }
            break;
        case FieldId::FileTime:
            // POSIX timestamp
            if (fieldSize == sizeof(quint32)) {
                track->filetime = bytesToUInt32(data);
            }
            break;
        case FieldId::DateAdded:
            // POSIX timestamp
            if (fieldSize == sizeof(quint32)) {
                track->datetimeadded = bytesToUInt32(data);
            }
            break;
        case FieldId::DateAddedText:
            // Ignore this field, but do not print a debug message. It's the
            // same as the regular DateAdded field, but this time the timestamp
            // is a string instead of an unsigned integer. Since we already
            // parse the integer version, it doesn't make sense to parse this.
            break;
        default: {
            QString fieldName = QString(headerData.mid(0, sizeof(quint32)));
            qDebug() << "Ignoring unknown field "
                     << fieldName
                     << " ("
                     << fieldSize
                     << " bytes).";
        }
        }

        headerData = buffer->read(kHeaderSize);
    }

    if (headerData.length() != 0) {
        qWarning() << "Found "
                   << headerData.length()
                   << " extra bytes at end of track definition.";
        return false;
    }

    // Ignore tracks with empty location fields. The track location is used as
    // identifier by Serato (e.g. it's also used to reference them in Crates).
    if (track->location.isEmpty()) {
        qWarning() << "Found track with empty location field.";
        return false;
    }

    return true;
}

inline QString parseCrateTrackPath(QIODevice* buffer) {
    QString location;
    QByteArray headerData = buffer->read(kHeaderSize);
    while (headerData.length() == kHeaderSize) {
        quint32 fieldId = bytesToUInt32(headerData.mid(0, sizeof(quint32)));
        quint32 fieldSize = bytesToUInt32(headerData.mid(sizeof(quint32), kHeaderSize));

        // Read field data
        QByteArray data = buffer->read(fieldSize);
        if (static_cast<quint32>(data.length()) != fieldSize) {
            QString fieldName = QString(headerData.mid(0, sizeof(quint32)));
            qWarning() << "Failed to read "
                       << fieldSize
                       << " bytes for "
                       << fieldName
                       << " field.";
            return QString();
        }

        // Parse field data
        switch (static_cast<FieldId>(fieldId)) {
        case FieldId::TrackPath:
            location = utf16beToQString(data, fieldSize);
            break;
        default: {
            QString fieldName = QString(headerData.mid(0, sizeof(quint32)));
            qDebug() << "Ignoring unknown field "
                     << fieldName
                     << " ("
                     << fieldSize
                     << " bytes).";
        }
        }

        headerData = buffer->read(kHeaderSize);
    }

    if (headerData.length() != 0) {
        qWarning() << "Found "
                   << headerData.length()
                   << " extra bytes at end of track definition.";
        return QString();
    }

    return location;
}

// One node of the crate tree, keyed elsewhere by its "%%"-delimited path.
struct SeratoCrateNode {
    // Path of the ".crate" file backing this node. Empty for folder levels
    // that Serato has no crate file of its own for.
    QString filePath;
    // Tracks of this crate alone, in the order they appear in the file.
    QList<int> trackIds;
};

// A crate path paired with its split segments, so the tree can be ordered
// without splitting each path again on every comparison.
struct SeratoCratePath {
    QStringList segments;
    QString path;
};

QString parseCrate(
        const QSqlDatabase& database,
        const QString& databasePath,
        const QString& crateFilePath,
        const QMap<QString, int>& trackIdMap,
        QList<int>* pTrackIds) {
    // completeBaseName() strips only the ".crate" suffix, so crate names that
    // contain dots (e.g. "Hip Hop Vol. 2.crate") survive intact.
    QString crateName = QFileInfo(crateFilePath).completeBaseName();
    qDebug() << "Parsing crate"
             << crateName
             << "at" << crateFilePath;

    //Open the database connection in this thread.
    VERIFY_OR_DEBUG_ASSERT(database.isOpen()) {
        qWarning() << "Failed to open database for Serato parser."
                   << database.lastError();
        return QString();
    }

    mixxx::FileInfo fileInfo(crateFilePath);
    QFile crateFile(crateFilePath);
    if (!Sandbox::askForAccess(&fileInfo) || !crateFile.open(QIODevice::ReadOnly)) {
        qWarning() << "Failed to open file "
                   << crateFilePath
                   << " for reading:"
                   << crateFile.errorString();
        return QString();
    }

    int playlistId = createPlaylist(database, crateFilePath, databasePath);
    if (playlistId < 0) {
        qWarning() << "Failed to create library playlist for "
                   << crateFilePath;
        return QString();
    }

    int trackCount = 0;
    QByteArray headerData = crateFile.read(kHeaderSize);
    while (headerData.length() == kHeaderSize) {
        quint32 fieldId = bytesToUInt32(headerData.mid(0, sizeof(quint32)));
        quint32 fieldSize = bytesToUInt32(headerData.mid(sizeof(quint32), kHeaderSize));

        // Read field data
        QByteArray data = crateFile.read(fieldSize);
        if (static_cast<quint32>(data.length()) != fieldSize) {
            QString fieldName = QString(headerData.mid(0, sizeof(quint32)));
            qWarning() << "Failed to read "
                       << fieldSize
                       << " bytes for "
                       << fieldName
                       << " field from "
                       << crateFilePath
                       << ".";
            return QString();
        }

        // Parse field data
        switch (static_cast<FieldId>(fieldId)) {
        case FieldId::Version: {
            QString version = utf16beToQString(data, fieldSize);
            qDebug() << "Serato Database Version: "
                     << version;
            break;
        }
        case FieldId::Track: {
            QBuffer buffer(&data);
            buffer.open(QIODevice::ReadOnly);
            QString location = parseCrateTrackPath(&buffer);
            if (!location.isEmpty()) {
                int trackId = trackIdMap.value(location, -1);
                insertTrackIntoPlaylist(database, playlistId, trackId, trackCount);
                if (pTrackIds) {
                    pTrackIds->append(trackId);
                }
                trackCount++;
                break;
            }
            break;
        }
        default: {
            QString fieldName = QString(headerData.mid(0, sizeof(quint32)));
            qDebug() << "Ignoring unknown field "
                     << fieldName
                     << " ("
                     << fieldSize
                     << " bytes) in database "
                     << crateFilePath
                     << ".";
        }
        }

        headerData = crateFile.read(kHeaderSize);
    }

    if (headerData.length() != 0) {
        qWarning() << "Found "
                   << headerData.length()
                   << " extra bytes at end of Serato database file "
                   << crateFilePath
                   << ".";
    }

    return crateName;
}

// Runs on a worker thread, so it is handed everything it needs by value and
// touches no tree item the GUI thread can see. The crates it builds come back
// in the result, detached, to be attached on the GUI thread.
SeratoDatabaseParseResult parseDatabase(mixxx::DbConnectionPoolPtr dbConnectionPool,
        QString databaseName,
        QString databaseFilePath,
        const QIcon& crateIcon) {
    QDir databaseDir = QFileInfo(databaseFilePath).dir();

    QDir databaseRootDir = QDir(databaseDir);
    databaseRootDir.cdUp();

#if defined(__WINDOWS__)
    // On Windows, all paths are relative to drive root of the database (e.g.
    // "C:\"). Qt doesn't seem to provide a way to find it for a specific path,
    // so we just call cdUp() until it stops working.
    while (databaseRootDir.cdUp()) {
        // Nothing to do here
    }
#else
    // If the file is on an external drive, the database path are relative to
    // its mountpoint, i.e. the parent directory of the _Serato_
    // directory. This means we can just use the path as-is.
    //
    // If the file is not on an external drive, the paths are all relative to
    // the file system's root directory ("/").
    //
    // Serato does not exist on Linux, if it did, it would probably just mirror
    // the way paths are handled on OSX.
    if (databaseRootDir.canonicalPath().startsWith(QDir::homePath())) {
        databaseRootDir.setPath(QDir::rootPath());
    }
#endif

    qDebug() << "Parsing Serato database"
             << databaseName
             << "at" << databaseFilePath;

    if (!QFile(databaseFilePath).exists()) {
        qWarning() << "Serato database file not found: "
                   << databaseFilePath;
        return {databaseFilePath, {}};
    }

    // The pooler limits the lifetime all thread-local connections,
    // that should be closed immediately before exiting this function.
    const mixxx::DbConnectionPooler dbConnectionPooler(dbConnectionPool);
    QSqlDatabase database = mixxx::DbConnectionPooled(dbConnectionPool);

    //Open the database connection in this thread.
    VERIFY_OR_DEBUG_ASSERT(database.isOpen()) {
        qWarning() << "Failed to open database for Serato parser."
                   << database.lastError();
        return {};
    }

    //Give thread a low priority
    QThread* thisThread = QThread::currentThread();
    thisThread->setPriority(QThread::LowPriority);

    ScopedTransaction transaction(database);

    QSqlQuery query(database);
    query.prepare(
            "INSERT INTO " +
            kSeratoLibraryTable + " (" +
            LIBRARYTABLE_TITLE + ", " +
            LIBRARYTABLE_ARTIST + ", " +
            LIBRARYTABLE_ALBUM + ", " +
            LIBRARYTABLE_GENRE + ", " +
            LIBRARYTABLE_COMMENT + ", " +
            LIBRARYTABLE_GROUPING + ", " +
            LIBRARYTABLE_YEAR + ", " +
            LIBRARYTABLE_DURATION + ", " +
            LIBRARYTABLE_BITRATE + ", " +
            LIBRARYTABLE_SAMPLERATE + ", " +
            LIBRARYTABLE_BPM + ", " +
            LIBRARYTABLE_KEY + ", " +
            TRACKLOCATIONSTABLE_LOCATION + ", " +
            LIBRARYTABLE_BPM_LOCK + ", " +
            LIBRARYTABLE_DATETIMEADDED +
            ", "
            "label, "
            "serato_db"
            ") VALUES ("
            ":title, "
            ":artist, "
            ":album, "
            ":genre, "
            ":comment, "
            ":grouping, "
            ":year, "
            ":duration, "
            ":bitrate, "
            ":samplerate, "
            ":bpm, "
            ":key, "
            ":location, "
            ":bpm_lock, "
            ":datetime_added, "
            ":label, "
            ":serato_db"
            ")");

    mixxx::FileInfo fileInfo(databaseFilePath);
    QFile databaseFile(databaseFilePath);
    if (!Sandbox::askForAccess(&fileInfo) || !databaseFile.open(QIODevice::ReadOnly)) {
        qWarning() << "Failed to open file "
                   << databaseFilePath
                   << " for reading.";
        return {};
    }

    int playlistId = createPlaylist(database, databaseFilePath, databaseDir.path());
    if (playlistId < 0) {
        qWarning() << "Failed to create library playlist for "
                   << databaseFilePath;
        return {};
    }

    int trackCount = 0;
    QMap<QString, int> trackIdMap;
    QByteArray headerData = databaseFile.read(kHeaderSize);
    while (headerData.length() == kHeaderSize) {
        quint32 fieldId = bytesToUInt32(headerData.mid(0, sizeof(quint32)));
        quint32 fieldSize = bytesToUInt32(headerData.mid(sizeof(quint32), kHeaderSize));

        // Read field data
        QByteArray data = databaseFile.read(fieldSize);
        if (static_cast<quint32>(data.length()) != fieldSize) {
            QString fieldName = QString(headerData.mid(0, sizeof(quint32)));
            qWarning() << "Failed to read "
                       << fieldSize
                       << " bytes for "
                       << fieldName
                       << " field from "
                       << databaseFilePath
                       << ".";
            return {};
        }

        // Parse field data
        switch (static_cast<FieldId>(fieldId)) {
        case FieldId::Version: {
            QString version = utf16beToQString(data, fieldSize);
            qDebug() << "Serato Database Version: "
                     << version;
            break;
        }
        case FieldId::Track: {
            serato_track_t track;
            QBuffer buffer(&data);
            buffer.open(QIODevice::ReadOnly);
            if (parseTrack(&track, &buffer)) {
                QString location = databaseRootDir.absoluteFilePath(track.location);
                query.bindValue(":title", track.title);
                query.bindValue(":artist", track.artist);
                query.bindValue(":album", track.album);
                query.bindValue(":genre", track.genre);
                query.bindValue(":comment", track.comment);
                query.bindValue(":grouping", track.grouping);
                query.bindValue(":year", track.year);
                // A length that can't be read is left unknown rather than
                // shown as 00:00.
                query.bindValue(":duration",
                        track.durationInSeconds ? QVariant(*track.durationInSeconds)
                                                : QVariant());
                query.bindValue(":bitrate", track.bitrate);
                query.bindValue(":samplerate", track.samplerate);
                query.bindValue(":bpm", track.bpm);
                query.bindValue(":key", track.key);
                query.bindValue(":location", location);
                query.bindValue(":bpm_lock", track.beatgridlocked);
                query.bindValue(":datetime_added", track.datetimeadded);
                query.bindValue(":label", track.label);
                query.bindValue(":serato_db", databaseDir.path());

                if (!query.exec()) {
                    LOG_FAILED_QUERY(query);
                } else {
                    int trackId = query.lastInsertId().toInt();
                    insertTrackIntoPlaylist(database, playlistId, trackId, trackCount);
                    trackIdMap.insert(track.location, trackId);
                    trackCount++;
                }
                break;
            }
            break;
        }
        default: {
            QString fieldName = QString(headerData.mid(0, sizeof(quint32)));
            qDebug() << "Ignoring unknown field "
                     << fieldName
                     << " ("
                     << fieldSize
                     << " bytes) in database "
                     << databaseFilePath
                     << ".";
        }
        }

        headerData = databaseFile.read(kHeaderSize);
    }

    if (headerData.length() != 0) {
        qWarning() << "Found "
                   << headerData.length()
                   << " extra bytes at end of Serato database file "
                   << databaseFilePath
                   << ".";
    }

    // Parse Crates
    //
    // The top-level crates are returned to the caller rather than attached
    // here, because attaching them would mean this thread writing into the
    // tree the GUI thread is reading.
    QList<TreeItem*> crateItems;
    QDir crateDir = QDir(databaseDir);
    if (crateDir.cd(kCrateDirectory)) {
        QStringList filters;
        filters << kCrateFilter;
        const auto entryList = crateDir.entryList(filters, QDir::NoFilter, QDir::Name);

        // Collect every crate keyed by its "%%"-delimited folder path before
        // building any tree items. A crate that also has subcrates must become
        // a single node rather than a crate node and a folder node side by
        // side, and that is only known once all crates have been seen.
        QMap<QString, SeratoCrateNode> nodesByPath;
        QSet<QString> pathsWithChildren;
        for (const QString& entry : entryList) {
            QString crateFilePath = crateDir.filePath(entry);
            QList<int> trackIds;
            QString cratePath = parseCrate(
                    database,
                    databaseDir.path(),
                    crateFilePath,
                    trackIdMap,
                    &trackIds);
            if (cratePath.isEmpty()) {
                continue;
            }

            SeratoCrateNode& node = nodesByPath[cratePath];
            node.filePath = crateFilePath;
            node.trackIds = trackIds;

            // Serato has no crate file for a folder that only groups other
            // crates, so materialize any missing ancestor levels.
            const QStringList segments =
                    cratePath.split(kCrateFolderDelimiter, Qt::SkipEmptyParts);
            for (int i = 1; i < segments.size(); ++i) {
                const QString ancestorPath = QStringList(segments.mid(0, i))
                                                     .join(kCrateFolderDelimiter);
                pathsWithChildren.insert(ancestorPath);
                if (!nodesByPath.contains(ancestorPath)) {
                    nodesByPath.insert(ancestorPath, SeratoCrateNode());
                }
            }
        }

        // Order the crates the way Serato lists them, comparing folder names
        // case-insensitively, and always visiting a parent before anything
        // nested inside it so the parent tree item already exists.
        QList<SeratoCratePath> orderedPaths;
        orderedPaths.reserve(nodesByPath.size());
        for (auto it = nodesByPath.constBegin(); it != nodesByPath.constEnd(); ++it) {
            const QStringList segments =
                    it.key().split(kCrateFolderDelimiter, Qt::SkipEmptyParts);
            if (segments.isEmpty()) {
                continue;
            }
            orderedPaths.append(SeratoCratePath{segments, it.key()});
        }
        std::sort(orderedPaths.begin(),
                orderedPaths.end(),
                [](const SeratoCratePath& lhs, const SeratoCratePath& rhs) {
                    const qsizetype commonSize =
                            std::min(lhs.segments.size(), rhs.segments.size());
                    for (qsizetype i = 0; i < commonSize; ++i) {
                        int diff = QString::compare(lhs.segments.at(i),
                                rhs.segments.at(i),
                                Qt::CaseInsensitive);
                        if (diff == 0) {
                            // Keep the order stable and deterministic for
                            // names that differ only in case.
                            diff = QString::compare(lhs.segments.at(i),
                                    rhs.segments.at(i),
                                    Qt::CaseSensitive);
                        }
                        if (diff != 0) {
                            return diff < 0;
                        }
                    }
                    // A parent path is a prefix of every path nested inside it,
                    // so the shorter one has to come first.
                    return lhs.segments.size() < rhs.segments.size();
                });

        QMap<QString, TreeItem*> itemsByPath;
        for (const SeratoCratePath& orderedPath : orderedPaths) {
            const QStringList& segments = orderedPath.segments;
            const QString& cratePath = orderedPath.path;

            // A null parent means this crate belongs at the top level of the
            // database, which is also where a crate whose parent could not be
            // resolved ends up rather than being dropped.
            TreeItem* parentItem = nullptr;
            if (segments.size() > 1) {
                const QString parentPath =
                        QStringList(segments.mid(0, segments.size() - 1))
                                .join(kCrateFolderDelimiter);
                parentItem = itemsByPath.value(parentPath, nullptr);
            }

            // A crate without subcrates shows its own tracks. A crate that has
            // subcrates shows its own tracks plus those of every crate nested
            // below it, mirroring Serato's "include subcrate tracks" view.
            QString playlistPath = nodesByPath.value(cratePath).filePath;
            if (pathsWithChildren.contains(cratePath)) {
                playlistPath = crateDir.filePath(cratePath);
                const int playlistId = createPlaylist(
                        database, playlistPath, databaseDir.path());
                if (playlistId < 0) {
                    qWarning() << "Failed to create aggregate playlist for crate"
                               << cratePath;
                    continue;
                }

                const QString descendantPrefix = cratePath + kCrateFolderDelimiter;
                QSet<int> seenTrackIds;
                int trackCount = 0;
                for (auto nested = nodesByPath.constBegin();
                        nested != nodesByPath.constEnd();
                        ++nested) {
                    if (nested.key() != cratePath &&
                            !nested.key().startsWith(descendantPrefix)) {
                        continue;
                    }
                    for (int trackId : nested.value().trackIds) {
                        // Skip tracks missing from the database, and list a
                        // track shared by several subcrates only once.
                        if (trackId < 0 || seenTrackIds.contains(trackId)) {
                            continue;
                        }
                        seenTrackIds.insert(trackId);
                        insertTrackIntoPlaylist(
                                database, playlistId, trackId, trackCount);
                        trackCount++;
                    }
                }
            }

            // The third element is the crate's own playlist, which differs
            // from the first whenever the first is an aggregate. Importing
            // the tree into Mixxx needs each crate's own tracks, while
            // everything else follows what the crate displays.
            QVariant itemData;
            if (!playlistPath.isEmpty()) {
                itemData = QVariant(QList<QVariant>{QVariant(playlistPath),
                        QVariant(true),
                        QVariant(nodesByPath.value(cratePath).filePath)});
            }
            // A top-level crate becomes a detached item that the GUI thread
            // attaches later. Everything nested goes under an item that is
            // itself still detached, so nothing here is reachable from the
            // tree being displayed.
            TreeItem* crateItem = nullptr;
            if (parentItem) {
                crateItem = parentItem->appendChild(segments.last(), itemData);
            } else {
                crateItem = new TreeItem(segments.last(), itemData);
                crateItems.append(crateItem);
            }
            crateItem->setIcon(crateIcon);
            itemsByPath.insert(cratePath, crateItem);
        }
    } else {
        qWarning() << "Failed to open crate directory: "
                   << databaseDir.filePath(kCrateDirectory);
    }

    // TODO: Parse Smart Crates

    transaction.commit();

    return {databaseFilePath, crateItems};
}

// This function is executed in a separate thread other than the main thread
// The returned list owns the pointers, but we can't use a unique_ptr because
// the result is passed by a const reference inside QFuture and than copied
// to the main thread requiring a copy-able object.
QList<TreeItem*> findSeratoDatabases() {
    QThread* thisThread = QThread::currentThread();
    thisThread->setPriority(QThread::LowPriority);

    // Build a list of directories that could contain the _Serato_ directory
    QFileInfoList databaseLocations;
    foreach (const QString& musicDir, QStandardPaths::standardLocations(QStandardPaths::MusicLocation)) {
        databaseLocations.append(QFileInfo(musicDir));
    }
#if defined(__WINDOWS__)
    // Repopulate drive list
    // Using drive.filePath() instead of drive.canonicalPath() as it
    // freezes interface too much if there is a network share mounted
    // (drive letter assigned) but unavailable
    //
    // drive.canonicalPath() make a system call to the underlying filesystem
    // introducing delay if it is unreadable.
    // drive.filePath() doesn't make any access to the filesystem and consequently
    // shorten the delay
    databaseLocations.append(QDir::drives());
#elif defined(__LINUX__)
    // To get devices on Linux, we look for directories under /media and
    // /run/media/$USER.
    const QString userName = QString::fromLocal8Bit(qgetenv("USER"));

    // Add folders under /media to devices.
    QDir mediaDir = QDir(QStringLiteral("/media/"));
    databaseLocations.append(
            mediaDir.entryInfoList(QDir::AllDirs | QDir::NoDotAndDotDot));

    // Add folders under /media/$USER to devices.
    if (mediaDir.cd(userName)) {
        databaseLocations.append(
                mediaDir.entryInfoList(QDir::AllDirs | QDir::NoDotAndDotDot));
    }

    // Add folders under /run/media/$USER to devices.
    QDir runMediaDir = QDir(QStringLiteral("/run/media/"));
    if (runMediaDir.cd(userName)) {
        databaseLocations.append(
                runMediaDir.entryInfoList(QDir::AllDirs | QDir::NoDotAndDotDot));
    }
#elif defined(__APPLE__)
    QDir volumesDir = QDir(QStringLiteral("/Volumes"));
    databaseLocations.append(
            volumesDir.entryInfoList(QDir::AllDirs | QDir::NoDotAndDotDot));
#endif

    QList<TreeItem*> foundDatabases;
    for (const QFileInfo& databaseLocation : std::as_const(databaseLocations)) {
        QDir databaseDir = QDir(databaseLocation.filePath());
        if (!databaseDir.cd(kDatabaseDirectory)) {
            continue;
        }

        if (!databaseDir.exists(kDatabaseFilename)) {
            continue;
        }

        QString displayPath = databaseLocation.filePath();
        if (displayPath.endsWith("/")) {
            displayPath.chop(1);
        }

        TreeItem* foundDatabase = new TreeItem(std::move(displayPath),
                QVariant(QList<QVariant>{
                        QVariant(databaseDir.filePath(kDatabaseFilename)),
                        QVariant(false)}));

        foundDatabases << foundDatabase;
    }

    return foundDatabases;
}

bool createLibraryTable(QSqlDatabase& database, const QString& tableName) {
    qDebug() << "Creating Serato library table: " << tableName;

    QSqlQuery query(database);
    query.prepare(
            "CREATE TABLE IF NOT EXISTS " + tableName +
            " ("
            "    id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "    title TEXT,"
            "    artist TEXT,"
            "    album TEXT,"
            "    genre TEXT,"
            "    comment TEXT,"
            "    grouping TEXT,"
            "    year INTEGER,"
            "    duration INTEGER,"
            "    bitrate TEXT,"
            "    samplerate TEXT,"
            "    bpm FLOAT,"
            "    key TEXT,"
            "    location TEXT,"
            "    bpm_lock INTEGER,"
            "    datetime_added DEFAULT CURRENT_TIMESTAMP,"
            "    label TEXT,"
            "    composer TEXT,"
            "    filename TEXT,"
            "    filetype TEXT,"
            "    remixer TEXT,"
            "    size INTEGER,"
            "    tracknumber TEXT,"
            "    serato_db TEXT"
            ");");

    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }

    return true;
}

bool createPlaylistsTable(QSqlDatabase& database, const QString& tableName) {
    qDebug() << "Creating Serato playlists table: " << tableName;

    QSqlQuery query(database);
    query.prepare(
            "CREATE TABLE IF NOT EXISTS " + tableName +
            " ("
            "    id INTEGER PRIMARY KEY,"
            "    name TEXT,"
            "    serato_db TEXT"
            ");");

    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }

    return true;
}

bool createPlaylistTracksTable(QSqlDatabase& database, const QString& tableName) {
    qDebug() << "Creating Serato playlist tracks table: " << tableName;

    QSqlQuery query(database);
    query.prepare(
            "CREATE TABLE IF NOT EXISTS " + tableName +
            " ("
            "    id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "    playlist_id INTEGER REFERENCES serato_playlists(id),"
            "    track_id INTEGER REFERENCES serato_library(id),"
            "    position INTEGER"
            ");");

    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }

    return true;
}

bool dropTable(QSqlDatabase& database, const QString& tableName) {
    qDebug() << "Dropping Serato table: " << tableName;

    QSqlQuery query(database);
    query.prepare("DROP TABLE IF EXISTS " + tableName);

    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }

    return true;
}

} // anonymous namespace

SeratoFeature::SeratoFeature(
        Library* pLibrary,
        UserSettingsPointer pConfig)
        : BaseExternalLibraryFeature(pLibrary, pConfig, QStringLiteral("serato")),
          m_pSidebarModel(make_parented<TreeItemModel>(this)) {
    QString idColumn = LIBRARYTABLE_ID;
    QStringList columns = {
            LIBRARYTABLE_ID,
            LIBRARYTABLE_TITLE,
            LIBRARYTABLE_ARTIST,
            LIBRARYTABLE_ALBUM,
            LIBRARYTABLE_GENRE,
            LIBRARYTABLE_COMMENT,
            LIBRARYTABLE_GROUPING,
            LIBRARYTABLE_YEAR,
            LIBRARYTABLE_DURATION,
            LIBRARYTABLE_BITRATE,
            LIBRARYTABLE_SAMPLERATE,
            LIBRARYTABLE_BPM,
            LIBRARYTABLE_KEY,
            LIBRARYTABLE_TRACKNUMBER,
            TRACKLOCATIONSTABLE_LOCATION,
            LIBRARYTABLE_BPM_LOCK};
    QStringList searchColumns = {
            LIBRARYTABLE_ARTIST,
            LIBRARYTABLE_TITLE,
            LIBRARYTABLE_ALBUM,
            LIBRARYTABLE_GENRE,
            TRACKLOCATIONSTABLE_LOCATION,
            LIBRARYTABLE_COMMENT,
            LIBRARYTABLE_GROUPING};

    m_trackSource = QSharedPointer<BaseTrackCache>::create(
            m_pTrackCollection,
            kSeratoLibraryTable,
            std::move(idColumn),
            std::move(columns),
            std::move(searchColumns),
            false);
    m_pSeratoPlaylistModel = new SeratoPlaylistModel(
            this, pLibrary->trackCollectionManager(), m_trackSource);

    m_title = tr("Serato");

    QSqlDatabase database = m_pTrackCollection->database();
    ScopedTransaction transaction(database);
    // Drop any leftover temporary Serato database tables if they exist
    dropTable(database, kSeratoPlaylistTracksTable);
    dropTable(database, kSeratoPlaylistsTable);
    dropTable(database, kSeratoLibraryTable);

    // Create new temporary Serato database tables
    createLibraryTable(database, kSeratoLibraryTable);
    createPlaylistsTable(database, kSeratoPlaylistsTable);
    createPlaylistTracksTable(database, kSeratoPlaylistTracksTable);
    transaction.commit();

    connect(&m_databasesFutureWatcher,
            &QFutureWatcher<QList<TreeItem*>>::finished,
            this,
            &SeratoFeature::onSeratoDatabasesFound);
    connect(&m_tracksFutureWatcher,
            &QFutureWatcher<QString>::finished,
            this,
            &SeratoFeature::onTracksFound);
    // A device mounted or unmounted while a search was already running is
    // looked for once that search is done.
    connect(&m_databasesFutureWatcher,
            &QFutureWatcher<QList<TreeItem*>>::finished,
            this,
            [this] {
                if (m_refreshDatabasesAgain) {
                    m_refreshDatabasesAgain = false;
                    refreshDatabases();
                }
            });
    connect(new RemovableDeviceWatcher(
                    RemovableDeviceWatcher::defaultRootPaths(), this),
            &RemovableDeviceWatcher::devicesChanged,
            this,
            &SeratoFeature::refreshDatabases);

    // initialize the model
    m_pSidebarModel->setRootItem(TreeItem::newRoot(this));
}

SeratoFeature::~SeratoFeature() {
    m_databasesFuture.waitForFinished();
    m_tracksFuture.waitForFinished();

    // Drop temporary Serato database tables on shutdown
    QSqlDatabase database = m_pTrackCollection->database();
    ScopedTransaction transaction(database);
    dropTable(database, kSeratoPlaylistTracksTable);
    dropTable(database, kSeratoPlaylistsTable);
    dropTable(database, kSeratoLibraryTable);
    transaction.commit();

    delete m_pSeratoPlaylistModel;
}

void SeratoFeature::bindLibraryWidget(WLibrary* libraryWidget,
        KeyboardEventFilter* keyboard) {
    Q_UNUSED(keyboard);
    WLibraryTextBrowser* edit = new WLibraryTextBrowser(libraryWidget);
    edit->setHtml(formatRootViewHtml());
    edit->setOpenLinks(false);
    connect(edit, &WLibraryTextBrowser::anchorClicked, this, &SeratoFeature::htmlLinkClicked);
    libraryWidget->registerView("SERATOHOME", edit);
}

void SeratoFeature::htmlLinkClicked(const QUrl& link) {
    if (QString(link.path()) == "refresh") {
        activate();
    } else {
        qDebug() << "Unknown link clicked" << link;
    }
}

std::unique_ptr<BaseSqlTableModel>
SeratoFeature::createPlaylistModelForPlaylist(const QVariant& data) {
    VERIFY_OR_DEBUG_ASSERT(data.canConvert<QVariantList>()) {
        return {};
    }
    QVariantList playlists = data.toList();
    VERIFY_OR_DEBUG_ASSERT(playlists.size() > 0) {
        return {};
    }
    auto pModel = std::make_unique<SeratoPlaylistModel>(
            this, m_pLibrary->trackCollectionManager(), m_trackSource);
    pModel->setPlaylist(playlists.at(0).toString());
    return pModel;
}

std::unique_ptr<BaseSqlTableModel>
SeratoFeature::createPlaylistModelForItemItself(const QVariant& data) {
    VERIFY_OR_DEBUG_ASSERT(data.canConvert<QVariantList>()) {
        return {};
    }
    const QVariantList playlists = data.toList();
    // The third element is the crate's own playlist. It is empty for a folder
    // Serato has no crate file for, which contributes no tracks of its own.
    if (playlists.size() < 3 || playlists.at(2).toString().isEmpty()) {
        return {};
    }
    auto pModel = std::make_unique<SeratoPlaylistModel>(
            this, m_pLibrary->trackCollectionManager(), m_trackSource);
    pModel->setPlaylist(playlists.at(2).toString());
    return pModel;
}

QVariant SeratoFeature::title() {
    return m_title;
}

bool SeratoFeature::isSupported() {
    return true;
}

TreeItemModel* SeratoFeature::sidebarModel() const {
    return m_pSidebarModel;
}

QString SeratoFeature::formatRootViewHtml() const {
    QString title = tr("Serato");
    QString summary = tr("Reads the following from the Serato Music directory and removable devices:");
    QStringList items;

    items << tr("Tracks")
          << tr("Crates");

    QString html;
    QString refreshLink = tr("Check for Serato databases (refresh)");
    html.append(QString("<h2>%1</h2>").arg(title));
    html.append(QString("<p>%1</p>").arg(summary));
    html.append(QString("<ul>"));
    for (const auto& item : std::as_const(items)) {
        html.append(QString("<li>%1</li>").arg(item));
    }
    html.append(QString("</ul>"));

    //Colorize links in lighter blue, instead of QT default dark blue.
    //Links are still different from regular text, but readable on dark/light backgrounds.
    //https://github.com/mixxxdj/mixxx/issues/9103
    html.append(QString("<a style=\"color:#0496FF;\" href=\"refresh\">%1</a>")
                        .arg(refreshLink));
    return html;
}

void SeratoFeature::refreshLibraryModels() {
}

void SeratoFeature::activate() {
    qDebug() << "SeratoFeature::activate()";

    refreshDatabases();

    emit enableCoverArtDisplay(true);
    emit switchToView("SERATOHOME");
    emit disableSearch();
}

void SeratoFeature::refreshDatabases() {
    if (m_databasesFuture.isRunning()) {
        m_refreshDatabasesAgain = true;
        return;
    }
    // Let a worker thread do the parsing
    m_databasesFuture = QtConcurrent::run(findSeratoDatabases);
    m_databasesFutureWatcher.setFuture(m_databasesFuture);
    m_title = tr("(loading) Serato");
    //calls a slot in the sidebar model such that 'Serato (isLoading)' is displayed.
    emit featureIsLoading(this, true);
}

void SeratoFeature::activateChild(const QModelIndex& index) {
    if (!index.isValid()) {
        return;
    }

    //access underlying TreeItem object
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    if (!(item && item->getData().isValid())) {
        return;
    }

    // TreeItem list data holds 2 or 3 values in a QList:
    //
    //     1. Playlist Name/Path (QString)
    //     2. isPlaylist (boolean)
    //     3. The crate's own playlist path, for crate items only (QString)
    //
    // If the second element is false, then the database does still have to be
    // parsed. The third element is absent on the per-device database items,
    // which are not crates and so have no crate file of their own.
    QList<QVariant> data = item->getData().toList();
    VERIFY_OR_DEBUG_ASSERT(data.size() >= 2) {
        return;
    }
    QString playlist = data[0].toString();
    bool isPlaylist = data[1].toBool();

    qDebug() << "SeratoFeature::activateChild " << item->getLabel();

    if (!isPlaylist) {
        // This device is now a playlist element, future activations should
        // treat is as such.
        //
        // Do this before handing the task off, and give the task its own copy
        // of what it needs from this item. Writing the item's data here while
        // the task read it back off the same item raced on the QVariant's
        // shared data and corrupted the heap.
        const QString databaseName = item->getLabel();
        data[1] = QVariant(true);
        item->setData(QVariant(data));

        // Remember which item the crates belong under. The parse hands them
        // back detached, and by then this item pointer may be long gone.
        m_parsingDatabaseLabel = databaseName;

        // Let a worker thread do the parsing
        m_tracksFuture = QtConcurrent::run(parseDatabase,
                static_cast<Library*>(parent())->dbConnectionPool(),
                databaseName,
                playlist,
                iconForName(m_pConfig, QStringLiteral("crates")));
        m_tracksFutureWatcher.setFuture(m_tracksFuture);
    } else {
        qDebug() << "Activate Serato Playlist: " << playlist;
        emit saveModelState();
        m_pSeratoPlaylistModel->setPlaylist(playlist);
        emit showTrackModel(m_pSeratoPlaylistModel);
    }
}

void SeratoFeature::onSeratoDatabasesFound() {
    const QList<TreeItem*> result = m_databasesFuture.result();
    auto foundDatabases = std::vector<std::unique_ptr<TreeItem>>(result.cbegin(), result.cend());

    clearLastRightClickedIndex();

    TreeItem* root = m_pSidebarModel->getRootItem();
    QSqlDatabase database = m_pTrackCollection->database();

    if (foundDatabases.size() == 0) {
        // No Serato databases found

        if (root->childRows() > 0) {
            // Devices have since been unmounted
            m_pSidebarModel->removeRows(0, root->childRows());
        }
    } else {
        // Backwards, since removing a row moves the next one into its place.
        for (int databaseIndex = root->childRows() - 1; databaseIndex >= 0; databaseIndex--) {
            TreeItem* child = root->child(databaseIndex);
            bool removeChild = true;

            for (const auto& pDatabaseFound : foundDatabases) {
                if (pDatabaseFound->getLabel() == child->getLabel()) {
                    removeChild = false;
                    break;
                }
            }
            if (removeChild) {
                // Device has since been unmounted, cleanup DB
                m_pSidebarModel->removeRows(databaseIndex, 1);
            }
        }

        std::vector<std::unique_ptr<TreeItem>> childrenToAdd;

        for (auto&& pDatabaseFound : foundDatabases) {
            bool addNewChild = true;
            for (int databaseIndex = 0; databaseIndex < root->childRows(); databaseIndex++) {
                TreeItem* child = root->child(databaseIndex);
                if (pDatabaseFound->getLabel() == child->getLabel()) {
                    // This database already exists in the TreeModel, don't add or parse is again
                    addNewChild = false;
                    break;
                }
            }
            if (addNewChild) {
                childrenToAdd.push_back(std::move(pDatabaseFound));
            }
        }

        if (!childrenToAdd.empty()) {
            m_pSidebarModel->insertTreeItemRows(std::move(childrenToAdd), 0);
            // insertTreeItemRows() alone doesn't make WLibrarySidebar draw
            // this row's expand arrow: unlike a feature populated up front
            // (Crates, Playlists), the "Serato" row was already rendered as
            // a leaf by the time this on-demand device scan finishes, and
            // nothing else asks the view to reconsider it -- the found
            // database is real and reachable (confirmed live on the Pi
            // appliance: a manually forced expand() shows it fine), it's
            // only the collapsed-row decoration that never updates.
            // Selecting the newly-found database routes through
            // WLibrarySidebar::selectIndex(), which does call expand() on
            // its parent -- the same path SetlogFeature's dynamic history
            // sessions already rely on.
            emit featureSelect(this, m_pSidebarModel->index(0, 0));
        }
    }

    // calls a slot in the sidebarmodel such that 'isLoading' is removed from the feature title.
    m_title = tr("Serato");
    emit featureLoadingFinished(this);
}

void SeratoFeature::onTracksFound() {
    qDebug() << "onTracksFound";

    const SeratoDatabaseParseResult result = m_tracksFuture.result();

    // Attach the crates the parse built. This runs on the GUI thread, which
    // is the whole reason the parse returns them detached instead of adding
    // them to the tree itself.
    std::vector<std::unique_ptr<TreeItem>> crateRows;
    crateRows.reserve(result.crateItems.size());
    for (TreeItem* pCrateItem : result.crateItems) {
        crateRows.push_back(std::unique_ptr<TreeItem>(pCrateItem));
    }

    // Find the database item by label. An index or a pointer taken before the
    // parse started would not have survived the device list being refreshed.
    TreeItem* pRootItem = m_pSidebarModel->getRootItem();
    QModelIndex databaseIndex;
    if (pRootItem) {
        for (int row = 0; row < pRootItem->childRows(); ++row) {
            if (pRootItem->child(row)->getLabel() == m_parsingDatabaseLabel) {
                databaseIndex = m_pSidebarModel->index(row, 0);
                break;
            }
        }
    }
    if (databaseIndex.isValid()) {
        if (!crateRows.empty()) {
            m_pSidebarModel->insertTreeItemRows(std::move(crateRows), 0, databaseIndex);
        }
    } else {
        // The device went away while it was being parsed, so the crates have
        // nowhere to go. crateRows owns them and will free them here.
        qWarning() << "Discarding" << crateRows.size()
                   << "Serato crates because the device"
                   << m_parsingDatabaseLabel << "is gone";
    }
    m_parsingDatabaseLabel.clear();

    qDebug() << "Show Serato Database Playlist: " << result.databasePlaylistPath;
    emit saveModelState();
    m_pSeratoPlaylistModel->setPlaylist(result.databasePlaylistPath);
    emit showTrackModel(m_pSeratoPlaylistModel);
}
