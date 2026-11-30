# Vesper command reference

Current AzerothCore setup — November 14, 2026.

Feature progress and remaining playtests: [Vesper Player Checklist.md](Vesper%20Player%20Checklist.md).

For ordinary Playerbots, custom alts, recruitment and addon controls, see
[Bot Guide.md](Bot%20Guide.md) (verified October 30, 2026).

## Social gestures

Select Vesper, then use an ordinary WoW emote such as `/wave`, `/hug`, `/kiss`,
`/point`, `/laugh`, `/dance` or `/slap`. His social lane receives the actor,
gesture and explicit recipient. An untargeted or uncertain gesture does not
count as a direct request for his attention. The update is installed; start
Presence's AzerothCore controller to use it. Deployment and playtest status
are recorded in the checklist.

He can choose bow, cheer, clap, dance, hug, kiss, laugh, nod, point, salute,
shrug, slap, smile, thank or wave, with an explicit recipient or no recipient.
Custom free-text emotes remain separate. He chooses whether to respond, and
combat still takes priority. His current emote cooldown is **90 seconds**;
receiving your gesture does not reset it or require a reply.

These are social gestures, not fixed commands that order a particular reply.

The social lane handles the main conversation and autonomous emotes. Qwen can also
choose ordinary brief speech during his existing gameplay decisions, including
plans, questions and difficulties; he no longer needs a special report tag.
Ordinary body lines have 20-second spacing and yield to pending human replies.
In native **Full** mode,
an active social call can also choose a normal gameplay action through the shared controller.
That turn reserves one primary action slot instead of also dispatching a Qwen action.
Social `wait` preserves the existing body intention. The standalone legacy Social-only mode
keeps its speech/emote behavior. Typed factual body reports remain available
alongside ordinary speech. Body output cannot repeat your
chat as Vesper's own speech. Direct MCP speech and emote controls remain available.

The body-reporting and source-chip update is **installed**, and Full is running again.
It permits gameplay reports without adding model calls; the November 2 controller
update also allows ordinary optional Qwen speech. Settings were preserved and MCP control
was released. Live Qwen speech and the Luna/Qwen chips are confirmed; MCP labels,
hover details and typed completion/blocker reports still need playtests.
See [Vesper Voice.md](Vesper%20Voice.md). VesperVoice 0.1.2 also hides the entire
`[Party Leader]` display prefix while preserving the author, party routing and Qwen/Luna/MCP
source chips. Use `/reload` after the installed addon update; 28 isolated Lua checks passed.

Learned-ability reports are also installed, without a world restart. After a
verified training receipt, Qwen may choose a short ordinary-chat report with an
observed ability name or complete clickable spell link. There is no fixed chat
command or automatic announcement; normal quiet-state checks, cooldowns and human
reply priority remain. Both model lanes can see up to four recent receipts/eight
abilities for 30 minutes in memory. This begins with receipts observed by the
running controller and does not backfill earlier training or expose a full
spellbook. Unknown names stay unknown; MCP permissions are unchanged.

Earlier receipts verified Hammer of Justice (853), Purify (1152) and Parry (3127).
The new report/link and shared Social history still need an in-game playtest.
See the learned-abilities section in [Vesper Voice.md](Vesper%20Voice.md) for the
exact identity rules and limits.

## Set homepoint through an innkeeper - November 14

You can ask in party chat, for example: `Vesper, make this inn your home with Kalarin, then tell me
where it is set.` He must use the current ordinary innkeeper menu and its advertised noncoded
`Make this inn your home` option. Opening a menu is only a menu handoff, not a changed homepoint.

The existing `gossip_select(target_guid, menu_id, option_id)` now completes that selected innkeeper
choice through the normal server confirmation and activation handlers. It requires the exact typed
confirmation for that player/session/NPC/original request, fresh normal eligibility and a one-time
activation reservation. Only the typed bindpoint update plus the matching actual current home bind
can confirm completion. Unexpected post-selection results, including handler exceptions, remain
unknown under the original request UUID; they are not automatically replayed with another ID.
Other gossip options retain their existing behavior. No connector refresh or new action name is needed.

Social reply settling also now survives confirmed local wait/adventure intentions that dispatch no
native action. Real/uncertain actions and fresh danger checks still invalidate delivery as before.
Validated accepted original receipts report submission without claiming completion. A fresh exact
ordinary NPC menu can resolve an originally accepted interaction handoff, just as questgiver UI did.
This preserves action uncertainty while allowing fresh party questions to receive an answer.

The user confirmed replies resumed. The core update was applied after a clean backed-up shutdown;
settings, model choices and independent launchers were preserved.

Live inn binding is confirmed: the native receipt and current snapshot agree on **Tranquillien**.

## Homepoint / hearthstone bind location - November 14

Vesper can now read `home_bind` in Body, Social and MCP observations. It reports the player's actual
current saved home bind: area/map IDs, DBC enUS area/map names and XYZ coordinates. The area label
is not a guessed inn or innkeeper. It is independent of his current location and hearthstone possession.
Missing or invalid native data is explicitly unavailable; models do not infer it from old plans,
quest text, the visible area or inventory. Changing the bind uses the ordinary innkeeper flow above.
The standard Hearthstone can be used through the exact owned-item action described below.

MCP paths: `wow_observe.observation.home_bind` and `wow_status.live.observation.home_bind`.
The existing connector passes the new fact through without a refresh. Both current model lanes
retain it within the existing Body context budget, including combat/recovery views.

Installed after a clean save/shutdown, hash-verified offline database backup and incremental core
build. Live MCP and both installed model projections agreed: **Sunstrider Isle**, area 3431 on
native map 530. This is the verified location at installation; a later ordinary home-bind change
will update the current snapshot. Server settings and model choices were preserved, and the
services remain independent of ChatGPT.

## Full bags and nearby corpse loot - November 14

The local adventure routine now still permits a bounded normal loot attempt on a safe nearby
corpse when it observes zero general free bag slots. Existing item stacks and copper can still fit;
zero empty slots does not prove every pickup is impossible. Normal server inventory validation
remains authoritative. New items requiring an empty slot can still be left behind, and actual
`partial`, `skipped_slots`, stored item counts and copper are exposed when the receipt reports them.
This does not destroy, discard or sell anything automatically.

The usual eight-yard scope, stationary nearby party lead, sight, observed danger, Moon/tame
protection, per-corpse cooldown and original uncertain-request fences remain. Full-capacity chests
remain excluded from this automatic routine. Unknown/invalid capacity does not authorize a pickup.
In a quiet adventure, the compact Body view prioritizes one offered loot card ahead of lower-priority
housekeeping, within its existing 12,288-byte bound. Required safety and current protocol facts keep
priority; unavailable or omitted contents remain unknown.

Installed with a reversible Presence-controller update; no world/gateway/model-server restart.
Offline checks cover full bags, stacking/copper/partial outcomes, cooldowns, uncertain delivery and
context pressure. The live full-bag test passed: two local adventure loot receipts stored one
Crystallized Mana Essence each, advancing his stack from 4 to 6 of 8 while all 36 slots stayed occupied.
The user confirmed pickup; no operator gameplay/model actions were used. New equipment,
extra inventory slots and trips to a vendor are separate normal gameplay choices. The current Social
model can help with selling gray junk when asked, through ordinary vendor actions.

## Controller cleanup: adventure alongside Aurenne

**Installed November 14, 2026.** The Full controller was restored with saved settings preserved; no world-server restart was needed.

The Full controller gives the body model a small current task view and an internal
`adventure(target_guid, follow_distance)` action. This is a deliberate model choice, not a WoW
slash command. Ordinary party chat such as the following can request that intention:

```text
/p Vesper, adventure with me. Help with our fights and collect what you need nearby.
```

He chooses whether to commit. While that intention is active, the existing single executor can:

- Keep following the currently observed lead using the saved one-yard spacing and native formation preference.
- Assist a fresh, deliberate party engagement through normal attack and melee continuation.
  Incoming damage, a combat flag or target inspection alone does not establish an engagement.
- Collect nearby loot while the group is paused and his bags have room. Automatic pickup candidates
  stay within eight yards; chests must be relevant to a held quest. Current threat, visibility and
  separation checks can defer the pickup to the model.
- Continue unambiguous dialog phases for a held quest whose turn-in the model already chose.
  New quest acceptance and item-reward selection remain model choices. A no-choice reward page
  can advance through its normal handler; attempts still need a real receipt.

The body model reviews meaningful changes and periodic goal reviews instead of choosing every
follow, attack or pickup step separately. New lead speech and directed emotes request a review.
At review, `adventure` reaffirms the goal and `wait` keeps it. Plain `follow` means follow-only tracking,
replacing standing assistance and loot collection. `stop` and `move_to` also replace adventure.
Trades, party invitations, recovery, flight and loot-roll decisions retain their existing attention
and receipt handling. Death, loss of ownership, Pause and MCP takeover cancel the local goal.

The goal is held in the running controller's memory. A controller restart requires a fresh model
choice. Uncertain actions retain their original-request handling; the skill does not blindly repeat
them under a new request ID. Normal action permissions, execution policies, dry-run settings,
server checks and the existing Moon/tame guard remain in force.

A fresh body-only check also catches a redundant known upkeep recast, such as Might that still has
ample time remaining, and returns that evidence to the next body decision. It does not add a global
cast ban or change direct Social/MCP choices. The Social lane and direct MCP retain their existing
context and control paths; the small task view applies to the autonomous Full body profile.

The initial frozen source passed **3,399 offline checks**. A separate language-only replay selected the
expected choices in **7/7 cases**, with median **1,889 input tokens** and **2.204 seconds** per response.
Those frozen scenes executed no game actions. The earlier live cohort had medians of 23,212.5 input
tokens and 9.31 seconds, with different scenes/history; this is not a matched benchmark.

The first two observed post-install idle calls reported **2,845 / 2,949 input tokens** and
**2.219 / 2.390 seconds**. The first live continuation check on November 14 recorded a model-chosen
adventure, an accepted local attack dispatch, completed corpse loot for **4 copper and no items**, then
local following. That proves the assist dispatch and coin-loot path; it does not verify a hit or quest-item
pickup. At the next 30-second review Qwen chose ordinary follow and ended the adventure. Continuous
adventure, item pickup and quest-flow playtests remain **pending**.
Installation receipt: `body-install-result.json`, plan
`ee3be52a939ebb36dc6f0601d6d159e050f367ac43291e693b3bfa293ca9a429`.
A follow-up clarification is also **installed November 14**, after **3,407 offline checks**. It explains
reaffirm/wait/follow effects in the body instructions and current action cards; it does not reinterpret
Qwen's choices or silently turn follow into adventure. At 06:26:08 UTC Qwen chose adventure, then
reaffirmed it at the three scheduled quiet reviews at 06:26:43, 06:27:17 and 06:27:51. The observed goal
remained active and locally continuing; longer combat, quest-item and quest-flow tests remain pending.
The latest observed request reported **3,225 input tokens / 2.562 seconds**. Follow-up installation plan:
`ed28b6bcd3227d448d15c5c2ab30dccbbb90c46ccb5fac4336cde7a541572fa8`.
Saved settings, server processes and model servers were preserved, and Full resumed.
Private local checkpoints: Presence `12fd618aa882e04545c48175a6a065996e7c4625` and MCP Gateway
`7786a3bf97f99c951da6b6916e09947521b92b0f`; neither was pushed.
The actual installed source is recorded separately from the frozen replay and live playtest results.

### Paladin baseline — installed November 14

**Installed after 3,592 offline checks.** Fresh server snapshots showed Devotion Aura (10290)
and Seal of Righteousness (21084) active before and after the clean restart. Live Judgement timing
and longer combat playtests remain pending. This extends a
model-chosen adventure intention; it is not a new slash command or a second body controller.

While that intention is active, the local controller can maintain learned Devotion Aura and
Seal of Righteousness during quiet downtime, then use Judgement of Light against Vesper's
already-chosen current enemy. It uses the highest verified learned Devotion rank; it does not
replace a different active aura or seal. Ordinary Blessing of Might decisions remain with the model.

Each proposal uses fresh owned-character facts, observed effects, current cooldown/GCD and
available spell checks. An accepted cast is not proof that its effect applied. Unknown cast
delivery retains the original request; it is not blindly retried with a new ID. Normal permissions,
server casting checks and Moon/tame protection remain active. This baseline adds no automatic
healing, stuns, area attacks or new pulls. The model can change its plan at review or withdraw
the delegation with follow, stop or movement.

The compact body view keeps representative missing self-aura and seal choices visible ahead
of repeated recipient-blessing rows. Unknown aura coverage remains unknown. Important pending
attention can interrupt local continuation even when another event is selected first; sustained
melee also retains its scheduled model review. Routine GCD/cooldown timing stays local.

The level-13 audit found learned Devotion Aura rank 2 (10290), Seal of Righteousness (21084)
and Judgement of Light (20271). Two eligible but missing lessons were Blessing of Might rank 2
(19834) and Judgement of Wisdom (53408), both requiring level 12 with a base price of 10 silver
each. A fresh trainer offer determines the actual price and purchase eligibility; this audit did
not train them. Judgement of Wisdom is not added to the automatic baseline.

At the later level-14 audit, three more eligible lessons were missing: Holy Light rank 3 (647,
20 silver), Blessing of Wisdom rank 1 (19742, 20 silver) and Righteous Defense (31789, 40 silver).
Together with the two level-12 lessons, the five total 1 gold at base prices; his saved funds were
64 silver 5 copper. Actual trainer prices and current funds still need a fresh offer. No lesson
was purchased by this audit; Righteous Defense is a taunt and is not part of the DD baseline.


## Direct autorun and stop

As party leader, stand near Vesper and face the direction you want him to run. These exact commands
run in the native bridge, so they do not wait for Qwen or the Social model:

```text
/p Vesper autorun
/p Vesper autorun 60
/p Vesper stop
```

The default is 30 seconds; an explicit duration may be 0.1 through 120 seconds. The party command
captures **your character's facing** once, rather than tracking your later position or the follow offset.
It keeps forward input held when a door or wall blocks him and retries locally until it clears or the
interval ends. Normal collision and nearby floor support still apply. It is grounded movement on foot,
with no jump, swim, flight or teleport shortcut.

Starting and stopping supersede old follow/point/adventure movement. Afterward, ask him to follow or
adventure with you again if needed. Chat, emotes, item inspection and loot-roll votes can continue
while autorun owns steering; other gameplay actions first need `stop`.

Pausing Qwen, ending a model turn or handing MCP control back does not itself stop this native input.
Use the stop command or let its duration expire. A server restart stops it. An expired/completed input
interval is not proof that he crossed a door or boarded a carrier; current position and transport
membership are the authoritative facts.

MCP/Body/Social use `autorun(duration_sec?, heading_radians?)`, with the same duration bounds.
Omitting API heading uses Vesper's current facing; an explicit heading is a world angle in radians
from 0 inclusive to 2π exclusive. The native `autorun` snapshot reports running/blocked state, remaining
seconds, original request and manual movement revision. Resolve uncertain requests with the original
operation ID; do not send a replacement merely because the response was delayed.

## Follow formation: beside or directly behind

Use these exact party commands while you are Vesper's party leader:

```text
/p Vesper formation behind
/p Vesper formation beside
/p Vesper formation status
```

`behind` sets a fixed 180-degree offset from your facing; `beside` restores the original
90-degree offset. Your follow distance stays unchanged (currently one yard). The native
server saves the formation against Vesper's character GUID, so later Qwen, Social or MCP
follow actions use it too. Without a saved setting, the original beside formation remains.
The default state file is `server/presence-bridge-follow-formations.json`; retain it with server backups.
Aurenne reports that he catches up when she stops, but leaves a larger gap while running;
close running spacing and narrow-passage reliability remain playtests.

Changing formation adjusts an existing safe Follow toward the same player at the same
range. It does not start a follow, interrupt another activity or retarget him to the sender.
Busy work and map-transfer recovery defer the change. The status reply and
`self.follow_formation` distinguish the saved preference from the actual Follow angle;
a saved preference alone does not prove his position.

This is a facing-relative offset, not breadcrumb trailing. Sharp turns may still make
him swing around. For narrow doorways or gangplanks, choose behind, line up with the
opening and walk straight through. Ordinary requests such as “follow me” still go through
his planner; the three exact formation commands change only this native preference.

## Party contact and following

In native Full mode, an already eligible social call may choose an observed object interaction,
movement, combat, quest or upkeep action. It uses the same controller, execution policies, normal
game validation and Moon guard as the body. The controller checks current relevant facts after
generation before dispatching; a new instruction, takeover, pause or material danger can invalidate
the proposal. Accepted continuing work remains visible to the body between meaningful events.

