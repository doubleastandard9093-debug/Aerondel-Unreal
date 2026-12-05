#!/usr/bin/env python3
"""Offline checks for Content/Python/place_activities.py (no Unreal): counts, ids, idempotent keys, hooks, menu."""
import json, os, re, sys, types, unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PY = os.path.join(ROOT, "Content", "Python")
CONTENT = os.path.join(ROOT, "Content")
sys.path.insert(0, PY)
def R(p):
    with open(os.path.join(ROOT, p), encoding="utf-8") as f: return f.read()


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
        cls.TF = pa.load_townsfolk(CONTENT)
        cls.plan = pa.plan_all(cls.P, cls.A, cls.TF)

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


class Townsfolk(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        sys.modules.pop("unreal", None)
        import place_activities as pa
        cls.pa = pa
        cls.P, cls.A = pa.load(CONTENT)
        cls.TF = pa.load_townsfolk(CONTENT)
        cls.plan = pa.plan_all(cls.P, cls.A, cls.TF)
        cls.items = json.load(open(os.path.join(CONTENT, "Data", "items.json")))["items"]
        cls.mobs = json.load(open(os.path.join(CONTENT, "Data", "mobs.json")))

    def test_every_thieve_target_has_a_placed_attackable_townsperson(self):
        covered = {self.TF["monsters"][next(n for n in self.TF["monsters"] if self.pa.re.sub(r"[^a-z0-9]+", "_", n.lower()).strip("_") == t["def"])]["thieve"] for t in self.plan["townsfolk"]}
        self.assertEqual(covered, set(self.A["thieveTargets"]))
        self.assertEqual(len(self.plan["townsfolk"]), 19)

    def test_new_mob_names_do_not_collide_with_exported_mobs(self):
        for n in self.TF["monsters"]:
            self.assertNotIn(n, self.mobs["monsters"], "mobs.json is regenerated from Lite; keep townsfolk separate")

    def test_combat_stats_scale_with_thieving_level(self):
        order = ["Man", "Woman", "Farmer", "Sailor", "Warrior", "Guard", "Knight", "Paladin", "Hero"]
        lv = {n: self.TF["monsters"][next(k for k, v in self.TF["monsters"].items() if v["thieve"] == n)] for n in order}
        self.assertLessEqual(lv["Man"]["level"], 3); self.assertLessEqual(lv["Farmer"]["level"], 5)
        levels = [lv[n]["level"] for n in order]
        self.assertEqual(levels, sorted(levels))
        for m in self.TF["monsters"].values():
            self.assertIs(m["aggressive"], False, "townsfolk must never aggro")
            self.assertGreater(m["respawn"], 0)
            self.assertLessEqual(m["hp"], 700)

    def test_bones_drop_and_items_exist(self):
        for n in self.TF["monsters"]:
            names = [e["item"] for e in self.TF["loot"][n]]
            self.assertTrue(any("ones" in x for x in names), n + " should drop bones")
            for x in names: self.assertTrue(x == "Coins" or x in self.items, x)
        for n, st in self.TF["stalls"].items():
            for e in st["loot"]: self.assertTrue(e["item"] == "Coins" or e["item"] in self.items, e["item"])

    def test_stalls(self):
        self.assertEqual(len(self.plan["stalls"]), 5)
        self.assertLessEqual(len(self.TF["stalls"]), 6)
        for n, st in self.TF["stalls"].items():
            self.assertGreater(st["cooldown"], 0); self.assertGreater(st["xp"], 0)
            self.assertNotIn(n, self.A["thieveTargets"])
        lv = sorted(st["level"] for st in self.TF["stalls"].values())
        self.assertEqual(lv[0], 2)   # a starter stall exists
        ids = [s["id"] for s in self.plan["stalls"]]
        self.assertEqual(len(ids), len(set(s["label"] for s in self.plan["stalls"])))

    def test_stalls_not_inside_buildings(self):
        w = json.load(open(os.path.join(CONTENT, "Data", "world.json")))
        for s in self.plan["stalls"]:
            for b in w["buildings"]:
                self.assertFalse(abs(s["x"] - b[0]) < b[2] / 2 + 1.0 and abs(s["z"] - b[1]) < b[3] / 2 + 1.0, (s["label"], b[6]))

    def test_cpp_wiring(self):
        defs = R("Source/Aerondel/Data/ContentDefs.h"); mob = R("Source/Aerondel/Data/MobDef.h")
        self.assertIn("bStall", defs); self.assertIn("CooldownSeconds", defs); self.assertIn("FName ThieveTarget", mob)
        ld = R("Source/Aerondel/Data/JsonContentLoader.cpp")
        self.assertIn('LoadFile(Dir, TEXT("townsfolk.json"))', ld)
        self.assertIn('TEXT("aggressive")', ld); self.assertIn('TEXT("thieve")', ld); self.assertIn("bStall = true", ld)
        act = R("Source/Aerondel/Activities/ActivityActors.cpp")
        self.assertIn("AThieveTarget::Pickpocket", act); self.assertIn("ReadyAt", act)
        m = R("Source/Aerondel/Combat/AerondelMob.cpp")
        self.assertIn("AThieveTarget::Pickpocket(InInstigator, Definition->ThieveTarget", m)
        self.assertIn("bPickpocketClicks", R("Source/Aerondel/Core/PlayerStatsComponent.h"))
        self.assertIn("bPickpocketClicks", R("Source/Aerondel/UI/AerondelPanels.cpp"))
        sv = R("Source/Aerondel/Save/AerondelSaveSubsystem.cpp") + R("Source/Aerondel/Save/AerondelSaveGame.h")
        self.assertNotIn("bPickpocketClicks", sv, "click mode is runtime-only so old saves are untouched")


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
        self.assertEqual(c1["stalls"], 5); self.assertEqual(c1["townsfolk"], 19)
        st = [a for a in world if a.cls.__name__ == "ThieveTarget"]
        mobs = [a for a in world if a.cls.__name__ == "AerondelMob"]
        self.assertEqual(len(st), 5); self.assertEqual(len(mobs), 19)
        self.assertEqual({a.props["target_id"] for a in st}, {"produce_stall", "meat_stall", "fish_stall", "wool_and_hide_stall", "gem_stall"})
        self.assertTrue(all(a.folder == "Activities/Thieving" for a in st))
        self.assertTrue(all(a.folder == "Mobs/Townsfolk" for a in mobs))
        ag = [a for a in world if a.cls.__name__ == "AgilityObstacleActor"]
        al = [a for a in world if a.cls.__name__ == "RuneAltar"]
        self.assertEqual(len(ag), 17); self.assertEqual(len(al), 9)
        self.assertEqual({a.props["course_id"] for a in ag}, {"larkhaven", "highcrest", "saltreach", "whitecairn"})
        self.assertEqual(sorted(a.props["altar_id"] for a in al), sorted(["air", "thought", "water", "earth", "fire", "vital", "havoc", "grave", "crimson"]))
        for a in ag: self.assertTrue(a.folder.startswith("Activities/Agility") and a.props["end"].x > 0)
        for a in al: self.assertEqual(a.folder, "Activities/Altars")
        for a in world: self.assertTrue(any(t.startswith(("AerondelBuilt:Activities/", "AerondelBuilt:Mobs/Townsfolk/")) for t in a.tags))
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
        self.assertIn('"Mobs"', R("Content/Python/build_starter_town.py"))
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
