#include "controls.hpp"
#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QSvgRenderer>

namespace {
const QHash<QString, QString> paths = {
    {"new", "M5 3h9l5 5v13H5z M14 3v6h5 M9 15h6 M12 12v6"},
    {"open", "M2.5 18V5h7l2 2H20v4 M3 20l2-9h17l-2.5 9z"},
    {"folder", "M2.5 6q0-1.5 1.5-1.5h5l2 2H20q1.5 0 1.5 1.5v10q0 1.5-1.5 1.5H4q-1.5 0-1.5-1.5z M3 10h18"},
    {"save", "M4 3h13l4 4v14H3V4z M8 3v6h8V3 M7 21v-8h10v8"},
    {"cloud", "M7 18H5a4 4 0 0 1 0-8A7 7 0 0 1 18 9a4.5 4.5 0 0 1 .5 9H17 M12 21V11 M8 15l4-4 4 4"},
    {"download", "M12 3v12 M7 10l5 5 5-5 M4 15v5h16v-5"},
    {"undo", "M9 5l-6 6 6 6 M4 11h10q7 0 7 8"},
    {"redo", "M15 5l6 6-6 6 M20 11H10q-7 0-7 8"},
    {"select", "M4 3l16.5 9-7.5 1.2L9.5 21z M13 13l6 7"},
    {"move", "M2 12h20 M12 2v20 M5.4 8.6L2 12l3.4 3.4 M18.6 8.6L22 12l-3.4 3.4 M8.6 5.4L12 2l3.4 3.4 M8.6 "
             "18.6L12 22l3.4-3.4"},
    {"scale", "M3 11h10v10H3z M9 15L21 3 M14 3h7v7 M3 7V3h4 M21 15v6h-4"},
    {"rotate", "M6 4v6H1 M3 10a9 9 0 1 1 2 8 M10 12a2 2 0 1 0 4 0a2 2 0 1 0-4 0"},
    {"part", "M12 2l9 5v10l-9 5-9-5V7z M3 7l9 5 9-5 M12 12v10"},
    {"sphere", "M2 12a10 10 0 1 0 20 0a10 10 0 1 0-20 0 M3 12c0 5 18 5 18 0 M12 2c-7 0-7 20 0 20"},
    {"cylinder", "M4 6a8 3.5 0 1 0 16 0a8 3.5 0 1 0-16 0 M4 6v12a8 3.5 0 0 0 16 0V6"},
    {"wedge", "M3 18V6l7-3 11 11v4l-7 3z M3 6l11 11 7-3 M14 17v4"},
    {"anchor",
     "M9 5a3 3 0 1 0 6 0a3 3 0 1 0-6 0 M12 8v13 M7 11h10 M2 14q2 7 10 7t10-7 M2 18v-4h4 M22 18v-4h-4"},
    {"lock", "M5 10h14v11H5z M8 10V7a4 4 0 1 1 8 0v3 M12 14v3"},
    {"material", "M2 7l10-5 10 5-10 5z M2 12l10 5 10-5 M2 17l10 5 10-5"},
    {"color", "M2 14l10-10 9 9-8 8H9z M5 14h14 M7 2l7 7 M19 19l1-2 2 3a1.5 1.5 0 1 1-3 0z"},
    {"group", "M3 3h8v8H3z M13 13h8v8h-8z M15 4h5v5 M4 15v5h5"},
    {"ungroup", "M3 3h7v7H3z M14 14h7v7h-7z M15 9l6-6 M16 3h5v5 M9 15l-6 6 M3 16v5h5"},
    {"duplicate", "M8 8h13v13H8z M5 16H3V3h13v2 M12 14.5h5 M14.5 12v5"},
    {"copy", "M8 8h13v13H8z M5 16H3V3h13v2"},
    {"paste", "M8 5H5v16h14V5h-3 M8 3h8v5H8z M9 12h6 M9 16h4"},
    {"delete", "M3 6h18 M9 6V3h6v3 M6 6l1 15h10l1-15 M10 10v7 M14 10v7"},
    {"grid", "M4 4h16v16H4z M9 4v16 M15 4v16 M4 9h16 M4 15h16"},
    {"focus", "M3 9V3h6 M15 3h6v6 M21 15v6h-6 M9 21H3v-6 M8 12a4 4 0 1 0 8 0a4 4 0 1 0-8 0"},
    {"play", "M6 3.8l14 8.2-14 8.2z"},
    {"run", "M3 4l9 8-9 8 M12 4l9 8-9 8"},
    {"pause", "M7 5h3v14H7z M15 5h3v14h-3z"},
    {"stop", "M5 5h14v14H5z"},
    {"step", "M4 5l11 7-11 7z M19 5v14"},
    {"plus", "M5 12h14 M12 5v14"},
    {"close", "M6 6l12 12 M18 6L6 18"},
    {"float", "M8 5V3h13v13h-2 M3 8h13v13H3z"},
    {"search", "M3 10a7 7 0 1 0 14 0a7 7 0 1 0-14 0 M15 15l6 6"},
    {"next", "M6 9l6 6 6-6"},
    {"previous", "M6 15l6-6 6 6"},
    {"script", "M5 3h10l5 5v13H5z M14 3v6h6 M11 12l-3 3 3 3 M14 12l3 3-3 3"},
    {"code", "M7 7l-5 5 5 5 M17 7l5 5-5 5 M14 4l-4 16"},
    {"explorer", "M4 3h5v5H4z M14 10h6v4h-6z M14 17h6v4h-6z M6 8v11h8 M6 12h8"},
    {"properties",
     "M3 6h4 M11 6h10 M3 12h11 M18 12h3 M3 18h6 M13 18h8 M7 4h4v4H7z M14 10h4v4h-4z M9 16h4v4H9z"},
    {"output", "M3 4h18v16H3z M7 9l3 3-3 3 M13 15h4"},
    {"ui", "M2 4h20v16H2z M2 9h20 M8 9v11 M5 6.5h.2"},
    {"text", "M4 7V4h16v3 M12 4v16 M8 20h8"},
    {"image", "M3 4h18v16H3z M4 17l5-5 4 4 3-3 5 5 M13 9a2 2 0 1 0 4 0a2 2 0 1 0-4 0"},
    {"world", "M2 12a10 10 0 1 0 20 0a10 10 0 1 0-20 0 M12 2c-7 4-7 16 0 20 7-4 7-16 0-20 M3 9h18 M3 15h18"},
    {"light", "M9 17v-2C4 11 5 3 12 3s8 8 3 12v2z M10 21h4"},
    {"sun", "M7 12a5 5 0 1 0 10 0a5 5 0 1 0-10 0 M12 1v2 M1 12h2 M12 21v2 M21 12h2 M4 4l2 2 M20 4l-2 2 M6 "
            "18l-2 2 M18 18l2 2"},
    {"person", "M8 7a4 4 0 1 0 8 0a4 4 0 1 0-8 0 M4 21q0-7 8-7t8 7z"},
    {"server", "M3 4h18v6H3z M3 14h18v6H3z M6 7h1 M6 17h1"},
    {"audio", "M4 10h4l5-5v14l-5-5H4z M16 9q3 3 0 6 M19 6q6 6 0 12"},
    {"chat", "M3 4h18v13H10l-5 4v-4H3z M7 9h10 M7 12h6"},
    {"mcp", "M8 16l-3-3a4 4 0 0 1 6-6l2 2 M16 8l3 3a4 4 0 0 1-6 6l-2-2 M8 12l4 4 4-4-4-4z"},
    {"check", "M4 12l5 5L20 6"},
    {"more", "M4 11h2v2H4z M11 11h2v2h-2z M18 11h2v2h-2z"},
    {"language", "M2 6h12 M8 3v3 M4 9q3 7 8 8 M12 6Q10 14 2 18 M13 21l4-12 5 12 M15 17h5"},
    {"logo", "M12 1L22 6v6L12 7 7 9.5v5l5 2.5 5-2.5v-2l5 2.5v3L12 23 2 18V6z"},
    {"camera", "M2 5h13v14H2z M15 10l7-4v12l-7-4z"},
};
}

