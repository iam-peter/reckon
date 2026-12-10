#pragma once

#include "core/Calculator.h"

#include <QColor>
#include <QFont>
#include <QHash>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QSet>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <optional>

// The calculator's vectors and matrices as geometry, the way GeoGebra
// shows them: vectors of two or three elements as arrows from the
// origin, and 2×2 and 3×3 matrices as the maps they are, the grid and
// the unit square or cube carried along, their columns as arrows and
// their eigenvectors as lines. In 2D drag pans and the wheel zooms; in
// 3D drag turns the view. Dragging the tip of an arrow whose variable is
// plain numbers, v = [2, 1], changes the variable, and whatever depends
// on it follows; in 3D the tip moves in the plane facing the viewer.
// Constructions over the vectors are drawn too: point(p), line(p, q),
// plane(p, q, r), span(u) and span(u, w).
class AlgebraView : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(Calculator *calculator READ calculator WRITE setCalculator NOTIFY calculatorChanged)
    // Each vector and matrix there is to show, as maps: name, text, kind
    // ("vector" or "matrix"), size (2 or 3), color, shown, plain (may be
    // dragged), drawn (in the current view) and info.
    Q_PROPERTY(QVariantList objects READ objects NOTIFY objectsChanged)
    // "auto", "2d" or "3d"; auto is 3D when something shown has three
    // dimensions.
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY modeChanged)
    Q_PROPERTY(bool threeD READ threeD NOTIFY viewChanged)
    Q_PROPERTY(double azimuth READ azimuth NOTIFY viewChanged)
    Q_PROPERTY(double elevation READ elevation NOTIFY viewChanged)
    // The middle of the 2D view and how many pixels a unit is.
    Q_PROPERTY(double centerX READ centerX NOTIFY viewChanged)
    Q_PROPERTY(double centerY READ centerY NOTIFY viewChanged)
    Q_PROPERTY(double scale READ scale NOTIFY viewChanged)
    Q_PROPERTY(bool showGrid MEMBER m_showGrid NOTIFY styleChanged)
    Q_PROPERTY(QList<QColor> colors MEMBER m_colors NOTIFY styleChanged)
    Q_PROPERTY(QColor backgroundColor MEMBER m_backgroundColor NOTIFY styleChanged)
    Q_PROPERTY(QColor gridColor MEMBER m_gridColor NOTIFY styleChanged)
    Q_PROPERTY(QColor axisColor MEMBER m_axisColor NOTIFY styleChanged)
    Q_PROPERTY(QColor textColor MEMBER m_textColor NOTIFY styleChanged)
    Q_PROPERTY(QFont font MEMBER m_font NOTIFY styleChanged)
    // point(p), line(p, q) and so on, each drawn after the variables and
    // listed with them, as kind "construction".
    Q_PROPERTY(QStringList constructions READ constructions WRITE setConstructions NOTIFY constructionsChanged)
    // The names of what is hidden, vectors, matrices and constructions,
    // to keep for the next time.
    Q_PROPERTY(QStringList hidden READ hidden WRITE setHidden NOTIFY hiddenChanged)
    // A click on the canvas, not on a tip, makes a new vector there.
    Q_PROPERTY(bool addMode MEMBER m_addMode NOTIFY addModeChanged)

public:
    explicit AlgebraView(QQuickItem *parent = nullptr);

    Calculator *calculator() const { return m_calculator; }
    void setCalculator(Calculator *calculator);
    QVariantList objects() const { return m_objectList; }
    QString mode() const { return m_mode; }
    void setMode(const QString &mode);
    bool threeD() const;
    double azimuth() const { return m_azimuth; }
    double elevation() const { return m_elevation; }
    double centerX() const { return m_center.x(); }
    double centerY() const { return m_center.y(); }
    double scale() const { return m_scale; }
    QStringList constructions() const { return m_constructionTexts; }
    void setConstructions(const QStringList &constructions);
    QStringList hidden() const;
    void setHidden(const QStringList &hidden);

    // Whether the text is a construction, line(p, q) say, rather than
    // something for the calculator.
    Q_INVOKABLE bool isConstruction(const QString &text) const;
    // What is wrong with a construction, empty when nothing is.
    Q_INVOKABLE QString constructionError(const QString &text) const;

    Q_INVOKABLE void setShown(const QString &name, bool shown);
    // Fits what is shown, and in 3D looks from the standard angle again.
    Q_INVOKABLE void resetView();
    Q_INVOKABLE void zoomIn();
    Q_INVOKABLE void zoomOut();
    // Where a point of the plane, or of space, is on the item.
    Q_INVOKABLE QPointF toPixel(double x, double y, double z = 0) const;

    void paint(QPainter *painter) override;

