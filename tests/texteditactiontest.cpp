/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "catch.hpp"
#include "test_utils.hpp"
// test specific headers
#include "core.h"
#include "doc/docundostack.hpp"
#include "doc/kdenlivedoc.h"
#include "timeline2/model/texteditsession.hpp"

#include <KActionCategory>
#include <KActionCollection>
#include <KLocalizedString>
#include <QAction>

TEST_CASE("Edit by Text is a configurable action with no default shortcut", "[textedit]")
{
    QObject owner;
    KActionCollection collection(&owner);
    KActionCategory category(i18n("Current Selection"), &collection);
    QAction *action = TextEditSession::createAction(&collection, &category);
    REQUIRE(action);
    REQUIRE(collection.action(QStringLiteral("edit_by_text")) == action);
    REQUIRE(action->text() == i18n("Edit by Text…"));
    REQUIRE(action->shortcut().isEmpty());
    REQUIRE(collection.defaultShortcuts(action).isEmpty());
    REQUIRE(collection.isShortcutsConfigurable(action));
    REQUIRE_FALSE(action->isEnabled());
}

TEST_CASE("TE-1 TE-2 TE-4 TE-5 which selection can be edited by text", "[textedit]")
{
    auto binModel = pCore->projectItemModel();
    binModel->clean();
    auto undoStack = std::make_shared<DocUndoStack>(nullptr);
    std::unique_ptr<KdenliveDoc> document(new KdenliveDoc(undoStack, {2, 2}));
    pCore->projectManager()->testSetDocument(document.get());
    QDateTime documentDate = QDateTime::currentDateTime();
    KdenliveTests::updateTimeline(false, QString(), QString(), documentDate, 0);
    auto timeline = document->getTimeline(document->uuid());
    pCore->projectManager()->testSetActiveTimeline(timeline);
    const int tidVideo = timeline->getTrackIndexFromPosition(2);
    const QString avId = KdenliveTests::createProducerWithSound(pCore->getProjectProfile(), binModel, 100);
    const QString colorId = KdenliveTests::createProducer(pCore->getProjectProfile(), "red", binModel, 50);
    QMap<int, QString> audioInfo;
    audioInfo.insert(1, QStringLiteral("stream1"));
    KdenliveTests::setAudioTargets(timeline, audioInfo);

    int video = -1;
    REQUIRE(timeline->requestClipInsertion(avId, tidVideo, 0, video));
    const int audio = timeline->getClipSplitPartner(video);
    REQUIRE(audio > -1);
    int other = -1;
    REQUIRE(timeline->requestClipInsertion(avId, tidVideo, 200, other));
    int color = -1;
    REQUIRE(timeline->requestClipInsertion(colorId, tidVideo, 400, color));

    // TE-1 TE-2 one clip with audio, or its video part
    REQUIRE(TextEditSession::loadableClip(timeline, {audio}) == audio);
    REQUIRE(TextEditSession::loadableClip(timeline, {video}) == audio);
    // TE-5 a grouped A/V pair counts as one clip
    REQUIRE(TextEditSession::loadableClip(timeline, {video, audio}) == audio);
    // TE-5 two unrelated clips
    REQUIRE(TextEditSession::loadableClip(timeline, {video, other}) == -1);
    // TE-4 a video-only clip with no audio partner
    REQUIRE(TextEditSession::loadableClip(timeline, {color}) == -1);
    REQUIRE(TextEditSession::loadableClip(timeline, {}) == -1);

    timeline.reset();
    pCore->projectManager()->closeCurrentDocument(false, false);
}
