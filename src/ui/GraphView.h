#pragma once

#include "core/Calculator.h"
#include "core/Expression.h"
#include "core/Axes.h"
#include "core/CurveShape.h"

#include <QColor>
#include <QImage>
#include <QRegion>
#include <QFont>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QStringList>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <limits>

// Plots y = f(x) for a list of expressions in x against the calculator's
// variables and functions: a grid with labelled axes, the way Grapher
// drew them. Drag pans, the wheel zooms at the pointer, a double click
// goes back to the standard view, and while the pointer is over it the
// values of every curve at that x are shown.
//
// With axes of a script's figure it also draws what the script plotted:
// lines, steps, stems, bars, areas and scattered markers with MATLAB's
// styles, on linear, log or polar axes, and the view fits the data
// unless the script set limits.
class GraphView : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(Calculator *calculator READ calculator WRITE setCalculator NOTIFY calculatorChanged)
    // Maps with expression, color and visible.
    Q_PROPERTY(QVariantList curves READ curves WRITE setCurves NOTIFY curvesChanged)
    // Drawn after the curves.
    Q_PROPERTY(Axes *axes READ axes WRITE setAxes NOTIFY axesChanged)
    // Colors in turn for the axes' series that have none.
    Q_PROPERTY(QList<QColor> seriesColors READ seriesColors WRITE setSeriesColors NOTIFY seriesColorsChanged)
    Q_PROPERTY(qreal xMin READ xMin NOTIFY rangeChanged)
    Q_PROPERTY(qreal xMax READ xMax NOTIFY rangeChanged)
    Q_PROPERTY(qreal yMin READ yMin NOTIFY rangeChanged)
    Q_PROPERTY(qreal yMax READ yMax NOTIFY rangeChanged)
    // The distance between ticks, in units: 1, 2 or 5 times a power of
    // ten; on a log axis spanning decades, in decades.
    Q_PROPERTY(qreal xStep READ xStep NOTIFY rangeChanged)
    Q_PROPERTY(qreal yStep READ yStep NOTIFY rangeChanged)
    Q_PROPERTY(bool xLog READ xLog NOTIFY rangeChanged)
    Q_PROPERTY(bool yLog READ yLog NOTIFY rangeChanged)
    Q_PROPERTY(bool polar READ polar NOTIFY rangeChanged)
    // y downwards, as images and axis("ij") have it.
    Q_PROPERTY(bool yReverse READ yReverse NOTIFY rangeChanged)
    // 3D axes, the box they show along z, and where they are seen from,
    // which dragging turns.
    Q_PROPERTY(bool threeD READ threeD NOTIFY rangeChanged)
    Q_PROPERTY(qreal zMin READ zMin NOTIFY rangeChanged)
    Q_PROPERTY(qreal zMax READ zMax NOTIFY rangeChanged)
    Q_PROPERTY(qreal azimuth READ azimuth NOTIFY rangeChanged)
    Q_PROPERTY(qreal elevation READ elevation NOTIFY rangeChanged)
    Q_PROPERTY(bool showGrid MEMBER m_showGrid NOTIFY styleChanged)
    // Zeros, maxima and minima of y = f(x) curves and where they cross,
    // marked in the view.
    Q_PROPERTY(bool showPoints MEMBER m_showPoints NOTIFY styleChanged)
    Q_PROPERTY(QColor backgroundColor MEMBER m_backgroundColor NOTIFY styleChanged)
    Q_PROPERTY(QColor gridColor MEMBER m_gridColor NOTIFY styleChanged)
    Q_PROPERTY(QColor axisColor MEMBER m_axisColor NOTIFY styleChanged)
    Q_PROPERTY(QColor textColor MEMBER m_textColor NOTIFY styleChanged)
    Q_PROPERTY(QFont font MEMBER m_font NOTIFY styleChanged)
    // One entry per curve, then per series of the axes: what is wrong
    // with its expression, or empty.
    Q_PROPERTY(QStringList errors READ errors NOTIFY errorsChanged)
    // One entry per curve: "function", "parametric", "polar" or
    // "implicit", as its expression is written.
    Q_PROPERTY(QStringList shapes READ shapes NOTIFY errorsChanged)
    // Counts up each time the curves are evaluated anew, for what shows
    // their values.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(bool hovering READ hovering NOTIFY hoverChanged)
    Q_PROPERTY(qreal hoverX READ hoverX NOTIFY hoverChanged)

