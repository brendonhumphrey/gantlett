import Foundation
import CoreGraphics
#if canImport(AppKit)
import AppKit
#else
import UIKit
#endif

/// What the page carries for presentation: the title block across its
/// top, the slide frame its picture is shaped to, and how labels are
/// placed (see docs/spec/presentation-output.md). Saved with the chart
/// under one `page` key, which older builds skip.
nonisolated struct PageSettings: Codable, Equatable, Sendable {
    var showsTitleBlock = false
    /// The title as typed, or nil to follow the tab's name.
    var title: String? = nil
    /// Left out of the block when empty.
    var subtitle = ""
    var date: TitleDate = .none
    /// The date shown when `date` is `.fixed`.
    var fixedDate: Date? = nil
    var slideFrame: SlideFrame = .none
    /// Where schedule items left on Automatic put their labels.
    var labelPosition: LabelPosition = .automatic
    /// Details added after each schedule item's label.
    var labelShowsDates = false
    var labelShowsDuration = false
    var labelShowsProgress = false
    /// A table of names down the left of the page, instead of
    /// labels on the bars (see `LabelColumnLayout`).
    var showsLabelColumn = false
    /// The label column's Name width set by hand, in points, or nil to fit
    /// the longest name (see `LabelColumnLayout`).
    var labelColumnWidth: Double? = nil
    /// Saturdays and Sundays folded out of the time axis (see `DayAxis`).
    var hidesWeekends = false
    /// How the header names a week.
    var weekLabels: WeekLabels = .date
    /// The month (1–12) the fiscal year starts in; January is the
    /// calendar year. Only the header's quarters and years count from it.
    var fiscalYearStartMonth = 1

    init() {}

    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        showsTitleBlock = try container.decodeIfPresent(Bool.self, forKey: .showsTitleBlock) ?? false
        title = try container.decodeIfPresent(String.self, forKey: .title)
        subtitle = try container.decodeIfPresent(String.self, forKey: .subtitle) ?? ""
        // A value this build doesn't know falls back rather than refusing the chart.
        date = (try? container.decodeIfPresent(TitleDate.self, forKey: .date)) ?? .none
        fixedDate = try container.decodeIfPresent(Date.self, forKey: .fixedDate)
        slideFrame = (try? container.decodeIfPresent(SlideFrame.self, forKey: .slideFrame)) ?? .none
        labelPosition = (try? container.decodeIfPresent(LabelPosition.self, forKey: .labelPosition)) ?? .automatic
        labelShowsDates = try container.decodeIfPresent(Bool.self, forKey: .labelShowsDates) ?? false
        labelShowsDuration = try container.decodeIfPresent(Bool.self, forKey: .labelShowsDuration) ?? false
        labelShowsProgress = try container.decodeIfPresent(Bool.self, forKey: .labelShowsProgress) ?? false
        showsLabelColumn = try container.decodeIfPresent(Bool.self, forKey: .showsLabelColumn) ?? false
        labelColumnWidth = (try? container.decodeIfPresent(Double.self, forKey: .labelColumnWidth)).flatMap { $0 }
            .map(LabelColumnLayout.clampedWidth)
        hidesWeekends = try container.decodeIfPresent(Bool.self, forKey: .hidesWeekends) ?? false
        weekLabels = (try? container.decodeIfPresent(WeekLabels.self, forKey: .weekLabels)) ?? .date
        let month = (try? container.decodeIfPresent(Int.self, forKey: .fiscalYearStartMonth)) ?? 1
        fiscalYearStartMonth = (1...12).contains(month) ? month : 1
    }

    private enum CodingKeys: String, CodingKey {
        case showsTitleBlock, title, subtitle, date, fixedDate, slideFrame
        case labelPosition, labelShowsDates, labelShowsDuration, labelShowsProgress, showsLabelColumn, labelColumnWidth
        case hidesWeekends, weekLabels, fiscalYearStartMonth
    }
}

/// How the header names a week: by its Monday's date, or by its ISO 8601
/// week number ("W38").
nonisolated enum WeekLabels: String, Codable, CaseIterable, Identifiable, Sendable {
    case date, number

    var id: String { rawValue }

    var displayName: String {
        switch self {
        case .date: "Dates"
        case .number: "Week Numbers"
        }
    }
}

/// Which date the title block shows at its trailing end.
nonisolated enum TitleDate: String, Codable, CaseIterable, Identifiable, Sendable {
    case none, today, fixed

    var id: String { rawValue }

    var displayName: String {
        switch self {
        case .none: "None"
        case .today: "Today"
        case .fixed: "Fixed Date"
        }
    }
}

