#include "viewport.hpp"
#include <QFocusEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace {
const QColor axes[3] = {QColor("#f45659"), QColor("#54d27c"), QColor("#338bf6")};
const QColor focusBlue("#159aff");
constexpr float Pi = std::numbers::pi_v<float>;
double dot(QPointF a, QPointF b) {
    return QPointF::dotProduct(a, b);
}
double length(QPointF v) {
    return std::hypot(v.x(), v.y());
}
float snap(float v, float step) {
    return step > 0 ? std::round(v / step) * step : v;
}
float offset(const Array &a, int i, double scale) {
    return float(a.at(i).toDouble() * scale + a.at(i + 1).toDouble());
}
QPointF normal(QPointF v) {
    return {-v.y(), v.x()};
}
float segmentDistance(QPointF p, QPointF a, QPointF b) {
    auto u = b - a;
    return length(p - a - u * qBound(0., dot(p - a, u) / qMax(.0001, dot(u, u)), 1.));
}
void label(QPainter &p, QPointF center, QString text) {
    QFont f = p.font();
    f.setPixelSize(12);
    f.setWeight(QFont::Medium);
    p.setFont(f);
    auto r = QRectF(p.fontMetrics().boundingRect(text)).adjusted(-10, -5, 10, 5);
    r.moveCenter(center);
    p.setBrush(QColor(21, 25, 32, 220));
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(r, 4, 4);
    p.setPen(Qt::white);
    p.drawText(r, Qt::AlignCenter, text);
}
} // namespace

Viewport::Viewport(QWidget *parent) : QOpenGLWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setObjectName("viewport");
    setMinimumSize(280, 160);
    navigation.setInterval(16);
    navigation.setTimerType(Qt::PreciseTimer);
    connect(&navigation, &QTimer::timeout, this, &Viewport::navigate);
}
Viewport::~Viewport() {
    if (context())
        disconnect(context(), nullptr, this, nullptr);
    cleanup();
}
void Viewport::cleanup() {
    if (context() && context()->isValid()) {
        makeCurrent();
        renderer.release();
        doneCurrent();
    }
    started = false;
}
bool Viewport::graphicsReady() const {
    return started && renderer.error.isEmpty();
}
QString Viewport::graphicsError() const {
    return renderer.error;
}
void Viewport::initializeGL() {
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &Viewport::cleanup, Qt::DirectConnection);
    started = renderer.init();
    if (!started)
        qWarning().noquote() << renderer.error;
}
void Viewport::resizeGL(int w, int h) {
    camera.area = {w, h};
}
void Viewport::setDocument(const Array &nodes, const QStringList &selection, bool reset) {
    drag.reset();
    hovered.clear();
    scene.assign(nodes);
    setSelection(selection);
    if (reset) {
        auto area = camera.area;
        camera = Camera();
        camera.area = area;
        auto b = scene.bounds(false);
        if (b.valid() && (!scene.baseplate || b.size().length() > 25))
            camera.fit(b);
        emit cameraChanged();
    }
    update();
}
void Viewport::setSelection(const QStringList &selection) {
    selected = selection;
    scene.select(selection);
    update();
}
void Viewport::setTool(Tool t) {
    finishDrag(true);
    hotHandle = -1;
    tool = t;
    update();
}
void Viewport::focusSelection() {
    auto b = scene.bounds(true);
    if (!b.valid())
        b = scene.bounds(false);
    camera.fit(b);
    emit cameraChanged();
    update();
}
void Viewport::focusId(const QString &id) {
    scene.select({id});
    auto b = scene.bounds(true);
    scene.select(selected);
    camera.fit(b);
    emit cameraChanged();
    update();
}
Vec Viewport::insertionPosition() const {
    auto ray = camera.ray({width() * .5, height() * .5});
    float dist = ray.plane({0, 0, 0}, {0, 1, 0});
    for (auto &p : scene.parts)
        if (p.alpha > .05f)
            dist = qMin(ray.hit(p), dist);
    Vec pos = std::isfinite(dist) && dist > 0 && dist < camera.distance * 2 ? ray.at(dist) : camera.pivot;
    pos.setX(snap(pos.x(), moveSnap));
    pos.setZ(snap(pos.z(), moveSnap));
    pos.setY(pos.y() + .5f);
    return pos;
}
void Viewport::setPlaying(bool on) {
    if (playing == on)
        return;
    finishDrag(true);
    held.clear();
    keyChanges = {};
    pendingClick.clear();
    jump = false;
    playing = on;
    playerMode = false;
    if (on) {
        savedCamera = camera;
        scene.select({});
        hovered.clear();
        setFocus();
    } else {
        const auto size = camera.area;
        camera = savedCamera;
        camera.area = size;
    }
    update();
}
void Viewport::setFrame(const Object &frame) {
    scene.assign(frame["nodes"].toArray(), true);
    if (frame["player"].isObject()) {
        auto pos = vectorFrom(frame["player"].toObject()["position"]);
        if (!playerMode) {
            camera.distance = 14;
            camera.pitch = 17;
            camera.yaw = 0;
        }
        playerMode = true;
        camera.pivot = pos + Vec(0, 1, 0);
        bool moving = held.contains(Qt::Key_W) || held.contains(Qt::Key_A) || held.contains(Qt::Key_S) ||
                      held.contains(Qt::Key_D);
        for (auto part : avatar(pos, heading, walk, moving))
            scene.add(part);
    }
    update();
}
Object Viewport::takeInput() {
    Vec f = camera.forward();
    f.setY(0);
    f.normalize();
    auto down = [&](int k) { return int(held.contains(k)); };
    auto move =
        (f * (down(Qt::Key_W) - down(Qt::Key_S)) + camera.right() * (down(Qt::Key_D) - down(Qt::Key_A)))
            .normalized();
    if (!move.isNull()) {
        heading = qRadiansToDegrees(std::atan2(-move.x(), -move.z()));
        walk += .38f;
    }
    Object args{{"move", Array{move.x(), move.z()}}, {"jump", jump}, {"keys", keyChanges}};
    if (!pendingClick.isEmpty())
        args["click"] = pendingClick;
    jump = false;
    pendingClick.clear();
    keyChanges = {};
    return args;
}

