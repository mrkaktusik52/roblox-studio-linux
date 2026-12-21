#pragma once
#include "common.hpp"
#include <QLocalServer>
#include <QLockFile>
#include <QTemporaryDir>
#include <QTimer>
#include <memory>

// Both editor and assistant validate capabilities. Only the user's runtime
// directory is used for discovery. No listening TCP port is involved.
class McpBridge : public QObject {
    Q_OBJECT
    QLocalServer server;
    std::unique_ptr<QLockFile> lock;
    int access = 0;
    void accept();

  public:
    explicit McpBridge(QObject *parent = nullptr);
    ~McpBridge() override;
    int mode() const { return access; }
    QString socketPath() const;
    QString configure(int mode);
    std::function<Object(const Object &, bool)> handler;
  signals:
    void modeChanged(int mode);
};

class PlayWorker : public QObject {
    Q_OBJECT
    QProcess process;
    std::unique_ptr<QTemporaryDir> folder;
    QTimer loop, timeout;
    QElapsedTimer clock;
    QByteArray incoming;
    bool running = false, paused = false, pending = false;
    double remainder = 0;
    void send(int frames);
    void receive();
    void failed(QString error);

  public:
    explicit PlayWorker(QObject *parent = nullptr);
    ~PlayWorker() override;
    std::function<Object()> input;
    void start(Engine &engine, bool withPlayer);
    void pause();
    void stop();
    void step();
    bool active() const { return running; }
    bool isPaused() const { return paused; }
  signals:
    void frameReady(const Object &frame);
    void error(const QString &message);
    void stateChanged();
};