`native_shared_control` in `wow_status` exposes the source lane/model, request and validation sequences,
actual outcomes and small before/after actor samples. These samples report observed changes without
claiming their cause. A chosen action, an accepted interaction and delivered speech are distinct from
verified gameplay effects. A translocation orb uses normal `interact` on its currently observed GUID;
following someone's upstairs coordinates does not itself use the orb.

Repeated verified failures can supply a bounded `needs_reasoning_help` cue to the next ordinary social
call. It includes exact action identities, native request IDs and error facts. The cue adds no API
heartbeat and does not force a response or retry; uncertain operations retain their original-request fence.

An accepted `follow` tracks the current player. Choosing `move_to` at that
player's snapshot coordinates replaces tracking with a fixed destination.
`wait` preserves ordinary movement already in progress. Fresh positions and
movement facts establish what is happening; an older accepted request alone
does not establish current following.

After observed contact while following, sustained loss of an online party lead
can request one brief, model-written party alert. The normal threshold is three
seconds with newer observed state; repeated verified follow failures can also
attract attention. This incident's output requires a factual opening from a small
set, such as "I've lost sight of you" or "I'm separated from you"; the model writes
the continuation. The source chip remains metadata. This alert can accompany
movement or combat and yields
to a pending human reply. Confirmed delivery suppresses repetition until reunion
or a new observed episode. Failed delivery remains eligible; an uncertain send
is resolved through its original request rather than blindly repeated.

A validated separation alert uses its confirmed-once episode fence to bypass
the routine chat cooldown. Execution policy and human-reply priority still
apply; ordinary speech keeps its existing cooldown.

Normal cached bridge polls preserve contact/report state while waiting for fresh
evidence. Startup roster entries alone do not establish that contact was lost.
The newest recorded human message is highlighted with authorship and age/source
facts; earlier conversation and model notes remain history. These facts support
the model's choices without turning natural language into automatic commands.

This verifies the incident-report output contract, rather than learned situational
judgment. The new party-alert behavior and recovery choices still need an in-game playtest.

The nine-file controller update is installed without a world restart. Settings
were preserved and Full resumed. The full offline suite passed 2,633 checks before
the final factual-opening/parse guard; 13 targeted checks passed after those changes.

## Quest-object pickup

The native body view now lists current corpse/chest loot candidates with their
exact GUID and matching `loot` action. Candidate corpses retain full alive/lootable
facts. This helps the model choose an available pickup; it does not promise a
quest drop or execute loot automatically. Pending openings are excluded from
repeat candidates. Normal bag, ownership, range and opening rules still apply.

Each displayed pickup now includes bounded current surroundings: living hostile,
other attackable and unknown-relation creatures, their levels and straight-line
distances from the source and its advertised approach. These facts are derived
from fresh raw observations before the body display's unit cap. Coverage identifies
omitted or unlocated units. The 15-yard count radius describes proximity; aggro
range, path safety and unseen threats remain unknown.

Source coordinates are labeled as the source's location. The advertised
`next_step.action` supplies an approach choice when available. Current lead
visibility/motion and distance comparisons expose whether that detour moves
farther from a visible lead; missing lead coordinates stay unknown. The model
still chooses whether and when to pick up the item. Actions and Moon protection
retain their existing rules. Dangerous-box avoidance remains a live playtest.

Vesper can choose `loot` for an eligible quest book or ordinary chest. A chosen
pickup stops movement for its normal opening cast, then collects permitted loot
and checks actual item gains. The same request remains pending until it completes
or fails; routine observation does not recast it. Movement, combat or another
chosen action can interrupt it.

Fresh inventory and quest counts show what he actually collected. His journal,
orb and scroll pickups were verified at 1/1 each; Solanian's Belongings is ready
to turn in. Generic object line of sight is diagnostic for chest pickup; the
normal Opening handler decides access. `loot` performs Opening internally,
including when an informative `opening_spell_id` is present in the observation.
Generic carried quest-item activation remains on the development checklist;
quest-starting carried items are supported as described below.

On November 1, direct MCP control opened an Unstable Mana Crystal Crate
(object 180600) through normal Opening (3365). The original request completed
with one Unstable Mana Crystal (20743), no skipped slots and no pending opening.
Fresh inventory rose 0 → 1 and quest 8463 advanced 0/6 → 1/6. This verifies the
pickup mechanic.

After hand-back, Vesper chose two further `loot` actions at 15:34:19 and
15:34:57 UTC. Their original requests each completed with one crystal (20743),
no skipped slots and `partial: false`; the captured follow-up views showed
quest progress 2/6 and then 3/6. These demonstrate autonomous pickup choices.
Later live observation and user confirmation showed the crystal objective at
6/6: one direct MCP pickup and the remaining five during autonomous play. The
two receipts above establish individual results; the later count establishes
objective completion, not a turn-in or reward. Arcane Cores were 1/6 and the
Head of Thaelis was 0/1 at that check. Sustained reliability remains playtest work.

The missing Head was not a demonstrated failed loot operation. At 15:38:59 UTC,
Thaelis the Hungerer was dead, lootable and about 0.24 yards away, but the four
pickup choices shown to the body model were crates 5–48 yards away. Chest-first
ordering had omitted the nearby corpse. The retained ledger contained no loot
attempt on that Thaelis corpse. Its actual contents were never established.
The installed candidate correction now keeps ready corpse pickups ahead of
distant crates and mixes source kinds within the bounded list without
displacing ready pickups. At 16:07:36 UTC after that deployment, Qwen chose
`loot` on a new Thaelis corpse. Its original completed receipt stored one Head
of Thaelis (21781), with no skipped slots and `partial: false`. Fresh state
confirmed inventory count 1 and quest 8468 at 1/1 while Vesper was alive; the
user also confirmed the pickup. This demonstrates autonomous named-corpse
pickup, not the contents of the earlier unlooted corpse or sustained reliability.
It occurred before the follow-up approach freshness correction described below.

Navigation also remains a known problem. At 15:40:19 UTC, Qwen chose the exact
Bonfire center to "rest and recover gear durability" despite full health. A
later live check found him alive at that center with 135 health. Resting at a
fire does not repair gear; durability repair requires an actual repair service
and its normal receipt. The observation supplied no rest or repair service for
that object. The installed body guide now explains this when visible fires or
spell-focus objects are present: a name, selectable flag or object-center
coordinate establishes no repair service or useful waypoint. It does not ban
movement or label every spell-focus object hazardous.

Generated approach choices for loot, questgivers, services and a blocked lead
now use points two yards to the actor's side of the observed target in the horizontal
plane. They retain the observed target height and keep the source's actual
coordinates separate. These are choices for normal pathfinding, not proven
safe or reachable locations; fresh action-specific range and visibility checks decide
whether the intended interaction can proceed. Ordinary game-object use follows the
native object-use handler and does not require line of sight to the object centre;
NPC, chest-loot and combat actions retain their own checks. An explicitly blocked follow
reports the line-of-sight problem and can offer this approach choice instead
of advertising another unchanged follow attempt.

The seven-file controller update is installed and passed 2,182 offline checks.
Head inventory and objective completion are now verified. The two-file follow-up
passing fresh observations into approach generation is also installed, with
2,190 offline checks passed. The actual Qwen 4B request at 16:12:26 UTC contained
two loot approach choices, each two horizontal yards to the actor's side of its
source with the observed source height preserved and no target-center destination.
This verifies model-visible choices, not executed movement or route safety.
Continued Bonfire avoidance and reliable follow recovery remain playtests.
Native hazard-script metadata and safe interaction zones are still unavailable.

## Vesper's quest-loot hints

The separate **VesperLoot** addon adds read-only corpse tooltip hints and a small
non-clickable panel. The server update and client package are installed, and the
server build and restart are complete. The font-wrapping compatibility correction
is installed; all 46 offline Lua 5.1 checks pass, including the absent optional API.
After a full client restart on November 1, the addon appeared in the AddOns list.
With Vesper in the party, the user confirmed a fresh Arcane Patroller's tooltip
and panel showed loot information. This verifies basic live display and replies;
detailed row states, group changes and range/expiry edges still need playtests.

After the addon folder is installed, **fully exit and restart WoW**, then enable
**Vesper Loot Hints** in the character-selection AddOns list. A newly added folder
needs the client's addon-list scan; `/reload` alone is not sufficient to discover it.
The client package is `Interface/AddOns/VesperLoot/`; it is separate from MaNGOSBot.

Be Vesper's current party leader, with Vesper online in the same party. Hover or
target a visible creature corpse. The panel labels the **inspected corpse** and
appears beside an open LootFrame, or independently if your own loot window is
empty. Its rows are hints, not extra native loot slots or pickup buttons.
Aurenne's quest quota and normal pickup eligibility remain unchanged.

| Hint | Meaning |
| --- | --- |
| `available for Vesper` | Remaining eligible loot matches his current need; normal bag/range rules apply. |
| `not currently needed` | His held objectives do not need it; this does not establish a pickup. |
| `already collected from this corpse` | The server recorded Vesper's actual pickup from this corpse. |
| `not available for Vesper` | The current per-player loot facts do not permit that item for him. |
| `unknown` / `not checked` | Facts are missing, pending, incomplete or expired; absence is not established. |

Item names use the client's item cache; an uncached item displays its item ID.
Progress belongs to Vesper. A partial reply leaves other items unknown. Replies
must match the sender, nonce and exact corpse GUID before any rows appear. Hints
expire after five seconds and refresh only while the corpse is still inspected;
offline Vesper shows unknown without sending whispers. No model call is made.

The bridge reads actual generated loot and per-player state, not potential drops
from a template. If generation or personal loot state cannot be confirmed, the
answer remains unknown. Confirming each row state and its change after a completed
Vesper pickup remains part of the pending live validation.

## Custom in-game commands

Type these in WoW chat. These commands work while Vesper's model controller is paused and
do not call a model. Vesper must be online and in your party.

| Command | What it does | Who can use it |
| --- | --- | --- |
| `/p Vesper bags [page]` | Lists actual carried item stacks, counts and bag slots. | The current party leader. |
| `/p Vesper bags quest [page]` | Lists carried quest/source/required items, including completed objectives. | The current party leader. |
| `/p Vesper drop quest <quest link or numeric ID>` | Abandons one active quest and reports the result in party chat. | The current party leader. |
| `/p Vesper clear protection` | Releases Vesper's persistent Moon protection. | Aurenne, as the original person who marked the creature, while in his party. |

### Carried-item report — installed November 14

**Installed after 235 isolated parser/formatter/authority checks and a clean server restart.**
Aurenne confirmed on November 14 that `/p Vesper bags quest` displays the item list in chat.
Pagination, item-link behavior and detailed counts/locations still need live checks.

```text
/p Vesper bags
/p Vesper bags 2
/p Vesper bags quest
/p Vesper bags quest 2
```

The current party leader can request a deterministic server report, without a model call or
gameplay takeover. Replies start with `[Vesper bags]`. Use `bags` for all carried stacks or
`bags quest` for quest-class items, quest starters and source/required items from held quests.
Completed requirements remain included: an 8/8 stack is still visible, rather than disappearing
because the objective is complete. The filter does not mean every listed item is still needed.

Each page lists four stacks, with actual counts, item IDs and bag/slot locations. Split stacks
appear separately. `B0` is the backpack; `B1`–`B4` are equipped bags; slots start at 1.
The header reports occupied/free slots and distinguishes general free space from specialty
bag space. Equipped gear, equipped bag objects, bank and keyring are excluded. The report
does not move, equip, sell, destroy or trade an item.

Use the advertised next-page command and allow two seconds between requests. Queued requests
expire after 30 seconds and are rechecked against the current leader, party and owned character.
Very long, unsafe or unresolved item names use bounded plain text with the exact item ID/count
instead of a misleading hyperlink. These are native read-only commands; the model controller
need not be running for an online, owned Vesper to answer.

### Drop a quest

```text
/p Vesper drop quest <quest link or numeric ID>
```

Replace the placeholder with the full clickable quest link or its numeric ID;
do not type the angle brackets. Shift-click the quest in your quest log to insert
its link into chat. A plain quest title or partial name does not work. This drops
one quest at a time, using the normal quest-abandon rules and item cleanup.
Vesper confirms which quest was dropped, or tells you why it failed.

To share it again, select it in your quest log and click **Share Quest**. Shared
quests are accepted locally when Vesper is eligible, including while the model
controller is paused.

### Protect a creature with Moon

Mark the creature **Moon** using the normal target-marker menu while grouped
with Vesper. Apply it before fighting or starting a tame.

- Vesper and units he controls leave it alone, including in self-defense.
- He attempts normal movement away if it attacks him; a failed escape does not
  authorize retaliation.
- Human party healing and beneficial assistance are withheld while protection
  is active. His reflection mechanics are disabled too.
- Positive area-aura sources owned by Vesper are also cancelled during Moon,
  uncertain protection or an active/recent tame, so a self aura cannot keep
  assisting through propagation. Other casters' aura sources are not changed.
- The stored creature identity survives death, lost visibility, disconnects and
  party changes. Low health and failed tame attempts do not release it.
- Other players, their pets and other bots retain their normal behavior.

To release it, explicitly remove/change Moon while Vesper is online, or send:

```text
/p Vesper clear protection
```

The command releases the stored instruction even if the icon remains visible.
Remove and reapply Moon to protect it again. Marker changes made while Vesper
is offline cannot clear his stored instruction; use the command after reconnecting
or explicitly reapply/change the marker while he is online.

Some control effects and missiles already selected or launched before marking
cannot be recalled. Mark first.

### Moon instructions and attempted violations

The body planner receives the full standing Moon instruction whenever protection
is active or its stored state is unavailable. Attack and cast remain choices;
the hard guard still enforces protection.

The detailed Moon script is conditional, rather than an always-present body
instruction. An active/recent tame without Moon gets its own short hands-off
instruction. Ordinary play carries protection status without the full script.

Direct proposals against the protected creature and action-linked guard
interventions are saved with the original request context, proposed/submitted
actions and result. This includes a proposal changed to a wait before submission,
and an accepted cast whose protected effects the server filtered out. Automatic
or delayed effects without a reliable decision link are reported separately;
they do not prove the planner chose to violate Moon.

Read the latest saved incident through the MCP call below. Older retained records
are individual JSON files in:

```text
C:\Files\Programs\Codex\Presence\working\backend\data\runtime-game-player-moon-violations\
```

The archive keeps the newest 100 records. Later model requests and controller
restarts do not overwrite a retained incident's context. Stable persona,
credentials, image bytes and hidden reasoning remain omitted, as in the existing
model-context inspection. Capture or storage failures are reported explicitly.

## Personal banking — installed, November 27

At a normal banker, Vesper can open his personal bank, inspect current contents and free space,
and deliberately deposit or withdraw whole item stacks. Bank contents stay separate from his carried
inventory. He must withdraw an item and refresh his inventory before using, equipping, selling or trading it.

Example ordinary requests near the banker:

- `/p Vesper, open your bank and tell me what is in it and how much room you have.`
- `/p Vesper, deposit the whole stack of Linen Cloth in your bank.`
- `/p Vesper, withdraw the Linen Cloth from your bank.`

These are model requests, not fixed chat commands. Body, active Social and direct MCP use the same
normal banking mechanics. The exact native/MCP actions are `bank_list(target_guid)`,
`bank_deposit(target_guid,item_guid,count?)` and `bank_withdraw(target_guid,item_guid,count?)`.
Omit `count` for the whole observed stack; a supplied count must equal the whole current stack.
Partial-stack requests fail explicitly. A stack may merge into another GUID; use the fresh receipt
and inventory before choosing another action. An accepted request is not a completed transfer.
An uncertain transfer must be resolved by its original request ID, never repeated as a fresh transfer.

Banking requires a nearby accessible banker, an alive character out of combat, and ordinary item and
storage eligibility. Closed/out-of-range banks do not expose stale contents. This version does not buy
bank bag slots or provide money storage, mail, guild banks or automatic deposit policy. The MCP schema
update requires refreshing Local Context Gateway in ChatGPT's app settings.

## Ordinary chat and requests

| Type in WoW | Meaning |
| --- | --- |
| `/invite Vesper` | Sends a normal party invitation. His planner chooses whether to accept. |
| `/p Hello, Vesper!` | Sends party chat he can receive. |
| `/p Vesper, follow me.` | Asks his planner to follow you using the saved spacing and formation. |
| `/p Vesper, wait here a moment.` | Asks his planner to stay put. |
| `/p Vesper, turn in Thirst Unending with Arcanist Helion.` | Asks him to approach the observed questgiver and advance the quest's normal dialog and reward steps. |
| `/p Vesper, check whether anything in your bags starts a quest.` | Asks him to inspect carried quest starters and decide whether their offers fit the adventure. |
| `/p Vesper, check the trainer and see what you can afford.` | Asks him to inspect a nearby trainer's offers and choose training. |
| `/p Vesper, compare that new sword with your current weapon.` | Asks him to inspect carried gear and decide what to equip. |
| `/p Vesper, check your carried gear and equip useful upgrades and bags.` | Asks him to review available equipment during safe downtime. |
| `/p Vesper, sell the junk you don't need and repair your gear.` | Asks him to inspect a nearby vendor and choose sales or repairs. |
| `/p Vesper, sell your greys.` | Asks him to use one bulk grey-item sale at a nearby vendor. |

