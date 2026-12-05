#!/usr/bin/env python3
"""Offline checks for Content/Python/place_activities.py (no Unreal): counts, ids, idempotent keys, hooks, menu."""
import json, os, re, sys, types, unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PY = os.path.join(ROOT, "Content", "Python")
CONTENT = os.path.join(ROOT, "Content")
sys.path.insert(0, PY)
R = lambda p: open(os.path.join(ROOT, p), encoding="utf-8").read()


# ---------------------------------------------------------------- tiny fake editor
class Vec:
    def __init__(self, x=0, y=0, z=0): self.x, self.y, self.z = x, y, z
class Rot:
    def __init__(self, r=0, p=0, y=0): self.roll, self.pitch, self.yaw = r, p, y
class Actor:
    def __init__(self, cls, loc, rot):
        self.cls, self.loc, self.rot, self.props, self.tags, self.label_, self.folder = cls, loc, rot, {}, [], "", ""
        self.mesh = types.SimpleNamespace(props={})
        self.destroyed = False
    def set_editor_property(self, k, v): self.props[k] = v
    def get_editor_property(self, k):
        return self.mesh if k in ("mesh", "depleted_mesh") else self.props.get(k, [])
    def set_actor_location(self, *a, **k): pass
    def set_actor_rotation(self, *a, **k): pass
    def get_actor_location(self): return self.loc

def _install(world):
    """world: list that collects spawned actors. Returns (place_activities module, key index)."""
    index = {}
    un = types.ModuleType("unreal")
    un.Vector = Vec; un.Rotator = Rot; un.Name = str
    un.CollisionChannel = types.SimpleNamespace(ECC_VISIBILITY="vis")
    un.CollisionResponseType = types.SimpleNamespace(ECR_BLOCK="block")
    un.AppMsgType = types.SimpleNamespace(OK=1)
    un.Paths = types.SimpleNamespace(project_content_dir=lambda: CONTENT + os.sep)
    un.log = un.log_warning = un.log_error = lambda *a, **k: None
    for n in ("AgilityObstacleActor", "RuneAltar", "ThieveTarget", "AerondelMob", "StaticMeshActor"):
        setattr(un, n, type(n, (), {}))
    sys.modules["unreal"] = un

    bst = types.ModuleType("build_starter_town")
    bst.CUBE, bst.SPHERE, bst.CYL = "cube", "sphere", "cyl"
    bst.V = lambda x, y, z: Vec(x * 100.0, z * 100.0, y * 100.0)
    bst.rebuild_built_index = lambda: None
    def key_of(folder, name, loc): return "%s/%s@%d,%d,%d" % (folder, name, round(loc.x), round(loc.y), round(loc.z))
    def spawn(cls, loc, rot=None, key=None, name=None, folder=None):
        k = key or (key_of(folder, name, loc) if name is not None and folder is not None else None)
        if k and k in index:
            return index[k]
        a = Actor(cls, loc, rot); world.append(a)
        if k: index[k] = a
        return a
    def label(a, text, folder):
        a.label_, a.folder = text, folder
        t = "AerondelBuilt:" + key_of(folder, text, a.loc)
        if t not in a.tags: a.tags.append(t)
        return a
    def box(name, folder, center, size, material, shape="cube", yaw=0.0, collide=True, decor=False):
        return label(spawn(un.StaticMeshActor, bst.V(*center), name=name, folder=folder), name, folder)
    bst.spawn, bst.label, bst.box = spawn, label, box
    bst.set_mesh = lambda comp, shape, scale, material, rel=(0, 0, 0): comp.props.update(shape=shape, scale=scale, rel=rel)
    sys.modules["build_starter_town"] = bst
    au = types.ModuleType("aerondel_util")
    au.mat = lambda *a, **k: "mat"
    au.try_call = lambda *a, **k: None
    au.save_level = lambda: True
    sys.modules["aerondel_util"] = au
    sys.modules.pop("place_activities", None)
    import place_activities
    return place_activities


