// JSON the assistant tests feed the applier. Kept out of tst_model.cpp because raw string
// literals there confuse CMake automoc's pre-scan, which then skips the file.
#pragma once

inline constexpr const char *kAssistantFixture0 = R"GANTLETT({"summary":"Added","operations":[
            {"op":"addItem","key":"design","kind":"task","name":"Design","durationWeeks":3},
            {"op":"addItem","key":"build","kind":"task","name":"Build","durationWeeks":6},
            {"op":"addItem","key":"golive","kind":"milestone","name":"Go live"},
            {"op":"addDependency","from":"design","to":"build"},
            {"op":"addDependency","from":"build","to":"golive"}]})GANTLETT";

inline constexpr const char *kAssistantFixture1 = R"GANTLETT({"operations":[{"op":"updateItem","ref":"#2","durationWeeks":8}]})GANTLETT";

inline constexpr const char *kAssistantFixture2 = R"GANTLETT({"operations":[
            {"op":"updateItem","ref":"Design","parent":"delivery"},
            {"op":"updateItem","ref":"Build","parent":"delivery"},
            {"op":"addItem","key":"delivery","kind":"summary","name":"Delivery","row":0}]})GANTLETT";

inline constexpr const char *kAssistantFixture3 = R"GANTLETT({"operations":[
            {"op":"addResource","resourceKey":"ana","name":"Ana","availability":1},
            {"op":"addResource","resourceKey":"platform","name":"Platform Team","availability":3},
            {"op":"updateItem","ref":"Build","allocatedHours":240,"resources":["ana","platform"]}]})GANTLETT";

inline constexpr const char *kAssistantFixture4 = R"GANTLETT({"operations":[
            {"op":"setBaseline"},
            {"op":"deallocateResource","ref":"Build","resource":"Platform Team"}]})GANTLETT";

inline constexpr const char *kAssistantTidy = R"GANTLETT({"operations":[
            {"op":"removeEmptyRows"},
            {"op":"distributeHorizontally","items":["A","B"]},
            {"op":"sortRowsByStart"},
            {"op":"distributeHorizontally","items":["A","B","C"]},
            {"op":"sortRowsByStart"}]})GANTLETT";

// A lag set when linking, then changed by linking the same pair again: the Mac's Fixtures.lag,
// word for word.
inline constexpr const char *kAssistantLag = R"GANTLETT({"operations":[
            {"op":"addDependency","from":"Pour","to":"Frame","lagDays":3},
            {"op":"addDependency","from":"Pour","to":"Frame","lagDays":7}]})GANTLETT";

inline constexpr const char *kAssistantFixture5 =R"GANTLETT({"operations":[
            {"op":"updateItem","ref":"#9","name":"x"},
            {"op":"addDependency","from":"#1","to":"#1"},
            {"op":"frobnicate"},
            {"op":"addItem","kind":"spaceship"},
            {"op":"importChart","format":"csv","content":"Name,Start\nX,2026-01-01"},
            {"op":"deleteItem","ref":"#1"}]})GANTLETT";

inline constexpr const char *kTabsSummarise = R"GANTLETT({"summary":"Added an Overview tab","operations":[
  {"op":"addSheet","sheetKey":"overview","name":"Overview"},
  {"op":"addItem","sheet":"overview","key":"d","kind":"task","name":"Design","startDate":"2026-09-21","durationDays":21,"row":0},
  {"op":"addItem","sheet":"overview","key":"b","kind":"task","name":"Build","startDate":"2026-10-12","durationDays":42,"row":1},
  {"op":"addDependency","sheet":"overview","from":"d","to":"b"},
  {"op":"updateItem","ref":"#1","notes":"summarised on Overview"}]})GANTLETT";

inline constexpr const char *kTabsEditOthers = R"GANTLETT({"operations":[
  {"op":"updateItem","sheet":"$2","ref":"#1","name":"Design phase"},
  {"op":"renameSheet","sheet":"Overview","name":"Summary"},
  {"op":"addItem","sheet":"Summary","kind":"milestone","name":"Launch","startDate":"2026-11-23"},
  {"op":"duplicateSheet","sheet":"$2","sheetKey":"copy","name":"Summary draft"},
  {"op":"updateItem","sheet":"copy","ref":"Launch","name":"Launch (draft)"},
  {"op":"deleteSheet","sheet":"$1"},
  {"op":"addItem","sheet":"Nowhere","kind":"task","name":"Lost"}]})GANTLETT";

inline constexpr const char *kTabsImport = R"GANTLETT({"operations":[
  {"op":"addSheet","sheetKey":"imp","name":"Imported"},
  {"op":"importChart","sheet":"imp","format":"csv","content":"Name,Start,Finish\nAlpha,2026-01-05,2026-01-09\nBeta,2026-01-12,2026-01-16"}]})GANTLETT";

