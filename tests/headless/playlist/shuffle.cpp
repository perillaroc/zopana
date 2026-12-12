#include "checks.h"
#include "playlist/playlistcontroller.h"
#include "playback/player.h"
#include <QFile>
#include <QJsonArray>

QJsonArray idList(const QList<quint64> &ids)
{
    QJsonArray result;
    for (const auto id : ids) result.append(qint64(id));
    return result;
}

void runChecks(const QDir &fixtures)
{
    QStringList media;
    for (const auto name : {"E1.mp4", "E2.mp4", "E10.mp4"}) {
        QFile file(fixtures.filePath(name));
        if (!file.open(QIODevice::WriteOnly)) throw std::runtime_error("create shuffle fixture");
        media.append(file.fileName());
    }
    Player player;
    constexpr quint32 seed = 20261114;
    PlaylistController queue(player, nullptr, seed);
    queue.setPlaybackOrder(RepeatMode::All, true);
    const auto ids = queue.addFiles(media, true);
    const QSet<quint64> all(ids.cbegin(), ids.cend());
    check(ids.size() == 3, "seeded shuffle queue populated");
    QJsonArray rounds;
    quint64 last = 0;
    for (int index = 0; index < 12; ++index) {
        QList<quint64> round;
        for (int item = 0; item < ids.size(); ++item) {
            if (index || item) queue.next();
            round.append(queue.model().currentId());
        }
        check(QSet<quint64>(round.cbegin(), round.cend()) == all && round.first() != last,
              QString("shuffle round %1 visits all IDs without an adjacent repeat").arg(index + 1));
        last = round.last();
        rounds.append(idList(round));
    }

    PlaylistController sameSeed(player, nullptr, seed);
    sameSeed.setPlaybackOrder(RepeatMode::All, true);
    sameSeed.addFiles(media, true);
    const auto secondRunMatches = [&] {
        for (const auto &round : rounds) {
            for (const auto &id : round.toArray()) {
                if (qint64(sameSeed.model().currentId()) != id.toInteger()) return false;
                sameSeed.next();
            }
        }
        return true;
    };
    check(secondRunMatches(), "same seed reproduces all 12 rounds");

    const auto selected = queue.model().currentId();
    queue.previous();
    const auto previous = queue.model().currentId();
    queue.cycleRepeatMode();
    queue.next();
    check(queue.model().currentId() == selected && previous != selected && queue.shuffleEnabled(),
          "changing repeat after a rollback preserves the forward record");

    queue.setPlaybackOrder(RepeatMode::None, true);
    auto edited = queue.addFiles(media, true);
    queue.next();
    const auto second = queue.model().currentId();
    const auto pending = second == edited[1] ? edited[2] : edited[1];
    queue.previous();
    queue.play(edited.first());
    queue.next();
    check(queue.model().currentId() == pending, "explicit selection of the current ID truncates the forward branch");
    check(!queue.canNext(), "exhausted no-repeat round offers no next item");

    edited = queue.addFiles(media, true);
    queue.next();
    const auto current = queue.model().currentId();
    const auto removed = current == edited[1] ? edited[2] : edited[1];
    queue.remove({edited.first(), removed});
    check(!queue.canPrevious() && !queue.canNext() && queue.model().currentId() == current,
          "removing played and pending IDs prunes both navigation directions");
    const auto added = queue.addFiles({media.first(), queue.model().item(current)->path}, false, 0);
    check(added.size() == 1 && !edited.contains(added.first()) && queue.canNext(),
          "re-adding a path joins the current round under a fresh ID");
    check(queue.model().moveRows({}, 0, 1, {}, 2) && queue.model().currentId() == current,
          "row reorder preserves the currently playing ID");
    queue.next();
    check(queue.model().currentId() == added.first() && !queue.canNext(), "reordered round still draws the one pending ID");
    queue.remove({added.first()});
    check(queue.model().currentId() == 0 && !queue.canNext(), "removing the current item leaves the consumed round exhausted");
    queue.setPlaybackOrder(RepeatMode::None, false);
    queue.setPlaybackOrder(RepeatMode::None, true);
    check(queue.canNext() && !queue.canPrevious(), "shuffle transition resets the round and history");

    queue.setPlaybackOrder(RepeatMode::All, true);
    queue.addFiles(media, true);
    for (int index = 0; index < PlaylistController::shuffleHistoryLimit + 42; ++index) queue.next();
    int backCount = 0;
    while (queue.canPrevious() && backCount <= PlaylistController::shuffleHistoryLimit) {
        queue.previous();
        ++backCount;
    }
    check(backCount == PlaylistController::shuffleHistoryLimit - 1 && !queue.canPrevious(), "long-running history retains only the last 1024 selections");
}
