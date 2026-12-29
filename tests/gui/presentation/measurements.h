#pragma once

#include <QElapsedTimer>
#include <QFile>
#include <QJsonObject>
#include <memory>

class GpuMemory;

// Stream observations instead of accumulating the study's own frame data.
class Measurements
{
public:
    explicit Measurements(const QString &path);
    ~Measurements();
    qint64 elapsedUs() const { return clock_.nsecsElapsed() / 1000; }
    bool write(QJsonObject row);
    bool sample(int round);
    bool settle(int round);

private:
    QFile file_;
    std::unique_ptr<GpuMemory> gpu_;
    QElapsedTimer clock_;
};