signals:
    void calculatorChanged();
    void objectsChanged();
    void modeChanged();
    void viewChanged();
    void styleChanged();
    void constructionsChanged();
    void hiddenChanged();
    // Changed here, by a drag or an eye clicked, rather than set: to save.
    void constructionsEdited();
    void hiddenEdited();
    void addModeChanged();
    // A vector made by a click in add mode.
    void vectorAdded(const QString &name);

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;

private:
    struct Object
    {
        QString name;
        Value value;
        bool matrix = false;
        int size = 2; // 2 or 3
        QColor color;
        bool shown = true;
        bool plain = false;
    };
    using Point = std::array<double, 3>;
    // A point of a construction that a drag moves: a vector written out
    // in it, or a plain variable it names.
    struct Handle
    {
        int argument = 0;
        QString variable; // empty: the text of the argument is written again
        Point point{};
    };
    struct Construction
    {
        QString text;
        QString name; // P of P = point(…), which other constructions use
        QString call; // as typed: intersect, midpoint, …
        QStringList arguments;
        QString kind; // what is drawn: point, line, plane or span
        QList<Point> points;
        QList<Handle> handles;
        int size = 2;
        QColor color;
        bool shown = true;
        QString error;
        QString info;
    };
    // An arrow tip that can be hovered or dragged: a vector, or a
    // matrix' column.
    struct Tip
    {
        QString name;
        int column = -1; // the matrix column, -1 for a vector
        // A construction's handle: which construction, and which of its
        // handles.
        int construction = -1;
        int handle = -1;
        double point[3] = {0, 0, 0};
        QColor color;
        bool plain = false;
    };

    void scheduleRefresh();
    void refresh();
    QList<Tip> tips() const;
    std::optional<Tip> tipAt(QPointF pixel) const;
    QPointF fromPixel(QPointF pixel) const;
    void zoomAt(double factor, QPointF pixel);
    void fit();
    double gridStep() const;
    void drag(const Tip &tip, QPointF pixel);
    // Pixels per unit in 3D.
    double scale3D() const;
    // The construction of the text, with the named ones before it.
    Construction build(const QString &text, const QList<Construction> &before) const;
    // A new vector where the pixel is, in 3D in the plane facing the
    // viewer through the origin.
    void addVectorAt(QPointF pixel);
    void paintConstructions(QPainter *painter, bool space);
    void paintEigenlines3D(QPainter *painter, const Object &object);

    void paint2D(QPainter *painter);
    void paint3D(QPainter *painter);
    void paintArrow(QPainter *painter, QPointF from, QPointF to, const QColor &color, qreal width) const;
    void paintLabel(QPainter *painter, QPointF at, QPointF away, const QString &text, const QColor &color) const;
    void paintHover(QPainter *painter);

    QPointer<Calculator> m_calculator;
    QList<Object> m_objects;
    QStringList m_constructionTexts;
    QList<Construction> m_constructions;
    bool m_addMode = false;
    QVariantList m_objectList;
    QHash<QString, int> m_colorIndex;
    QSet<QString> m_hidden;
    bool m_refreshPending = false;
    QString m_mode = QStringLiteral("auto");

    // 2D: the point in the middle and pixels per unit.
    QPointF m_center;
    double m_scale = 50;
    bool m_fitted = false;
    // 3D: the angles in degrees, how far out the axes go, and the zoom.
    double m_azimuth = -37.5;
    double m_elevation = 30;
    double m_extent = 1;
    double m_zoom3D = 1;

    enum class Gesture { None, Pan, Rotate, Drag };
    Gesture m_gesture = Gesture::None;
    QPointF m_pressPos;
    QPointF m_pressCenter;
    double m_pressAzimuth = 0;
    double m_pressElevation = 0;
    Tip m_dragged;
    // Where the dragged tip was when the drag began.
    double m_pressPoint[3] = {0, 0, 0};
    bool m_hovering = false;
    QPointF m_hoverPos;

    bool m_showGrid = true;
    QList<QColor> m_colors;
    QColor m_backgroundColor = Qt::white;
    QColor m_gridColor = QColor(0xe0, 0xe0, 0xe0);
    QColor m_axisColor = QColor(0x60, 0x60, 0x60);
    QColor m_textColor = QColor(0x30, 0x30, 0x30);
    QFont m_font;
};