QIcon glyph(const QString &key, QString color) {
    static QHash<QString, QIcon> cache;
    static const QHash<QString, QString> colors = {
        {"play", "#57d394"},   {"run", "#59d398"},   {"pause", "#f1bd5d"},    {"stop", "#fa6c79"},
        {"logo", "#459dff"},   {"part", "#81baff"},  {"script", "#83bfff"},   {"move", "#6bb6ff"},
        {"rotate", "#6fcda0"}, {"scale", "#f6ba62"}, {"material", "#ccab87"}, {"color", "#e794c6"},
        {"light", "#fbd374"},  {"sun", "#ffd668"},   {"anchor", "#76baf7"},   {"folder", "#edc365"}};
    if (color.isEmpty())
        color = colors.value(key, "#d7dee9");
    auto token = key + color;
    if (cache.contains(token))
        return cache.value(token);
    auto path = paths.value(key, paths.value("part"));
    bool filled = key == "play" || key == "pause" || key == "stop" || key == "logo";
    auto markup = QString("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'>"
                          "<path stroke='%1' stroke-width='1.8' stroke-linejoin='round' "
                          "stroke-linecap='round' fill='%2' d='%3'/></svg>")
                      .arg(color, filled ? color : "none", path);
    QSvgRenderer svg(markup.toUtf8());
    QPixmap pix(96, 96);
    pix.fill(Qt::transparent);
    QPainter painter(&pix);
    painter.setRenderHint(QPainter::Antialiasing);
    svg.render(&painter);
    painter.end();
    QIcon result(pix);
    cache.insert(token, result);
    return result;
}

