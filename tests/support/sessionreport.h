#pragma once

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>
#include <cstdio>
#include <functional>
#include <stdexcept>

inline bool until(const std::function<bool()> &condition,int timeout=8000) { QElapsedTimer timer; timer.start(); while(!condition() && timer.elapsed()<timeout) QTest::qWait(10); return condition(); }
struct Report {
    QString output; QJsonArray checks; double dpr=1;
    explicit Report(QString destination):output(QDir::fromNativeSeparators(QFileInfo(destination).absoluteFilePath())) { QDir().mkpath(output); }
    void check(QString name,bool passed,QJsonObject details={}) { details["name"]=name; details["passed"]=passed; checks.append(details); std::printf("%s %s\n",passed?"PASS":"FAIL",name.toUtf8().constData()); std::fflush(stdout); }
    void require(QString name,bool passed) { check(name,passed); if(!passed) throw std::runtime_error(name.toStdString()); }
    bool save() { bool passed=true; for(const auto &c:checks) passed&=c.toObject()["passed"].toBool(); QFile file(output+"/results.json"); if(!file.open(QIODevice::WriteOnly)) return false; file.write(QJsonDocument(QJsonObject{{"passed",passed},{"devicePixelRatio",dpr},{"checks",checks}}).toJson()); return passed; }
};
inline void write(const QString &path,const QByteArray &bytes) { QDir().mkpath(QFileInfo(path).absolutePath()); QFile f(path); if(!f.open(QIODevice::WriteOnly) || f.write(bytes)!=bytes.size()) throw std::runtime_error("fixture write failed"); }