/// The shape a chart's picture is given for a slide.
nonisolated enum SlideFrame: String, Codable, CaseIterable, Identifiable, Sendable {
    case none, widescreen, standard

    var id: String { rawValue }

    var displayName: String {
        switch self {
        case .none: "None"
        case .widescreen: "Widescreen 16:9"
        case .standard: "Standard 4:3"
        }
    }

    /// Width over height, or nil for no frame.
    var aspectRatio: CGFloat? {
        switch self {
        case .none: nil
        case .widescreen: 16.0 / 9.0
        case .standard: 4.0 / 3.0
        }
    }

    /// The PDF page a framed picture is scaled onto: PowerPoint's and
    /// Keynote's own slide sizes, in points.
    var slideSize: CGSize? {
        switch self {
        case .none: nil
        case .widescreen: CGSize(width: 960, height: 540)
        case .standard: CGSize(width: 720, height: 540)
        }
    }
}

extension ChartModel {
    /// The title the block shows: the one typed, or the tab's name.
    var resolvedPageTitle: String {
        if let title = page.title, !title.trimmingCharacters(in: .whitespaces).isEmpty { return title }
        return tabName.isEmpty ? "Untitled" : tabName
    }

    /// The date the block shows, formatted, or nil for none. Today's
    /// date is taken when drawn, so a chart printed next week says next week.
    func pageTitleDate(now: Date = .now) -> String? {
        let date: Date?
        switch page.date {
        case .none: date = nil
        case .today: date = now
        case .fixed: date = page.fixedDate ?? now
        }
        return date.map { $0.formatted(.dateTime.day().month(.abbreviated).year()) }
    }
}

/// Where the title block's text sits, shared by the canvas and the SVG
/// renderer so the two can't disagree. The block spans the page's width,
/// but its text is anchored to the picture's horizontal extent (see
/// `ChartPicture.rect`), so it starts where a copied or printed chart
/// starts rather than at day zero, and the canvas shows it where it will
/// land.
nonisolated struct TitleBlockLayout {
    static let inset: CGFloat = 16
    static let topPadding: CGFloat = 14
    static let bottomPadding: CGFloat = 12
    static let gap: CGFloat = 4

    let title: String
    let subtitle: String?
    let date: String?
    let titleSize: CGFloat
    let detailSize: CGFloat
    let fontFamily: String?

    init?(chart: ChartModel, now: Date = .now) {
        guard chart.page.showsTitleBlock else { return nil }
        title = chart.resolvedPageTitle
        let subtitle = chart.page.subtitle.trimmingCharacters(in: .whitespacesAndNewlines)
        self.subtitle = subtitle.isEmpty ? nil : subtitle
        date = chart.pageTitleDate(now: now)
        // Twice the theme's base label size for the title.
        titleSize = (26 * chart.theme.textScale).rounded()
        detailSize = (13 * chart.theme.textScale).rounded()
        fontFamily = chart.theme.fontFamily
    }

    /// The band's height, or 0 with no block.
    static func height(for chart: ChartModel) -> CGFloat {
        TitleBlockLayout(chart: chart)?.height ?? 0
    }

    var height: CGFloat {
        Self.topPadding + titleLineHeight + (subtitle == nil ? 0 : Self.gap + detailLineHeight) + Self.bottomPadding
    }

    var titleLineHeight: CGFloat { (titleSize * 1.25).rounded(.up) }
    var detailLineHeight: CGFloat { (detailSize * 1.3).rounded(.up) }

    /// Vertical centres of the title and subtitle lines.
    var titleY: CGFloat { Self.topPadding + titleLineHeight / 2 }
    var subtitleY: CGFloat { Self.topPadding + titleLineHeight + Self.gap + detailLineHeight / 2 }
    /// The date sits on the title's line, at the trailing end.
    var dateY: CGFloat { titleY }

    /// The narrowest span of page that holds the block's text without
    /// the date running into the title.
    var minimumWidth: CGFloat {
        let titleWidth = TimelineLayout.textWidth(title, size: titleSize, weight: .semibold)
        let subtitleWidth = subtitle.map { TimelineLayout.textWidth($0, size: detailSize, weight: .regular) } ?? 0
        let dateWidth = date.map { TimelineLayout.textWidth($0, size: detailSize, weight: .regular) + 24 } ?? 0
        return max(titleWidth + dateWidth, subtitleWidth) + Self.inset * 2
    }
}
