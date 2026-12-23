//------------------------------------------------------------------------------
// FormatDocument.cpp
// Formatter layout IR and line solving.
//
// SPDX-FileCopyrightText: Hudson River Trading
// SPDX-License-Identifier: MIT
//------------------------------------------------------------------------------

#include "format/FormatDocument.h"

#include "format/FormatConstants.h"
#include "format/FormatterUtils.h"
#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <tuple>

#include "slang/text/CharInfo.h"

namespace format {
namespace {

struct FlatAtom {
    enum class Kind {
        Text,
        Verbatim,
        MemberVerbatim,
        AbsoluteText,
        SoftLine,
        HardLine,
        AnchorStart,
        AnchorEnd,
        Alignment
    };
    Kind kind = Kind::Text;
    std::string_view text;
    BreakId breakId = 0;
    GroupId groupId = 0;
    int priority = 0;
    int hardLineCount = 1;
    int indent = 0;
    AnchorId anchorId = 0;
    AlignmentId alignmentId = 0;
    uint32_t alignmentColumn = 0;
    slang::syntax::SyntaxKind syntaxKind = slang::syntax::SyntaxKind::Unknown;
    MemberId memberId = 0;
    int anchorIndent = 0;
    BreakId conditionalIndentBreak = 0;
    int conditionalIndent = 0;
    size_t anchorFitWidth = 0;
    size_t minimumPadding = 0;
    AlignmentGroupId alignmentGroup = 0;
    bool preserveWhitespace = false;
    bool preferFlat = false;
};

struct FlattenContext {
    int indent = 0;
    int memberIndent = 0;
    slang::syntax::SyntaxKind memberKind = slang::syntax::SyntaxKind::Unknown;
    int anchorIndent = 0;
    size_t anchorDepth = 0;
    GroupId group = 0;
    MemberId member = 0;
    BreakId conditionalIndentBreak = 0;
    int conditionalIndent = 0;
};

void flatten(
    const FormatDocument& document,
    DocId id,
    FlattenContext context,
    std::vector<FlatAtom>& result
) {
    // Layout wrappers can make the document deeper than its source syntax tree.
    std::vector<std::tuple<DocId, FlattenContext, bool>> pending{{id, context, false}};
    while (!pending.empty()) {
        auto [current, currentContext, closeAnchor] = pending.back();
        pending.pop_back();
        context = currentContext;
        const auto& node = document.nodes.at(current);
        if (closeAnchor) {
            result.push_back(
                {FlatAtom::Kind::AnchorEnd,
                 {},
                 0,
                 0,
                 0,
                 1,
                 context.indent,
                 node.id,
                 0,
                 0,
                 node.syntaxKind,
                 context.member}
            );
            continue;
        }
        switch (node.kind) {
            case DocKind::Empty:
                break;
            case DocKind::Text:
                result.push_back(
                    {FlatAtom::Kind::Text, node.text, 0, 0, 0, 1, context.indent, 0, 0, 0,
                     node.syntaxKind, context.member}
                );
                break;
            case DocKind::Verbatim:
                result.push_back(
                    {FlatAtom::Kind::Verbatim, node.text, 0, 0, 0, 1, context.indent, 0, 0, 0,
                     node.syntaxKind, context.member}
                );
                result.back().preserveWhitespace = node.preserveWhitespace;
                break;
            case DocKind::MemberVerbatim:
                result.push_back(
                    {FlatAtom::Kind::MemberVerbatim, node.text, 0, 0, 0, 1,
                     context.memberIndent + node.value, 0, 0, 0, node.syntaxKind, context.member}
                );
                break;
            case DocKind::AbsoluteText:
                result.push_back(
                    {FlatAtom::Kind::AbsoluteText, node.text, 0, 0, 0, 1, context.indent, 0, 0, 0,
                     node.syntaxKind, context.member}
                );
                result.back().preserveWhitespace = node.preserveWhitespace;
                break;
            case DocKind::SoftLine:
                result.push_back(
                    {FlatAtom::Kind::SoftLine, node.text, node.id,
                     node.group ? node.group : context.group, node.value, 1, context.indent, 0, 0,
                     0, node.syntaxKind, node.global ? 0 : context.member}
                );
                result.back().anchorIndent = context.anchorIndent;
                result.back().conditionalIndentBreak = context.conditionalIndentBreak;
                result.back().conditionalIndent = context.conditionalIndent;
                result.back().preferFlat = node.preferFlat;
                break;
            case DocKind::HardLine:
                result.push_back(
                    {FlatAtom::Kind::HardLine,
                     {},
                     0,
                     context.group,
                     0,
                     node.value,
                     context.indent,
                     0,
                     0,
                     0,
                     node.syntaxKind,
                     context.member}
                );
                result.back().anchorIndent = node.id ? context.anchorIndent : -1;
                result.back().conditionalIndentBreak = context.conditionalIndentBreak;
                result.back().conditionalIndent = context.conditionalIndent;
                break;
            case DocKind::Concat:
                for (auto child : std::views::reverse(node.children))
                    pending.emplace_back(child, context, false);
                break;
            case DocKind::Indent:
                if (context.anchorDepth)
                    context.anchorIndent += node.value;
                else
                    context.indent += node.value;
                pending.emplace_back(node.children.front(), context, false);
                break;
            case DocKind::IndentIfBreak:
                context.conditionalIndentBreak = node.id;
                context.conditionalIndent += node.value;
                pending.emplace_back(node.children.front(), context, false);
                break;
            case DocKind::RelativeAnchor:
                result.push_back(
                    {FlatAtom::Kind::AnchorStart,
                     {},
                     0,
                     0,
                     node.value,
                     1,
                     context.indent,
                     node.id,
                     0,
                     0,
                     node.syntaxKind,
                     context.member}
                );
                result.back().anchorFitWidth = node.width;
                context.anchorDepth++;
                context.anchorIndent = 0;
                pending.emplace_back(current, context, true);
                pending.emplace_back(node.children.front(), context, false);
                break;
            case DocKind::ConsistentGroup:
                context.group = node.id;
                pending.emplace_back(node.children.front(), context, false);
                break;
            case DocKind::AlignmentAnchor:
                result.push_back(
                    {FlatAtom::Kind::Alignment,
                     {},
                     0,
                     0,
                     0,
                     1,
                     context.indent,
                     0,
                     node.id,
                     static_cast<uint32_t>(node.value),
                     node.syntaxKind,
                     context.member}
                );
                result.back().minimumPadding = node.width;
                result.back().alignmentGroup = node.alignmentGroup;
                break;
            case DocKind::Member:
                if (context.memberKind != node.syntaxKind)
                    context.memberIndent = context.indent;
                context.member = node.id;
                context.memberKind = node.syntaxKind;
                pending.emplace_back(node.children.front(), context, false);
                break;
        }
    }
}

struct Cost {
    size_t worstOverflow = 0;
    size_t totalOverflow = 0;
    size_t overflowingLines = 0;
    size_t breaks = 0;
    size_t penalizedBreaks = 0;
    size_t raggedness = 0;

    auto tie() const {
        return std::tie(
            worstOverflow, totalOverflow, overflowingLines, breaks, penalizedBreaks, raggedness
        );
    }
    bool operator<(const Cost& rhs) const { return tie() < rhs.tie(); }
};

struct RenderOptions {
    std::unordered_set<BreakId> breaks;
    std::unordered_map<AlignmentId, size_t> padding;
    std::unordered_set<AlignmentId> alignedContinuations;
};

struct RenderResult {
    RenderedDocument rendered;
    Cost cost;
    std::unordered_map<MemberId, Cost> memberCosts;
};

struct Delimiter {
    char close;
    size_t column;
    size_t contentIndent;
    bool aligned;