void Viewport::paintGL() {
    camera.area = size();
    renderer.render(scene, camera, size() * devicePixelRatioF(), defaultFramebufferObject());
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (!graphicsReady()) {
        p.fillRect(rect(), QColor("#22262b"));
        p.setPen(Qt::white);
        p.drawText(rect().adjusted(20, 20, -20, -20), Qt::AlignCenter | Qt::TextWordWrap, renderer.error);
        return;
    }
    if (!playing)
        drawGizmos(p);
    uiBounds.clear();
    if (showUi || playing)
        drawGui(p);
    if (!playerMode)
        drawAxes(p);
    if (boxSelect && length(last - down) > 4) {
        p.setPen(QPen(QColor("#65bbff"), 1));
        p.setBrush(QColor(10, 125, 236, 48));
        p.drawRect(QRectF(down, last).normalized());
    }
}

Vec Viewport::axis(int index) const {
    Vec dir;
    dir[index % 3] = index < 3 ? 1.f : -1.f;
    if ((localSpace || tool == Scale) && selected.size() == 1 && scene.indices.contains(selected.first())) {
        dir = scene.parts[scene.indices[selected.first()]].frame.mapVector(dir).normalized();
    }
    return dir;
}

QVector<Viewport::Handle> Viewport::handles() const {
    QVector<Handle> all;
    if (tool == Select || playing || selected.isEmpty())
        return all;
    const auto b = scene.bounds(true);
    if (!b.valid())
        return all;
    Vec center = b.center();
    bool visible;
    auto screen = camera.project(center, &visible);
    if (!visible)
        return all;
    const float unit = camera.unitsPerPixel(center);
    for (int i = 0; i < (tool == Scale ? 6 : 3); ++i) {
        Vec dir = axis(i);
        Handle handle{i, {}, axes[i % 3]};
        if (tool == Rotate) {
            auto u = axis((i + 1) % 3), v = axis((i + 2) % 3);
            for (int j = 0; j <= 96; ++j) {
                float a = j * Pi / 48;
                handle.path << camera.project(center + (u * std::cos(a) + v * std::sin(a)) * unit * 76);
            }
        } else {
            auto end = camera.project(center + dir * unit * (tool == Scale ? 78 : 94));
            if (length(end - screen) < 11)
                continue;
            handle.path << screen << end;
        }
        all.append(handle);
    }
    return all;
}

