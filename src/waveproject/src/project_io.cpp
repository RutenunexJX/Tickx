#include "wave/project_io.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QSaveFile>
#include <QThread>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <initializer_list>
#include <limits>
#include <unordered_map>
#include <utility>

namespace wave {
namespace {

constexpr auto kProjectFileName = "project.wave.json";
constexpr std::int64_t kLargestExactJsonInteger = 9'007'199'254'740'991LL;

QString qString(const std::string& value)
{
    return QString::fromUtf8(value);
}

QString latinString(const std::string_view value)
{
    return QString::fromLatin1(value.data(), static_cast<qsizetype>(value.size()));
}

std::string stdString(const QString& value)
{
    const auto utf8 = value.toUtf8();
    return std::string(utf8.constData(), static_cast<std::size_t>(utf8.size()));
}

QJsonValue extensionValue(const std::string& encoded)
{
    QJsonParseError error;
    const auto wrapped = QByteArrayLiteral("[") + QByteArray::fromStdString(encoded)
        + QByteArrayLiteral("]");
    const auto document = QJsonDocument::fromJson(wrapped, &error);
    if (error.error != QJsonParseError::NoError || !document.isArray()
        || document.array().size() != 1) {
        return qString(encoded);
    }
    return document.array().at(0);
}

std::string encodeExtensionValue(const QJsonValue& value)
{
    const QJsonDocument document(QJsonArray{value});
    auto encoded = document.toJson(QJsonDocument::Compact);
    if (encoded.size() >= 2) {
        encoded.remove(0, 1);
        encoded.chop(1);
    }
    return encoded.toStdString();
}

void applyExtensions(QJsonObject& object, const JsonExtensions& extensions)
{
    for (const auto& [name, encoded] : extensions) {
        object.insert(qString(name), extensionValue(encoded));
    }
}

JsonExtensions captureExtensions(const QJsonObject& object, std::initializer_list<QAnyStringView> known)
{
    JsonExtensions extensions;
    for (auto iterator = object.begin(); iterator != object.end(); ++iterator) {
        if (std::find(known.begin(), known.end(), iterator.keyView()) == known.end()) {
            extensions.emplace(stdString(iterator.key()), encodeExtensionValue(iterator.value()));
        }
    }
    return extensions;
}

QJsonValue integerValue(const std::int64_t value)
{
    return QString::number(value);
}

std::optional<std::int64_t> readInteger(
    const QJsonValue& value,
    const QString& field,
    QString& error,
    const bool required = true)
{
    if (value.isUndefined() || value.isNull()) {
        if (required) {
            error = QStringLiteral("Missing integer field: %1").arg(field);
        }
        return std::nullopt;
    }

    if (value.isString()) {
        bool valid = false;
        const auto parsed = value.toString().toLongLong(&valid);
        if (!valid) {
            error = QStringLiteral("Invalid integer string in %1").arg(field);
            return std::nullopt;
        }
        return parsed;
    }

    if (value.isDouble()) {
        const auto number = value.toDouble();
        if (!std::isfinite(number) || std::floor(number) != number
            || std::abs(number) > static_cast<double>(kLargestExactJsonInteger)) {
            error = QStringLiteral("Unsafe JSON number in %1; integer strings are required")
                        .arg(field);
            return std::nullopt;
        }
        return static_cast<std::int64_t>(number);
    }

    error = QStringLiteral("Expected integer string in %1").arg(field);
    return std::nullopt;
}

std::optional<int> readInt(
    const QJsonValue& value,
    const QString& field,
    QString& error,
    const bool required = true)
{
    const auto parsed = readInteger(value, field, error, required);
    if (!parsed) {
        return std::nullopt;
    }
    if (*parsed < std::numeric_limits<int>::min()
        || *parsed > std::numeric_limits<int>::max()) {
        error = QStringLiteral("Integer out of range in %1").arg(field);
        return std::nullopt;
    }
    return static_cast<int>(*parsed);
}

std::optional<std::uint32_t> readWidth(
    const QJsonValue& value,
    const QString& field,
    QString& error)
{
    const auto parsed = readInteger(value, field, error);
    if (!parsed || *parsed < 1
        || static_cast<std::uint64_t>(*parsed) > std::numeric_limits<std::uint32_t>::max()) {
        if (error.isEmpty()) {
            error = QStringLiteral("Width out of range in %1").arg(field);
        }
        return std::nullopt;
    }
    return static_cast<std::uint32_t>(*parsed);
}

bool readFlag(const QJsonObject& object, const QString& field, QString& error, bool fallback)
{
    const auto value = object.value(field);
    if (value.isUndefined()) return fallback;
    if (!value.isBool()) {
        error = QStringLiteral("Expected boolean field: %1").arg(field);
        return fallback;
    }
    return value.toBool();
}

std::string readString(
    const QJsonObject& object,
    const QString& name,
    QString& error,
    const bool required = true,
    const std::string& fallback = {})
{
    const auto value = object.value(name);
    if (value.isUndefined() || value.isNull()) {
        if (required) {
            error = QStringLiteral("Missing string field: %1").arg(name);
        }
        return fallback;
    }
    if (!value.isString()) {
        error = QStringLiteral("Expected string field: %1").arg(name);
        return fallback;
    }
    return stdString(value.toString());
}

QJsonObject segmentToJson(const Segment& segment)
{
    QJsonObject object;
    applyExtensions(object, segment.extensions);
    object.insert(QStringLiteral("id"), qString(segment.id));
    object.insert(QStringLiteral("startTick"), integerValue(segment.start));
    object.insert(QStringLiteral("endTick"), integerValue(segment.end));
    object.insert(QStringLiteral("value"), qString(segment.value));
    return object;
}

std::optional<Segment> segmentFromJson(const QJsonValue& value, QString& error)
{
    if (!value.isObject()) {
        error = QStringLiteral("Segment must be an object");
        return std::nullopt;
    }
    const auto object = value.toObject();
    Segment segment;
    segment.id = readString(object, QStringLiteral("id"), error);
    if (!error.isEmpty()) return std::nullopt;
    const auto start = readInteger(object.value(QStringLiteral("startTick")), QStringLiteral("startTick"), error);
    if (!start) return std::nullopt;
    const auto end = readInteger(object.value(QStringLiteral("endTick")), QStringLiteral("endTick"), error);
    if (!end) return std::nullopt;
    segment.start = *start;
    segment.end = *end;
    segment.value = readString(object, QStringLiteral("value"), error);
    if (!error.isEmpty()) return std::nullopt;
    segment.extensions = captureExtensions(
        object,
        {"id", "startTick", "endTick", "value"});
    return segment;
}

QJsonObject laneToJson(const Lane& lane)
{
    QJsonObject object;
    applyExtensions(object, lane.extensions);
    object.insert(QStringLiteral("id"), qString(lane.id));
    object.insert(QStringLiteral("name"), qString(lane.name));
    object.insert(QStringLiteral("kind"), latinString(toString(lane.kind)));
    object.insert(QStringLiteral("width"), static_cast<qint64>(lane.width));
    object.insert(QStringLiteral("signed"), lane.isSigned);
    object.insert(QStringLiteral("radix"), latinString(toString(lane.radix)));
    object.insert(QStringLiteral("clockDomainId"), qString(lane.clockDomainId));
    object.insert(QStringLiteral("color"), qString(lane.color));
    object.insert(QStringLiteral("height"), lane.height);
    object.insert(QStringLiteral("visible"), lane.visible);
    object.insert(QStringLiteral("groupId"), qString(lane.groupId));

    QJsonObject enumMap;
    for (const auto& [name, mappedValue] : lane.enumMap) {
        enumMap.insert(qString(name), qString(mappedValue));
    }
    object.insert(QStringLiteral("enumMap"), enumMap);

    QJsonArray segments;
    for (const auto& segment : lane.segments) {
        segments.append(segmentToJson(segment));
    }
    object.insert(QStringLiteral("segments"), segments);
    return object;
}

std::optional<Lane> laneFromJson(const QJsonValue& value, QString& error)
{
    if (!value.isObject()) {
        error = QStringLiteral("Lane must be an object");
        return std::nullopt;
    }
    const auto object = value.toObject();
    Lane lane;
    lane.id = readString(object, QStringLiteral("id"), error);
    if (!error.isEmpty()) return std::nullopt;
    lane.name = readString(object, QStringLiteral("name"), error);
    if (!error.isEmpty()) return std::nullopt;
    const auto kindText = readString(object, QStringLiteral("kind"), error);
    if (!error.isEmpty()) return std::nullopt;
    const auto kind = laneKindFromString(kindText);
    if (!kind) {
        error = QStringLiteral("Unknown lane kind: %1").arg(qString(kindText));
        return std::nullopt;
    }
    lane.kind = *kind;

    const auto width = readWidth(object.value(QStringLiteral("width")), QStringLiteral("width"), error);
    if (!width) return std::nullopt;
    lane.width = *width;
    lane.isSigned = readFlag(object, QStringLiteral("signed"), error, false);
    if (!error.isEmpty()) return std::nullopt;

    const auto radixText = readString(
        object,
        QStringLiteral("radix"),
        error,
        false,
        "hexadecimal");
    if (!error.isEmpty()) return std::nullopt;
    const auto radix = radixFromString(radixText);
    if (!radix) {
        error = QStringLiteral("Unknown radix: %1").arg(qString(radixText));
        return std::nullopt;
    }
    lane.radix = *radix;
    lane.clockDomainId = readString(
        object,
        QStringLiteral("clockDomainId"),
        error,
        false);
    if (!error.isEmpty()) return std::nullopt;
    lane.color = readString(
        object,
        QStringLiteral("color"),
        error,
        false,
        "#4fc3f7");
    if (!error.isEmpty()) return std::nullopt;

    const auto height = readInt(
        object.value(QStringLiteral("height")),
        QStringLiteral("height"),
        error,
        false);
    if (!error.isEmpty()) return std::nullopt;
    lane.height = height.value_or(56);
    lane.visible = readFlag(object, QStringLiteral("visible"), error, true);
    if (!error.isEmpty()) return std::nullopt;
    lane.groupId = readString(object, QStringLiteral("groupId"), error, false);
    if (!error.isEmpty()) return std::nullopt;

    const auto enumValue = object.value(QStringLiteral("enumMap"));
    if (!enumValue.isUndefined()) {
        if (!enumValue.isObject()) {
            error = QStringLiteral("enumMap must be an object");
            return std::nullopt;
        }
        const auto enumObject = enumValue.toObject();
        for (auto iterator = enumObject.begin(); iterator != enumObject.end(); ++iterator) {
            if (!iterator.value().isString()) {
                error = QStringLiteral("enumMap values must be strings");
                return std::nullopt;
            }
            lane.enumMap.emplace(stdString(iterator.key()), stdString(iterator.value().toString()));
        }
    }

    const auto segmentValue = object.value(QStringLiteral("segments"));
    if (!segmentValue.isUndefined()) {
        if (!segmentValue.isArray()) {
            error = QStringLiteral("segments must be an array");
            return std::nullopt;
        }
        const auto segments = segmentValue.toArray();
        lane.segments.reserve(segments.size());
        for (const auto& item : segments) {
            auto segment = segmentFromJson(item, error);
            if (!segment) return std::nullopt;
            lane.segments.push_back(std::move(*segment));
        }
    }

    lane.extensions = captureExtensions(
        object,
        {"id", "name", "kind", "width", "signed", "radix", "enumMap",
         "clockDomainId", "color", "height", "visible", "groupId", "segments"});
    return lane;
}

// Segment IDs are scoped to a scenario. A merge in one lane can hide a
// duplicate in another, so finish checking all IDs before moving any segments.
std::vector<bool> lanesWithInvalidSegmentIds(const Scenario& scenario)
{
    std::vector<bool> invalid(scenario.lanes.size());
    std::unordered_map<std::string_view, std::size_t> firstLane;
    for (std::size_t i = 0; i < scenario.lanes.size(); ++i) {
        for (const auto& segment : scenario.lanes[i].segments) {
            if (segment.id.empty()) {
                invalid[i] = true;
                continue;
            }
            const auto [first, inserted] = firstLane.emplace(segment.id, i);
            if (!inserted) {
                invalid[first->second] = true;
                invalid[i] = true;
            }
        }
    }
    return invalid;
}

EventAction defaultDrawingAction(const Event& event)
{
    return event.waveformLinked ? EventAction::Toggle : EventAction::Note;
}

QJsonObject eventToJson(const Event& event)
{
    QJsonObject object;
    applyExtensions(object, event.extensions);
    object.insert(QStringLiteral("id"), qString(event.id));
    object.insert(QStringLiteral("laneId"), qString(event.laneId));
    object.insert(QStringLiteral("timeTick"), integerValue(event.tick));
    if (!object.contains(QStringLiteral("action")) || event.action != defaultDrawingAction(event)) {
        object.insert(QStringLiteral("action"), latinString(toString(event.action)));
    }
    object.insert(QStringLiteral("value"), qString(event.value));
    object.insert(QStringLiteral("clockDomainId"), qString(event.clockDomainId));
    if (event.cycle) {
        object.insert(QStringLiteral("cycle"), integerValue(*event.cycle));
    }
    object.insert(QStringLiteral("description"), qString(event.description));
    object.insert(QStringLiteral("linkedSegmentId"), qString(event.linkedSegmentId));
    object.insert(QStringLiteral("waveformLinked"), event.waveformLinked);
    return object;
}

std::optional<Event> eventFromJson(const QJsonValue& value, QString& error)
{
    if (!value.isObject()) {
        error = QStringLiteral("Event must be an object");
        return std::nullopt;
    }
    const auto object = value.toObject();
    Event event;
    event.id = readString(object, QStringLiteral("id"), error);
    if (!error.isEmpty()) return std::nullopt;
    event.laneId = readString(object, QStringLiteral("laneId"), error, false);
    if (!error.isEmpty()) return std::nullopt;
    const auto tick = readInteger(object.value(QStringLiteral("timeTick")), QStringLiteral("timeTick"), error);
    if (!tick) return std::nullopt;
    event.tick = *tick;
    const auto actionText = readString(object, QStringLiteral("action"), error);
    if (!error.isEmpty()) return std::nullopt;
    if (actionText.empty()) {
        error = QStringLiteral("Event action cannot be empty");
        return std::nullopt;
    }
    event.value = readString(object, QStringLiteral("value"), error, false);
    if (!error.isEmpty()) return std::nullopt;
    event.clockDomainId = readString(object, QStringLiteral("clockDomainId"), error, false);
    if (!error.isEmpty()) return std::nullopt;
    if (object.contains(QStringLiteral("cycle"))) {
        const auto cycle = readInteger(object.value(QStringLiteral("cycle")), QStringLiteral("cycle"), error);
        if (!cycle) return std::nullopt;
        event.cycle = *cycle;
    }
    event.description = readString(object, QStringLiteral("description"), error, false);
    if (!error.isEmpty()) return std::nullopt;
    event.linkedSegmentId = readString(
        object,
        QStringLiteral("linkedSegmentId"),
        error,
        false);
    if (!error.isEmpty()) return std::nullopt;
    event.waveformLinked = readFlag(object, QStringLiteral("waveformLinked"), error, false);
    if (!error.isEmpty()) return std::nullopt;
    event.extensions = captureExtensions(
        object,
        {"id", "laneId", "timeTick", "action", "value",
         "clockDomainId", "cycle", "description", "linkedSegmentId", "waveformLinked"});
    if (const auto action = eventActionFromString(actionText)) {
        event.action = *action;
    } else {
        // Preserve unknown metadata without assigning it any editing behavior.
        event.action = defaultDrawingAction(event);
        event.extensions.emplace("action", encodeExtensionValue(object.value(QStringLiteral("action"))));
    }
    return event;
}

QJsonObject relationToJson(const Relation& relation)
{
    QJsonObject object;
    applyExtensions(object, relation.extensions);
    object.insert(QStringLiteral("id"), qString(relation.id));
    object.insert(QStringLiteral("sourceEventId"), qString(relation.sourceEventId));
    object.insert(QStringLiteral("targetEventId"), qString(relation.targetEventId));
    object.insert(QStringLiteral("minimumDelayTick"), integerValue(relation.minimumDelay));
    object.insert(QStringLiteral("maximumDelayTick"), integerValue(relation.maximumDelay));
    object.insert(QStringLiteral("clockDomainId"), qString(relation.clockDomainId));
    object.insert(QStringLiteral("condition"), qString(relation.condition));
    object.insert(QStringLiteral("severity"), latinString(toString(relation.severity)));
    object.insert(QStringLiteral("description"), qString(relation.description));
    return object;
}

std::optional<Relation> relationFromJson(const QJsonValue& value, QString& error)
{
    if (!value.isObject()) {
        error = QStringLiteral("Relation must be an object");
        return std::nullopt;
    }
    const auto object = value.toObject();
    Relation relation;
    relation.id = readString(object, QStringLiteral("id"), error);
    if (!error.isEmpty()) return std::nullopt;
    relation.sourceEventId = readString(object, QStringLiteral("sourceEventId"), error);
    if (!error.isEmpty()) return std::nullopt;
    relation.targetEventId = readString(object, QStringLiteral("targetEventId"), error, false);
    if (!error.isEmpty()) return std::nullopt;
    const auto minimum = readInteger(
        object.value(QStringLiteral("minimumDelayTick")),
        QStringLiteral("minimumDelayTick"),
        error);
    if (!minimum) return std::nullopt;
    const auto maximum = readInteger(
        object.value(QStringLiteral("maximumDelayTick")),
        QStringLiteral("maximumDelayTick"),
        error);
    if (!maximum) return std::nullopt;
    relation.minimumDelay = *minimum;
    relation.maximumDelay = *maximum;
    relation.clockDomainId = readString(object, QStringLiteral("clockDomainId"), error, false);
    if (!error.isEmpty()) return std::nullopt;
    relation.condition = readString(object, QStringLiteral("condition"), error, false);
    if (!error.isEmpty()) return std::nullopt;
    const auto severityText = readString(
        object,
        QStringLiteral("severity"),
        error,
        false,
        "error");
    if (!error.isEmpty()) return std::nullopt;
    const auto severity = severityFromString(severityText);
    if (!severity) {
        error = QStringLiteral("Unknown relation severity: %1").arg(qString(severityText));
        return std::nullopt;
    }
    relation.severity = *severity;
    relation.description = readString(object, QStringLiteral("description"), error, false);
    if (!error.isEmpty()) return std::nullopt;
    relation.extensions = captureExtensions(
        object,
        {"id", "sourceEventId", "targetEventId", "minimumDelayTick",
         "maximumDelayTick", "clockDomainId", "condition", "severity", "description"});
    return relation;
}

QJsonObject markerToJson(const Marker& marker)
{
    QJsonObject object;
    applyExtensions(object, marker.extensions);
    object.insert(QStringLiteral("id"), qString(marker.id));
    object.insert(QStringLiteral("name"), qString(marker.name));
    object.insert(QStringLiteral("startTick"), integerValue(marker.start));
    object.insert(QStringLiteral("endTick"), integerValue(marker.end));
    object.insert(QStringLiteral("kind"), latinString(toString(marker.kind)));
    object.insert(QStringLiteral("note"), qString(marker.note));
    return object;
}

std::optional<Marker> markerFromJson(const QJsonValue& value, QString& error)
{
    if (!value.isObject()) {
        error = QStringLiteral("Marker must be an object");
        return std::nullopt;
    }
    const auto object = value.toObject();
    Marker marker;
    marker.id = readString(object, QStringLiteral("id"), error);
    if (!error.isEmpty()) return std::nullopt;
    marker.name = readString(object, QStringLiteral("name"), error);
    if (!error.isEmpty()) return std::nullopt;
    const auto start = readInteger(object.value(QStringLiteral("startTick")), QStringLiteral("startTick"), error);
    if (!start) return std::nullopt;
    const auto end = readInteger(object.value(QStringLiteral("endTick")), QStringLiteral("endTick"), error);
    if (!end) return std::nullopt;
    marker.start = *start;
    marker.end = *end;
    const auto kindText = readString(object, QStringLiteral("kind"), error, false, "point");
    if (!error.isEmpty()) return std::nullopt;
    const auto kind = markerKindFromString(kindText);
    if (!kind) {
        error = QStringLiteral("Unknown marker kind: %1").arg(qString(kindText));
        return std::nullopt;
    }
    marker.kind = *kind;
    marker.note = readString(object, QStringLiteral("note"), error, false);
    if (!error.isEmpty()) return std::nullopt;
    marker.extensions = captureExtensions(
        object,
        {"id", "name", "startTick", "endTick", "kind", "note"});
    return marker;
}

QJsonObject scenarioToJson(const Scenario& scenario)
{
    QJsonObject object;
    applyExtensions(object, scenario.extensions);
    object.insert(QStringLiteral("id"), qString(scenario.id));
    object.insert(QStringLiteral("name"), qString(scenario.name));
    object.insert(QStringLiteral("durationTick"), integerValue(scenario.duration));

    QJsonArray lanes;
    for (const auto& lane : scenario.lanes) lanes.append(laneToJson(lane));
    object.insert(QStringLiteral("lanes"), lanes);
    QJsonArray events;
    for (const auto& event : scenario.events) events.append(eventToJson(event));
    object.insert(QStringLiteral("events"), events);
    QJsonArray relations;
    for (const auto& relation : scenario.relations) relations.append(relationToJson(relation));
    object.insert(QStringLiteral("relations"), relations);
    QJsonArray markers;
    for (const auto& marker : scenario.markers) markers.append(markerToJson(marker));
    object.insert(QStringLiteral("markers"), markers);
    return object;
}

std::optional<Scenario> scenarioFromJson(const QJsonValue& value, QString& error)
{
    if (!value.isObject()) {
        error = QStringLiteral("Scenario must be an object");
        return std::nullopt;
    }
    const auto object = value.toObject();
    Scenario scenario;
    scenario.id = readString(object, QStringLiteral("id"), error);
    if (!error.isEmpty()) return std::nullopt;
    scenario.name = readString(object, QStringLiteral("name"), error);
    if (!error.isEmpty()) return std::nullopt;
    const auto duration = readInteger(
        object.value(QStringLiteral("durationTick")),
        QStringLiteral("durationTick"),
        error);
    if (!duration) return std::nullopt;
    scenario.duration = *duration;

    const auto readArray = [&object, &error](
                               const QString& name,
                               auto parser,
                               auto& destination) -> bool {
        const auto value = object.value(name);
        if (value.isUndefined()) {
            return true;
        }
        if (!value.isArray()) {
            error = QStringLiteral("%1 must be an array").arg(name);
            return false;
        }
        const auto items = value.toArray();
        destination.reserve(items.size());
        for (const auto& item : items) {
            auto parsed = parser(item, error);
            if (!parsed) return false;
            destination.push_back(std::move(*parsed));
        }
        return true;
    };

    if (!readArray(QStringLiteral("lanes"), laneFromJson, scenario.lanes)
        || !readArray(QStringLiteral("events"), eventFromJson, scenario.events)
        || !readArray(QStringLiteral("relations"), relationFromJson, scenario.relations)
        || !readArray(QStringLiteral("markers"), markerFromJson, scenario.markers)) {
        return std::nullopt;
    }
    const auto invalid = lanesWithInvalidSegmentIds(scenario);
    for (std::size_t i = 0; i < scenario.lanes.size(); ++i) {
        auto& lane = scenario.lanes[i];
        try {
            normalizeSegments(lane, true, invalid[i]
                ? SegmentIdentityPolicy::PreserveForAudit : SegmentIdentityPolicy::Normalize);
        } catch (const std::exception& exception) {
            error = QStringLiteral("Invalid segments in lane %1: %2")
                        .arg(qString(lane.name), QString::fromUtf8(exception.what()));
            return std::nullopt;
        }
    }
    scenario.extensions = captureExtensions(
        object,
        {"id", "name", "durationTick", "lanes", "events", "relations", "markers"});
    return scenario;
}

QJsonObject clockToJson(const ClockDomain& clock)
{
    QJsonObject object;
    applyExtensions(object, clock.extensions);
    object.insert(QStringLiteral("id"), qString(clock.id));
    object.insert(QStringLiteral("name"), qString(clock.name));
    object.insert(QStringLiteral("periodTick"), integerValue(clock.period));
    object.insert(QStringLiteral("phaseTick"), integerValue(clock.phase));
    object.insert(QStringLiteral("dutyNumerator"), integerValue(clock.dutyCycle.numerator));
    object.insert(QStringLiteral("dutyDenominator"), integerValue(clock.dutyCycle.denominator));
    object.insert(QStringLiteral("activeEdge"), latinString(toString(clock.activeEdge)));
    object.insert(QStringLiteral("resetRelation"), qString(clock.resetRelation));
    return object;
}

std::optional<ClockDomain> clockFromJson(const QJsonValue& value, QString& error)
{
    if (!value.isObject()) {
        error = QStringLiteral("Clock domain must be an object");
        return std::nullopt;
    }
    const auto object = value.toObject();
    ClockDomain clock;
    clock.id = readString(object, QStringLiteral("id"), error);
    if (!error.isEmpty()) return std::nullopt;
    clock.name = readString(object, QStringLiteral("name"), error);
    if (!error.isEmpty()) return std::nullopt;
    const auto period = readInteger(object.value(QStringLiteral("periodTick")), QStringLiteral("periodTick"), error);
    if (!period) return std::nullopt;
    const auto phase = readInteger(object.value(QStringLiteral("phaseTick")), QStringLiteral("phaseTick"), error);
    if (!phase) return std::nullopt;
    const auto numerator = readInteger(
        object.value(QStringLiteral("dutyNumerator")),
        QStringLiteral("dutyNumerator"),
        error);
    if (!numerator) return std::nullopt;
    const auto denominator = readInteger(
        object.value(QStringLiteral("dutyDenominator")),
        QStringLiteral("dutyDenominator"),
        error);
    if (!denominator) return std::nullopt;
    clock.period = *period;
    clock.phase = *phase;
    clock.dutyCycle = {*numerator, *denominator};
    clock.dutyCycle.normalize();
    const auto edgeText = readString(object, QStringLiteral("activeEdge"), error, false, "rising");
    if (!error.isEmpty()) return std::nullopt;
    const auto edge = clockEdgeFromString(edgeText);
    if (!edge) {
        error = QStringLiteral("Unknown clock edge: %1").arg(qString(edgeText));
        return std::nullopt;
    }
    clock.activeEdge = *edge;
    clock.resetRelation = readString(object, QStringLiteral("resetRelation"), error, false);
    if (!error.isEmpty()) return std::nullopt;
    clock.extensions = captureExtensions(
        object,
        {"id", "name", "periodTick", "phaseTick", "dutyNumerator",
         "dutyDenominator", "activeEdge", "resetRelation"});
    if (!clock.isValid()) {
        error = QStringLiteral("Clock domain %1 is invalid. Its period and duty cycle must leave at least one high tick and one low tick.").arg(qString(clock.name));
        return std::nullopt;
    }
    return clock;
}

QJsonObject resourceToJson(const LinkedResource& resource)
{
    QJsonObject object;
    applyExtensions(object, resource.extensions);
    object.insert(QStringLiteral("kind"), qString(resource.kind));
    object.insert(QStringLiteral("path"), qString(resource.path));
    object.insert(QStringLiteral("stableId"), qString(resource.stableId));
    object.insert(QStringLiteral("contentHash"), qString(resource.contentHash));
    object.insert(QStringLiteral("summary"), qString(resource.summary));
    return object;
}

std::optional<LinkedResource> resourceFromJson(const QJsonValue& value, QString& error)
{
    if (!value.isObject()) {
        error = QStringLiteral("Linked resource must be an object");
        return std::nullopt;
    }
    const auto object = value.toObject();
    LinkedResource resource;
    resource.kind = readString(object, QStringLiteral("kind"), error);
    if (!error.isEmpty()) return std::nullopt;
    resource.path = readString(object, QStringLiteral("path"), error, false);
    if (!error.isEmpty()) return std::nullopt;
    resource.stableId = readString(object, QStringLiteral("stableId"), error, false);
    if (!error.isEmpty()) return std::nullopt;
    resource.contentHash = readString(object, QStringLiteral("contentHash"), error, false);
    if (!error.isEmpty()) return std::nullopt;
    resource.summary = readString(object, QStringLiteral("summary"), error, false);
    if (!error.isEmpty()) return std::nullopt;
    resource.extensions = captureExtensions(
        object,
        {"kind", "path", "stableId", "contentHash", "summary"});
    return resource;
}

QJsonObject extensionsToObject(const JsonExtensions& extensions)
{
    QJsonObject object;
    applyExtensions(object, extensions);
    return object;
}

JsonExtensions objectToExtensions(const QJsonValue& value, QString& error)
{
    if (value.isUndefined()) {
        return {};
    }
    if (!value.isObject()) {
        error = QStringLiteral("exportSettings must be an object");
        return {};
    }
    return captureExtensions(value.toObject(), {});
}

template<typename Migrate>
void migrateObjects(QJsonObject& parent, const QString& field, Migrate migrate)
{
    // Leave malformed values intact for the normal project reader to reject.
    const auto value = parent.value(field);
    if (!value.isArray()) return;
    auto items = value.toArray();
    for (qsizetype i = 0; i < items.size(); ++i) {
        if (!items.at(i).isObject()) continue;
        auto item = items.at(i).toObject();
        migrate(item);
        items.replace(i, item);
    }
    parent.insert(field, items);
}

void migrateLegacyObjects(QJsonObject& root, const QByteArray& source)
{
    // The same source bytes must yield the same selectors across CLI processes.
    // A document-wide ordinal separates even identically named siblings.
    const auto digest = QString::fromLatin1(
        QCryptographicHash::hash(source, QCryptographicHash::Sha256).left(12).toHex());
    qsizetype ordinal = 0;
    const auto supplyId = [&](QJsonObject& object, const QString& field, const QString& kind) {
        const auto id = object.value(field);
        if (id.isUndefined() || (id.isString() && id.toString().isEmpty())) {
            object.insert(field, kind + '-' + digest + '-' + QString::number(ordinal++));
        }
    };
    supplyId(root, QStringLiteral("projectId"), QStringLiteral("project"));
    migrateObjects(root, QStringLiteral("scenarios"), [&](QJsonObject& scenario) {
        supplyId(scenario, QStringLiteral("id"), QStringLiteral("scenario"));
        if (scenario.contains(QStringLiteral("duration"))
            && !scenario.contains(QStringLiteral("durationTick"))) {
            scenario.insert(QStringLiteral("durationTick"), scenario.take(QStringLiteral("duration")));
        }
        migrateObjects(scenario, QStringLiteral("lanes"), [&](QJsonObject& lane) {
            supplyId(lane, QStringLiteral("id"), QStringLiteral("lane"));
            if (lane.contains(QStringLiteral("displayName"))
                && !lane.contains(QStringLiteral("name"))) {
                lane.insert(QStringLiteral("name"), lane.take(QStringLiteral("displayName")));
            }
            if (!lane.contains(QStringLiteral("width"))) lane.insert(QStringLiteral("width"), 1);
            migrateObjects(lane, QStringLiteral("segments"), [&](QJsonObject& segment) {
                supplyId(segment, QStringLiteral("id"), QStringLiteral("segment"));
                if (segment.contains(QStringLiteral("start"))
                    && !segment.contains(QStringLiteral("startTick"))) {
                    segment.insert(QStringLiteral("startTick"), segment.take(QStringLiteral("start")));
                }
                if (segment.contains(QStringLiteral("end"))
                    && !segment.contains(QStringLiteral("endTick"))) {
                    segment.insert(QStringLiteral("endTick"), segment.take(QStringLiteral("end")));
                }
            });
        });
    });
}

QString migrateRoot(QJsonObject& root, const int version, const QByteArray& source)
{
    if (version != 0) {
        return QStringLiteral("No migration path exists from schema version %1").arg(version);
    }

    const auto projectId = root.value(QStringLiteral("projectId"));
    if (root.contains(QStringLiteral("id"))
        && (projectId.isUndefined() || (projectId.isString() && projectId.toString().isEmpty()))) {
        root.insert(QStringLiteral("projectId"), root.take(QStringLiteral("id")));
    }
    const auto timebaseValue = root.value(QStringLiteral("timebase"));
    if (timebaseValue.isUndefined() || timebaseValue.isObject()) {
        auto timebase = timebaseValue.toObject();
        if (!timebase.contains(QStringLiteral("picosecondsPerTick"))) {
            timebase.insert(QStringLiteral("picosecondsPerTick"),
                timebase.contains(QStringLiteral("baseUnitPs"))
                    ? timebase.take(QStringLiteral("baseUnitPs")) : QJsonValue(QStringLiteral("1")));
        }
        root.insert(QStringLiteral("timebase"), timebase);
    }
    migrateLegacyObjects(root, source);
    root.insert(QStringLiteral("schemaVersion"), Project::CurrentSchemaVersion);
    return {};
}

QJsonObject projectToJson(const Project& project)
{
    QJsonObject root;
    applyExtensions(root, project.extensions);
    root.insert(QStringLiteral("schemaVersion"), project.schemaVersion);
    root.insert(QStringLiteral("projectId"), qString(project.id));
    root.insert(QStringLiteral("name"), qString(project.name));
    QJsonObject timebase;
    applyExtensions(timebase, project.timeBaseExtensions);
    timebase.insert(QStringLiteral("picosecondsPerTick"), integerValue(project.timeBase.picosecondsPerTick));
    root.insert(QStringLiteral("timebase"), timebase);

    QJsonArray clocks;
    for (const auto& clock : project.clockDomains) clocks.append(clockToJson(clock));
    root.insert(QStringLiteral("clockDomains"), clocks);
    QJsonArray scenarios;
    for (const auto& scenario : project.scenarios) scenarios.append(scenarioToJson(scenario));
    root.insert(QStringLiteral("scenarios"), scenarios);
    QJsonArray resources;
    for (const auto& resource : project.linkedResources) resources.append(resourceToJson(resource));
    root.insert(QStringLiteral("linkedResources"), resources);
    root.insert(QStringLiteral("exportSettings"), extensionsToObject(project.exportSettings));
    return root;
}

std::optional<Project> projectFromJson(const QJsonObject& root, QString& error)
{
    Project project;
    const auto version = readInt(
        root.value(QStringLiteral("schemaVersion")),
        QStringLiteral("schemaVersion"),
        error);
    if (!version) return std::nullopt;
    project.schemaVersion = *version;
    project.id = readString(root, QStringLiteral("projectId"), error);
    if (!error.isEmpty()) return std::nullopt;
    project.name = readString(root, QStringLiteral("name"), error);
    if (!error.isEmpty()) return std::nullopt;

    const auto timebaseValue = root.value(QStringLiteral("timebase"));
    if (!timebaseValue.isObject()) {
        error = QStringLiteral("timebase must be an object");
        return std::nullopt;
    }
    const auto timebase = timebaseValue.toObject();
    const auto picoseconds = readInteger(
        timebase.value(QStringLiteral("picosecondsPerTick")),
        QStringLiteral("timebase.picosecondsPerTick"),
        error);
    if (!picoseconds) return std::nullopt;
    project.timeBase.picosecondsPerTick = *picoseconds;
    project.timeBaseExtensions = captureExtensions(timebase, {"picosecondsPerTick"});
    if (!project.timeBase.isValid()) {
        error = QStringLiteral("timebase.picosecondsPerTick must be positive");
        return std::nullopt;
    }

    const auto readArray = [&root, &error](
                               const QString& name,
                               auto parser,
                               auto& destination) -> bool {
        const auto value = root.value(name);
        if (value.isUndefined()) return true;
        if (!value.isArray()) {
            error = QStringLiteral("%1 must be an array").arg(name);
            return false;
        }
        const auto items = value.toArray();
        destination.reserve(items.size());
        for (const auto& item : items) {
            auto parsed = parser(item, error);
            if (!parsed) return false;
            destination.push_back(std::move(*parsed));
        }
        return true;
    };
    if (!readArray(QStringLiteral("clockDomains"), clockFromJson, project.clockDomains)
        || !readArray(QStringLiteral("scenarios"), scenarioFromJson, project.scenarios)
        || !readArray(QStringLiteral("linkedResources"), resourceFromJson, project.linkedResources)) {
        return std::nullopt;
    }

    project.exportSettings = objectToExtensions(
        root.value(QStringLiteral("exportSettings")),
        error);
    if (!error.isEmpty()) return std::nullopt;
    project.extensions = captureExtensions(
        root,
        {"schemaVersion", "projectId", "name", "timebase", "clockDomains",
         "scenarios", "linkedResources", "exportSettings"});
    return project;
}

} // namespace

QByteArray serializeProject(const Project& project)
{
    return QJsonDocument(projectToJson(project)).toJson(QJsonDocument::Indented);
}

ProjectLoadResult deserializeProject(const QByteArray& data)
{
    ProjectLoadResult result;
    QJsonParseError parseError;
    auto document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        result.error = QStringLiteral("JSON parse error at offset %1: %2")
                           .arg(parseError.offset)
                           .arg(parseError.errorString());
        return result;
    }
    if (!document.isObject()) {
        result.error = QStringLiteral("Project root must be a JSON object");
        return result;
    }

