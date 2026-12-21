#pragma once
#include <QApplication>
#include <QColor>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMatrix4x4>
#include <QProcess>
#include <QSettings>
#include <QVector3D>

using Object = QJsonObject;
using Array = QJsonArray;
using Vec = QVector3D;
using Mat = QMatrix4x4;

struct Language : QObject {
    Q_OBJECT
  public:
    static Language &get();
    bool russian = false;
    void change(bool ru);
  signals:
    void changed();
};

inline QString L(const char *en, const char *ru) {
    return QString::fromUtf8(Language::get().russian ? ru : en);
}

template <class Callback> void localized(QObject *owner, Callback apply) {
    apply();
    QObject::connect(&Language::get(), &Language::changed, owner, apply);
}

Vec vectorFrom(const QJsonValue &v);
Array vectorTo(const Vec &v);
Mat frameFrom(const Array &a);
Array frameTo(const Mat &m);
QString fileName(const QString &path);
QString companion(const QString &name);
QStringList strings(const Array &list);
QString formatNumber(double value);
QByteArray message(const Object &request);
QString formatError(const QString &error);

class Engine {
    QProcess process;
    QByteArray incoming;

  public:
    Engine();
    ~Engine();
    Object call(const Object &args, int timeoutMs = 30000);
    bool ready() const;
};

void configureDesktop(QApplication &app);
void configureSurface();
