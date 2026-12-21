#include "renderer.hpp"
#include <QTime>
#include <QtMath>
#include <algorithm>
#include <cstring>

namespace {
constexpr int ShadowSize = 2048;
float materialIndex(const QString &mat) {
    static const QHash<QString, float> map = {
        {"Neon", 1},   {"Wood", 2},       {"WoodPlanks", 2},   {"Brick", 3},         {"Cobblestone", 3},
        {"Grass", 4},  {"LeafyGrass", 4}, {"Ground", 4},       {"Sand", 4},          {"Rock", 4},
        {"Slate", 4},  {"Metal", 5},      {"DiamondPlate", 5}, {"CorrodedMetal", 5}, {"Foil", 5},
        {"Glass", 6},  {"Ice", 6},        {"Concrete", 7},     {"Asphalt", 7},       {"Water", 8},
        {"Glacier", 8}};
    return map.value(mat, 0);
}
Vec rgb(QColor c) {
    return Vec(c.redF(), c.greenF(), c.blueF());
}
} // namespace
void SceneView::add(const Part &p) {
    if (!p.id.isEmpty())
        indices[p.id] = int(parts.size());
    parts.append(p);
    baseplate |= p.floor;
}

void SceneView::assign(const Array &nodes, bool playing) {
    indices.clear();
    parts.clear();
    parents.clear();
    gui.clear();
    guiOrder.clear();
    baseplate = false;
    lighting = Lighting();
    QSet<QString> hidden, hiddenGui;
    for (const auto &value : nodes) {
        const auto n = value.toObject();
        auto id = n["id"].toString(), type = n["class"].toString(), parent = n["parent"].toString();
        parents[id] = parent;
        if (hidden.contains(parent) || type == "ReplicatedStorage" || type == "ServerStorage" ||
            type == "StarterPack" || type == "StarterGui" || type == "StarterPlayer" || type == "Players" ||
            type == "ServerScriptService" || type == "Lighting" || type == "ReplicatedFirst")
            hidden.insert(id);
        if (hiddenGui.contains(parent) || (playing ? type == "StarterGui" : type == "PlayerGui") ||
            type == "ServerStorage" || type == "ReplicatedStorage")
            hiddenGui.insert(id);
        if (n.contains("ui") && !hiddenGui.contains(id)) {
            gui[id] = n;
            guiOrder.append(id);
        }
        if (n.contains("part") && !hidden.contains(id) && type != "Terrain") {
            auto part = Part::fromNode(n);
            if (part.size.x() > 0 && part.size.y() > 0 && part.size.z() > 0)
                add(part);
        }
        if (!n.contains("light"))
            continue;
        auto light = n["light"].toObject();
        if (type == "Lighting") {
            const auto time = QTime::fromString(light["TimeOfDay"].toString(), "HH:mm:ss");
            const auto hour = time.isValid() ? time.hour() + time.minute() / 60.f : 14.f;
            const float angle = qDegreesToRadians((hour - 6.f) * 15.f);
            lighting.sun = Vec(std::cos(angle), qMax(.1f, std::sin(angle)), .36f).normalized();
            lighting.daylight = qBound(.12f, .4f + std::sin(angle), 1.f);
            lighting.brightness =
                qBound(.0f, float(light["Brightness"].toDouble(2)) * .5f, 4.f) * lighting.daylight;
            auto tint = rgb(QColor(light["OutdoorAmbient"].toString("#808080")));
            lighting.ambient = (Vec(.55, .55, .55) + tint * .70f) * (.38f + .62f * lighting.daylight);
        } else if (indices.contains(parent) && light["Enabled"].toBool(true) && lighting.points.size() < 8) {
            Vec pos = parts[indices[parent]].position();
            lighting.points.append(QVector4D(pos, qMax(.1f, float(light["Range"].toDouble(8)))));
            lighting.tints.append(rgb(QColor(light["Color"].toString("#ffffff"))) *
                                  light["Brightness"].toDouble(1));
        }
    }
}