    auto root = document.object();
    QString versionError;
    auto version = readInt(
        root.value(QStringLiteral("schemaVersion")),
        QStringLiteral("schemaVersion"),
        versionError,
        root.contains(QStringLiteral("schemaVersion")));
    if (!version && !versionError.isEmpty()) {
        result.error = versionError;
        return result;
    }
    const auto sourceVersion = version.value_or(0);
    if (sourceVersion > Project::CurrentSchemaVersion) {
        result.error = QStringLiteral("Project schema version %1 is newer than supported version %2")
                           .arg(sourceVersion)
                           .arg(Project::CurrentSchemaVersion);
        return result;
    }
    if (sourceVersion < Project::CurrentSchemaVersion) {
        result.error = migrateRoot(root, sourceVersion, data);
        if (!result.error.isEmpty()) return result;
        result.migrated = true;
        result.warnings.append(QStringLiteral("Migrated project schema from version 0 to version 1"));
    }

    QString modelError;
    auto project = projectFromJson(root, modelError);
    if (!project) {
        result.error = modelError;
        return result;
    }
    result.project = std::move(project);
    return result;
}

ProjectLoadResult loadProjectFile(const QString& filePath)
{
    ProjectLoadResult result;
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        result.error = QStringLiteral("Cannot open %1: %2").arg(filePath, file.errorString());
        return result;
    }
    result = deserializeProject(file.readAll());
    if (!result.ok() && !result.error.isEmpty()) {
        result.error = QStringLiteral("%1: %2").arg(filePath, result.error);
    }
    return result;
}

