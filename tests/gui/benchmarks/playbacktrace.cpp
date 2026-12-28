#include "tracewindow.h"
#include "playlist/metadataprobe.h"

#include <QApplication>
#include <clocale>
#include <cstdio>

void measureSwitches(PlaybackTrace &trace, const QDir &out, const QStringList &media, const QJsonObject &plan);
void measureDecoder(PlaybackTrace &trace, const QDir &out, const QStringList &media, const QJsonObject &plan);
void measureWorkers(PlaybackTrace &trace, const QJsonObject &plan);
void measureLayer(PlaybackTrace &trace, const QStringList &media, const QJsonObject &plan);

namespace {
void identity(PlaybackTrace &trace, const QDir &out, const QStringList &media)
{
    trace.check(media.size() == 2, "identity requires A and B");
    Player player;
    trace.check(player.initialize(), "cannot initialize libmpv");
    TraceWindow trial(trace, player, out, media);
    trial.pauseOnLoad();
    for (int i = 0; i < 3; ++i) {
        const int index = i == 2;
        trial.load(index, i == 2);
        trial.waitPaused();
        if (!i) trace.write("environment", FramingMetrics::environment(player, trial.video));
        trial.checkMarker(index + 1, 0);
        player.seekFrom(4.0, player.position());
        trace.check(QTest::qWaitFor([&] {
            return !player.seekInProgress() && qAbs(player.position() - 4.0) < .00001;
        }, 8000), "marker seek failed");
        trial.waitPaused();
        trial.checkMarker(index + 1, 100);
    }
}
}

int main(int argc, char **argv)
{
    if (argc == 2 && QByteArrayView(argv[1]) == MetadataProbe::workerArgument) return MetadataProbe::runWorker();
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    SettingsStore::setApplicationIdentity();
    UiTranslations translations(UiLanguage::SimplifiedChinese);
    std::setlocale(LC_NUMERIC, "C");
    if (argc != 2) return 2;
    try {
        const QDir out(app.arguments().at(1));
        QFile file(out.filePath("plan.json"));
        FramingMetrics::require(file.open(QIODevice::ReadOnly), "missing plan");
        const auto plan = QJsonDocument::fromJson(file.readAll()).object();
        const auto scenario = plan["scenario"].toString();
        QStringList media;
        for (const auto &item : plan["media"].toArray()) media << QDir::fromNativeSeparators(item.toString());
        PlaybackTrace trace(out.filePath("events.jsonl"), plan);
        if (scenario == "identity") identity(trace, out, media);
        else if (scenario == "switch") measureSwitches(trace, out, media, plan);
        else if (scenario == "decoder") measureDecoder(trace, out, media, plan);
        else if (scenario == "workers") measureWorkers(trace, plan);
        else if (scenario == "layer") measureLayer(trace, media, plan);
        else throw std::runtime_error("unknown trace scenario");
        trace.complete();
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "Trace failed: %s\n", error.what());
        return 1;
    }
}
