#include "checks.h"
#include "playlist/folderscanner.h"
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>

void runChecks(const QDir &)
{
    struct ScanCase {
        QString description, selected;
        QStringList expectedNeighbors, unrelated;
    };
    const QList<ScanCase> cases{
        {"season and episode markers keep shows and seasons separate", "Alpha S01E03.mp4",
            {"Alpha S01E02.mkv", "Alpha S01E10.mp4"}, {"Alpha S02E02.mkv", "Beta S01E02.mp4"}},
        {"EP markers match the same series", "Lesson EP03.mp4",
            {"Lesson EP02.mp4", "Lesson EP10.mp4"}, {"Bonus EP02.mp4"}},
        {"Chinese episode markers match the same title", "漫游 第03集.mp4",
            {"漫游 第02集.mp4", "漫游 第10集.mp4"}, {"远足 第02集.mp4"}},
        {"trailing episode numbers sort numerically", "Lesson 3.mp4",
            {"Lesson 2.mp4", "Lesson 10.mp4"}, {"Bonus 2.mp4"}},
        {"plain episode numbers continue past 199 while retaining the season and year", "Archive 2024 S01 Part 0200 1080p.mp4",
            {"Archive 2024 S01 Part 199 1080p.mp4", "Archive 2024 S01 Part 201 1080p.mp4"},
            {"Archive 2024 S02 Part 201 1080p.mp4", "Archive 2025 S01 Part 201 1080p.mp4"}},
        {"camera timestamps and codec tags alone do not identify episodes", "Camera 20261201_123456 x265.mp4", {},
            {"Camera 20261201_123457 x265.mp4", "Camera 20261201_123456 x264.mp4"}},
        {"years alone do not identify episodes", "Concert 2024.mp4", {}, {"Concert 2023.mp4", "Concert 2025.mp4"}},
        {"resolutions alone do not identify episodes", "Concert 1080p.mp4", {}, {"Concert 720p.mp4", "Concert 2160p.mp4"}}
    };
    for (const auto &example : cases) {
        QTemporaryDir folder;
        check(folder.isValid(), "prepare filename matching directory");
        auto names = example.unrelated + example.expectedNeighbors;
        names.append(example.selected);
        for (const auto &name : names) {
            QFile file(folder.filePath(name));
            check(file.open(QIODevice::WriteOnly), "create filename fixture");
        }
        FolderScanner scanner;
        QSignalSpy completed(&scanner, &FolderScanner::completed);
        scanner.startRelated(folder.filePath(example.selected), false);
        check((!completed.isEmpty() || completed.wait(6000)) && completed.count() == 1, "filename matching returns one result");
        QStringList neighbors;
        for (const auto &path : completed.first().first().toStringList()) {
            neighbors.append(QFileInfo(path).fileName());
        }
        const auto anchors = neighbors.removeAll(example.selected);
        check(anchors == 1 && neighbors == example.expectedNeighbors, example.description + " (" + neighbors.join(", ") + ")");
    }
}