int Viewport::hitHandle(QPointF p) const {
    float best = 10;
    int result = -1;
    for (const auto &h : handles()) {
        if (tool != Rotate && length(p - h.path.first()) < 14)
            continue;
        for (int j = 1; j < h.path.size(); ++j) {
            auto d = segmentDistance(p, h.path[j - 1], h.path[j]);
            if (d < best) {
                result = h.id;
                best = d;
            }
        }
    }
    return result;
}

void Viewport::drawBounds(QPainter &p, const Part &part, QColor color) {
    p.setBrush(Qt::NoBrush);
    auto model = part.model();
    std::array<QPointF, 8> c;
    std::array<bool, 8> visible{};
    for (int i = 0; i < 8; i++) {
        Vec q(i & 1 ? .5f : -.5f, i & 2 ? .5f : -.5f, i & 4 ? .5f : -.5f);
        c[i] = camera.project(model.map(q), &visible[i]);
    }
    for (int pass = 0; pass < 2; pass++) {
        p.setPen(QPen(pass == 0 ? QColor(6, 37, 77, 122) : color, pass == 0 ? 3.2 : 1.55));
        for (int i = 0; i < 8; i++)
            for (int k : {1, 2, 4})
                if (!(i & k) && visible[i] && visible[i | k])
                    p.drawLine(c[i], c[i | k]);
    }
}

void Viewport::drawGizmos(QPainter &p) {
    p.save();
    for (const auto &part : scene.parts) {
        if (scene.selected.contains(part.id))
            drawBounds(p, part, focusBlue);
        else if (part.id == hovered && !part.locked)
            drawBounds(p, part, QColor(184, 229, 255, 190));
    }
    const auto all = handles();
    for (auto &h : all) {
        bool active = (drag ? drag->handle : hotHandle) == h.id;
        auto color = active ? QColor("#ffcc52") : h.color;
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(8, 17, 26, 135), active ? 6.6 : 5.2, Qt::SolidLine, Qt::RoundCap));
        p.drawPolyline(h.path);
        p.setPen(QPen(color, active ? 4.6 : 3.1, Qt::SolidLine, Qt::RoundCap));
        p.drawPolyline(h.path);
        if (tool != Rotate) {
            auto tip = h.path.last();
            auto dir = (tip - h.path.first()) / length(tip - h.path.first());
            auto n = normal(dir);
            p.setBrush(color);
            p.setPen(QPen(QColor(0, 0, 0, 130), 1));
            if (tool == Scale)
                p.drawEllipse(tip, 6, 6);
            else
                p.drawPolygon(QPolygonF{tip + dir * 5, tip - dir * 13 + n * 7, tip - dir * 13 - n * 7});
        }
    }
    if (!all.isEmpty() && tool != Rotate) {
        p.setBrush(QColor("#f5faff"));
        p.setPen(QPen(QColor(0, 0, 0, 130), 1));
        p.drawEllipse(all.first().path.first(), 5, 5);
    }
    if (drag && drag->gui.isEmpty() && drag->handle >= 0) {
        auto unit = tool == Rotate ? QStringLiteral("°") : L(" studs", " студ.");
        label(p, QPointF(width() * .5, height() - 37),
              QString("XYZ").mid(drag->handle % 3, 1) + "   " + formatNumber(drag->value) + unit);
    }
    p.restore();
}