void SceneView::select(const QStringList &ids) {
    selected = QSet<QString>(ids.begin(), ids.end());
    if (selected.isEmpty())
        return;
    for (const auto &p : parts) {
        QString current = p.id;
        while (!current.isEmpty()) {
            if (selected.contains(current)) {
                selected.insert(p.id);
                break;
            }
            current = parents.value(current);
        }
    }
}
Bounds SceneView::bounds(bool selectionOnly) const {
    Bounds b;
    for (const auto &p : parts) {
        if (selectionOnly ? !selected.contains(p.id)
                          : (p.floor || p.alpha <= 0.01f || p.size.length() > 2048))
            continue;
        b.include(p);
    }
    return b;
}

bool Renderer::init() {
    if (!initializeOpenGLFunctions()) {
        error = "OpenGL 3.3 core is required.";
        return false;
    }
    if (!world.addShaderFromSourceFile(QOpenGLShader::Vertex, ":/shaders/world.vert") ||
        !world.addShaderFromSourceFile(QOpenGLShader::Fragment, ":/shaders/world.frag") || !world.link()) {
        error = world.log();
        return false;
    }
    if (!sky.addShaderFromSourceFile(QOpenGLShader::Vertex, ":/shaders/sky.vert") ||
        !sky.addShaderFromSourceFile(QOpenGLShader::Fragment, ":/shaders/sky.frag") || !sky.link()) {
        error = sky.log();
        return false;
    }
    if (!depth.addShaderFromSourceCode(
            QOpenGLShader::Vertex,
            "#version 330 core\nlayout(location=0) in vec3 p;layout(location=2) in mat4 model;"
            "uniform mat4 lightSpace;void main(){gl_Position=lightSpace*model*vec4(p,1.);}") ||
        !depth.addShaderFromSourceCode(QOpenGLShader::Fragment, "#version 330 core\nvoid main(){}") ||
        !depth.link()) {
        error = depth.log();
        return false;
    }
    glGenVertexArrays(1, &emptyVao);
    for (size_t i = 0; i < batches.size(); ++i) {
        auto &b = batches[i];
        const auto &vertices = mesh(Primitive(i));
        b.count = int(vertices.size());
        glGenVertexArrays(1, &b.vao);
        glBindVertexArray(b.vao);
        glGenBuffers(1, &b.vertices);
        glBindBuffer(GL_ARRAY_BUFFER, b.vertices);
        glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(Vertex), vertices.data(), GL_STATIC_DRAW);
        for (int j = 0; j < 2; ++j) {
            glEnableVertexAttribArray(j);
            glVertexAttribPointer(j, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                                  reinterpret_cast<void *>(j * sizeof(Vec)));
        }
        glGenBuffers(1, &b.instances);
        glBindBuffer(GL_ARRAY_BUFFER, b.instances);
        for (int j = 0; j < 6; ++j) {
            glEnableVertexAttribArray(j + 2);
            glVertexAttribPointer(j + 2, 4, GL_FLOAT, GL_FALSE, sizeof(Instance),
                                  reinterpret_cast<void *>(j * 4 * sizeof(float)));
            glVertexAttribDivisor(j + 2, 1);
        }
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glGenFramebuffers(1, &shadowFbo);
    glGenTextures(1, &shadowMap);
    glBindTexture(GL_TEXTURE_2D, shadowMap);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, ShadowSize, ShadowSize, 0, GL_DEPTH_COMPONENT,
                 GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowMap, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    depthValid = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    initialized = true;
    return true;
}

void Renderer::draw(Primitive shape, const QVector<Instance> &data) {
    if (data.isEmpty())
        return;
    const auto &b = batches.at(int(shape));
    glBindVertexArray(b.vao);
    glBindBuffer(GL_ARRAY_BUFFER, b.instances);
    glBufferData(GL_ARRAY_BUFFER, sizeof(Instance) * data.size(), data.constData(), GL_STREAM_DRAW);
    glDrawArraysInstanced(GL_TRIANGLES, 0, b.count, data.size());
}

