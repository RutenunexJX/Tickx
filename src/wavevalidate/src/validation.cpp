#include "wave/validation.h"
#include "wave/id_index.h"

#include <algorithm>
#include <limits>
#include <sstream>
#include <unordered_map>

namespace wave {
namespace {

void appendUndefinedRegions(
    const Scenario& scenario,
    const Lane& lane,
    std::vector<ValidationIssue>& issues)
{
    if (lane.kind == LaneKind::Clock || lane.kind == LaneKind::Group || !lane.visible) {
        return;
    }
    Tick cursor = 0;
    for (const auto& segment : lane.segments) {
        if (segment.start > cursor) {
            issues.push_back({
                ValidationCode::UndefinedRegion,
                Severity::Warning,
                "Lane '" + lane.name + "' is undefined from "
                    + std::to_string(cursor) + " to " + std::to_string(segment.start) + " ticks",
                lane.id,
                cursor,
                {},
                {},
            });
        }
        cursor = std::max(cursor, segment.end);
    }
    if (cursor < scenario.duration) {
        issues.push_back({
            ValidationCode::UndefinedRegion,
            Severity::Warning,
            "Lane '" + lane.name + "' is undefined from "
                + std::to_string(cursor) + " to " + std::to_string(scenario.duration) + " ticks",
            lane.id,
            cursor,
            {},
            {},
        });
    }
}

void appendLaneClockIssue(
    const Project& project,
    const Lane& lane,
    std::vector<ValidationIssue>& issues)
{
    const auto clockMatches =
        lane.clockDomainId.empty()
        ? std::size_t{0}
        : static_cast<std::size_t>(
              std::count_if(
                  project.clockDomains.begin(),
                  project.clockDomains.end(),
                  [&lane](const ClockDomain& clock) {
                      return clock.id
                          == lane.clockDomainId;
                  }));
    const auto invalidGroupReference =
        lane.kind == LaneKind::Group
        && !lane.clockDomainId.empty();
    const auto invalidClockReference =
        lane.kind == LaneKind::Clock
        && (lane.clockDomainId.empty()
            || clockMatches != 1);
    const auto invalidOptionalReference =
        lane.kind != LaneKind::Clock
        && lane.kind != LaneKind::Group
        && !lane.clockDomainId.empty()
        && clockMatches != 1;
    if (!invalidGroupReference
        && !invalidClockReference
        && !invalidOptionalReference) {
        return;
    }

    std::string message;
    if (invalidGroupReference) {
        message =
            "Group Lane cannot reference a ClockDomain";
    } else if (lane.clockDomainId.empty()) {
        message =
            "Clock Lane requires a ClockDomain";
    } else if (clockMatches == 0) {
        message =
            "Lane ClockDomain does not exist";
    } else {
        message =
            "Lane ClockDomain ID is ambiguous";
    }
    issues.push_back({
        ValidationCode::LaneClockDomainInvalid,
        Severity::Error,
        std::move(message),
        lane.id,
        0,
        {},
        {},
    });
}

void appendLaneGroupIssue(
    const IdIndex<Lane>& lanes,
    const Lane& lane,
    std::vector<ValidationIssue>& issues)
{
    if (lane.groupId.empty()) return;

    const auto [target, ambiguous] = lanes.find(lane.groupId);
    const auto valid =
        lane.kind != LaneKind::Group
        && !ambiguous
        && target
        && target->kind == LaneKind::Group
        && target->id != lane.id;
    if (valid) return;

    std::string message;
    if (lane.kind == LaneKind::Group) {
        message = "Group Lane cannot belong to another Group";
    } else if (!target) {
        message = "Lane Group does not exist";
    } else if (ambiguous) {
        message = "Lane Group ID is ambiguous";
    } else if (target && target->id == lane.id) {
        message = "Lane cannot use itself as its Group";
    } else {
        message = "Lane groupId does not reference a Group Lane";
    }
    issues.push_back({
        ValidationCode::LaneGroupReferenceInvalid,
        Severity::Error,
        std::move(message),
        lane.id,
        0,
        {},
        {},
    });
}

void appendRelationClockIssue(
    const Project& project,
    const IdIndex<Event>& events,
    const Relation& relation,
    std::vector<ValidationIssue>& issues)
{
    if (relation.clockDomainId.empty()) return;

    const auto clockMatches =
        static_cast<std::size_t>(
            std::count_if(
                project.clockDomains.begin(),
                project.clockDomains.end(),
                [&relation](const ClockDomain& clock) {
                    return clock.id
                        == relation.clockDomainId;
                }));
    if (clockMatches == 1) return;

    auto match = events.find(relation.sourceEventId);
    if (!match.first || match.ambiguous) match = events.find(relation.targetEventId);
    const Event* anchor = match.ambiguous ? nullptr : match.first;
    issues.push_back({
        ValidationCode::RelationClockDomainInvalid,
        Severity::Error,
        clockMatches == 0
            ? "Relation ClockDomain does not exist"
            : "Relation ClockDomain ID is ambiguous",
        anchor ? anchor->laneId : std::string{},
        anchor ? anchor->tick : Tick{0},
        anchor ? anchor->id : std::string{},
        relation.id,
    });
}

std::string eventName(const IdIndex<Lane>& lanes, const Event& event)
{
    const auto* lane = lanes.find(event.laneId).first;
    return lane ? lane->name + "@" + std::to_string(event.tick)
                : event.laneId + "@" + std::to_string(event.tick);
}

std::string effectiveClockDomain(const IdIndex<Lane>& lanes, const Event& event)
{
    if (!event.clockDomainId.empty()) return event.clockDomainId;
    const auto* lane = lanes.find(event.laneId).first;
    return lane ? lane->clockDomainId : std::string{};
}

bool actionControlsWaveform(const EventAction action)
{
    return action == EventAction::Drive
        || action == EventAction::Expect
        || action == EventAction::Pulse
        || action == EventAction::Toggle;
}

void appendEventCycleIssues(
    const Project& project,
    const Scenario& scenario,
    const IdIndex<Lane>& lanes,
    std::vector<ValidationIssue>& issues)
{
    for (const auto& event : scenario.events) {
        if (!event.cycle) continue;

        const auto clockDomainId =
            effectiveClockDomain(lanes, event);
        const ClockDomain* clock = nullptr;
        std::size_t clockMatches = 0;
        if (!clockDomainId.empty()) {
            for (const auto& candidate :
                 project.clockDomains) {
                if (candidate.id != clockDomainId) {
                    continue;
                }
                clock = &candidate;
                ++clockMatches;
            }
        }

        std::string message;
        if (*event.cycle < 0) {
            message =
                "Event cycle index must be non-negative";
        } else if (clockDomainId.empty()
                   || clockMatches != 1
                   || !clock) {
            message =
                "Cycle-based Event does not resolve one clock domain";
        } else {
            const auto expectedTick =
                tickAtCycle(
                    *clock,
                    *event.cycle,
                    clock->activeEdge);
            if (!expectedTick) {
                message =
                    "Event cycle cannot be represented by its clock domain";
            } else if (*expectedTick != event.tick) {
                message =
                    "Cycle-based Event time does not match its clock active edge";
            } else {
                continue;
            }
        }

        issues.push_back({
            ValidationCode::EventCycleMismatch,
            Severity::Error,
            std::move(message),
            event.laneId,
            event.tick,
            event.id,
            {},
        });
    }
}

void appendEventClockIssues(
    const Project& project,
    const Scenario& scenario,
    std::vector<ValidationIssue>& issues)
{
    for (const auto& event : scenario.events) {
        if (event.clockDomainId.empty()) continue;
        const auto clockMatches =
            std::count_if(
                project.clockDomains.begin(),
                project.clockDomains.end(),
                [&event](const ClockDomain& clock) {
                    return clock.id
                        == event.clockDomainId;
                });
        if (clockMatches == 1) continue;
        issues.push_back({
            ValidationCode::EventClockDomainInvalid,
            Severity::Error,
            clockMatches == 0
                ? "Event ClockDomain does not exist"
                : "Event ClockDomain ID is ambiguous",
            event.laneId,
            event.tick,
            event.id,
            {},
        });
    }
}

void appendWaveformEventIssues(
    const Scenario& scenario,
    const IdIndex<Lane>& lanes,
    const IdIndex<Event>& events,
    std::vector<ValidationIssue>& issues)
{
    if (!lanes.allUniqueAndNonempty() || !events.allUniqueAndNonempty()
        || std::none_of(scenario.events.begin(), scenario.events.end(), [](const Event& event) {
               return event.waveformLinked;
           })) return;

    struct SegmentLink {
        const Lane* lane;
        const Segment* segment;
        std::size_t eventCount = 0;
    };
    std::unordered_map<std::string_view, SegmentLink> links;
    for (const auto& lane : scenario.lanes) {
        for (const auto& segment : lane.segments) {
            if (segment.id.empty()
                || !links.try_emplace(segment.id, SegmentLink{&lane, &segment}).second) {
                return;
            }
        }
    }
    for (const auto& event : scenario.events) {
        if (!event.waveformLinked) continue;
        const auto link = links.find(event.linkedSegmentId);
        if (link != links.end()) ++link->second.eventCount;
    }
    for (const auto& event : scenario.events) {
        if (!event.waveformLinked || !lanes.find(event.laneId).first) continue;
        const auto link = links.find(event.linkedSegmentId);
        auto mismatch = link == links.end() || link->second.eventCount != 1
            || link->second.lane->kind == LaneKind::Clock
            || link->second.lane->kind == LaneKind::Group
            || !actionControlsWaveform(event.action);
        if (!mismatch) {
            const auto* linkedLane = link->second.lane;
            const auto* linkedSegment = link->second.segment;
            const auto valueValidation =
                validateLaneValue(
                    *linkedLane,
                    linkedSegment->value);
            if (!valueValidation.valid) {
                continue;
            }
            mismatch =
                event.laneId != linkedLane->id
                || event.tick != linkedSegment->start
                || event.value
                    != valueValidation.normalizedValue;
        }
        if (!mismatch) continue;

        issues.push_back({
            ValidationCode::EventWaveformMismatch,
            Severity::Error,
            "Waveform-linked Event does not match its Segment",
            event.laneId,
            event.tick,
            event.id,
            {},
        });
    }
}

std::optional<std::string> expectedValueAt(
    const Project& project,
    const Lane& lane,
    const Tick tick,
    std::string& error)
{
    if (lane.kind == LaneKind::Clock) {
        const auto* clock = findClock(project, lane.clockDomainId);
        if (!clock || !clock->isValid()) {
            error = "clock domain for lane '" + lane.name + "' is missing or invalid";
            return std::nullopt;
        }
        return std::string(1, clockValueAt(*clock, lane, tick));
    }
    const auto iterator = std::upper_bound(
        lane.segments.begin(),
        lane.segments.end(),
        tick,
        [](const Tick value, const Segment& segment) {
            return value < segment.start;
        });
    if (iterator == lane.segments.begin()) {
        error = "lane '" + lane.name + "' has no value at the source event";
        return std::nullopt;
    }
    const auto& segment = *std::prev(iterator);
    if (tick < segment.start || tick >= segment.end) {
        error = "lane '" + lane.name + "' has no value at the source event";
        return std::nullopt;
    }
    return segment.value;
}

std::optional<bool> expectedValueEquals(
    const Project& project,
    const Lane& lane,
    const Tick tick,
    const std::string_view literal,
    std::string& error)
{
    const auto sampled = expectedValueAt(project, lane, tick, error);
    if (!sampled) return std::nullopt;
    if (lane.kind == LaneKind::Transaction || lane.kind == LaneKind::Event) {
        return *sampled == literal;
    }

    const auto literalValidation = validateSampleValue(lane, literal);
    if (!literalValidation.valid) {
        error = "literal '" + std::string(literal) + "' is invalid for lane '"
            + lane.name + "': " + literalValidation.error;
        return std::nullopt;
    }
    const auto sampledBits = laneValueBits(
        lane,
        *sampled,
        LaneValueEncoding::ProjectLiteral);
    const auto literalBits = laneValueBits(
        lane,
        literalValidation.normalizedValue,
        LaneValueEncoding::ProjectLiteral);
    if (!sampledBits || !literalBits) {
        error = "lane '" + lane.name + "' contains a value that cannot be normalized";
        return std::nullopt;
    }
    return *sampledBits == *literalBits;
}

void validateRelation(
    const Project& project,
    const Scenario& scenario,
    const IdIndex<Lane>& lanes,
    const IdIndex<Event>& events,
    const Relation& relation,
    std::vector<ValidationIssue>& issues)
{
    const auto [source, multipleSource] = events.find(relation.sourceEventId);
    if (!source) {
        issues.push_back({
            ValidationCode::MissingSourceEvent,
            Severity::Error,
            "Relation source event is missing",
            {},
            0,
            relation.sourceEventId,
            relation.id,
        });
        return;
    }
    if (multipleSource) {
        issues.push_back({
            ValidationCode::MultiplePossibleTargets,
            Severity::Error,
            "Relation source ID is not unique",
            source->laneId,
            source->tick,
            source->id,
            relation.id,
        });
        return;
    }

    if (!relation.condition.empty()) {
        const auto condition = evaluateRelationCondition(
            scenario,
            relation.condition,
            [&](const Lane& lane, const std::string_view literal, std::string& error) {
                return expectedValueEquals(project, lane, source->tick, literal, error);
            });
        if (!condition.ok()) {
            issues.push_back({
                ValidationCode::InvalidRelationCondition,
                Severity::Error,
                "Relation condition error at byte "
                    + std::to_string(condition.errorOffset) + ": " + condition.error,
                condition.laneId.empty() ? source->laneId : condition.laneId,
                source->tick,
                source->id,
                relation.id,
            });
            return;
        }
        if (!*condition.value) {
            issues.push_back({
                ValidationCode::RelationNotApplicable,
                Severity::Information,
                "Relation condition is false at the source event; relation is not applicable",
                source->laneId,
                source->tick,
                source->id,
                relation.id,
            });
            return;
        }
    }

    const Event* target = nullptr;
    if (!relation.targetEventId.empty()) {
        const auto match = events.find(relation.targetEventId);
        target = match.first;
        if (match.ambiguous) {
            issues.push_back({
                ValidationCode::MultiplePossibleTargets,
                Severity::Error,
                "Relation target ID resolves to multiple events",
                source->laneId,
                source->tick,
                source->id,
                relation.id,
            });
            return;
        }
    } else {
        std::vector<const Event*> candidates;
        for (const auto& event : scenario.events) {
            if (event.id == source->id || event.tick < source->tick) continue;
            const auto delay = event.tick - source->tick;
            if (delay >= relation.minimumDelay && delay <= relation.maximumDelay) {
                candidates.push_back(&event);
            }
        }
        if (candidates.size() > 1) {
            issues.push_back({
                ValidationCode::MultiplePossibleTargets,
                Severity::Error,
                "Relation has multiple possible target events",
                source->laneId,
                source->tick,
                source->id,
                relation.id,
            });
            return;
        }
        if (candidates.size() == 1) target = candidates.front();
    }

    if (!target) {
        issues.push_back({
            ValidationCode::MissingTargetEvent,
            relation.severity,
            "Relation target event is missing",
            source->laneId,
            source->tick,
            source->id,
            relation.id,
        });
        return;
    }

    if (relation.maximumDelay >= 0
        && source->tick <= std::numeric_limits<Tick>::max() - relation.maximumDelay
        && source->tick + relation.maximumDelay > scenario.duration) {
        issues.push_back({
            ValidationCode::InsufficientTimeRange,
            Severity::Warning,
            "Scenario ends before the relation observation window closes",
            source->laneId,
            source->tick,
            source->id,
            relation.id,
        });
    }

    const auto sourceClock = effectiveClockDomain(lanes, *source);
    const auto targetClock = effectiveClockDomain(lanes, *target);
    const auto expectedClock = relation.clockDomainId;
    const auto clockMismatch = (!expectedClock.empty()
                                   && ((!sourceClock.empty() && sourceClock != expectedClock)
                                       || (!targetClock.empty() && targetClock != expectedClock)))
        || (!sourceClock.empty() && !targetClock.empty() && sourceClock != targetClock);
    if (clockMismatch) {
        issues.push_back({
            ValidationCode::ClockDomainMismatch,
            Severity::Error,
            "Relation events use incompatible clock domains",
            target->laneId,
            target->tick,
            target->id,
            relation.id,
        });
        return;
    }

    const auto delay = target->tick - source->tick;
    if (delay < relation.minimumDelay || delay > relation.maximumDelay) {
        std::ostringstream message;
        message << "Relation violated: observed " << delay << " ticks, expected "
                << relation.minimumDelay << ".." << relation.maximumDelay;
        issues.push_back({
            ValidationCode::RelationViolated,
            relation.severity,
            message.str(),
            target->laneId,
            target->tick,
            target->id,
            relation.id,
        });
        return;
    }

    issues.push_back({
        ValidationCode::RelationSatisfied,
        Severity::Information,
        "Relation satisfied: " + eventName(lanes, *source)
            + " -> " + eventName(lanes, *target)
            + " in " + std::to_string(delay) + " ticks",
        target->laneId,
        target->tick,
        target->id,
        relation.id,
    });
}

int severityRank(const Severity severity)
{
    switch (severity) {
    case Severity::Error: return 0;
    case Severity::Warning: return 1;
    case Severity::Information: return 2;
    }
    return 2;
}

} // namespace

std::vector<ValidationIssue> validateScenario(
    const Project& project,
    const Scenario& scenario)
{
    std::vector<ValidationIssue> issues;
    const IdIndex<Lane> lanes(scenario.lanes);
    const IdIndex<Event> events(scenario.events);

    for (const auto& lane : scenario.lanes) {
        appendLaneClockIssue(
            project, lane, issues);
        appendLaneGroupIssue(
            lanes, lane, issues);
        appendUndefinedRegions(scenario, lane, issues);
        for (const auto& segment : lane.segments) {
            const auto validation = validateLaneValue(lane, segment.value);
            if (!validation.valid) {
                issues.push_back({
                    ValidationCode::InvalidBusValue,
                    Severity::Error,
                    "Invalid value in lane '" + lane.name + "': " + validation.error,
                    lane.id,
                    segment.start,
                    {},
                    {},
                });
            }
        }
    }

    for (const auto& event : scenario.events) {
        if (event.tick < 0 || event.tick >= scenario.duration) {
            issues.push_back({
                ValidationCode::EventOutsideScenario,
                Severity::Error,
                "Event is outside the scenario duration",
                event.laneId,
                event.tick,
                event.id,
                {},
            });
        }
        if (!event.laneId.empty() && !lanes.find(event.laneId).first) {
            issues.push_back({
                ValidationCode::MissingLane,
                Severity::Error,
                "Event target lane is missing",
                event.laneId,
                event.tick,
                event.id,
                {},
            });
        }
    }
    appendEventClockIssues(project, scenario, issues);
    appendEventCycleIssues(project, scenario, lanes, issues);
    appendWaveformEventIssues(scenario, lanes, events, issues);

    for (const auto& relation : scenario.relations) {
        appendRelationClockIssue(
            project, events, relation, issues);
        if (relation.minimumDelay < 0 || relation.maximumDelay < relation.minimumDelay) {
            issues.push_back({
                ValidationCode::RelationViolated,
                Severity::Error,
                "Relation delay range is invalid",
                {},
                0,
                {},
                relation.id,
            });
            continue;
        }
        validateRelation(project, scenario, lanes, events, relation, issues);
    }

    std::stable_sort(
        issues.begin(),
        issues.end(),
        [](const ValidationIssue& left, const ValidationIssue& right) {
            const auto leftRank = severityRank(left.severity);
            const auto rightRank = severityRank(right.severity);
            return leftRank < rightRank
                || (leftRank == rightRank && left.tick < right.tick);
        });
    return issues;
}

std::string_view toString(const ValidationCode code) noexcept
{
    switch (code) {
    case ValidationCode::RelationSatisfied: return "relation-satisfied";
    case ValidationCode::RelationViolated: return "relation-violated";
    case ValidationCode::MissingSourceEvent: return "missing-source-event";
    case ValidationCode::MissingTargetEvent: return "missing-target-event";
    case ValidationCode::MultiplePossibleTargets: return "multiple-possible-targets";
    case ValidationCode::InsufficientTimeRange: return "insufficient-time-range";
    case ValidationCode::ClockDomainMismatch: return "clock-domain-mismatch";
    case ValidationCode::InvalidBusValue: return "invalid-bus-value";
    case ValidationCode::UndefinedRegion: return "undefined-region";
    case ValidationCode::MissingLane: return "missing-lane";
    case ValidationCode::EventOutsideScenario: return "event-outside-scenario";
    case ValidationCode::EventWaveformMismatch: return "event-waveform-mismatch";
    case ValidationCode::EventCycleMismatch: return "event-cycle-mismatch";
    case ValidationCode::EventClockDomainInvalid: return "event-clock-domain-invalid";
    case ValidationCode::LaneClockDomainInvalid: return "lane-clock-domain-invalid";
    case ValidationCode::LaneGroupReferenceInvalid: return "lane-group-reference-invalid";
    case ValidationCode::RelationClockDomainInvalid: return "relation-clock-domain-invalid";
    case ValidationCode::InvalidRelationCondition: return "invalid-relation-condition";
    case ValidationCode::RelationNotApplicable: return "relation-not-applicable";
    }
    return "unknown";
}

} // namespace wave
