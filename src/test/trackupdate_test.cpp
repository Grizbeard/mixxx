#include <QtDebug>

#include "library/coverart.h"
#include "sources/soundsourceproxy.h"
#include "test/mixxxtest.h"
#include "test/soundsourceproviderregistration.h"
#include "track/beats.h"
#include "track/beatsimporter.h"
#include "track/cueinfoimporter.h"
#include "track/track.h"

// Test for updating track metadata and cover art from files.
class TrackUpdateTest : public MixxxTest, SoundSourceProviderRegistration {
  protected:
    static bool hasTrackMetadata(const TrackPointer& pTrack) {
        return !pTrack->getArtist().isEmpty();
    }

    static bool hasCoverArt(const TrackPointer& pTrack) {
        return pTrack->getCoverInfo().type != CoverInfo::NONE;
    }

    static TrackPointer newTestTrack() {
        return Track::newTemporary(
                QDir(MixxxTest::getOrInitTestDir().filePath(QStringLiteral("id3-test-data"))),
                "TOAL_TPE2.mp3");
    }

    TrackPointer newTestTrackParsed() const {
        auto pTrack = newTestTrack();
        EXPECT_EQ(
                SoundSourceProxy::UpdateTrackFromSourceResult::MetadataImportedAndUpdated,
                SoundSourceProxy(pTrack).updateTrackFromSource(
                        SoundSourceProxy::UpdateTrackFromSourceMode::Once,
                        SyncTrackMetadataParams{}));
        EXPECT_TRUE(pTrack->checkSourceSynchronized());
        EXPECT_TRUE(hasTrackMetadata(pTrack));
        EXPECT_TRUE(hasCoverArt(pTrack));
        pTrack->markClean();
        EXPECT_FALSE(pTrack->isDirty());
        return pTrack;
    }

    TrackPointer newTestTrackParsedModified() const {
        auto pTrack = newTestTrackParsed();
        pTrack->setArtist(pTrack->getArtist() + pTrack->getArtist());
        auto coverInfo = pTrack->getCoverInfo();
        coverInfo.type = CoverInfo::FILE;
        coverInfo.source = CoverInfo::USER_SELECTED;
        coverInfo.setImageDigest(QImage(1, 1, QImage::Format_Mono));
        pTrack->setCoverInfo(coverInfo);
        EXPECT_TRUE(pTrack->isDirty());
        return pTrack;
    }
};

TEST_F(TrackUpdateTest, parseModifiedCleanOnce) {
    auto pTrack = newTestTrackParsedModified();
    pTrack->markClean();

    const auto trackMetadataBefore = pTrack->getMetadata();
    const auto coverInfoBefore = pTrack->getCoverInfo();

    // Re-update from source should have no effect
    ASSERT_EQ(
            SoundSourceProxy::UpdateTrackFromSourceResult::NotUpdated,
            SoundSourceProxy(pTrack).updateTrackFromSource(
                    SoundSourceProxy::UpdateTrackFromSourceMode::Once,
                    SyncTrackMetadataParams{}));

    const auto trackMetadataAfter = pTrack->getMetadata();
    const auto coverInfoAfter = pTrack->getCoverInfo();

    // Verify that the track has not been modified
    ASSERT_TRUE(pTrack->checkSourceSynchronized());
    ASSERT_FALSE(pTrack->isDirty());
    ASSERT_EQ(trackMetadataBefore, trackMetadataAfter);
    ASSERT_EQ(coverInfoBefore, coverInfoAfter);
}

TEST_F(TrackUpdateTest, parseModifiedCleanAgainSkipCover) {
    auto pTrack = newTestTrackParsedModified();
    pTrack->markClean();

    const auto trackMetadataBefore = pTrack->getMetadata();
    const auto coverInfoBefore = pTrack->getCoverInfo();

    EXPECT_EQ(
            SoundSourceProxy::UpdateTrackFromSourceResult::MetadataImportedAndUpdated,
            SoundSourceProxy(pTrack).updateTrackFromSource(
                    SoundSourceProxy::UpdateTrackFromSourceMode::Always,
                    SyncTrackMetadataParams{}));

    const auto trackMetadataAfter = pTrack->getMetadata();
    const auto coverInfoAfter = pTrack->getCoverInfo();

    // Updated
    EXPECT_TRUE(pTrack->checkSourceSynchronized());
    EXPECT_TRUE(pTrack->isDirty());
    EXPECT_NE(trackMetadataBefore, trackMetadataAfter);
    EXPECT_EQ(coverInfoBefore, coverInfoAfter);
}