class Plan(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        sys.modules.pop("unreal", None)
        import place_activities as pa
        cls.pa = pa
        cls.P, cls.A = pa.load(CONTENT)
        cls.plan = pa.plan_all(cls.P, cls.A)

    def test_counts(self):
        self.assertEqual(len(self.plan["agility"]), 17)
        self.assertEqual(len(self.A["agilityObstacles"]), 17)
        self.assertEqual(len(self.plan["altars"]), 9)
        self.assertEqual(len(self.A["runeAltars"]), 9)
        self.assertEqual({o["course"] for o in self.plan["agility"]}, set(self.A["agilityCourses"]))
        self.assertEqual({a["altar"] for a in self.plan["altars"]}, set(self.A["runeAltars"]))

    def test_every_obstacle_index_matches_data(self):
        for o in self.plan["agility"]:
            self.assertIn("%s:%d" % (o["course"], o["index"]), self.A["agilityObstacles"])
            self.assertIn(o["kind"], self.pa.OBSTACLE_LOOK)
            self.assertGreater(o["length"], 0.5)
        for cid, c in self.A["agilityCourses"].items():
            self.assertEqual([o["index"] for o in self.plan["agility"] if o["course"] == cid], list(range(len(c["obstacles"]))))

    def test_labels_unique_so_keys_are_unique(self):
        labels = [o["label"] for o in self.plan["agility"]] + [a["label"] for a in self.plan["altars"]]
        self.assertEqual(len(labels), len(set(labels)))

    def test_positions_inside_world(self):
        half = json.load(open(os.path.join(CONTENT, "Data", "world.json")))["worldHalf"]
        for o in self.plan["agility"]: self.assertLess(max(abs(o["x"]), abs(o["z"])), half)
        for a in self.plan["altars"]: self.assertLess(max(abs(a["x"]), abs(a["z"])), half)


class FakeRun(unittest.TestCase):
    def _run_twice(self):
        world = []
        pa = _install(world)
        c1 = pa.build(CONTENT + os.sep); n1 = len(world)
        c2 = pa.build(CONTENT + os.sep); n2 = len(world)
        return pa, world, c1, c2, n1, n2

    def test_idempotent_and_ids(self):
        pa, world, c1, c2, n1, n2 = self._run_twice()
        self.assertEqual(c1, c2)
        self.assertEqual(n1, n2, "second run must not spawn new actors")
        self.assertEqual(c1["agility"], 17); self.assertEqual(c1["altars"], 9)
        ag = [a for a in world if a.cls.__name__ == "AgilityObstacleActor"]
        al = [a for a in world if a.cls.__name__ == "RuneAltar"]
        self.assertEqual(len(ag), 17); self.assertEqual(len(al), 9)
        self.assertEqual({a.props["course_id"] for a in ag}, {"larkhaven", "highcrest", "saltreach", "whitecairn"})
        self.assertEqual(sorted(a.props["altar_id"] for a in al), sorted(["air", "thought", "water", "earth", "fire", "vital", "havoc", "grave", "crimson"]))
        for a in ag: self.assertTrue(a.folder.startswith("Activities/Agility") and a.props["end"].x > 0)
        for a in al: self.assertEqual(a.folder, "Activities/Altars")
        for a in world: self.assertTrue(any(t.startswith("AerondelBuilt:Activities/") for t in a.tags))
        keys = [t for a in world for t in a.tags if t.startswith("AerondelBuilt:")]
        self.assertEqual(len(keys), len(set(keys)), "builder keys must be unique so cleanup never merges different actors")


class Wiring(unittest.TestCase):
    def test_builder_folders_and_classes(self):
        src = R("Content/Python/build_starter_town.py")
        self.assertRegex(src, r'_BUILDER_FOLDER_PREFIXES = \([^)]*"Activities"')
        for c in ("AgilityObstacleActor", "ThieveTarget", "RuneAltar"):
            self.assertIn('"%s"' % c, src)

    def test_full_builds_hook_it(self):
        self.assertIn("place_activities.build()", R("Content/Python/build_world_blockout.py"))
        lap = R("Content/Python/aerondel_laptop.py")
        self.assertIn("place_activities.build()", lap)
        self.assertIn('ids.append("activities")', lap)
        self.assertIn("place_activities", R("Content/Python/aerondel_full_world.py"))

    def test_menu_entry(self):
        ini = R("Content/Python/init_unreal.py")
        self.assertIn('"Place activities (Agility, Thieving, Altars) - current map"', ini)
        self.assertIn("place_activities.run()", ini)
        self.assertIn("place_activities", ini.split('("BuildWorldBlockout"')[1].split('("BuildWorldBlockoutSmall"')[0])

    def test_cpp_exposes_ids(self):
        h = R("Source/Aerondel/Activities/ActivityActors.h")
        for p in ("FName CourseId", "int32 Index", "FVector End", "FName TargetId", "FName AltarId"):
            self.assertIn(p, h)

    def test_next_steps_marked_done(self):
        txt = R("docs/NEXT_STEPS.md")
        self.assertIn("Place activities (Agility, Thieving, Altars)", txt)


if __name__ == "__main__":
    unittest.main()
