# Fleet Rollout Budget

Plan staged upgrades from a laptop without contacting a device. Account for each
branch's offline budget **and** shared failure domains such as a switch, power
feed, or upstream circuit. A device already offline uses capacity before the
planner puts any upgrade in a wave.

## Try it

Requires a C++17 compiler and Make. Tests also use Python 3 (standard library).

```sh
make
./fleet-rollout-budget examples/retail.tsv
make test
```

In the example, North already has one device offline, so its two upgrades go
into different waves. North and South also share `fiber-a`: an open slot at
South is not enough to schedule those two site upgrades concurrently. Five
devices fit in two waves. `east-a` is blocked because both East and its radio
domain have no spare capacity. The example intentionally exits with code 1.

## Input

UTF-8 TSV with one record per line, no header or quoting. Blank lines and lines
starting with `#` are ignored. Use `-` to read TSV from stdin. Identifiers are
case-sensitive, using ASCII letters, digits, dots, dashes and underscores.

| Record | Fields after the record type |
| --- | --- |
| `parallel` | Maximum planned upgrades per wave; required once |
| `site` | Site ID, maximum simultaneous offline devices |
| `domain` | Domain ID, maximum simultaneous offline devices |
| `device` | Device ID, site ID, domain ID, state, priority |

Every device must have a unique ID and refer to declared budgets. Devices marked
`pending` are currently online and need an upgrade, `offline` are currently
unavailable and not scheduled, and `healthy` are available but need no upgrade.
List known unavailable devices even if they aren't upgrade targets. Higher
integer priorities are considered first, breaking ties by device ID.

## Output and safety

Reports are TSV with `kind`, `wave_or_scope`, `id`, and `detail`. Group and execute
nothing by output line order; the actual wave is the numeric field in each
`scheduled` row. `blocked` lists saturated scopes; `over_budget` flags a baseline
already above its limit, including scopes with no pending upgrades. Independent
scopes can still receive a plan when another scope is blocked.

- `0`: the plan fits.
- `1`: at least one pending upgrade is blocked or a baseline is over budget.
- `2`: input or usage error; no plan is emitted.

This is a deterministic first-fit planner, not a minimum-wave solver. Priority
affects insertion order, not a guarantee about wave order. Model one site and one
shared failure domain per device; nested or multiple shared domains are not
supported. A scheduled upgrade occupies one slot for its whole wave. Run waves
sequentially and replan from verified device health before advancing if anything
fails or fails to return. This tool neither checks live availability nor executes
an upgrade.

MIT
