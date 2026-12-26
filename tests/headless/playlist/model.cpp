#include "checks.h"
#include "playlist/playlistmodel.h"
#include <QAbstractItemModelTester>
#include <QMimeData>

static void expect(const QString &name, bool passed)
{
    check(passed, name);
}

void runChecks(const QDir &dir)
{
    const QString fixtures = dir.absolutePath();
    PlaylistModel model; QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::Fatal);
    const auto ids = model.insert({fixtures + "/E1.mp4", fixtures + "/E2.mp4", fixtures + "/E10.mp4", fixtures + "/E1.mp4"});
    expect("canonical paths deduplicate while preserving input order", ids.size() == 3 && model.rowCount() == 3 && model.item(ids[1])->path.endsWith("E2.mp4"));
    model.setCurrent(ids[1]); QPersistentModelIndex selected(model.index(1));
    model.setPlaybackVideoSize(ids[1], {540, 960});
    model.setPlaybackVideoSize(ids[1], {});
    model.moveRows({}, 1, 1, {}, 3);
    expect("row movement preserves stable current and persistent selection", selected.row() == 2 && model.currentId() == ids[1] && selected.data(PlaylistModel::IdRole).toULongLong() == ids[1]);
    expect("current role follows the item after a move", selected.data(PlaylistModel::CurrentRole).toBool()
        && !model.index(1).data(PlaylistModel::CurrentRole).toBool());
    auto *mime = model.mimeData({model.index(2)});
    QMimeData transport; transport.setData("application/x-zopana-item", mime->data("application/x-zopana-item"));
    expect("single drag survives native MIME transport", model.dropMimeData(&transport, Qt::MoveAction, 0, 0, {}) && model.idAt(0) == ids[1]); delete mime;
    PlaylistModel other; expect("foreign playlist drag token is rejected", !other.dropMimeData(&transport, Qt::MoveAction, 0, 0, {}));
    model.moveSelected({ids[1], ids[0]}, 1);
    expect("selected adjacent group moves down intact", model.idAt(1) == ids[1] && model.idAt(2) == ids[0]);
    model.moveSelected({ids[1], ids[0]}, -1);
    expect("selected group moves up intact", model.idAt(0) == ids[1] && model.idAt(1) == ids[0]);
    expect("playback dimensions follow the entry independently of sort metadata",
           model.item(ids[1])->playbackVideoSize == QSize(540, 960) && model.item(ids[0])->playbackVideoSize.isEmpty()
           && model.item(ids[1])->metadata.state == PlaylistMetadata::State::Unrequested);
    model.setMetadata(ids[1], {model.item(ids[1])->path, 100, 1, {}});
    model.setPlaybackVideoSize(ids[1], {960, 540});
    model.setMetadata(ids[1], {model.item(ids[1])->path, 200, 2, {}});
    expect("a newly detected file version has no old playback dimensions", model.item(ids[1])->playbackVideoSize.isEmpty());
    model.remove({ids[1]}); expect("remove current clears identity without renumbering items", model.currentId() == 0 && model.item(ids[0]));
    const auto maximum = ids.last(); model.clear(); const auto next = model.insert({fixtures + "/E1.mp4"});
    expect("item IDs are not reused after clearing", next.first() > maximum);
    expect("duration is not fabricated", !model.data(model.index(0), Qt::DisplayRole).toString().contains("00:"));
}