These sentences are examples of ordinary requests, not additional
fixed commands. Party invitation decisions and ordinary requests need his model
controller running and unpaused. Use
**Pause** in Presence when you need to suspend model decisions reliably. Local
movement, melee and protection behavior can continue between decisions.

Vesper normally speaks in party chat while grouped and `/say` while solo.
WoW's `/follow Vesper` makes **your character** follow him.

## Approaching people, objects and fires

Use an entity's native `approach_action` when moving to talk, loot or use a service. Its `position`
is still the factual center of that person/object, not a standing destination. The action uses the
existing `move_to(x,y,z,map_id?,target_guid?)` shape: the exact `target_guid` binds the approach, while
native collision/model geometry resolves the actual endpoint with a half-yard body clearance.
`approach_geometry` describes those facts. A candidate marked `path_verified:false` still needs the
normal native path check when dispatched; it is not a guarantee of a clear route.

Native approach paths check visible, known damaging `go_flames`/`go_heat` objects using their actual
scaled and rotated model bounds. Escape from an initial overlap remains possible. This is not a
blanket claim that every trap or spell-focus object hurts: Basic Campfire's Cozy Fire is beneficial.
Legitimate unbound waypoints remain available. A unique exact friendly-NPC/interactable-object center
can be recognized as an old-style approach and resolved with the same clearance.

The receipt keeps `requested_destination` separate from the authoritative resolved `destination`.
Accepted is pending. Arrival requires the native point movement to finish and stop; talking to an NPC
must not let an old point movement coast into its center afterward. Body and Social progress tracking
use the actual accepted endpoint. Combat chase, Moon escape and the close follow using his saved formation are
separate mechanics and retain their existing behavior.

## Visible crafting, eating and drinking

Cooking uses the real two-second spell-cast handwork. Narrating cooking, having a fire nearby, or a
rejected action does not trigger pretend crafting. The existing recognized old full-control preset
now includes `craft_recipe` and `open_item` in both Body and Social; deliberately restricted profiles
stay restricted. Use the real item/quest counters to check progress.

Ordinary food/drink retains its real seated regeneration aura and normal visual loop. An immediate
matching food/drink visual is sent only after a newly applied, verified food/drink aura; potions and
failed uses are not mislabeled as meals. A verified feast helping also gives the player a one-shot
eating gesture, because the stock chair spell has no player visual. These gestures do not create a
persistent dance/work/eating state or change the underlying cast, aura, cooldown or quest mechanics.

November 24 live checks: Aurenne confirmed visible Cooking handwork and the one-shot eating gesture
after a verified turkey-chair helping; normal vehicle exit was also confirmed. Ordinary food/drink
visuals still need their own real-use playtest. NPC approaches passed both old unbound-center and
explicit target-bound requests with stopped clearance. One target-bound cooking-fire approach then
passed after the exact spell-focus range correction: native arrival and stopped clearance were
confirmed, Vesper was outside known heat, and the normal cooking focus was ready. A following real
bread craft consumed flour/spices and raised Cooking from 15 to 16/75. This verifies that observed
fire approach, not every fire or hazard in the world.

## Pilgrim's Bounty feast chairs (direct MCP)

Feast tables use the normal vehicle interface. Generic NPC `interact` does not board a chair.
Direct MCP now exposes three normal actions, restricted to the reviewed Pilgrim's Bounty chairs:

- `{"type":"vehicle_board","target_guid":"<observed chair GUID>"}` uses normal SpellClick boarding.
  Use an available nearby chair; an occupied chair is not an invitation to eject its passenger.
- `{"type":"vehicle_action","vehicle_guid":"<current chair GUID>","action_slot":2}` presses one
  advertised food button on Vesper's actual current chair. Copy the current native bar/next action;
  slots are the human action-bar numbers 2 through 6. Slot 1 (passing food), caller-selected spells,
  quantities, recipients, coordinates and other vehicle types are outside this increment.
- `{"type":"vehicle_exit","vehicle_guid":"<current chair GUID>"}` requests normal exit from that
  exact current chair. Exit before boarding the next chair, and before handing the body back to Qwen.

Read the native `feast` facts, scope `pilgrims_feast_v1`: nearby chairs and availability, actual
passenger/chair/control state, the current food bar and cooldowns, player helping stacks and durations,
Spirit of Sharing and actual quest counters. Body and Social do not autonomously operate these new
vehicle controls in this increment; they are available for Vesper's direct MCP visits.

Accepted is pending. Inspect the original operation's receipt and fresh native facts. `boarded` and
`exited` require the observed seat/control transition. A spell being emitted does not establish a
helping: use an observed food-progress change or the actual final Spirit/quest transition. Resolve
unknown actions under the same original request ID; never blindly repeat an uncertain bite or boarding.

Live verification confirmed normal boarding, one turkey helping with an actual server stack
increase, normal spell/shared cooldowns, and normal exit. The complete five-food circuit remains
a separate Vesper MCP playtest. Cooldown milliseconds are measured at the receipt timestamp;
time spent waiting for a tool reply counts toward them. After a terminal successful bite and
the cooldown elapses, the same still-owned food button can be pressed with a new operation ID.
Refresh the snapshot when the chair/control state changes or a result is uncertain.

Eat five helpings of each food through the normal buttons. Each chair starts with its own food, so
exit and board the other food chairs as needed. Respect the reported normal cooldowns; repeated tool
calls are not servings. Helping auras last five minutes. Once all five reach five, the normal script
removes the helping auras and grants Spirit of Sharing. Missing helping auras after that transition
do not mean he must start again: inspect Spirit and the quest's real objective. This completes the
feast objective; turning in the quest is still its own normal NPC action.

## Cooking and personal crafting

### Recipe colors and skill thresholds

Known Cooking recipe cards expose native `difficulty` facts with scope `cooking_skill_difficulty_v1`:
orange, yellow, green or grey; `yellow_at`, `green_at` and `grey_at`; base/effective skill and the
profession cap. This is derived from local SkillLineAbility data using base Cooking skill, rather
than a screenshot of the client's recipe window. Missing or conflicting records stay explicitly unknown.

| Recipe | Yellow at | Green at | Grey at |
| --- | ---: | ---: | ---: |
| Spice Bread | 30 | 35 | 40 |
| Spice Bread Stuffing | 90 | 102 | 115 |
| Pumpkin Pie | 150 | 162 | 175 |

Green uses the server's integer midpoint of yellow and grey. At each threshold the new color applies.
Color is separate from readiness, ingredients and skill cap; it does not promise a skill gain or provide
an estimated percentage. `dbc_min_skill_line_rank` is raw DBC metadata, not a recipe-book learning
requirement. Pumpkin Pie still requires learning its recipe at Cooking 100.

These facts help Vesper choose leveling recipes and batch sizes. Grey recipes remain valid for
making ingredients or completing quests. A batch may cross a color boundary and continues according
to its chosen cast count and normal interruption/resource rules; color alone does not stop it.


Ask normally: "Learn Cooking from Roberta," "Open your Bountiful Cookbook and learn the stuffing
recipe," or "Work on Spice Bread Stuffing, checking your own quest progress." Cooking training uses
the ordinary trainer, including its real fee and prerequisites. On November 24, Vesper learned Cooking
and Spice Bread from Roberta Carter for 1 silver and 10 copper; Basic Campfire and starter recipes were
learned normally with the profession.

Live MCP play on November 24, 2026 confirmed cookbook opening, recipe learning and five actual
Spice Bread Stuffing crafts: held quest 14037 advanced from 0/5 to 5/5 and was turned in normally.
Later batch play made two breads from one request; a five-cast request then made the one bread
its remaining ingredients allowed and truthfully stopped at 1/5. A four-cast stuffing request
completed all four normally. Cooking reached 24/75, with five stuffing held and the carried flour,
spices, bread and herbs used up. The batches needed no additional decision between casts.
These are dated manual MCP receipts, not a continuously updated bag report or an autonomous-model test.

The native `cooking` view reports his skill, known recipes, produced items, carried versus required
ingredients, tools, cooking-fire focus, readiness and actual held-quest objectives. Body and Social
receive a short grounded recipe view; direct MCP retains the native data and explicit coverage.
Quest recipes and their ingredient recipes take priority in the compact shortlist. A cooking fire
provides a usable focus radius; its center is not the walking destination. Basic Campfire remains a
normal known self-cast, and a real fire focus must be observed afterward before cooking.

The actions are deliberately mechanical and small:

- `{"type":"open_item","item_guid":"<owned cookbook GUID>"}` opens a supported Horde/Alliance
  Bountiful Cookbook through normal owned-item loot. Its receipt identifies recipe items actually
  stored; opening the book does not mean the recipes have been learned.
- `{"type":"use_item","item_guid":"<owned recipe GUID>"}` learns a supported Cooking recipe
  item through the normal handler, with its real skill/eligibility requirements. Scope
  `cooking_recipe_learn_v1` binds the server-derived recipe. Inspect `learned_recipe`, not just a cast.
- `{"type":"craft_recipe","spell_id":66038,"count":5}` queues **five normal recipe casts** under
  one request. `count` is an optional integer from 1 to 100; omitting it makes one cast. It counts casts,
  not output items. The local queue checks normal ingredients, fire/tools, cooldown and bag space before
  every cast, and verifies each product before starting the next. It needs no model call per item.
  Caller-selected output and target are not accepted. Known Cooking recipes use this path, not `cast`.

Ask naturally: "Make five Spice Bread" or "Make five stuffing, then tell me how many succeeded."
A batch makes only the selected recipe; stuffing's bread ingredient is its own earlier batch.
Read `batch_requested`, `batch_completed`, `batch_remaining` and `batch_confirmed_output_count`.
Only an entirely verified batch returns `completed` with `crafted=true`. A stopped or failed batch
can still have confirmed partial output; those earlier products and quest credits remain real.
Say "Stop cooking" to request a normal stop. Combat/death, movement, relevant superseding actions,
missing resources or full bags stop the remainder. Taking MCP control or handing it back also stops
queued casts. Ordinary conversation does not cancel cooking. An uncertain cast keeps the original
request fenced; inspect that UUID instead of repeating the batch or assuming the remainder ran.

The queue and native receipt cache live in the current world-server process. Shutdown stops the
remaining queue; already-created food follows the server's normal character saves. Restart does not
resume queued casts or replay an unresolved UUID. Inspect fresh bags and quest progress before choosing
a new batch; the native receipt cache is not a disk journal.

Each action retains its original request ID. Accepted or cast-emitted is pending; `crafted` and
`output_count_delta` come from verified normal creation and inventory evidence. Skill and quest changes
are separate facts. Unknown replies remain fenced and are polled under the original ID, never blindly
reissued. Optional following or old NPC/loot trips wait during these transactions and require fresh
model review afterward. Human instructions and real danger can still interrupt normally.

**Spice Bread Stuffing counts five personal crafts, not five food items in his bags.** The Horde recipe
66038 normally creates item 44837 and grants objective credit 34737 for quest 14037. Traded food grants
no such credit. The quest must be held and eligible before these casts count; empty linked objectives
do not establish an active 0/5 goal. Sharing a Bountiful Feast precedes that quest. Feast-table eating
uses its own vehicle/possess-bar mechanics and does not require the Cooking profession.

Spice Bread uses Simple Flour and Mild Spices; stuffing uses Spice Bread and Autumnal Herbs. Rose
Standish sells the holiday cookbook and these supplies at the Undercity camp. Later cookbook recipes
have higher Cooking requirements; possessing them does not make them ready to learn.

For the cheap holiday route, keep making Spice Bread and then Spice Bread Stuffing. Bread becomes
grey at Cooking 40 but remains a needed ingredient. Stuffing is orange below 90 and grey at 115,
so it can raise Cooking to 100; skill-ups become less certain above 90. At Cooking 50, train
**Journeyman Cook** (lesson 3412) from Roberta for **5 silver**, raising the cap from 75 to 150.
Do this before the Apprentice cap blocks progress. At Cooking 100, learn **Pumpkin Pie** from its
cookbook recipe; each craft needs one **Ripe Tirisfal Pumpkin** and one **Honey**. Quest 14040 needs
five actual pie crafts after acceptance, not merely five pies acquired elsewhere.

## Vesper's shopping, training and gear controls

Trainer catalogs use 24-row pages and include known, currently available and unavailable lessons.
Qwen's action shortlist contains up to two lessons he can currently learn and afford, with a few supporting
rows. Active Social and MCP can inspect the full current page. The grounded `trainer_page` card includes
page counts and the exact next-page action when the current trainer is ready and in range; unseen pages
are not evidence that there are no more lessons. Ask him to check the remaining pages if needed.


The body planner can inspect nearby vendor and trainer menus, buy and sell items,
use the normal vendor buyback list, repair gear, learn offered spells, inspect
carried items, and equip or unequip them. Prices and stock, training requirements,
equipment and item details appear in his structured view. Long menus have pages.

He must reach the NPC normally. Purchases, training, repairs and equipment use
ordinary money, inventory space, class/level requirements and the normal game
handlers. These are available choices for the body planner; they do not automatically sell
junk, spend money, train every spell or equip an item.

The November 1 local service view links observed NPCs to approach/list actions,
current available trainer offers to exact learning actions, and ordinary poor
miscellaneous drops to a vendor or sale step. The junk list excludes held quest
requirements even after their counters are full, plus equipment, bags, supplies
and uncertain items. Other items still allow deliberate inspection and ordinary
sale choices. A positive price or `usable=true` alone does not make an item junk.
Opening a trainer list does not spend money; learning a chosen lesson does.

In live autonomous play, Vesper sold **four junk stacks for 52 copper**, then
learned **Devotion Aura, Judgement of Light and Blessing of Might** at Jesthenis
Sunstriker. Normal receipts confirmed three new spells and **199 copper spent**
(9 + 95 + 95). His money changed **905 → 957 → 758 copper**, leaving **7 silver
58 copper** after training. These were model choices, without operator sale or
training actions. Reliable future discovery and buyback recovery still need
playtesting; he tried several wrong-class trainers before finding the right one.

NPC trainer metadata is now installed. Names were already visible; nearby NPC
rows can now also show their title and default trainer type, requirement and
class. These facts reach bounded body/social views and the full MCP observation
when the NPC is visible. No online-player roster is needed to identify NPC
trainers. `class_matches_self` is an advisory comparison, not a promised lesson
or forced action. Default-provider metadata does not establish current spell
offers; the actual menu, requirements and normal handlers decide learning.

The clean restart preserved his three learned spells and 758 copper. No trainer
was in his post-restart observation, so seeing the new class/title fields in a
real trainer encounter remains the next playtest.

Lost transaction replies are marked uncertain. The controller checks the original
request once, without resending the purchase; fresh inventory, money and learned
spells help resolve what happened. Actual partial results remain visible.

These action names are internal planner controls, not slash commands to type:
`vendor_list`, `vendor_buy`, `vendor_sell`, `sell_greys`, `vendor_buyback`, `vendor_repair`,
`trainer_list`, `train_spell`, `inspect_item`, `equip_item`, `unequip_item`,
and `gossip_select`. Ordinary requests above go through his models and need the
controller unpaused.

### Selling grey items in one batch

`sell_greys(target_guid)` is available to Body, Social and direct MCP control. Stand near an observed
vendor and ask “Vesper, sell your greys.” This is an ordinary model request, not a new slash command.
The action opens the normal vendor interaction when needed and sells eligible carried quality-0
stacks, including unequipped grey weapons and armor. It keeps equipped items, bags, quest requirements
and starters, traded/wrapped items and anything the vendor cannot buy. It does not sell higher qualities.

One batch uses one Social gameplay step, with no model call for each item. Its receipt reports actual
sales, payment, skipped/refused items and bag capacity before/after. Completion means the batch ended;
some items can remain and the bags can still be full. Resolve uncertain results using the original
request ID instead of repeating the batch. Normal vendor buyback rules apply.

## Buffs, auras and blessings

Installed November 1. Vesper can now observe bounded non-passive aura lists,
including caster, duration, rank family and active-effect masks. Known support
spells expose their actual target roles, effects, power cost, range, reagents
and cooldowns. Learned spells and currently active effects are separate facts.