TEST_F(TrackUpdateTest, parseModifiedCleanAgainUpdateCover) {
    auto pTrack = newTestTrackParsedModified();
    auto coverInfo = pTrack->getCoverInfo();
    coverInfo.type = CoverInfo::METADATA;
    coverInfo.source = CoverInfo::GUESSED;
    pTrack->setCoverInfo(coverInfo);
    pTrack->markClean();

    const auto trackMetadataBefore = pTrack->getMetadata();
    const auto coverInfoBefore = pTrack->getCoverInfo();

    EXPECT_EQ(
            SoundSourceProxy::UpdateTrackFromSourceResult::MetadataImportedAndUpdated,
            SoundSourceProxy(pTrack).updateTrackFromSource(
                    SoundSourceProxy::UpdateTrackFromSourceMode::Always,
                    SyncTrackMetadataParams{}));

    const auto trackMetadataAfter = pTrack->getMetadata();
    const auto coverInfoAfter = pTrack->getCoverInfo();

    // Updated
    EXPECT_TRUE(pTrack->checkSourceSynchronized());
    EXPECT_TRUE(pTrack->isDirty());
    EXPECT_NE(trackMetadataBefore, trackMetadataAfter);
    EXPECT_NE(coverInfoBefore, coverInfoAfter);
}

TEST_F(TrackUpdateTest, parseModifiedDirtyAgain) {
    auto pTrack = newTestTrackParsedModified();

    const auto trackMetadataBefore = pTrack->getMetadata();
    const auto coverInfoBefore = pTrack->getCoverInfo();

    EXPECT_EQ(
            SoundSourceProxy::UpdateTrackFromSourceResult::MetadataImportedAndUpdated,
            SoundSourceProxy(pTrack).updateTrackFromSource(
                    SoundSourceProxy::UpdateTrackFromSourceMode::Always,
                    SyncTrackMetadataParams{}));

    const auto trackMetadataAfter = pTrack->getMetadata();
    const auto coverInfoAfter = pTrack->getCoverInfo();

    // Updated
    EXPECT_TRUE(pTrack->checkSourceSynchronized());
    EXPECT_TRUE(pTrack->isDirty());
    EXPECT_NE(trackMetadataBefore, trackMetadataAfter);
    EXPECT_EQ(coverInfoBefore, coverInfoAfter);
}

// TODO: Add tests for SoundSourceProxy::UpdateTrackFromSourceMode::Newer

namespace {

// Hands over a constant tempo grid once, as a Serato beats importer does.
class TestBeatsImporter : public mixxx::BeatsImporter {
  public:
    explicit TestBeatsImporter(mixxx::Bpm bpm)
            : m_bpm(bpm) {
    }

    bool isEmpty() const override {
        return m_imported;
    }

    mixxx::BeatsPointer importBeatsAndApplyTimingOffset(
            const QString& filePath,
            const QString& fileType,
            const mixxx::audio::StreamInfo& streamInfo) override {
        Q_UNUSED(filePath);
        Q_UNUSED(fileType);
        m_imported = true;
        return mixxx::Beats::fromConstTempo(
                streamInfo.getSignalInfo().getSampleRate(),
                mixxx::audio::kStartFramePos,
                m_bpm);
    }