    bool operator==(const Delimiter&) const = default;
};

struct RenderCursor {
    size_t column = 0;
    size_t pendingIndent = 0;
    bool atLineStart = true;
    size_t consecutiveLineBreaks = 1;
    std::unordered_map<AnchorId, size_t> anchors;
    std::vector<std::pair<AnchorId, std::optional<size_t>>> anchorStack;
    std::vector<Delimiter> delimiters;
    bool pendingAlignedDelimiter = false;

    bool operator==(const RenderCursor&) const = default;
};

struct RenderMetadata {
    std::unordered_set<GroupId> forcedGroups;
    std::unordered_map<BreakId, GroupId> breakGroups;
};

struct RenderSlice {
    size_t begin = 0;
    size_t end = std::numeric_limits<size_t>::max();
    const RenderCursor* initialCursor = nullptr;
    const std::unordered_map<size_t, std::vector<MemberId>>* capturePoints = nullptr;
    std::unordered_map<MemberId, RenderCursor>* capturedCursors = nullptr;
    RenderCursor* finalCursor = nullptr;
    bool finish = true;
};

void finishLine(Cost& cost, size_t column, uint32_t limit) {
    if (limit && column > limit) {
        size_t overflow = column - limit;
        cost.worstOverflow = std::max(cost.worstOverflow, overflow);
        cost.totalOverflow += overflow;
        cost.overflowingLines++;
    }
    else if (limit) {
        size_t remainder = limit - column;
        cost.raggedness += remainder * remainder;
    }
}

RenderMetadata collectRenderMetadata(const std::vector<FlatAtom>& atoms) {
    RenderMetadata metadata;
    for (const auto& atom : atoms) {
        if (atom.kind == FlatAtom::Kind::HardLine && atom.groupId)
            metadata.forcedGroups.insert(atom.groupId);
        else if (atom.kind == FlatAtom::Kind::SoftLine && atom.groupId)
            metadata.breakGroups.emplace(atom.breakId, atom.groupId);
    }
    return metadata;
}

struct RenderRun {
    const Config& config;
    const RenderOptions& options;
    bool collectText;
    RenderCursor cursor;
    RenderResult result;
    size_t line = 0;
    std::unordered_set<MemberId> lineMembers;
    MemberId registeredLineMember = 0;
    std::unordered_map<MemberId, size_t> memberContinuationIndents;

    RenderRun(
        const Config& config,
        const RenderOptions& options,
        bool collectText,
        RenderCursor cursor
    )
        : config(config),
          options(options),
          collectText(collectText),
          cursor(std::move(cursor)) {}

    void applyIndent() {
        if (!cursor.atLineStart)
            return;
        if (collectText && cursor.pendingIndent)
            result.rendered.text.append(cursor.pendingIndent, ' ');
        cursor.column = cursor.pendingIndent;
        cursor.pendingIndent = 0;
        cursor.atLineStart = false;
    }

    void endLine() {
        finishLine(result.cost, cursor.column, config.columnLimit.get());
        for (auto member : lineMembers)
            finishLine(result.memberCosts[member], cursor.column, config.columnLimit.get());
        if (collectText)
            result.rendered.text.push_back('\n');
        line++;
        cursor.column = 0;
        cursor.pendingIndent = 0;
        cursor.atLineStart = true;
        cursor.consecutiveLineBreaks++;
        lineMembers.clear();
        registeredLineMember = 0;
    }

    void append(std::string_view text, MemberId member) {
        if (text.empty())
            return;
        // Only LF advances rendered lines; CR bytes in opaque source text are preserved.
        if (text.front() != '\n')
            applyIndent();
        for (char c : text) {
            if (c == '\n') {
                endLine();
                continue;
            }
            if (cursor.atLineStart)
                applyIndent();
            if (member && member != registeredLineMember) {
                lineMembers.insert(member);
                registeredLineMember = member;
            }
            if (collectText)
                result.rendered.text.push_back(c);
            cursor.column++;
            cursor.consecutiveLineBreaks = 0;
        }
    }

    void newline(int count, size_t indent) {
        while ((!cursor.atLineStart ? 0 : cursor.consecutiveLineBreaks) <
               static_cast<size_t>(count)) {
            endLine();
        }
        cursor.pendingIndent = indent;
    }

    size_t breakIndent(const FlatAtom& atom) const {
        size_t indent = std::max(atom.indent, 0);
        bool hasRelativeAnchor = false;
        if (atom.anchorIndent >= 0 && !cursor.anchorStack.empty()) {
            auto found = cursor.anchors.find(cursor.anchorStack.back().first);
            if (found != cursor.anchors.end()) {
                indent = std::max(
                    indent, found->second + static_cast<size_t>(std::max(atom.anchorIndent, 0))
                );
                hasRelativeAnchor = true;
            }
            else {
                indent += static_cast<size_t>(std::max(atom.anchorIndent, 0));
            }
        }
        if (atom.conditionalIndentBreak && options.breaks.contains(atom.conditionalIndentBreak))
            indent += static_cast<size_t>(std::max(atom.conditionalIndent, 0));
        if (!hasRelativeAnchor && !cursor.delimiters.empty() && cursor.delimiters.back().aligned)
            indent = std::max(indent, cursor.delimiters.back().contentIndent);
        if (auto it = memberContinuationIndents.find(atom.memberId);
            it != memberContinuationIndents.end()) {
            indent = std::max(indent, it->second);
        }
        return indent;
    }