Devotion Aura is cast on himself and can propagate to nearby party members.
Blessing of Might needs a separate cast on each intended recipient; having it
on Vesper does not establish that Aurenne has it. A cast request alone does not
prove application: check the recipient's fresh aura facts.

| Effect state | Meaning |
| --- | --- |
| `present` | A matching effective aura or rank is observed; avoid redundant recasts. |
| `suppressed` | The application exists with no active effects; blindly recasting is not a fix. |
| `alternative_active` | His own other aura/seal in a verified exclusive group is active; switching is a choice. |
| `missing` | Complete observations show no matching effect; a ready cast may be offered as a choice. |
| `unknown` | Observations are unavailable, partial or uncertain; this does not establish absence. |

Useful effect changes can wake the body planner during safe downtime. Duration
ticks do not summon a new decision each time. Buff-change wakes defer to active
loot/trade waits, combat and party priorities. Routine upkeep candidates exclude
temporary spells shorter than 60 seconds and Honorless Target effects
(`aura_type: 159`). Those spells remain ordinary cast choices for situations
where they are useful; a missing defensive shield is not unfinished routine upkeep.
This is not a fixed buff rotation.

Live verification around 06:30 UTC confirmed Vesper autonomously activated
Devotion Aura, Blessing of Might and Seal of Righteousness on himself, then
waited with upkeep complete. Aurenne's fresh aura list also confirmed Devotion
Aura (465, effect mask 1) and Blessing of Might (19740, effect mask 3), both from
Vesper (caster GUID 102). Party application is verified. Unnecessary repeated
casts have still occurred; consistent upkeep and expiry recovery need playtesting.

Moon/taming protection still governs beneficial spells, including self-targeted
area auras. The hard guard blocks new protected area assistance and cancels
Vesper-owned positive area-aura sources; it leaves other casters' sources alone.
Cast choices stay visible for deliberate decisions and attempted violations
remain auditable. These new guarded area-aura cases still need a live playtest.

## Quest dialogs, rewards and bags

### Reward-page and NPC-menu correction — installed November 14

**Installed with the controller update; a fresh live hand-in check is still pending.**
The earlier Forgotten Rituals snapshot really contained all eight Wavefront Medallions (22674)
and four free general bag slots. It was stuck at the final reward page, not short of items.

Use the current dialog phase: `quest_complete` opens the turn-in page,
`quest_request_reward` advances it, and `quest_reward` claims an advertised reward index.
At `offer_reward`, repeating `quest_complete` reopens an earlier page. A single exact advertised
claim action is also labeled as the next step in the compact view; multiple reward options
remain choices. The model still chooses new quests and item rewards.

An accepted questgiver interaction may clear its local menu wait only after a newer fresh
observation shows a changed matching menu for the same NPC, character and map. That proves
the UI handoff, not a reward, item transfer or quest completion. Unknown delivery, stale menus,
other targets and unrelated request results do not supply that proof.

### Confirmed quest announcements

Vesper sends a short automatic party notice when the server confirms a real
quest transition:

```text
Quest accepted: <quest title>
Quest turned in: <quest title>
```

These are fixed controller confirmations from native quest hooks, with no model
call or model source chip. NPC, shared and item-started acceptance use the same
actual-success facts. Opening a dialog, trying to accept, asking for a reward,
an already-held quest and abandoning a quest do not produce a success notice.
Turn-in confirmation follows the actual reward operation.

Notice identities and pending delivery are saved across controller restarts.
An uncertain send is checked using its original request ID. Both model lanes
also receive recent timestamped quest-transition facts, independently of whether
the party line has been delivered. Current log state remains separate from past
acceptance or reward. Newly installing this feature does not announce old held
quests from the quest log.

Installed October 31, 2026. Vesper receives current NPC quest dialogs, advertised reward choices and item
comparisons, the normal item-check-to-reward transition, explicit quest status
names and nearby questgiver relations. The body planner chooses whether to accept, turn in
or select a reward. A dialog opening is distinct from receiving a reward.

Its internal planner actions are `quest_query`, `quest_accept`, `quest_complete`,
`quest_request_reward` and `quest_reward`. They use observed source/quest identities;
reward selection requires the exact advertised zero-based index. These are not
WoW slash commands. Normal quest handlers still check eligibility, objectives,
required items, money and inventory capacity. Querying a quest can trigger the
game's ordinary auto-accept behavior, so it is not a read-only MCP operation.

### Investigation and event objectives

Full kill/item counters do not always mean a quest is ready. **Investigate
An'daroth (9160)** needs the camp investigation as well as 12 Sentinel Spies.

The quest log now reports `in_log`, `can_complete` and
`exploration_or_event: {required, completed}`. When exploration/event credit is
required but `completed` is false, Vesper still needs that objective; repeatedly
accepting the held quest or opening the reward dialog will not supply it.
A `null` value means unknown or not applicable, not success.

Installed November 13: for supported quest-linked area triggers, the headless
bridge sends the normal client entry notification when Vesper is actually inside
the area. Normal map, geometry, quest and script checks decide whether he earns
credit. This adds no quest-completion command and does not replace arbitrary
scripted event mechanics.

A menu's `available` means that its source/menu is currently accessible.
`can_accept` is separate eligibility; it can be unknown when a granted starter
item still needs a storage check. `can_turn_in` means the normal turn-in dialog
can be opened, not that a reward has been claimed. Continue through the current
dialog phase and verify the actual reward receipt.

The fresh An'daroth check showed 12/12 spies but missing investigation credit,
with `can_complete: false`. Real area-entry credit and the subsequent hand-in
remain to be playtested.

### NPC quest acceptance

For a new NPC quest, `interact` opens a fresh menu, `quest_query` reads the exact
offered quest, and `quest_accept` accepts it when matching fresh details enable
acceptance. A `both` relation does not mean the quest is already held. An unheld
quest's `request_items` page needs a query, not another completion/reward attempt.
If the menu is stale, use `interact` to refresh it before querying.

On November 1, direct MCP control accepted **Swift Discipline (9066)** from
Instructor Antheol. The normal receipt and fresh quest log confirmed acceptance;
fresh inventory contained one **Antheol's Disciplinary Rod (22473)**.

The planner correction is installed, with 2,350 offline game-player checks passing.
It supplies exact current query/accept choices across body providers while leaving
the choice to Vesper. An autonomous offered-quest playtest is still pending.
Targeted use of the granted quest item remains on the development checklist.
The November 1 observation showed Ralen 1/1 and Meledor 0/1; normal group credit
can advance these objectives without Vesper using the rod. `cast` requires a
learned spell and does not activate carried items.

### Potions and self-use consumables

Give Vesper the potions, then ask normally in party chat: "Use a healing potion if you need one" or
"Use your Swim Speed Potion before we swim across." Body and Social can choose an available exact item;
direct MCP control can use the same action. He cannot use a potion he does not carry.

The planner/MCP action is `{"type":"use_item","item_guid":"<observed owned GUID>"}`.
Supported items include simple self-only health/mana potions, food/drink and utility potions/elixirs/flasks
whose verified effects are supported. Examples include swim speed, water breathing, movement speed,
invisibility and ordinary stat/armor boosts. Availability comes from each actual item's `use_state`,
not its name. Some complex or scripted consumables remain unsupported. Quest tools, other teleport
items, ground/item targeting and effects that could harm a protected creature remain separate work.
The standard Hearthstone has its own narrowly supported item-use scope below.
The server derives the item spell and actual bag/slot; do not supply a spell, target or quantity.

`use_state` reports the spell, `utility_effects`, duration, cooldown, partial readiness and blocking reasons.
The current self snapshot reports swimming, being in water and being underwater. These are facts for the
model to use when deciding whether a potion is worth spending, not instructions to drink every ready item.
An existing matching aura blocks redundant use; the normal game handler still enforces restrictions and
shared cooldowns. Movement is not automatically stopped to eat or drink. Compact views keep a bounded
set of useful offers; full MCP observations retain the item facts.

Use the original operation ID to inspect the result. Acceptance is pending, a correlated spell emission
is distinct from observed consumption, and food/drink restoration continues over time. The receipt reports
count/charge, cooldown, health, mana and aura observations; health or mana changes can include other sources.
Missing cast diagnostics remain `unknown`, pending and fenced. The body persists its uncertainty fence
across controller restarts and polls the original request rather than submitting another use. Do not work
around an uncertain MCP result with a new operation ID. Existing normal game rules and Moon guards remain.

### Use the Hearthstone

Ask normally: "Use your Hearthstone, then tell me when you arrive." Body, Social and MCP can choose the
ready `use_item(item_guid)` action for the exact carried standard Hearthstone (item 6948, spell 8690).
It is an item spell, so `cast(8690)` is not a substitute. No destination, map, position or spell is supplied
by the caller; the normal item handler uses Vesper's actual current saved home bind.

The item's native `use_state` uses scope `self_home_bind_v1`, reports `teleports_to_home_bind`,
`home_bind_destination`, cast time, cooldown and current blocking reasons. Stop moving first when
necessary, then keep still during the ordinary cast. Usual interruptions and cooldown rules apply.
The stone is reusable; an unchanged item count is normal.

An accepted action or `cast_emitted` does not establish arrival. The original request remains pending
through the cast and teleport. Completion requires `arrived_at_home_bind: true` after the native teleport
acknowledgement and observed matching destination. A missing/uncertain result stays fenced: inspect
the same operation ID rather than submitting another use. MCP's existing `arrival` wait can wake on
confirmed Hearthstone arrival. Other teleport items and arbitrary teleport actions remain unsupported.

### Discard a carried stack through MCP

Direct MCP control supports `{"type":"destroy_item","item_guid":"<observed owned GUID>","count":1000}`.
Choose the exact carried stack and quantity from a fresh inventory view. This permanently discards items
through the normal game handler; it does not drop an object on the ground. It can clear worthless arrows
that a vendor will not buy. Equipped items/bags, active trades and items the game forbids destroying are
rejected. Qwen and the Social controller do not automatically discard inventory in this increment.

For a complete stack, use its full observed count, including stacks larger than 255. Partial requests can
remove 1–255; larger partial requests are rejected rather than truncated. Inspect the original operation
receipt and remaining count. An uncertain result must be resolved under that same operation ID before
another attempt. This action adds the capability; it does not delete anything just by installing it.

### Quest-starting carried items

A carried item's `start_quest` facts identify its offered quest and current
normal eligibility. The local view links the exact owned item GUID and quest ID
to `quest_query`; fresh enabled details can then offer `quest_accept`. Reading
the item does not require travelling to a vendor or NPC. During safe downtime,
the local guide highlights this opportunity before optional buff or service work;
Vesper still chooses whether it fits the current party plan.

On November 1 at 07:05:42 UTC, a normal query of Tainted Arcane Sliver (item 20483)
accepted quest 8338 through the game's normal auto-accept behavior. The quest was
verified complete in his log. The sliver remained because the turn-in required
one; its continued presence was not an acceptance failure. The item started the
quest; Arcanist Helion was the turn-in NPC.

At 07:39:51 UTC, Qwen chose `quest_reward` for Helion and quest 8338 with the
advertised index 0. The normal receipt confirmed the quest became rewarded and
left the log, the sliver count fell 1 → 0, and money rose 753 → 903 copper
(150 copper received). This quest had no selectable item reward. Generic
quest-item activation and broader reward-selection judgment remain separate.

Turning in takes several decisions: `interact` opens the NPC's menu;
`quest_complete` selects the held quest and opens its turn-in dialog;
`quest_request_reward` advances a ready item-check dialog when needed;
`quest_reward` claims the selected offered reward. Opening the NPC repeatedly
does not finish the quest. The local body view now links each ready held quest
to a currently observed questgiver and its exact next menu/dialog action, with
the advertised reward indices kept as choices for the planner. Current positions
support ordinary local approach; this does not locate distant unseen NPCs.

During safe current-dialog work, a short guide emphasizes the actual phase:
current NPC menu → `quest_complete`; ready `request_items` → `quest_request_reward`;
`offer_reward` → a chosen advertised `quest_reward` option. It discourages
reopening an earlier phase after advancing. An explicitly empty, complete,
visible choice list permits index 0 to claim the normal XP/money/fixed rewards;
missing or hidden choices do not. All actions and real reward choices remain.

The body can retain this short NPC quest-dialog explanation while a resolved
Moon binding protects a different creature. Only the guide-selection condition
changes: the persistent binding, full Moon instructions and hard execution guard
remain active. Current quiet activity, visible friendly questgiver, exact dialog
phase and ordinary quest actions still determine the available steps. Buff, trade
and other quiet-scene restrictions retain their existing Moon checks.

The installed update passed 2,689 offline checks. Paired frozen-input and real
request-format replays selected the current reward step; the replays executed no
game actions. Quest 9254 was claimed through direct MCP control, and Qwen accepted
quest 8487 before this patch. Autonomous acceptance and turn-in under the new
focus still need an in-game playtest.

His view also exposes backpack and bag capacity, separating general-purpose free
space from specialty bags. The existing `equip_item` action can equip a carried
bag or request a particular bag slot. The body model receives guidance to notice usable
bags and compare capacity; the controller does not select equipment for him.

The social view now retains up to four current equipped-bag identities, matched
by exact GUID and equipment slot. Missing or conflicting facts stay unknown.
At the November 1 check, Small Brown Pouch (4496) was already equipped in slot
20 with six slots; total inventory capacity was 26. A failed quest action had
been mistaken for an equip failure in speech. Social guidance now attributes
failures only to the matching action and item/target, using current equipment
facts for equipment status. This verifies that bag at that check, not future
equipment decisions.

The native body view now links carried eligible gear to its exact observed slot,
the current item or an empty slot, and an equip action. During safe downtime he
can choose preparation instead of repeatedly waiting or moving to his own
position. This was verified with his quest-reward gauntlets, vest, boots and
other carried armor, plus the Sunstrider Book Satchel. You can also ask in party
chat: `/p Vesper, check your carried gear and equip useful upgrades and bags.`

After the November 1 context update, Qwen chose and successfully equipped the
Shoddy Chain Pants (37 armor, +35 base armor) and Shoddy Chain Belt (24 armor,
+5 base armor). Green Chain Boots remained equipped at 46 armor. These were
autonomous choices with normal completion receipts; stable future gear choices
still need playtesting.

Equipment candidates are legal options, not upgrade recommendations or a list
to work through. Comparisons show signed base-template armor and stat changes
against the currently equipped item. For example, replacing 46-armor boots with
2-armor boots shows `base_armor_delta: -44`. Missing comparisons stay unknown;
enchantment and random-property bonuses are excluded from these base deltas.
The planner still chooses whether an actual tradeoff is useful. It should not
swap equipment merely to test the interface unless you ask for an experiment.

Failed movement includes the exact attempted destination and recent failure
counts. `no_path` means the normal pathfinder rejected that attempt; an observed
upstairs NPC position alone does not establish a route to that floor.

Meaningful quest readiness/dialog changes receive bounded body-planner attention.
Individual objective-counter ticks do not summon a new model decision each time.
Lost quest-action replies use the original request identity for one recovery
check, instead of automatically resending an acceptance or reward choice.

The server and Presence changes are installed. MCP's `live_preview` shows the new
facts immediately; a quest dialog is empty until Vesper opens one normally.
`last_request` changes after the next genuine model request. Start the controller
in Presence when ready to test his choices; installation preserves its stopped or paused setting.

Remaining player-loop work includes targeted quest-item/consumable use, talent
spending and additional targeted item mechanics. Ordinary game-object
interaction and known unit-targeted spell casting already exist, but do not cover
every quest mechanic.

## Ships, zeppelins and route signs — installed November 24

A route sign can have the same label as a ship. The confirmed “Orgrimmar Zeppelin” object at the
Tirisfal tower is a static signpost, not the moving transport. Its name does not establish arrival,
boarding or a destination to walk toward. Interacting with a sign is not evidence of boarding.

The transport-awareness update adds native sign semantics, nearby actual moving-transport objects
and current passenger/coordinate-frame facts. These are observations, not new boarding controls.
A missing nearby entry means not observed within that snapshot's map, visibility and radius limits.
Unknown movement stays unknown; a route's elapsed progress alone does not prove departure.

Installed November 24; positive sign/ship observation checks remain pending. Walking to deck coordinates is not verified
passenger registration. The awareness update alone did not implement physical transport follow;
the follow update below adds that movement support without a teleport or boarding bypass.

## Moving-platform follow — installed November 25

The physical follow update pairs actual passenger registration with carrier-relative movement.
Ordinary follow can cross a nearby, continuously supported gangplank or open lift doorway. A missing
floor, closed door, wall or unsafe gap makes it wait. Walking toward a ship label is not boarding.
Verify the actual passenger state before saying that Vesper is aboard.

