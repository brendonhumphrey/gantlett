#!/usr/bin/env python3
"""Generates samples/Autonomous Vehicle Retrofit.gantt.

A fictional year-long programme to retrofit supervised self-driving to a
hybrid SUV prototype: seven staff, ~300 chart entries, nested phases and
workstreams, all four relationship types, effort-driven tasks, milestones,
and annotations. A second tab holds a presentation-style executive summary.

The file has to be internally consistent, because Gantlett re-derives
several things on the first edit (see docs/spec): a summary's span is its
children's, a summary sits one row above its topmost child, an effort-driven
task's span comes from walking its resources' working weekdays, and every
relationship is a floor. This script computes all of those the same way the
app does, so the chart doesn't move the moment somebody touches it.

Weekdays are computed the way the app computes them: the project start plus
whole days of 86,400 seconds, read in the local time zone. That's Sydney
here (the author's zone); regenerate with GANTLETT_TZ set if the sample
should be exact somewhere else.

    python3 samples/generate_retrofit_sample.py
"""

import json
import os
import uuid
from datetime import datetime, timedelta, timezone
from zoneinfo import ZoneInfo

TZ = ZoneInfo(os.environ.get("GANTLETT_TZ", "Australia/Sydney"))
PROJECT_START = datetime(2026, 5, 4, tzinfo=TZ)          # a Monday
PROJECT_END = datetime(2027, 5, 3, tzinfo=TZ)
TODAY = datetime(2026, 9, 24, tzinfo=TZ)
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "Autonomous Vehicle Retrofit.gantt")
NAMESPACE = uuid.UUID("6b1f0c4e-3a52-4c8e-9a11-7d6f3b2e5a90")

ZOOM = 0.35                      # 12.6pt a day: month-resolution header
ROW_SCALE = 0.7
DAY_WIDTH = 36 * ZOOM
ROW_HEIGHT = max(44 * ROW_SCALE, 20)


def uid(*parts):
    return str(uuid.uuid5(NAMESPACE, "/".join(parts))).upper()


