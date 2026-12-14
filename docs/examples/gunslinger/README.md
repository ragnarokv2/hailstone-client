# Gunslinger pack example

All GLB meshes, material maps, UI icons, particle recipes, and PCM sounds are generated from original code. No
game archives, reference art, proprietary data or third-party assets are needed. The repo does not contain the
generated files. This is an SDK example, not a shipping plugin: `plugin.cpp` and `icons.lua` are intended to be
copied into the provider's separate add-on project.

## Build and install

Use Python 3.10 or later, no dependencies. From the client checkout, build into a **new** folder outside Git:

```sh
python tools/gen_gunslinger_pack.py /path/to/Hailstone/textures/gunslinger --revolver 90001 --long-barrel 90002 --bullet 90010
```

`/path/to/Hailstone` is Hailstone's data folder, not the game directory (see [folder layout](../../layout.md)).
Select `gunslinger` under Options ? Graphics ? Texture Pack, or put `display.texture_folder=gunslinger` in
the Hailstone root `hailstone.ini` and, if the character has an override, its own `hailstone.ini` under
`servers/<profile>/characters/<world>/<character>/`. Hailstone uses dotted keys, not `[display]` sections. Keep this pack off unrelated servers where IT numbers or spell IDs can collide.

```text
gunslinger/
  models/items/it90001.glb, it90002.glb, it90010.glb
  models/items/held_pitch.txt        # grip correction for the mapped pistols only
  item-materials/gs_pack_*.png       # base colors and roughness maps
  unmapped/sawed_off.glb
  m2/gs_pack_*.hfx, *.png, *.wav     # authored particles and synthesized sounds; no MPQ required
  m2/eqspell_overrides.txt, spell_visuals.txt   # when spells or ordinary shots were bound
  m2/ranged_launch.txt               # only with --ordinary-shot
  ui/icons/*.png                     # copy to <plugin>/ui/<pack>/icons/
```

The provider's model mapping is `IT90001` (Gnomish Flintlock) for the revolver and `IT90002`
(Tinkered Ricochet Pistol) for the long-barrel pistol. These are IDFile model numbers, not database item IDs:
item renumbering does not require rebuilding the pack. The sawed-off is unassigned. Bullets use ammo type 27;
the ammo slot is not drawn, but a server projectile naming `IT90010` uses the pack bullet in flight. A server
still sending a stock arrow's model will still show that arrow. Pistol type 5 is stock archery in the range slot.
The hand draws the model in its wear state: a server-supplied stock bow number will not be remapped to a pistol
for unrelated characters. The generated 90-degree hand pitch turns the pistol from the stock bow orientation;
`--held-pitch DEGREES` changes it for the mapped pistols without changing ground models or the bullet.
For another mapping, pass `--sawed-off IT_NUMBER` or `--bullet IT_NUMBER`.
No ID is embedded in the generator.

For the confirmed effects, add these options to the generator command:
`--fan-spell 60001 --dead-eye-spell 60002 --loaded-spell 60003 --ricochet-spell 60004 --ordinary-shot`.
The ordinary shot has no server spell. `--ordinary-shot` binds launch effects to the selected pistol and
ammo models; do not combine it with `--ranged-spell`. Other unspecified IDs have no binding. Use `--hand right` only if the provider uses the right hand instead of
the stock range item's left hand. If merging into an existing pack, merge spell INI blocks and check that spell
and look IDs do not collide. Do not rebuild into a pack with old bindings unless you remove or merge those old
files separately.

## Provider item IDs

Keep these database IDs in provider configuration. They are not lookup keys for pack models.

| Item | Database ID | Model |
|---|---:|---|
| Gnomish Flintlock | 9100001 | `IT90001` |
| Tinkered Ricochet Pistol | 9100002 | `IT90002` |
| Lead Shot | 9100010 | IT90010 in flight |
| Silvered Shot | 9100011 | IT90010 in flight |
| Black Powder | 9100020 | ? |
| Lead Ingot | 9100021 | ? |
| Clockwork Spring | 9100022 | ? |

## Provider registration checklist

1. Gate all additions on the verified world session. Give the compiled add-on `extend` and `login` for pre-game naming;
   the optional creation table rewrite needs `packets`, and plugin UI art needs `ui`. Build the example against
   `sdk/` alone. Replace the identity and opt-in stubs with the provider's real checks outside this repository.
2. Register class 17 as **Gunslinger**, short **GUN** (the server handoff supersedes the original **GNS** brief).
   Keep the internal Bard and class mask the server uses. Send 17 in the Hailstone roster only when the rule
   allows; do not synthesize it from an ordinary Bard row. Set extended display bits only for characters to
   which they actually apply. The example uses no custom gameplay rules.
3. Offer the authorized race/deity/city/expansion/allocation rows for Human (1), Half Elf (7), Dwarf (8) and
   Gnome (12) only. Prefer sending them from the world. If the world requires the plugin to append them instead,
   fill in `kApprovedRows` and enable the rewrite only on a verified per-session creation offer. Without those
   gates it adds nothing. Both creation packets send the selected class unchanged.
4. Configure type 5 and the two item/IDFile mappings above on the provider. Supply the starting equipment and
   appearance as authoritative server data; the example does not dress the creation preview or rewrite a Bard.
5. For display names alone, add `dbstr_extra.txt` and `spell_names.txt` under `servers/<profile>/assets/`;
   no base game files are changed. AA titles at string IDs 60001?60004 are Hot Lead, 60005 is Fan the Hammer,
   60006 is Dead Eye, and 60007 is Loaded to the Gills. Use one `<title_sid>^1^<name>^` line per ID. The exact
   spell labels are `60001^Fan the Hammer`, `60002^Dead Eye`, `60003^Loaded to the Gills` and `60004^Ricochet`,
   one per line. These are display labels only: the world still supplies gameplay definitions and must report
   any ordinary-shot presentation cue or Ricochet's second projectile separately.
6. Publish confirmed ability cues at the existing spell stages. An ordinary shot matches the local range
   item's IDFile and the actual ammo missile model at the server-confirmed launch. There is no synthetic spell or
   new server packet, and remote shots are not guessed from their worn models. Fan the Hammer's
   flash and sound repeat after 150 ms; server projectile events still control actual flight and hits. Dead Eye plays its aim glow and cock, then
   the muzzle flash and shot 160 ms later; its instant cast does not need a separate precast packet. Loaded to the Gills plays the reload click and
   has a lasting state look. Ricochet uses the server's confirmed second projectile with its actual source/target;
   the client won't invent the second leg. Require shot and impact cues at the right stages; don't bind an
   attack twice through two representations of the same shot.
7. Copy `ui/icons` to the plugin's Modern and Gamepad folders, and use `icons.lua` to render them in owned
   windows. Map pistol art by IDFile model number where available. If a surface supplies only a database item ID,
   resolve it through provider configuration; keep ammo and ability IDs in that configuration too. The stock
   `ui_icon` function is still a reader for built-in atlas cells, not a registration API. Stock hotbars and
   inventory continue using the metadata icons unless the plugin supplies a replacement surface.

## Checking the pack

Check a pistol in hand, as a ground object and in the item preview; check the rule off and on in both UI packs.
To inspect the models without a login, use `--preview-item IT90001`, `--preview-item IT90002`, or
`--preview-item IT90010` for their turnarounds and `--preview-missile IT90010` for the bullet in flight.
For an isolated spell presentation check, use the model viewer's
`--spell-id` and `--spell-stage` options (see [M2 model viewer](../../m2-models.md)). Test real server cues
before distributing the pack: see [known gaps](../../unknowns.md#extended-ranged-presentation).