  private:
    const mixxx::Bpm m_bpm;
    bool m_imported = false;
};

// A parsed test track with its audio opened once, so imports apply at once.
TrackPointer newTestTrackWithStreamInfo() {
    auto pTrack = Track::newTemporary(
            QDir(MixxxTest::getOrInitTestDir().filePath(QStringLiteral("id3-test-data"))),
            "TOAL_TPE2.mp3");
    SoundSourceProxy proxy(pTrack);
    proxy.updateTrackFromSource(
            SoundSourceProxy::UpdateTrackFromSourceMode::Once,
            SyncTrackMetadataParams{});
    auto pAudioSource = proxy.openAudioSource();
    EXPECT_NE(nullptr, pAudioSource);
    if (pAudioSource) {
        pAudioSource->close();
    }
    return pTrack;
}

// A locked track at 100 BPM.
TrackPointer newLockedTestTrack() {
    auto pTrack = newTestTrackWithStreamInfo();
    EXPECT_TRUE(pTrack->trySetBeats(mixxx::Beats::fromConstTempo(
            pTrack->getSampleRate(), mixxx::audio::kStartFramePos, mixxx::Bpm(100))));
    pTrack->setBpmLocked(true);
    return pTrack;
}

std::unique_ptr<mixxx::CueInfoImporter> hotCue1AtOneSecond() {
    return std::make_unique<mixxx::CueInfoImporter>(QList<mixxx::CueInfo>{
            mixxx::CueInfo(mixxx::CueType::HotCue,
                    1000.0,
                    std::nullopt,
                    0,
                    QString(),
                    mixxx::RgbColor::nullopt())});
}

QList<CuePointer> hotCues(const TrackPointer& pTrack) {
    QList<CuePointer> cues;
    for (const auto& pCue : pTrack->getCuePoints()) {
        if (pCue->getType() == mixxx::CueType::HotCue) {
            cues.append(pCue);
        }
    }
    return cues;
}

} // namespace

TEST_F(TrackUpdateTest, importedBeatsLeaveALockedGrid) {
    auto pTrack = newLockedTestTrack();
    pTrack->tryImportBeats(std::make_shared<TestBeatsImporter>(mixxx::Bpm(128)), false);
    EXPECT_DOUBLE_EQ(100, pTrack->getBpm());
    EXPECT_TRUE(pTrack->isBpmLocked());
}

TEST_F(TrackUpdateTest, importedBeatsCanOverrideALockedGrid) {
    auto pTrack = newLockedTestTrack();
    pTrack->tryImportBeats(std::make_shared<TestBeatsImporter>(mixxx::Bpm(128)), true, true);
    EXPECT_DOUBLE_EQ(128, pTrack->getBpm());
    // Locked as the import says, here as Serato's flag would.
    EXPECT_TRUE(pTrack->isBpmLocked());

    auto pUnlocked = newLockedTestTrack();
    pUnlocked->tryImportBeats(std::make_shared<TestBeatsImporter>(mixxx::Bpm(128)), false, true);
    EXPECT_DOUBLE_EQ(128, pUnlocked->getBpm());
    EXPECT_FALSE(pUnlocked->isBpmLocked());
}

TEST_F(TrackUpdateTest, importedCuesLeaveExistingHotCues) {
    auto pTrack = newTestTrackWithStreamInfo();
    const auto position = mixxx::audio::FramePos(100);
    pTrack->createAndAddCue(
            mixxx::CueType::HotCue, 0, position, mixxx::audio::kInvalidFramePos);
    pTrack->importCueInfos(hotCue1AtOneSecond());
    const auto cues = hotCues(pTrack);
    ASSERT_EQ(1, cues.size());
    EXPECT_EQ(position, cues.first()->getPosition());
}

TEST_F(TrackUpdateTest, importedCuesCanReplaceExistingHotCues) {
    auto pTrack = newTestTrackWithStreamInfo();
    pTrack->createAndAddCue(mixxx::CueType::HotCue,
            0,
            mixxx::audio::FramePos(100),
            mixxx::audio::kInvalidFramePos);
    pTrack->createAndAddCue(mixxx::CueType::HotCue,
            3,
            mixxx::audio::FramePos(200),
            mixxx::audio::kInvalidFramePos);
    pTrack->importCueInfos(hotCue1AtOneSecond(), true);
    const auto cues = hotCues(pTrack);
    // Only what was imported: the cue on hot cue 4 is gone too.
    ASSERT_EQ(1, cues.size());
    EXPECT_EQ(0, cues.first()->getHotCue());
    EXPECT_NEAR(pTrack->getSampleRate().value(),
            cues.first()->getPosition().value(),
            1.0);
}