bool saveProjectFileAtomic(
    const Project& project,
    const QString& filePath,
    QString* error)
{
    return saveProjectFileAtomic(project, filePath, error, nullptr);
}

bool saveProjectFileAtomic(
    const Project& project,
    const QString& filePath,
    QString* error,
    QByteArray* committedBytes)
{
#ifdef Q_OS_WIN
    // A file watcher or another reader can briefly prevent Windows from
    // replacing an open destination. Bound the wait and keep atomic writes.
    constexpr std::array retryDelaysMs{2UL, 4UL, 8UL, 16UL, 32UL};
#else
    constexpr std::array<unsigned long, 0> retryDelaysMs{};
#endif
    std::optional<QByteArray> data;
    for (std::size_t attempt = 0;; ++attempt) {
        QFileDevice::FileError commitError;
        QString commitErrorText;
        {
            QSaveFile file(filePath);
            file.setDirectWriteFallback(false);
            if (!file.open(QIODevice::WriteOnly)) {
                if (error) {
                    *error = QStringLiteral("Cannot open %1 for writing: %2")
                                 .arg(filePath, file.errorString());
                }
                return false;
            }
            if (!data) data = serializeProject(project);
            if (file.write(*data) != data->size()) {
                if (error) {
                    *error = QStringLiteral("Cannot write %1: %2")
                                 .arg(filePath, file.errorString());
                }
                file.cancelWriting();
                return false;
            }
            if (file.commit()) {
                if (committedBytes) *committedBytes = std::move(*data);
                return true;
            }
            commitError = file.error();
            commitErrorText = file.errorString();
        }
        // A failed commit consumes the temporary file. Destroy that save object
        // before waiting, then write the same snapshot with a fresh QSaveFile.
        if (commitError == QFileDevice::RenameError
            && attempt < retryDelaysMs.size()) {
            QThread::msleep(retryDelaysMs[attempt]);
            continue;
        }
        if (error) {
            *error = QStringLiteral("Cannot atomically replace %1: %2")
                         .arg(filePath, commitErrorText);
        }
        return false;
    }
}