// Markers, the Mac's Fixtures.rateRisk, markerRefusals, and overrideRisk, word for word.
inline constexpr const char *kMarkersRateRisk = R"GANTLETT({"summary":"Rated","operations":[
            {"op":"addMarker","markerKey":"risk","name":"Risk","markerKind":"level","levels":["Low","Medium","High"],"glyph":"warning","description":"High: changes shared core code without tests"},
            {"op":"setMarker","marker":"risk","ref":"#4","level":"High","note":"Rewrites LedgerPosting: 14 files, no tests around rounding"},
            {"op":"setMarker","marker":"risk","ref":"#5","level":"Low","note":"A new screen behind a feature flag; touches nothing shared"}
        ]})GANTLETT";

inline constexpr const char *kMarkersRefusals = R"GANTLETT({"summary":"Tried","operations":[
            {"op":"addMarker","markerKey":"r","name":"risk","markerKind":"level"},
            {"op":"setMarker","marker":"r","ref":"#1","level":"High"},
            {"op":"setMarker","marker":"%1","ref":"#5","level":"High","note":"Reads more of the code than it looks"}
        ]})GANTLETT";

inline constexpr const char *kMarkersOverride = R"GANTLETT({"summary":"Raised","operations":[
            {"op":"setMarker","marker":"Risk","ref":"#5","level":"3","note":"The person asked for High","overridePerson":true}
        ]})GANTLETT";

// Themes, the Mac's Fixtures.themeForSlides and themeRefusals, word for word.
inline constexpr const char *kThemeForSlides = R"GANTLETT({"summary":"Restyled for slides","operations":[
            {"op":"setTheme","theme":"presentation","themeSettings":{"barCorners":"square","pageBackground":"#FAFAF7"}},
            {"op":"updateItem","ref":"#2","color":"palette3"},
            {"op":"updateItem","ref":"#3","color":"#123456"}
        ]})GANTLETT";

inline constexpr const char *kThemeRefusals = R"GANTLETT({"summary":"Tried","operations":[
            {"op":"setTheme","theme":"neon"},
            {"op":"setTheme","themeSettings":{"barCorners":"hexagonal","linkColor":"default"}}
        ]})GANTLETT";

// Presentation, the Mac's Fixtures.readyForSlides, word for word.
inline constexpr const char *kReadyForSlides = R"GANTLETT({"summary":"Ready for Tuesday","operations":[
            {"op":"setPage","showTitleBlock":true,"title":"Retrofit: plan of record","subtitle":"Steering committee","titleDateValue":"2026-09-29","slideFrame":"widescreen","labelPosition":"beside","labelShowsProgress":true},
            {"op":"updateItem","ref":"#2","labelPosition":"inside"},
            {"op":"updateItem","ref":"#3","labelPosition":"sideways"},
            {"op":"setPage","slideFrame":"cinema"}
        ]})GANTLETT";

// Colour rules, the Mac's Fixtures.colorByStatus and colorRuleRefusals, word for word.
inline constexpr const char *kColorByStatus = R"GANTLETT({"summary":"Coloured by status","operations":[
            {"op":"setColorRule","rule":"status"}
        ]})GANTLETT";

inline constexpr const char *kColorRuleRefusals = R"GANTLETT({"summary":"Tried","operations":[
            {"op":"setColorRule","rule":"weather"},
            {"op":"setColorRule","rule":"marker","marker":"Nope"},
            {"op":"setColorRule","rule":"marker","marker":"Risk","restyle":true}
        ]})GANTLETT";

// Boxes, the Mac's Fixtures.boxes, word for word.
inline constexpr const char *kAssistantBoxes = R"GANTLETT({"summary":"Framed the first fortnight.","operations":[{"op":"addItem","key":"frame","kind":"box","name":"Frame","startDay":0,"durationDays":10,"row":0,"heightRows":3,"color":"palette2","lineWeight":2.5,"gradientColor":"#FFFFFF","gradientAngle":45},{"op":"addItem","key":"plain","kind":"box","name":"Plain","startDay":2,"row":4},{"op":"addItem","key":"bare","kind":"box","name":"Bare","startDay":0,"row":8,"gradientColor":"#000000"},{"op":"updateItem","ref":"frame","gradientAngle":400},{"op":"updateItem","ref":"plain","lineWeight":40,"heightRows":2.6,"gradientAngle":-90},{"op":"updateItem","ref":"bare","gradientColor":"none"},{"op":"updateItem","ref":"bare","filled":false,"lineWeight":0}]})GANTLETT";

// Label column (v0.59), the Mac's Fixtures.labelColumn, word for word.
inline constexpr const char *kLabelColumn = R"GANTLETT({"summary":"Names in a column, with dates","operations":[{"op":"setPage","showLabelColumn":true,"labelShowsDates":true}]})GANTLETT";

