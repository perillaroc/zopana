#include "checks.h"
#include "playlistrows.h"
#include <QAbstractItemModelTester>
#include <QLocale>

void runChecks(const QDir &media)
{
    using Field = SortField;
    constexpr auto asc = SortDirection::Ascending;
    constexpr auto desc = SortDirection::Descending;
    QLocale::setDefault(QLocale::c());
    PlaylistModel model;
    QAbstractItemModelTester modelTester(&model, QAbstractItemModelTester::FailureReportingMode::Fatal);
    const auto original = model.insert({media.filePath("dir10/第10集.MKV"), media.filePath("dir2/第2集.mp4"),
        media.filePath("dir10/第2集.MP4"), media.filePath("dir2/第20集"), media.filePath("dir2/第1集.MKV"), media.filePath("dir10/第12集.m4a")});
    const auto assign = [&](int n, qint64 bytes, std::optional<qint64> modified, std::optional<qint64> created,
                            QString title, std::optional<double> duration, QSize size) {
        const auto path = model.item(original[n])->path;
        model.setMetadata(original[n], {path, bytes, modified, created}, PlaylistMetadata{
            n == 3 ? PlaylistMetadata::State::Unknown : PlaylistMetadata::State::Read, title, duration, size});
    };
    assign(0, 200, 100, 30, "第12集", 10., {20, 10});
    assign(1, 10, 3, 20, "第2集.MP4", 2., {10, 20});
    assign(2, 10, 3, {}, {}, 2., {10, 20});
    assign(3, -1, {}, {}, {}, {}, {});
    assign(4, 0, 2, 40, "第1集", 12., {5, 10});
    assign(5, 1000, -5000, 1, "第19集", {}, {});
    const QPersistentModelIndex current(model.index(1));
    model.setCurrent(original[1]);
    model.setSubtitles(original[1], {"keep.srt"});
    model.setStatus(original[1], "paused");
    const struct { Field field; const char *label, *ascending, *descending; } cases[] = {
        {Field::FileName, "natural filename", "E B C A F D", "D F A B C E"},
        {Field::Title, "title and filename fallback", "E B C A F D", "F A B C E D"},
        {Field::Extension, "extension and secondary filename", "F E A B C D", "B C A E F D"},
        {Field::Folder, "folder and secondary filename", "E B D C A F", "F A C D B E"},
        {Field::Path, "complete path", "E B D C A F", "F A C D B E"},
        {Field::FileSize, "byte values including zero", "E B C A F D", "F A B C E D"},
        {Field::ModifiedTime, "modified timestamps", "F E B C A D", "A B C E F D"},
        {Field::CreatedTime, "created timestamps", "F B A E C D", "E A B F C D"},
        {Field::Duration, "duration", "B C A E D F", "E A B C D F"},
        {Field::Resolution, "resolution area then width", "E B C A D F", "A B C E D F"},
        {Field::AddedOrder, "original insertion sequence", "A B C D E F", "F E D C B A"},
    };
    for (const auto &test : cases) {
        for (auto direction : {asc, desc}) {
            model.sortItems({Field::AddedOrder, asc});
            if (test.field == Field::AddedOrder) model.reverseItems();
            model.sortItems({test.field, direction});
            QList<quint64> expected;
            for (char letter : QByteArray(direction == asc ? test.ascending : test.descending))
                if (letter != ' ') expected.append(original[letter - 'A']);
            check(rows(model) == expected, QString("%1 %2").arg(test.label, direction == asc ? "ascending" : "descending"));
            check(current.data(PlaylistModel::IdRole).toULongLong() == original[1]
                && model.currentId() == original[1] && model.item(original[1])->subtitles == QStringList{"keep.srt"}
                && model.item(original[1])->status == "paused", "layout preserves the persistent index and item data");
        }
    }
    model.sortItems({Field::AddedOrder, asc});
    model.reverseItems();
    model.sortItems({Field::FileName, asc});
    check(model.rowOf(original[2]) < model.rowOf(original[1]), "text ties follow the pre-sort order rather than the original insertion order");
    const auto same = model.insert({media.filePath("dir2/Name10.mp4"), media.filePath("dir10/nAME10.mp4")}, 0);
    for (auto direction : {asc, desc}) {
        model.sortItems({Field::FileName, direction});
        check(model.rowOf(same[0]) < model.rowOf(same[1]), "filename letters compare without case sensitivity");
    }
    model.sortItems({Field::AddedOrder, asc});
    check(rows(model).mid(0, original.size()) == original && rows(model).last() == same.last(), "inserting near the top appends to added order");
}
