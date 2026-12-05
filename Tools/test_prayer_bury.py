#!/usr/bin/env python3
"""Offline checks: bone burying grants Prayer XP (matches Lite item ids/values), drops exist, UI paths wired."""
import json, pathlib, re, sys
root = pathlib.Path(__file__).resolve().parent.parent
R = lambda p: (root / p).read_text(encoding="utf-8", errors="replace")
errs = []

items = json.loads(R("Content/Data/items.json"))
items = items.get("items", items)
# Same ids and XP as Lite js/items.js (Bones 10, Big bones 30, Dragon bones 72).
XP = {"Bones": 10, "Big bones": 30, "Dragon bones": 72}
for name, xp in XP.items():
    it = items.get(name)
    if not it: errs.append(f"item {name} missing"); continue
    if it.get("type") != "bones": errs.append(f"{name} should be type bones")
    if it.get("prayerXp") != xp: errs.append(f"{name} prayerXp should be {xp}, is {it.get('prayerXp')}")
if not (XP["Bones"] < XP["Big bones"] < XP["Dragon bones"]): errs.append("bone XP should rise by tier")

skills = json.loads(R("Content/Data/skills.json"))["skills"]
if "Prayer" not in skills: errs.append("Prayer skill missing from skills.json (old saves default new skills to level 1 / 0 xp)")

mobs = json.loads(R("Content/Data/mobs.json"))
loot = mobs["loot"]
drops = {k: [d.get("item") for d in v] for k, v in loot.items()}
for k, v in drops.items():
    for n in v:
        if n and "bones" in n.lower() and "rune" not in n.lower() and n not in XP:
            errs.append(f"{k} drops unknown bone item {n}")
if not any("Bones" in v for v in drops.values()): errs.append("no mob drops Bones")
if not any("Big bones" in v for v in drops.values()): errs.append("no mob drops Big bones")
if not any("Dragon bones" in v for v in drops.values()): errs.append("no mob drops Dragon bones")
for g in ("Goblin", "Cow"):
    if g in loot and "Bones" not in drops[g]: errs.append(f"{g} should drop Bones")

stats = R("Source/Aerondel/Core/PlayerStatsComponent.cpp")
m = re.search(r"bool UPlayerStatsComponent::BuryBones\(.*?\n}\n", stats, re.S)
body = m.group(0) if m else ""
for need in ("RemoveFromSlot(InventorySlot, 1)", "BuryXp(", 'FindSkill(TEXT("prayer"))', "buryRestore", "PlayBodyAnim", "OnBonesBuried", "Prayer XP"):
    if need not in body: errs.append(f"BuryBones missing {need}")
if "BuryBones(InventorySlot)" not in stats.split("bool UPlayerStatsComponent::UseInventorySlot")[1].split("bool UPlayerStatsComponent::BuryBones")[0]:
    errs.append("UseInventorySlot should route bones to BuryBones (desktop click / VR 'Use')")
if "BuryAll" not in stats or "SetTimer(BuryTimer" not in stats: errs.append("Bury all timer missing")
tick = stats.split("void UPlayerStatsComponent::BuryTick()")[1].split("bool UPlayerStatsComponent::CleanHerb")[0]
if "GetVelocity()" not in tick or "GetTarget()" not in tick: errs.append("Bury all should stop when the player moves or starts a fight")
if "ClearTimer(BuryTimer)" not in stats: errs.append("Bury all must clear its timer when done")
panels = R("Source/Aerondel/UI/AerondelPanels.cpp")
if "BuryAll(" not in panels or 'TEXT("Bury")' not in panels: errs.append("Inventory panel (VR wrist) needs Bury / Bury all")
if "Item->PrayerXp <= 0.f" not in stats: errs.append("BuryBones should key off PrayerXp")
rules = R("Source/Aerondel/Rules/AerondelRules.cpp")
if "buryXp" not in rules: errs.append("BuryXp should apply the prayer buryXp perk")
if "ClearTimer" not in stats: errs.append("timers must be cleared")
if errs:
    print("FAIL " + "\nFAIL ".join(errs)); sys.exit(1)
print("OK prayer bury")