public:
    explicit GraphView(QQuickItem *parent = nullptr);

    Calculator *calculator() const { return m_calculator; }
    void setCalculator(Calculator *calculator);
    QVariantList curves() const { return m_curves; }
    void setCurves(const QVariantList &curves);
    Axes *axes() const { return m_axes; }
    void setAxes(Axes *axes);
    QList<QColor> seriesColors() const { return m_seriesColors; }
    void setSeriesColors(const QList<QColor> &colors);
    qreal xMin() const { return m_xMin; }
    qreal xMax() const { return m_xMax; }
    qreal yMin() const { return m_yMin; }
    qreal yMax() const { return m_yMax; }
    qreal xStep() const;
    qreal yStep() const;
    bool xLog() const { return m_xLog; }
    bool yLog() const { return m_yLog; }
    bool polar() const { return m_polar; }
    bool yReverse() const { return m_yReverse; }
    bool threeD() const { return m_threeD; }
    qreal zMin() const { return m_zMin; }
    qreal zMax() const { return m_zMax; }
    qreal azimuth() const { return m_azimuth; }
    qreal elevation() const { return m_elevation; }
    QStringList errors() const { return m_errors; }
    QStringList shapes() const { return m_shapes; }
    int revision() const { return m_revision; }
    bool hovering() const { return m_hovering; }
    qreal hoverX() const { return m_hoverX; }

    Q_INVOKABLE void setRange(qreal xMin, qreal xMax, qreal yMin, qreal yMax);
    // -10..10 across, the same scale up and down; for axes, the view
    // that fits their data.
    Q_INVOKABLE void resetView();
    Q_INVOKABLE void zoomIn();
    Q_INVOKABLE void zoomOut();
    // The curves sampled anew, after the variables they use changed.
    Q_INVOKABLE void refresh();
    // The value of every curve at `x`, NaN where there is none; series of
    // data have none.
    Q_INVOKABLE QVariantList valuesAt(qreal x) const;
    // A table of values of the visible curves y = f(x): x from `start`
    // in `count` steps of `step`, both expressions such as pi/4. A map
    // with "columns", the curves' indexes, "rows", each x and its values
    // as text to six digits, and "error".
    Q_INVOKABLE QVariantMap table(const QString &start, const QString &step, int count) const;
    // The same table as text, a row a line: tabs between the values to
    // paste into a spreadsheet, or commas for a CSV file, with all the
    // digits a double has.
    Q_INVOKABLE QString tableText(const QString &start, const QString &step, int count,
                                  const QString &separator) const;
    // Writes it as CSV; the error, or nothing when it worked.
    Q_INVOKABLE QString saveTable(const QUrl &file, const QString &start, const QString &step, int count) const;

    void paint(QPainter *painter) override;
    // The marked points as {kind, x, y}, for tests and the like.
    Q_INVOKABLE QVariantList points() const;

