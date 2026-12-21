#include "session.hpp"
#include <QDir>
#include <QFileInfo>
#include <QLocalSocket>
#include <QPointer>
#include <QStandardPaths>

McpBridge::McpBridge(QObject *parent) : QObject(parent) {
    server.setSocketOptions(QLocalServer::UserAccessOption);
    server.setMaxPendingConnections(8);
    connect(&server, &QLocalServer::newConnection, this, &McpBridge::accept);
}
McpBridge::~McpBridge() {
    server.close();
}
QString McpBridge::socketPath() const {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation))
        .filePath("roblox-studio-linux.sock");
}
QString McpBridge::configure(int mode) {
    if (mode == access)
        return {};
    if (!mode) {
        server.close();
        for (auto socket : findChildren<QLocalSocket *>())
            socket->abort();
        lock.reset();
    } else if (!server.isListening()) {
        auto path = socketPath();
        auto guard = std::make_unique<QLockFile>(path + ".lock");
        guard->setStaleLockTime(0);
        if (!guard->tryLock())
            return L("Another editor owns the MCP socket.", "Другое окно редактора уже использует MCP.");
        if (QFileInfo::exists(path)) {
            QLocalSocket check;
            check.connectToServer(path);
            if (check.waitForConnected(100) || !QFileInfo(path).isOther() || QFileInfo(path).isSymLink())
                return L("The MCP socket path is in use.", "Путь сокета MCP уже занят.");
            QLocalServer::removeServer(path);
        }
        if (!server.listen(path))
            return server.errorString();
        lock = std::move(guard);
    }
    access = mode;
    emit modeChanged(mode);
    return {};
}
void McpBridge::accept() {
    while (server.hasPendingConnections()) {
        auto socket = server.nextPendingConnection();
        socket->setParent(this);
        constexpr qint64 limit = 12 * 1024 * 1024;
        socket->setReadBufferSize(limit + 1);
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        QTimer::singleShot(30000, socket, [socket] {
            socket->abort();
            socket->deleteLater();
        });
        auto process = [this, socket] {
            if (!access || socket->bytesAvailable() > limit) {
                socket->abort();
                return;
            }
            if (!socket->canReadLine() || socket->property("done").toBool())
                return;
            socket->setProperty("done", true);
            auto request = QJsonDocument::fromJson(socket->readLine(limit + 1));
            auto result = request.isObject() && handler ? handler(request.object(), access == 1)
                                                        : Object{{"error", "Invalid call"}};
            auto payload = message(result);
            if (payload.size() > limit)
                payload = message({{"error", "Response exceeds 12 MiB. Narrow your request."}});
            socket->write(payload);
            socket->disconnectFromServer();
        };
        connect(socket, &QLocalSocket::readyRead, socket, process);
        process();
    }
}

PlayWorker::PlayWorker(QObject *parent) : QObject(parent) {
    loop.setInterval(16);
    loop.setTimerType(Qt::PreciseTimer);
    timeout.setInterval(6000);
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, this,
            [this] { failed(L("Playtest stopped responding.", "Тест перестал отвечать.")); });
    connect(&process, &QProcess::readyReadStandardOutput, this, &PlayWorker::receive);
    connect(&process, &QProcess::finished, this, [this] {
        if (running)
            failed(QString::fromUtf8(process.readAllStandardError()).left(4096));
    });
    connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (running && e == QProcess::FailedToStart)
            failed(process.errorString());
    });
    connect(&loop, &QTimer::timeout, this, [this] {
        if (!running || paused || pending)
            return;
        remainder += clock.restart() * 0.06;
        int steps = qMin(6, int(remainder));
        if (steps > 0) {
            remainder = qMin(1., remainder - steps);
            send(steps);
        }
    });
}
PlayWorker::~PlayWorker() {
    disconnect(this, nullptr, nullptr, nullptr);
    stop();
}
void PlayWorker::start(Engine &engine, bool withPlayer) {
    if (running)
        return;
    folder = std::make_unique<QTemporaryDir>();
    if (!folder->isValid()) {
        emit error(folder->errorString());
        return;
    }
    auto path = folder->filePath("session.rbxl");
    auto result = engine.call({{"op", "copy_file"}, {"path", path}});
    if (result.contains("error")) {
        folder.reset();
        emit error(result["error"].toString());
        return;
    }
    QStringList args = {"simulate", path};
    if (withPlayer)
        args << "--play";
    QProcessEnvironment env;
    env.insert("LANG", "C.UTF-8");
    process.setProcessEnvironment(env);
    process.setWorkingDirectory(folder->path());
    process.start(companion("rsl-engine"), args);
    if (!process.waitForStarted(3000)) {
        emit error(process.errorString());
        folder.reset();
        return;
    }
    running = true;
    paused = false;
    pending = false;
    remainder = 0;
    incoming.clear();
    clock.start();
    loop.start();
    emit stateChanged();
    send(0);
}
void PlayWorker::send(int frames) {
    if (pending || !running)
        return;
    Object args = input ? input() : Object{};
    args["steps"] = frames;
    pending = true;
    timeout.start();
    if (process.write(message(args)) < 0)
        failed(process.errorString());
}
void PlayWorker::receive() {
    if (!running)
        return;
    incoming += process.readAllStandardOutput();
    if (incoming.size() > 128 * 1024 * 1024) {
        failed("Preview data limit exceeded");
        return;
    }
    auto end = incoming.indexOf('\n');
    if (end < 0)
        return;
    auto doc = QJsonDocument::fromJson(incoming.left(end));
    incoming.remove(0, end + 1);
    pending = false;
    timeout.stop();
    if (!doc.isObject()) {
        failed("Invalid preview response");
        return;
    }
    auto frame = doc.object();
    if (frame.contains("error")) {
        failed(frame["error"].toString());
        return;
    }
    emit frameReady(frame);
}
void PlayWorker::failed(QString reason) {
    stop();
    emit error(reason.isEmpty() ? L("Playtest process exited.", "Процесс тестирования завершился.") : reason);
}
void PlayWorker::pause() {
    if (!running)
        return;
    paused = !paused;
    clock.restart();
    remainder = 0;
    emit stateChanged();
}
void PlayWorker::step() {
    if (paused)
        send(1);
}
void PlayWorker::stop() {
    if (!running)
        return;
    running = false;
    paused = false;
    pending = false;
    loop.stop();
    timeout.stop();
    process.closeWriteChannel();
    if (process.state() != QProcess::NotRunning && !process.waitForFinished(180)) {
        process.kill();
        process.waitForFinished(1000);
    }
    incoming.clear();
    folder.reset();
    emit stateChanged();
}