// Time scale (v0.60), the Mac's Fixtures.timeScale and Fixtures.fiscalYearByName, word for word.
inline constexpr const char *kTimeScale = R"GANTLETT({"summary":"Weekdays only, fiscal from July, numbered weeks","operations":[{"op":"setPage","hideWeekends":true,"weekLabels":"number","fiscalYearStart":7}]})GANTLETT";
inline constexpr const char *kFiscalYearByName = R"GANTLETT({"summary":"Fiscal year from October","operations":[{"op":"setPage","fiscalYearStart":"October"}]})GANTLETT";

// Saved themes (v0.61), the Mac's Fixtures.savedTheme, word for word.
inline constexpr const char *kWorkingDays = R"GANTLETT({"summary":"Holidays and a team","operations":[{"op":"setHolidays","holidays":[{"date":"2026-09-28","name":"Show day"}]},{"op":"addResource","resourceKey":"ana","name":"Ana"},{"op":"addItem","key":"t","kind":"task","name":"Fit-out","startDay":3,"durationDays":5,"resources":["ana"]}]})GANTLETT";
inline constexpr const char *kLeave = R"GANTLETT({"summary":"Ana's leave","operations":[{"op":"addResource","resourceKey":"ana","name":"Ana","leave":[{"from":"2026-09-28","to":"2026-09-29","note":"Conference"}]},{"op":"addItem","key":"t","kind":"task","name":"Fit-out","startDay":3,"durationDays":5,"resources":["ana"]}]})GANTLETT";
inline constexpr const char *kProgress = R"GANTLETT({"summary":"Progress","operations":[{"op":"updateItem","ref":"#1","percentComplete":60},{"op":"addItem","kind":"task","name":"Docs","startDay":2,"durationDays":3,"percentComplete":150},{"op":"updateItem","ref":"#2","percentComplete":40}]})GANTLETT";

// Lock (v0.64).
inline constexpr const char *kLock = R"GANTLETT({"summary":"Locked the frame","operations":[{"op":"addItem","key":"frame","kind":"box","name":"Frame","startDay":0,"durationDays":10,"row":1,"locked":true},{"op":"updateItem","ref":"#1","locked":true}]})GANTLETT";

// Label column width (v0.64).
inline constexpr const char *kLabelColumnWidth = R"GANTLETT({"summary":"Wider names","operations":[{"op":"setPage","showLabelColumn":true,"labelColumnWidth":150}]})GANTLETT";
inline constexpr const char *kSavedTheme = R"GANTLETT({"summary":"House style","operations":[{"op":"setTheme","theme":"acme house style"}]})GANTLETT";

// Recurring tasks: the Mac's Fixtures.repeats, word for word. One that repeats, one whose rule
// can't be read, and a summary, which can't.
inline constexpr const char *kAssistantRepeats = R"GANTLETT({"summary":"Added the meetings.","operations":[
    {"op":"addItem","key":"steer","kind":"task","name":"Steering","startDay":0,"durationDays":1,"repeats":"every 2 weeks until 2026-11-02"},
    {"op":"addItem","key":"report","kind":"milestone","name":"Report","startDay":4,"repeats":"sometimes"},
    {"op":"addItem","key":"phase","kind":"summary","name":"Phase","repeats":"every week for 3 times"}
]})GANTLETT";

// Deadlines: the Mac's Fixtures.deadlines, word for word.
inline constexpr const char *kAssistantDeadlines = R"GANTLETT({"summary":"Added the dates promised","operations":[
    {"op":"addItem","key":"build","kind":"task","name":"Build","startDay":0,"durationDays":5,"deadline":"2026-09-25"},
    {"op":"updateItem","ref":"build","deadline":"2026-09-23"},
    {"op":"addItem","key":"ship","kind":"milestone","name":"Ship","startDay":7,"deadline":"soon"},
    {"op":"addItem","key":"frame","kind":"box","name":"Frame","startDay":0,"durationDays":5,"deadline":"2026-09-25"}
]})GANTLETT";

// Swimlanes: the Mac's SwimlaneTests operations, word for word.
inline constexpr char kSwimlaneWork[] = R"JSON(
{"op":"addSwimlane","name":"Suppliers","color":"palette4"},
{"op":"addItem","kind":"task","name":"Order","lane":"suppliers"},
{"op":"addItem","kind":"task","name":"Sketch","lane":"Design"},
{"op":"updateItem","ref":"#6","lane":"Build"},
{"op":"addItem","kind":"task","name":"Loose"}
)JSON";
inline constexpr char kSwimlaneChanges[] = R"JSON(
{"op":"updateSwimlane","lane":"Build","name":"Delivery","rows":4,"position":1,"color":"#123456"},
{"op":"deleteSwimlane","lane":"Design"}
)JSON";
inline constexpr char kSwimlaneRefusals[] = R"JSON(
{"op":"addSwimlane","name":"Build"},
{"op":"addSwimlane","name":"Over","row":1,"rows":2},
{"op":"deleteSwimlane","lane":"Nobody"},
{"op":"updateSwimlane","lane":"Build"}
)JSON";
