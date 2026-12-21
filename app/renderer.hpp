#pragma once
#include "geometry.hpp"
#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLShaderProgram>
#include <QSet>
#include <array>

struct Lighting {
    Vec sun{-.46f, .81f, .36f}, ambient{.92f, .92f, .92f};
    float brightness = 1, daylight = 1;
    QVector<QVector4D> points;
    QVector<Vec> tints;
};

struct SceneView {
    QVector<Part> parts;
    QHash<QString, int> indices;
    QHash<QString, QString> parents;
    QHash<QString, Object> gui;
    QVector<QString> guiOrder;
    QSet<QString> selected;
    Lighting lighting;
    bool baseplate = false, grid = true, shadows = true;
    void assign(const Array &nodes, bool playing = false);
    void select(const QStringList &ids);
    Bounds bounds(bool selectionOnly) const;
    void add(const Part &p);
};

class Renderer : protected QOpenGLFunctions_3_3_Core {
    struct Batch {
        GLuint vao = 0, vertices = 0, instances = 0;
        int count = 0;
    };
    struct Instance {
        float model[16];
        float color[4];
        float properties[4];
    };
    std::array<Batch, int(Primitive::Count)> batches;
    QOpenGLShaderProgram world, depth, sky;
    GLuint shadowFbo = 0, shadowMap = 0, emptyVao = 0;
    bool initialized = false, depthValid = false;
    void draw(Primitive shape, const QVector<Instance> &data);
    void renderParts(const SceneView &scene, Vec camera, bool shadows);

  public:
    QString error;
    bool init();
    void render(const SceneView &scene, const Camera &camera, QSize physicalSize, GLuint framebuffer);
    void release();
};