void Viewport::drawAxes(QPainter &p) {
    p.save();
    QPointF center(width() - 60, 60);
    p.setBrush(QColor(13, 25, 43, 35));
    p.setPen(Qt::NoPen);
    p.drawEllipse(center, 45, 45);
    QFont f = p.font();
    f.setPixelSize(11);
    f.setBold(true);
    p.setFont(f);
    std::array<int, 6> order = {0, 1, 2, 3, 4, 5};
    auto depth = [&](int i) {
        Vec d;
        d[i % 3] = i < 3 ? 1 : -1;
        return Vec::dotProduct(camera.forward(), d);
    };
    std::sort(order.begin(), order.end(), [&](int a, int b) { return depth(a) > depth(b); });
    for (int i : order) {
        Vec v;
        v[i % 3] = i < 3 ? 1 : -1;
        auto end =
            center + QPointF(Vec::dotProduct(camera.right(), v), -Vec::dotProduct(camera.up(), v)) * 31;
        QColor col = axes[i % 3];
        p.setPen(QPen(i < 3 ? col : QColor(36, 54, 76, 144), i < 3 ? 2.6 : 1.6));
        p.drawLine(center, end);
        p.setBrush(i < 3 ? col : QColor("#485562"));
        p.setPen(QPen(QColor(20, 30, 44, 100), 1));
        qreal r = i < 3 ? 9 : 4;
        p.drawEllipse(end, r, r);
        if (i < 3) {
            p.setPen(i == 1 ? QColor("#142d21") : QColor(Qt::white));
            p.drawText(QRectF(end - QPointF(9, 9), QSizeF(18, 18)), Qt::AlignCenter,
                       QString("XYZ").mid(i, 1));
        }
    }
    p.restore();
}
bool Viewport::alignCamera(QPointF p) {
    QPointF center(width() - 60, 60);
    for (int i = 0; i < 6; ++i) {
        Vec v;
        v[i % 3] = i < 3 ? 1 : -1;
        auto end =
            center + QPointF(Vec::dotProduct(camera.right(), v), -Vec::dotProduct(camera.up(), v)) * 31;
        if (length(end - p) > 10)
            continue;
        camera.pitch = i % 3 == 1 ? (i == 1 ? 89.95f : -89.95f) : 0.f;
        camera.yaw = i % 3 == 0 ? (i == 0 ? 90.f : -90.f) : (i == 5 ? 180.f : 0.f);
        update();
        emit cameraChanged();
        return true;
    }
    return false;
}

