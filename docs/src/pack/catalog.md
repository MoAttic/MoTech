<!-- motech:generated, do not edit by hand -->
[Prev](achievement_profile.md) | [Up](../../Home.md) | [Next](catalog_boot.md)

# catalog

The boot asset catalog, the integrity gate and the additive modpack rules, where a mod overrides only when opted in. A declaration MUST outlive every gate built from it.

- Module: `pack`
- Header: `include/motech/catalog.h`
- Source: `src/pack/catalog.c`

## Types

- `MoTechAssetFormat`: Pins the exact pixel or sample layout the game decodes.
- `MoTechRuleKind`: Selects how the pixel size of an image is judged against its design size.
- `MoTechAssetRule`: Accepts a pixel size that keeps the design aspect ratio and stays between min_scale times the design size and max_dim. A grid also divides evenly into its cells.
- `MoTechRuleVerdict`: Names why a pixel size passes or fails its rule.
- `MoTechAssetExpect`: States the canonical path, the kind, the exact format, the geometry rule and the fate of boot when the file is bad.
- `MoTechEditionCatalog`: Holds a shared table and an edition table so editions never repeat shared paths.
- `MoTechModpackDecl`: Lists the capabilities, the folders open to a mod, the recognized editions and an optional re-extraction callback.
- `MoTechBootReason`: Classifies one issue of the recovery list.
- `MoTechBootIssue`: Names the path, the reason, the layer that holds the bad file and the exact rule.
- `MoTechBootAction`: Names the three actions of the recovery screen.
- `MoTechBootConfig`: Names the pack root, the active mods, the declaration and an optional disk seam.
- `MoTechBootGate`: Checks every expected file of the detected edition in small steps.
- `MoTechEntryKind`: Separates the id spaces, so a roster and an arena may share one id.
- `MoTechEntryIntent`: An addition needs a new id. An override replaces the entry that already has the id.
- `MoTechEntry`: Names the entry and carries the data of the game, which MoTech never reads.
- `MoTechEntryTable`: Lists the entries in the order the layer registers them.
- `MoTechMergedEntry`: Holds an entry and the layer it came from: 0 is base and i + 1 is mod i.
- `MoTechMergeInput`: Names the declaration, the base table and the mod tables in load order.

## Functions

- `motech_asset_rule_check`: Returns MOTECH_VERDICT_OK when the size satisfies the rule, else the first failure.
- `motech_rule_verdict_name`: Returns the short printable reason of the verdict.
- `motech_asset_rule_scale`: Writes pixels per design unit on each axis, so 9 slice insets scale by the same factors.
- `motech_asset_rule_cell`: Writes the pixel width and height of a single glyph cell of the size.
- `motech_modpack_decl_validate`: Returns MOTECH_OK for a sound declaration. Returns MOTECH_ERR_CONTRACT for a live reload flag without a reload hook, an unknown capability bit, a non canonical prefix, an invalid path or an invalid rule.
- `motech_boot_gate_create`: Validates the declaration, mounts a base view and one view per mod, and queues the scan. A mod that holds a path motech_pack_validate_path refuses or a file outside the open folders, or that cannot be listed, as with a folder path over 255 bytes, is an issue that masks its whole mod. With MOTECH_MOD_ADDITIVE and no MOTECH_MOD_ASSETS_OVERRIDE, so is a mod file that base or an earlier mod holds. With MOTECH_MOD_ASSETS_OVERRIDE and no MOTECH_MOD_ADDITIVE, so is a mod file that neither base nor the catalog of the edition holds.
- `motech_boot_gate_destroy`: Frees every view and the gate.
- `motech_boot_gate_step`: Checks up to max_items files and returns how many remain. When a mod gets masked, the earlier files it shadowed are judged again, so no unchecked copy is ever mounted.
- `motech_boot_gate_progress`: Writes how many files were checked and how many exist in total.
- `motech_boot_gate_issue_count`: Returns every issue found, including those past the stored list.
- `motech_boot_gate_issue`: Copies the issue at the index and returns true, or returns false past the list.
- `motech_boot_gate_edition`: Returns the edition id, or nullptr while no edition matched.
- `motech_boot_gate_action_enabled`: Returns true when the action is allowed now. Continue is off while a fatal issue stands and while the scan is unfinished. Exit is always on.
- `motech_boot_gate_continue`: Remounts the target with the base and, in load order, every mod that has no issue.
- `motech_boot_gate_reextract`: Runs the declaration callback, rebuilds every view and queues the scan from the start.
- `motech_catalog_merge`: Writes base, then additions in load order. The last override of an id takes its place. A bad entry refuses the merge: MOTECH_ERR_INVALID if malformed or an override in base, MOTECH_ERR_EXISTS for a taken or repeated id, MOTECH_ERR_NOT_FOUND for an override of nothing and MOTECH_ERR_UNSUPPORTED for a missing capability or a closed folder. A short output gives MOTECH_ERR_FULL.

---

## Related

- Module: `pack`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [fs](../core/fs.md)
  - [vfs](vfs.md)
- Used By: none