    void render(
        const FlatAtom& atom,
        const RenderMetadata& metadata,
        const std::unordered_set<GroupId>& brokenGroups
    ) {
        size_t preservedBegin = collectText ? result.rendered.text.size() : 0;
        switch (atom.kind) {
            case FlatAtom::Kind::Text: {
                bool closingDelimiter = atom.text.size() == 1 && !cursor.delimiters.empty() &&
                                        atom.text.front() == cursor.delimiters.back().close;
                if (closingDelimiter && cursor.atLineStart && cursor.delimiters.back().aligned)
                    cursor.pendingIndent = cursor.delimiters.back().column;
                applyIndent();
                size_t tokenColumn = cursor.column;
                append(atom.text, atom.memberId);
                if (closingDelimiter) {
                    cursor.delimiters.pop_back();
                }
                else if (atom.text == "(" || atom.text == "{" || atom.text == "[" ||
                         atom.text == "'{") {
                    bool assignmentPattern = atom.text == "'{";
                    auto patternAnchor = cursor.anchors.end();
                    if (assignmentPattern && !cursor.anchorStack.empty())
                        patternAnchor = cursor.anchors.find(cursor.anchorStack.back().first);
                    bool anchoredPattern = patternAnchor != cursor.anchors.end();
                    bool aligned = anchoredPattern || cursor.pendingAlignedDelimiter ||
                                   (!cursor.delimiters.empty() && cursor.delimiters.back().aligned);
                    size_t delimiterColumn = anchoredPattern ? patternAnchor->second : tokenColumn;
                    size_t contentIndent = anchoredPattern
                                               ? delimiterColumn + config.indentWidth.get()
                                               : tokenColumn + (atom.text == "(" ? 5 : 4);
                    cursor.delimiters.push_back(
                        {atom.text == "(" ? ')' : (atom.text == "[" ? ']' : '}'), delimiterColumn,
                         contentIndent, aligned}
                    );
                }
                cursor.pendingAlignedDelimiter = false;
                break;
            }
            case FlatAtom::Kind::Verbatim:
                append(atom.text, atom.memberId);
                break;
            case FlatAtom::Kind::MemberVerbatim:
                if (cursor.atLineStart)
                    cursor.pendingIndent = static_cast<size_t>(std::max(atom.indent, 0));
                append(atom.text, atom.memberId);
                break;
            case FlatAtom::Kind::AbsoluteText:
                cursor.pendingIndent = 0;
                cursor.column = 0;
                cursor.atLineStart = false;
                append(atom.text, atom.memberId);
                break;
            case FlatAtom::Kind::SoftLine: {
                bool split = options.breaks.contains(atom.breakId);
                if (!split && atom.groupId) {
                    split = metadata.forcedGroups.contains(atom.groupId) ||
                            brokenGroups.contains(atom.groupId);
                }
                if (split) {
                    newline(1, breakIndent(atom));
                    result.rendered.breaks.insert(atom.breakId);
                    result.rendered.renderedBreaks.push_back(
                        {atom.breakId, collectText ? result.rendered.text.size() : 0, atom.memberId}
                    );
                    result.cost.breaks++;
                    result.cost.penalizedBreaks += atom.preferFlat;
                    if (atom.memberId) {
                        result.memberCosts[atom.memberId].breaks++;
                        result.memberCosts[atom.memberId].penalizedBreaks += atom.preferFlat;
                    }
                }
                else {
                    append(atom.text, atom.memberId);
                }
                break;
            }
            case FlatAtom::Kind::HardLine:
                newline(atom.hardLineCount, breakIndent(atom));
                break;
            case FlatAtom::Kind::AnchorStart: {
                applyIndent();
                auto it = cursor.anchors.find(atom.anchorId);
                cursor.anchorStack.emplace_back(
                    atom.anchorId, it == cursor.anchors.end() ? std::optional<size_t>{}
                                                              : std::optional<size_t>{it->second}
                );
                auto target = static_cast<int64_t>(cursor.column) + atom.priority;
                bool fits = target >= 0 && (!atom.anchorFitWidth || !config.columnLimit.get() ||
                                            static_cast<size_t>(target) + atom.anchorFitWidth <=
                                                config.columnLimit.get());
                if (fits)
                    cursor.anchors[atom.anchorId] = static_cast<size_t>(target);
                break;
            }
            case FlatAtom::Kind::AnchorEnd: {
                if (!cursor.anchorStack.empty()) {
                    auto [id, old] = cursor.anchorStack.back();
                    cursor.anchorStack.pop_back();
                    if (old)
                        cursor.anchors[id] = *old;
                    else
                        cursor.anchors.erase(id);
                }
                break;
            }
            case FlatAtom::Kind::Alignment: {
                applyIndent();
                auto it = options.padding.find(atom.alignmentId);
                if (it != options.padding.end() && it->second) {
                    if (collectText)
                        result.rendered.text.append(it->second, ' ');
                    cursor.column += it->second;
                }
                if (options.alignedContinuations.contains(atom.alignmentId)) {
                    if (atom.syntaxKind == slang::syntax::SyntaxKind::AssignmentPatternItem &&
                        atom.memberId) {
                        memberContinuationIndents[atom.memberId] = cursor.column + 2;
                    }
                    else {
                        cursor.pendingAlignedDelimiter = true;
                    }
                }
                result.rendered.alignmentAnchors.push_back(
                    {atom.alignmentId, atom.alignmentColumn, atom.syntaxKind, atom.alignmentGroup,
                     atom.memberId, line, cursor.column,
                     collectText ? result.rendered.text.size() : 0, atom.minimumPadding}
                );
                break;
            }
        }
        if (collectText && atom.preserveWhitespace)
            result.rendered.preservedRanges.emplace_back(
                preservedBegin, result.rendered.text.size()
            );
    }