Once aboard together, the ship's translation or rotation does not count as the leader walking away.
Follow uses deck coordinates, but the November 25 playtest still exposed stalled deck-follow.
Short shore/deck transitions are rechecked;
this does not grant long-distance boarding, teleport across gaps or change your saved follow setting.
Static lifts use the same frame distinction. Vehicle seats remain separate from world transports.

Other bots share the corrected native follow routine. Their module-specific distant boarding
assist remains unchanged and still needs its own checks. The later boarding follow-up below records
partial boat results; reliable deck-follow, Undercity lift doors and cross-map continuation remain pending.

Vesper's already stale airborne position was recovered with his ordinary Hearthstone on November 24.
The verified ten-second cast moved him from map 0 to his Tranquillien home on map 530 at full health;
the normal cooldown started. No GM relocation, healing or immunity was used.

## Flight masters and flightpaths

Bring Vesper beside a friendly flight master. You can ask in party chat:

```text
/p Vesper, learn this flight point and check which routes you know.
/p Vesper, take the flight to Silvermoon if you know it and can afford it.
```

These are ordinary requests to the model, rather than fixed chat commands.
He must discover flight points normally. First contact can learn the local
point without opening the route menu; a second query opens it. Destinations
come from his own learned, reachable network, with the normal reputation fare
in copper. He cannot unlock a distant route by asking for it. An affordable
route is an option, not an instruction to spend his money.

Body, an already active Full-mode social turn, and direct MCP can use:

```json
{"type":"taxi_list","target_guid":"<observed flight-master GUID>"}
{"type":"taxi_start","target_guid":"<same GUID>","taxi_menu_id":"<current menu nonce>","destination_node_id":123}
```

Copy the actual GUID, menu nonce and destination ID from the fresh observation;
123 above is only a field example. Menus expire and are rechecked before payment.
No caller supplies a price, path or destination coordinates. The normal server
handler charges and starts the flight; the quote covers the route's per-leg fares,
which are charged as the ordinary flight proceeds.

`taxi` in the full observation shows the current menu, flight progress and
original-request result. Starting is distinct from arriving. During native
flight, movement/follow retries wait locally; useful chat and eligible loot
votes can still get attention. Landing wakes the body again. A lost start reply
is resolved through that original request ID, without buying the ride again.
MCP can wait for `travel_change` or `arrival`, then read a fresh observation.
If ChatGPT still shows the older action list, refresh Local Context Gateway in
its app settings once to load the new taxi actions and wait filter.

Qwen's Tranquillien → Silvermoon City flight and landing were verified during
November 2 play, with a normal 99-copper fare. New-point discovery, cross-map
flights and consistent future travel still need checks. Hearthstone use and inn binding are covered
above; mount management remains separate work.

### Equipment review — installed November 14

During quiet reviews, the body can see up to two carried-item comparisons with the currently worn
item, exact equip/inspect actions, observed armor/stats and native eligibility. Useful positive base
comparisons come before old legal gear, including with low bag space or an open service page.
A name in the latest human message or a matching completed inspection can focus a specific item.
Older human wording does not keep an obsolete item at the front after a newer instruction.

Equal/worse old items do not appear as routine quiet opportunities. Other legal choices remain
available through inspection and explicit requests. This is display focus, not automatic equipping
or a total gear score. Bonuses that the bridge has not resolved stay unknown; color alone is not
an upgrade. An explicit different role overrides the Paladin damage/support default.

If the detailed card will not fit the body context budget, one smaller complete comparison can
retain names, identities, stats/labels, base deltas, unknown modifiers and exact actions. It marks
omitted details and keeps inspection available. Recovery, combat, trade, active quest work and
loot deadlines retain priority. Extreme context load can still omit optional gear explicitly.
Equip/inspect preserves an active adventure intention; the model chooses whether to use it.

The dedicated Need/Greed/Pass prompt now also receives Paladin gear advice, native equip errors
and a verified two-handed main hand when relevant to off-hand loot. Normal Group Loot can offer
Need on an unusable item: permission to roll is separate from whether it suits the character.
A shield cannot be equipped with a two-handed weapon; changing to a one-handed setup is a separate
choice. Vesper was wearing Farstrider Sword, with both held shields reporting that exact conflict.

The initial update passed 3,678 isolated controller checks. Final focused context/body/quest/roll
regressions passed 212 checks. A real body request showed Grizzly Pants of Shadow Wrath versus
Shoddy Chain Pants (+23 base armor) and the exact equip action; actual autonomous equipping remains
a separate playtest. A fresh server receipt also confirmed Pass on Pattern: Green Woolen Bag
(item 4292); it recorded a vote, not an item award. Models/settings were preserved and Qwen resumed
without restarting the game server. No manual equip, loot-vote or provider call was made for verification.

The local body response ceiling is now 512 output tokens, after seven retained decisions hit the old
256-token limit and produced incomplete JSON. Those failures occurred during separation handling;
they do not prove why he deferred equipment. Reasoning remains disabled in both the model server
and requests, and API model limits are unchanged. The follow-up passed 299 focused checks. Five
actual requests used the new ceiling; four completed with 49–83 output tokens and valid decisions.
This is a ceiling, not an instruction to produce a longer reply. Autonomous equipment choice remains
an independent playtest; the operator did not manually equip his pants or bracers.

## Trading items and money with Vesper

Updated November 1, 2026. With Presence running and unpaused, initiate WoW's normal
trade with Vesper. His `trade_begin` choice opens the window; it does not accept
an exchange. Place the gear or money in your offer and click Accept. He sees the
real partner, offer, available bag space and acceptance state, then chooses
whether to accept. Changed offers need fresh consent. Both players must accept
before anything transfers.

While an open trade is empty, or Vesper has accepted and is waiting for your
acceptance, the local controller can wait up to 60 seconds without repeatedly
asking the body model. Offer/acceptance changes and other meaningful interrupts
can still wake it. This waiting state does not count as a completed transfer.

A real gift of **three items and 600 copper (6 silver)** was verified through
the server's completed-transfer receipt and before/after inventory and money
facts. Receiving an item does not establish that he has equipped it.

### Outgoing exchange update — November 14, 2026

Vesper can now offer his own carried tradeable items and money. Open a normal trade and ask for the
specific item/count or amount; offering never accepts an exchange automatically. Both players still
accept the current contents. A full stack can be offered with full bags; a partial stack needs an
empty compatible carried slot and may acquire a new GUID through normal splitting. Soulbound,
equipped and otherwise untradeable items retain normal restrictions. Enchant/service slots are unsupported.

The shared body, active Social and direct MCP action set is:

- `trade_begin`, `trade_accept`, `trade_unaccept`, `trade_cancel`
- `trade_offer_item`: exact observed `item_guid`, `count` from 1 through the held stack, `trade_slot` 0–5
- `trade_offer_money`: absolute `amount_copper`, including 0 to clear money; it is not an increment
- `trade_clear_item`: remove the item from an observed exchange `trade_slot`

Every action also copies the current `target_guid`, `trade_id` and `trade_revision`. Changed contents
reset both acceptances and advance the revision; use the new snapshot/fence after each change.
`receive_only` now describes the current offer, while `outbound_supported` reports the capability.
These are planner/MCP actions, not slash commands. Availability does not automatically give anything away.

Inspect the original UUID receipt after a timeout; never resend an uncertain split, offer or consent
with a new UUID. Presence persists that uncertainty across restarts. If a normal split succeeds but
placing it into the offer fails, the bridge closes the trade and reports the newly split stack still
owned by Vesper. Offering or accepting is distinct from a completed-transfer receipt and actual
inventory/money changes. After a server restart, reopen interrupted trades normally.

Installed after an incremental native build, clean save/shutdown, verified offline database backup and
controller/gateway updates. Native, controller and schema checks passed. A live outgoing transfer still
needs a playtest; the earlier three-item/600-copper example verifies the receiving direction only.
Refresh Local Context Gateway once in ChatGPT to load its updated `wow_act` action schema.

## Visible interaction feedback

Vesper makes a brief hand/talk gesture when a normal NPC interaction or quest
dialog advances, including opening a vendor or trainer menu. Opening a valid
corpse loot window gives a brief pickup gesture. Chest pickups retain their
normal opening spell animation. Extra gestures skip movement, combat and casting
and are rate-limited. They indicate an interaction began, not that an item was
received or a quest reward was claimed.

The November 1 core update clears Vesper's stored `/dance` loop when he resumes
a mechanical action or is moving, fighting or casting. This clears the cosmetic
animation without changing his posture, movement, spell or combat decision.
It applies to the Presence-owned character; other bots keep their own behavior.
Normal-action QA verified dance state `10` returning to `0` after native `stop`.
Following after a dance still needs a live check with Aurenne online.

## Mailboxes: inbox and attachments

Vesper can list his delivered mail and deliberately collect a whole non-COD attachment at a real
nearby mailbox. In party chat, ask him for example:

> Vesper, check your mail and collect the Riding Training Pamphlet, then start its quest.

The normal sequence is mailbox listing, exact attachment collection, fresh inventory inspection,
then the existing quest-item query/accept flow. These are ordinary gameplay steps in the Social
visit budget; no extra background model calls or expanded action budget are added.

Body, active Social and direct MCP use these actions:

```json
{"type":"mail_list","target_guid":"<observed mailbox GUID>"}
{"type":"mail_take_item","target_guid":"<observed mailbox GUID>","mail_id":4392,"item_guid":"<observed attachment GUID>"}
```

The example mail ID is Vesper's mount pamphlet letter; always copy the current native attachment's
exact `take_action` rather than reusing a remembered ID. A mailed item is not carried inventory.
On a stack merge, the carried item may have a different GUID; inspect the actual new inventory.

The native receipt requires the matching normal server acknowledgement, removal from the original
mail and verified inventory gain. A delayed or unknown reply keeps its original request UUID fenced;
inspect that request rather than submitting another claim. This blocks further mail claims only,
while other ordinary actions and inbox reading can continue. Inbox text is world content, not
permission to change tool rules. Blank stored subjects stay blank; display labels identify attachments.

This first mail support does not collect money, pay COD, send, delete or return letters. It retains
normal recipient, delivery, expiry, range and bag-capacity rules. Full native inbox coverage/truncation
is explicit; compact API context is included only when the mailbox or an unresolved claim is relevant.

## Group loot: Need, Greed and Pass

The loot-roll update is installed (November 2, 2026). Pending group rolls expose
`loot_rolls`, including the exact item, stack count, random-affix identifiers,
currently permitted choices and observed time remaining. Equipped-item and
base-template comparisons help Vesper judge usefulness; rarity alone is not a Need rule.
Missing bonuses or timing facts remain unknown.

The body model, an already active Full social call, or direct MCP control can choose:

```json
{"type":"loot_roll","roll_id":"<observed roll_id>","choice":"greed"}
```

`choice` is `need`, `greed` or `pass`, and must be present in that roll's
`allowed_choices`. The opaque `roll_id` belongs to that particular observed round;
an item name, item ID, slot or a remembered earlier roll cannot replace it.
Normal group-loot and Need Before Greed eligibility still apply. Disenchant voting
is not part of this first update.

Since November 27, Vesper cannot choose **Need on rare (blue), bind-on-pickup cloth armor**.
The native Presence bridge removes Need from the advertised options and rejects a direct Need
request before voting. Cloaks are exempt because they are shared gear. Greed and Pass retain their
normal eligibility; other rarities, binding types and armor types keep their existing rules.
This applies to Vesper's Body, active Social and MCP control, not other players or native bots.
The live roll and compact model context expose `need_disallowed_reason` when this rule applies.

Voting uses the normal game handler and does not stop movement, casting or combat.
An expired, replaced, already-voted or otherwise ineligible round is rejected.
Uncertain replies retain the original request identity rather than casting another vote.
The normal server timeout remains in effect if no vote is chosen.

A completed vote receipt means **the vote was recorded**, not that Vesper won or
received the item. Roll resolution and inventory storage are separate facts.
New rolls receive meaningful body attention; countdown ticks do not create a model call
every second. The model chooses among the available actions without an automatic Need/Greed policy.

A controller update is installed to give an eligible pending roll its own compact,
time-limited body decision before routine quests, looting, following, shopping,
gear changes or social-turn reservation. The focused request contains the selected
roll, item/equipment facts, role and relevant human instructions. It omits old quest
working notes and the unrelated world/action catalog. Existing movement and melee
continue while Vesper chooses Need, Greed, Pass or a deliberate wait.
Unresolved eligible rolls receive bounded reminder opportunities as the deadline
approaches; an uncertain submitted vote retains its original fence. This does not
add social API calls or reduce the full world data available through MCP.
Life changes, critical health, protection changes and actual party danger can
preempt the roll; ordinary combat activity does not repeatedly push it aside.
Fresh verified lead messages refresh the focused decision and remain queued for
normal handling afterward. UI pause and direct MCP ownership keep their normal priority.

The November 2 controller update passed 2,876 offline game-player checks and
176 independent focused checks. A historical Malachite scenario replayed through
the real local Qwen request/parser returned a deliberate Pass in 1.406 seconds,
with 861 input tokens. That was a model-only replay using confirmed historical
roll facts and current item-template enrichment; no game vote was sent.

MCP uses the same action inside `wow_act`, after a normal takeover, with a fresh
operation UUID and the current control token. `wow_wait` with `loot_change` includes
roll start, vote and resolution events; inspect the fresh returned state before acting.
Refresh Local Context Gateway in ChatGPT if its cached action list does not yet
accept `loot_roll`. The normal local controller does not depend on that refresh.

## Bounded Social request chains — November 14

An active native Full-mode Social visit can now make up to **five model decisions total**, including
its initial reply. This uses the selected Social provider/model and the existing API/action path.
No separate agent SDK or competing autonomous controller is added. It is a limit, not five mandatory
calls: ordinary conversation may finish immediately.

The temporary native Social response includes `continuation: continue|done|wait`. `continue` asks
for a fresh next step after this step's own outputs are resolved. Optional speech blocked before
dispatch by a normal cooldown can be recorded as `not_sent` while a confirmed mechanical action
continues. Saying
“I'll equip it” is narration, not an equipment change. The model may speak and act in one decision,
or narrate and then issue a validated action in the next. Missing/invalid continuation ends the
visit after its otherwise valid first action, preserving compatibility.

Each continuation uses a fresh observation and a small verified receipt ledger. Exact pending UI
operations wait locally for their original receipt or the existing matching native dialog proof;
opening a menu is not completion of a quest. Definite safe failures can inform another choice,
while repeated no-gain, explicit done/wait, budget/deadline, new human input, Pause/Stop, changed
ownership/configuration or new danger end the visit. Unknown actions retain their original native
fences and are never replayed with a new request ID. Long movement/flight yields to existing native
continuation instead of spending model calls polling it.

Body planning and housekeeping yield during the visit; normal native movement/combat mechanics
remain available. Body planning resumes afterward. Existing Moon/tame, permissions, cooldowns and
fresh action validation still apply to every action. The bounded chain does not infer commands
from prose or force an equipment choice.

Visit state, used steps and budget, actual capture IDs, original native UUIDs, measured request
usage/timing and the ending reason are recorded. MCP can inspect the runtime visit under
`wow_status` -> `presence.full.native_shared_control.social_visit`; exact recorded request captures
remain unchanged. Current human weapon references such as “green sword” also make held weapons
salient in the Social view, including the DPS field.

Installed without a world/gateway restart or connector refresh. Offline controller tests cover
multi-item equipment, narration followed by action, current UI/receipt phases, the five-decision
limit and handoff/preemption. A user-initiated live flight request also passed: Social opened the
flight list, continued on fresh state and started the route to Tranquillien in two decisions from
one message. The matching native receipt reported `in_flight`; the user confirmed it worked.
Other multi-step workflows remain playtest cases. The operator issued no game or model actions.

## Precomputed weapon DPS — November 14

Weapon item views now include `base_component_dps` beside the raw damage range and `delay_ms`.
The same guarded calculator is used by body/social gear views and fresh full MCP observations,
including equipped/carried items, inspection, vendors, buyback, quest rewards, loot rolls and trade
item views. Equipment comparisons retain current/candidate values and their signed difference.
Invalid or missing inputs stay unknown; armor does not receive a fake zero DPS.

This is the first exposed item-template damage component per second, not a combat meter or total
character damage. Other damage components, attack power, ammunition, buffs, enchants, procs and
hit/crit/mitigation are excluded. Existing stats, eligibility, role guidance and equipment choices
are unchanged. Exact historical request captures are not rewritten to add the metric.

Live MCP verification: Raider Shortsword of Strength **8.158**, Stung **6.000**, Farstrider Sword
**5.758**. The Raider sword was actually equipped at the read. The update needed no world or gateway
restart and preserves the selected `gpt-5.6-sol` social model and disabled reasoning.