ProjectLoadResult loadProjectDirectory(const QString& directoryPath)
{
    return loadProjectFile(projectFilePath(directoryPath));
}

bool saveProjectDirectory(
    const Project& project,
    const QString& directoryPath,
    QString* error)
{
    QDir directory;
    if (!directory.mkpath(directoryPath)) {
        if (error) {
            *error = QStringLiteral("Cannot create project directory: %1").arg(directoryPath);
        }
        return false;
    }
    const QDir projectDirectory(directoryPath);
    const auto exports = QStringLiteral("exports");
    if (!projectDirectory.mkpath(exports)) {
        if (error)
            *error = QStringLiteral("Cannot create project subdirectory: %1").arg(projectDirectory.filePath(exports));
        return false;
    }
    return saveProjectFileAtomic(project, projectFilePath(directoryPath), error);
}

bool sameFilePath(const QString& left, const QString& right)
{
    if (left.isEmpty() || right.isEmpty()) return false;
    const QFileInfo a(left), b(right);
    // Unicode case folding can conflate distinct files even on Windows.
    if (a.absoluteFilePath() == b.absoluteFilePath()) return true;
    if (!a.exists() || !b.exists()) return false;
    std::error_code error;
    return std::filesystem::equivalent(a.filesystemAbsoluteFilePath(), b.filesystemAbsoluteFilePath(), error);
}

QString projectFilePath(const QString& directoryPath)
{
    return QDir(directoryPath).filePath(QString::fromLatin1(kProjectFileName));
}

} // namespace wave