def iso(dt):
    return dt.astimezone(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def day_of(dt):
    return (dt - PROJECT_START).total_seconds() / 86400


def weekday(day):
    """Calendar's weekday (Sunday = 1 ... Saturday = 7) of date(forDay:)."""
    moment = (PROJECT_START.astimezone(timezone.utc) + timedelta(seconds=day * 86400)).astimezone(TZ)
    return moment.isoweekday() % 7 + 1


MON_FRI_DAYS = {2, 3, 4, 5, 6}


def next_monday(day):
    d = int(-(-day // 1))
    while weekday(d) != 2:
        d += 1
    return d


def next_workday(day, weekdays=MON_FRI_DAYS):
    """The first day on or after `day` that somebody on the task works."""
    d = int(-(-day // 1))
    while weekday(d) not in weekdays:
        d += 1
    return d


def color(hex_code):
    hex_code = hex_code.lstrip("#")
    r, g, b = (int(hex_code[i:i + 2], 16) / 255 for i in (0, 2, 4))
    return {"red": round(r, 4), "green": round(g, 4), "blue": round(b, 4), "opacity": 1}


# ---------------------------------------------------------------- people


MON_FRI, MON_THU, MON_SAT = [2, 3, 4, 5, 6], [2, 3, 4, 5], [2, 3, 4, 5, 6, 7]
STAFF = {
    "PN": ("Priya Natarajan", "Programme lead", 1.0, MON_FRI, "#30B0C7"),
    "MC": ("Marcus Chen", "Perception & ML lead", 1.0, MON_FRI, "#5856D6"),
    "ER": ("Elena Rossi", "Planning & controls", 1.0, MON_FRI, "#FF2D55"),
    "TA": ("Tomás Alvarez", "Vehicle integration & embedded", 1.0, MON_FRI, "#34C759"),
    "AT": ("Aiko Tanaka", "Functional safety (ISO 26262 / SOTIF)", 1.0, MON_THU, "#FF9500"),
    "SO": ("Sam Okafor", "Test & validation, safety driver lead", 1.0, MON_SAT, "#AF52DE"),
    "GL": ("Grace Liu", "Data platform & MLOps", 1.0, MON_FRI, "#A2845E"),
}
RESOURCE_ID = {key: uid("resource", key) for key in STAFF}

# ---------------------------------------------------------------- plan DSL


# Staffed work is sized in the plan below as the rough "one week / two
# weeks / three weeks" people quote, then set in whole calendar weeks
# (tightened where a focused person is quicker). Whole weeks matter: a
# Mon-Fri bar followed by a Monday start leaves two days of weekend
# slack, and slack is what hides a task from the critical path. The
# working-day load is the same either way, since weekends aren't counted.
STAFFED_DURATION = {5: 7, 10: 7, 14: 14, 21: 14}


class T:
    def __init__(self, name, dur, res=(), deps=None, key=None, effort=None, overlap=False, note=""):
        if res and dur:
            dur = STAFFED_DURATION.get(dur, dur)
        self.name, self.dur, self.res, self.deps = name, dur, list(res), deps
        self.key, self.effort, self.overlap, self.note = key, effort, overlap, note
        self.kind = "task"


class M:
    def __init__(self, name, deps=None, key=None, at=None, timeline=False, note=""):
        self.name, self.deps, self.key, self.at = name, deps, key, at
        self.timeline, self.note = timeline, note
        self.kind, self.dur, self.res = "milestone", 0, []


class WS:
    def __init__(self, name, items):
        self.name, self.items = name, items


class PH:
    def __init__(self, name, hex_color, workstreams, timeline=False):
        self.name, self.color, self.workstreams, self.timeline = name, hex_color, workstreams, timeline


FS, SS, FF, SF = "finishToStart", "startToStart", "finishToFinish", "startToFinish"

PLAN = [
    PH("Programme Setup & Requirements", "#5E8AB4", [
        WS("Mobilisation", [
            T("Programme charter & budget baseline", 5, ["PN"], deps=[("kickoff", FS)], key="charter"),
            T("Team onboarding & tooling access", 5, ["GL"], deps=[("charter", SS)]),
            T("Governance cadence & stakeholder map", 5, ["PN"], deps=[("charter", FS)]),
            T("Risk register baseline", 5, ["PN", "AT"]),
        ]),
        WS("Procurement & Vendors", [
            T("Preferred-supplier panel & NDAs", 5, ["PN"], deps=[("charter", FS)], key="panel"),
            T("Engineering tools & licences", 3, ["GL"], deps=[("panel", SS)]),
            T("Test-track framework agreement", 5, ["PN"], deps=[("panel", FS)]),
            T("Insurance & legal review of research use", 5, ["PN"]),
        ]),
        WS("Operational Design Domain", [
            T("ODD workshop: roads, speeds, weather, lighting", 5, ["ER"], deps=[("charter", SS, 2)], key="odd_ws"),
            T("Target route set: suburban loop + highway", 5, ["ER"]),
            T("Traffic law & exemption review", 5, ["PN"], deps=[("odd_ws", FS)]),
            T("ODD specification v1.0", 5, ["ER", "AT"], key="odd_spec"),
        ]),
        WS("Safety Concept", [
            T("Item definition (ISO 26262-3)", 5, ["AT"], deps=[("charter", FS)]),
            T("Hazard analysis & risk assessment (HARA)", None, ["AT"], effort=64, key="hara"),
            T("Safety goals & ASIL allocation", 5, ["AT"]),
            T("Functional safety concept", 10, ["AT", "ER"], key="fsc"),
            T("SOTIF triggering-condition analysis", 10, ["AT"], deps=[("fsc", FS)], key="sotif"),
        ]),
        WS("System Requirements", [
            T("Stakeholder requirements capture", 5, ["PN"], deps=[("odd_ws", FS)]),
            T("System requirements specification", 10, ["ER", "MC"], deps=[("odd_spec", FS)], key="srs"),
            T("Interface control document v0.1", 5, ["TA", "GL"], deps=[("srs", SS, 5)], key="icd"),
            T("Requirements traceability set-up", 5, ["GL"], deps=[("srs", FF)]),
            M("System Requirements Review", deps=[("srs", FS), ("fsc", FS)], key="srr", timeline=True),
        ]),
    ], timeline=True),
    PH("Vehicle Platform & Drive-by-Wire", "#4F9D69", [
        WS("Donor Vehicles", [
            T("Platform selection: hybrid SUV", 5, ["TA", "PN"], deps=[("odd_ws", FS)], key="platform"),
            T("Procure 2x donor vehicles", 28, [], key="procure", note="Dealer allocation; long lead."),
            T("Registration & research-vehicle insurance", 5, ["PN"], deps=[("procure", SS, 7)]),
            T("Baseline teardown & documentation", 5, ["TA"], deps=[("procure", FS)], key="teardown"),
        ]),
        WS("CAN & Vehicle Interface", [
            T("CAN capture & DBC reverse engineering", None, ["TA"], effort=80, deps=[("teardown", FS)], key="can"),
            T("Factory safety-assist ECU interaction study", 5, ["AT"], deps=[("can", SS, 5)]),
            T("Vehicle interface gateway firmware", 10, ["TA"], deps=[("can", FS)], key="gateway"),
            T("Gateway bench test", 5, ["TA", "SO"]),
        ]),
        WS("Drive-by-Wire Install", [
            T("Drive-by-wire kit order (commercial)", 5, ["PN"], deps=[("platform", FS)], key="dbw_order"),
            T("DBW kit lead time", 28, [], key="dbw_lead"),
            T("Supplier installs DBW kit, vehicle 1", 10, [], deps=[("dbw_lead", FS), ("teardown", FS)], key="dbw_install", note="Supplier on site; Tomás shadows."),
            T("Steering & brake command integration", 10, ["TA"], deps=[("dbw_install", FS), ("gateway", FS)], key="steer"),
            T("E-stop & driver-override circuit", 5, ["TA", "AT"], deps=[("dbw_install", FS)], key="estop"),
            T("Auxiliary power distribution", 5, ["TA"], deps=[("dbw_install", SS)]),
            M("First drive-by-wire motion", deps=[("steer", FS), ("estop", FS)], key="dbw", timeline=True),
            T("DBW checkout with safety driver", 5, ["SO"], deps=[("dbw", FS)], key="dbw_checkout"),
        ]),
        WS("Second Vehicle Build", [
            T("Supplier installs DBW kit, vehicle 2", 10, [], deps=[("dbw_install", FS)], key="dbw_install2"),
            T("Vehicle 2 gateway flash & CAN verification", 5, ["TA"], deps=[("dbw_install2", FS), ("gateway", FS)]),
            T("Vehicle 2 DBW checkout", 5, ["SO"], key="dbw2_checkout"),
            T("Fleet configuration management", 5, ["GL"], deps=[("dbw2_checkout", SS)]),
        ]),
    ]),
    PH("Sensor Suite", "#C77C3A", [
        WS("Sensor Selection", [
            T("Sensor trade study: lidar, radar, cameras", 10, ["MC", "TA"], deps=[("odd_spec", FS)], key="trade"),
            T("Supplier RFQs & selection", 5, ["PN"], key="rfq"),
            T("Lidar delivery (vendor lead time)", 42, [], key="lidar_delivery", note="12-week quote cut to 6 by expediting."),
            T("Camera & radar delivery", 21, [], deps=[("rfq", FS)], key="cam_delivery"),
        ]),
        WS("Mounting & Integration", [
            T("Roof rack & sensor mount design", 10, ["TA"], deps=[("trade", FS)], key="mount_design"),
            T("Mount fabrication (external)", 14, [], key="mount_fab"),
            T("Sensor installation, vehicle 1", 5, ["TA", "SO"], deps=[("mount_fab", FS), ("lidar_delivery", FS), ("cam_delivery", FS), ("teardown", FS)], key="install1"),
            T("Sensor installation, vehicle 2", 5, ["TA", "SO"], deps=[("install1", FS), ("dbw_install2", FS)], key="install2"),
            T("Wiring harness & connectors", 5, ["TA"], deps=[("install1", SS)]),
        ]),
        WS("Time Sync & Calibration", [
            T("PTP time synchronisation", 5, ["GL", "TA"], deps=[("install1", FS)], key="ptp"),
            T("Camera intrinsic calibration", 5, ["MC"], deps=[("install1", FS)]),
            T("Lidar-camera extrinsic calibration", 10, ["MC"], key="extrinsic"),
            T("Radar alignment", 5, ["MC", "SO"]),
            T("GNSS/IMU lever-arm survey", 5, ["TA"], deps=[("install1", FS)], key="leverarm"),
            M("Sensor suite frozen", deps=[("extrinsic", FS), ("ptp", FS)], key="sensor_frozen", timeline=True),
        ]),
    ], timeline=True),
    PH("Compute & Data Platform", "#7A6FB0", [
        WS("In-Vehicle Compute", [
            T("Compute platform selection", 5, ["GL", "MC"], deps=[("srr", FS)], key="compute_sel"),
            T("Ruggedised compute install & cooling", 5, ["TA", "GL"], deps=[("compute_sel", FS), ("teardown", FS)], key="compute_install"),
            T("ROS 2 middleware bring-up (bench)", 10, ["GL"], deps=[("compute_sel", FS)], key="ros"),
            T("Real-time scheduling & latency tuning", 5, ["GL"], deps=[("ros", FS), ("compute_install", FS)]),
        ]),
        WS("Logging & Data Pipeline", [
            T("Vehicle data logger", 10, ["GL"], deps=[("ros", FS)], key="logger"),
            T("Upload pipeline to cloud storage", 5, ["GL"]),
            T("Data catalogue & scenario search", 10, ["GL"], key="catalogue"),
            T("Privacy: face & number-plate blurring", 5, ["GL", "MC"], deps=[("logger", FS)]),
        ]),
        WS("Labelling & Training", [
            T("Labelling vendor onboarding", 5, ["PN"], deps=[("srr", FS)], key="label_vendor"),
            T("Annotation guidelines", 5, ["MC"], deps=[("label_vendor", SS)]),
            T("First labelled dataset: 10k frames", 21, [], deps=[("label_vendor", FS), ("logger", FS)], key="dataset1"),
            T("Training cluster provisioning", 5, ["GL"], deps=[("compute_sel", FS)]),
            T("Experiment tracking & model registry", 5, ["GL"]),
        ]),
        WS("CI/CD", [
            T("Build & CI for vehicle software", 5, ["GL"], deps=[("ros", FS)], key="ci"),
            T("Over-the-air deployment to test fleet", 5, ["GL", "TA"], key="ota"),
            M("Data platform ready", deps=[("ota", FS), ("catalogue", FS)], key="data_ready"),
        ]),
    ]),
    PH("Perception", "#3F8FC0", [
        WS("Camera Perception", [
            T("2D object detection baseline", 10, ["MC"], deps=[("dataset1", FS)], key="det2d"),
            T("Lane & road-edge detection", 10, ["MC"], key="lanes"),
        ]),
        WS("Lidar & Radar", [
            T("Lidar point-cloud segmentation", 10, ["MC"], deps=[("install1", FS), ("dataset1", FS)], key="seg"),
            T("3D object detection (lidar)", 10, ["MC"], key="det3d"),
            T("Radar track integration", 5, ["TA"], deps=[("seg", SS)]),
        ]),
        WS("Fusion & Tracking", [
            T("Fusion architecture", 5, ["MC", "ER"], deps=[("det2d", FS)], key="fusion_arch"),
            T("Object-level sensor fusion", 10, ["MC"], deps=[("fusion_arch", FS), ("det3d", FS)], key="fusion"),
            T("Multi-object tracker", 10, ["MC"], key="tracker"),
            T("Free-space & drivable-area estimation", 10, ["MC"], key="freespace"),
            T("Perception KPI dashboard", 5, ["GL"], deps=[("tracker", FF)]),
            M("Perception MVP", deps=[("freespace", FS), ("lanes", FS)], key="perc_mvp", timeline=True),
        ]),
        WS("Perception Hardening", [
            T("Traffic light & sign recognition", 10, ["MC"], deps=[("perc_mvp", FS)], key="tlr"),
            T("Retrain on expanded dataset", None, ["MC", "GL"], effort=120, key="retrain"),
            T("Night & rain performance study", 5, ["MC", "SO"]),
            T("Construction-zone detection", 5, ["MC"]),
            T("Ground-truth benchmark set", 5, ["GL"], deps=[("tlr", SS)]),
        ]),
    ]),
    PH("Localisation & Mapping", "#2E9E9A", [
        WS("HD Map", [
            T("Mapping drive: full route set", 5, ["SO"], deps=[("leverarm", FS)], key="map_drive"),
            T("HD map build: lanes, stop lines, signals", 14, ["GL"], key="hdmap"),
            T("Map QA & manual correction", 5, ["ER"]),
            T("Map change-detection & update process", 5, ["GL"]),
        ]),
        WS("Localisation", [
            T("GNSS/INS fusion", 10, ["TA"], deps=[("leverarm", FS)], key="ins"),
            T("Lidar map-matching localisation", 10, ["ER"], deps=[("ins", FS), ("hdmap", FS)], key="mapmatch"),
            T("Localisation accuracy validation", 5, ["ER"]),
            M("Localisation under 10 cm", key="loc_ok"),
        ]),
    ]),
    PH("Prediction, Planning & Control", "#B5547A", [
        WS("Prediction", [
            T("Constant-velocity prediction baseline", 5, ["ER"], deps=[("fusion_arch", FS)], key="pred0"),
            T("Learned trajectory prediction", 14, ["ER"], deps=[("tracker", FS)], key="pred1"),
        ]),
        WS("Planning", [
            T("Route planner on HD map", 5, ["ER"], deps=[("srr", FS)], key="route"),
            T("Behaviour planner (state machine)", 10, ["ER"], key="behaviour"),
            T("Motion planner (lattice)", 14, ["ER"], key="motion"),
            T("Unprotected left-turn handling", 10, ["ER"], deps=[("motion", SS, 7)]),
            T("Pedestrian & cyclist yielding", 10, ["ER"], deps=[("motion", FS), ("pred0", FS)]),
            T("Minimal-risk manoeuvre (safe stop)", 10, ["ER"], key="mrm"),
        ]),
        WS("Control", [
            T("Longitudinal speed controller", 5, ["TA"], deps=[("dbw_checkout", FS)], key="lon"),
            T("Lateral MPC path tracking", 10, ["TA"], deps=[("lon", FS)], key="lat"),
            T("Controller tuning on track", 5, ["TA", "SO"], deps=[("lat", FS), ("mapmatch", FS)], key="tuning"),
            M("Planning & control integrated", deps=[("tuning", FS), ("mrm", FS)], key="plan_ok", timeline=True),
        ]),
    ]),
    PH("Simulation & Safety Case", "#8C6D46", [
        WS("Simulation", [
            T("Simulator selection & set-up", 5, ["GL"], deps=[("srr", FS)], key="sim"),
            T("Scenario library: NCAP-style + ODD", 14, ["SO", "AT"], deps=[("sim", SS, 5)], key="scenarios"),
            T("Software-in-the-loop regression suite", 10, ["GL", "SO"], deps=[("ci", FS), ("scenarios", FS)], key="sil"),
            T("Hardware-in-the-loop bench", 10, ["TA", "GL"], deps=[("gateway", FS)]),
            T("Log replay & re-simulation", 10, ["GL"], deps=[("sil", FS)]),
        ]),
        WS("Safety Case", [
            T("Technical safety concept", 10, ["AT"], deps=[("sotif", FS)], key="tsc"),
            T("FMEA of the autonomy stack", 10, ["AT"], deps=[("fusion_arch", SS)], key="fmea"),
            T("Safety case structure (GSN)", 5, ["AT"], deps=[("tsc", FS)], key="gsn"),
            T("Safety case evidence collection", 21, ["AT"], deps=[("gsn", FS), ("sil", FS), ("fmea", FS)], key="evidence"),
            T("Independent safety assessment", 10, [], deps=[("evidence", FS)], key="isa", note="External assessor."),
            M("Safety case approved", key="safety_ok", timeline=True),
        ]),
        WS("Cybersecurity (ISO/SAE 21434)", [
            T("Threat analysis & risk assessment (TARA)", 10, ["AT", "GL"], deps=[("icd", FS)], key="tara"),
            T("Cybersecurity goals & concept", 5, ["AT"]),
            T("Secure gateway & message authentication", 10, ["TA"], deps=[("gateway", FS)]),
            T("Remote-access hardening (OTA, telemetry)", 5, ["GL"], deps=[("ota", FS)]),
            T("External penetration test", 10, [], key="pentest"),
        ]),
        WS("Design Reviews", [
            T("Preliminary Design Review preparation", 5, ["PN", "AT"], deps=[("trade", FS), ("tsc", SS)], key="pdr_prep", overlap=True),
            M("Preliminary Design Review", key="pdr", timeline=True),
            T("Critical Design Review preparation", 5, ["PN", "ER"], deps=[("fusion", FS), ("behaviour", FS)], key="cdr_prep"),
            M("Critical Design Review", key="cdr", timeline=True),
        ]),
    ]),
    PH("Human Factors & Operations", "#4A90A4", [
        WS("Driver Interface", [
            T("Take-over request concept", 5, ["PN", "AT"], deps=[("fsc", FS)], key="tor"),
            T("Driver-monitoring camera integration", 5, ["MC"], deps=[("install1", FS)]),
            T("In-cabin HMI prototype (tablet)", 10, ["GL"], deps=[("tor", FS)], key="hmi"),
            T("Take-over usability study", 10, ["PN", "AT"], deps=[("hmi", FS)], key="usability"),
            T("HMI refinements", 5, ["GL"]),
        ]),
        WS("Operating Procedures", [
            T("Safety-driver handbook", 5, ["AT"], deps=[("tor", FS)], key="handbook"),
            T("Incident reporting & escalation process", 5, ["PN"], deps=[("handbook", SS)]),
            T("Daily vehicle readiness checklist", 3, ["AT"], deps=[("handbook", FS)]),
            T("Community & council briefing", 5, ["PN"], deps=[("cdr", FS)]),
        ]),
    ]),
    PH("Track & Road Testing", "#C0504D", [
        WS("Closed Course", [
            T("Test-track booking & track safety plan", 5, ["SO"], deps=[("dbw_checkout", FS)], key="track_plan"),
            T("Safety-driver training & certification", 10, ["SO"], deps=[("track_plan", FS), ("handbook", FS)], key="driver_training"),
            T("Low-speed closed-course trials", 10, ["SO", "ER"], deps=[("driver_training", FS), ("plan_ok", FS), ("perc_mvp", FS)], key="lowspeed"),
            T("Full-speed closed-course trials", 10, ["SO", "ER"], key="fullspeed"),
            M("First fully autonomous lap", key="first_lap", timeline=True),
        ]),
        WS("Test Infrastructure", [
            T("Soft-target dummies & balloon car", 14, [], deps=[("track_plan", FS)], key="targets"),
            T("Track RTK base station & instrumentation", 5, ["TA"], deps=[("targets", SS)]),
            T("Test-run review tooling", 5, ["GL"], deps=[("sil", FS)]),
            T("Disengagement taxonomy & reporting", 3, ["AT"], deps=[("handbook", FS)]),
        ]),
        WS("Permit & Public Road", [
            T("Public-road trial permit application", 10, ["PN"], deps=[("safety_ok", FS), ("cdr", FS)], key="permit_app"),
            T("Regulator review (external)", 14, [], key="regulator"),
            M("Road-trial permit granted", deps=[("regulator", FS)], key="permit", timeline=True),
            T("Supervised pilot: suburban loop", 14, ["SO"], deps=[("permit", FS), ("first_lap", FS)], key="pilot_sub"),
            T("Supervised pilot: highway", 14, ["SO", "ER"], deps=[("pilot_sub", FS)], key="pilot_hwy"),
            T("Disengagement analysis & fixes", 10, ["MC"], deps=[("pilot_sub", FF)]),
        ]),
        WS("Operations Handover", [
            T("Remote monitoring operations", 14, ["GL"], deps=[("pilot_hwy", SS)], key="remote_ops"),
            T("Chase-car escort", 14, ["TA"], deps=[("pilot_sub", SS), ("remote_ops", SF)], key="chase"),
            M("Executive demonstration", deps=[("pilot_hwy", FS)], key="demo", timeline=True),
            T("Programme retrospective & final report", 3, ["PN"], deps=[("demo", FS)], key="retro"),
            M("Programme close", deps=[("retro", FS), ("remote_ops", FS), ("chase", FS)], key="close", timeline=True),
        ]),
    ]),
    PH("Cadence: Data, Releases & Governance", "#6B7B8C", [
        WS("Data Collection Campaigns", [
            T(f"Data collection drive {n}", 3, ["SO"], deps=([("logger", FS)] if n == 1 else [(f"drive{n-1}", FS, 18)]), key=f"drive{n}")
            for n in range(1, 8)
        ]),
        WS("Finance", [
            T(f"Quarterly budget reforecast Q{q}", 3, ["PN"], deps=[] if q == 1 else [(f"budget{q-1}", FS, 80)], key=f"budget{q}")
            for q in range(1, 5)
        ]),
        WS("Release Train (automated CI)", [
            T(f"Software release R0.{n}", 2, [], deps=([("ros", FS)] if n == 1 else [(f"rel{n-1}", FS, 12)]), key=f"rel{n}")
            for n in range(1, 18)
        ]),
    ]),
]

# The monthly steering committee: milestones at fixed dates (first Monday
# of each month), not driven by anything, so they sit top-level after
# the cadence phase.
STEERING = []
for month in range(0, 11):          # May 2026 to March 2027; the programme closes in April
    year = 2026 + (5 + month - 1) // 12
    mon = (5 + month - 1) % 12 + 1
    first = next_monday(day_of(datetime(year, mon, 1, tzinfo=TZ)))
    STEERING.append(M(f"Steering committee {datetime(year, mon, 1).strftime('%b %Y')}", at=first, key=f"steer{month}"))

# ---------------------------------------------------------------- scheduling

busy = {key: set() for key in STAFF}
scheduled = {}   # key or id -> dict(start, dur)
items = []
deps_out = []


def working_days(res_keys):
    days = set()
    for key in res_keys:
        days |= set(STAFF[key][3])
    return days


def effort_duration(start, hours, res_keys):
    """ChartModel.effortDrivenDuration, mirrored."""
    daily = sum(STAFF[k][2] * 8 for k in res_keys) if res_keys else 8
    weekdays = working_days(res_keys) if res_keys else set(MON_FRI)
    needed = max(1, -(-hours // daily))
    covered = calendar_days = 0
    while covered < needed:
        if weekday(start + calendar_days) in weekdays:
            covered += 1
        calendar_days += 1
    return max(1, calendar_days)


def demand_days(start, dur, res_key):
    return {d for d in range(int(start), int(start + dur)) if weekday(d) in STAFF[res_key][3]}


def floor_for(pred, dep_type, lag, dur):
    if dep_type == FS:
        return pred["start"] + pred["dur"] + lag
    if dep_type == SS:
        return pred["start"] + lag
    if dep_type == FF:
        return pred["start"] + pred["dur"] - dur + lag
    return pred["start"] - dur + lag          # SF


def resolve_deps(entry, previous_key):
    deps = entry.deps
    if deps is None:
        deps = [(previous_key, FS)] if previous_key else []
    return [(d, FS, 0) if isinstance(d, str) else (d + (0,) if len(d) == 2 else d) for d in deps]


def earliest_start(entry, deps):
    """The day the relationships alone would allow, before anyone's
    availability is considered: what the list scheduler ranks by."""
    if entry.kind == "milestone":
        return entry.at if entry.at is not None else max(
            [floor_for(scheduled[k], t, lag, 0) for k, t, lag in deps] or [0])
    dur = effort_duration(0, entry.effort, entry.res) if entry.effort else entry.dur
    return next_workday(max([floor_for(scheduled[k], t, lag, dur) for k, t, lag in deps] or [0]),
                        working_days(entry.res) or MON_FRI_DAYS)


def schedule(entry, deps):

    if entry.kind == "milestone":
        start = entry.at if entry.at is not None else max(
            [floor_for(scheduled[k], t, lag, 0) for k, t, lag in deps] or [0])
        return start, 0

    days = working_days(entry.res) or MON_FRI_DAYS

    def workday(day):
        return next_workday(day, days)

    def duration_at(start):
        return effort_duration(start, entry.effort, entry.res) if entry.effort else entry.dur

    floor = 0
    for k, t, lag in deps:
        floor = max(floor, floor_for(scheduled[k], t, lag, duration_at(workday(floor))))
    start = workday(floor)
    # A duration can depend on the start day (effort-driven), and an FF/SF
    # floor depends on the duration, so settle both before levelling.
    for _ in range(3):
        dur = duration_at(start)
        needed = max([floor_for(scheduled[k], t, lag, dur) for k, t, lag in deps] or [0])
        if start >= needed:
            break
        start = workday(needed)
    dur = duration_at(start)
    if not entry.overlap:
        for _ in range(600):
            if all(not (demand_days(start, dur, r) & busy[r]) for r in entry.res):
                break
            start = workday(start + 1)
            dur = duration_at(start)
    for r in entry.res:
        busy[r] |= demand_days(start, dur, r)
    return start, dur


today = day_of(TODAY)


def progress(start, dur):
    if dur == 0:
        return 100 if start <= today else 0
    if start + dur <= today:
        return 100
    if start >= today:
        return 0
    # Running a little behind plan, as real projects do.
    return max(5, min(95, round(90 * (today - start) / dur / 5) * 5))


row = 3              # rows 0-2 hold the title band
phase_rows = []

kickoff = M("Programme kickoff", at=0, key="kickoff", timeline=True)
scheduled["kickoff"] = {"start": 0, "dur": 0}
items.append({"id": uid("item", "kickoff"), "kind": "milestone", "name": kickoff.name, "row": 2,
              "startDay": 0, "durationDays": 0, "percentComplete": 100, "showsOnTimeline": True,
              "color": color("#2C3E50")})
first_items = {}


def add_item(**fields):
    items.append(fields)
    return fields


# Lay the plan out in rows in the order it's written, but schedule it as
# a serial list scheduler: of the tasks whose predecessors are placed,
# always place the one that could start earliest (the longer one first
# on a tie). Booking people in the order the plan happens to be written
# instead lets early-written work grab them and starve the critical path.
layout = []          # (entry, key, deps, row, phase, ws_id)
for p_index, phase in enumerate(PLAN):
    phase_id = uid("phase", phase.name)
    add_item(id=phase_id, kind="summary", name=phase.name, row=row, startDay=0,
             durationDays=0, color=color(phase.color), showsOnTimeline=phase.timeline)
    phase_rows.append((phase.name, row))
    row += 1
    for ws in phase.workstreams:
        ws_id = uid("ws", phase.name, ws.name)
        add_item(id=ws_id, kind="summary", name=ws.name, row=row, startDay=0, durationDays=0,
                 parentID=phase_id, color=color(phase.color))
        row += 1
        previous = None
        for entry in ws.items:
            key = entry.key or f"{ws.name}:{entry.name}"
            layout.append((entry, key, resolve_deps(entry, previous), row, phase, ws_id))
            previous = key
            row += 1
    row += 1         # separator row after every phase

pending = list(range(len(layout)))
while pending:
    ready = [i for i in pending if all(k in scheduled for k, _, _ in layout[i][2])]
    assert ready, "dependency cycle or unknown key: " + ", ".join(layout[i][1] for i in pending[:5])
    pick = min(ready, key=lambda i: (earliest_start(layout[i][0], layout[i][2]), -(layout[i][0].dur or 0), i))
    entry, key, deps = layout[pick][0], layout[pick][1], layout[pick][2]
    start, dur = schedule(entry, deps)
    scheduled[key] = {"start": start, "dur": dur}
    pending.remove(pick)

for entry, key, deps, item_row, phase, ws_id in layout:
    start, dur = scheduled[key]["start"], scheduled[key]["dur"]
    item = {"id": uid("item", key), "kind": entry.kind, "name": entry.name, "row": item_row,
            "startDay": start, "durationDays": dur, "color": color(phase.color),
            "percentComplete": progress(start, dur)}
    if entry.kind == "task":
        item["parentID"] = ws_id
        if entry.res:
            item["resourceIDs"] = [RESOURCE_ID[r] for r in entry.res]
        if entry.effort:
            item["allocatedHours"] = entry.effort
    else:
        item["color"] = color("#2C3E50")
    if getattr(entry, "timeline", False):
        item["showsOnTimeline"] = True
    if entry.note:
        item["notes"] = entry.note
    items.append(item)
    first_items[key] = item
    for pred_key, dep_type, _ in deps:
        deps_out.append({"id": uid("dep", pred_key, key), "fromID": uid("item", pred_key),
                         "toID": item["id"], "type": dep_type})

for entry in STEERING:
    start, dur = schedule(entry, [])
    scheduled[entry.key] = {"start": start, "dur": 0}
    items.append({"id": uid("item", entry.key), "kind": "milestone", "name": entry.name, "row": row,
                  "startDay": start, "durationDays": 0, "percentComplete": progress(start, 0),
                  "color": color("#6B7B8C"), "sizeScale": 0.8})
row += 1

# ---------------------------------------------------------------- rollups


def children(summary_id):
    return [i for i in items if i.get("parentID") == summary_id]


def depth(item):
    d, parent = 0, item.get("parentID")
    while parent:
        d += 1
        parent = next(i for i in items if i["id"] == parent).get("parentID")
    return d


for summary in sorted((i for i in items if i["kind"] == "summary"), key=depth, reverse=True):
    kids = children(summary["id"])
    start = min(k["startDay"] for k in kids)
    end = max(k["startDay"] + k["durationDays"] for k in kids)
    summary["startDay"], summary["durationDays"] = start, end - start
    total = sum(k["durationDays"] for k in kids)
    summary["percentComplete"] = sum(k.get("percentComplete", 0) * k["durationDays"] for k in kids) / total if total else 0
    assert summary["row"] == min(k["row"] for k in kids) - 1, summary["name"]

# Every relationship must already hold, or the first edit would move things.
for dep in deps_out:
    a = next(i for i in items if i["id"] == dep["fromID"])
    b = next(i for i in items if i["id"] == dep["toID"])
    a_end, b_end = a["startDay"] + a["durationDays"], b["startDay"] + b["durationDays"]
    ok = {FS: b["startDay"] >= a_end, SS: b["startDay"] >= a["startDay"],
          FF: b_end >= a_end, SF: b_end >= a["startDay"]}[dep["type"]]
    assert ok, (a["name"], dep["type"], b["name"])

# ---------------------------------------------------------------- annotations

annotations = []
# Text boxes and callouts default to light text for a dark fill; these
# annotations use pale fills, so they name a dark ink explicitly.
INK = "#1F2933"


def item_by_key(key):
    return first_items[key]


def end_of(item):
    return item["startDay"] + item["durationDays"]


def text_box(key, text, row_, day, width, rows, **style):
    annotations.append({"id": uid("note", key), "kind": "textBox", "name": text, "row": row_,
                        "startDay": day, "durationDays": 0, "widthPoints": width, "heightRows": rows,
                        "color": color(style.pop("fill", "#F4F6F8")), "textColor": color(INK), **style})


def callout(key, text, target_key, width=210, gap_days=2):
    target = item_by_key(target_key)
    day = end_of(target) + gap_days
    # Tail from its base (16pt in from the body's left, on the bottom
    # edge) back to the target's finish, in points at the sample's zoom.
    body_height = ROW_HEIGHT * 0.6
    # CGSize encodes as a bare [width, height] pair.
    tip = [-(gap_days * DAY_WIDTH + 16), -body_height / 2]
    annotations.append({"id": uid("note", key), "kind": "callout", "name": text, "row": target["row"],
                        "startDay": day, "durationDays": 0, "widthPoints": width, "heightRows": 1,
                        "calloutTailTip": tip, "color": color("#FFF4C2"), "textColor": color(INK), "fontSize": 10,
                        "anchorItemID": target["id"],
                        "anchorOffsetPoints": [(day - target["startDay"]) * DAY_WIDTH, 0]})


def label(key, text, target_key, gap_days=2, italic=True):
    target = item_by_key(target_key)
    annotations.append({"id": uid("note", key), "kind": "text", "name": text, "row": target["row"],
                        "startDay": end_of(target) + gap_days, "durationDays": 0, "isItalic": italic,
                        "fontSize": 10, "horizontalTextAlign": "leading",
                        "textColor": color("#5A6570"), "color": color("#5A6570")})


def arrow(key, target_key, length=70, rotation=0):
    target = item_by_key(target_key)
    days = length / DAY_WIDTH
    annotations.append({"id": uid("note", key), "kind": "arrow", "name": "", "row": target["row"],
                        "startDay": target["startDay"] - days - 1, "durationDays": 0, "widthPoints": length,
                        "rotation": rotation, "lineWeight": 2.5, "color": color("#C0392B")})


def time_bar(key, name, day, hex_color="#8E8E93"):
    annotations.append({"id": uid("note", key), "kind": "timeBar", "name": name, "row": 0,
                        "startDay": day, "durationDays": 0, "color": color(hex_color)})


text_box("title", "Autonomous Driving Retrofit: hybrid SUV prototype", 0, 1, 520, 1.3,
         fontSize=15, fontWeight="semibold", horizontalTextAlign="leading", fill="#EAF1F8")
text_box("subtitle", "Fictional sample programme · supervised self-driving on a defined suburban + highway ODD",
         1, 1, 520, 1.2, fontSize=10, horizontalTextAlign="leading", fill="#F4F6F8")
team = "\n".join(f"{name}: {role}" + ("" if days == MON_FRI else f" ({'Mon–Thu' if days == MON_THU else 'Mon–Sat'})")
                 for name, role, _, days, _ in STAFF.values())
text_box("team", "Team\n" + team, 4, 150, 330, 7.5, fontSize=10, horizontalTextAlign="leading",
         verticalTextAlign="top", fill="#F7F7F2")
text_box("legend", "Reading this chart\nBrackets are phases and workstreams · red halo = critical path · "
         "red arrows = critical links · hatched graph bands = someone double-booked",
         13, 150, 330, 2.6, fontSize=9.5, horizontalTextAlign="leading", fill="#F7F7F2")

# Each phase is followed by one empty row (see the layout loop); the
# separator sits on it, above the next phase or the steering milestones.
for name, phase_row in phase_rows[1:] + [("end", row - 1)]:
    annotations.append({"id": uid("note", "sep", name), "kind": "separator", "name": "", "row": phase_row - 1,
                        "startDay": 0, "durationDays": 0, "color": color("#B8C0C8"), "sizeScale": 0.6})

time_bar("q2", "End FY Q4 (30 Jun)", day_of(datetime(2026, 6, 30, tzinfo=TZ)))
time_bar("q3", "End Q1 (30 Sep)", day_of(datetime(2026, 9, 30, tzinfo=TZ)))
time_bar("shutdown", "Year-end shutdown", day_of(datetime(2026, 12, 21, tzinfo=TZ)), "#C0392B")
time_bar("q4", "End Q2 (31 Dec)", day_of(datetime(2026, 12, 31, tzinfo=TZ)))
time_bar("q1", "End Q3 (31 Mar)", day_of(datetime(2027, 3, 31, tzinfo=TZ)))

callout("c_lidar", "Long lead: expedited from 12 to 6 weeks", "lidar_delivery")
callout("c_procure", "Dealer allocation risk; backup: fleet lease", "procure")
callout("c_hara", "Effort-driven: 64 h over Aiko's 4-day week", "hara", width=230)
callout("c_pdr", "PDR crunch double-books the leads: try Level Resources", "pdr_prep", width=260)
callout("c_dataset", "Vendor throughput gates all ML work", "dataset1")
callout("c_mapmatch", "Needs the HD map and INS both done", "mapmatch")
callout("c_isa", "External assessor: book 8 weeks ahead", "isa")
callout("c_regulator", "Regulator SLA 15 business days", "regulator")
callout("c_chase", "Start-to-finish: escort runs until remote ops starts", "chase", width=260)
callout("c_retrain", "Effort-driven: 120 h shared by Marcus + Grace", "retrain", width=250)

label("l_charter", "onboarding starts with it (SS)", "charter")
label("l_trace", "finishes with the SRS", "srs")
label("l_tracker", "dashboard finishes with tracker", "tracker")
label("l_can", "80 h effort-driven", "can")
label("l_evidence", "evidence feeds the assessor", "evidence")
label("l_pilot", "disengagement fixes finish with it", "pilot_sub")
label("l_release", "automated, every 2 weeks", "rel1")
label("l_drives", "3-day drives every 3 weeks", "drive1")
label("l_budget", "every quarter", "budget1")
label("l_remote", "starts with the highway pilot (SS)", "remote_ops")
label("l_tara", "feeds the secure gateway", "tara")
callout("c_targets", "Hire soft targets: purchase lead 16 wk", "targets")
callout("c_install1", "Waits on lidar, mounts and teardown", "install1")
callout("c_pilot", "Critical from here: any slip moves the demo", "pilot_sub", width=240)
label("l_demo", "go / no-go with the board", "demo")
label("l_first_lap", "track sign-off unlocks public roads", "first_lap")

arrow("a_srr", "srr")
arrow("a_dbw", "dbw")
arrow("a_first_lap", "first_lap")
arrow("a_permit", "permit")
arrow("a_demo", "demo", rotation=-15)


all_items = items + annotations
max_row = max(i["row"] for i in all_items)
last_day = max(i["startDay"] + i["durationDays"] for i in items)

resources = [{"id": RESOURCE_ID[k], "name": v[0], "availability": v[2],
              "workCalendar": {"workingWeekdays": v[3], "hoursPerDay": 8},
              "color": color(v[4]), "notes": v[1]} for k, v in STAFF.items()]

master = {
    "projectStart": iso(PROJECT_START), "projectEnd": iso(PROJECT_END),
    "items": all_items, "dependencies": deps_out, "resources": resources,
    "rowCount": max_row + 3, "zoom": ZOOM, "rowScale": ROW_SCALE,
    "showsResourceGraph": True, "resourceGraphUnit": "hoursPerDay",
    "showsCriticalPath": True, "showsTimeline": True,
}

# ---------------------------------------------------------------- summary tab

exec_items, exec_deps = [], []
phase_items = [i for i in items if i["kind"] == "summary" and "parentID" not in i][:9]
for n, phase_item in enumerate(phase_items):
    exec_items.append({"id": uid("exec", phase_item["name"]), "kind": "task", "name": phase_item["name"],
                       "row": 3 + n, "startDay": phase_item["startDay"], "durationDays": phase_item["durationDays"],
                       "percentComplete": round(phase_item["percentComplete"]), "color": phase_item["color"],
                       "sizeScale": 1.15, "fontSize": 13, "fontWeight": "semibold"})
for n, key in enumerate(["srr", "pdr", "cdr", "safety_ok", "permit", "demo"]):
    m = item_by_key(key)
    exec_items.append({"id": uid("exec", key), "kind": "milestone", "name": m["name"], "row": 13,
                       "startDay": m["startDay"], "durationDays": 0, "percentComplete": m["percentComplete"],
                       "color": color("#C0392B"), "sizeScale": 1.3})
exec_items.append({"id": uid("exec", "title"), "kind": "textBox", "name": "Vehicle Autonomy Programme: one-page view",
                   "row": 0, "startDay": 1, "durationDays": 0, "widthPoints": 460, "heightRows": 1.6,
                   "fontSize": 18, "fontWeight": "bold", "horizontalTextAlign": "leading", "color": color("#EAF1F8"),
                   "textColor": color(INK)})
exec_items.append({"id": uid("exec", "sep"), "kind": "separator", "name": "", "row": 12, "startDay": 0,
                   "durationDays": 0, "color": color("#B8C0C8")})
exec_items.append({"id": uid("exec", "gates"), "kind": "text", "name": "Gates", "row": 13, "startDay": 1,
                   "durationDays": 0, "fontSize": 13, "fontWeight": "semibold", "horizontalTextAlign": "leading"})
exec_items.append({"id": uid("exec", "callout"), "kind": "callout", "name": "Road trials hinge on safety-case approval",
                   "row": 15, "startDay": item_by_key("safety_ok")["startDay"] - 20, "durationDays": 0,
                   "widthPoints": 250, "heightRows": 1.4, "fontSize": 12, "color": color("#FFF4C2"), "textColor": color(INK),
                   "calloutTailTip": [20 * DAY_WIDTH - 16, -ROW_HEIGHT * 1.2 * 1.3]})
summary_tab = {
    "projectStart": iso(PROJECT_START), "projectEnd": iso(PROJECT_END),
    "items": exec_items, "dependencies": exec_deps, "rowCount": 18,
    "zoom": ZOOM, "rowScale": 1.2,
}

master_id, summary_id = uid("sheet", "master"), uid("sheet", "summary")
document = {
    "formatVersion": 2,
    "activeSheetID": master_id,
    "sheets": [
        {"id": master_id, "name": "Master Schedule", "chart": master},
        {"id": summary_id, "name": "Executive Summary", "chart": summary_tab},
    ],
}

with open(OUT, "w") as f:
    json.dump(document, f, indent=1, ensure_ascii=False, sort_keys=True)

kinds = {}
for i in all_items:
    kinds[i["kind"]] = kinds.get(i["kind"], 0) + 1
print(f"{len(all_items)} entries on the master schedule: {kinds}")
print(f"{len(deps_out)} relationships: " + ", ".join(
    f"{t}={sum(1 for d in deps_out if d['type'] == t)}" for t in (FS, SS, FF, SF)))
print(f"schedule runs day 0 to day {last_day:.0f} "
      f"({(PROJECT_START + timedelta(days=last_day)).date()}); rows {max_row + 1}")
overbooked = {}
for key in STAFF:
    days = {}
    for i in items:
        if RESOURCE_ID[key] in i.get("resourceIDs", []):
            for d in demand_days(i["startDay"], i["durationDays"], key):
                days[d] = days.get(d, 0) + 1
    overbooked[STAFF[key][0]] = sum(1 for c in days.values() if c > 1)
print("days double-booked per person:", overbooked)
