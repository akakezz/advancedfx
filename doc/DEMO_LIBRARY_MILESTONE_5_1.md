> **Historical snapshot — superseded.** These notes record the Demo Library
> Milestone 5.1 coverage state, not the current taxonomy or suggestion catalogue.
> In particular, old cache-version and numeric-weapon-label examples may no
> longer match the implementation. Use
> [DEMO_LIBRARY_SEARCH.md](DEMO_LIBRARY_SEARCH.md) for current behavior and
> [tests/fork_features/README.md](../tests/fork_features/README.md) for current
> automated coverage.

# Demo Library — Milestone 5.1 coverage notes

This update extends the event index and search experience; it is not a claim that every TF2 event or every entity behavior has been decoded.

## Event retention and categories

Recognized events are assigned to the existing categories: Deaths, Rounds, Objectives, Players, Buildings, Combat, Support, Movement, and Special. Events that are present in the demo but do not yet have a dedicated classification are retained as **Other / unclassified** instead of being discarded. Their original event name and available fields remain searchable. High-frequency events can still be suppressed by the existing indexing option.

The Other category is enabled in the default indexing profile so unknown events can be discovered, but it is unchecked in the default search filter to keep ordinary searches focused. Enable it in the category filters when investigating less familiar game events.

This is an incremental coverage pass, not an exhaustive inventory of every event in every TF2 build/mod. Event schemas vary by game version and some events are emitted only by particular weapons, game modes, or server plugins.

## Searchable moments and their evidence

| Moment | Source evidence used | Qualification |
|---|---|---|
| Projectile direct hit | `projectile_direct_hit`, `player_directhit_stun`, or a death with the rocket-direct-hit custom-kill code | This is a combat moment, not a special-kill classification |
| Airshot | A direct-hit event plus an explicitly reconstructed airborne victim state | Unknown airborne state is left untagged; the index does not guess |
| Über drop | `medic_death` with `charged=1` | Represents the full-charge Medic death/drop signal available in the event |
| Projectile deflection | `object_deflected` with a present, nonzero `weaponid` | Missing weapon data is preserved as an incomplete deflection event, not asserted as a confirmed reflect |
| Player push | `object_deflected` with `weaponid=0` | TF2 uses this case for a player push; it is not treated as a projectile reflect |
| Shield-charge impact kill | Death event with the `charge_impact` custom-kill code | This is a kill signal, not a general record of every shield bash or charge contact |

The Special kill filter therefore no longer treats a rocket direct hit as a special kill. A Demoknight charge-impact kill remains a special kill. Nonlethal shield-charge contacts are not reliably recoverable from this event subset alone.

## Additional event coverage

This pass adds native-name aliases and summaries/actor resolution for selected TF2 events, including:

- `achievement_earned` (player entity index and achievement ID; title lookup is not embedded in the event and is not fabricated)
- `demoman_det_stickies`, `player_destroyed_pipebomb`, `object_deflected`, `player_shield_blocked`
- `player_healedbymedic`, `player_healedmediccall`, `player_healonhit`, `player_calledformedic`, `player_stealsandvich`
- revive, medigun-shield, payload escort-score, and Passtime ball-request event spellings

`player_shield_blocked` is described as a Razorback backstab block. It is not used as a proxy for Demoknight shield-charge behavior.

## Autocomplete and weapon identifiers

Autocomplete suggestions are drawn from indexed demo caches: demo filenames, maps, player-name fields, event names, and weapon values. The weapon list includes textual weapon identifiers found in events and numeric identifiers formatted as `#N`. Textual identifiers are displayed with a friendlier presentation (for example, removing `tf_weapon_` and replacing underscores), while the selected underlying value remains searchable.

Common TF2 weapon classnames (such as `tf_weapon_rocketlauncher`) are mapped to familiar labels in the suggestion list. The selected underlying classname remains searchable. The index does not currently contain a complete item-definition-to-localized-weapon-name database. When a demo only exposes a numeric weapon definition, the suggestion is shown as `Weapon #N`; it is not guessed from an incomplete lookup table.

## Cache and indexing behavior

The persistent event cache format is version 7. Existing version 6 caches are treated as stale and must be re-indexed to populate the new category, moment metadata, and autocomplete catalogs. Existing indexing-option files are migrated from their older nine-category layout, with Other enabled in the indexing profile.

## References

The event names and field interpretations were checked against the TF2 event schema reference at <https://wiki.alliedmods.net/Team_Fortress_2_Events>. The shipped demo remains the source of truth for whether an event actually occurred in a particular recording.
