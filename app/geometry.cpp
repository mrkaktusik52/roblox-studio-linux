#include "geometry.hpp"
#include <QVector4D>
#include <QtMath>
#include <array>
#include <numbers>

namespace {
constexpr float Pi = std::numbers::pi_v<float>;
constexpr float miss = std::numeric_limits<float>::infinity();

Mesh build(Primitive shape) {
    Mesh verts;
    auto triangle = [&](Vec a, Vec b, Vec c) {
        auto n = Vec::normal(b - a, c - a);
        if (Vec::dotProduct(n, a) < 0) {
            n = -n;
            std::swap(b, c);
        }
        verts.append({a, n});
        verts.append({b, n});
        verts.append({c, n});
    };
    auto quad = [&](Vec a, Vec b, Vec c, Vec d) {
        triangle(a, b, c);
        triangle(a, c, d);
    };
    if (shape == Primitive::Sphere) {
        auto point = [](int i, int j) {
            float u = 2 * Pi * i / 32, v = Pi * (j / 20.f - 0.5f);
            Vec n(std::cos(u) * std::cos(v), std::sin(v), std::sin(u) * std::cos(v));
            return Vertex{n * 0.5f, n};
        };
        for (int i = 0; i < 32; ++i)
            for (int j = 0; j < 20; ++j) {
                auto a = point(i, j), b = point(i, j + 1), c = point(i + 1, j + 1), d = point(i + 1, j);
                verts << a << b << c << a << c << d;
            }
    } else if (shape == Primitive::Cylinder) {
        auto point = [](float x, int i) {
            float a = 2 * Pi * i / 40;
            Vec n(0, std::cos(a), std::sin(a));
            return Vertex{Vec(x, 0, 0) + n * 0.5f, n};
        };
        for (int i = 0; i < 40; i++) {
            auto a = point(-.5f, i), b = point(-.5f, i + 1), c = point(.5f, i + 1), d = point(.5f, i);
            verts << a << b << c << a << c << d;
            triangle({-.5f, 0, 0}, b.pos, a.pos);
            triangle({.5f, 0, 0}, d.pos, c.pos);
        }
    } else {
        Vec a(-.5, -.5, -.5), b(.5, -.5, -.5), c(.5, -.5, .5), d(-.5, -.5, .5);
        Vec y(0, 1, 0), e = a + y, f = b + y, g = c + y, h = d + y;
        quad(a, b, c, d);
        if (shape == Primitive::Box) {
            quad(e, f, g, h);
            quad(a, b, f, e);
            quad(b, c, g, f);
            quad(c, d, h, g);
            quad(d, a, e, h);
        } else if (shape == Primitive::Wedge) {
            quad(c, d, h, g);
            triangle(b, c, g);
            triangle(d, a, h);
            // The sloped face passes through the origin, so orient explicitly.
            quad(a, h, g, b);
        } else {
            triangle(c, d, g);
            triangle(b, c, g);
            triangle(a, g, b);
            triangle(a, d, g);
        }
    }
    return verts;
}

Vec localCorner(int k) {
    return Vec(k & 1 ? .5f : -.5f, k & 2 ? .5f : -.5f, k & 4 ? .5f : -.5f);
}
} // namespace

Part Part::fromNode(const Object &node) {
    Object data = node["part"].toObject();
    Part p;
    p.id = node["id"].toString();
    p.name = node["name"].toString();
    p.frame = frameFrom(data["cf"].toArray());
    p.size = vectorFrom(data["size"]);
    p.color = QColor(data["color"].toString("#a3a2a5"));
    if (!p.color.isValid())
        p.color = QColor("#a3a2a5");
    p.alpha = std::clamp(1.f - float(data["transparency"].toDouble()), 0.f, 1.f);
    p.reflectance = data["reflectance"].toDouble();
    p.anchored = data["anchored"].toBool();
    p.locked = data["locked"].toBool();
    p.shadow = data["shadow"].toBool(true);
    p.spawn = node["class"] == "SpawnLocation";
    p.floor = p.name.compare("Baseplate", Qt::CaseInsensitive) == 0;
    p.material = data["material"].toString();
    const auto type = data["shape"].toString();
    if (type == "Ball")
        p.shape = Primitive::Sphere;
    if (type == "Cylinder")
        p.shape = Primitive::Cylinder;
    if (type == "Wedge")
        p.shape = Primitive::Wedge;
    if (type == "CornerWedge")
        p.shape = Primitive::Corner;
    return p;
}

const Mesh &mesh(Primitive p) {
    static std::array<Mesh, int(Primitive::Count)> meshes = [] {
        std::array<Mesh, int(Primitive::Count)> result;
        for (int i = 0; i < int(Primitive::Count); ++i)
            result[i] = build(Primitive(i));
        return result;
    }();
    return meshes.at(int(p));
}

void Bounds::include(const Part &p) {
    auto m = p.model();
    for (int i = 0; i < 8; i++) {
        Vec q = m.map(localCorner(i));
        for (int a = 0; a < 3; a++) {
            low[a] = qMin(low[a], q[a]);
            high[a] = qMax(high[a], q[a]);
        }
    }
}

float Ray::plane(Vec through, Vec normal) const {
    float dot = Vec::dotProduct(direction, normal);
    if (std::abs(dot) < 1e-6f)
        return miss;
    return Vec::dotProduct(through - origin, normal) / dot;
}