void Renderer::renderParts(const SceneView &scene, Vec camera, bool shadows) {
    std::array<QVector<Instance>, int(Primitive::Count)> groups;
    QVector<std::pair<float, const Part *>> transparent;
    auto gpuData = [&](const Part &p) {
        Instance g;
        auto model = p.model();
        std::memcpy(g.model, model.constData(), sizeof(g.model));
        g.color[0] = p.color.redF();
        g.color[1] = p.color.greenF();
        g.color[2] = p.color.blueF();
        g.color[3] = p.alpha;
        g.properties[0] = materialIndex(p.material);
        g.properties[1] = p.reflectance;
        g.properties[2] = p.spawn ? 2.f : (p.floor ? 1.f : 0.f);
        g.properties[3] = scene.selected.contains(p.id) ? 1.f : 0.f;
        return g;
    };
    for (const auto &p : scene.parts) {
        if (p.alpha <= .005f || (shadows && (!p.shadow || p.alpha < .5f || p.floor)))
            continue;
        if (!shadows && p.alpha < .999f) {
            transparent.append({(p.position() - camera).lengthSquared(), &p});
        } else
            groups.at(int(p.shape)).append(gpuData(p));
    }
    for (size_t i = 0; i < groups.size(); ++i)
        draw(Primitive(i), groups[i]);
    if (!transparent.isEmpty()) {
        std::sort(transparent.begin(), transparent.end(), [](auto a, auto b) { return a.first > b.first; });
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        glEnable(GL_CULL_FACE);
        for (auto pair : transparent)
            draw(pair.second->shape, {gpuData(*pair.second)});
        glDisable(GL_CULL_FACE);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void Renderer::render(const SceneView &scene, const Camera &cam, QSize physicalSize, GLuint framebuffer) {
    if (!initialized)
        return;
    const auto &light = scene.lighting;
    Mat vp = cam.matrix(), lightSpace;
    const float r = qBound(30.f, cam.distance * 1.35f, 650.f);
    lightSpace.ortho(-r, r, -r, r, .1f, 6 * r);
    lightSpace.lookAt(cam.pivot + light.sun * 3 * r, cam.pivot, {0, 1, 0});
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    if (scene.shadows && depthValid) {
        glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo);
        glViewport(0, 0, ShadowSize, ShadowSize);
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(1.8f, 1.5f);
        depth.bind();
        depth.setUniformValue("lightSpace", lightSpace);
        renderParts(scene, cam.eye(), true);
        depth.release();
        glDisable(GL_POLYGON_OFFSET_FILL);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glViewport(0, 0, physicalSize.width(), physicalSize.height());
    glClearColor(.47f, .67f, .92f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST);
    sky.bind();
    sky.setUniformValue("camera", cam.eye());
    sky.setUniformValue("inverseVP", vp.inverted());
    sky.setUniformValue("sun", light.sun);
    sky.setUniformValue("daylight", light.daylight);
    sky.setUniformValue("ground", !scene.baseplate);
    sky.setUniformValue("showGrid", scene.grid);
    glBindVertexArray(emptyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    sky.release();
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_MULTISAMPLE);
    world.bind();
    world.setUniformValue("viewProjection", vp);
    world.setUniformValue("lightSpace", lightSpace);
    world.setUniformValue("camera", cam.eye());
    world.setUniformValue("sun", light.sun);
    world.setUniformValue("ambient", light.ambient);
    world.setUniformValue("brightness", light.brightness);
    world.setUniformValue("showGrid", scene.grid);
    world.setUniformValue("useShadows", scene.shadows && depthValid);
    world.setUniformValue("lightCount", int(light.points.size()));
    if (!light.points.isEmpty()) {
        world.setUniformValueArray("lights", light.points.constData(), light.points.size());
        world.setUniformValueArray("tints", light.tints.constData(), light.tints.size());
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, shadowMap);
    world.setUniformValue("depthMap", 0);
    renderParts(scene, cam.eye(), false);
    glBindTexture(GL_TEXTURE_2D, 0);
    world.release();
    glDisable(GL_DEPTH_TEST);
}

void Renderer::release() {
    if (!initialized)
        return;
    for (auto &b : batches) {
        glDeleteBuffers(1, &b.vertices);
        glDeleteBuffers(1, &b.instances);
        glDeleteVertexArrays(1, &b.vao);
    }
    glDeleteVertexArrays(1, &emptyVao);
    glDeleteTextures(1, &shadowMap);
    glDeleteFramebuffers(1, &shadowFbo);
    initialized = false;
}
