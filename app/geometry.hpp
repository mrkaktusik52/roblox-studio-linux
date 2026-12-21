#pragma once
#include "common.hpp"
#include <QVector>
#include <limits>

enum class Primitive { Box, Sphere, Cylinder, Wedge, Corner, Count };
struct Part {
    QString id, name;
    Mat frame;
    Vec size{1, 1, 1};
    QColor color{Qt::gray};
    Primitive shape = Primitive::Box;
    QString material;
    float alpha = 1, reflectance = 0;
    bool anchored = false, locked = false, shadow = true, spawn = false, floor = false;
    Vec position() const { return frame.column(3).toVector3D(); }
    Mat model() const {
        auto m = frame;
        m.scale(size);
        return m;
    }
    static Part fromNode(const Object &node);
};

struct Vertex {
    Vec pos, normal;
};
using Mesh = QVector<Vertex>;
const Mesh &mesh(Primitive primitive);

struct Bounds {
    Vec low{1e20f, 1e20f, 1e20f}, high{-1e20f, -1e20f, -1e20f};
    bool valid() const { return low.x() <= high.x(); }
    Vec center() const { return (high + low) * 0.5f; }
    Vec size() const { return high - low; }
    void include(const Part &part);
};

struct Ray {
    Vec origin, direction;
    Vec at(float t) const { return origin + direction * t; }
    float hit(const Part &part) const;
    float plane(Vec through, Vec normal) const;
};

struct Camera {
    Vec pivot{0, 2, 0};
    float yaw = 32, pitch = 23, distance = 34;
    float fov = 55;
    QSize area{1000, 700};
    Vec forward() const;
    Vec right() const;
    Vec up() const;
    Vec eye() const;
    Mat matrix() const;
    Ray ray(QPointF screen) const;
    QPointF project(Vec point, bool *visible = nullptr) const;
    float unitsPerPixel(Vec point) const;
    void fit(Bounds bounds);
};

QVector<Part> avatar(Vec origin, float heading, float walk, bool running);