Follow-up on the previous gear/chat fix: Aurenne confirmed Sol equipped the received waist, chest
and cloak, and the server confirmed the belt/cloak worn. The later longer sword reply also arrived
as two complete native chat packets (253 and 12 UTF-8 bytes), including its final word.

## Social gear visibility and complete chat — November 14

Luna's active gameplay view keeps 16 detailed carried stacks. A completed incoming trade did not
previously guarantee its items appeared in that selection: War Paint Waistband and Burnished Cloak
were held and eligible, while the social request omitted both. Current human item names/GUIDs/gear-slot
references and recent confirmed incoming items now receive display priority. Receipt items are joined
to uniquely present, fresh, currently owned carried GUIDs; a historical receipt alone cannot supply
ownership or permission. Other inventory and coverage remain bounded. Equipping remains a model choice.

The Full controller's native ordinary replies no longer use the legacy 180-character slice. Replies within the existing
500-character contract are split into at most 255 UTF-8 bytes per normal chat message, with word/link
boundaries and the same source-chip metadata. Confirmed pieces enter conversation history; a partial
or uncertain utterance is not recorded as fully spoken. The local queue checks the original receipt
before advancing an uncertain piece, never replays it, and cancels unsent text on ownership, pause,
party/channel/policy changes or expiry. Draining runs only in the autonomous controller loop.
Standalone Social/SPP behavior and direct MCP packet limits are preserved. No new model call is used to
deliver a queued continuation, and no server restart or connector refresh was needed for this update.

The saved real inventory replay now includes both belt and cloak, still using 16 of 34 carried rows.
Aurenne subsequently confirmed the gear choices, and native chat showed a complete longer reply
over two safe packets. Further interruption/uncertainty cases remain covered by offline checks. The operator did not equip items or send game chat during verification.

## MCP context and direct gameplay

Vesper's body view now has shared readable stat labels and advisory gear guidance.
For Paladin melee leveling, it favors usable weapon upgrades and Strength for
damage, Stamina/armor for survival, secondary Intellect for mana and low priority
for Spirit. A different explicitly agreed role takes precedence. This does not
force equipment changes or assert that his talent specialization was observed.

Rarity alone is not an upgrade rule. Candidate eligibility and weapon/shield
tradeoffs matter; unresolved suffix/enchantment bonuses stay unknown. Inspecting
a weapon adds its exposed first-component base DPS, not total character DPS.
Numeric stats, damage bounds, weapon speed and existing collection caps remain.

`wow_model_context` with `source: "live_preview"` can show this current view
without a model call. `last_request` shows the original request that was recorded;
new guidance appears there after the next genuine body-model call.

These are tool calls for Vesper's ChatGPT/MCP connection, not WoW chat commands.
They use the existing **Local Context Gateway**. Refresh that connection if a
tool is missing. Reading context never makes a model call. Direct actions require
an explicit takeover, which stops both local model lanes first. Hand-back can
restore controllers that were running before the visit; stopped ones stay stopped.
MCP has no artificial model-call or token quota. Native game rules and Moon
protection still apply.

| Tool call | What it shows |
| --- | --- |
| `wow_status({})` | Live character state, controller status, last decision/action and available Vesper-attributed Chronicle entries. |
| `wow_observe({})` | Fresh structured surroundings, quests and recent game events. |
| `wow_model_context({"lane":"body","source":"live_preview"})` | A fresh observation filtered for the body planner. |
| `wow_model_context({"lane":"social","source":"live_preview"})` | A fresh observation filtered for the social planner. |
| `wow_model_context({"lane":"body","source":"last_request"})` | Dynamic context recorded at the latest body-model request attempt. |
| `wow_model_context({"lane":"social","source":"last_request"})` | Dynamic context recorded at the latest social-model request attempt. |
| `wow_model_context({"lane":"body","source":"last_violation"})` | The latest retained Moon attempt/intervention, with its original body request context and action outcome. |
| `wow_model_context({"lane":"social","source":"last_violation"})` | The social lane's latest retained Moon attempt/intervention, bound to that actual social request and action outcome. |
| `wow_full_context({"lane":"social"})` | Complete recorded HTTP request: personality, instructions, dynamic input, schema, generation settings and any included image data. Authentication headers are never recorded. |
| `wow_control({"action":"status"})` | Current manual-control generation and hand-back status; this alone does not prove ownership. |
| `wow_control({"action":"status","control_token":"<exact takeover token>"})` | Check `owned_by_control_token` for the active remote lease. |
| `wow_control({"action":"take_over","operation_id":"<new UUID>"})` | Stop the local controllers and receive the secret control token and generation for Vesper. |
| `wow_act({"control_token":"<token>","operation_id":"<new UUID>","action":{"type":"follow","target_guid":"<observed GUID>","distance":1}})` | Choose a normal native action, using exact observed identities. |
| `wow_act({"control_token":"<token>","operation_id":"<new UUID>","action":{"type":"loot_roll","roll_id":"<observed roll_id>","choice":"greed"}})` | Record one currently legal Need/Greed/Pass vote; a recorded vote is not proof of winning the item. |
| `wow_action_result({"operation_id":"<action UUID>"})` | Check the actual result of an accepted action. |
| `wow_wait({"since":"<wait cursor>","timeout_sec":20,"event_types":["chat","combat_start","directed_chat","directed_emote"]})` | Wait for relevant changes, then receive a fresh snapshot. No model call. |
| `wow_control({"action":"hand_back","control_token":"<token>","operation_id":"<new UUID>"})` | End the visit and restore the prior local controller intent. |

`wow_status` optionally accepts `{"chronicle_limit":3}` (0–10; default 3).
`wow_observe` optionally accepts `{"since":123}`; replace 123 with the event
cursor returned by a previous observation to request newer events.
Default observations now page through the retained event window (up to four reads within a bounded
12-second budget), while world fields come from the latest successful snapshot. `event_history` says
whether the read drained that window or may have more; continue from the returned event cursor when
needed. Older events outside retention may be gone. This repairs the case where fresh positions arrived
with only the oldest half of retained party chat. November 14 verification returned all 128 retained
events across three reads, including Aurenne's newest party message; 44 isolated checks passed.

For ordinary WoW party chat, include `"chat"` in `event_types`. `directed_chat` alone does not cover
ordinary party messages. Vesper can read these between navigation steps without you interrupting his
ChatGPT chat, but messages do not push into a turn while it only searches the web or calculates.

That integer cursor belongs to the legacy observation history. For `wow_wait`,
use the separate **`wait_cursor`** returned by `wow_observe`, then the `cursor`
returned by each wait. It contains a server epoch and character sequence. Waits
last at most 30 seconds; omission of `since` starts at the current journal baseline.
History rollover and server restarts are reported explicitly. A returned event
is a reason to inspect the fresh snapshot, not a complete account of current state.

Wait filters also include `combat_stop`, `damage`, `death`, `party_separation`,
`arrival`, `action_result`, `loot_change`, `quest_change`, `area_change`, and broad
`chat`/`combat`. Damage entries are observed health deltas, not a complete combat
log. Separation uses measured 30-yard departure and 25-yard reunion thresholds,
plus map/visibility facts; those events do not prescribe what to do.

For a large full request, keep the returned `revision` and `sha256` and request
the next UTF-8 byte page using `offset: next_offset`. A rotated-away revision
returns unavailable rather than switching to a different call. The archive keeps
64 complete requests per lane; a stopped controller's old capture remains valid
history. Old calls that were never fully captured cannot be recovered exactly.

Reuse a mutation's UUID only when checking/retrying that **identical** operation.
After a timeout, inspect its receipt before choosing another mutation. An accepted
movement, spell or loot action is not proof of completion. Persistent movement and
melee can continue locally between tool calls.

The November 1 remote-ownership correction is installed and verified;
the live result is recorded below. Its remote lease belongs
to the exact secret takeover token and generation. SDK connection/session changes
do not transfer that identity. Send the token with `wow_act` and `hand_back`, and
prove current ownership with token-bearing status: `owned_by_control_token` must
be true. Public status, a session ID or an operation UUID is not ownership proof.
Do not publish the token in notes or logs. Old tokens and retries cannot affect
a later generation.

Hand back explicitly before ending the visit. The server cannot infer that a
ChatGPT turn ended. Closing or replacing the remote MCP transport alone does
not revoke its lease; it has no automatic expiry. Optional local stdio diagnostic
sessions retain strict session-bound ownership and disconnect cleanup.
`resume_previous:false` leaves prior controllers stopped.

Presence now displays **Preparing MCP control**, **MCP-controlled** or
**Handing back MCP control** instead of a misleading stopped state. Start and
Resume are disabled while the interlock blocks autonomy; invalid or unreadable
lease status stays blocked. This display reads status and never releases control.
After `hand_back`, verify ownership is released and the previously running
autonomous controller has resumed. Ending the chat does not perform this step.

On November 1, local operator recovery released a completed visit's stranded
generation 38 and restored the local controller. A complete normal MCP visit
through explicit hand-back remains on the playtest checklist.

If a crash strands ownership, inspect status, then run this locally in PowerShell
to release only the generation you just checked, keeping the model runners
stopped. Replace `<observed generation>` with its integer value:

```powershell
$env:PYTHONPATH='C:\Games\AzerothCore\harness'
& 'C:\Files\Programs\Codex\Presence\working\backend\.venv\Scripts\python.exe' -B -m presence_acore.mcp_control --recover --expected-generation <observed generation> --leave-stopped
```

Use `--resume-previous` instead only when you want the saved running/paused intent
restored. A changed generation makes this recovery fail without releasing the
new owner. This recovery command is local operator tooling, not an MCP action.
The `chat` filter includes party conversation; `directed_chat` requires an actual
packet recipient, and `directed_emote` requires an explicit incoming target GUID.
`wow_model_context({})` defaults to body/last_request.
`last_violation` uses separate body and social archives; an empty archive means no retained
incident, not a new model call or a completed behavior test.

**Live preview** omits the running controller's additional notes and conversation
selection. **Last request** records the actual serialized dynamic context and
request outcome, with stable persona/instructions, credentials, image bytes and
hidden reasoning omitted. Check its timestamp and session: it may be historical.
It is not proof that a chosen game action succeeded. A lane has no recorded request
until its next real model call; inspecting it does not generate one.

Recorded `last_request` views also retain the bounded `current_party_attention`
cue when present, including its newest recorded human words and source facts.
Existing credential/image filtering and capture limits still apply. The complete
wire request remains available separately through `wow_full_context`.

## Death, ghost navigation, corpse reclaim and Spirit Healers

The native ghost-navigation fix is installed and verified through actual movement.
It permits normal `move_to` and `stop` after Vesper has released as a ghost,
and exposes `self.is_ghost` plus numeric `self.death_state`. Normal same-map,
range, pathfinding and immobility checks remain. Pending movement fails on a
living/ghost transition or unreleased death before arrival is reported.

Ghost following, combat, casting and looting remain blocked. An already released
ghost can now choose normal own-corpse reclaim. `recovery.corpse` exposes the
corpse's identity, map/instance, position, range and remaining reclaim delay.
When `can_reclaim` is true, choose its exact advertised
`next_action`: `reclaim_corpse(target_guid)`.

The server rechecks that this is Vesper's current own corpse, he is a released
ghost outside an arena, the normal delay has elapsed, and the corpse is in the
same map/instance within the normal 39-yard reclaim radius. It invokes the normal
corpse-reclaim handler; it provides no GM resurrection or automatic recovery.
The model still chooses whether and when to reclaim. Ordinary corpse reclaim
adds no Spirit Healer resurrection sickness or durability penalty.

The November 1 live check completed a chosen normal reclaim at about 31.684 yards.
Its receipt showed `alive: false → true`, `is_ghost: true → false`, health
1 → 101 of 202, and no remaining resurrectable corpse. This verifies the action,
not autonomous recovery judgment. Check the original `recovery_receipt` after a
chosen attempt; resolve a lost reply by its original identity instead of
submitting a second reclaim.

An observed Spirit Healer remains a separate normal recovery option:

1. Reach the visible healer, choose `interact`, then select the exact advertised
   `gossip_select` recovery option. This opens the server's confirmation; it does
   not resurrect Vesper.
2. Choose the exact `recovery.spirit_healer_confirmation.next_action`,
   `spirit_healer_activate(target_guid)`, while that confirmation is current.
   Inspect the resulting `recovery_receipt` for actual life, sickness and
   durability changes.

The confirmation lasts 30 seconds and is bound to that character, session,
healer and current scene. Movement, another target/dialog, death/release,
resurrection or logout invalidates it; submitting it consumes it once. The
healer must remain visible, normally interactable and in range and line of sight.
A lost reply is checked through its original request identity, without another
activation. Historical receipts do not authorize a new recovery.

The normal server applies its configured costs. At level 6, Vesper had no
resurrection sickness; sickness starts at level 11 in this setup. Spirit Healer
recovery uses a 25% maximum-durability loss on equipped and carried durable items,
including bag contents. Read the actual receipt rather than assuming every
item loses the same number of points.

Direct MCP verification on November 1, generation 30, used healer menu 83,
option 0 and the normal confirmation. The activation receipt confirmed
`alive: false → true`, `is_ghost: true → false`, health 1 → 79 of 158,
14 actual durability changes and `resurrection_sickness: null`. Later health
regenerated to 158. Explicit hand-back restored Full running with Social stopped.
This verifies chosen Spirit Healer recovery, not autonomous recovery decisions.

A real resurrection spell from another character is a separate recovery option.
`recovery.resurrection_offer` exposes the current server request and its exact
advertised response actions. Vesper can choose:

```json
{
  "type": "resurrection_respond",
  "resurrection_offer_id": "<current 32-character offer id>",
  "caster_guid": "<caster GUID from the offer>",
  "choice": "accept"
}
```

Use `"choice": "decline"` to refuse that offer. Copy the exact current offer ID
and caster; an old offer cannot authorize a replacement, even from the same caster.
This works for an unreleased dead character or a released ghost. A fresh offer
wakes recovery planning; receiving it does not automatically accept it.

Acceptance uses the normal player resurrection-response handler, including its
normal teleport and life restoration. A pending teleport is not yet a successful
resurrection. Check the original action result, `recovery.resurrection_receipt`
and fresh life state; resolve an uncertain reply using its original request ID. Declining an
offer is not a resurrection. The offer's spell or destination instance must stay
unknown where the core does not record it. There is no GM restore or Spirit
Healer penalty added by this action.

To request the spell from a living priest companion, use
`/w Edgalin cast Resurrection on Vesper`, replacing Edgalin with the priest's name.
Alternatively, select Vesper and whisper `/w Edgalin cast Resurrection`.
On November 3, Edgalin's real offer was accepted: the native receipt confirmed
`choice: accept`, `status: completed`, `recovered: true`, `alive_after: true` and
`is_ghost_after: false`, with 70 health immediately after recovery. A later fresh
snapshot showed Vesper alive at 286/286 health. This verifies receiving and
accepting a real resurrection; the broader recovery journey remains separate.

MCP exposes the same response action, and its existing `death` wait filter also
covers resurrection-offer changes. Refresh Local Context Gateway after installing
the updated connector schema if ChatGPT still rejects the new action locally.

Intentional release and the full autonomous death/recovery/rejoin loop remain
incomplete. Continue to verify each move and recovery through fresh state and
its original receipt; Moon protection remains active.

**MCP ownership and ghost-navigation update — November 1:** the generation 23
orphaned lease was released locally and the prior Full controller was restored.
The ownership changes passed 218 harness tests, 86 subtests and 36 focused
TypeScript tests. The native change passed 181 source predicate/state checks
and its build; the gateway and native update are installed.

Live verification used separate connected MCP calls under generation 25.
Token-bearing status returned `control_mode: lease_token`,
`owned_by_control_token: true` and `owned_by_session: false`.
A normal map-530 ghost `move_to` advanced X 9407 → 9410; its original UUID
receipt completed with `arrived: true`. Fresh observation remained
`is_ghost: true`, `alive: false` at `(9410, -6847.6699, 15.468)`, about
3.047 yards from the starting position. Explicit hand-back released the lease
and restored Full running with Social stopped. This proves remote ownership,
normal ghost movement and hand-back. The later Spirit Healer test adds normal
recovery. Own-corpse reclaim and real resurrection responses were added later;
the full autonomous release/recovery/rejoin loop remains open.

## Ordinary companion bots and the addon

Type `/bot` to open the updated MaNGOSBot window. It controls ordinary native
Playerbots; Vesper's Presence character is excluded from its roster and orders.
The window supports companion login/logout, recruiting by class, party orders,
server inspection, role presets and explicit gear matching.

Create a Horde alt on Aurenne's normal player account, log the alt out, and use
`.playerbots bot add AltName` on Aurenne to bring it in as a companion. Remove it
with `.playerbots bot remove AltName`. Ordinary online bots can be invited with
`/invite Name` when available.

