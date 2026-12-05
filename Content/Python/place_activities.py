"""
Aerondel > Place activities (Agility, Altars, ...) - current map.

Places the Agility course obstacles (AAgilityObstacleActor), and Glyphcraft rune altars (ARuneAltar) into the OPEN World map
from Content/Data/activity_placements.json (positions mirror Gielinor-Lite js/world.js) and Content/Data/activities.json (ids).
Actors are spawned through build_starter_town.spawn(), so every one carries an AerondelBuilt:<folder/label@loc> tag: re-running
reuses the same actor instead of stacking duplicates, and "Remove duplicate builder actors" sees the Activities/ folders.
Ground is the single flat World ground slab at Z = 0, so every actor sits at Z = 0 (same as the resource nodes).

The pure planning functions have no editor dependency (covered by Tools/test_place_activities.py).
"""
import json
import math
import os

try:
    import unreal  # noqa: F401  (absent in the offline tests)
except ImportError:  # pragma: no cover
    unreal = None

F_AGILITY = "Activities/Agility"
F_ALTARS = "Activities/Altars"
FOLDERS = (F_AGILITY, F_ALTARS)

# kind -> (size along the course, across, height) in metres; None for "course length". Cheap one-cube stand-ins.
OBSTACLE_LOOK = {
    "log": (None, 0.45, 0.45, (0.48, 0.35, 0.2)),
    "net": (0.2, 2.0, 2.4, (0.79, 0.72, 0.54)),
    "rope": (None, 0.12, 0.12, (0.85, 0.78, 0.6)),
    "pipe": (None, 1.0, 1.0, (0.42, 0.42, 0.44)),
    "wall": (0.5, 2.0, 2.4, (0.54, 0.52, 0.48)),
    "gap": (None, 1.2, 0.15, (0.2, 0.2, 0.24)),
}
ALTAR_STONE = (0.6, 0.58, 0.54)


def load(content_dir):
    with open(os.path.join(content_dir, "Data", "activity_placements.json"), encoding="utf-8") as f:
        placements = json.load(f)
    with open(os.path.join(content_dir, "Data", "activities.json"), encoding="utf-8") as f:
        activities = json.load(f)
    return placements, activities


def hex_rgb(h):
    h = int(h, 16)
    return ((h >> 16 & 255) / 255.0, (h >> 8 & 255) / 255.0, (h & 255) / 255.0)


def plan_agility(placements, activities):
    """One dict per obstacle: course, index, label, start (x, z) metres, yaw degrees, length metres, kind."""
    out = []
    for cid, layout in placements["agility"].items():
        course = activities["agilityCourses"][cid]
        obstacles = course["obstacles"]
        if len(obstacles) != len(layout):
            raise ValueError("%s: %d obstacles in activities.json but %d positions" % (cid, len(obstacles), len(layout)))
        for i, (sx, sz, ex, ez) in enumerate(layout):
            dx, dz = ex - sx, ez - sz
            out.append({
                "course": cid, "index": i, "kind": obstacles[i]["kind"],
                "label": "%s %d %s" % (cid, i, obstacles[i]["name"]),
                "x": sx, "z": sz, "length": math.hypot(dx, dz),
                "yaw": math.degrees(math.atan2(dz, dx)),  # UE: X (web x) turns toward Y (web z)
            })
    return out


def altar_id(name):
    return name.lower().replace(" ", "_")


def plan_altars(placements, activities):
    out = []
    for a in placements["altars"]:
        if a["altar"] not in activities["runeAltars"]:
            raise ValueError("altar %s is not in activities.json runeAltars" % a["altar"])
        out.append({"altar": a["altar"], "id": altar_id(a["altar"]), "label": "%s altar" % a["altar"], "x": a["x"], "z": a["z"], "glow": a["glow"]})
    return out


def plan_all(placements, activities):
    return {"agility": plan_agility(placements, activities), "altars": plan_altars(placements, activities)}


# ---------------------------------------------------------------- editor side
def _clickable_only(comp):
    """Clickable (visibility trace) but never blocks walking or carves the navmesh."""
    from aerondel_util import try_call
    try_call(comp, "set_collision_profile_name", "OverlapAllDynamic")
    try_call(comp, "set_collision_response_to_channel", unreal.CollisionChannel.ECC_VISIBILITY, unreal.CollisionResponseType.ECR_BLOCK)
    try_call(comp, "set_editor_property", "can_ever_affect_navigation", False)