bool scriptClass(const QString &name) {
    return name == "Script" || name == "LocalScript" || name == "ModuleScript";
}
QStringList popularClasses() {
    return {
        "Part",          "Model",          "Folder",        "Script",          "LocalScript", "ModuleScript",
        "SpawnLocation", "MeshPart",       "WedgePart",     "CornerWedgePart", "PointLight",  "SpotLight",
        "Attachment",    "WeldConstraint", "ClickDetector", "ProximityPrompt", "Decal",       "Texture",
        "Sound",         "ScreenGui",      "Frame",         "TextLabel",       "TextButton",  "ImageLabel",
        "UIStroke",      "UICorner",       "RemoteEvent",   "RemoteFunction",  "BoolValue",   "IntValue",
        "StringValue",   "ObjectValue"};
}

QIcon classIcon(const QString &type) {
    if (type == "Workspace")
        return glyph("world", "#6baefa");
    if (type == "Players" || type == "StarterPlayer" || type == "Teams")
        return glyph("person", type == "Teams" ? "#da9af4" : "#84c4ff");
    if (type == "Lighting")
        return glyph("sun");
    if (type.contains("Light"))
        return glyph("light");
    if (type == "Script" || type == "ServerScriptService")
        return glyph("script", "#a4cafa");
    if (type == "ModuleScript")
        return glyph("script", "#ca9dff");
    if (type == "LocalScript")
        return glyph("script", "#7ed4dc");
    if (type == "Folder" || type == "StarterPack")
        return glyph("folder");
    if (type == "ReplicatedStorage" || type == "ReplicatedFirst")
        return glyph("server", "#fbbe69");
    if (type == "ServerStorage")
        return glyph("server", "#77c9a1");
    if (type == "Camera")
        return glyph("camera", "#84cbf9");
    if (type == "TextChatService")
        return glyph("chat", "#88cdce");
    if (type.startsWith("Sound"))
        return glyph("audio", "#90ddaf");
    if (type.contains("Gui") || type == "Frame")
        return glyph("ui", "#90d0b1");
    if (type.startsWith("Text"))
        return glyph("text", "#88ccff");
    if (type.startsWith("Image") || type == "Decal")
        return glyph("image", "#acbee1");
    if (type == "MaterialService" || type == "Terrain")
        return glyph("material", "#98cf90");
    if (type == "Model")
        return glyph("group", "#8dbfff");
    if (type == "SpawnLocation")
        return glyph("focus", "#6ed5b9");
    if (type.contains("Wedge"))
        return glyph("wedge", "#c8ced9");
    if (type == "MeshPart")
        return glyph("part", "#c4a0f4");
    if (type.endsWith("Value"))
        return glyph("properties", "#dbadf1");
    return glyph("part", "#bfc9d7");
}

QToolButton *iconButton(const QString &key, const char *en, const char *ru, QWidget *parent) {
    auto b = new QToolButton(parent);
    b->setIcon(glyph(key));
    b->setAutoRaise(true);
    b->setIconSize(QSize(16, 16));
    b->setFixedSize(26, 26);
    b->setFocusPolicy(Qt::NoFocus);
    localized(b, [=] {
        b->setToolTip(L(en, ru));
        b->setAccessibleName(L(en, ru));
    });
    return b;
}
QLineEdit *searchBox(const char *en, const char *ru, QWidget *parent) {
    auto box = new QLineEdit(parent);
    box->addAction(glyph("search", "#9ba6b7"), QLineEdit::LeadingPosition);
    box->setClearButtonEnabled(true);
    localized(box, [=] {
        box->setPlaceholderText(L(en, ru));
        box->setAccessibleName(L(en, ru));
    });
    return box;
}

QDockWidget *panel(QWidget *owner, const QString &name, const char *en, const char *ru, QWidget *widget,
                   const QList<QWidget *> &actions) {
    auto dock = new QDockWidget(owner);
    dock->setObjectName(name);
    dock->setWidget(widget);
    auto bar = new QWidget(dock);
    bar->setObjectName("dockBar");
    auto row = new QHBoxLayout(bar);
    row->setContentsMargins(10, 3, 4, 3);
    row->setSpacing(1);
    auto title = new QLabel(bar);
    title->setObjectName("dockName");
    row->addWidget(title, 1);
    for (auto button : actions)
        row->addWidget(button);
    auto detach = iconButton("float", "Float or dock", "Открепить или закрепить", bar);
    auto close = iconButton("close", "Hide panel", "Скрыть панель", bar);
    row->addWidget(detach);
    row->addWidget(close);
    QObject::connect(detach, &QToolButton::clicked, dock, [dock] { dock->setFloating(!dock->isFloating()); });
    QObject::connect(close, &QToolButton::clicked, dock, &QDockWidget::hide);
    dock->setTitleBarWidget(bar);
    localized(dock, [=] {
        dock->setWindowTitle(L(en, ru));
        title->setText(L(en, ru));
    });
    return dock;
}