void Viewport::drawGui(QPainter &p) {
    QHash<QString, double> radii;
    QHash<QString, QPen> borders;
    for (const auto &id : scene.guiOrder) {
        auto n = scene.gui.value(id);
        auto ui = n["ui"].toObject();
        auto parent = n["parent"].toString();
        if (n["class"] == "UICorner") {
            auto a = ui["CornerRadius"].toArray();
            radii[parent] = a.at(1).toDouble() + a.at(0).toDouble() * 24;
        } else if (n["class"] == "UIStroke") {
            borders[parent] = QPen(QColor(ui["Color"].toString()), ui["Thickness"].toDouble(1));
        }
    }
    for (const auto &id : scene.guiOrder) {
        auto n = scene.gui.value(id);
        auto data = n["ui"].toObject();
        auto parent = n["parent"].toString();
        if (n["class"] == "ScreenGui") {
            if (data["Enabled"].toBool(true))
                uiBounds[id] = rect();
            continue;
        }
        if (!uiBounds.contains(parent) || !data.contains("Size") || !data["Visible"].toBool(true))
            continue;
        auto rect = uiBounds.value(parent);
        auto size = data["Size"].toArray(), pos = data["Position"].toArray(),
             anchor = data["AnchorPoint"].toArray();
        auto w = offset(size, 0, rect.width()), h = offset(size, 2, rect.height());
        auto x = offset(pos, 0, rect.width()) - w * anchor.at(0).toDouble(),
             y = offset(pos, 2, rect.height()) - h * anchor.at(1).toDouble();
        QRectF box(rect.topLeft() + QPointF(x, y), QSizeF(w, h));
        if (!box.isValid())
            continue;
        uiBounds[id] = box;
        p.save();
        if (scene.gui.value(parent)["ui"].toObject()["ClipsDescendants"].toBool())
            p.setClipRect(rect);
        p.translate(box.center());
        p.rotate(data["Rotation"].toDouble());
        p.translate(-box.center());
        QColor bg(data["BackgroundColor3"].toString("#ffffff"));
        bg.setAlphaF(qBound(0., 1. - data["BackgroundTransparency"].toDouble(), 1.));
        p.setBrush(bg);
        p.setPen(Qt::NoPen);
        if (borders.contains(id))
            p.setPen(borders.value(id));
        else if (data["BorderSizePixel"].toInt() > 0)
            p.setPen(QPen(QColor(data["BorderColor3"].toString()), data["BorderSizePixel"].toInt()));
        p.drawRoundedRect(box, radii.value(id), radii.value(id));
        if (data.contains("Text")) {
            QColor c(data["TextColor3"].toString("#000000"));
            c.setAlphaF(qBound(0., 1. - data["TextTransparency"].toDouble(), 1.));
            p.setPen(c);
            QFont f = p.font();
            f.setPixelSize(
                qBound(1, data["TextScaled"].toBool() ? int(h * .6f) : data["TextSize"].toInt(14), 512));
            p.setFont(f);
            const auto ax = data["TextXAlignment"].toString(), ay = data["TextYAlignment"].toString();
            auto flags = (ax == "Left"    ? Qt::AlignLeft
                          : ax == "Right" ? Qt::AlignRight
                                          : Qt::AlignHCenter) |
                         (ay == "Top"      ? Qt::AlignTop
                          : ay == "Bottom" ? Qt::AlignBottom
                                           : Qt::AlignVCenter);
            p.drawText(box, flags, data["Text"].toString());
        }
        if (!playing && selected.contains(id)) {
            p.setPen(QPen(focusBlue, 2));
            p.setBrush(Qt::NoBrush);
            p.drawRect(box);
            p.setBrush(Qt::white);
            p.drawRect(QRectF(box.bottomRight() - QPointF(4, 4), QSizeF(8, 8)));
        }
        p.restore();
    }
}

QString Viewport::pick(QPointF pos, bool ui) const {
    if (ui) {
        for (auto it = scene.guiOrder.crbegin(); it != scene.guiOrder.crend(); ++it) {
            if (uiBounds.contains(*it) && scene.gui.value(*it)["class"] != "ScreenGui" &&
                uiBounds.value(*it).adjusted(-3, -3, 3, 3).contains(pos))
                return *it;
        }
    }
    auto ray = camera.ray(pos);
    QString chosen;
    float best = std::numeric_limits<float>::max();
    for (const auto &part : scene.parts) {
        if (part.id.isEmpty() || (!playing && part.locked) || part.alpha < .005f)
            continue;
        auto t = ray.hit(part);
        if (t < best) {
            best = t;
            chosen = part.id;
        }
    }
    return chosen;
}

void Viewport::startDrag(QPointF start, int handle) {
    Drag d;
    d.start = start;
    d.handle = handle;
    if (selected.size() == 1 && uiBounds.contains(selected.first()) &&
        scene.gui.value(selected.first())["class"] != "ScreenGui") {
        d.gui = selected.first();
        d.resizeUi = length(start - uiBounds[d.gui].bottomRight()) < 10;
        auto ui = scene.gui.value(d.gui)["ui"].toObject();
        d.uiValue = ui[d.resizeUi ? "Size" : "Position"].toArray();
        if (d.uiValue.size() == 4)
            drag = d;
        return;
    }
    auto bounds = scene.bounds(true);
    if (!bounds.valid())
        return;
    for (auto &p : scene.parts)
        if (scene.selected.contains(p.id) && !p.locked)
            d.before << p;
    if (d.before.isEmpty())
        return;
    d.center = bounds.center();
    if (handle >= 0) {
        d.axis = axis(handle);
        d.length = camera.unitsPerPixel(d.center) * 94;
        d.screenVector = camera.project(d.center + d.axis * d.length) - camera.project(d.center);
    }
    drag = d;
}