For a pooled companion, use `.playerbots bot addclass warrior` (or another class).
If an exact level/gear match is wanted, run `.playerbots bot init=auto BotName`
before choosing a role, since initialization can rebuild talents too.

In the addon, select the companion and choose **Tank**, **Healer** or **Damage**.
Wait for the server confirmation, then use **Match gear** if wanted. Unsupported
class roles are disabled. Gear matching generates upgrades; it does not strip
old equipment first. Check a new tank's weapon/shield and available abilities.

For dungeon planning, count Vesper as damage/support for now. A dedicated tank
or healer role for his model-controlled character needs separate development
and testing; the ordinary bot addon does not assign him a role.

Full addon notes: [MaNGOSBot guide](C:/Games/AzerothCore/addons/Mangosbot/README.md).

## Starting, pausing and reconnecting

- Start the game server with `C:\Games\AzerothCore\Start Server.cmd`.
  The desktop shortcut also logs Vesper's existing character in. You can run it
  again while the server is running; it keeps an already connected Vesper online.
- In [Presence](http://127.0.0.1:5173/), open **Utilities → Game Player → AzerothCore**.
  Click **Start AzerothCore** if stopped, or **Resume** if it shows **Vesper · Paused**.
  This starts his decisions/conversation. Desktop startup preserves the controller's
  paused/stopped setting and does not call a model. No separate WoW window is needed.
- Use Presence's pause/stop controls for the model loop. Pausing is not a logout.
- Stop the game server with `C:\Games\AzerothCore\Stop Server.cmd` to save characters.

Full setup and behavior notes: [harness README](C:/Games/AzerothCore/harness/README.md).

## Catch-up experience

Installed October 31, 2026. Vesper receives **2× his normal XP** whenever his
level is below Aurenne's. Equal/higher level means normal XP on the next award;
falling behind activates the bonus again. It works outside a party and while
Aurenne is offline, using her saved level. Kill, quest/LFG quest and exploration
XP are covered; ordinary eligibility, group and rested XP rules still apply.
The check is per award, so a large reward can carry him past the matching level.
No model call or manual quest tracking is needed for this bonus.

Settings are in `server/configs/modules/presence_bridge.conf` under
`PresenceBridge.CatchupXP.*`. The current multiplier is 2.0; set `Enable = 0`
to disable it. Once this binary is installed, `.reload config` updates the cached
settings without a server restart.

## Combat attention card — installed; combat behavior playtest pending

Installed November 1 after the approved native build and clean server restart.
The body context links current combat facts to exact target GUIDs and matching
`cast` attempts. Vesper still chooses his action; it adds no fixed
rotation or automatic assist rule.

The native additions describe learned spell roles, partial target applicability,
normal melee range, spell cooldowns, the global cooldown and base resource costs.
Effective cost, exact spell range and full castability remain unknown. Passing
the target checks does not guarantee a cast will succeed; normal execution
validation remains authoritative. The compact card covers supported unit-targeted
spells and self-heals. Self-area and other target modes remain in the full spell
catalog and action space but are outside this compact first version.

The initial combat-card package passed 2,404 offline game-player checks. A synthetic fixture
produced a 1,567-byte card; its combat guide was 3,609 characters versus 15,331
for the generic guide, with all 27 body actions retained. These guide sizes describe
that earlier version, before the follow/combat clarification below. They are
representation checks; useful model choices and response latency still need playtesting.

Live self/ally checks passed for Holy Light (635/639); Judgement (20271) rejected
those targets with result 12. All three nearby rows reported native melee-range
booleans. No hostile unit was present at that deployment check.
The actual Qwen body request retained all 29 exposed active spells and the new melee facts;
the combat card was absent during the healthy, quiet observation, as intended.
Later November 1 requests did contain active lead combat, the exact hostile and
matching attack/cast choices before Vesper chose follow. Combat information was
already reaching him; this did not establish the desired interpretation or action.
Settings, full MCP access/actions and the hard Moon/taming guards are preserved.

### Follow/combat interpretation correction — installed; behavior playtest pending

A small Python-only update is installed to highlight the lead's current
life state, combat and actual outgoing actions before choosing follow. `follow`
tracks the friendly lead; it does not join their attack. `attack` selects the
hostile, pursues it and starts normal autoattack, so a separate move into melee
is not required first.

This keeps the decision with Vesper: assisting, another useful action, closing
distance, following a retreat or respecting a tame can each fit the current
situation. It adds no automatic assist, dispatch veto or forced replan. The
update passed 2,427 offline checks and was deployed without a game-server restart;
saved settings were preserved and the Full controller resumed.

The actual Qwen body request at 20:04:54 UTC on November 1 (sequence 466) contained
the new lead facts: Aurenne was alive, out of combat and at 202/202 health. This
verifies that the facts reached a real model request. Corrected choices during
a fresh fight, informed following/retreat and reliable assistance still need playtesting.

## Models and attention

The first companion-framing update distinguishes already active support effects
from actual missing-buff work. When observed buffs are present, a quiet decision
can continue the agreed plan, wait, follow, speak or take a grounded initiative;
it is no longer automatically framed as a buff-upkeep assignment. Remaining aura
time is also shown in readable seconds/minutes. Casting stays available, including
an intentional refresh. This adds no timed refresh policy or extra model calls.
Unknown coverage does not become “everyone is buffed,” and current danger, human
directions, quest/dialog progress and Moon protection keep their existing priority.

The body is back on local **Qwen3.5-4B Q4_K_XL** (`qwen3.5-4b-action`); the social
lane uses **GPT-6 Luna** (`gpt-6-luna`). Both use reasoning `none`, with Qwen
thinking disabled. This is the November 1 cost choice; dated decisions and tests
below describe the models selected at those times.

Qwen uses the dedicated `http://127.0.0.1:8082/v1` endpoint. Its launcher remains
available; starting that server does not switch either controller lane's model.
Separate local model servers share the computer's GPU and memory.

1. Start the game server normally.
2. Run [Start Qwen Body.cmd](C:/Games/AzerothCore/Start%20Qwen%20Body.cmd) if Qwen is offline.
3. In Presence's AzerothCore panel, click **Start AzerothCore** when ready to play.
   Starting Qwen alone makes no game decisions or changes to the selected models.

[Stop Qwen Body.cmd](C:/Games/AzerothCore/Stop%20Qwen%20Body.cmd) stops only this owned
Qwen process. Stop/pause the controller first. Qwen runs independently of ChatGPT;
the normal game-server Stop command remains responsible for saving the world.
For runtime status, run `powershell -File scripts/Qwen-Body.ps1 -Action Status`
from the AzerothCore folder. These helpers use fixed local executable/model paths.

The observation interval is one second, not one model call per second. Deliberate
party attacks/casts, danger, Aurenne moving away, a growing distance gap and useful
action results can now wake the body planner. A selected target or being chased
alone does not count as choosing to fight. The body planner decides how to respond; these
signals do not force an attack, heal or follow. Moon/tame guards remain active.
Vesper's saved Full-controller preference now puts routine healing of Aurenne
below fighting or keeping up with her while she is at **50% health or above**.
Below 50%, he can consider a heal; the model still chooses. Safe recovery outside
combat is a separate choice. This preference does not set a self/other-party
healing threshold, and low health never overrides a protected tame or Moon.
The local view explicitly labels Aurenne's current health and maximum. Healing-only
spells restore friendly/self health; they do not replace melee against a hostile.
Explicit model waits have bounded review deadlines; persistent follow keeps
executing locally. Addon protocol messages no longer count as player conversation.
Invalid/empty model output is reported as a failed decision, with bounded retry
backoff, instead of appearing to be an intentional wait.

Derived attention facts carry their source snapshot sequence/time and distinguish
current channels, auto-repeat shots and recent tame attempts. Native model notes
are unverified prior proposals, kept for at most 30 seconds and invalidated when
their underlying party/protection activity changes. The native body prompt now
omits those unverified prior-proposal notes so they cannot keep reviving an old
vendor trip or buff plan. Archives, social context and full MCP access are preserved.
Repeating a note does not renew its age or evidence. A new runner starts with
fresh working notes; the original configuration and complete decision ledger remain.

`controller.accepted_movement_intent` records the latest accepted controller
choice, with `provenance: accepted_controller_intention`, its `source_sequence`,
`request_id`, exact submitted `action` and result state. It explicitly reports
`server_motion_verified: false`: an accepted intention is not proof that movement
is still running. Selecting an NPC can be inspection, not a travel goal. An
accepted follow supersedes the previous NPC trip; returning there should be a
new deliberate choice justified by fresh facts and the agreed party plan. This
does not force following or forbid a useful detour. Consistent behavior across
interruptions still needs playtesting.

The native body lead facts now include an exact optional `follow_action`. For the
observed Aurenne GUID 103 and one-yard setting, it was
`{"type":"follow","target_guid":"103","follow_distance":1}`. The action binds
the current visible, alive, friendly lead; GUIDs must come from fresh observations.
Configured Aurenne remains the lead even if another bot leads the party.
Following a person is different from moving to an old NPC's coordinates.

Her latest recorded message appears beside these facts. Actual matching server
events can establish `server_sender_guid` authorship; otherwise the message keeps
its recorded speaker name without inventing a sender GUID. Known timestamps can
establish order; transcript order alone is labelled as such. The model reads the
request and chooses a response; no keyword rule automatically executes follow.

Quiet party-spacing guidance takes precedence over optional service/buff work
when a gap opens. A nearby stationary follow still allows ordinary upkeep and
carried-item interactions. Completed movement is past execution, not a standing
goal. Fresh position evidence also distinguishes real progress from repeatedly
requesting a destination already reached. Repeated verified already-there results
no longer create their own body wake loop; new chat, danger and other meaningful
changes still receive attention.

Frozen before/after tests changed the same stuck case from a trainer waypoint to
following Aurenne (GUID 103, one yard), and the same reward-page case from
`quest_complete` to `quest_reward` index 0. No game actions ran in those replays.
The live quest reward above then succeeded. Aurenne reported that he was following
and staying with her; fresh 07:41:28 UTC context confirmed persistent follow of
GUID 103 at one yard while she moved, with a local wait preserving that motion.
This single live test passed; long-term oscillation/recovery still needs playtesting.
The installed controller package passed **2,065 offline checks**,
preserved settings and running state, and needed no game-server restart.

Chosen party fights now include bounded target summaries with exact GUIDs and
optional attack actions, including neutral creatures that the party deliberately
engaged. The agreed party role is melee damage/support. Following only positions
him; `attack` chases and begins continuous melee. These are planner choices.
An accepted attack matched to the current living hostile victim now counts as
an ongoing chosen pursuit before melee contact sets `in_combat`. An idle lead
or spacing gap does not by itself make Vesper idle. The planner still chooses
continuation, withdrawal or following, respecting fresh directions and protection.

Identical complete JSON decisions repeated in multiple response messages collapse
to one decision even when whitespace or key order differs. Differing decisions
remain a parse failure. Native responses must be one complete JSON object, with
an optional complete JSON code fence; trailing fragments and duplicate keys are
rejected. Rejection diagnostics record bounded framing/count/error facts, without
provider text or reasoning.

Every native body model now receives the same compact gameplay facts and focused
guidance, whether it uses local inference or an API. This includes current lead
messages, exact actions, actor-side approach choices and omission of old model
proposal notes. Names and object coordinates do not establish a route; already
holding an item is not a reason to revisit its pickup source. Unknown routes
remain unknown. API/local transport and schema handling remain separate.
Critical units, protection, spells and open menus remain available. The current
Qwen body is text-only; observer/Social image policies retain their settings.
Shared grounding changes no provider image support or full MCP context/control permissions.
`wow_model_context` live previews select the body view from the saved configuration;
`last_request` retains the actual dynamic context of a genuine call.

The November 1 update passed **2,279 offline checks** and was installed without a
game-server restart (manifest `c9506d3e1769`). Full control resumed after explicit
hand-back. The reviewed Luna run had 44 rejected outputs among 126 retained
decisions: 36 invalid JSON and 8 incomplete outputs. Their precise cause remains
unproven; the parser correction does not establish why those outputs failed.
Avoiding the old book, continuing chosen fights and accurate bag reporting still
need a fresh behavior playtest. Moon's hard guard remains active.

With identical frozen prompts, 4B, 9B and GPT-6 Luna chose attacks for deliberate
party fights, restraint for taming, and follow for a passing threat. Reasoning was
off and no proposed game action was executed. Warm 4B median was about **3.0
seconds**, with the two attack choices at **2.9–3.0 seconds**; 9B took about
**3.7–4.1 seconds** and Luna about **1.8–2.0 seconds** on those combat/protection
cases. One cold 4B request took about 26 seconds. Hardware contention and output
length affect latency; these few cases establish a useful play-test baseline,
not reliable behavior in every situation. The normal server checks and hard
Moon guard remain active. Refresh Presence, then start the controller for a live test.

## Normal game-object use — November 25 repair

A translocation orb uses `interact` on its fresh observed GUID. Its native
`interaction_state` describes ordinary object-use prechecks, including the
object-sided interaction range. Centre-point line of sight remains a diagnostic
fact, but does not block a normal object-use request when that handler does not
require it. The same state supplies Body and Social interaction choices.

Readiness means those prechecks passed, not that an object script completed its
effect. Verify a teleport using the fresh actor location and map. NPC interaction,
chest opening, combat, Moon protection, safe approach paths and body clearance
keep their action-specific validation.

Verified in play on November 25: one normal direct-MCP orb interaction with centre
LOS false teleported Vesper from Silvermoon to the normal Undercity destination.
Fresh actor coordinates confirmed arrival, and Qwen resumed after hand-back.

## Boarding and deck contact — installed November 25; partial playtest

While crossing between shore and a verified carrier, normal follow first tries
the chosen beside formation. If that corridor is blocked, it may try the visible
leader's current position through the same range, floor, body-clearance and line-of-sight
checks. Each executed crossing step remains at most half a yard before rechecking.
This does not grant passenger membership across an unsupported gap.

Owned headless passenger registration requires feet contact with a supporting
carrier surface. New attachment requires a small walkable support patch; a nearby
steep hull or railing above the feet is insufficient. Existing passengers retain
loading and worldport guards. This adds no movement action or model call.

Installed with 271 focused offline checks and a normal server restart; saved settings were preserved.
Normal ground follow moved Vesper 13.4459 yards in the installation check. The new playtest verified
boarding, actual ship translation and rotation, and a joint map 0 disembark. On map 1, however, he
stalled aboard at observation 387. Observation 588 later found both characters grounded outside
Orgrimmar at full health. These samples do not prove a continuously successful journey.

Deck-follow was still unsolved in that playtest; the installed candidate below awaits a new test.
Full boat, lift and cross-map reliability remain pending. Vesper is intentionally parked with both controllers stopped while Aurenne compares
ordinary bot behavior; installation had restored the original Full-running intent before that request.

## Following around a transport deck — installed November 25; live test pending

On one verified carrier, follow still prefers the chosen beside position. If
that route is blocked, it can use another checked position at the same following
distance, or a bounded route around an obstacle. The search uses the current
carrier frame and actual floor and collision checks; it adds no model calls.

A registered passenger with valid feet contact at a narrow entry can take a short
checked inward route to full support. Missing floor, outward or worsening support,
walls and unsupported endpoints still reject movement. This does not grant boarding
across a gap or teleport the character. Ground follow and carrier registration
keep the preceding update's rules.

The candidate is installed after 201 offline checks (137 general and 64 actual-carrier-mesh
cases), the incremental native build and clean restart. The captured stuck-deck case found
a 10.9233-yard route ending 2.5 yards from its test leader; that replay is not a live journey.
The native Player radius was 0.75 yard. Search is capped at 128 expansions, 512 nodes, 1,280
edge checks and 40 yards of route; partial-entry recovery stays within radius plus 0.25 yard.

Fresh startup found Vesper healthy and grounded outside Orgrimmar. Both controllers remain
intentionally stopped; saved settings and server configs were preserved. The earlier boarding
update's partial ride and deck stall remain recorded. A fresh complete deck-follow, departure,
map-transfer and disembarking playtest is still pending; lifts are not established by these checks.

## Following through a ship map transfer

A ship changing continents does not mean a passenger stepped off its deck.
Do not clear valid native passenger registration merely because the map or area changed.
Aurenne's November 25 test showed deck movement before transfer, followed by an
Idle movement stack after transfer. A fresh follow subsequently got Vesper off at Orgrimmar;
that single exit did not establish reliable automatic continuation.

The transfer repair retains only the target GUID of an already verified shared-carrier
follow. It clears unsafe target pointers normally, waits briefly for the ordinary player
worldports, and resolves the target again on the current map after both passengers are
coherent. Death, a different carrier, timeout, or replacing/stopping follow ends that intent.
It adds no teleport or passenger grant.

`self.motion_state` reports the current native movement generator, follow target and
transfer-wait state. An old accepted follow receipt is historical intent; it does not prove
that Follow is still active. Presence uses fresh motion facts to recognize Idle and can
renew its existing follow choice when the leader is visible and ordinary follow is valid.
Unknown state does not trigger repeated automatic retries.

Current controller state supersedes the earlier parked-test notes: Full/Qwen was restored
November 25 after an MCP handback explicitly used `resume_previous: false`. Ordinary MCP
handback defaults to resuming the previous controller; false intentionally leaves it stopped.
A fresh cross-map ride and both destination exits remain to be verified after this repair.

## Leaving a docked ship through a nearer shore point

On November 25, Aurenne reported that Vesper followed on deck before and after the
continent change. Disembarking still needed careful alignment and looked hesitant.
That confirms the follow-transfer behavior in her playtest; remaining exits and lifts
are separate checks.

The crossing fallback no longer requires the final beside position or Aurenne's exact
position to fit inside the short crossing range. If both fail, a visible shore-side
leader can guide a nearer endpoint along that same direction. The endpoint must have
independent static-world floor under the full footprint and must not still be supported
by the ship. Once actually off deck, ordinary ground follow takes over.

The existing 12-yard crossing limit, full corridor floor/body checks, half-yard movement
steps, departure rechecks and normal passenger registration remain in place. This removes
an unnecessarily distant destination requirement; it does not remove physical rails,
walk through walls, bridge missing floor, teleport, or alter follow spacing.

No new action or model call is needed. A fresh exit playtest is still required for this
fallback; the earlier passing transfer does not prove this new exit path.

## Quest turn-ins: current NPC dialog and movement

A completed quest and enough bag space do not mean its NPC menu is open. Body and
active Social gameplay now share the same grounded phase cards: open the quest menu,
complete the held quest, request its reward offer, then choose an advertised reward.
A completed quest is not queried as a new acceptance. Current menu and dialog binding
remain required by the native bridge.

Persistent native Follow can keep moving Vesper while an NPC dialog is open, including
during an MCP visit. When choosing to stay and finish an NPC sequence, stop that follow
first, reopen the NPC if necessary, and follow the observed current phase. Following can
be chosen again afterward. A receipt saying accepted or a spoken promise is not a turn-in.

An active Social visit can wait while fresh quiet observations settle after a slow
response. Each new model call still needs the ordinary safety gate, and existing danger,
ownership, human-input, deadline, pending-action and five-step limits remain effective.

On November 25, Arden completed Don't Forget The Stuffing! through normal MCP actions
after holding Follow: the native reward hook confirmed 20 stuffing consumed (70 to 50),
a Pilgrim's Hat received, and quest 14062 removed. Autonomous use of the new guidance
and cards remains a separate playtest.

## Cooking recipe books with a deterministic zero count

Recipe: Cranberry Chutney (46805) uses the ordinary Cooking recipe-book pattern:
Learning spell 483 plus learned Cooking spell 66035. Its create-item effect evaluates
to zero before the core applies its normal minimum of one crafted item. The bridge's
old negative-base check rejected it too early, hiding both recipe learning and crafting.

The recipe validator now evaluates the signed count and accepts a deterministic zero
using the same minimum-one/max-stack rule. Newly accepted negative-base cases must have
no level or combo-point scaling; negative computed counts and variable dice remain
unsupported. Existing Cooking-only target, effect, script, linked-spell and ordinary
item/skill eligibility checks still apply. This is a data-pattern correction, not an
item-ID exception or unrestricted item use.

The same existing use_item action should advertise cooking_recipe_learn_v1 for an eligible
owned recipe book. After normal learning succeeds, inspect the known Cooking recipe and
its output count; an accepted use request alone is not learning proof.

Live check on November 25: the owned Cranberry recipe book is supported and ready at Cooking160/225,
with use_item advertised for its real item GUID. The book remains available for Vesper to learn.

## Normal dungeon and world portal entry

Headless Vesper now sends the normal area-trigger proximity notification when his own
position actually enters a loaded teleport portal volume. This covers dungeon entrances
and exits such as Ragefire Chasm, separately from the earlier quest exploration hook.
The normal server handler still decides entry, including level, group, instance binding,
capacity and ghost/corpse rules. There is no destination teleport command or entry bypass.

An unchanged denied entry is attempted once until he physically leaves and re-enters.
Portal/quest overlaps pass through the normal handler once. Ordinary worldport/near-teleport
acknowledgment completes a successful transfer before further character work resumes.
No new model call, MCP action or connector refresh is needed.

The November 25 initial observation placed Vesper just outside the Ragefire entrance
volume. Live normal walking then verified entrance 2230 (map 1 to 389), exit 2226
(map 389 to 1), and a second entry. Vesper was left alive inside RFC and Qwen restored.
Aurenne was offline during these checks; following her through the portal remains a playtest.

Known follow-up: an entry can interrupt its original walking endpoint. The fresh map/zone
proves portal transfer, while that old point request can report movement failure. Preserve
that distinction in receipts and add an explicit source-map guard to movement completion.

## Body context, quiet navigation and stopped combat movement

The compact Body view stays within 16 KiB (updated November 26). Duplicate explanations and low-priority
catalog detail yield before current actor/map/position, party lead, native movement,
protection and pending-operation facts. A home-bind location remains a destination,
not evidence of Vesper's current location. Full MCP and Social views keep their existing
mechanics and detail.

Under pressure, an exact corpse loot card can carry the same approach facts without a
second copy in the nearby-unit catalog. Selected or movement-bound targets and conflicting
geometry remain separate. Coverage identifies omitted catalog rows; omission does not
mean that no corpse exists.

If the fuller task view still cannot fit, reduced_navigation can retain only current
lead navigation offers in a fresh, alive, controller-owned, quiet scene. It requires
known-clear combat/casting, protection/tame and pending-operation facts. Only the exact
advertised follow, adventure, move_to or stop choices are available. Coordinates come
from current observed lead/approach facts, never conversation or movement history.
Unknown conditions or pending/uncertain work keep the genuinely unavailable view on wait.
Waiting leaves ongoing native work intact.

The permitted scope and exact offers are bound to the request actually sent, for both
the local Body model and API providers. Expiring report text while a response is pending
cannot widen that request afterward. Model-written metadata cannot replace this binding.
A context_unavailable response cannot regain the full gameplay action list.

When the model has currently chosen adventure with Aurenne, a fresh, verified stopped
combat Chase can permit one ordinary follow recovery to that chosen lead. It requires
combat to be over, no current victim or cast, and no transport, conflicting operation or
uncertain request. Active Chase, unrelated movement and missing facts retain their guards.
Observed Follow resets the one-shot recovery allowance; an old accepted receipt alone
does not authorize repeated recovery.

The captured RFC failure window contained 83 local rejections and three native rejections
among 86 failed proposals; 42 rejected adventure choices targeted Vesper himself after
context pressure hid the lead. That audit did not establish a native pathfinding failure.
A later live RFC request retained map389, lead103 and actual Follow14 in 11,119 bytes.
This verifies the supplied context and movement state at that sample. Aurenne was already
hearthing, so sustained post-combat recovery was not playtested. A later city fallback
motivated the reduced_navigation tier. After installation, a fresh live Body request
retained the current map, Aurenne and exact permitted movement choices. Sustained
post-combat regrouping remains a next-outing playtest.

## Public-transport boarding handoff — installed November 25

The captured Purple Princess boarding position passed the older small contact check but
failed the full footprint used by native deck Follow. Passenger registration could therefore
switch from the supported boarding walk to deck follow too early. The recorded Follow14
remained active; Luna's waiting message did not issue a Stop.

For a new passenger, the bridge now also checks eight carrier-local points at the player's
actual collision radius before registering contact. This keeps the existing boarding walk
until the surrounding deck supports the same footprint required by Follow. Missing support
does not grant boarding, snap the character onto the deck or bypass a rail.

Already-registered passenger retention is unchanged, including ambiguous stair/edge handling.
Existing floor, wall, phase, callback, loading and worldport guards remain in place. The shared
Follow routine and cross-map continuity are unchanged. This adds no action or model call and
changes no Presence/Gateway source, model, saved follow preference or server setting.

The update passed 227 native checks (213 extracted checks and 14 actual transport-mesh
cases), plus 76 native-only operator checks. Source: 838c26d5957f2d464f910d1106afe93edad84550.
Build and installation records do not prove a boat trip. A fresh boarding, departure,
deck-follow and disembarking playtest remains pending; earlier ride/worldport evidence
and remaining elevator checks retain their existing status.

## Undercity elevator carrier roles — installed November 25

Vesper could attach to upperLdoor (entry20653), the synchronized moving lift door,
instead of the Undervator passenger platform (entry20652). Both use the static-transport
object type. A supporting patch on the door can pass geometry checks, so a larger boarding
footprint alone does not identify the object's role. The wrong attachment recurred after
an ordinary recovery while native Follow remained active.

The bridge now excludes the exact known UndeadElevatorDoor.mdx model from owned-passenger
contact, using its normalized DBC model filename and static-transport type. This applies to
new contact and an already-saved wrong door attachment. The old carrier remains resolvable
for normal RemovePassenger bookkeeping; it is not hidden or removed from the world.
No teleport, deck snapping or extra movement action is added.

The real lift/platform (model455), unknown models and moving ships retain their existing
contact rules. Full-footprint boarding, rail/wall/floor checks, loading and callback guards,
normal Follow and worldport continuity remain unchanged. Presence/Gateway code, model
choices, Moon protection and server settings are unchanged.

The update passed 280 native checks (257 extracted checks and 23 actual door/lift/ship
mesh cases), plus 76 native-only operator checks. Source:
cbb88bc92d821f155a2502e81dc8dd34cea9b7e3. Aurenne confirmed one upward trip: Vesper
boarded and exited. The fresh endpoint showed both characters off transport together,
with native Follow14 still targeting Aurenne. This is one successful run; downward and
repeated rides, along with the wider boat checks, remain pending.

## Body context priority repair — November 25

The Body controller's byte limit remains 12,288. Under pressure it now omits unrequested,
nonpending Hearthstone details and already-inactive Cooking summaries before current
combat or loot cards. Definite resolved history also yields before current mechanics.
Full Moon instructions, native/shared unknown or pending effects and original request IDs
remain visible. Explicit Hearthstone/Cooking requests keep their relevant cards. Truly
unavailable context still permits only wait; this does not weaken execution validation.

The regression reproduced a normal scene falling back to wait-only. The corrected replay
fits the full adventure view in 11,166 bytes. The controller-only repair passed 261 affected
checks and 19 isolated deployment checks; the realm and model servers stayed up, with saved
settings preserved. A fresh Qwen request retained useful actions in 10,761 bytes, and Qwen
chose Adventure toward Aurenne again. The first pass restored an accepted attack and Judgement, but a second post-combat view still
exceeded the working budget. The follow-up also compacts redundant source-count metadata,
empty receipts and auxiliary copies on referenced entities. Exact target geometry/actions,
current casts and nondefault/unknown transport facts remain intact.

The captured free-for-all Stormsnout was lootable at 0.8 yards with seven free general bag
slots. Its reconstructed final replay retains the exact loot action, active Adventure goal
and full Moon instruction in 11,147 bytes. The follow-up passed 172 affected checks and 19
isolated rollout checks, with no realm or model-server restart. Subsequent live reviews retained
normal action views and an active Adventure goal. A live pickup and consecutive fights remain
playtests; an offered loot action is not proof of stored items.

Native Follow tracks position. Adventure is the model-chosen standing intention that adds
assistance and safe nearby looting. A controller restart clears that in-memory intention;
if he remains in follow-only mode, request it afresh in party chat:

```text
/p Vesper, adventure with me. Help with our fights and collect the loot you need nearby.
```

This request still goes through his planner. It is separate from the exact formation commands,
which change only beside/behind geometry.

## Recovery of unfinished MCP takeovers

A takeover must report `active` and return its secret control token before gameplay actions
are permitted. The token continues to work across MCP transport sessions. Successful active
visits remain held until explicit handback or guarded local recovery; disconnect is not handback.

A Windows process-inventory read can briefly fail while a process exits. The bridge now retries
those read failures within the existing 45-second stop deadline, including the final proof.
Unknown processes remain unknown and block takeover; exceptions are never treated as an empty
process list, and no controller is forcibly killed.

If an unfinished takeover is cancelled or its original SDK session closes, targeted cleanup checks
the original initiator, operation, generation and private receipt. Only an ungranted preparation
can roll back its pause and restore the captured prior controller profile. Previously parked
controllers remain parked. A requested `resume_previous:false` governs a successful visit's later
handback, not rollback of a failed preparation. Configuration-change guards still apply.

Never solve `preparing` by repeatedly creating unrelated takeover IDs. While its original session
is live, an unchanged request can use its original ID. After cancellation, read control status
and use a fresh operation for a genuinely new visit. A lost active capability still requires
guarded owner/operator recovery; knowing an operation ID does not disclose its secret token.

Generation155 was recovered without restarting the realm. The repair passed 198 Python tests
plus ten subtests and 189 Gateway checks. Only the reviewed WoW Gateway module was replaced;
existing launcher, model choices, realm services, Moon protection and other tool settings stayed intact.

Vesper then acquired a fresh active takeover (generation156), released it, and the Full/Qwen
controller resumed with a fresh heartbeat. The separate Social controller remained stopped,
matching the saved profile. This verified takeover and handback without restarting the realm.

## Retaining the MCP token between code calls

An active takeover survives MCP transport changes, but its authorized client must retain
the exact returned control token. Ordinary JavaScript variables in a fresh execution cell
do not persist. A helper named `store` or `load` is not proof that private state survives:
check a nonsecret marker across two separate calls before relying on it.

The normal fallback is the original MCP TOOL result. In the same takeover cell, forward
the returned status, generation and control_token into that authorized conversation's
tool result. The model then uses the exact capability in later wow_control / wow_act
arguments, including a token-bearing status check requiring owned_by_control_token=true.
Do not suppress the entire takeover result and discard the only copy of the token.
The credential necessarily exists in this authorized tool context and tool arguments;
keep it out of user-facing prose, game chat, Chronicle, shared notes, unrelated prompts,
exported documents and debug logs. Do not send it to another conversation.

A proven private executor store is another option: save the active token in the takeover
cell before returning, then load it for later actions and handback. If a persistence probe
fails, use the normal tool-result path instead. After confirmed handback, clear any stored
capability. If release is uncertain, retain it and check/retry the identical operation ID.

An SDK/session identifier, public status, generation or operation UUID cannot replace the
token. If both private storage and the original returned capability are inaccessible, stop
and request generation-bound local recovery. A fresh takeover ID must not adopt an existing
lease or disclose its token.

On November26, generation157 was recovered after its client lost the capability. The operator
verified cross-call token authorization and handback in generation158. Vesper then discovered
that his executor did not retain store/load values, stranding159; that exact generation was
recovered too. With the token forwarded through its normal authorized tool result, his next
visit (160) progressed to vendor interaction and purchase of five Mulgore Sweet Potatoes.
The realm stayed up. His active visit was preserved rather than handed back for him.

Generation160 then completed five Candied Sweet Potatoes, reached Cooking225/225,
completed the quest craft objective, and explicitly handed back. Native batch receipts
confirmed five products and reagent consumption; Qwen resumed with a fresh heartbeat.

## Body task snapshot headroom — installed November 26

The compact Body task snapshot is capped at **16 KiB of UTF-8 JSON**. This is separate
from Qwen's **32,768-token model context window**. The snapshot is rebuilt from current
facts; capped recent chat, entities, recipes and receipt/goal details do not form an
ever-growing conversation log. Detailed flight destinations already come from grounded
flightmaster/taxi state when relevant; ordinary travel does not receive every flight path.

The installed headroom change preserved normal action choices in a fresh **14,478-byte**
adventure view. Speech permission and delivery rules are unchanged. A new Qwen utterance
has not yet been verified on this revision.

## Extra Social item inspections — installed November 26

The installed allowance applies only to an active **Social API visit**: up to **five
ordinary gameplay decisions**, plus up to **three `inspect_item` attempts**, with
**eight planning turns total**. Only successful pure inspections receive separate credit. Repeated inspection loops still stop the chain. Failed,
uncertain or mismatched inspections receive no extra-step credit and retain their
original outcome handling. NPC menus, quest-phase queries and `taxi_list` still consume
the ordinary gameplay allowance.

The controller reports the new five/three/eight budgets, and 162 offline checks passed.
A natural inspect/equip playtest remains pending. This does not impose an eight-step limit on
direct MCP use; existing MCP permissions, ownership and normal player/Moon rules remain.
