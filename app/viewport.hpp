#pragma once
#include "renderer.hpp"
#include <QOpenGLWidget>
#include <QTimer>
#include <optional>

class Viewport : public QOpenGLWidget {
    Q_OBJECT
  public:
    enum Tool { Select, Move, Scale, Rotate };
    explicit Viewport(QWidget *parent = nullptr);
    ~Viewport() override;
    Tool tool = Select;
    float moveSnap = 1, angleSnap = 15;
    bool localSpace = false, showUi = true;
    SceneView scene;
    Camera camera;
    void setDocument(const Array &nodes, const QStringList &selection, bool reset = false);
    void setSelection(const QStringList &selection);
    void setFrame(const Object &frame);
    void setPlaying(bool on);
    Object takeInput();
    void focusSelection();
    void focusId(const QString &id);
    Vec insertionPosition() const;
    void setTool(Tool t);
    bool graphicsReady() const;
    QString graphicsError() const;
    bool isDragging() const { return drag.has_value(); }

  signals:
    void selectionRequested(const QStringList &ids);
    void editRequested(const Array &operations);
    void menuRequested(QPoint global);
    void toolRequested(int index);
    void cameraChanged();

  protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;

  private:
    struct Handle {
        int id;
        QPolygonF path;
        QColor color;
    };
    struct Drag {
        int handle = -1;
        Vec center, axis;
        QPointF start, screenVector;
        float length = 0, value = 0;
        QVector<Part> before;
        QString gui;
        Array uiValue;
        bool resizeUi = false;
    };
    Renderer renderer;
    QStringList selected;
    QString hovered, pendingClick;
    int hotHandle = -1;
    QPointF last, down;
    bool right = false, pan = false, orbit = false, boxSelect = false, playing = false, playerMode = false;
    bool jump = false, started = false;
    float heading = 0, walk = 0;
    QHash<QString, QRectF> uiBounds;
    QSet<int> held;
    Object keyChanges;
    std::optional<Drag> drag;
    QTimer navigation;
    QElapsedTimer step;
    Camera savedCamera;
    QVector<Handle> handles() const;
    int hitHandle(QPointF p) const;
    QString pick(QPointF pos, bool ui = true) const;
    bool alignCamera(QPointF p);
    void drawAxes(QPainter &p);
    void drawGizmos(QPainter &p);
    void drawGui(QPainter &p);
    void drawBounds(QPainter &p, const Part &part, QColor color);
    void startDrag(QPointF start, int handle);
    void updateDrag(QPointF pos, bool bypassSnap);
    void finishDrag(bool cancel);
    void navigate();
    void keyEvent(QKeyEvent *e, bool pressed);
    QVector3D axis(int index) const;
    void cleanup();
};