signals:
    void calculatorChanged();
    void curvesChanged();
    void axesChanged();
    void seriesColorsChanged();
    void rangeChanged();
    void styleChanged();
    void errorsChanged();
    void revisionChanged();
    void hoverChanged();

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
    static constexpr qreal None = std::numeric_limits<qreal>::quiet_NaN();

    struct Curve
    {
        Axes::Kind kind = Axes::Kind::Line;
        QString expression;
        QString text; // as typed: x^2 + y^2 = 4
        ExprPtr expr;
        QString error;
        // A series of data instead of an expression.
        bool data = false;
        QList<QPointF> points;
        // Where an expression is drawn; NaN for all of the view.
        qreal from = None;
        qreal to = None;
        // A parametric or polar curve's x(t) and y(t), or r(θ), the names
        // they take and how far the parameter goes.
        QList<ExprPtr> parts;
        QStringList partTexts;
        QStringList parameters;
        qreal parameterFrom = None;
        qreal parameterTo = None;
        QColor color;
        Qt::PenStyle pen = Qt::SolidLine;
        qreal width = 2;
        QChar marker;
        qreal markerSize = 8;
        // Invalid: the line's color, and no fill.
        QColor markerEdge;
        QColor markerFace;
        // Filled with the marker's own color.
        bool markerFill = false;
        // Bars, areas and stems, in data units.
        QList<QRectF> bars;
        QList<double> lower;
        qreal baseline = 0;
        // Invalid: a darker face; transparent: none.
        QColor edgeColor;
        qreal faceAlpha = 1;
        // Scattered markers: each one's size in pixels and color.
        QList<qreal> sizes;
        QList<QColor> colors;
        // An image: its cells' values row by row and colors, the area it
        // covers, and whether each cell shows its value.
        QList<double> values;
        QImage image;
        QRectF extent;
        bool cellText = false;
        // Contours: their lines and bands, with a color each from the
        // colormap; the lines in `color` unless levelColors.
        QList<Axes::Shapes> lines;
        QList<QColor> lineColors;
        QList<Axes::Shapes> fills;
        QList<QColor> fillColors;
        bool levelColors = false;
        bool showText = false;
        // In 3D: z for each point; a surface's columns, how its patches
        // and edges are colored, and each point's color.
        QList<double> zs;
        qsizetype columns = 0;
        QString faceMode;
        QString edgeMode;
        QList<QColor> vertexColors;
        bool visible = true;
        // A curve of the Graph tab that is not y = f(x): a parametric or
        // polar one is sampled into `points` as data; an implicit one is
        // f(x, y) = 0, its lines found anew for each view.
        CurveShape::Kind shape = CurveShape::Function;
        ExprPtr implicit;
        mutable QList<QPolygonF> implicitLines;
        mutable QRectF implicitView;
        mutable QSize implicitSize;
        // A region: where the condition holds, shaded, and its edges,
        // implicit curves, dashed where the edge is left out.
        ExprPtr region;
        std::vector<Curve> edges;
        mutable QImage regionImage;
        // Where it is shaded, a little wider: its edges show only there.
        mutable QRegion regionClip;
        mutable QRectF regionView;
        mutable QSize regionSize;
    };

    // Of a parametric or polar curve: from where to where t or θ goes,
    // one turn unless the curve says.
    void sampleParameter(Curve &curve, const CurveShape &shape, const QVariantMap &map);
    // An implicit curve's lines in the current view.
    const QList<QPolygonF> &implicitLines(const Curve &curve) const;
    // A region's shade over the current view.
    const QImage &regionImage(const Curve &curve) const;

    void compile();
    // After the axes changed: their series, scales and the view.
    void scheduleSync();
    void syncAxes();
    bool fitting() const;
    // The view the axes' data and limits ask for.
    void fit();
    // Polar axes: the data's radius, out to a ring, around the middle.
    void fitPolar();
    // Changes the range without counting as the user's view.
    bool applyRange(qreal xMin, qreal xMax, qreal yMin, qreal yMax);
    void zoomAt(qreal factor, QPointF center);
    // Positions along an axis, logarithmic where the axis is.
    qreal tx(qreal x) const;
    qreal ty(qreal y) const;
    qreal fromTx(qreal t) const;
    qreal fromTy(qreal t) const;
    qreal toPixelX(qreal x) const;
    qreal toPixelY(qreal y) const;
    qreal fromPixelX(qreal px) const;
    qreal fromPixelY(qreal py) const;
    // In doubles for drawing, or exactly for the table.
    qreal sample(const Curve &curve, const Number &x, bool exact = false) const;
    // The values a table shows: the parameter, then a column of each
    // curve, or two for x(t) and y(t), each cell with as many values as
    // the curve has there, the ys of an implicit curve at one x.
    struct TableData
    {
        QString error;
        QString parameter;
        QStringList titles;
        QList<int> curves; // the curve of each column
        QList<qreal> keys;
        QList<QList<QList<qreal>>> cells; // row, column, values
    };
    TableData tableData(const QString &start, const QString &step, int count) const;
    // The ys where an implicit curve crosses x, inside the view.
    QList<qreal> implicitAt(const Curve &curve, qreal x) const;
    // A parametric or polar curve's values at its parameter: x and y, or r.
    QList<qreal> partsAt(const Curve &curve, const Number &t, bool exact = false) const;
    QColor ink(const QColor &color) const;
    void paintGrid(QPainter *painter);
    // `backed`: on a patch of the background, over what was drawn.
    void paintTickLabels(QPainter *painter, bool backed = false);
    void paintImage(QPainter *painter, const Curve &curve);
    void paintContours(QPainter *painter, const Curve &curve);
    void paintPolarGrid(QPainter *painter);
    // The radius polar axes show, the view's, and its rings' step.
    qreal polarRadius() const;
    qreal polarRadiusPixels() const;
    void paintCurves(QPainter *painter);
    // At `pixels`, of the points at `indices` for their own sizes and colors.
    void paintMarkers(QPainter *painter, const Curve &curve, const QList<QPointF> &pixels,
                      const QList<qsizetype> &indices);
    // Where a point of data lands, NaN off a log axis.
    QPointF toPixel(QPointF point) const;
    void paintHover(QPainter *painter);

    // 3D, in GraphView3D.cpp: the box seen from the view's angles, as a
    // unit cube or with axis equal's proportions, fitted into the item.
    struct Projection
    {
        // Across, up and towards the viewer, for each of x, y and z.
        double rows[3][3];
        double low[3];
        double span[3];
        double size[3];
        QPointF center;
        qreal scale = 1;
        // From data to the box around the middle, half a size each way.
        void toBox(const double data[3], double box[3]) const;
        QPointF toPixel(const double box[3], double *depth = nullptr) const;
        QPointF dataToPixel(double x, double y, double z, double *depth = nullptr) const;
    };
    Projection projection() const;
    void fit3D();
    void paint3D(QPainter *painter);
    void paintAxes3D(QPainter *painter, const Projection &view);
    void paintHover3D(QPainter *painter);

    Calculator *m_calculator = nullptr;
    QVariantList m_curves;
    QPointer<Axes> m_axes;
    QList<QColor> m_seriesColors;
    QList<Curve> m_compiled;
    QStringList m_errors;
    QStringList m_shapes;
    int m_revision = 0;
    qreal m_xMin = -10;
    qreal m_xMax = 10;
    qreal m_yMin = -6;
    qreal m_yMax = 6;
    bool m_xLog = false;
    bool m_yLog = false;
    bool m_polar = false;
    bool m_yReverse = false;
    bool m_threeD = false;
    qreal m_zMin = 0;
    qreal m_zMax = 1;
    qreal m_azimuth = Axes::DefaultAzimuth;
    qreal m_elevation = Axes::DefaultElevation;
    // The 3D box's size beyond what fits, from zooming.
    qreal m_zoom3D = 1;
    bool m_rotating = false;
    qreal m_dragAzimuth = 0;
    qreal m_dragElevation = 0;
    // Whether the figure's view is in charge, and whether the user moved
    // away from it.
    bool m_fitting = false;
    bool m_userView = false;
    bool m_syncQueued = false;
    bool m_showGrid = true;
    bool m_showPoints = false;
    // The marked points of the current view: "zero", "maximum", "minimum"
    // or "intersection", where, and in what color.
    struct SpecialPoint
    {
        QString kind;
        QPointF at;
        QColor color;
    };
    mutable QList<SpecialPoint> m_points;
    mutable QRectF m_pointsView;
    mutable QSize m_pointsSize;
    mutable bool m_pointsValid = false;
    const QList<SpecialPoint> &specialPoints() const;
    void paintPoints(QPainter *painter);
    QColor m_backgroundColor = Qt::white;
    QColor m_gridColor = QColor(0xe2, 0xe2, 0xe2);
    QColor m_axisColor = QColor(0x40, 0x40, 0x40);
    QColor m_textColor = QColor(0x40, 0x40, 0x40);
    QFont m_font;
    bool m_hovering = false;
    qreal m_hoverX = 0;
    QPointF m_hoverPos;
    bool m_dragging = false;
    QPointF m_dragStart;
    qreal m_dragTx = 0;
    qreal m_dragTy = 0;
};