void Viewport::updateDrag(QPointF pos, bool bypassSnap) {
    if (!drag)
        return;
    auto &d = *drag;
    QPointF delta = pos - d.start;
    if (!d.gui.isEmpty()) {
        Array values = d.uiValue;
        values[1] = values[1].toInt() + qRound(delta.x());
        values[3] = values[3].toInt() + qRound(delta.y());
        auto &node = scene.gui[d.gui];
        auto ui = node["ui"].toObject();
        ui[d.resizeUi ? "Size" : "Position"] = values;
        node["ui"] = ui;
        update();
        return;
    }
    float step = bypassSnap ? 0 : moveSnap;
    Vec translation;
    float amount = dot(delta, d.screenVector) * d.length / qMax(1., dot(d.screenVector, d.screenVector));
    amount = snap(amount, step);
    if (d.handle < 0) {
        Vec normal = std::abs(camera.forward().y()) < .12f ? camera.forward() : Vec(0, 1, 0);
        auto a = camera.ray(d.start), b = camera.ray(pos);
        float tx = a.plane(d.center, normal), ty = b.plane(d.center, normal);
        if (!std::isfinite(tx) || !std::isfinite(ty) || tx <= 0 || ty <= 0)
            return;
        translation = b.at(ty) - a.at(tx);
        for (int i = 0; i < 3; i++)
            translation[i] = snap(translation[i], step);
    } else if (tool == Rotate) {
        auto a = camera.ray(d.start), b = camera.ray(pos);
        float ta = a.plane(d.center, d.axis), tb = b.plane(d.center, d.axis);
        if (std::abs(Vec::dotProduct(d.axis, camera.forward())) > .085f && ta > 0 && tb > 0) {
            auto va = (a.at(ta) - d.center).normalized(), vb = (b.at(tb) - d.center).normalized();
            amount = qRadiansToDegrees(
                std::atan2(Vec::dotProduct(Vec::crossProduct(va, vb), d.axis), Vec::dotProduct(va, vb)));
        } else {
            auto tangent = normal(d.screenVector);
            amount = dot(delta, tangent) / qMax(1., length(tangent));
        }
        amount = snap(amount, bypassSnap ? 0 : angleSnap);
    } else if (tool == Move)
        translation = d.axis * amount;
    d.value = amount;
    for (const auto &start : d.before) {
        Part p = start;
        Mat m;
        if (d.handle < 0 || tool == Move)
            m.translate(translation);
        else if (tool == Scale) {
            int index = d.handle % 3;
            float size = qBound(.05f, start.size[index] + amount, 2048.f);
            m.translate(d.axis * (size - start.size[index]) * .5f);
            p.size[index] = size;
        } else if (tool == Rotate) {
            m.translate(d.center);
            m.rotate(amount, d.axis);
            m.translate(-d.center);
        }
        p.frame = m * start.frame;
        if (scene.indices.contains(p.id))
            scene.parts[scene.indices[p.id]] = p;
    }
    update();
}