float Ray::hit(const Part &part) const {
    bool ok;
    Mat inv = part.model().inverted(&ok);
    if (!ok)
        return miss;
    Vec o = inv.map(origin), d = inv.mapVector(direction);
    float near = 0, far = miss;
    for (int a = 0; a < 3; ++a) {
        if (std::abs(d[a]) < 1e-9f) {
            if (std::abs(o[a]) > .5f)
                return miss;
        } else {
            float lo = (-.5f - o[a]) / d[a], hi = (.5f - o[a]) / d[a];
            if (lo > hi)
                std::swap(lo, hi);
            near = qMax(near, lo);
            far = qMin(far, hi);
            if (far < near)
                return miss;
        }
    }
    if (part.shape == Primitive::Box)
        return near > 0 ? near : far;
    float t = miss;
    const auto &verts = mesh(part.shape);
    for (qsizetype i = 0; i < verts.size(); i += 3) {
        Vec a = verts[i].pos, e1 = verts[i + 1].pos - a, e2 = verts[i + 2].pos - a;
        Vec h = Vec::crossProduct(d, e2);
        float det = Vec::dotProduct(e1, h);
        if (std::abs(det) < 1e-10f)
            continue;
        float u = Vec::dotProduct(o - a, h) / det;
        if (u < 0 || u > 1)
            continue;
        Vec q = Vec::crossProduct(o - a, e1);
        float v = Vec::dotProduct(d, q) / det;
        if (v < 0 || u + v > 1)
            continue;
        float dist = Vec::dotProduct(e2, q) / det;
        if (dist > 0)
            t = qMin(t, dist);
    }
    return t;
}

Vec Camera::forward() const {
    float h = qDegreesToRadians(yaw), v = qDegreesToRadians(pitch);
    return {-std::sin(h) * std::cos(v), -std::sin(v), -std::cos(h) * std::cos(v)};
}
Vec Camera::right() const {
    return Vec::crossProduct(forward(), {0, 1, 0}).normalized();
}
Vec Camera::up() const {
    return Vec::crossProduct(right(), forward()).normalized();
}
Vec Camera::eye() const {
    return pivot - forward() * distance;
}
Mat Camera::matrix() const {
    Mat vp;
    vp.perspective(fov, float(area.width()) / qMax(1, area.height()), qBound(.04f, distance / 2500.f, 1.f),
                   qMax(6000.f, distance * 6.f));
    vp.lookAt(eye(), pivot, {0, 1, 0});
    return vp;
}
Ray Camera::ray(QPointF screen) const {
    float k = 2 * std::tan(qDegreesToRadians(fov * .5f)) / qMax(1, area.height());
    Vec dir = forward() + right() * float(screen.x() - area.width() * .5) * k +
              up() * float(area.height() * .5 - screen.y()) * k;
    return {eye(), dir.normalized()};
}
QPointF Camera::project(Vec point, bool *visible) const {
    Vec q = point - eye();
    float d = Vec::dotProduct(q, forward());
    if (visible)
        *visible = d > .04;
    float k = area.height() * .5f / (std::tan(qDegreesToRadians(fov * .5f)) * qMax(d, .001f));
    return {area.width() * .5 + Vec::dotProduct(q, right()) * k,
            area.height() * .5 - Vec::dotProduct(q, up()) * k};
}
float Camera::unitsPerPixel(Vec p) const {
    return qMax(.001f, Vec::dotProduct(p - eye(), forward())) * 2 * std::tan(qDegreesToRadians(fov * .5f)) /
           qMax(1, area.height());
}
void Camera::fit(Bounds b) {
    if (!b.valid())
        return;
    pivot = b.center();
    distance = qBound(2.f,
                      b.size().length() * 0.72f / std::tan(qDegreesToRadians(fov * .5f)) *
                          qMax(1.f, area.height() / float(qMax(1, area.width()))),
                      15000.f);
}

QVector<Part> avatar(Vec origin, float heading, float walk, bool running) {
    QVector<Part> out;
    Mat base;
    base.translate(origin);
    base.rotate(heading, 0, 1, 0);
    auto limb = [&](Vec anchor, Vec scale, const char *color, float angle = 0.f, bool joint = false) {
        Part part;
        part.frame = base;
        part.frame.translate(anchor);
        part.frame.rotate(angle, 1, 0, 0);
        if (joint)
            part.frame.translate(0, -scale.y() * .5f, 0);
        part.size = scale;
        part.color = QColor(color);
        out.append(part);
    };
    float swing = running ? std::sin(walk) * 31 : 0;
    limb({0, .43, 0}, {1.78, 1.94, .96}, "#2c75b7");
    limb({0, 1.98, 0}, {1.26, 1.08, 1.09}, "#ffcb86");
    limb({0, 2.44, 0}, {1.36, .27, 1.17}, "#392f31");
    for (int side : {-1, 1}) {
        limb({.25f * side, 2, -.55}, {.1, .15, .035}, "#302931");
        limb({1.22f * side, 1.34, 0}, {.60, 1.88, .84}, "#ffcb86", swing * side, true);
        limb({.45f * side, -.52, 0}, {.84, 1.98, .86}, "#364663", -swing * side, true);
    }
    return out;
}
