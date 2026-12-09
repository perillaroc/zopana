#pragma once
#include <QObject>
#include <QStringList>
#include <atomic>
#include <memory>

class FolderScanner final : public QObject
{
    Q_OBJECT
public:
    explicit FolderScanner(QObject *parent = nullptr) : QObject(parent) {}
    ~FolderScanner() override { if (active_) active_->store(true); }
    void start(const QString &directory);
    void startDrop(const QStringList &paths);
    void startRelated(const QString &videoPath, bool allVideos);
    void cancel();
    bool busy() const { return bool(active_); }
signals:
    void busyChanged(bool busy);
    void completed(const QStringList &paths, int ignored);
    void canceled();
private:
    enum class Scope { Media, SimilarVideos, AllVideos, DroppedVideos };
    void scan(const QStringList &paths, Scope scope, const QString &videoPath = {});
    std::shared_ptr<std::atomic_bool> active_;
};