    void finish() {
        finishLine(result.cost, cursor.column, config.columnLimit.get());
        for (auto member : lineMembers)
            finishLine(result.memberCosts[member], cursor.column, config.columnLimit.get());
    }
};

RenderResult renderAtoms(
    const std::vector<FlatAtom>& atoms,
    const Config& config,
    const RenderOptions& options,
    bool collectText,
    const RenderMetadata* suppliedMetadata = nullptr,
    const RenderSlice& slice = {}
) {
    RenderMetadata localMetadata;
    if (!suppliedMetadata) {
        localMetadata = collectRenderMetadata(atoms);
        suppliedMetadata = &localMetadata;
    }
    std::unordered_set<GroupId> brokenGroups;
    for (auto breakId : options.breaks) {
        if (auto it = suppliedMetadata->breakGroups.find(breakId);
            it != suppliedMetadata->breakGroups.end()) {
            brokenGroups.insert(it->second);
        }
    }

    RenderRun run{
        config, options, collectText, slice.initialCursor ? *slice.initialCursor : RenderCursor{}
    };
    size_t end = std::min(slice.end, atoms.size());
    for (size_t atomIndex = std::min(slice.begin, end); atomIndex < end; atomIndex++) {
        if (slice.capturePoints && slice.capturedCursors) {
            if (auto it = slice.capturePoints->find(atomIndex); it != slice.capturePoints->end()) {
                for (auto member : it->second)
                    slice.capturedCursors->insert_or_assign(member, run.cursor);
            }
        }
        run.render(atoms[atomIndex], *suppliedMetadata, brokenGroups);
    }
    if (slice.finish)
        run.finish();
    if (slice.finalCursor)
        *slice.finalCursor = run.cursor;
    return std::move(run.result);
}

struct Action {
    MemberId member = 0;
    int priority = 0;
    std::vector<BreakId> breaks;
    bool preferFlat = false;
};

struct MemberRange {
    size_t begin = std::numeric_limits<size_t>::max();
    size_t end = 0;
};

std::vector<Action> collectActions(
    const std::vector<FlatAtom>& atoms,
    const std::unordered_set<BreakId>& fixed
) {
    std::map<GroupId, Action> groups;
    std::vector<Action> actions;
    for (const auto& atom : atoms) {
        if (atom.kind != FlatAtom::Kind::SoftLine || fixed.contains(atom.breakId))
            continue;
        if (!atom.groupId) {
            actions.push_back({atom.memberId, atom.priority, {atom.breakId}, atom.preferFlat});
            continue;
        }
        auto& action = groups[atom.groupId];
        if (action.breaks.empty()) {
            action.member = atom.memberId;
            action.priority = atom.priority;
        }
        else {
            action.priority = std::min(action.priority, atom.priority);
        }
        action.preferFlat = action.preferFlat || atom.preferFlat;
        action.breaks.push_back(atom.breakId);
    }
    for (auto& [id, action] : groups)
        actions.push_back(std::move(action));
    std::ranges::sort(actions, [](const Action& left, const Action& right) {
        if (auto ordering = std::tie(left.member, left.priority) <=
                            std::tie(right.member, right.priority);
            std::tie(left.member, left.priority) != std::tie(right.member, right.priority)) {
            return ordering;
        }
        // Explore the assignment alternative before pruning combinations of expression breaks.
        if (left.preferFlat != right.preferFlat)
            return left.preferFlat;
        return left.breaks.front() > right.breaks.front();
    });
    return actions;
}

std::unordered_map<MemberId, MemberRange> collectMemberRanges(
    const std::vector<FlatAtom>& atoms,
    const std::vector<Action>& actions
) {
    std::unordered_map<MemberId, MemberRange> ranges;
    std::unordered_map<BreakId, MemberId> breakMembers;
    for (const auto& action : actions) {
        ranges.try_emplace(action.member);
        for (auto breakId : action.breaks)
            breakMembers.emplace(breakId, action.member);
    }

    auto include = [&](MemberId member, size_t atomIndex) {
        auto& range = ranges.at(member);
        range.begin = std::min(range.begin, atomIndex);
        range.end = std::max(range.end, atomIndex + 1);
    };
    for (size_t atomIndex = 0; atomIndex < atoms.size(); atomIndex++) {
        const auto& atom = atoms[atomIndex];
        if (ranges.contains(atom.memberId))
            include(atom.memberId, atomIndex);
        if (atom.kind == FlatAtom::Kind::SoftLine) {
            if (auto it = breakMembers.find(atom.breakId); it != breakMembers.end())
                include(it->second, atomIndex);
        }
    }

    for (auto& [member, range] : ranges) {
        if (range.begin == std::numeric_limits<size_t>::max())
            continue;
        if (range.end && atoms[range.end - 1].kind == FlatAtom::Kind::HardLine)
            continue;
        while (range.end < atoms.size()) {
            if (atoms[range.end++].kind == FlatAtom::Kind::HardLine)
                break;
        }
    }
    return ranges;
}

Cost memberCost(const RenderResult& result, MemberId member) {
    if (!member)
        return result.cost;
    if (auto it = result.memberCosts.find(member); it != result.memberCosts.end())
        return it->second;
    return {};
}

RenderOptions solve(const std::vector<FlatAtom>& atoms, const Config& config, RenderOptions base) {
    if (!config.columnLimit.get())
        return base;

    auto actions = collectActions(atoms, base.breaks);
    if (actions.empty())
        return base;

    auto metadata = collectRenderMetadata(atoms);
    auto memberRanges = collectMemberRanges(atoms, actions);
    std::vector<std::pair<size_t, MemberId>> orderedRanges;
    for (const auto& [member, range] : memberRanges)
        orderedRanges.emplace_back(range.begin, member);
    std::ranges::sort(orderedRanges);
    std::vector<MemberId> activeRanges;
    std::unordered_map<MemberId, std::vector<MemberId>> overlappingMembers;
    for (auto [begin, member] : orderedRanges) {
        std::erase_if(activeRanges, [&](MemberId active) {
            return memberRanges.at(active).end <= begin;
        });
        for (auto active : activeRanges) {
            overlappingMembers[member].push_back(active);
            overlappingMembers[active].push_back(member);
        }
        activeRanges.push_back(member);
    }
    std::unordered_set<MemberId> staleCosts;
    std::unordered_map<size_t, std::vector<MemberId>> capturePoints;
    for (const auto& [member, range] : memberRanges) {
        if (range.begin != std::numeric_limits<size_t>::max())
            capturePoints[range.begin].push_back(member);
    }
    std::unordered_map<MemberId, RenderCursor> memberCursors;
    RenderSlice baselineSlice;
    baselineSlice.capturePoints = &capturePoints;
    baselineSlice.capturedCursors = &memberCursors;
    auto baselineRender = renderAtoms(atoms, config, base, false, &metadata, baselineSlice);
    size_t memberBegin = 0;
    while (memberBegin < actions.size()) {
        MemberId member = actions[memberBegin].member;
        size_t memberEnd = memberBegin + 1;
        while (memberEnd < actions.size() && actions[memberEnd].member == member)
            memberEnd++;

        auto baseline = memberCost(baselineRender, member);
        if (baseline.worstOverflow == 0 && !staleCosts.contains(member)) {
            memberBegin = memberEnd;
            continue;
        }

        auto range = memberRanges.find(member);
        auto initialCursor = memberCursors.find(member);
        bool renderLocally = member && range != memberRanges.end() &&
                             initialCursor != memberCursors.end() &&
                             range->second.begin != std::numeric_limits<size_t>::max();
        RenderOptions localBase;
        RenderCursor originalEnd;
        RenderSlice localSlice;
        if (renderLocally) {
            localSlice.begin = range->second.begin;
            localSlice.end = range->second.end;
            localSlice.initialCursor = &initialCursor->second;
            localSlice.finalCursor = &originalEnd;
            localSlice.finish = localSlice.end == atoms.size();
            for (size_t i = localSlice.begin; i < localSlice.end; i++) {
                const auto& atom = atoms[i];
                if (atom.breakId && base.breaks.contains(atom.breakId))
                    localBase.breaks.insert(atom.breakId);
                if (atom.conditionalIndentBreak &&
                    base.breaks.contains(atom.conditionalIndentBreak))
                    localBase.breaks.insert(atom.conditionalIndentBreak);
                if (auto it = base.padding.find(atom.alignmentId); it != base.padding.end())
                    localBase.padding.insert(*it);
                if (base.alignedContinuations.contains(atom.alignmentId))
                    localBase.alignedContinuations.insert(atom.alignmentId);
            }
            renderAtoms(atoms, config, localBase, false, &metadata, localSlice);
        }
        size_t renderAtomCount = atoms.size();
        if (renderLocally)
            renderAtomCount = range->second.end - range->second.begin;
        auto renderCost = [&](const RenderOptions& options) {
            if (!renderLocally)
                return memberCost(renderAtoms(atoms, config, options, false, &metadata), member);

            RenderSlice memberSlice;
            memberSlice.begin = range->second.begin;
            memberSlice.end = range->second.end;
            memberSlice.initialCursor = &initialCursor->second;
            memberSlice.finish = memberSlice.end == atoms.size();
            return memberCost(
                renderAtoms(atoms, config, options, false, &metadata, memberSlice), member
            );
        };
        if (staleCosts.erase(member))
            baseline = renderCost(renderLocally ? localBase : base);
        if (baseline.worstOverflow == 0) {
            memberBegin = memberEnd;
            continue;
        }

        struct State {
            RenderOptions options;
            Cost cost;
        };
        std::vector<State> states{{renderLocally ? localBase : base, baseline}};
        constexpr size_t maxCandidateRenders = 4096;
        constexpr size_t maxCandidateAtomVisits = 4 * 1024 * 1024;
        size_t candidateBudget = std::min(
            maxCandidateRenders,
            std::max<size_t>(1, maxCandidateAtomVisits / std::max<size_t>(renderAtomCount, 1))
        );
        size_t candidateRenders = 0;
        bool greedyTiers = false;
        size_t tierBegin = memberBegin;
        while (tierBegin < memberEnd) {
            size_t tierEnd = tierBegin + 1;
            while (tierEnd < memberEnd &&
                   actions[tierEnd].priority == actions[tierBegin].priority) {
                tierEnd++;
            }

            if (greedyTiers) {
                auto candidate = std::move(states.front().options);
                for (size_t actionIndex = tierBegin; actionIndex < tierEnd; actionIndex++) {
                    candidate.breaks.insert(
                        actions[actionIndex].breaks.begin(), actions[actionIndex].breaks.end()
                    );
                }
                states = {{std::move(candidate), {}}};
                states.front().cost = renderCost(states.front().options);
            }
            else {
                bool budgetExhausted = false;
                size_t actionIndex = tierBegin;
                for (; actionIndex < tierEnd && !budgetExhausted; actionIndex++) {
                    size_t oldSize = states.size();
                    for (size_t stateIndex = 0; stateIndex < oldSize; stateIndex++) {
                        if (states[stateIndex].cost.worstOverflow == 0)
                            continue;
                        if (candidateRenders == candidateBudget) {
                            budgetExhausted = true;
                            break;
                        }
                        auto candidate = states[stateIndex].options;
                        candidate.breaks.insert(
                            actions[actionIndex].breaks.begin(), actions[actionIndex].breaks.end()
                        );
                        states.push_back({candidate, renderCost(candidate)});
                        candidateRenders++;
                    }
                    std::ranges::sort(states, [](const State& left, const State& right) {
                        return left.cost < right.cost;
                    });
                    constexpr size_t beamWidth = 512;
                    if (states.size() > beamWidth)
                        states.resize(beamWidth);
                    if (budgetExhausted)
                        break;
                }
                if (budgetExhausted) {
                    auto candidate = std::move(states.front().options);
                    for (size_t remaining = actionIndex; remaining < tierEnd; remaining++) {
                        candidate.breaks.insert(
                            actions[remaining].breaks.begin(), actions[remaining].breaks.end()
                        );
                    }
                    states = {{std::move(candidate), {}}};
                    states.front().cost = renderCost(states.front().options);
                    greedyTiers = true;
                }
            }
            if (states.front().cost.worstOverflow == 0)
                break;
            tierBegin = tierEnd;
        }

        bool refresh = true;
        if (renderLocally) {
            RenderCursor updatedEnd;
            localSlice.finalCursor = &updatedEnd;
            localSlice.capturePoints = &capturePoints;
            localSlice.capturedCursors = &memberCursors;
            renderAtoms(atoms, config, states.front().options, false, &metadata, localSlice);
            base.breaks.insert(
                states.front().options.breaks.begin(), states.front().options.breaks.end()
            );
            // An unchanged end cursor keeps later slices valid, but nested and
            // enclosing members still need fresh costs for the changed atoms.
            refresh = originalEnd != updatedEnd;
            if (!refresh) {
                for (auto overlapping : overlappingMembers[member])
                    staleCosts.insert(overlapping);
            }
        }
        else {
            base = std::move(states.front().options);
        }
        if (refresh) {
            staleCosts.clear();
            memberCursors.clear();
            baselineRender = renderAtoms(atoms, config, base, false, &metadata, baselineSlice);
        }
        memberBegin = memberEnd;
    }
    return base;
}

struct ComputedAlignment {
    std::unordered_map<AlignmentId, size_t> padding;
    std::unordered_set<AlignmentId> continuations;
};

ComputedAlignment computeAlignment(
    const FormatDocument& document,
    const RenderedDocument& layout,
    const Config& config
) {
    struct GroupKey {
        slang::syntax::SyntaxKind kind;
        uint32_t column;
        AlignmentGroupId group;
        bool operator<(const GroupKey& rhs) const {
            return std::tie(kind, column, group) < std::tie(rhs.kind, rhs.column, rhs.group);
        }
    };
    std::map<GroupKey, std::vector<const RenderedAlignmentAnchor*>> groups;
    for (const auto& anchor : layout.alignmentAnchors)
        groups[{anchor.rowKind, anchor.columnIndex, anchor.group}].push_back(&anchor);

    std::vector<std::string_view> lines;
    // Offset of each line's terminating '\n'; the final entry is the text size.
    std::vector<size_t> lineEnds;
    size_t lineStart = 0;
    while (lineStart <= layout.text.size()) {
        size_t lineEnd = layout.text.find('\n', lineStart);
        if (lineEnd == std::string::npos)
            lineEnd = layout.text.size();
        lines.emplace_back(layout.text.data() + lineStart, lineEnd - lineStart);
        lineEnds.push_back(lineEnd);
        if (lineEnd == layout.text.size())
            break;
        lineStart = lineEnd + 1;
    }
    // Equivalent to layout.text.find('\n', offset) clamped to the text size, without
    // rescanning a long line once per anchor.
    auto lineEndAt = [&](size_t offset) {
        auto it = std::ranges::lower_bound(lineEnds, offset);
        return it == lineEnds.end() ? layout.text.size() : *it;
    };
    auto isConditionalDirectiveLine = [](std::string_view text) {
        for (std::string_view directive : {"`ifdef", "`ifndef", "`elsif", "`else", "`endif"}) {
            if (text.starts_with(directive) &&
                (text.size() == directive.size() || !slang::isValidCIdChar(text[directive.size()])))
                return true;
        }
        return false;
    };
    auto separatorCount = [&](size_t previousLine, size_t nextLine, int limit,
                              bool ignoreContent = false) {
        int separators = 0;
        int commentLines = 0;
        auto finishComment = [&] {
            if (commentLines > 0)
                separators += commentLines - 1;
            commentLines = 0;
        };
        for (size_t line = previousLine + 1; line < nextLine && line < lines.size(); line++) {
            auto text = lines[line];
            while (!text.empty() && slang::isTabOrSpace(text.front()))
                text.remove_prefix(1);
            if (text.empty()) {
                finishComment();
                separators++;
            }
            else if (text.starts_with("//") || text.starts_with("/*") || text.starts_with('*') ||
                     text.starts_with("*/")) {
                commentLines++;
            }
            else if (isConditionalDirectiveLine(text)) {
                // A conditional directive between two rows does not end the group.
                continue;
            }
            else {
                if (!ignoreContent)
                    return limit;
            }
        }
        finishComment();
        return separators;
    };
    auto leadingIndent = [&](size_t line) {
        size_t indent = 0;
        while (line < lines.size() && indent < lines[line].size() &&
               slang::isTabOrSpace(lines[line][indent])) {
            indent++;
        }
        return indent;
    };
    auto isTerminalAssignmentAnchor = [&](const RenderedAlignmentAnchor& anchor) {
        if (anchor.columnIndex < 2 || anchor.outputOffset >= layout.text.size())
            return false;
        size_t end = lineEndAt(anchor.outputOffset);
        auto suffix =
            std::string_view(layout.text).substr(anchor.outputOffset, end - anchor.outputOffset);
        while (!suffix.empty() && slang::isTabOrSpace(suffix.back()))
            suffix.remove_suffix(1);
        // Test the cheap suffix first so long single-line lists are not rescanned per anchor.
        return suffix == "=" || suffix == "<=" ||
               (suffix.ends_with('{') && suffix.find('=') != std::string_view::npos);
    };
    auto lineSuffix = [&](const RenderedAlignmentAnchor& anchor) {
        size_t end = lineEndAt(anchor.outputOffset);
        return std::string_view(layout.text).substr(anchor.outputOffset, end - anchor.outputOffset);
    };
    std::unordered_set<MemberId> membersWithBreaks;
    for (const auto& lineBreak : layout.renderedBreaks) {
        if (lineBreak.member)
            membersWithBreaks.insert(lineBreak.member);
    }
    std::unordered_set<MemberId> wrappedDataDeclarations;
    for (const auto& anchor : layout.alignmentAnchors) {
        auto suffix = lineSuffix(anchor);
        while (!suffix.empty() && slang::isTabOrSpace(suffix.front()))
            suffix.remove_prefix(1);
        bool assignmentAnchor = suffix.starts_with('=');
        if (anchor.rowKind == slang::syntax::SyntaxKind::DataDeclaration && assignmentAnchor &&
            (membersWithBreaks.contains(anchor.member) || isTerminalAssignmentAnchor(anchor))) {
            wrappedDataDeclarations.insert(anchor.member);
        }
    }

    ComputedAlignment result;
    std::map<size_t, size_t> rowShifts;
    struct FieldColumn {
        size_t openingLine;
        size_t valueColumn;
    };
    std::unordered_map<AlignmentGroupId, FieldColumn> enclosingColumns;
    std::map<std::pair<slang::syntax::SyntaxKind, AlignmentGroupId>, std::set<size_t>>
        widthBoundaries;
    for (auto& [key, anchors] : groups) {
        bool matrixColumn = key.column == 0 &&
                            (key.kind == slang::syntax::SyntaxKind::AssignmentPatternExpression ||
                             key.kind == slang::syntax::SyntaxKind::ConcatenationExpression);
        bool declarationColumn = key.kind == slang::syntax::SyntaxKind::DataDeclaration ||
                                 key.kind == slang::syntax::SyntaxKind::TypedefDeclaration ||
                                 key.kind == slang::syntax::SyntaxKind::StructUnionMember ||
                                 key.kind == slang::syntax::SyntaxKind::ImplicitAnsiPort;
        if (key.column == 100) {
            std::unordered_set<MemberId> members;
            for (const auto* anchor : anchors)
                members.insert(anchor->member);
            if (members.size() < 2)
                continue;
        }
        std::ranges::sort(anchors, {}, [](const auto* anchor) { return anchor->line; });
        auto& boundaries = widthBoundaries[{key.kind, key.group}];
        std::vector<const RenderedAlignmentAnchor*> rows;
        for (const auto* anchor : anchors) {
            if ((key.kind == slang::syntax::SyntaxKind::DataDeclaration &&
                 wrappedDataDeclarations.contains(anchor->member)) ||
                (matrixColumn && membersWithBreaks.contains(anchor->member))) {
                continue;
            }
            auto line = lines[anchor->line];
            while (!line.empty() && slang::isTabOrSpace(line.front()))
                line.remove_prefix(1);
            if (line.starts_with('`'))
                continue;
            if (!rows.empty() && rows.back()->line == anchor->line)
                continue;
            rows.push_back(anchor);
        }
        size_t groupBegin = 0;
        while (groupBegin < rows.size()) {
            size_t groupEnd = groupBegin + 1;
            bool proceduralBlock = constants::isProceduralBlockAlignKind(key.kind);
            bool statement = key.kind == slang::syntax::SyntaxKind::ExpressionStatement ||
                             key.kind == slang::syntax::SyntaxKind::ParameterDeclarationStatement ||
                             key.kind == slang::syntax::SyntaxKind::DataDeclaration;
            int threshold = statement ? config.alignment.get().statementGapLines.get()
                                      : config.alignment.get().listGapLines.get();
            threshold = std::max(threshold, 1);
            if (isTerminalAssignmentAnchor(*rows[groupBegin])) {
                groupBegin = groupEnd;
                continue;
            }
            size_t sectionBegin = groupBegin;
            size_t minimumColumn = rows[groupBegin]->column + rowShifts[rows[groupBegin]->line];
            size_t maximumColumn = minimumColumn;
            const auto& paddingLimit = config.alignment.get().paddingLimit.get();
            while (groupEnd < rows.size()) {
                auto boundary = boundaries.upper_bound(rows[groupEnd - 1]->line);
                if (boundary != boundaries.end() && *boundary <= rows[groupEnd]->line)
                    break;
                size_t nextColumn = rows[groupEnd]->column + rowShifts[rows[groupEnd]->line];
                size_t nextMinimum = std::min(minimumColumn, nextColumn);
                size_t nextMaximum = std::max(maximumColumn, nextColumn);
                if (paddingLimit && *paddingLimit > 0 &&
                    nextMaximum - nextMinimum >= static_cast<size_t>(*paddingLimit))
                    break;
                minimumColumn = nextMinimum;
                maximumColumn = nextMaximum;
                auto nextLine = lines[rows[groupEnd]->line];
                while (!nextLine.empty() && slang::isTabOrSpace(nextLine.front())) {
                    nextLine.remove_prefix(1);
                }
                bool multilineRow = nextLine.starts_with('}') ||
                                    key.kind == slang::syntax::SyntaxKind::StandardCaseItem ||
                                    key.kind == slang::syntax::SyntaxKind::NamedPortConnection ||
                                    key.kind == slang::syntax::SyntaxKind::NamedParamAssignment;
                if ((key.column == 100 ||
                     key.kind == slang::syntax::SyntaxKind::AssignmentPatternItem) &&
                    leadingIndent(rows[groupEnd - 1]->line) !=
                        leadingIndent(rows[groupEnd]->line)) {
                    break;
                }
                // Port and struct comments follow declaration groups despite varying name lengths.
                if (key.column == 100 && key.kind != slang::syntax::SyntaxKind::ImplicitAnsiPort &&
                    key.kind != slang::syntax::SyntaxKind::StructUnionMember) {
                    size_t previousColumn = rows[groupEnd - 1]->column +
                                            rowShifts[rows[groupEnd - 1]->line];
                    size_t nextColumn = rows[groupEnd]->column + rowShifts[rows[groupEnd]->line];
                    size_t gap = std::max(previousColumn, nextColumn) -
                                 std::min(previousColumn, nextColumn);
                    if (gap > std::max<size_t>(config.indentWidth.get(), 1))
                        break;
                }
                bool ignoreContent = multilineRow ||
                                     key.kind == slang::syntax::SyntaxKind::AssignmentPatternItem;
                int separators = separatorCount(
                    rows[groupEnd - 1]->line, rows[groupEnd]->line, threshold, ignoreContent
                );
                if (separators >= threshold)
                    break;
                if (proceduralBlock && separators > 0) {
                    bool leftSectionSingleton = groupEnd - sectionBegin == 1;
                    bool rightSectionSingleton =
                        groupEnd + 1 == rows.size() ||
                        separatorCount(rows[groupEnd]->line, rows[groupEnd + 1]->line, threshold) >
                            0;
                    if (leftSectionSingleton || rightSectionSingleton)
                        break;
                    sectionBegin = groupEnd;
                }
                if (isTerminalAssignmentAnchor(*rows[groupEnd])) {
                    groupEnd++;
                    break;
                }
                groupEnd++;
            }
            if (key.kind == slang::syntax::SyntaxKind::ImplicitAnsiPort && key.column == 1) {
                auto found = groups.find({key.kind, 2, key.group});
                if (found != groups.end()) {
                    auto declarators = found->second;
                    std::ranges::sort(declarators, {}, [](const auto* anchor) {
                        return anchor->line;
                    });
                    auto pivot = std::ranges::find_if(declarators, [&](const auto* anchor) {
                        return anchor->member == rows[groupBegin]->member;
                    });
                    if (pivot != declarators.end()) {
                        size_t begin = static_cast<size_t>(pivot - declarators.begin());
                        size_t end = begin + 1;
                        while (begin > 0 &&
                               separatorCount(
                                   declarators[begin - 1]->line, declarators[begin]->line, threshold
                               ) < threshold) {
                            begin--;
                        }
                        while (end < declarators.size() &&
                               separatorCount(
                                   declarators[end - 1]->line, declarators[end]->line, threshold
                               ) < threshold) {
                            end++;
                        }
                        std::unordered_set<MemberId> dimensionMembers;
                        std::unordered_set<MemberId> declaratorMembers;
                        for (size_t i = groupBegin; i < groupEnd; i++)
                            dimensionMembers.insert(rows[i]->member);
                        for (size_t i = begin; i < end; i++)
                            declaratorMembers.insert(declarators[i]->member);
                        if (dimensionMembers != declaratorMembers) {
                            groupBegin = groupEnd;
                            continue;
                        }
                    }
                }
            }
            bool enumValueColumn = key.kind == slang::syntax::SyntaxKind::Declarator &&
                                   key.column == 2;
            bool parameterValueColumn = key.kind ==
                                            slang::syntax::SyntaxKind::ParameterDeclaration &&
                                        key.column == 2;
            auto rangeOverflows = [&](size_t begin, size_t end) {
                if (!config.columnLimit.get())
                    return false;
                size_t maxColumn = 0;
                for (size_t i = begin; i < end; i++) {
                    maxColumn = std::max(maxColumn, rows[i]->column + rowShifts[rows[i]->line]);
                }
                for (size_t i = begin; i < end; i++) {
                    auto line = rows[i]->line;
                    if (document.nestedFieldGroups.contains(rows[i]->id) ||
                        isTerminalAssignmentAnchor(*rows[i]) ||
                        ((enumValueColumn || parameterValueColumn) &&
                         lineSuffix(*rows[i]).find('=') == std::string_view::npos)) {
                        continue;
                    }
                    size_t currentWidth = lines[line].size() + rowShifts[line];
                    size_t padding = maxColumn - rows[i]->column - rowShifts[line] +
                                     rows[i]->minimumPadding;
                    if (padding &&
                        (declarationColumn || currentWidth <= config.columnLimit.get()) &&
                        currentWidth + padding > config.columnLimit.get()) {
                        return true;
                    }
                }
                return false;
            };
            if (rangeOverflows(groupBegin, groupEnd)) {
                for (size_t boundary = groupBegin + 1; boundary < groupEnd; boundary++) {
                    if (separatorCount(rows[boundary - 1]->line, rows[boundary]->line, threshold) >
                        0) {
                        groupEnd = boundary;
                        break;
                    }
                }
            }
            // Keep the longest contiguous prefix that fits, then regroup the remaining rows.
            if (declarationColumn && rangeOverflows(groupBegin, groupEnd)) {
                size_t begin = groupBegin + 1;
                size_t end = groupEnd;
                while (begin < end) {
                    size_t middle = begin + (end - begin + 1) / 2;
                    if (rangeOverflows(groupBegin, middle))
                        end = middle - 1;
                    else
                        begin = middle;
                }
                if (begin < groupEnd)
                    boundaries.insert(rows[begin]->line);
                groupEnd = begin;
                if (rangeOverflows(groupBegin, groupEnd)) {
                    groupBegin = groupEnd;
                    continue;
                }
            }
            if (groupEnd - groupBegin > 1 &&
                key.kind == slang::syntax::SyntaxKind::DataDeclaration && key.column > 1 &&
                key.column % 2 == 1) {
                auto firstColumn = groups.find({key.kind, 1, key.group});
                if (firstColumn != groups.end()) {
                    std::unordered_set<size_t> firstColumnLines;
                    std::unordered_set<size_t> currentColumnLines;
                    size_t firstLine = rows[groupBegin]->line;
                    size_t lastLine = rows[groupEnd - 1]->line;
                    for (const auto* anchor : firstColumn->second) {
                        if (anchor->line >= firstLine && anchor->line <= lastLine)
                            firstColumnLines.insert(anchor->line);
                    }
                    for (size_t i = groupBegin; i < groupEnd; i++)
                        currentColumnLines.insert(rows[i]->line);
                    bool mixedShape = firstColumnLines != currentColumnLines;
                    // Groups are ordered by kind first, so only visit this kind's columns.
                    for (auto other = groups.lower_bound({key.kind, 2, 0});
                         other != groups.end() && other->first.kind == key.kind; ++other) {
                        const auto& [otherKey, otherAnchors] = *other;
                        if (otherKey.group != key.group || otherKey.column <= 1 ||
                            otherKey.column % 2 == 0) {
                            continue;
                        }
                        std::unordered_set<size_t> otherLines;
                        for (const auto* anchor : otherAnchors) {
                            if (anchor->line >= firstLine && anchor->line <= lastLine)
                                otherLines.insert(anchor->line);
                        }
                        if (!otherLines.empty() && otherLines != firstColumnLines) {
                            mixedShape = true;
                            break;
                        }
                    }
                    if (mixedShape) {
                        groupBegin = groupEnd;
                        continue;
                    }
                }
            }
            size_t preferredColumn = 0;
            if (key.kind == slang::syntax::SyntaxKind::AssignmentPatternItem && key.column == 1) {
                auto parent = enclosingColumns.find(key.group);
                if (parent != enclosingColumns.end() &&
                    parent->second.openingLine < rows[groupBegin]->line)
                    preferredColumn = parent->second.valueColumn;
            }
            size_t maxColumn = 0;
            for (size_t i = groupBegin; i < groupEnd; i++) {
                auto line = rows[i]->line;
                size_t column = rows[i]->column + rowShifts[line];
                maxColumn = std::max(maxColumn, column);
                if (preferredColumn > column && !document.nestedFieldGroups.contains(rows[i]->id)) {
                    size_t extra = preferredColumn - column;
                    if ((paddingLimit && extra >= static_cast<size_t>(*paddingLimit)) ||
                        (config.columnLimit.get() &&
                         lines[line].size() + rowShifts[line] + extra > config.columnLimit.get()))
                        preferredColumn = 0;
                }
            }
            if (groupEnd - groupBegin == 1 && preferredColumn <= maxColumn &&
                !document.nestedFieldGroups.contains(rows[groupBegin]->id)) {
                const auto* row = rows[groupBegin];
                auto line = lines[row->line];
                while (!line.empty() && slang::isTabOrSpace(line.front()))
                    line.remove_prefix(1);
                bool hasSeparator = row->outputOffset > 0 &&
                                    slang::isTabOrSpace(layout.text[row->outputOffset - 1]);
                if (row->minimumPadding &&
                    key.kind == slang::syntax::SyntaxKind::NamedParamAssignment &&
                    key.column == 1 && line.starts_with('.') && !hasSeparator) {
                    result.padding[row->id] = row->minimumPadding;
                }
                else if (key.column == 0 && row->minimumPadding) {
                    result.padding[row->id] = row->minimumPadding;
                }
                groupBegin = groupEnd;
                continue;
            }
            if (enumValueColumn) {
                size_t initializedRows = 0;
                for (size_t i = groupBegin; i < groupEnd; i++) {
                    if (lineSuffix(*rows[i]).find('=') != std::string_view::npos)
                        initializedRows++;
                }
                if (initializedRows < 2) {
                    groupBegin = groupEnd;
                    continue;
                }
            }
            maxColumn = std::max(maxColumn, preferredColumn);
            for (size_t i = groupBegin; i < groupEnd; i++) {
                auto line = rows[i]->line;
                if (auto nested = document.nestedFieldGroups.find(rows[i]->id);
                    nested != document.nestedFieldGroups.end()) {
                    // Only the nested fields inherit this column. The opener keeps one space.
                    enclosingColumns.emplace(nested->second, FieldColumn{line, maxColumn});
                    continue;
                }
                if (isTerminalAssignmentAnchor(*rows[i]) ||
                    ((enumValueColumn || parameterValueColumn) &&
                     lineSuffix(*rows[i]).find('=') == std::string_view::npos)) {
                    continue;
                }
                if (key.column == 0 && key.kind == slang::syntax::SyntaxKind::ImplicitAnsiPort) {
                    auto text = lines[line];
                    while (!text.empty() && slang::isTabOrSpace(text.front())) {
                        text.remove_prefix(1);
                    }
                    bool hasDirection = text.starts_with("input ") || text.starts_with("output ") ||
                                        text.starts_with("inout ") || text.starts_with("ref ");
                    if (!hasDirection)
                        continue;
                }
                size_t alignmentPadding = maxColumn - rows[i]->column - rowShifts[line];
                size_t padding = key.column == 0
                                     ? std::max(alignmentPadding, rows[i]->minimumPadding)
                                     : alignmentPadding + rows[i]->minimumPadding;
                bool assignmentLike =
                    key.kind == slang::syntax::SyntaxKind::ExpressionStatement ||
                    key.kind == slang::syntax::SyntaxKind::ParameterDeclarationStatement ||
                    key.kind == slang::syntax::SyntaxKind::ParameterDeclaration;
                size_t currentWidth = lines[line].size() + rowShifts[line];
                if ((assignmentLike || matrixColumn) && config.columnLimit.get() &&
                    currentWidth <= config.columnLimit.get() &&
                    currentWidth + padding > config.columnLimit.get()) {
                    continue;
                }
                const auto& paddingLimit = config.alignment.get().paddingLimit.get();
                if (!paddingLimit || padding < static_cast<size_t>(*paddingLimit)) {
                    result.padding[rows[i]->id] = padding;
                    if (key.column == 1) {
                        auto suffix = lineSuffix(*rows[i]);
                        while (!suffix.empty() && slang::isTabOrSpace(suffix.front())) {
                            suffix.remove_prefix(1);
                        }
                        bool listValue = key.kind ==
                                             slang::syntax::SyntaxKind::AssignmentPatternItem &&
                                         (suffix.starts_with("'{") || suffix.starts_with('{'));
                        if (!listValue)
                            result.continuations.insert(rows[i]->id);
                    }
                    rowShifts[line] += padding;
                }
            }
            groupBegin = groupEnd;
        }
    }
    return result;
}

void normalizeRenderedDocument(RenderedDocument& rendered) {
    auto protectedLines = protectedLineStarts(rendered.text);
    struct OffsetRef {
        size_t original;
        size_t* normalized;
    };
    std::vector<OffsetRef> offsets;
    offsets.reserve(rendered.renderedBreaks.size() + rendered.alignmentAnchors.size());
    for (auto& lineBreak : rendered.renderedBreaks)
        offsets.push_back({lineBreak.outputOffset, &lineBreak.outputOffset});
    for (auto& anchor : rendered.alignmentAnchors)
        offsets.push_back({anchor.outputOffset, &anchor.outputOffset});
    auto originalRanges = rendered.preservedRanges;
    for (auto& [begin, end] : rendered.preservedRanges) {
        offsets.push_back({begin, &begin});
        offsets.push_back({end, &end});
    }
    std::ranges::sort(offsets, {}, &OffsetRef::original);

    std::string normalized;
    normalized.reserve(rendered.text.size());
    size_t pos = 0;
    size_t offsetIndex = 0;
    size_t rangeIndex = 0;
    while (pos < rendered.text.size()) {
        size_t end = rendered.text.find('\n', pos);
        if (end == std::string::npos)
            end = rendered.text.size();
        size_t contentEnd = end;
        while (rangeIndex < originalRanges.size() && originalRanges[rangeIndex].second < end)
            rangeIndex++;
        bool preserve = rangeIndex < originalRanges.size() &&
                        originalRanges[rangeIndex].first < end;
        while (!preserve && !protectedLines.contains(end + 1) && contentEnd > pos &&
               slang::isTabOrSpace(rendered.text[contentEnd - 1]))
            contentEnd--;
        if (contentEnd > pos && rendered.text[contentEnd - 1] == '\\')
            contentEnd = end;
        size_t normalizedLineStart = normalized.size();
        while (offsetIndex < offsets.size() && offsets[offsetIndex].original <= end) {
            size_t sourceOffset = std::clamp(offsets[offsetIndex].original, pos, contentEnd);
            *offsets[offsetIndex].normalized = normalizedLineStart + sourceOffset - pos;
            offsetIndex++;
        }
        normalized.append(rendered.text, pos, contentEnd - pos);
        normalized.push_back('\n');
        pos = end == rendered.text.size() ? end : end + 1;
    }
    while (offsetIndex < offsets.size())
        *offsets[offsetIndex++].normalized = normalized.size();
    rendered.text = std::move(normalized);
}

} // namespace

DocumentBuilder::DocumentBuilder() {
    document_.nodes.push_back({});
}

DocId DocumentBuilder::add(DocNode node) {
    document_.nodes.push_back(std::move(node));
    return static_cast<DocId>(document_.nodes.size() - 1);
}

DocId DocumentBuilder::empty() {
    return 0;
}

DocId DocumentBuilder::text(std::string_view value, slang::syntax::SyntaxKind kind) {
    if (value.empty())
        return empty();
    DocNode node;
    node.kind = DocKind::Text;
    node.text = value;
    node.syntaxKind = kind;
    return add(std::move(node));
}

DocId DocumentBuilder::verbatim(std::string_view value) {
    if (value.empty())
        return empty();
    DocNode node;
    node.kind = DocKind::Verbatim;
    node.text = value;
    return add(std::move(node));
}

DocId DocumentBuilder::memberVerbatim(std::string_view value, int indent) {
    if (value.empty())
        return empty();
    DocNode node;
    node.kind = DocKind::MemberVerbatim;
    node.text = value;
    node.value = indent;
    return add(std::move(node));
}

DocId DocumentBuilder::absoluteText(std::string_view value) {
    if (value.empty())
        return empty();
    DocNode node;
    node.kind = DocKind::AbsoluteText;
    node.text = value;
    return add(std::move(node));
}

DocId DocumentBuilder::preservedText(std::string_view value, bool absolute) {
    auto id = absolute ? absoluteText(value) : verbatim(value);
    if (id)
        document_.nodes[id].preserveWhitespace = true;
    return id;
}

DocId DocumentBuilder::softLine(
    int priority,
    std::string_view flatText,
    GroupId group,
    bool global,
    bool preferFlat
) {
    DocNode node;
    node.kind = DocKind::SoftLine;
    node.text = flatText;
    node.value = priority;
    node.id = nextBreak_++;
    node.group = group;
    node.global = global;
    node.preferFlat = preferFlat;
    return add(std::move(node));
}

DocId DocumentBuilder::hardLine(int count, bool useAnchor) {
    DocNode node;
    node.kind = DocKind::HardLine;
    node.value = std::max(count, 1);
    node.id = useAnchor ? 1 : 0;
    return add(std::move(node));
}

DocId DocumentBuilder::concat(std::vector<DocId> children) {
    std::erase(children, empty());
    if (children.empty())
        return empty();
    if (children.size() == 1)
        return children.front();
    DocNode node;
    node.kind = DocKind::Concat;
    node.children = std::move(children);
    return add(std::move(node));
}

DocId DocumentBuilder::indent(int columns, DocId child) {
    if (!child)
        return child;
    DocNode node;
    node.kind = DocKind::Indent;
    node.value = columns;
    node.children.push_back(child);
    return add(std::move(node));
}

DocId DocumentBuilder::indentIfBreak(DocId line, int columns, DocId child) {
    if (!child || !line || document_.nodes.at(line).kind != DocKind::SoftLine)
        return child;
    DocNode node;
    node.kind = DocKind::IndentIfBreak;
    node.value = columns;
    node.id = document_.nodes.at(line).id;
    node.children.push_back(child);
    return add(std::move(node));
}

DocId DocumentBuilder::relativeAnchor(int offset, DocId child, size_t fitWidth) {
    if (!child)
        return child;
    DocNode node;
    node.kind = DocKind::RelativeAnchor;
    node.value = offset;
    node.id = nextAnchor_++;
    node.width = static_cast<uint32_t>(fitWidth);
    node.children.push_back(child);
    return add(std::move(node));
}

DocId DocumentBuilder::consistentGroup(DocId child) {
    if (!child)
        return child;
    DocNode node;
    node.kind = DocKind::ConsistentGroup;
    node.id = nextGroup_++;
    node.children.push_back(child);
    return add(std::move(node));
}

GroupId DocumentBuilder::createConsistentGroup() {
    return nextGroup_++;
}

AlignmentGroupId DocumentBuilder::createAlignmentGroup(DocId enclosingFieldValue) {
    auto group = nextAlignmentGroup_++;
    if (enclosingFieldValue)
        document_.nestedFieldGroups.emplace(document_.nodes.at(enclosingFieldValue).id, group);
    return group;
}

DocId DocumentBuilder::alignmentAnchor(
    uint32_t column,
    slang::syntax::SyntaxKind rowKind,
    AlignmentGroupId group,
    uint32_t minimumPadding
) {
    DocNode node;
    node.kind = DocKind::AlignmentAnchor;
    node.id = nextAlignment_++;
    node.value = static_cast<int>(column);
    node.width = minimumPadding;
    node.syntaxKind = rowKind;
    node.alignmentGroup = group;
    return add(std::move(node));
}

DocId DocumentBuilder::member(DocId child, slang::syntax::SyntaxKind kind) {
    if (!child)
        return child;
    DocNode node;
    node.kind = DocKind::Member;
    node.id = nextMember_++;
    node.syntaxKind = kind;
    node.children.push_back(child);
    return add(std::move(node));
}

FormatDocument DocumentBuilder::finish(DocId root) && {
    document_.root = root;
    return std::move(document_);
}

RenderedDocument DocumentRenderer::renderLayout(const FormatDocument& document) const {
    std::vector<FlatAtom> atoms;
    flatten(document, document.root, {}, atoms);
    auto options = solve(atoms, config_, {});
    auto result = renderAtoms(atoms, config_, options, true).rendered;
    normalizeRenderedDocument(result);
    if (result.text.empty() || result.text.back() != '\n')
        result.text.push_back('\n');
    return result;
}

RenderedDocument DocumentRenderer::renderAligned(
    const FormatDocument& document,
    const RenderedDocument& layout
) const {
    std::vector<FlatAtom> atoms;
    flatten(document, document.root, {}, atoms);
    RenderOptions options;
    options.breaks = layout.breaks;
    auto alignment = computeAlignment(document, layout, config_);
    options.padding = std::move(alignment.padding);
    options.alignedContinuations = std::move(alignment.continuations);
    options = solve(atoms, config_, std::move(options));
    auto result = renderAtoms(atoms, config_, options, true).rendered;
    normalizeRenderedDocument(result);
    if (result.text.empty() || result.text.back() != '\n')
        result.text.push_back('\n');
    return result;
}

} // namespace format
