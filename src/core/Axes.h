#pragma once

#include <QList>
#include <QObject>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <limits>

// One plot area of a figure, as MATLAB's axes: its series, each a curve
// of an expression in x or data drawn as lines, steps, stems, bars,
// areas, scattered markers, contours, an image, or in three dimensions
// lines, markers and surfaces, and what is around them: title, labels,
// legend, grid, ticks, log scales, limits, which way y runs, the values
// the colormap spans and its colorbar, whether it is polar or 3D and
// from where a 3D one is seen, and whether the next plot replaces or
// adds (hold).
// Figure's commands change it.
class Axes : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Comes from Figure")
    Q_PROPERTY(int count READ count NOTIFY changed)
    // The series without their data, as maps of label, kind, expression,
    // isData, color (empty for the next of the palette), lineStyle,
    // lineWidth, marker, markerSize, markerEdge, markerFace, edgeColor,
    // faceAlpha and inLegend.
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(QString xLabel READ xLabel NOTIFY changed)
    Q_PROPERTY(QString yLabel READ yLabel NOTIFY changed)
    Q_PROPERTY(QString zLabel READ zLabel NOTIFY changed)
    Q_PROPERTY(bool legend READ legend NOTIFY changed)
    // 1 on, 0 off, -1 when the script left it to the application.
    Q_PROPERTY(int grid READ grid NOTIFY changed)
    Q_PROPERTY(bool hold READ hold NOTIFY changed)
    Q_PROPERTY(bool xLog READ xLog NOTIFY changed)
    Q_PROPERTY(bool yLog READ yLog NOTIFY changed)
    // xmin, xmax, ymin, ymax; NaN where the view fits the data.
    Q_PROPERTY(QVariantList limits READ limitList NOTIFY changed)
    Q_PROPERTY(bool equal READ equal NOTIFY changed)
    Q_PROPERTY(bool tight READ tight NOTIFY changed)
    Q_PROPERTY(bool polar READ polar NOTIFY changed)
    // y downwards, as axis("ij") and images have it.
    Q_PROPERTY(bool yReverse READ yReverse NOTIFY changed)
    // Whether a series is in three dimensions, and the view of them:
    // degrees around z from -y, and up from the x-y plane, as MATLAB's
    // view() has them.
    Q_PROPERTY(bool threeD READ threeD NOTIFY changed)
    Q_PROPERTY(double azimuth READ azimuth NOTIFY changed)
    Q_PROPERTY(double elevation READ elevation NOTIFY changed)
    // The outer radius of polar axes; NaN to fit the data.
    Q_PROPERTY(double rLimit READ rLimit NOTIFY changed)
    // Whether the view fits the data, rather than the standard view of
    // calc.plot's curves.
    Q_PROPERTY(bool fitted READ fitted NOTIFY changed)
    // The figure's colormap, which scattered markers' values, images and
    // contours go through, and the values it spans: clim's, or those of
    // the series.
    Q_PROPERTY(QString colormap READ colormap NOTIFY changed)
    Q_PROPERTY(double colorMin READ colorMin NOTIFY changed)
    Q_PROPERTY(double colorMax READ colorMax NOTIFY changed)
    Q_PROPERTY(bool colorbar READ colorbar NOTIFY changed)
    // Where in the figure, from 0 to 1 across and down.
    Q_PROPERTY(QRectF cell READ cell CONSTANT)