void Viewport::finishDrag(bool cancel) {
    if (!drag)
        return;
    auto d = std::move(*drag);
    drag.reset();
    Array ops;
    if (!d.gui.isEmpty()) {
        auto &node = scene.gui[d.gui];
        auto ui = node["ui"].toObject();
        QString key = d.resizeUi ? "Size" : "Position";
        if (cancel) {
            ui[key] = d.uiValue;
            node["ui"] = ui;
        } else if (ui[key].toArray() != d.uiValue)
            ops.append(Object{{"op", "set"}, {"id", d.gui}, {"properties", Object{{key, ui[key]}}}});
    }
    for (auto &start : d.before) {
        if (!scene.indices.contains(start.id))
            continue;
        auto &p = scene.parts[scene.indices[start.id]];
        if (cancel) {
            p = start;
            continue;
        }
        Object props;
        if (start.frame != p.frame)
            props["CFrame"] = frameTo(p.frame);
        if (start.size != p.size)
            props["Size"] = vectorTo(p.size);
        if (!props.isEmpty())
            ops.append(Object{{"op", "set"}, {"id", p.id}, {"properties", props}});
    }
    if (!ops.isEmpty())
        emit editRequested(ops);
    update();
}

void Viewport::mousePressEvent(QMouseEvent *e) {
    setFocus(Qt::MouseFocusReason);
    last = down = e->position();
    if (e->button() == Qt::RightButton ||
        (e->button() == Qt::LeftButton && (e->modifiers() & Qt::AltModifier))) {
        right = true;
        orbit = playerMode || e->button() == Qt::LeftButton;
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (e->button() == Qt::MiddleButton) {
        pan = true;
        setCursor(Qt::SizeAllCursor);
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    if (!playerMode && alignCamera(down))
        return;
    if (playing) {
        pendingClick = pick(down);
        return;
    }
    int handle = hitHandle(down);
    if (handle >= 0) {
        startDrag(down, handle);
        return;
    }
    auto id = pick(down);
    bool multi = e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier);
    if (id.isEmpty()) {
        boxSelect = true;
        if (!multi)
            emit selectionRequested({});
        return;
    }
    QStringList next = selected;
    if (multi) {
        if (next.contains(id))
            next.removeAll(id);
        else
            next.append(id);
    } else if (!scene.selected.contains(id))
        next = {id};
    if (selected != next)
        emit selectionRequested(next);
    if (!multi && tool != Rotate && tool != Scale)
        startDrag(down, -1);
    else if (!multi && uiBounds.contains(id))
        startDrag(down, -1);
}

void Viewport::mouseMoveEvent(QMouseEvent *e) {
    auto pos = e->position(), delta = pos - last;
    last = pos;
    if (right) {
        Vec eye = camera.eye();
        camera.yaw -= delta.x() * .26;
        camera.pitch = qBound(-89.5f, camera.pitch + float(delta.y()) * .24f, 89.5f);
        if (!orbit)
            camera.pivot = eye + camera.forward() * camera.distance;
        emit cameraChanged();
    } else if (pan && !playerMode) {
        camera.pivot += (camera.up() * float(delta.y()) - camera.right() * float(delta.x())) *
                        camera.unitsPerPixel(camera.pivot);
        emit cameraChanged();
    } else if (drag) {
        if (length(pos - down) >= 2)
            updateDrag(pos, e->modifiers() & Qt::ControlModifier);
        return;
    } else if (!playing && !boxSelect) {
        auto h = hitHandle(pos);
        QString part = h < 0 ? pick(pos) : QString();
        if (hotHandle == h && hovered == part)
            return;
        hotHandle = h;
        hovered = part;
        if (h >= 0)
            setCursor(Qt::OpenHandCursor);
        else
            unsetCursor();
    } else if (!boxSelect)
        return;
    update();
}

void Viewport::mouseReleaseEvent(QMouseEvent *e) {
    if (right && (e->button() == Qt::RightButton || e->button() == Qt::LeftButton)) {
        right = false;
        unsetCursor();
        if (!playing && length(e->position() - down) < 3 && e->button() == Qt::RightButton) {
            auto id = pick(e->position());
            if (!id.isEmpty() && !scene.selected.contains(id))
                emit selectionRequested({id});
            emit menuRequested(e->globalPosition().toPoint());
        }
        return;
    }
    if (e->button() == Qt::MiddleButton) {
        pan = false;
        unsetCursor();
    }
    if (e->button() == Qt::LeftButton) {
        if (boxSelect && length(e->position() - down) > 4) {
            QRectF r = QRectF(down, e->position()).normalized();
            auto next = selected;
            for (const auto &part : scene.parts) {
                bool visible;
                auto p = camera.project(part.position(), &visible);
                if (visible && !part.locked && r.contains(p) && !next.contains(part.id))
                    next.append(part.id);
            }
            emit selectionRequested(next);
        }
        boxSelect = false;
        finishDrag(false);
        update();
    }
}
void Viewport::mouseDoubleClickEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton && !playing) {
        finishDrag(true);
        auto id = pick(e->position());
        if (!id.isEmpty()) {
            emit selectionRequested({id});
            focusSelection();
        }
    }
}
void Viewport::wheelEvent(QWheelEvent *e) {
    float delta = e->angleDelta().y() ? e->angleDelta().y() / 120.f : e->pixelDelta().y() / 45.f;
    float old = camera.distance;
    camera.distance = qBound(.5f, old * std::pow(.84f, delta), playerMode ? 100.f : 15000.f);
    if (!playerMode) {
        Vec dir = camera.ray(e->position()).direction;
        camera.pivot +=
            (dir / Vec::dotProduct(dir, camera.forward()) - camera.forward()) * (old - camera.distance);
    }
    emit cameraChanged();
    update();
    e->accept();
}

