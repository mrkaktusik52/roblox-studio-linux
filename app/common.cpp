#include "common.hpp"
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QLibraryInfo>
#include <QLocale>
#include <QPalette>
#include <QSurfaceFormat>
#include <QTranslator>
#include <QtMath>

Language &Language::get() {
    static Language instance;
    return instance;
}

void Language::change(bool ru) {
    russian = ru;
    QSettings().setValue("language", ru ? "ru" : "en");
    emit changed();
}

Vec vectorFrom(const QJsonValue &v) {
    const auto a = v.toArray();
    return {float(a.at(0).toDouble()), float(a.at(1).toDouble()), float(a.at(2).toDouble())};
}
Array vectorTo(const Vec &v) {
    return {v.x(), v.y(), v.z()};
}

Mat frameFrom(const Array &a) {
    Mat m;
    if (a.size() != 12)
        return m;
    for (int r = 0; r < 3; r++) {
        m(r, 3) = float(a[r].toDouble());
        for (int c = 0; c < 3; c++)
            m(r, c) = float(a[3 + r * 3 + c].toDouble());
    }
    return m;
}
Array frameTo(const Mat &m) {
    Array a = vectorTo(m.column(3).toVector3D());
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            a.append(m(r, c));
    return a;
}
QStringList strings(const Array &a) {
    QStringList out;
    for (auto x : a)
        out << x.toString();
    return out;
}
QString fileName(const QString &path) {
    return path.isEmpty() ? L("Untitled", "Без названия") : QFileInfo(path).fileName();
}
QString companion(const QString &name) {
    return QDir(QCoreApplication::applicationDirPath()).filePath(name);
}
QString formatNumber(double v) {
    return QString::number(std::abs(v) < 0.000005 ? 0 : v, 'g', 6);
}
QByteArray message(const Object &o) {
    return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
}

QString formatError(const QString &error) {
    if (!Language::get().russian)
        return error;
    static const QHash<QString, QString> known = {
        {"select an instance", "Выберите объект"},
        {"cannot move, clone or delete a protected instance",
         "Этот объект защищён от перемещения, копирования и удаления"},
        {"circular parenting is forbidden", "Объект не может быть своим потомком"},
        {"save the project to a file first", "Сначала сохраните проект в файл"},
        {"document changed. Refresh the scene before editing",
         "Документ изменился. Обновите сцену перед правкой"},
        {"destination already exists", "Файл уже существует"},
        {"file changed outside the editor. Save a copy or reopen",
         "Файл изменился на диске. Сохраните копию или откройте его заново"},
        {"source changed. Read the script again", "Исходный код изменился. Откройте скрипт заново"},
        {"no more history", "Нет доступных действий"},
        {"expected a .rbxl, .rbxlx, .rbxm or .rbxmx file", "Выберите файл .rbxl, .rbxlx, .rbxm или .rbxmx"},
    };
    return known.value(error, error);
}

Engine::Engine() {
    auto env = QProcessEnvironment::systemEnvironment();
    env.remove("ROBLOX_API_KEY");
    process.setProcessEnvironment(env);
    process.setProgram(companion("rsl-engine"));
    process.setArguments({"serve"});
    process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    process.start();
    process.waitForStarted(5000);
}
Engine::~Engine() {
    process.closeWriteChannel();
    if (ready() && !process.waitForFinished(600)) {
        process.kill();
        process.waitForFinished(1000);
    }
}
bool Engine::ready() const {
    return process.state() == QProcess::Running;
}
Object Engine::call(const Object &args, int timeoutMs) {
    if (!ready())
        return {{"error", L("Document engine is not running. Reopen Studio.",
                            "Процесс редактора остановлен. Откройте Studio заново.")}};
    const auto bytes = message(args);
    if (process.write(bytes) != bytes.size())
        return {{"error", process.errorString()}};
    QElapsedTimer clock;
    clock.start();
    for (;;) {
        incoming.append(process.readAllStandardOutput());
        const auto newline = incoming.indexOf('\n');
        if (newline >= 0) {
            auto doc = QJsonDocument::fromJson(incoming.left(newline));
            incoming.remove(0, newline + 1);
            if (doc.isObject())
                return doc.object();
            return {{"error", "Invalid document engine response"}};
        }
        auto left = timeoutMs - clock.elapsed();
        if (left <= 0 || !process.waitForReadyRead(int(left))) {
            process.kill();
            process.waitForFinished(1000);
            return {
                {"error", L("Document engine stopped responding.", "Процесс редактора перестал отвечать.")}};
        }
    }
}

void configureSurface() {
    QSurfaceFormat f;
    f.setVersion(3, 3);
    f.setProfile(QSurfaceFormat::CoreProfile);
    f.setDepthBufferSize(24);
    f.setStencilBufferSize(8);
    f.setSamples(4);
    QSurfaceFormat::setDefaultFormat(f);
}
void configureDesktop(QApplication &app) {
    app.setApplicationVersion(RSL_VERSION);
    app.setApplicationDisplayName("Studio for Linux");
    app.setStyle("Fusion");
    auto font = app.font();
    font.setPixelSize(13);
    app.setFont(font);
    QPalette p;
    p.setColor(QPalette::Window, QColor("#23262c"));
    p.setColor(QPalette::WindowText, QColor("#e4e8f0"));
    p.setColor(QPalette::Base, QColor("#1b1e23"));
    p.setColor(QPalette::AlternateBase, QColor("#252930"));
    p.setColor(QPalette::ToolTipBase, QColor("#17191e"));
    p.setColor(QPalette::ToolTipText, QColor("#f8f9ff"));
    p.setColor(QPalette::Text, QColor("#e4e8f0"));
    p.setColor(QPalette::PlaceholderText, QColor("#99a3b3"));
    p.setColor(QPalette::Button, QColor("#31353e"));
    p.setColor(QPalette::ButtonText, QColor("#edf0f7"));
    p.setColor(QPalette::Highlight, QColor("#24599b"));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, QColor("#80b6ff"));
    for (auto role : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, QColor("#737d8d"));
    app.setPalette(p);
    Language::get().russian =
        QSettings()
            .value("language", QLocale::system().language() == QLocale::Russian ? "ru" : "en")
            .toString() == "ru";
    auto translator = new QTranslator(&app);
    if (translator->load("qtbase_ru", QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
        localized(&app, [translator] {
            if (Language::get().russian)
                QCoreApplication::installTranslator(translator);
            else
                QCoreApplication::removeTranslator(translator);
        });
    }
    QFile css(":/style.qss");
    if (css.open(QIODevice::ReadOnly))
        app.setStyleSheet(QString::fromUtf8(css.readAll()));
}