public:
    static constexpr double Auto = std::numeric_limits<double>::quiet_NaN();
    // MATLAB's view of 3D plots.
    static constexpr double DefaultAzimuth = -37.5;
    static constexpr double DefaultElevation = 30;

    enum class Kind { Line, Stairs, Stem, Bar, Area, Scatter, Contour, ContourFill, Image, Surface, Mesh };

    // A contour's lines at one level, or the patches between two.
    struct Shapes
    {
        double value = 0;
        QList<QPolygonF> shapes;
    };

    struct Series
    {
        Kind kind = Kind::Line;
        // A curve y = f(x) sampled as it is drawn, or data drawn as given;
        // polar data as x and y already.
        QString expression;
        QList<QPointF> points;
        bool isData = false;
        // fplot's interval; NaN for none.
        double from = Auto;
        double to = Auto;
        QString color;
        // "-", "--", ":", "-." or "none"
        QString lineStyle = QStringLiteral("-");
        // In points, as MATLAB has them.
        double lineWidth = 1.5;
        // One of o + * . x s d ^ v < > p h, or empty.
        QString marker;
        double markerSize = 6;
        // Empty: the line's color; "none" for none.
        QString markerEdge;
        QString markerFace = QStringLiteral("none");
        // Bars, in data units, and for each point of an area the bottom
        // edge, which stacked areas share with the one below.
        QList<QRectF> bars;
        QList<double> lower;
        // Stems start here.
        double baseline = 0;
        // Of bars and areas: empty for a darker face, "none" for none.
        QString edgeColor;
        double faceAlpha = 1;
        // Scattered markers: each one's size in points, and values the
        // colormap turns into their colors; empty for one size and color.
        // An image's values, row by row, and the values of contours'
        // data, which set the range the colormap spans.
        QList<double> sizes;
        QList<double> colorValues;
        // An image: its columns, the area it covers, and whether each
        // cell shows its value, as heatmap has it.
        qsizetype columns = 0;
        QRectF extent;
        bool cellText = false;
        // Lines and markers in 3D: z for each point. A surface: the points
        // of its grid row by row, `columns` across, their z, and the
        // values for their colors in colorValues; faceColor is "flat"
        // for a color per patch, "interp" for one blended from its
        // corners, "none", "background", or a color, and edgeColor
        // "flat" for colors from the colormap.
        QList<double> zs;
        QString faceColor;
        // Contours: lines at each level, and for filled ones the patches
        // from each level to the next, colored by the lower; the levels
        // labelled along the lines with ShowText.
        QList<Shapes> lines;
        QList<Shapes> fills;
        bool showText = false;
        QString label;
        bool inLegend = true;
        // calc.plot's curves keep the standard view.
        bool fitted = true;
    };

    explicit Axes(const QRectF &cell, QObject *parent = nullptr);

    const QList<Series> &series() const { return m_series; }
    int count() const { return int(m_series.size()); }
    QVariantList entries() const;
    QString title() const { return m_title; }
    QString xLabel() const { return m_xLabel; }
    QString yLabel() const { return m_yLabel; }
    QString zLabel() const { return m_zLabel; }
    bool legend() const { return m_legend; }
    int grid() const { return m_grid; }
    bool hold() const { return m_hold; }
    bool xLog() const { return m_xLog; }
    bool yLog() const { return m_yLog; }
    const QList<double> &limits() const { return m_limits; }
    QVariantList limitList() const;
    bool equal() const { return m_equal; }
    bool tight() const { return m_tight; }
    bool polar() const { return m_polar; }
    bool yReverse() const { return m_yReverse; }
    bool threeD() const;
    double azimuth() const { return m_azimuth; }
    double elevation() const { return m_elevation; }
    // zmin, zmax; NaN where the view fits the data.
    const QList<double> &zLimits() const { return m_zLimits; }
    double rLimit() const { return m_rLimit; }
    bool fitted() const;
    QRectF cell() const { return m_cell; }
    QString colormap() const { return m_colormap; }
    // clim: NaN for an end the series set.
    const QList<double> &colorLimits() const { return m_colorLimits; }
    double colorMin() const { return colorRange().first; }
    double colorMax() const { return colorRange().second; }
    std::pair<double, double> colorRange() const;
    bool colorbar() const { return m_colorbar; }
    // Ticks a script set, empty for the view's; labels for them in turn.
    const QList<double> &ticks(int axis) const { return axis == 0 ? m_xTicks : m_yTicks; }
    const QStringList &tickLabels(int axis) const { return axis == 0 ? m_xTickLabels : m_yTickLabels; }
    // The label a series shows in the legend.
    QString labelOf(int index) const;

    // Adds series, replacing what is there unless hold is on; the kind
    // of axes they need, polar or not, and any log scales come along.
    // Fails, changing nothing, where hold would mix polar and Cartesian.
    QString add(const QList<Series> &added, bool polar, bool xLog = false, bool yLog = false);
    // calc.plot: one more curve, whatever hold says.
    void addCurve(const QString &expression, const QString &color);

    void setText(const QString &which, const QString &text);
    void setLegend(bool shown);
    // The first labels.size() series get those labels and alone show.
    void setLabels(const QStringList &labels);
    void setGrid(int grid);
    void setHold(bool hold);
    void setView(const QList<double> &limits, bool equal, bool tight);
    void setRLimit(double limit);
    void setColormap(const QString &name);
    void setYReverse(bool reverse);
    void setViewAngles(double azimuth, double elevation);
    void setZLimits(const QList<double> &limits);
    // shading("faceted"), "flat" or "interp": how the surfaces' patches
    // are colored and whether their edges show; meshes keep theirs.
    void setShading(const QString &mode);
    void setColorLimits(const QList<double> &limits);
    void setColorbar(bool shown);
    void setTicks(int axis, const QList<double> &ticks);
    void setTickLabels(int axis, const QStringList &labels);

signals:
    void changed();

private:
    void reset();

    QRectF m_cell;
    QList<Series> m_series;
    QString m_title;
    QString m_xLabel;
    QString m_yLabel;
    bool m_legend = false;
    int m_grid = -1;
    bool m_hold = false;
    bool m_xLog = false;
    bool m_yLog = false;
    QList<double> m_limits{Auto, Auto, Auto, Auto};
    bool m_equal = false;
    bool m_tight = false;
    bool m_polar = false;
    double m_rLimit = Auto;
    QString m_colormap = QStringLiteral("viridis");
    bool m_yReverse = false;
    QString m_zLabel;
    double m_azimuth = DefaultAzimuth;
    double m_elevation = DefaultElevation;
    QList<double> m_zLimits{Auto, Auto};
    QList<double> m_colorLimits{Auto, Auto};
    bool m_colorbar = false;
    QList<double> m_xTicks;
    QList<double> m_yTicks;
    QStringList m_xTickLabels;
    QStringList m_yTickLabels;
};