def _spawn_obstacle(bst, mat, o, activities):
    cls = getattr(unreal, "AgilityObstacleActor", None)
    if cls is None:
        unreal.log_error("[Aerondel] AgilityObstacleActor class missing: rebuild the C++ module first.")
        return None
    along, across, high, rgb = OBSTACLE_LOOK.get(o["kind"], OBSTACLE_LOOK["log"])
    length = o["length"]
    along = length if along is None else along
    a = bst.spawn(cls, bst.V(o["x"], 0, o["z"]), unreal.Rotator(0, 0, o["yaw"]), name=o["label"], folder=F_AGILITY)
    a.set_editor_property("course_id", unreal.Name(o["course"]))
    a.set_editor_property("index", o["index"])
    # Actor +X points at the landing spot; End is local, a metre above the ground so the capsule isn't buried.
    a.set_editor_property("end", unreal.Vector(length * 100.0, 0.0, 100.0))
    a.set_editor_property("range", 250.0)
    ob = activities["agilityObstacles"].get("%s:%d" % (o["course"], o["index"]), {})
    a.set_editor_property("display_name", ob.get("name", o["label"]))
    m = a.get_editor_property("mesh")
    bst.set_mesh(m, bst.CUBE, (along, across, high), mat("Agility_" + o["kind"], rgb), rel=(length * 50.0, 0, high * 50.0))
    _clickable_only(m)
    return bst.label(a, o["label"], F_AGILITY)


def _spawn_altar(bst, mat, t):
    cls = getattr(unreal, "RuneAltar", None)
    if cls is None:
        unreal.log_error("[Aerondel] RuneAltar class missing: rebuild the C++ module first.")
        return None
    a = bst.spawn(cls, bst.V(t["x"], 0, t["z"]), name=t["label"], folder=F_ALTARS)
    a.set_editor_property("altar_id", unreal.Name(t["id"]))
    a.set_editor_property("range", 300.0)
    a.set_editor_property("display_name", t["label"])
    m = a.get_editor_property("mesh")
    bst.set_mesh(m, bst.CUBE, (1.3, 1.0, 0.8), mat("Altar_stone", ALTAR_STONE, 0.9), rel=(0, 0, 40))
    _clickable_only(m)
    bst.label(a, t["label"], F_ALTARS)
    # Glow orb (one sphere, no light, so Low stays cheap).
    bst.box("%s glow" % t["label"], F_ALTARS, (t["x"], 1.25, t["z"]), (0.6, 0.6, 0.6),
            mat("Altar_glow_" + t["glow"], hex_rgb(t["glow"]), 0.3), shape=bst.SPHERE, collide=False)
    return a


def build(content_dir=None):
    """Place everything in the open level. Idempotent. Returns counts per kind."""
    import build_starter_town as bst
    from aerondel_util import mat
    placements, activities = load(content_dir or unreal.Paths.project_content_dir())
    plan = plan_all(placements, activities)
    bst.rebuild_built_index()
    counts = {"agility": 0, "altars": 0}
    for o in plan["agility"]:
        if _spawn_obstacle(bst, mat, o, activities):
            counts["agility"] += 1
    for t in plan["altars"]:
        if _spawn_altar(bst, mat, t):
            counts["altars"] += 1
    unreal.log("[Aerondel] Activities placed: %d agility obstacles, %d rune altars." % (counts["agility"], counts["altars"]))
    return counts


def run():
    """Menu entry: place into the already-open World map (rerun-safe), then save."""
    import build_starter_town as bst
    from aerondel_util import save_level
    unreal.log_warning("[Aerondel] Placing activities (Agility, Altars) in the current map...")
    counts = build()
    try:
        save_level()
    except Exception as e:  # noqa: BLE001
        unreal.log_warning("[Aerondel] save failed (%s); use File > Save All." % e)
    msg = "Placed %s. Rerunning this is safe (no duplicates). Save All if prompted." % ", ".join("%d %s" % (v, k) for k, v in counts.items())
    unreal.log_warning("[Aerondel] " + msg)
    try:
        unreal.EditorDialog.show_message("Aerondel", msg, unreal.AppMsgType.OK)
    except Exception:
        pass
    return counts
