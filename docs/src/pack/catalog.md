<!-- motech:generated, do not edit by hand -->
[Prev](../net/net.md) | [Up](../../Home.md) | [Next](manifest.md)

# catalog

The boot asset catalog, the per edition integrity gate and the resolution independent modpack override rules.

- Module: `pack`
- Header: `include/motech/catalog.h`
- Source: `src/pack/catalog.c`

## Types

- `MoTechModCap`: Names what a game lets a modpack change. Zero means the game mounts base alone.
- `MoTechAssetFormat`: Pins the exact pixel or sample layout the game decodes.
- `MoTechRuleKind`: Selects how the pixel size of an image is judged against its design size.
- `MoTechAssetRule`: Accepts a pixel size that keeps the design aspect ratio, stays between min_scale times the design size and max_dim, and for a grid divides evenly into its cells.
- `MoTechRuleVerdict`: Names why a pixel size passes or fails its rule.
- `MoTechAssetExpect`: States the canonical path, the kind, the exact format, the geometry rule and the fate of boot when the file is bad.
- `MoTechEditionCatalog`: Holds a shared table and an edition table so editions never repeat shared paths.
- `MoTechModpackDecl`: Lists the capabilities, the folders a mod may touch, the recognized editions and an optional re-extraction callback.
- `MoTechBootReason`: Classifies one issue of the recovery list.
- `MoTechBootIssue`: Names the path, the reason, the layer that holds the bad file and the exact rule.
- `MoTechBootAction`: Names the three actions of the recovery screen.
- `MoTechBootConfig`: Names the pack root, the active mods, the declaration and an optional disk seam.
- `MoTechBootGate`: Checks every expected file of the detected edition in small steps.

## Functions

- `motech_asset_rule_check`: Returns MOTECH_VERDICT_OK when the size satisfies the rule, else the first failure.
- `motech_rule_verdict_name`: Returns the short printable reason of the verdict.
- `motech_asset_rule_scale`: Writes pixels per design unit on each axis, so 9 slice insets scale by the same factors.
- `motech_asset_rule_cell`: Writes the pixel width and height of a single glyph cell of the size.
- `motech_modpack_decl_validate`: Returns MOTECH_OK for a sound declaration and MOTECH_ERR_CONTRACT for a live reload flag without a reload hook, a non canonical prefix, an invalid path or an invalid rule.
- `motech_boot_gate_create`: Validates the declaration, mounts a base view and a merged view, and queues the scan.
- `motech_boot_gate_destroy`: Frees both views and the gate.
- `motech_boot_gate_step`: Checks up to max_items files and returns how many remain.
- `motech_boot_gate_progress`: Writes how many files were checked and how many exist in total.
- `motech_boot_gate_issue_count`: Returns every issue found, including those past the stored list.
- `motech_boot_gate_issue`: Copies the issue at the index and returns true, or returns false past the list.
- `motech_boot_gate_edition`: Returns the edition id, or nullptr while no edition matched.
- `motech_boot_gate_action_enabled`: Returns true when the action is allowed now. Continue is off while a fatal issue stands and while the scan is unfinished. Exit is always on.
- `motech_boot_gate_continue`: Remounts the target with the base and every mod that has no invalid override.
- `motech_boot_gate_reextract`: Runs the declaration callback, rebuilds both views and queues the scan from the start.

---

## Related

- Module: `pack`
- Uses: [status](../../include/motech/status.md), [fs](../core/fs.md), [vfs](vfs.md)
- Used By: none