void Viewport::keyEvent(QKeyEvent *e, bool pressed) {
    if (e->isAutoRepeat())
        return;
    int k = e->key();
    if (pressed && k == Qt::Key_Escape) {
        finishDrag(true);
        boxSelect = false;
        update();
        return;
    }
    if (!playerMode && pressed && k == Qt::Key_F) {
        focusSelection();
        return;
    }
    if (!playing && pressed && k >= Qt::Key_1 && k <= Qt::Key_4) {
        emit toolRequested(k - Qt::Key_1);
        return;
    }
    if (pressed)
        held.insert(k);
    else
        held.remove(k);
    if (playerMode) {
        if (k == Qt::Key_Space && pressed)
            jump = true;
        if (k >= Qt::Key_A && k <= Qt::Key_Z)
            keyChanges[QString(QChar(k))] = pressed;
        if (k == Qt::Key_Space)
            keyChanges["Space"] = pressed;
    } else if (pressed && !navigation.isActive()) {
        step.start();
        navigation.start();
    }
    if (held.isEmpty())
        navigation.stop();
}
void Viewport::keyPressEvent(QKeyEvent *e) {
    keyEvent(e, true);
}
void Viewport::keyReleaseEvent(QKeyEvent *e) {
    keyEvent(e, false);
}
void Viewport::focusOutEvent(QFocusEvent *e) {
    for (auto k : held)
        if (k >= Qt::Key_A && k <= Qt::Key_Z)
            keyChanges[QString(QChar(k))] = false;
    if (held.contains(Qt::Key_Space))
        keyChanges["Space"] = false;
    held.clear();
    navigation.stop();
    finishDrag(true);
    pan = right = boxSelect = false;
    unsetCursor();
    QOpenGLWidget::focusOutEvent(e);
}
void Viewport::navigate() {
    if (playerMode) {
        navigation.stop();
        return;
    }
    float dt = qMin(.08f, step.restart() / 1000.f);
    auto down = [&](int k) { return int(held.contains(k)); };
    auto delta = camera.forward() * (down(Qt::Key_W) - down(Qt::Key_S)) +
                 camera.right() * (down(Qt::Key_D) - down(Qt::Key_A)) +
                 Vec(0, 1, 0) * (down(Qt::Key_E) - down(Qt::Key_Q));
    if (!delta.isNull()) {
        camera.pivot += delta.normalized() * dt * qBound(6.f, camera.distance * .85f, 280.f) *
                        (down(Qt::Key_Shift) ? 3.f : 1.f);
        emit cameraChanged();
        update();
    }
}
