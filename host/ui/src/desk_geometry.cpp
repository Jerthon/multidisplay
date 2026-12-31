#include "desk_geometry.hpp"

#include <vector>

#include "md/core/arrangement.hpp"

namespace {

QString text(std::string_view value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

// Um campo ausente fica com o valor neutro: o estado do agente pode trazer só o lado.
md::Spot toSpot(const QVariantMap& map) {
    const auto field = [&map](const char* name) {
        return map.value(QLatin1String(name)).toString().toStdString();
    };
    return {md::sideFromString(field("side")).value_or(md::Side::Right),
            md::alignFromString(field("align")), map.value(QStringLiteral("shift")).toDouble(),
            field("neighbor")};
}

QVariantMap toMap(const md::Spot& spot) {
    return {{QStringLiteral("side"), text(md::toString(spot.side))},
            {QStringLiteral("align"), text(md::toString(spot.align.value_or(md::Align::Start)))},
            {QStringLiteral("shift"), spot.shift},
            {QStringLiteral("neighbor"), QString::fromStdString(spot.neighbor)}};
}

md::RectF toRect(const QRectF& area) {
    return {area.x(), area.y(), area.width(), area.height()};
}

md::Size toSize(QSizeF size) {
    return {qRound(size.width()), qRound(size.height())};
}

std::vector<md::Monitor> toMonitors(const QVariantList& list) {
    std::vector<md::Monitor> monitors;
    for (const QVariant& item : list) {
        const QVariantMap map = item.toMap();
        monitors.push_back({map.value(QStringLiteral("name")).toString().toStdString(),
                            toRect(map.value(QStringLiteral("area")).toRectF())});
    }
    return monitors;
}

} // namespace

QRectF DeskGeometry::areaAt(const QVariantMap& spot, QSizeF size, const QVariantList& monitors) {
    const md::RectF area = md::areaAt(toSpot(spot), toSize(size), toMonitors(monitors));
    return {area.x, area.y, area.width, area.height};
}

QVariantMap DeskGeometry::spotOf(const QRectF& area, const QVariantList& monitors) {
    const auto spot = md::spotOf(toRect(area), toMonitors(monitors));
    return spot ? toMap(*spot) : QVariantMap{};
}

QVariantMap DeskGeometry::nearest(const QRectF& dragged, const QVariantList& monitors,
                                  double magnet) {
    return toMap(md::nearestSpot(toRect(dragged), toMonitors(monitors), magnet));
}

QVariantMap DeskGeometry::next(const QVariantMap& from, QSizeF size, const QVariantList& monitors,
                               const QString& direction) {
    const auto towards = md::sideFromString(direction.toStdString()).value_or(md::Side::Right);
    return toMap(md::nextSpot(toSpot(from), toSize(size), toMonitors(monitors), towards));
}
